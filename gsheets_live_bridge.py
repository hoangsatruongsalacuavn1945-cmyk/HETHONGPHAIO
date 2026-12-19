#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
============================================================================
CHEMSTATION AI v4.2 - CẦU NỐI SERIAL -> GOOGLE SHEETS (LIVE BRIDGE)
============================================================================
Đọc gói telemetry "USV:..." (và bảng 3 tầng "PRF:...") do Trạm Bờ in ra
cổng USB Serial, kiểm tra CRC-8, rồi đẩy lên Google Apps Script Web App.

Cài đặt:
    pip install pyserial

Ví dụ:
    python gsheets_live_bridge.py --url "https://script.google.com/macros/s/XXXX/exec"
    python gsheets_live_bridge.py --port COM11 --url "..." --interval 5
    python gsheets_live_bridge.py --list-ports
    python gsheets_live_bridge.py --url "..." --once --verbose

Ghi chú:
  - Không dùng shell=True, không hard-code cổng COM.
  - Tự dò cổng ESP32 (CP210x / CH340 / CH9102 / USB-Serial).
  - Khi mất kết nối: tự mở lại cổng với backoff.
  - Khi upload lỗi: ghi CSV dự phòng (--csv) để không mất dữ liệu.
============================================================================
"""

import argparse
import collections
import datetime as dt
import http.client
import json
import logging
from logging.handlers import RotatingFileHandler
import os
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

from usv_protocol import (
    FIELDS,
    FW_VERSION,
    HW_NAMES,
    append_csv_row,
    atomic_write_json,
    build_csv_row_from_dict,
    calc_battery_percent as battery_percent,
    calc_wqi,
    estimate_virtual_do,
    evaluate_qcvn_status,
    hw_summary,
    load_or_create_local_admin_token,
    safe_float,
    safe_int,
    to_float,
    to_int,
    unpack_binary_telemetry_v5,
    verify_crc8,
)

try:
    import serial
    from serial.tools import list_ports
except ImportError:  # pragma: no cover
    print("Thieu thu vien pyserial. Cai dat: pip install pyserial", file=sys.stderr)
    sys.exit(2)

try:
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
except Exception:
    pass

DEFAULT_SPREADSHEET_ID = os.environ.get("USV_SPREADSHEET_ID", "").strip()
BASE_DIR = os.path.dirname(os.path.abspath(__file__))
GCS_CFG_PATH = os.path.join(BASE_DIR, "gcs_local_config.json")
GCS_ADMIN_TOKEN = load_or_create_local_admin_token(GCS_CFG_PATH)

log = logging.getLogger("bridge")


def _get_gsheet_api_token() -> str:
    env_tok = os.environ.get("GSHEET_API_TOKEN", "").strip()
    if env_tok:
        return env_tok
    if os.path.exists(GCS_CFG_PATH):
        try:
            with open(GCS_CFG_PATH, "r", encoding="utf-8") as fh:
                loaded = json.load(fh)
            if isinstance(loaded, dict):
                return str(loaded.get("api_token") or "").strip()
        except Exception:
            pass
    return ""


# ===========================================================================
# TIỆN ÍCH
# ===========================================================================
def fmt(value, digits, unit=""):
    return "--" if value is None else f"{value:.{digits}f}{unit}"


# ===========================================================================
# DÒ CỔNG SERIAL
# ===========================================================================
PORT_HINTS = (
    "cp210", "ch340", "ch341", "ch343", "ch910", "usb serial", "usb-serial",
    "silicon labs", "espressif", "wch", "ftdi", "uart", "enhanced",
)


def list_serial_ports():
    return list(list_ports.comports())


def print_ports():
    ports = list_serial_ports()
    if not ports:
        print("Không tìm thấy cổng COM nào. Kiểm tra cáp USB / driver CP210x-CH340.")
        return
    print(f"Tìm thấy {len(ports)} cổng:")
    for p in ports:
        print(f"  {p.device:10s} | {p.description}")


def detect_ports(preferred=None):
    """Trả về danh sách cổng theo thứ tự ưu tiên (ESP32/USB-Serial trước)."""
    if preferred:
        return [preferred]

    ports = list_serial_ports()
    if not ports:
        return []

    filtered = [
        p for p in ports
        if "bluetooth" not in (p.description or "").lower() and "bth" not in (p.hwid or "").lower()
    ]
    if not filtered:
        return []

    def rank(p):
        desc = f"{p.description or ''} {p.manufacturer or ''} {p.hwid or ''}".lower()
        if any(k in desc for k in ("1a86:7523", "10c4:ea60", "cp210", "ch340", "ch341", "ch343", "ch910", "ftdi")):
            return (0, p.device)
        if "303a:1001" in desc or "usb jtag" in desc:
            return (2, p.device)
        is_usb = any(k in desc for k in PORT_HINTS)
        return (1 if is_usb else 3, p.device)

    return [p.device for p in sorted(filtered, key=rank)]


# ===========================================================================
# ĐỌC & PHÂN TÍCH GÓI TIN
# ===========================================================================
USV_RE = re.compile(r"USV:([^*\r\n]+)(?:\*([0-9A-Fa-f]{2}))?")
PRF_RE = re.compile(r"PRF:([^*\r\n]+)(?:\*([0-9A-Fa-f]{2}))?")
ENV_RE = re.compile(r"ENV:([^*\r\n]+)(?:\*([0-9A-Fa-f]{2}))?")
BIN_RE = re.compile(r"BIN:([0-9A-Fa-f]{172})\b")
RSSI_RE = re.compile(r"RSSI:\s*(-?\d+)")
SNR_RE = re.compile(r"SNR:\s*(-?\d+(?:\.\d+)?)")


def verify_crc(payload, crc_hex, prefix="USV:"):
    return verify_crc8(payload, crc_hex, prefix=prefix)


def parse_env(payload):
    parts = [p.strip() for p in payload.split(",")]
    if len(parts) < 5:
        return None
    if len(parts) >= 13:
        eflags = to_int(parts[12], 0)
        dht_ok = bool(eflags & 0x01)
        sr04_ok = bool(eflags & 0x02)
        lidar_ok = bool(eflags & 0x08) or to_float(parts[6], 0.0) > 0.2
        return {
            "air_temp": to_float(parts[0], 0.0) if dht_ok else 0.0,
            "air_hum": to_float(parts[1], 0.0) if dht_ok else 0.0,
            "dew_point": to_float(parts[2], 0.0) if dht_ok else 0.0,
            "hcsr04_cm": to_float(parts[3], -1.0) if sr04_ok else -1.0,
            "sonar_f_cm": to_float(parts[4], -1.0),
            "lidar_cm": to_float(parts[5], -1.0) if lidar_ok else -1.0,
            "lidar_hz": to_float(parts[6], 0.0) if lidar_ok else 0.0,
            "ads_mask": to_int(parts[7], 0),
            "lidar_pwm": to_int(parts[13], 180) if len(parts) >= 14 and parts[13] != "" else 180,
        }
    return {
        "air_temp": to_float(parts[0], 0.0),
        "air_hum": to_float(parts[1], 0.0),
        "dew_point": to_float(parts[2], 0.0),
        "hcsr04_cm": to_float(parts[3], -1.0),
        "lidar_cm": to_float(parts[4], -1.0),
        "lidar_hz": to_float(parts[5], 0.0) if len(parts) > 5 else 0.0,
    }


def parse_bin_hex(hex_str):
    try:
        raw = bytes.fromhex(hex_str.strip())
        data = unpack_binary_telemetry_v5(raw)
    except ValueError:
        return None
    if not data:
        return None
    # Synchronize short binary keys (hwm/alr/adf/tgthdg/dist_l/dist_r) to canonical aliases
    from usv_protocol import normalize_telemetry_keys
    normalize_telemetry_keys(data)
    if safe_int(data.get("wqi"), 0) <= 0 and (safe_int(data.get("hw", data.get("hwm", 0)), 0) & 0x01 or safe_float(data.get("ph"), 0.0) > 0.1):
        do_v = safe_float(data.get("do"), 0.0)
        if do_v <= 0.0:
            do_v = estimate_virtual_do(data.get("temp", 25.0), data.get("tds", 0.0), data.get("ph", 7.0), data.get("ntu", 0.0))
        data["wqi"] = calc_wqi(data.get("ph", 7.0), do_v, data.get("tds", 0.0), data.get("ntu", 0.0), data.get("temp", 25.0))
    return data


def parse_usv(payload):
    parts = payload.split(",")
    if len(parts) < 24:
        return None

    data = {}
    for i, name in enumerate(FIELDS):
        raw = parts[i] if i < len(parts) else ""
        if name in ("lat", "lng"):
            data[name] = to_float(raw, 0.0)
        elif name in ("dist", "distL", "distR"):
            data[name] = to_float(raw, -1.0)
        elif name in ("ct1", "ct2", "stage", "alerts", "seq", "hw", "wqi",
                      "adcFault", "sats", "flags2", "pwrst",
                      "ph_mv", "tds_mv", "ntu_mv", "acs_mv", "bat_mv", "s3_heap_kb", "s3_bflags"):
            data[name] = to_int(raw, 0)
        else:
            data[name] = to_float(raw, 0.0)

    data["field_count"] = len(parts)
    if len(parts) > 45:
        data["ph_slope_pct"] = to_int(parts[45], 100)
    if len(parts) > 46:
        data["thermal_max_c"] = to_float(parts[46], 0.0)
    if len(parts) > 47:
        data["ct_bits"] = to_int(parts[47], 0)
    if safe_int(data.get("wqi"), 0) <= 0 and ((safe_int(data.get("hw"), 0) & 0x01) or data.get("ph", 0.0) > 0.1):
        do_v = data.get("do", 0.0)
        if do_v <= 0.0:
            do_v = estimate_virtual_do(data.get("temp", 25.0), data.get("tds", 0.0), data.get("ph", 7.0), data.get("ntu", 0.0))
        data["wqi"] = calc_wqi(data.get("ph", 7.0), do_v, data.get("tds", 0.0), data.get("ntu", 0.0), data.get("temp", 25.0))
    return data


def parse_prf(payload):
    layers = payload.split(";")
    if len(layers) < 3:
        return None
    out = {}
    keys = ["ph", "tds", "ntu", "t"]
    for idx, layer in enumerate(layers[:3], start=1):
        vals = layer.split(",")
        if len(vals) < 4:
            return None
        for k, v in zip(keys, vals[:4]):
            out[f"{k}{idx}"] = to_float(v, 0.0)
        out[f"temp{idx}"] = out[f"t{idx}"]
        if len(vals) >= 5:
            out[f"do{idx}"] = to_float(vals[4], 0.0)
        else:
            out[f"do{idx}"] = estimate_virtual_do(out[f"t{idx}"], out[f"tds{idx}"], out[f"ph{idx}"], out[f"ntu{idx}"])
        out[f"wqi{idx}"] = calc_wqi(out[f"ph{idx}"], out[f"do{idx}"], out[f"tds{idx}"], out[f"ntu{idx}"], out[f"t{idx}"])
    return out


# ===========================================================================
# ĐÁNH GIÁ CHẤT LƯỢNG NƯỚC (QCVN 08:2023/BTNMT)
# ===========================================================================
def evaluate_water(d):
    return evaluate_qcvn_status(
        d.get("ph", 0.0),
        d.get("tds", 0.0),
        d.get("ntu", 0.0),
        d.get("temp", 0.0),
        d.get("do", 0.0),
        d.get("adcFault", 0),
    )


# ===========================================================================
# TẠO PAYLOAD / QUERY / DÒNG CSV
# ===========================================================================
def build_tele_payload(d, src):
    """Build normalized telemetry dict matching Google Apps Script contract."""
    hw_text, hw_cnt, missing = hw_summary(d.get("hw"))
    qcvn = evaluate_water(d)
    alarm = 1 if (d.get("alerts") or 0) else 0

    watt = None
    if d.get("bat") is not None and d.get("amp") is not None:
        watt = round(d["bat"] * d["amp"], 2)

    hw_pct = (hw_cnt * 100 // len(HW_NAMES)) if d.get("hw") is not None else None

    params = {
        "mode": "tele",
        "seq": d.get("seq"),
        "time": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "ph": d.get("ph"),
        "do": d.get("do"),
        "tds": d.get("tds"),
        "ec": d.get("ec"),
        "ntu": d.get("ntu"),
        "temp": d.get("temp"),
        "dep": d.get("depth"),
        "watt": watt,
        "amp": d.get("amp"),
        "bat": d.get("bat"),
        "roll": d.get("roll"),
        "pitch": d.get("pitch"),
        "hdg": d.get("hdg"),
        "lat": d.get("lat"),
        "lng": d.get("lng"),
        "sats": d.get("sats"),
        "spd": d.get("spd"),
        "alt": d.get("alt"),
        "homed": d.get("homed"),
        "tgthdg": d.get("tgtHdg"),
        "flags2": d.get("flags2"),
        "dist": d.get("dist", -1.0),
        "dist_f": d.get("dist", -1.0),
        "dist_l": d.get("distL", -1.0),
        "dist_r": d.get("distR", -1.0),
        "solv": d.get("solv"),
        "bstv": d.get("bstv"),
        "solw": d.get("solw"),
        "samp": d.get("samp"),
        "pwrst": d.get("pwrst"),
        "rssi": d.get("rssi", ""),
        "snr": d.get("snr", ""),
        "hw": hw_pct,
        "hwm": d.get("hw"),
        "alr": d.get("alerts"),
        "adf": d.get("adcFault", 0),
        "wqi": d.get("wqi"),
        "alarm": alarm,
        "src": src,
        "fw": FW_VERSION,
    }
    clean = {k: v for k, v in params.items() if v is not None}
    return clean, hw_text, missing, qcvn, watt


def build_tele_query(d, src):
    clean, hw_text, missing, qcvn, watt = build_tele_payload(d, src)
    return urllib.parse.urlencode(clean, doseq=False), hw_text, missing, qcvn, watt


def build_profile_query(p, src):
    params = {"mode": "profile", "src": src, "fw": FW_VERSION}
    for k in ("ph1", "tds1", "ntu1", "t1", "do1",
              "ph2", "tds2", "ntu2", "t2", "do2",
              "ph3", "tds3", "ntu3", "t3", "do3"):
        if p.get(k) is not None:
            params[k] = p[k]
    return urllib.parse.urlencode(params)


def build_csv_row(d, src):
    return build_csv_row_from_dict(d, src=src)


# ===========================================================================
# UPLOAD
# ===========================================================================
class Uploader:
    def __init__(self, url, spreadsheet_id, csv_path, retries=3, timeout=15):
        self.url = url
        self.spreadsheet_id = spreadsheet_id
        self.csv_path = csv_path
        self.retries = retries
        self.timeout = timeout
        self.ok_count = 0
        self.fail_count = 0
        self._csv_ready = False
        self.retry_queue = collections.deque(maxlen=500)
        base_dir = os.path.dirname(os.path.abspath(csv_path)) if csv_path else os.getcwd()
        self.retry_queue_path = os.path.join(base_dir, "gsheets_retry_queue.json")
        self._load_retry_queue()

    def _load_retry_queue(self):
        """B-04: Khôi phục hàng đợi Retry từ đĩa cứng nếu phiên trước bị tắt đột ngột."""
        if not os.path.exists(self.retry_queue_path):
            return
        try:
            with open(self.retry_queue_path, "r", encoding="utf-8") as f:
                items = json.load(f)
            if isinstance(items, list):
                for item in items[-500:]:
                    if isinstance(item, dict):
                        self.retry_queue.append(item)
                if self.retry_queue:
                    log.info("Đã khôi phục %d gói tin chờ gửi từ %s", len(self.retry_queue), self.retry_queue_path)
        except Exception as exc:
            log.warning("Không đọc được file hàng đợi Retry (%s): %s", self.retry_queue_path, exc)

    def _save_retry_queue(self):
        """B-04: Lưu bền vững hàng đợi Retry nguyên tử xuống đĩa cứng (gsheets_retry_queue.json)."""
        if not atomic_write_json(self.retry_queue_path, list(self.retry_queue)):
            log.warning("Không ghi được file hàng đợi Retry (%s)", self.retry_queue_path)

    def post_json(self, payload_dict):
        """Gửi JSON POST trực tiếp tới Apps Script Web App. Hỗ trợ batch và retry queue."""
        clean_url = str(self.url or "").strip()
        if not clean_url or "YOUR_SCRIPT_ID" in clean_url or not clean_url.startswith("https://") or "\r" in clean_url or "\n" in clean_url:
            return False
        body_payload = dict(payload_dict)
        api_token = _get_gsheet_api_token()
        if api_token and "token" not in body_payload:
            body_payload["token"] = api_token
        last_err = None
        for attempt in range(1, self.retries + 1):
            try:
                data_bytes = json.dumps(body_payload, default=str).encode("utf-8")
                req = urllib.request.Request(
                    self.url,
                    data=data_bytes,
                    headers={
                        "Content-Type": "application/json",
                        "User-Agent": f"ChemStationBridge/{FW_VERSION}",
                    },
                    method="POST"
                )
                with urllib.request.urlopen(req, timeout=self.timeout) as resp:
                    body = resp.read(400).decode("utf-8", "ignore")
                    if resp.status == 200 and body.strip().startswith("OK"):
                        self.ok_count += 1
                        self.flush_retry_queue()
                        return True
                    last_err = f"HTTP {resp.status}: {body[:120]}"
            except (urllib.error.URLError, urllib.error.HTTPError, http.client.HTTPException, TimeoutError, OSError) as exc:
                last_err = str(exc)
            if attempt < self.retries:
                time.sleep(min(2 ** attempt, 4))
        self.fail_count += 1
        self.retry_queue.append(payload_dict)
        self._save_retry_queue()
        log.warning("Lỗi gửi HTTP tới Web App: %s. Đã lưu vào hàng đợi Retry (%d gói).", last_err, len(self.retry_queue))
        return False

    def flush_retry_queue(self):
        """Xả tối đa 3 gói tin cũ mỗi lượt trong hàng đợi Retry (timeout <=6s, tách mode=profile và mode=batch)."""
        if not self.retry_queue or not self.url:
            return
        items = []
        while self.retry_queue and len(items) < 3:
            items.append(self.retry_queue.popleft())

        flush_timeout = min(self.timeout, 6)
        api_token = _get_gsheet_api_token()
        profile_items = [it for it in items if isinstance(it, dict) and it.get("mode") == "profile"]
        tele_batch = [it for it in items if not (isinstance(it, dict) and it.get("mode") == "profile")]
        requeue_items = []

        for prof_item in profile_items:
            try:
                prof_body = dict(prof_item)
                if api_token and "token" not in prof_body:
                    prof_body["token"] = api_token
                req = urllib.request.Request(
                    self.url,
                    data=json.dumps(prof_body, default=str).encode("utf-8"),
                    headers={
                        "Content-Type": "application/json",
                        "User-Agent": f"ChemStationBridge/{FW_VERSION}",
                    },
                    method="POST",
                )
                with urllib.request.urlopen(req, timeout=flush_timeout) as resp:
                    body = resp.read(200).decode("utf-8", "ignore")
                    if not (resp.status == 200 and body.strip().startswith("OK")):
                        requeue_items.append(prof_item)
            except Exception:
                requeue_items.append(prof_item)

        if tele_batch:
            try:
                payload = {"mode": "batch", "batch": tele_batch}
                if api_token:
                    payload["token"] = api_token
                data_bytes = json.dumps(payload, default=str).encode("utf-8")
                req = urllib.request.Request(
                    self.url,
                    data=data_bytes,
                    headers={
                        "Content-Type": "application/json",
                        "User-Agent": f"ChemStationBridge/{FW_VERSION}",
                    },
                    method="POST"
                )
                with urllib.request.urlopen(req, timeout=flush_timeout) as resp:
                    body = resp.read(200).decode("utf-8", "ignore")
                    if resp.status == 200 and "OK_BATCH" in body:
                        log.info("Đã xả thành công %d gói tin trong hàng đợi Retry lên Google Sheets!", len(tele_batch))
                    else:
                        requeue_items.extend(tele_batch)
            except Exception:
                requeue_items.extend(tele_batch)

        for item in reversed(requeue_items):
            self.retry_queue.appendleft(item)
        self._save_retry_queue()

    def send(self, query):
        """Gửi GET tới Apps Script (tương thích ngược)."""
        if not self.url or "YOUR_SCRIPT_ID" in self.url:
            return False
        full_url = self.url + ("&" if "?" in self.url else "?") + query
        last_err = None
        for attempt in range(1, self.retries + 1):
            try:
                req = urllib.request.Request(
                    full_url,
                    headers={"User-Agent": f"ChemStationBridge/{FW_VERSION}"},
                )
                with urllib.request.urlopen(req, timeout=self.timeout) as resp:
                    body = resp.read(400).decode("utf-8", "ignore")
                    if resp.status == 200 and body.strip().startswith("OK"):
                        self.ok_count += 1
                        return True
                    last_err = f"HTTP {resp.status}: {body[:120]}"
            except (urllib.error.URLError, urllib.error.HTTPError, http.client.HTTPException, TimeoutError, OSError) as exc:
                last_err = str(exc)
            if attempt < self.retries:
                time.sleep(min(2 ** attempt, 8))
        self.fail_count += 1
        log.debug("Lỗi GET tới Web App: %s", last_err)
        return False

    def append_csv(self, row):
        if not self.csv_path:
            return
        if not append_csv_row(self.csv_path, row, max_bytes=10 * 1024 * 1024, backups=3):
            log.error("Không ghi được CSV %s", self.csv_path)


# ===========================================================================
# SERIAL LINK
# ===========================================================================
def _is_local_gcs_alive():
    """Return True if local gcs_web_server.py is reachable on 127.0.0.1:8080/api/health."""
    try:
        req = urllib.request.Request("http://127.0.0.1:8080/api/health")
        with urllib.request.urlopen(req, timeout=0.35) as resp:
            return resp.status == 200
    except Exception:
        return False


def _get_gcs_diag_serial_port():
    """Query local gcs_web_server.py /api/diag for its currently active serial_port."""
    try:
        req = urllib.request.Request("http://127.0.0.1:8080/api/diag")
        with urllib.request.urlopen(req, timeout=0.4) as resp:
            if resp.status == 200:
                diag = json.loads(resp.read().decode("utf-8", "ignore"))
                if isinstance(diag, dict):
                    return str(diag.get("serial_port") or "").strip()
    except Exception:
        pass
    return ""


class SerialLink:
    def __init__(self, ports, baud, read_timeout=1.0, explicit_port=False):
        self.ports = ports
        self.explicit_port = explicit_port
        self.baud = baud
        self.read_timeout = read_timeout
        self.ser = None
        self.port = None
        self.backoff = 1.0
        self._http_queue = collections.deque(maxlen=1000)
        self._http_since = 0
        self._last_probe_mono = 0.0

    def open(self):
        # Ưu tiên kiểm tra xem gcs_web_server.py đã mở cổng GCS chưa (tránh mở nhầm cổng Phao)
        candidate_ports = list(self.ports) if self.explicit_port else detect_ports()
        if _is_local_gcs_alive():
            if not self.explicit_port:
                return False
            diag_port = _get_gcs_diag_serial_port()
            if diag_port and diag_port.upper() != "AUTO":
                candidate_ports = [p for p in candidate_ports if p.upper() != diag_port.upper()]
                if not candidate_ports:
                    return False
        for port in candidate_ports:
            try:
                ser = serial.Serial()
                ser.port = port
                ser.baudrate = self.baud
                ser.timeout = self.read_timeout
                ser.write_timeout = 1
                ser.dtr = False
                ser.rts = False
                ser.open()
                self.ser = ser
                self.port = port
                self.backoff = 1.0
                log.info("Đã mở cổng %s @ %d baud", port, self.baud)
                return True
            except (serial.SerialException, OSError) as exc:
                log.debug("Không mở được %s: %s", port, exc)
                if self.explicit_port and ("PermissionError" in str(exc) or "Access is denied" in str(exc)):
                    break
        return False

    def close(self):
        if self.ser is not None:
            try:
                self.ser.close()
            except Exception:
                pass
        self.ser = None
        self.port = None

    def ensure_open(self):
        if self.ser is not None and self.ser.is_open:
            return True
        self.close()
        while not self.open():
            log.warning("Không tìm thấy cổng Serial. Thử lại sau %.0fs...", self.backoff)
            time.sleep(self.backoff)
            self.backoff = min(self.backoff * 2, 30.0)
        return True

    def readline(self):
        if self.ser is None or not self.ser.is_open:
            if self._http_queue:
                return self._http_queue.popleft()
            now_m = time.monotonic()
            opened = False
            if (now_m - self._last_probe_mono) >= 5.0:
                self._last_probe_mono = now_m
                opened = self.open()
            if not opened:
                # Nếu cổng COM đang được giữ bởi gcs_web_server.py, đọc chia sẻ qua HTTP /api/raw_line
                try:
                    global GCS_ADMIN_TOKEN
                    url = f"http://127.0.0.1:8080/api/raw_line?since={self._http_since}"
                    req = urllib.request.Request(url, headers={"X-GCS-Token": GCS_ADMIN_TOKEN})
                    with urllib.request.urlopen(req, timeout=0.6) as resp:
                        data = json.loads(resp.read().decode("utf-8", "ignore"))
                        self.backoff = 1.0
                        max_id = safe_int(data.get("max_id"), 0)
                        if max_id < self._http_since:
                            self._http_since = 0
                        lines = data.get("lines", [])
                        if lines:
                            if lines[-1]["id"] < self._http_since:
                                self._http_since = 0
                            self._http_since = lines[-1]["id"]
                            self.port = lines[-1].get("port", "SHARED-HTTP")
                            for item in lines:
                                self._http_queue.append(item["line"])
                    if self._http_queue:
                        return self._http_queue.popleft()
                    time.sleep(0.25)
                    return ""
                except urllib.error.HTTPError as http_exc:
                    if http_exc.code == 401:
                        GCS_ADMIN_TOKEN = load_or_create_local_admin_token(GCS_CFG_PATH)
                    time.sleep(1.0)
                    return ""
                except Exception:
                    log.warning("Không tìm thấy cổng Serial (hoặc đang bận). Thử lại sau %.0fs...", self.backoff)
                    time.sleep(self.backoff)
                    self.backoff = min(self.backoff * 2, 10.0)
                    return ""
        try:
            raw = self.ser.readline()
            if not raw:
                return ""
            return raw.decode("utf-8", "ignore").strip()
        except (serial.SerialException, OSError) as exc:
            log.warning("Lỗi đọc Serial (%s): %s", self.port, exc)
            self.close()
            return ""


# ===========================================================================
# CHƯƠNG TRÌNH CHÍNH
# ===========================================================================

DEFAULT_DISCORD_WEBHOOK = os.environ.get("DISCORD_WEBHOOK_URL", "")

def send_discord_report(data, src="LoRa", webhook_url=DEFAULT_DISCORD_WEBHOOK, spreadsheet_id=DEFAULT_SPREADSHEET_ID):
    if not webhook_url or not (
        webhook_url.startswith("https://discord.com/api/webhooks/")
        or webhook_url.startswith("https://discordapp.com/api/webhooks/")
    ):
        return False

    seq = safe_int(data.get("seq"), 0)
    ph = safe_float(data.get("ph"), 0.0)
    do_mgl = safe_float(data.get("do"), 0.0)
    tds = safe_float(data.get("tds"), 0.0)
    ec = safe_float(data.get("ec"), 0.0)
    ntu = safe_float(data.get("ntu"), 0.0)
    temp = safe_float(data.get("temp"), 0.0)
    bat = safe_float(data.get("bat"), 0.0)
    amp = safe_float(data.get("amp"), 0.0)
    watt = bat * amp
    roll = safe_float(data.get("roll"), 0.0)
    pitch = safe_float(data.get("pitch"), 0.0)
    hdg = safe_float(data.get("hdg"), 0.0)
    depth = safe_float(data.get("depth"), 0.0)
    sats = safe_int(data.get("sats"), 0)
    spd = safe_float(data.get("spd"), 0.0)
    lat = safe_float(data.get("lat"), 0.0)
    lng = safe_float(data.get("lng"), 0.0)
    wqi = safe_int(data.get("wqi"), 0)
    rssi = safe_int(data.get("rssi"), 0)
    snr = safe_float(data.get("snr"), 0.0)
    s3_temp = safe_float(data.get("s3ChipT"), 0.0)
    # Telemetry chỉ có 1 trường bitmask tên "hw"; hỗ trợ cả khoá "hwm" nếu nguồn khác gửi.
    hwm = safe_int(data.get("hwm", data.get("hw", 0)), 0)

    bat_pct = battery_percent(bat)

    if wqi >= 75:
        wqi_status = "🟢 MỨC A: RẤT TỐT (Nước cấp sinh hoạt)"
        embed_color = 0x06D6A0
    elif wqi >= 50:
        wqi_status = "🟡 MỨC B: TRUNG BÌNH (Bảo tồn thủy sinh)"
        embed_color = 0xFFD166
    elif wqi > 0:
        wqi_status = "🔴 MỨC C: Ô NHIỄM (Cần xử lý)"
        embed_color = 0xFF4757
    else:
        wqi_status = "⚪ Đang hiệu chuẩn cảm biến"
        embed_color = 0x00F5D4

    hw_names = HW_NAMES
    ok_count = sum(1 for i in range(len(hw_names)) if (hwm & (1 << i)))
    missing = [hw_names[i] for i in range(len(hw_names)) if not (hwm & (1 << i))]
    hw_str = f"**{ok_count}/{len(hw_names)} OK**" + (f" (Thiếu: {', '.join(missing)})" if missing else "")
    dist_f = safe_float(data.get("dist"), -1.0)
    dist_l = safe_float(data.get("distL"), -1.0)
    dist_r = safe_float(data.get("distR"), -1.0)
    pos_d = [v for v in (dist_f, dist_l, dist_r) if v > 0.0]
    dist_cm = min(pos_d) if pos_d else -1.0
    if dist_l >= 0 or dist_r >= 0:
        dist_label = f"{dist_cm:.0f} cm (T:{max(0.0, dist_f):.0f}/Tr:{max(0.0, dist_l):.0f}/P:{max(0.0, dist_r):.0f})" if dist_cm >= 0 else "--"
    else:
        dist_label = f"{dist_cm:.0f} cm" if dist_cm >= 0 else "--"
    sol_v = safe_float(data.get("solv"), 0.0)
    bst_v = safe_float(data.get("bstv"), 0.0)
    sol_w = safe_float(data.get("solw"), 0.0)

    payload = {
        "username": "USV ChemStation AI - Quan Trắc 3D",
        "avatar_url": "https://raw.githubusercontent.com/FortAwesome/Font-Awesome/master/svgs/solid/water.svg",
        "embeds": [{
            "title": f"🌊 BÁO CÁO QUAN TRẮC USV AQUA-TACTICAL | GÓI #{seq}",
            "description": f"**Trạng thái:** {wqi_status}\n**Kênh truyền:** {src} (RSSI: {rssi} dBm, SNR: {snr:.1f} dB)",
            "color": embed_color,
            "fields": [
                {
                    "name": "🧪 CHỈ SỐ NƯỚC THỰC TẾ",
                    "value": f"• **Độ pH:** `{ph:.2f}`\n• **Oxy hòa tan (DO):** `{do_mgl:.2f} mg/L`\n• **Khoáng TDS:** `{tds:.0f} ppm` (EC: `{ec:.0f} µS/cm`)\n• **Độ đục NTU:** `{ntu:.0f} NTU`\n• **Nhiệt độ nước:** `{temp:.1f}°C` (S3 Chip: `{s3_temp:.0f}°C`)",
                    "inline": True
                },
                {
                    "name": "⚡ NĂNG LƯỢNG, SOLAR & TĂNG ÁP",
                    "value": f"• **Điện áp:** `{bat:.2f} V` ({bat_pct}%)\n• **Dòng tải:** `{amp:.2f} A` | **Tải:** `{watt:.1f} W`\n• **Solar:** `{sol_v:.1f} V` / `{sol_w:.1f} W` | **Boost:** `{bst_v:.1f} V`\n• **Độ sâu tời:** `{depth:.2f} m` | **LiDAR/JSN:** `{dist_label}`",
                    "inline": True
                },
                {
                    "name": "🧭 HẢI TRÌNH & GÓC NGHIÊNG THÂN TÀU",
                    "value": f"• **Góc nghiêng:** `Roll: {roll:+.1f}°` | `Pitch: {pitch:+.1f}°`\n• **Hướng mũi La bàn:** `{hdg:.0f}°`\n• **Vận tốc GPS:** `{spd:.1f} km/h` ({sats} vệ tinh)\n• **Tọa độ:** `{lat:.5f}°N, {lng:.5f}°E`",
                    "inline": False
                },
                {
                    "name": f"🛠️ KIỂM ĐỊNH PHẦN CỨNG {len(hw_names)} LINH KIỆN",
                    "value": hw_str,
                    "inline": True
                },
                {
                    "name": "🔗 TRUY CẬP TRỰC TIẾP",
                    "value": f"[🌐 **Xem Bản Đồ 3D WebGL Lòng Hồ**](http://192.168.4.1/3d)\n[📊 **Mở Bảng Tính Google Sheets**](https://docs.google.com/spreadsheets/d/{spreadsheet_id or DEFAULT_SPREADSHEET_ID}/edit)",
                    "inline": True
                }
            ],
            "footer": {
                "text": "USV ChemStation AI v5.0-SOLAR-SONAR-PRO • Hệ Thống Quan Trắc Tự Hành Đa Tầng"
            },
            "timestamp": dt.datetime.now(dt.timezone.utc).isoformat()
        }]
    }

    try:
        req = urllib.request.Request(
            webhook_url,
            data=json.dumps(payload).encode('utf-8'),
            headers={'Content-Type': 'application/json', 'User-Agent': 'ChemStation-GCS/4.3'}
        )
        with urllib.request.urlopen(req, timeout=10) as resp:
            return resp.status in (200, 204)
    except Exception as e:
        log.warning("Lỗi gửi Discord Webhook: %s", e)
        return False


def send_discord_profile_report(prf, src="LoRa", webhook_url=DEFAULT_DISCORD_WEBHOOK, spreadsheet_id=DEFAULT_SPREADSHEET_ID):
    if not webhook_url or not (
        webhook_url.startswith("https://discord.com/api/webhooks/")
        or webhook_url.startswith("https://discordapp.com/api/webhooks/")
    ):
        return False

    payload = {
        "username": "USV ChemStation AI - Quan Trắc 3D",
        "avatar_url": "https://raw.githubusercontent.com/FortAwesome/Font-Awesome/master/svgs/solid/layer-group.svg",
        "embeds": [{
            "title": "🌊 HOÀN TẤT KHẢO SÁT 3 TẦNG NƯỚC (3D BATHYMETRY PROFILE)",
            "description": f"Phao USV vừa hoàn thành chu trình tự động hạ tời đo sâu 3 tầng nước (Nguồn: {src}).",
            "color": 0x00BBF9,
            "fields": [
                {
                    "name": "1️⃣ TẦNG MẶT (Độ sâu 0.3m)",
                    "value": f"• **pH:** `{safe_float(prf.get('ph1'), 0.0):.2f}` | **DO:** `{safe_float(prf.get('do1'), 0.0):.2f} mg/L`\n• **TDS:** `{safe_float(prf.get('tds1'), 0.0):.0f} ppm` | **NTU:** `{safe_float(prf.get('ntu1'), 0.0):.0f}`\n• **Nhiệt độ:** `{safe_float(prf.get('t1'), 0.0):.1f}°C` | **WQI:** `{safe_int(prf.get('wqi1'), 0)}`",
                    "inline": False
                },
                {
                    "name": "2️⃣ TẦNG GIỮA (Độ sâu 1.0m)",
                    "value": f"• **pH:** `{safe_float(prf.get('ph2'), 0.0):.2f}` | **DO:** `{safe_float(prf.get('do2'), 0.0):.2f} mg/L`\n• **TDS:** `{safe_float(prf.get('tds2'), 0.0):.0f} ppm` | **NTU:** `{safe_float(prf.get('ntu2'), 0.0):.0f}`\n• **Nhiệt độ:** `{safe_float(prf.get('t2'), 0.0):.1f}°C` | **WQI:** `{safe_int(prf.get('wqi2'), 0)}`",
                    "inline": False
                },
                {
                    "name": "3️⃣ TẦNG ĐÁY (Độ sâu 1.8m)",
                    "value": f"• **pH:** `{safe_float(prf.get('ph3'), 0.0):.2f}` | **DO:** `{safe_float(prf.get('do3'), 0.0):.2f} mg/L`\n• **TDS:** `{safe_float(prf.get('tds3'), 0.0):.0f} ppm` | **NTU:** `{safe_float(prf.get('ntu3'), 0.0):.0f}`\n• **Nhiệt độ:** `{safe_float(prf.get('t3'), 0.0):.1f}°C` | **WQI:** `{safe_int(prf.get('wqi3'), 0)}`",
                    "inline": False
                },
                {
                    "name": "🌐 TRỰC QUAN HÓA 3D & DỮ LIỆU ĐÁM MÂY",
                    "value": f"[🌐 **Xem Mô Hình 3D Lòng Hồ WebGL**](http://192.168.4.1/3d)\n[📊 **Mở Bảng Tính Profile_3Tang**](https://docs.google.com/spreadsheets/d/{spreadsheet_id or DEFAULT_SPREADSHEET_ID}/edit#gid=Profile_3Tang)",
                    "inline": False
                }
            ],
            "footer": {
                "text": "USV ChemStation AI v5.0-SOLAR-SONAR-PRO • Khảo Sát Thể Tích Đa Tầng Tự Động"
            },
            "timestamp": dt.datetime.now(dt.timezone.utc).isoformat()
        }]
    }

    try:
        req = urllib.request.Request(
            webhook_url,
            data=json.dumps(payload).encode('utf-8'),
            headers={'Content-Type': 'application/json', 'User-Agent': 'ChemStation-GCS/4.3'}
        )
        with urllib.request.urlopen(req, timeout=10) as resp:
            return resp.status in (200, 204)
    except Exception as e:
        log.warning("Lỗi gửi Discord Profile Webhook: %s", e)
        return False

def build_arg_parser():
    ap = argparse.ArgumentParser(
        description="Cầu nối Serial ESP32 -> Google Sheets cho ChemStation AI",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    ap.add_argument("--port", help="Cổng Serial (mặc định: tự dò ESP32)")
    ap.add_argument("--baud", type=int, default=115200, help="Tốc độ baud (mặc định 115200)")
    ap.add_argument("--url", default=os.environ.get("GSHEET_URL", ""),
                    help="URL Google Apps Script /exec (hoặc biến môi trường GSHEET_URL)")
    ap.add_argument("--discord-webhook", default=DEFAULT_DISCORD_WEBHOOK,
                    help="URL Discord Webhook để gửi báo cáo quan trắc")
    ap.add_argument("--discord-interval", type=float, default=60.0,
                    help="Khoảng cách giây giữa 2 lần gửi Discord (mặc định 60s)")
    ap.add_argument("--no-discord", action="store_true", help="Tắt gửi thông báo Discord")
    ap.add_argument("--interval", type=float, default=5.0,
                    help="Giây giữa 2 lần đẩy telemetry (mặc định 5)")
    ap.add_argument("--csv", default=os.path.join("data", "gsheets_offline.csv"),
                    help="File CSV dự phòng khi upload lỗi (mặc định data/gsheets_offline.csv)")
    ap.add_argument("--spreadsheet", default=DEFAULT_SPREADSHEET_ID,
                    help="ID bảng tính Google Sheets")
    ap.add_argument("--once", action="store_true", help="Đọc 1 gói rồi thoát")
    ap.add_argument("--print-only", action="store_true", help="Chỉ in dữ liệu, không upload")
    ap.add_argument("--no-crc", action="store_true", help="Bỏ qua kiểm tra CRC")
    ap.add_argument("--list-ports", action="store_true", help="Liệt kê cổng Serial rồi thoát")
    ap.add_argument("--log-file", default=os.path.join("logs", "gsheets_bridge.log"),
                    help="File log (mặc định logs/gsheets_bridge.log)")
    ap.add_argument("--verbose", "-v", action="store_true", help="Log chi tiết")
    return ap


def setup_logging(args):
    level = logging.DEBUG if args.verbose else logging.INFO
    fmt = logging.Formatter("%(asctime)s [%(levelname)s] %(message)s", "%Y-%m-%d %H:%M:%S")
    log.setLevel(level)
    log.handlers.clear()

    console = logging.StreamHandler(sys.stdout)
    console.setFormatter(fmt)
    log.addHandler(console)

    if args.log_file:
        try:
            log_dir = os.path.dirname(os.path.abspath(args.log_file))
            if log_dir:
                os.makedirs(log_dir, exist_ok=True)
            fileh = RotatingFileHandler(args.log_file, maxBytes=2 * 1024 * 1024, backupCount=3, encoding="utf-8")
            fileh.setFormatter(fmt)
            log.addHandler(fileh)
        except OSError:
            pass


def main(argv=None):
    args = build_arg_parser().parse_args(argv)
    setup_logging(args)

    if args.list_ports:
        print_ports()
        return 0

    ports = detect_ports(args.port)
    if not ports:
        if _is_local_gcs_alive():
            log.info("Không tìm thấy cổng COM cục bộ, dùng luồng chia sẻ HTTP từ GCS Server (:8080).")
        elif args.once:
            log.error("Không tìm thấy cổng Serial. Dùng --list-ports để kiểm tra.")
            return 2
        else:
            log.warning("Chưa tìm thấy cổng Serial hoặc GCS Server (:8080). Sẽ tự động thử lại...")

    log.info("ChemStation AI Bridge v%s | Cổng: %s", FW_VERSION, ", ".join(ports) if ports else "SHARED-HTTP")
    if args.url:
        log.info("Google Apps Script: %s", args.url)
    else:
        log.warning("Chưa có --url: dữ liệu sẽ chỉ ghi ra CSV.")

    link = SerialLink(ports, args.baud, explicit_port=bool(args.port))
    uploader = Uploader(args.url, args.spreadsheet, args.csv)

    last_upload = 0.0
    last_seq = None
    last_seq_ts = 0.0
    last_discord_ts = 0.0
    last_rssi = None
    last_snr = None
    latest_env = {}
    start_time = time.time()

    try:
        while True:
            if args.once and (time.time() - start_time > 15.0):
                log.warning("Hết thời gian chờ mà chưa nhận được gói USV.")
                return 1
            line = link.readline()
            if not line:
                continue

            if args.verbose:
                log.debug("RX: %s", line)

            rm = RSSI_RE.search(line)
            if rm:
                last_rssi = to_int(rm.group(1), last_rssi)
            sm = SNR_RE.search(line)
            if sm:
                last_snr = to_float(sm.group(1), last_snr)

            em = ENV_RE.search(line)
            if em:
                e_pay, e_crc = em.group(1), em.group(2)
                if args.no_crc or not e_crc or verify_crc(e_pay, e_crc, prefix="ENV:"):
                    env_d = parse_env(e_pay)
                    if env_d:
                        latest_env = env_d

            data = None
            m = USV_RE.search(line)
            if m:
                payload, crc_hex = m.group(1), m.group(2)
                # Bỏ qua dòng tóm tắt thông số [GCS-RX ...] vốn không mang đuôi CRC *XX
                if crc_hex is None and ("[GCS-RX" in line or "[GCS-CFG" in line or "[GCS-BOOT" in line):
                    continue
                if not args.no_crc and not verify_crc(payload, crc_hex):
                    log.warning("CRC sai (len=%d, nhận=%s) -> bỏ gói: %s", len(payload), crc_hex, payload)
                    continue
                data = parse_usv(payload)
                if data is None:
                    log.warning("Gói USV thiếu trường (%d < 24)", len(payload.split(",")))
                    continue
            else:
                bm = BIN_RE.search(line)
                if bm:
                    data = parse_bin_hex(bm.group(1))
                    if data is None:
                        log.warning("Gói BIN V5 lỗi CRC8/HMAC -> bỏ gói.")
                        continue

            if data is not None:
                if latest_env:
                    for ek, ev in latest_env.items():
                        data.setdefault(ek, ev)

                src = f"ESP32-Live ({link.port or '?'})"
                if last_rssi is not None:
                    data["rssi"] = last_rssi
                if last_snr is not None:
                    data["snr"] = last_snr
                hw_text, _, missing = hw_summary(data.get("hw"))

                if missing:
                    log.info(
                        "RX #%s | pH %s | TDS %s | NTU %s | %s | %s | THIEU: %s",
                        data.get("seq"), fmt(data.get("ph"), 2), fmt(data.get("tds"), 0),
                        fmt(data.get("ntu"), 0), fmt(data.get("temp"), 1, "C"),
                        hw_text, ",".join(missing),
                    )
                else:
                    log.info(
                        "RX #%s | pH %s | TDS %s | NTU %s | %s | %s | GPS %s sat",
                        data.get("seq"), fmt(data.get("ph"), 2), fmt(data.get("tds"), 0),
                        fmt(data.get("ntu"), 0), fmt(data.get("temp"), 1, "C"),
                        hw_text, data.get("sats", 0),
                    )

                now = time.time()
                if args.once or (now - last_upload) >= args.interval:
                    seq = data.get("seq")
                    if seq is not None and seq == last_seq and (now - last_seq_ts) < 3.0:
                        log.debug("Bỏ qua gói trùng #%s", seq)
                    else:
                        tele_payload, hw_text, missing, qcvn, _ = build_tele_payload(data, src)
                        if args.print_only:
                            log.info("DATA: %s", urllib.parse.urlencode(tele_payload))
                        else:
                            # 1. Luôn ghi CSV dự phòng song song để bảo toàn 100% dữ liệu
                            uploader.append_csv(build_csv_row(data, src))
                            # 2. Đẩy trực tiếp qua HTTP POST JSON tới Web App
                            if uploader.url and "YOUR_SCRIPT_ID" not in uploader.url:
                                if uploader.post_json(tele_payload):
                                    log.info("Đã đẩy #%s lên Google Sheets qua Web App (%s | OK:%d Lỗi:%d)",
                                             seq, qcvn, uploader.ok_count, uploader.fail_count)
                            else:
                                log.debug("Chưa cấu hình --url, dữ liệu đã lưu vào CSV dự phòng.")

                        last_upload = now
                        last_seq = seq
                        last_seq_ts = now
                        if not args.no_discord and args.discord_webhook and (now - last_discord_ts >= args.discord_interval or args.once):
                            if send_discord_report(data, src, args.discord_webhook, args.spreadsheet):
                                log.info("Da gui bao cao USV goi #%s ve Discord!", seq)
                            last_discord_ts = now

                        if args.once:
                            return 0

            pm = PRF_RE.search(line)
            if pm:
                payload, crc_hex = pm.group(1), pm.group(2)
                if not args.no_crc and not verify_crc(payload, crc_hex, prefix="PRF:"):
                    log.warning("CRC sai PRF (len=%d, nhận=%s) -> bỏ gói: %s", len(payload), crc_hex, payload)
                    continue
                prf = parse_prf(payload)
                if prf is None:
                    log.warning("Gói PRF không hợp lệ: %s", payload[:80])
                    continue
                src = f"ESP32-Live ({link.port or '?'})"
                log.info("PRF 3 tầng: Mặt pH %s | Giữa pH %s | Đáy pH %s",
                         fmt(prf.get("ph1"), 2), fmt(prf.get("ph2"), 2), fmt(prf.get("ph3"), 2))
                query = build_profile_query(prf, src)
                if args.print_only:
                    log.info("PROFILE: %s", query)
                elif uploader.url and "YOUR_SCRIPT_ID" not in uploader.url:
                    prf_payload = {"mode": "profile", **prf, "src": src, "fw": FW_VERSION}
                    if uploader.post_json(prf_payload):
                        log.info("Đã đẩy bảng 3 tầng lên Google Sheets qua Web App.")
                else:
                    log.info("Đã nhận bảng 3 tầng (chưa cấu hình --url Web App).")
                if not args.no_discord and args.discord_webhook:
                    send_discord_profile_report(prf, src, args.discord_webhook, args.spreadsheet)
                    log.info("Đã gửi Báo Cáo Khảo Sát 3 Tầng lên Discord Webhook!")

    except KeyboardInterrupt:
        log.info("Dừng bởi người dùng. OK:%d Lỗi:%d", uploader.ok_count, uploader.fail_count)
        return 0
    finally:
        link.close()


if __name__ == "__main__":
    sys.exit(main())

