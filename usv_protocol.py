#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Shared USV ChemStation AI protocol, QCVN 08:2023 water analytics, and atomic CSV/JSON I/O."""

import csv
import datetime as dt
import json
import math
import os
import re
import secrets
import tempfile
import threading
import time

FW_VERSION = "5.0-SOLAR-SONAR-PRO"
CRC_SALT = 0xA7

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
    "Sonar", "Solar", "Boost",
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


def calc_keyed_crc8(data: str, salt: int = CRC_SALT) -> int:
    """Keyed CRC-8 (poly 0x31, init salt 0xA7) matching C++ firmware."""
    crc = salt & 0xFF
    for ch in data.encode("utf-8", "ignore"):
        crc ^= ch
        for _ in range(8):
            if crc & 0x80:
                crc = ((crc << 1) ^ 0x31) & 0xFF
            else:
                crc = (crc << 1) & 0xFF
    return crc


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
    """Estimate dissolved oxygen DO (mg/L) via salinity-compensated Henry's Law."""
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


def calc_wqi(ph: float, do_mgl: float, tds: float, ntu: float, temp_c: float) -> int:
    """Compute VN-WQI (0..100) matching calcWaterQualityIndex() in include/usv_common.h."""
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
    return max(10, min(100, int(round(total / w_sum))))


def calc_qcvn08_grade(ph: float, do_val: float, ntu: float, tds: float) -> str:
    """Worst-parameter classification per QCVN 08:2023/BTNMT (A/B/C/D/--)."""
    ph = float(ph or 0.0)
    do_val = float(do_val or 0.0)
    ntu = float(ntu or 0.0)
    tds = float(tds or 0.0)
    if ph <= 0.1 and tds <= 0.1 and ntu <= 0.1 and do_val <= 0.1:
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
    if ntu > 0.1:
        if ntu > 100.0:
            bump("D")
        elif ntu > 50.0:
            bump("C")
        elif ntu > 20.0:
            bump("B")
    if tds > 0.1:
        if tds > 1200.0:
            bump("D")
        elif tds > 750.0:
            bump("C")
        elif tds > 450.0:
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
    labels = {
        "A": "MỨC A: TỐT (Sinh hoạt QCVN 08:2023)",
        "B": "MỨC B: TRUNG BÌNH (Thủy sản / Nông nghiệp)",
        "C": "MỨC C: XẤU (Giao thông thủy)",
        "D": "MỨC D: Ô NHIỄM NẶNG (Vượt chuẩn QCVN!)",
    }
    return labels.get(grade, "CHƯA ĐO")


def hw_summary(mask):
    """Decode 14-bit hardware health bitmask."""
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


def rotate_csv_if_needed(csv_path: str, max_bytes: int = 10 * 1024 * 1024, backups: int = 3):
    """Rotate CSV file when it exceeds max_bytes."""
    if not csv_path or not os.path.exists(csv_path):
        return
    try:
        if os.path.getsize(csv_path) < max_bytes:
            return
        for idx in range(backups, 0, -1):
            src = f"{csv_path}.{idx - 1}" if idx > 1 else csv_path
            dst = f"{csv_path}.{idx}"
            if os.path.exists(src):
                if os.path.exists(dst):
                    try:
                        os.remove(dst)
                    except OSError:
                        pass
                try:
                    os.replace(src, dst)
                except OSError:
                    pass
    except OSError:
        pass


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
        nguon,
        d.get("fw") or FW_VERSION,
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
