#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Shared USV ChemStation AI protocol, QCVN 08:2023 water analytics, and atomic CSV/JSON I/O."""

import csv
import datetime as dt
import hashlib
import hmac
import json
import math
import os
import re
import secrets
import struct
import tempfile
import threading
import time

FW_VERSION = "5.0-SOLAR-SONAR-PRO"
CRC_SALT = 0xA7
DEFAULT_CHEM_HMAC_KEY = "ChemStation-2026"
BINARY_TELE_MAGIC = 0xA5
BINARY_TELE_VERSION = 0x05
BINARY_TELE_FMT = "<BBIiiHHHhhHHhhHHhHhHhHHHHHHHhHHHHBBBBBBBBBhIB"
BINARY_TELE_STRUCT = struct.Struct(BINARY_TELE_FMT)
WINCH_CMD_MAX = 42

CAM_TFT_W = 108
CAM_TFT_H = 72
CAM_TFT_HDR_MAGIC = b"CAM5"
CAM_TFT_HDR_STRUCT = struct.Struct("<4s11BB")
CAM_AI_LABELS = {
    0: "NUOC SACH",
    1: "TAO NO HOA",
    2: "DUC BUN",
    3: "VANG DAU/RAC",
    4: "THIEU SANG",
    5: "NGUOI (SAR)",
}

FIELDS = [
    "ph", "tds", "ntu", "temp", "amp", "bat", "roll", "ct1", "ct2", "pitch",
    "hdg", "lat", "lng", "stage", "alerts", "seq", "do", "hw", "wqi", "mpuT",
    "ec", "depth", "adcFault", "s3ChipT", "sats", "spd", "alt", "homed",
    "flags2", "tgtHdg", "dist", "solv", "bstv", "solw", "samp", "pwrst",
    "distL", "distR",
    "ph_mv", "tds_mv", "ntu_mv", "acs_mv", "bat_mv", "s3_heap_kb", "s3_bflags",
]

HW_NAMES = [
    "DS18B20", "pH", "TDS", "NTU", "ACS712", "Pin3S",
    "MPU6050", "GY271", "LoRa", "SIM4G", "GPS",
    "Sonar", "Solar", "Boost", "DHT11", "LiDAR",
]

FLAG2_TEXT = [
    (0x0001, "VE_HOME"), (0x0002, "GPS_FIX"), (0x0004, "HOME_SAVED"),
    (0x0008, "SIM_ONLINE"), (0x0010, "AUTO_RUNNING"), (0x0020, "MUD_LATCHED"),
    (0x0040, "LOW_BAT_CRIT"), (0x0080, "CALIBRATED"),
    (0x0100, "VIRTUAL_ANCHOR"), (0x0200, "HEADING_HOLD"),
    (0x0400, "DEPTH_MS5837"), (0x0800, "DEPTH_AS5600"), (0x1000, "DEPTH_EST"),
    (0x2000, "OBSTACLE_ALERT"), (0x4000, "SOLAR_CHARGING"), (0x8000, "BOOST_OK"),
]

CSV_HEADER = [
    "ThoiGian", "Seq", "pH", "DO_mgL", "TDS_ppm", "EC_uScm", "NTU",
    "NhietNuoc_C", "DoSau_m", "Dong_A", "Pin_V", "Roll", "Pitch", "Heading",
    "Lat", "Lng", "Sats", "Speed_kmh", "Alt_m", "Home_m", "TargetHdg",
    "Flags2", "HW", "WQI", "QCVN", "Nguon", "FW",
    "KhoangCach_cm", "Solar_V", "Boost_V", "Solar_W", "Solar_A", "TrangThaiNguon",
]

_BAT_CURVE_V = [3.20, 3.45, 3.60, 3.70, 3.78, 3.88, 3.98, 4.08, 4.18]
_BAT_CURVE_P = [0, 10, 22, 38, 52, 67, 80, 91, 100]
_CTRL_CHARS_RE = re.compile(r"[\r\n\x00-\x1f\x7f]+")
_CSV_LOCK = threading.Lock()
_TOKEN_LOCK = threading.Lock()


def safe_int(val, default=0, min_val=None, max_val=None) -> int:
    """Safely parse finite integer with optional bounds clamping."""
    try:
        if val is None:
            return default
        s = str(val).strip()
        if s == "":
            return default
        f = float(s)
        if not math.isfinite(f):
            return default
        n = int(f)
        if min_val is not None:
            n = max(min_val, n)
        if max_val is not None:
            n = min(max_val, n)
        return n
    except (ValueError, TypeError, OverflowError):
        return default


def safe_float(val, default=0.0, min_val=None, max_val=None) -> float:
    """Safely parse finite float with optional bounds clamping."""
    try:
        if val is None:
            return default
        s = str(val).strip()
        if s == "":
            return default
        n = float(s)
        if not math.isfinite(n):
            return default
        if min_val is not None:
            n = max(min_val, n)
        if max_val is not None:
            n = min(max_val, n)
        return n
    except (ValueError, TypeError, OverflowError):
        return default


def to_float(value, default=None):
    """Parse finite float or return default when empty/invalid/non-finite."""
    try:
        if value is None:
            return default
        s = str(value).strip()
        if s == "":
            return default
        n = float(s)
        if not math.isfinite(n):
            return default
        return n
    except (TypeError, ValueError, OverflowError):
        return default


def to_int(value, default=None):
    """Parse finite int or return default when empty/invalid/non-finite."""
    try:
        if value is None:
            return default
        s = str(value).strip()
        if s == "":
            return default
        f = float(s)
        if not math.isfinite(f):
            return default
        return int(f)
    except (TypeError, ValueError, OverflowError):
        return default


def sanitize_serial_line(text: str) -> str:
    """Strip CR, LF, NUL and ASCII control characters from serial commands."""
    if text is None:
        return ""
    return _CTRL_CHARS_RE.sub("", str(text)).strip()


def calc_keyed_crc8_bytes(raw: bytes, salt: int = CRC_SALT) -> int:
    """Keyed CRC-8 (poly 0x31, init salt 0xA7) over raw bytes matching C++ firmware."""
    crc = salt & 0xFF
    for ch in raw:
        crc ^= ch
        for _ in range(8):
            if crc & 0x80:
                crc = ((crc << 1) ^ 0x31) & 0xFF
            else:
                crc = (crc << 1) & 0xFF
    return crc


def calc_keyed_crc8(data: str, salt: int = CRC_SALT) -> int:
    """Keyed CRC-8 (poly 0x31, init salt 0xA7) matching C++ firmware."""
    return calc_keyed_crc8_bytes(data.encode("utf-8", "ignore"), salt=salt)


def verify_crc8(payload: str, crc_hex: str, prefix: str = "USV:") -> bool:
    """Verify Keyed CRC-8 hex tag on USV: or PRF: payload."""
    if not crc_hex:
        return False
    try:
        expected = int(crc_hex.strip(), 16)
    except ValueError:
        return False
    full_str = payload if payload.startswith(prefix) else (prefix + payload)
    if calc_keyed_crc8(full_str) == expected:
        return True
    if calc_keyed_crc8(payload) == expected:
        return True
    return False


def calc_battery_cell_count(volt: float, forced_cells: int = 0) -> int:
    """Determine Li-ion cell count (1S..4S), respecting explicit forced_cells."""
    v = to_float(volt, 0.0)
    if v is None or v < 1.0:
        return 0
    if forced_cells in (1, 2, 3, 4):
        return int(forced_cells)
    if v <= 4.55:
        return 1
    if v <= 8.65:
        return 2
    if v <= 12.95:
        return 3
    return 4


def calc_battery_percent(volt: float, forced_cells: int = 0) -> int:
    """Compute Li-ion SoC (%) per cell (1S..4S) matching firmware curve."""
    if volt is None or volt < 1.0:
        return 0
    cells = calc_battery_cell_count(volt, forced_cells=forced_cells)
    if cells <= 0:
        return 0
    v = volt / cells
    if v <= _BAT_CURVE_V[0]:
        return 0
    if v >= _BAT_CURVE_V[-1]:
        return 100
    for i in range(1, len(_BAT_CURVE_V)):
        if v <= _BAT_CURVE_V[i]:
            k = (v - _BAT_CURVE_V[i - 1]) / (_BAT_CURVE_V[i] - _BAT_CURVE_V[i - 1])
            return int(round(_BAT_CURVE_P[i - 1] + k * (_BAT_CURVE_P[i] - _BAT_CURVE_P[i - 1])))
    return 100


def do_saturation_mgl(temp_c: float, tds_ppm: float = 0.0) -> float:
    """Henry's Law dissolved oxygen saturation (mg/L) with salinity compensation."""
    t = temp_c if (temp_c is not None and temp_c > 1.0) else 28.0
    t = max(5.0, min(45.0, float(t)))
    do_sat = 14.652 - 0.41022 * t + 0.007991 * t * t - 0.000077774 * (t ** 3)
    s_ppt = max(0.0, min(40.0, float(tds_ppm or 0.0) * 0.001))
    do_sat -= s_ppt * (0.0841 - 0.00256 * t + 0.0000374 * t * t)
    return max(2.0, min(14.8, do_sat))


def estimate_virtual_do(temp_c: float, tds_ppm: float, ph: float, ntu: float) -> float:
    """Reference physical DO_sat_ref (mg/L) via Henry's Law (NOT biological measured DO)."""
    t_val = float(temp_c or 0.0)
    d_val = float(tds_ppm or 0.0)
    p_val = float(ph or 0.0)
    n_val = float(ntu or 0.0)
    if t_val <= 0.1 and p_val <= 0.1 and d_val <= 0.1 and n_val <= 0.1:
        return 0.0
    do_sat = do_saturation_mgl(t_val, d_val)
    p = p_val if p_val > 0.5 else 7.0
    turb_pen = max(0.0, min(2.8, n_val * 0.0022))
    ph_dev = abs(p - 7.35)
    ph_pen = ((ph_dev - 0.6) * 0.42) if ph_dev > 0.6 else 0.0
    return round(max(1.50, min(14.00, do_sat * 0.96 - turb_pen - ph_pen)), 2)


def estimate_do_sat_ref(temp_c: float, tds_ppm: float, ph: float = 7.0, ntu: float = 0.0) -> float:
    """Canonical alias for physical DO_sat_ref reference (Henry's Law saturation reference)."""
    return estimate_virtual_do(temp_c, tds_ppm, ph, ntu)


def calc_wqi(ph: float, do_mgl: float, tds: float, ntu: float, temp_c: float) -> int:
    """Compute VN-WQI (0..100) aligned with QD 1460/QD-TCMT & include/usv_common.h."""
    ph = float(ph or 0.0)
    do_mgl = float(do_mgl or 0.0)
    tds = float(tds or 0.0)
    ntu = float(ntu or 0.0)
    temp_c = float(temp_c or 0.0)
    if ph <= 0.1 and tds <= 0.1 and ntu <= 0.1 and temp_c <= 0.1:
        return 0

    wqi_ph = 100.0
    if ph > 0.1:
        if ph < 5.5 or ph > 9.0:
            wqi_ph = 10.0
        elif ph < 6.5:
            wqi_ph = 50.0 + ((ph - 5.5) / 1.0) * 50.0
        elif ph > 8.5:
            wqi_ph = 50.0 + ((9.0 - ph) / 0.5) * 50.0

    do_sat = do_saturation_mgl(temp_c, tds)
    do_pct = int(round((do_mgl / do_sat) * 100.0)) if do_mgl > 0.05 else 0
    wqi_do = 100.0
    if do_mgl > 0.1:
        if do_pct < 20:
            wqi_do = 10.0
        elif do_pct < 50:
            wqi_do = 25.0 + (do_pct - 20) * (25.0 / 30.0)
        elif do_pct < 75:
            wqi_do = 50.0 + (do_pct - 50)
        elif do_pct < 88:
            wqi_do = 75.0 + (do_pct - 75) * (25.0 / 13.0)
        elif do_pct <= 112:
            wqi_do = 100.0
        elif do_pct <= 125:
            wqi_do = 100.0 - (do_pct - 112) * (25.0 / 13.0)
        elif do_pct <= 150:
            wqi_do = 75.0 - (do_pct - 125)
        elif do_pct <= 175:
            wqi_do = 50.0 - (do_pct - 150)
        else:
            wqi_do = 10.0

    wqi_ntu = 100.0
    if ntu > 0.1:
        if ntu <= 5.0:
            wqi_ntu = 100.0
        elif ntu <= 25.0:
            wqi_ntu = 100.0 - (ntu - 5.0)
        elif ntu <= 75.0:
            wqi_ntu = 80.0 - (ntu - 25.0) * 0.6
        elif ntu <= 200.0:
            wqi_ntu = 50.0 - (ntu - 75.0) * 0.2
        else:
            wqi_ntu = 15.0

    wqi_tds = 100.0
    if tds > 0.1:
        if tds <= 300.0:
            wqi_tds = 100.0
        elif tds <= 600.0:
            wqi_tds = 100.0 - (tds - 300.0) * (20.0 / 300.0)
        elif tds <= 1200.0:
            wqi_tds = 80.0 - (tds - 600.0) * (35.0 / 600.0)
        else:
            wqi_tds = 30.0

    total = w_sum = 0.0
    if ph > 0.1:
        total += wqi_ph * 0.25
        w_sum += 0.25
    if do_mgl > 0.1:
        total += wqi_do * 0.30
        w_sum += 0.30
    if ntu > 0.1:
        total += wqi_ntu * 0.25
        w_sum += 0.25
    if tds > 0.1:
        total += wqi_tds * 0.20
        w_sum += 0.20
    if w_sum <= 0.0:
        return 0
    score = int(round(total / w_sum))
    if ph > 0.1 and (ph < 5.5 or ph > 9.0):
        score = min(score, 25)
    return max(10, min(100, score))


def calc_tech_ref_grade(ntu: float = 0.0, tds: float = 0.0, water_body: str = "river") -> str:
    """Technical turbidity/salinity reference tier (A/B/C/D/--) separated from legal QCVN 08:2023."""
    ntu = float(ntu or 0.0)
    tds = float(tds or 0.0)
    if ntu <= 0.1 and tds <= 0.1:
        return "--"
    rank_order = {"A": 1, "B": 2, "C": 3, "D": 4}
    worst = "A"

    def bump(cand: str):
        nonlocal worst
        if rank_order[cand] > rank_order[worst]:
            worst = cand

    is_lake = str(water_body or "river").strip().lower() in ("lake", "reservoir", "pond", "ho", "ao")
    if ntu > 0.1:
        # Lakes/reservoirs (Table 3) require ~3x-5x stricter suspended solids limits than rivers (Table 2)
        b_lim, c_lim, d_lim = (8.0, 15.0, 30.0) if is_lake else (20.0, 50.0, 100.0)
        if ntu > d_lim:
            bump("D")
        elif ntu > c_lim:
            bump("C")
        elif ntu > b_lim:
            bump("B")
    if tds > 0.1:
        if tds > 1200.0:
            bump("D")
        elif tds > 750.0:
            bump("C")
        elif tds > 450.0:
            bump("B")
    return worst


def calc_qcvn08_grade(ph: float, do_val: float, ntu: float = 0.0, tds: float = 0.0) -> str:
    """Worst-parameter legal classification per QCVN 08:2023/BTNMT (pH & DO only; A/B/C/D/--)."""
    ph = float(ph or 0.0)
    do_val = float(do_val or 0.0)
    ntu = float(ntu or 0.0)
    tds = float(tds or 0.0)
    if ph <= 0.1 and do_val <= 0.1 and ntu <= 0.1 and tds <= 0.1:
        return "--"
    if ph <= 0.1 and do_val <= 0.1:
        return "--"
    rank_order = {"A": 1, "B": 2, "C": 3, "D": 4}
    worst = "A"

    def bump(cand: str):
        nonlocal worst
        if rank_order[cand] > rank_order[worst]:
            worst = cand

    if ph > 0.1:
        if ph < 6.0 or ph > 8.5:
            bump("D")
        elif ph < 6.5:
            bump("B")
    if do_val > 0.1:
        if do_val < 4.0:
            bump("D")
        elif do_val < 5.0:
            bump("C")
        elif do_val < 6.0:
            bump("B")
    return worst


def evaluate_qcvn_status(ph: float, tds: float, ntu: float, temp: float, do_val: float, adf: int = 0) -> str:
    """Human-readable QCVN 08:2023/BTNMT status label with sensor fault checks."""
    ph = safe_float(ph, 0.0)
    tds = safe_float(tds, 0.0)
    ntu = safe_float(ntu, 0.0)
    temp = safe_float(temp, 0.0)
    do_val = safe_float(do_val, 0.0)
    adf = safe_int(adf, 0)
    if adf > 0:
        return "LỖI CẢM BIẾN (Bão hòa ADC)"
    if ph > 0.1 and (ph < 1.0 or ph > 13.5 or (abs(ph - 3.76) <= 0.03 and tds < 15)):
        return "LỖI CẢM BIẾN (Kiểm tra đầu dò pH)"
    if (
        tds > 10000.0
        or ntu > 3000.0
        or do_val > 25.0
        or (temp != 0.0 and (temp <= -50.0 or abs(temp - 85.0) < 0.05 or temp < 0.0 or temp > 65.0))
    ):
        return "LỖI CẢM BIẾN (Kiểm tra đầu dò / Bão hòa ADC)"
    grade = calc_qcvn08_grade(ph, do_val, ntu, tds)
    if grade == "--":
        return "CHƯA ĐO"
    if grade == "D" and 0.1 < do_val < 2.0:
        return "MỨC D (< 2.0 mg/L): Ô NHIỄM RẤT NẶNG (Thiếu oxy nghiêm trọng!)"
    labels = {
        "A": "MỨC A: TỐT (Sinh hoạt QCVN 08:2023)",
        "B": "MỨC B: TRUNG BÌNH (Thủy sản / Nông nghiệp)",
        "C": "MỨC C: XẤU (Sản xuất công nghiệp sau xử lý phù hợp)",
        "D": "MỨC D: Ô NHIỄM NẶNG (Vượt chuẩn QCVN!)",
    }
    return labels.get(grade, "CHƯA ĐO")


def hw_summary(mask):
    """Decode 16-bit hardware health bitmask."""
    if mask is None:
        return "HW: ?", 0, []
    ok = [HW_NAMES[i] for i in range(len(HW_NAMES)) if mask & (1 << i)]
    missing = [HW_NAMES[i] for i in range(len(HW_NAMES)) if not (mask & (1 << i))]
    return f"HW: {len(ok)}/{len(HW_NAMES)}", len(ok), missing


def flags2_summary(flags):
    """Decode 16-bit flags2 bitmask into comma-separated tag names."""
    if not flags:
        return ""
    return ",".join(name for bit, name in FLAG2_TEXT if flags & bit)


def atomic_write_json(path: str, data) -> bool:
    """Write JSON atomically using a unique sibling temp file, fsync, and os.replace."""
    abs_path = os.path.abspath(path)
    parent = os.path.dirname(abs_path) or "."
    os.makedirs(parent, exist_ok=True)
    tmp_path = None
    try:
        with tempfile.NamedTemporaryFile(
            mode="w", encoding="utf-8", dir=parent, prefix=".tmp_", suffix=".json", delete=False
        ) as fh:
            tmp_path = fh.name
            json.dump(data, fh, ensure_ascii=False, indent=2)
            fh.flush()
            try:
                os.fsync(fh.fileno())
            except OSError:
                pass
        os.replace(tmp_path, abs_path)
        return True
    except (OSError, TypeError, ValueError):
        if tmp_path:
            try:
                if os.path.exists(tmp_path):
                    os.remove(tmp_path)
            except OSError:
                pass
        return False


def load_or_create_local_admin_token(cfg_path: str) -> str:
    """Load shared GCS_ADMIN_TOKEN from env or cfg_path, or generate & persist atomically."""
    env_tok = os.environ.get("GCS_ADMIN_TOKEN", "").strip()
    if env_tok:
        return env_tok
    if not cfg_path:
        return secrets.token_urlsafe(24)

    with _TOKEN_LOCK:
        cfg = {}
        if os.path.exists(cfg_path):
            try:
                with open(cfg_path, "r", encoding="utf-8") as fh:
                    loaded = json.load(fh)
                if isinstance(loaded, dict):
                    cfg = loaded
            except (OSError, ValueError):
                cfg = {}

        existing = str(cfg.get("admin_token") or "").strip()
        if len(existing) >= 12:
            return existing

        token = secrets.token_urlsafe(24)
        cfg["admin_token"] = token
        if atomic_write_json(cfg_path, cfg):
            try:
                os.chmod(cfg_path, 0o600)
            except OSError:
                pass
        return token


_csv_rotate_lock = threading.Lock()


def rotate_csv_if_needed(csv_path: str, max_bytes: int = 10 * 1024 * 1024, backups: int = 3):
    """Rotate CSV file when it exceeds max_bytes, resilient to Windows concurrent file locks."""
    if not csv_path or not os.path.exists(csv_path):
        return
    with _csv_rotate_lock:
        try:
            if not os.path.exists(csv_path) or os.path.getsize(csv_path) < max_bytes:
                return
            for idx in range(backups, 0, -1):
                src = f"{csv_path}.{idx - 1}" if idx > 1 else csv_path
                dst = f"{csv_path}.{idx}"
                if not os.path.exists(src):
                    continue
                replaced = False
                for attempt in range(3):
                    try:
                        os.replace(src, dst)
                        replaced = True
                        break
                    except OSError:
                        if os.path.exists(dst):
                            try:
                                os.remove(dst)
                            except OSError:
                                pass
                        if attempt < 2:
                            time.sleep(0.02)
                if not replaced and idx == 1:
                    fallback_dst = f"{csv_path}.{time.strftime('%Y%m%d_%H%M%S')}_{os.getpid()}.bak"
                    try:
                        os.replace(src, fallback_dst)
                    except OSError:
                        pass
        except OSError:
            pass


def sanitize_csv_cell(val):
    """Neutralize spreadsheet formula injection characters (=, +, -, @, tab, CR, LF) in strings."""
    if isinstance(val, str) and val:
        stripped = val.lstrip(" \t\r\n")
        if val[0] in ("=", "+", "-", "@", "\t", "\r", "\n") or (stripped and stripped[0] in ("=", "+", "-", "@")):
            return "'" + val
    return val


def build_csv_row_from_dict(d: dict, src: str = "") -> list:
    """Build a CSV row aligned to CSV_HEADER from a telemetry dictionary."""
    hwm = d.get("hwm", d.get("hw", 0))
    ok_cnt = sum(1 for i in range(len(HW_NAMES)) if (safe_int(hwm, 0) & (1 << i)))
    ph = safe_float(d.get("ph"), 0.0)
    do_v = safe_float(d.get("do"), 0.0)
    tds = safe_float(d.get("tds"), 0.0)
    ec = safe_float(d.get("ec"), tds * 2.0)
    ntu = safe_float(d.get("ntu"), 0.0)
    temp = safe_float(d.get("temp"), 0.0)
    dep = safe_float(d.get("dep", d.get("depth", 0.0)), 0.0)
    amp = safe_float(d.get("amp"), 0.0)
    bat = safe_float(d.get("bat"), 0.0)
    roll = safe_float(d.get("roll"), 0.0)
    pitch = safe_float(d.get("pitch"), 0.0)
    hdg = safe_float(d.get("hdg"), 0.0)
    lat = safe_float(d.get("lat"), 0.0)
    lng = safe_float(d.get("lng"), 0.0)
    sats = safe_int(d.get("sats"), 0)
    spd = safe_float(d.get("spd"), 0.0)
    alt = safe_float(d.get("alt"), 0.0)
    homed = safe_float(d.get("homed"), 0.0)
    tgthdg = safe_float(d.get("tgthdg", d.get("tgtHdg", 0.0)), 0.0)
    flags2 = safe_int(d.get("flags2"), 0)
    adf = safe_int(d.get("adf", d.get("adcFault", 0)), 0)
    wqi = safe_int(d.get("wqi"), 0) or calc_wqi(ph, do_v, tds, ntu, temp)
    qcvn = evaluate_qcvn_status(ph, tds, ntu, temp, do_v, adf)
    now_str = d.get("time") or dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    dist_val = safe_float(d.get("dist"), -1.0)
    if dist_val < 0.0:
        pos_dists = [
            v for v in (
                safe_float(d.get("dist_f"), -1.0),
                safe_float(d.get("dist_l", d.get("distL")), -1.0),
                safe_float(d.get("dist_r", d.get("distR")), -1.0),
            ) if v > 0.0
        ]
        dist_val = min(pos_dists) if pos_dists else -1.0
    solv = safe_float(d.get("solv"), 0.0)
    bstv = safe_float(d.get("bstv"), 0.0)
    solw = safe_float(d.get("solw"), 0.0)
    samp = safe_float(d.get("samp"), 0.0)
    pwrst = safe_int(d.get("pwrst"), 0)
    nguon = src or d.get("src") or "ESP32-Live"

    return [
        now_str,
        safe_int(d.get("seq"), 0),
        f"{ph:.2f}",
        f"{do_v:.2f}",
        f"{tds:.0f}",
        f"{ec:.0f}",
        f"{ntu:.0f}",
        f"{temp:.1f}",
        f"{dep:.2f}",
        f"{amp:.2f}",
        f"{bat:.2f}",
        f"{roll:.1f}",
        f"{pitch:.1f}",
        f"{hdg:.0f}",
        f"{lat:.5f}",
        f"{lng:.5f}",
        sats,
        f"{spd:.1f}",
        f"{alt:.1f}",
        f"{homed:.1f}",
        f"{tgthdg:.0f}",
        flags2,
        f"HW: {ok_cnt}/{len(HW_NAMES)}",
        wqi,
        qcvn,
        sanitize_csv_cell(nguon),
        sanitize_csv_cell(d.get("fw") or FW_VERSION),
        f"{dist_val:.1f}",
        f"{solv:.2f}",
        f"{bstv:.2f}",
        f"{solw:.2f}",
        f"{samp:.2f}",
        pwrst,
    ]


def append_csv_row(csv_path: str, row_dict_or_list, max_bytes: int = 10 * 1024 * 1024, backups: int = 3) -> bool:
    """Append a CSV row safely: thread-locked, BOM only on new/empty file, retry backoff."""
    if not csv_path:
        return False
    parent = os.path.dirname(os.path.abspath(csv_path))
    if parent:
        os.makedirs(parent, exist_ok=True)

    if isinstance(row_dict_or_list, dict):
        row = build_csv_row_from_dict(row_dict_or_list)
    else:
        row = list(row_dict_or_list)

    with _CSV_LOCK:
        rotate_csv_if_needed(csv_path, max_bytes=max_bytes, backups=backups)
        for attempt in range(3):
            try:
                need_header = (not os.path.exists(csv_path)) or os.path.getsize(csv_path) == 0
                encoding = "utf-8-sig" if need_header else "utf-8"
                with open(csv_path, "a", newline="", encoding=encoding) as fh:
                    writer = csv.writer(fh)
                    if need_header:
                        writer.writerow(CSV_HEADER)
                    writer.writerow(row)
                return True
            except OSError:
                if attempt == 2:
                    return False
                time.sleep(0.05)
    return False


_hmac_default_warned = False


def _resolve_hmac_key(key: str = None) -> bytes:
    """Resolve HMAC key from explicit argument, CHEM_HMAC_KEY env, or default (warn once if unset)."""
    global _hmac_default_warned
    if key is not None and str(key) != "":
        return str(key).encode("utf-8")
    env_k = os.environ.get("CHEM_HMAC_KEY", "").strip()
    if env_k:
        return env_k.encode("utf-8")
    if not _hmac_default_warned:
        _hmac_default_warned = True
        import logging
        logging.getLogger("usv_protocol").warning(
            "CHEM_HMAC_KEY env is unset; using fallback key (set CHEM_HMAC_KEY in .env for field deployment)"
        )
    return DEFAULT_CHEM_HMAC_KEY.encode("utf-8")


def get_hmac_key(key: str = None) -> str:
    """Return active HMAC key string for diagnostics/signing."""
    return _resolve_hmac_key(key).decode("utf-8", errors="ignore")


def calc_smbus_pec_crc8(data: bytes) -> int:
    """Compute SMBus CRC-8 PEC checksum (poly 0x07, init 0x00) used by MLX90614."""
    crc = 0
    for b in data:
        crc ^= int(b) & 0xFF
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if (crc & 0x80) else ((crc << 1) & 0xFF)
    return crc


def normalize_telemetry_keys(d: dict) -> dict:
    """Synchronize short/canonical telemetry keys (hwm/alr/adf/tgthdg/dist_l/dist_r) and legacy aliases."""
    if not isinstance(d, dict):
        return {}
    pairs = (
        ("hw", "hwm"),
        ("alerts", "alr"),
        ("adcFault", "adf"),
        ("tgtHdg", "tgthdg"),
        ("distL", "dist_l"),
        ("distR", "dist_r"),
    )
    for k_long, k_short in pairs:
        if k_short in d and k_long not in d:
            d[k_long] = d[k_short]
        elif k_long in d and k_short not in d:
            d[k_short] = d[k_long]
    return d


def calc_chem_hmac32(data, key: str = None) -> int:
    """Compute big-endian uint32 truncated HMAC-SHA256 matching C++ chemHmac32."""
    raw = data if isinstance(data, (bytes, bytearray, memoryview)) else str(data).encode("utf-8", "ignore")
    digest = hmac.new(_resolve_hmac_key(key), bytes(raw), hashlib.sha256).digest()
    return int.from_bytes(digest[:4], "big")


def calc_chem_hmac32_hex(data, key: str = None) -> str:
    """Return 8-char uppercase hex digest of chemHmac32."""
    return f"{calc_chem_hmac32(data, key=key):08X}"


def sign_hmac_command(cmd: str, seq: int, key: str = None) -> str:
    """Sign command into <cmd>~<seq>:<8HEX>*<CRC8> matching C++ chemSignRfPacket."""
    clean_cmd = sanitize_serial_line(cmd)
    if not clean_cmd:
        raise ValueError("Empty command cannot be signed")
    seq_i = safe_int(seq, 0, 1, 0xFFFFFFFF)
    if seq_i <= 0:
        raise ValueError("Command sequence must be >= 1")
    msg = f"{clean_cmd}~{seq_i}"
    sig_hex = calc_chem_hmac32_hex(msg, key=key)
    body = f"{msg}:{sig_hex}"
    crc = calc_keyed_crc8(body)
    return f"{body}*{crc:02X}"


def verify_hmac_command(cmd: str, seq: int, sig_hex: str, last_seq: int = 0, key: str = None) -> bool:
    """Verify HMAC-32 signature and monotonic anti-replay sequence."""
    clean_cmd = sanitize_serial_line(cmd)
    if not clean_cmd or not sig_hex:
        return False
    seq_i = to_int(seq, None)
    last_i = safe_int(last_seq, 0, 0, 0xFFFFFFFF)
    if seq_i is None or seq_i <= 0 or seq_i <= last_i:
        return False
    rx_hex = str(sig_hex).strip().upper()
    if not re.fullmatch(r"[0-9A-F]{8}", rx_hex):
        return False
    expected_hex = calc_chem_hmac32_hex(f"{clean_cmd}~{seq_i}", key=key)
    return hmac.compare_digest(expected_hex, rx_hex)


def pack_binary_telemetry_v5(d: dict, hmac_key: str = None) -> bytes:
    """Pack telemetry dict into 86-byte UsvBinaryTelemetryV5 packet with HMAC-32 + CRC-8."""
    d = d or {}

    def _dist_cm(val) -> int:
        fv = to_float(val, -1.0)
        if fv is None or fv < 0.0:
            return 0xFFFF
        return safe_int(round(fv), 0xFFFF, 0, 65534)

    tds_v = safe_float(d.get("tds"), 0.0, 0.0, 65535.0)
    ec_v = safe_float(d.get("ec"), tds_v * 2.0, 0.0, 65535.0)
    ct_bits = (
        (0x01 if safe_int(d.get("ct1"), 0) else 0)
        | (0x02 if safe_int(d.get("ct2"), 0) else 0)
        | (0x04 if d.get("dr_active") else 0)
        | (0x08 if d.get("has_thermal") else 0)
    )
    if "s3_heap_kb" in d:
        s3_heap_kb = safe_int(d.get("s3_heap_kb"), 0, 0, 255)
    else:
        s3_heap_kb = safe_int(safe_int(d.get("s3_heap"), 0) // 1024, 0, 0, 255)

    raw_zero = bytearray(BINARY_TELE_STRUCT.pack(
        BINARY_TELE_MAGIC,
        BINARY_TELE_VERSION,
        safe_int(d.get("seq"), 0, 0, 0xFFFFFFFF),
        safe_int(round(safe_float(d.get("lat"), 0.0, -90.0, 90.0) * 100000.0), 0, -2147483648, 2147483647),
        safe_int(round(safe_float(d.get("lng"), 0.0, -180.0, 180.0) * 100000.0), 0, -2147483648, 2147483647),
        safe_int(round(safe_float(d.get("ph"), 0.0, 0.0, 14.0) * 100.0), 0, 0, 65535),
        safe_int(round(tds_v), 0, 0, 65535),
        safe_int(round(safe_float(d.get("ntu"), 0.0, 0.0, 6553.5) * 10.0), 0, 0, 65535),
        safe_int(round(safe_float(d.get("temp"), 0.0, -3276.8, 3276.7) * 10.0), 0, -32768, 32767),
        safe_int(round(safe_float(d.get("amp"), 0.0, -327.68, 327.67) * 100.0), 0, -32768, 32767),
        safe_int(round(safe_float(d.get("bat"), 0.0, 0.0, 655.35) * 100.0), 0, 0, 65535),
        safe_int(round(safe_float(d.get("do"), 0.0, 0.0, 655.35) * 100.0), 0, 0, 65535),
        safe_int(round(safe_float(d.get("roll"), 0.0, -3276.8, 3276.7) * 10.0), 0, -32768, 32767),
        safe_int(round(safe_float(d.get("pitch"), 0.0, -3276.8, 3276.7) * 10.0), 0, -32768, 32767),
        safe_int(round(safe_float(d.get("hdg"), 0.0, 0.0, 360.0) * 10.0), 0, 0, 65535),
        safe_int(round(safe_float(d.get("dep", d.get("depth", 0.0)), 0.0, 0.0, 655.35) * 100.0), 0, 0, 65535),
        safe_int(round(safe_float(d.get("mtmp", d.get("mpuT", 0.0)), 0.0, -3276.8, 3276.7) * 10.0), 0, -32768, 32767),
        safe_int(round(ec_v), 0, 0, 65535),
        safe_int(round(safe_float(d.get("s3t", d.get("s3ChipT", 0.0)), 0.0, -3276.8, 3276.7) * 10.0), 0, -32768, 32767),
        safe_int(round(safe_float(d.get("spd"), 0.0, 0.0, 655.35) * 100.0), 0, 0, 65535),
        safe_int(round(safe_float(d.get("alt"), 0.0, -3276.8, 3276.7) * 10.0), 0, -32768, 32767),
        safe_int(round(safe_float(d.get("homed"), 0.0, 0.0, 6553.5) * 10.0), 0, 0, 65535),
        safe_int(round(safe_float(d.get("tgthdg", d.get("tgtHdg", 0.0)), 0.0, 0.0, 360.0) * 10.0), 0, 0, 65535),
        _dist_cm(d.get("dist_f", d.get("dist", -1.0))),
        _dist_cm(d.get("dist_l", d.get("distL", -1.0))),
        _dist_cm(d.get("dist_r", d.get("distR", -1.0))),
        safe_int(round(safe_float(d.get("solv"), 0.0, 0.0, 655.35) * 100.0), 0, 0, 65535),
        safe_int(round(safe_float(d.get("bstv"), 0.0, 0.0, 655.35) * 100.0), 0, 0, 65535),
        safe_int(round(safe_float(d.get("solw"), 0.0, -3276.8, 3276.7) * 10.0), 0, -32768, 32767),
        safe_int(d.get("hwm", d.get("hw", 0)), 0, 0, 65535),
        safe_int(d.get("flags2"), 0, 0, 65535),
        safe_int(d.get("s3_bflags"), 0, 0, 65535),
        safe_int(d.get("bat_mv"), 0, 0, 65535),
        safe_int(d.get("stage"), 0, 0, 255),
        safe_int(d.get("alr", d.get("alerts", 0)), 0, 0, 255),
        safe_int(d.get("wqi"), 0, 0, 255),
        safe_int(d.get("sats"), 0, 0, 255),
        safe_int(d.get("pwrst"), 0, 0, 255),
        safe_int(d.get("adf", d.get("adcFault", 0)), 0, 0, 255),
        ct_bits,
        s3_heap_kb,
        safe_int(round(safe_float(d.get("ph_slope_pct"), 100.0, 0.0, 255.0)), 100, 0, 255),
        safe_int(round(safe_float(d.get("thermal_max_c"), 0.0, -3276.8, 3276.7) * 10.0), 0, -32768, 32767),
        0,
        0,
    ))
    mac = calc_chem_hmac32(raw_zero[:81], key=hmac_key)
    struct.pack_into("<I", raw_zero, 81, mac)
    raw_zero[85] = calc_keyed_crc8_bytes(raw_zero[:85])
    return bytes(raw_zero)


def unpack_binary_telemetry_v5(raw: bytes, hmac_key: str = None) -> dict:
    """Validate and unpack 86-byte UsvBinaryTelemetryV5 packet into normalized telemetry dict."""
    if not isinstance(raw, (bytes, bytearray, memoryview)):
        raise ValueError("Binary telemetry must be bytes-like")
    buf = bytes(raw)
    if len(buf) != BINARY_TELE_STRUCT.size:
        raise ValueError(f"Invalid binary telemetry length: {len(buf)} != {BINARY_TELE_STRUCT.size}")
    fields = BINARY_TELE_STRUCT.unpack(buf)
    (
        magic, version, seq, lat1e5, lng1e5,
        ph_x100, tds_ppm, ntu_x10, temp_x10, amp_x100,
        bat_x100, do_x100, roll_x10, pitch_x10, hdg_x10,
        depth_cm, mput_x10, ec_uscm, s3t_x10, spd_x100,
        alt_x10, homed_x10, tgthdg_x10, dist_cm, distl_cm,
        distr_cm, solv_x100, bstv_x100, solw_x10, hw_mask,
        flags2, s3_bflags, bat_mv, stage, alerts,
        wqi, sats, pwrst, adc_fault, ct_bits,
        s3_heap_kb, ph_slope_pct, thermal_max_x10, hmac32, crc8,
    ) = fields

    if magic != BINARY_TELE_MAGIC or version != BINARY_TELE_VERSION:
        raise ValueError(f"Invalid binary header: magic=0x{magic:02X}, version=0x{version:02X}")
    if calc_keyed_crc8_bytes(buf[:85]) != crc8:
        raise ValueError("Binary telemetry CRC-8 mismatch")
    if calc_chem_hmac32(buf[:81], key=hmac_key) != hmac32:
        raise ValueError("Binary telemetry HMAC-32 mismatch")

    lat = round(lat1e5 / 100000.0, 5)
    lng = round(lng1e5 / 100000.0, 5)
    ph = round(ph_x100 / 100.0, 2)
    tds = float(tds_ppm)
    ntu = round(ntu_x10 / 10.0, 1)
    temp = round(temp_x10 / 10.0, 1)
    amp = round(amp_x100 / 100.0, 2)
    bat = round(bat_x100 / 100.0, 2)
    do_val = round(do_x100 / 100.0, 2)
    dist_f = -1.0 if dist_cm == 0xFFFF else float(dist_cm)
    dist_l = -1.0 if distl_cm == 0xFFFF else float(distl_cm)
    dist_r = -1.0 if distr_cm == 0xFFFF else float(distr_cm)
    pos_dists = [v for v in (dist_f, dist_l, dist_r) if v > 0.0]
    dist_min = min(pos_dists) if pos_dists else -1.0
    dep = round(depth_cm / 100.0, 2)
    gps_fix = bool((flags2 & 0x0002) or (sats >= 4 and (abs(lat) > 0.001 or abs(lng) > 0.001)))
    wqi_final = int(wqi) if wqi > 0 else calc_wqi(ph, do_val, tds, ntu, temp)

    return {
        "seq": int(seq),
        "lat": lat,
        "lng": lng,
        "gps_fix": gps_fix,
        "ph": ph,
        "tds": tds,
        "ec": float(ec_uscm),
        "ntu": ntu,
        "temp": temp,
        "amp": amp,
        "bat": bat,
        "batpct": calc_battery_percent(bat),
        "watt": round(bat * amp, 2),
        "do": do_val,
        "roll": round(roll_x10 / 10.0, 1),
        "pitch": round(pitch_x10 / 10.0, 1),
        "hdg": round(hdg_x10 / 10.0, 1),
        "dep": dep,
        "depth": dep,
        "mtmp": round(mput_x10 / 10.0, 1),
        "s3t": round(s3t_x10 / 10.0, 1),
        "spd": round(spd_x100 / 100.0, 2),
        "alt": round(alt_x10 / 10.0, 1),
        "homed": round(homed_x10 / 10.0, 1),
        "tgthdg": round(tgthdg_x10 / 10.0, 1),
        "dist": dist_min,
        "dist_f": dist_f,
        "dist_l": dist_l,
        "dist_r": dist_r,
        "solv": round(solv_x100 / 100.0, 2),
        "bstv": round(bstv_x100 / 100.0, 2),
        "solw": round(solw_x10 / 10.0, 1),
        "hwm": int(hw_mask),
        "flags2": int(flags2),
        "s3_bflags": int(s3_bflags),
        "bat_mv": int(bat_mv),
        "stage": int(stage),
        "alr": int(alerts),
        "wqi": wqi_final,
        "sats": int(sats),
        "pwrst": int(pwrst),
        "adf": int(adc_fault),
        "ct1": 1 if (ct_bits & 0x01) else 0,
        "ct2": 1 if (ct_bits & 0x02) else 0,
        "dr_active": bool(ct_bits & 0x04),
        "has_thermal": bool(ct_bits & 0x08),
        "s3_heap_kb": int(s3_heap_kb),
        "s3_heap": int(s3_heap_kb) * 1024,
        "ph_slope_pct": int(ph_slope_pct),
        "thermal_max_c": round(thermal_max_x10 / 10.0, 1),
        "qcvn": calc_qcvn08_grade(ph, do_val, ntu, tds),
        "qcvn_cls": evaluate_qcvn_status(ph, tds, ntu, temp, do_val, int(adc_fault)),
        "fw": FW_VERSION,
        "proto": 5,
    }


def evaluate_stratification_anomaly(surf: dict, mid: dict, bot: dict) -> dict:
    """Detect thermal inversion and benthic hypoxia across 3-depth water column layers."""
    def _is_valid_layer(layer) -> bool:
        if not isinstance(layer, dict) or not layer:
            return False
        if "v" in layer:
            return bool(layer.get("v"))
        return any(k in layer for k in ("t", "temp", "do", "do_mgl", "ph"))

    if not _is_valid_layer(surf) or not _is_valid_layer(bot):
        return {
            "valid": False,
            "thermal_inversion": False,
            "benthic_hypoxia": False,
            "delta_temp_bot_surf": 0.0,
            "delta_ph_bot_surf": 0.0,
            "delta_do_surf_bot": 0.0,
            "anomalies": [],
        }

    s_temp = safe_float(surf.get("t", surf.get("temp")), 0.0)
    b_temp = safe_float(bot.get("t", bot.get("temp")), 0.0)
    s_ph = safe_float(surf.get("ph"), 0.0)
    b_ph = safe_float(bot.get("ph"), 0.0)
    s_do = safe_float(surf.get("do", surf.get("do_mgl")), 0.0)
    b_do = safe_float(bot.get("do", bot.get("do_mgl")), 0.0)

    d_temp = round(b_temp - s_temp, 2)
    d_ph = round(b_ph - s_ph, 2)
    d_do = round(s_do - b_do, 2)
    thermal_inv = (d_temp > 1.5) or (abs(d_temp) > 4.5)
    hypoxia = (0.1 < b_do < 4.0)
    anomalies = []
    if thermal_inv:
        anomalies.append("THERMAL_INVERSION")
    if hypoxia:
        anomalies.append("BENTHIC_HYPOXIA")

    return {
        "valid": True,
        "thermal_inversion": thermal_inv,
        "benthic_hypoxia": hypoxia,
        "delta_temp_bot_surf": d_temp,
        "delta_ph_bot_surf": d_ph,
        "delta_do_surf_bot": d_do,
        "mid_valid": _is_valid_layer(mid),
        "anomalies": anomalies,
    }


def diagnose_ph_electrode_health(
    v401_mv: float,
    v686_mv: float,
    v918_mv: float,
    temp_c: float = 25.0,
    opamp_gain: float = 1.0,
    v_neutral_mv: float = 2500.0,
) -> dict:
    """Evaluate 3-point pH electrode Nernst slope efficiency (%) and zero-point offset (mV) with optional PH-4502C gain."""
    t_c = safe_float(temp_c, 25.0, 0.0, 60.0)
    gain = safe_float(opamp_gain, 1.0, 0.1, 20.0)
    v_ref = safe_float(v_neutral_mv, 2500.0, 0.0, 5000.0)
    ideal_nernst = 59.16 * ((t_c + 273.15) / 298.15)
    ideal_slope = ideal_nernst * gain
    v401 = safe_float(v401_mv, 0.0)
    v686 = safe_float(v686_mv, v_ref)
    v918 = safe_float(v918_mv, 0.0)
    span_mv = abs(v401 - v918)
    obs_slope = span_mv / 5.17
    slope_pct = max(0.0, min(130.0, (obs_slope / max(40.0, ideal_slope)) * 100.0))
    expected_v686 = v_ref + ((7.00 - 6.86) * ideal_slope if abs(gain - 1.0) > 1e-6 else 0.0)
    zero_offset_mv = v686 - expected_v686
    aging_warn = (slope_pct < 85.0) or (abs(zero_offset_mv) > (55.0 * max(1.0, gain * 0.5)))
    return {
        "slope_pct": round(slope_pct, 2),
        "obs_slope_mv_ph": round(obs_slope, 2),
        "ideal_slope_mv_ph": round(ideal_slope, 2),
        "zero_offset_mv": round(zero_offset_mv, 2),
        "opamp_gain": round(gain, 2),
        "aging_warn": aging_warn,
        "status": "AGING_WARN" if aging_warn else "HEALTHY",
    }


def pack_cam_tft_hdr(
    w: int = CAM_TFT_W,
    h: int = CAM_TFT_H,
    algae_pct: int = 0,
    mud_pct: int = 0,
    oil_pct: int = 0,
    debris_pct: int = 0,
    bright_pct: int = 0,
    ai_class: int = 0,
    flash_duty: int = 0,
    fps_x10: int = 0,
    flags: int = 0,
) -> bytes:
    """Pack 16-byte CamTftFrameHdr with magic 'CAM5' and keyed CRC-8."""
    raw = bytearray(CAM_TFT_HDR_STRUCT.pack(
        CAM_TFT_HDR_MAGIC,
        safe_int(w, CAM_TFT_W, 0, 255),
        safe_int(h, CAM_TFT_H, 0, 255),
        safe_int(algae_pct, 0, 0, 100),
        safe_int(mud_pct, 0, 0, 100),
        safe_int(oil_pct, 0, 0, 100),
        safe_int(debris_pct, 0, 0, 100),
        safe_int(bright_pct, 0, 0, 100),
        safe_int(ai_class, 0, 0, 255),
        safe_int(flash_duty, 0, 0, 255),
        safe_int(fps_x10, 0, 0, 255),
        safe_int(flags, 0, 0, 255),
        0,
    ))
    raw[15] = calc_keyed_crc8_bytes(bytes(raw[:15]))
    return bytes(raw)


def unpack_cam_tft_hdr(raw: bytes) -> dict | None:
    """Validate and unpack 16-byte CamTftFrameHdr ('CAM5' magic + keyed CRC-8)."""
    if not isinstance(raw, (bytes, bytearray, memoryview)):
        return None
    buf = bytes(raw)
    if len(buf) != CAM_TFT_HDR_STRUCT.size:
        return None
    if buf[:4] != CAM_TFT_HDR_MAGIC:
        return None
    if calc_keyed_crc8_bytes(buf[:15]) != buf[15]:
        return None
    (
        magic, w, h, algae_pct, mud_pct, oil_pct, debris_pct,
        bright_pct, ai_class, flash_duty, fps_x10, flags, crc8,
    ) = CAM_TFT_HDR_STRUCT.unpack(buf)
    return {
        "magic": magic.decode("ascii", errors="replace"),
        "w": int(w),
        "h": int(h),
        "algae_pct": int(algae_pct),
        "mud_pct": int(mud_pct),
        "oil_pct": int(oil_pct),
        "debris_pct": int(debris_pct),
        "bright_pct": int(bright_pct),
        "ai_class": int(ai_class),
        "label": CAM_AI_LABELS.get(int(ai_class), "NUOC SACH"),
        "flash_duty": int(flash_duty),
        "fps_x10": int(fps_x10),
        "flags": int(flags),
        "underwater": bool(flags & 0x01),
        "auto_flash": bool(flags & 0x02),
        "anomaly": bool(flags & 0x04),
        "person_detected": bool(flags & 0x08) or (int(ai_class) == 5),
        "crc8": int(crc8),
    }
