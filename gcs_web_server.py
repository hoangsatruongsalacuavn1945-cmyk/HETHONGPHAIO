#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
GCS LOCAL WEB DASHBOARD & 3D MAP BRIDGE — CHEMSTATION AI v5.0-SOLAR-SONAR-PRO
- Shared protocol, CRC-8, QCVN 08:2023, WQI, Battery & BOM-safe CSV via usv_protocol.py.
- Hardened HTTP auth (X-GCS-Token / HttpOnly session cookie, brute-force lockout, strict CORS).
- SSRF-protected camera proxy with redirect blocking and bounded stream workers.
- Thread-safe telemetry/history snapshots, monotonic online/age tracking, 12s serial silence watchdog.
"""

import collections
import copy
import csv
import datetime as dt
import hmac
import ipaddress
import json
import logging
from logging.handlers import RotatingFileHandler
import math
import os
import queue
import re
import secrets
import socket
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
import xml.sax.saxutils as saxutils
import zlib
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler

from usv_protocol import (
    FW_VERSION,
    HW_NAMES,
    append_csv_row,
    atomic_write_json,
    calc_battery_cell_count,
    calc_battery_percent,
    calc_keyed_crc8,
    calc_qcvn08_grade,
    calc_wqi,
    estimate_virtual_do,
    evaluate_qcvn_status,
    evaluate_stratification_anomaly,
    load_or_create_local_admin_token,
    safe_float,
    safe_int,
    sanitize_serial_line,
    sign_hmac_command,
    unpack_binary_telemetry_v5,
    verify_crc8,
    verify_hmac_command,
)

if sys.platform == "win32":
    try:
        sys.stdout.reconfigure(encoding="utf-8")
        sys.stderr.reconfigure(encoding="utf-8")
    except Exception:
        pass

try:
    import serial
    import serial.tools.list_ports as list_ports
except ImportError:
    serial = None
    list_ports = None

try:
    import ai_client as _ai_client
except Exception:
    _ai_client = None

try:
    import psutil as _psutil
except ImportError:
    _psutil = None

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
LOG_DIR = os.path.join(BASE_DIR, "logs")
DATA_DIR = os.path.join(BASE_DIR, "data")
PUBLIC_DIR = os.path.join(BASE_DIR, "public")
os.makedirs(LOG_DIR, exist_ok=True)
os.makedirs(DATA_DIR, exist_ok=True)
LOG_FILE_PATH = os.path.join(LOG_DIR, "gcs_web_server.log")
CSV_FILE_PATH = os.path.join(DATA_DIR, "gsheets_offline.csv")
HEALER_STATUS_PATH = os.path.join(DATA_DIR, "auto_healer_status.json")
HEARTBEAT_PATH = os.path.join(DATA_DIR, "gcs_server_heartbeat.json")
GCS_CFG_PATH = os.path.join(BASE_DIR, "gcs_local_config.json")
CAM_CONFIG_FILE = os.path.join(BASE_DIR, "cam_config.json")
BUOY_WIFI_CONFIG_PATH = os.path.join(DATA_DIR, "buoy_wifi_config.json")
config_lock = threading.Lock()
_server_start_mono = time.monotonic()

MAX_BODY_BYTES = 65536
SESSION_TTL_SEC = 43200
MAX_SESSIONS = 128
LOGIN_FAIL_LIMIT = 5
LOGIN_LOCKOUT_SEC = 15.0
LOGIN_FAIL_MAX_IPS = 1024
LOGIN_FAIL_TTL_SEC = 300.0
WAYPOINT_MAX_COUNT = 32
SAR_DROP_COOLDOWN_SEC = 8.0
CAM_STREAM_SEMAPHORE = threading.BoundedSemaphore(3)

_ALLOWED_CAM_PROXY_MIMES = frozenset({"image/jpeg", "image/jpg", "image/png", "image/webp", "image/gif"})
_ALLOWED_CAM_STREAM_MIMES = frozenset({"multipart/x-mixed-replace", "image/jpeg", "image/jpg", "image/png", "image/webp"})

GCS_ADMIN_TOKEN = load_or_create_local_admin_token(GCS_CFG_PATH)
GAS_DEFAULT_URL = "https://script.google.com/macros/s/AKfycbzcdsFjdE1jkOlEQcafJ4BhnYB4wLumgYNlLkmcj7EeUUatMWIqFr6OJZfGpW2uuB1hZg/exec"

_OCTET_RE = r"(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)"
ALLOWED_ORIGIN_RE = re.compile(
    rf"^https://usv-aqua-sentinel\.web\.app$"
    rf"|^http://(?:localhost|127\.0\.0\.1|192\.168\.{_OCTET_RE}\.{_OCTET_RE})(?::\d{{1,5}})?$"
)

_auth_lock = threading.Lock()
_sessions = collections.OrderedDict()
_login_failures = collections.OrderedDict()
_sar_lock = threading.Lock()
_last_sar_drop_ts = 0.0

_ai_cache_lock = threading.Lock()
_ai_advice_cache = {"ts": 0.0, "key": None, "summary": "", "inflight": False}

_cmd_hmac_lock = threading.Lock()
_cmd_last_seq = 0

_geofence_lock = threading.Lock()
_geofence_cfg = None
_last_geofence_rth_mono = 0.0
_last_geofence_rth_ts = 0.0
GEOFENCE_RTH_COOLDOWN_SEC = 15.0
POLYGON_MAX_WAYPOINTS = 24

bridge_log = logging.getLogger("gcs_bridge")
bridge_log.setLevel(logging.DEBUG)
bridge_log.handlers.clear()
_fmt = logging.Formatter("%(asctime)s [%(levelname)s] %(message)s", "%Y-%m-%d %H:%M:%S")
_sh = logging.StreamHandler(sys.stdout)
_sh.setLevel(logging.INFO)
_sh.setFormatter(_fmt)
bridge_log.addHandler(_sh)
try:
    _fh = RotatingFileHandler(LOG_FILE_PATH, maxBytes=2 * 1024 * 1024, backupCount=3, encoding="utf-8")
    _fh.setLevel(logging.DEBUG)
    _fh.setFormatter(_fmt)
    bridge_log.addHandler(_fh)
except OSError:
    pass

if serial is None:
    bridge_log.error("Thieu thu vien pyserial! Vui long cai dat: pip install pyserial")

telemetry_lock = threading.Lock()
cmd_queue = queue.Queue(maxsize=128)
raw_lines_buffer = collections.deque(maxlen=200)
history_cache = collections.deque(maxlen=1000)
raw_line_seq = 0
last_usv_rx_mono = 0.0
wifi_buoy_udp_sock = None
last_wifi_rx_ts = 0.0
last_joy_state = {"thr": 0, "str": 0, "mot_l": 0, "mot_r": 0, "ts": 0}
_buoy_wifi_cfg_cache = None

latest_telemetry = {
    "online": False,
    "port": "AUTO",
    "seq": 0,
    "ph": 0.0,
    "do": 0.0,
    "tds": 0.0,
    "ec": 0.0,
    "ntu": 0.0,
    "temp": 0.0,
    "mtmp": 0.0,
    "s3t": 0.0,
    "gcst": 0.0,
    "wqi": 0,
    "dep": 0.0,
    "bat": 0.0,
    "batpct": 0,
    "amp": 0.0,
    "watt": 0.0,
    "rssi": 0,
    "snr": 0.0,
    "roll": 0.0,
    "pitch": 0.0,
    "hdg": 0.0,
    "lat": 0.0,
    "lng": 0.0,
    "gps_fix": False,
    "src": "AUTO",
    "jx": 0.0,
    "jy": 0.0,
    "hwm": 0,
    "adf": 0,
    "ct1": 0,
    "ct2": 0,
    "joy": True,
    "alr": 0,
    "sats": 0,
    "spd": 0.0,
    "alt": 0.0,
    "homed": 0.0,
    "flags2": 0,
    "tgthdg": 0,
    "dist": -1.0,
    "dist_f": -1.0,
    "dist_l": -1.0,
    "dist_r": -1.0,
    "solv": 0.0,
    "bstv": 0.0,
    "solw": 0.0,
    "samp": 0.0,
    "pwrst": 0,
    "ph_mv": 0,
    "tds_mv": 0,
    "ntu_mv": 0,
    "acs_mv": 0,
    "bat_mv": 0,
    "s3_heap": 0,
    "s3_bflags": 0,
    "gear": 1,
    "auto": False,
    "stage": 0,
    "age": 0,
    "crc_ok": 0,
    "crc_err": 0,
    "prf": {
        "s": {"v": False, "ph": 0.0, "tds": 0.0, "ntu": 0.0, "t": 0.0, "do": 0.0},
        "m": {"v": False, "ph": 0.0, "tds": 0.0, "ntu": 0.0, "t": 0.0, "do": 0.0},
        "b": {"v": False, "ph": 0.0, "tds": 0.0, "ntu": 0.0, "t": 0.0, "do": 0.0},
    },
    "sta": False,
    "wifi": -55,
    "ip": "127.0.0.1",
    "fw": FW_VERSION,
    "proto": 3,
    "boot": 1,
    "mot_l": 0,
    "mot_r": 0,
    "link_mode": "LORA/4G",
    "link_tier": "LORA_RF",
    "ho_cnt": 0,
    "sim4g_trb": True,
    "trilink": 0,
    "discord_ok": 0,
    "discord_last_status": 0,
    "wifi_buoy_online": False,
    "wifi_buoy_ip": "192.168.5.1",
    "wifi_rx_age_s": None,
    "dr_active": False,
    "has_thermal": False,
    "ph_slope_pct": 100,
    "thermal_max_c": 0.0,
    "geofence_violated": False,
    "vision": {
        "people_count": 0,
        "objects": [],
        "zones": {"shore_pct": 0, "water_pct": 0, "underwater_pct": 0, "sky_pct": 0},
        "domain": "auto",
        "sea_state": "--",
        "clarity": 0,
        "ts": 0,
    },
    "sar": {
        "active": False,
        "conf": 0,
        "lat": 0.0,
        "lng": 0.0,
        "dep": False,
        "ts": 0,
    },
}


def _get_process_rss_mb() -> float:
    """Return current process RSS memory in MiB with cross-platform fallback."""
    try:
        if _psutil is not None:
            return round(_psutil.Process(os.getpid()).memory_info().rss / (1024.0 * 1024.0), 2)
    except Exception:
        pass
    if sys.platform == "win32":
        try:
            import ctypes
            from ctypes import wintypes

            class _ProcessMemoryCounters(ctypes.Structure):
                _fields_ = [
                    ("cb", wintypes.DWORD),
                    ("PageFaultCount", wintypes.DWORD),
                    ("PeakWorkingSetSize", ctypes.c_size_t),
                    ("WorkingSetSize", ctypes.c_size_t),
                    ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
                    ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                    ("PagefileUsage", ctypes.c_size_t),
                    ("PeakPagefileUsage", ctypes.c_size_t),
                ]

            pmc = _ProcessMemoryCounters()
            pmc.cb = ctypes.sizeof(pmc)
            hproc = ctypes.windll.kernel32.GetCurrentProcess()
            if ctypes.windll.psapi.GetProcessMemoryInfo(hproc, ctypes.byref(pmc), pmc.cb):
                return round(pmc.WorkingSetSize / (1024.0 * 1024.0), 2)
        except Exception:
            pass
    else:
        try:
            with open("/proc/self/status", "r", encoding="utf-8") as sf:
                for line in sf:
                    if line.startswith("VmRSS:"):
                        return round(float(line.split()[1]) / 1024.0, 2)
        except Exception:
            pass
    return 0.0


def heartbeat_writer_thread(interval_sec: float = 3.0):
    """Daemon thread writing gcs_server_heartbeat.json every 3s for deadlock watchdog."""
    while True:
        try:
            with telemetry_lock:
                rx_seq = int(latest_telemetry.get("seq", 0) or 0)
            atomic_write_json(
                HEARTBEAT_PATH,
                {
                    "pid": os.getpid(),
                    "ts": round(time.time(), 3),
                    "uptime_s": round(max(0.0, time.monotonic() - _server_start_mono), 1),
                    "threads": threading.active_count(),
                    "rss_mb": _get_process_rss_mb(),
                    "rx_seq": rx_seq,
                },
            )
        except Exception:
            pass
        time.sleep(interval_sec)


def enqueue_serial_cmd(line: str) -> bool:
    """Sanitize control/CRLF characters and enqueue a command line for USB Serial TX."""
    clean = sanitize_serial_line(line)
    if not clean:
        return False
    try:
        cmd_queue.put_nowait(clean + "\n")
        return True
    except queue.Full:
        return False


def is_truthy(val) -> bool:
    """Parse boolean/numeric/string flag safely without treating '0' or 'false' as True."""
    if isinstance(val, bool):
        return val
    if isinstance(val, (int, float)):
        return math.isfinite(val) and val != 0
    if val is None:
        return False
    return str(val).strip().lower() in ("1", "true", "yes", "on")


def _sanitize_json_val(obj):
    """Recursively replace non-finite floats (NaN/Inf) with None for allow_nan=False."""
    if isinstance(obj, float):
        return obj if math.isfinite(obj) else None
    if isinstance(obj, dict):
        return {k: _sanitize_json_val(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [_sanitize_json_val(v) for v in obj]
    return obj


def _is_allowed_origin(origin: str) -> bool:
    """Check whether Origin matches strict LAN/Firebase pattern or GCS_ALLOWED_ORIGINS."""
    if not origin:
        return False
    extra = [x.strip() for x in os.environ.get("GCS_ALLOWED_ORIGINS", "").split(",") if x.strip()]
    if origin in extra:
        return True
    if not ALLOWED_ORIGIN_RE.match(origin):
        return False
    try:
        parsed = urllib.parse.urlsplit(origin)
        if parsed.port is not None and not (1 <= parsed.port <= 65535):
            return False
    except ValueError:
        return False
    return True


def load_gcs_config() -> dict:
    """Read gcs_local_config.json safely under config_lock (excludes admin_token)."""
    cfg = {"url": GAS_DEFAULT_URL, "discord": "", "ssid": ""}
    with config_lock:
        if os.path.exists(GCS_CFG_PATH):
            try:
                with open(GCS_CFG_PATH, "r", encoding="utf-8") as cf:
                    loaded = json.load(cf)
                if isinstance(loaded, dict):
                    for k in ("url", "discord", "ssid"):
                        if isinstance(loaded.get(k), str):
                            cfg[k] = loaded[k]
            except Exception:
                pass
    return cfg


def _get_gsheet_api_token() -> str:
    """Read optional GSHEET_API_TOKEN from env or gcs_local_config.json."""
    env_tok = os.environ.get("GSHEET_API_TOKEN", "").strip()
    if env_tok:
        return env_tok
    with config_lock:
        if os.path.exists(GCS_CFG_PATH):
            try:
                with open(GCS_CFG_PATH, "r", encoding="utf-8") as cf:
                    loaded = json.load(cf)
                if isinstance(loaded, dict):
                    return str(loaded.get("api_token") or "").strip()
            except Exception:
                pass
    return ""


def save_gcs_config(cfg: dict) -> bool:
    """Atomically save gcs_local_config.json under config_lock while preserving admin_token."""
    with config_lock:
        merged = {}
        if os.path.exists(GCS_CFG_PATH):
            try:
                with open(GCS_CFG_PATH, "r", encoding="utf-8") as cf:
                    loaded = json.load(cf)
                if isinstance(loaded, dict):
                    merged = loaded
            except Exception:
                merged = {}
        for k, v in (cfg or {}).items():
            if k != "admin_token":
                merged[k] = v
        ok = atomic_write_json(GCS_CFG_PATH, merged)
        if ok:
            try:
                os.chmod(GCS_CFG_PATH, 0o600)
            except OSError:
                pass
        return ok


def haversine_m(lat1: float, lng1: float, lat2: float, lng2: float) -> float:
    """Compute great-circle distance in meters between two WGS84 points."""
    r = 6371000.0
    p1 = math.radians(lat1)
    p2 = math.radians(lat2)
    dp = math.radians(lat2 - lat1)
    dl = math.radians(lng2 - lng1)
    a = math.sin(dp / 2.0) ** 2 + math.cos(p1) * math.cos(p2) * (math.sin(dl / 2.0) ** 2)
    return 2.0 * r * math.atan2(math.sqrt(a), math.sqrt(max(0.0, 1.0 - a)))


def _normalize_polygon(raw_poly) -> list:
    """Normalize polygon vertices into [[lat, lng], ...] with finite bounds."""
    pts = []
    if not isinstance(raw_poly, list):
        return pts
    for item in raw_poly[:128]:
        la = ln = None
        if isinstance(item, dict):
            la = safe_float(item.get("lat"), None, -90.0, 90.0)
            ln = safe_float(item.get("lng", item.get("lon")), None, -180.0, 180.0)
        elif isinstance(item, (list, tuple)) and len(item) >= 2:
            la = safe_float(item[0], None, -90.0, 90.0)
            ln = safe_float(item[1], None, -180.0, 180.0)
        if la is not None and ln is not None and (abs(la) > 0.0001 or abs(ln) > 0.0001):
            pts.append([round(la, 6), round(ln, 6)])
    return pts


def point_in_polygon(lat: float, lng: float, poly: list) -> bool:
    """Ray-casting point-in-polygon check for [[lat, lng], ...] vertices."""
    pts = _normalize_polygon(poly)
    if len(pts) < 3:
        return False
    inside = False
    n = len(pts)
    j = n - 1
    for i in range(n):
        yi, xi = pts[i][0], pts[i][1]
        yj, xj = pts[j][0], pts[j][1]
        if ((yi > lat) != (yj > lat)) and (lng < (xj - xi) * (lat - yi) / ((yj - yi) or 1e-12) + xi):
            inside = not inside
        j = i
    return inside


def load_geofence_config() -> dict:
    """Load active geofence config from memory or gcs_local_config.json."""
    global _geofence_cfg
    default_cfg = {
        "mode": "off",
        "center_lat": 0.0,
        "center_lng": 0.0,
        "radius_m": 200.0,
        "polygon": [],
        "auto_rth": True,
    }
    with _geofence_lock:
        if _geofence_cfg is not None:
            return copy.deepcopy(_geofence_cfg)
        loaded_gf = None
        with config_lock:
            if os.path.exists(GCS_CFG_PATH):
                try:
                    with open(GCS_CFG_PATH, "r", encoding="utf-8") as cf:
                        raw = json.load(cf)
                    if isinstance(raw, dict) and isinstance(raw.get("geofence"), dict):
                        loaded_gf = raw["geofence"]
                except Exception:
                    loaded_gf = None
        if loaded_gf:
            mode = str(loaded_gf.get("mode", "off")).lower()
            default_cfg["mode"] = mode if mode in ("circle", "polygon", "off") else "off"
            default_cfg["center_lat"] = safe_float(loaded_gf.get("center_lat"), 0.0, -90.0, 90.0)
            default_cfg["center_lng"] = safe_float(loaded_gf.get("center_lng"), 0.0, -180.0, 180.0)
            default_cfg["radius_m"] = safe_float(loaded_gf.get("radius_m"), 200.0, 10.0, 50000.0)
            default_cfg["polygon"] = _normalize_polygon(loaded_gf.get("polygon"))
            default_cfg["auto_rth"] = bool(loaded_gf.get("auto_rth", True))
        _geofence_cfg = copy.deepcopy(default_cfg)
        return copy.deepcopy(_geofence_cfg)


def save_geofence_config(cfg: dict) -> dict:
    """Validate, update in-memory geofence config, and persist into gcs_local_config.json."""
    global _geofence_cfg
    mode = str((cfg or {}).get("mode", "off")).strip().lower()
    if mode not in ("circle", "polygon", "off"):
        mode = "off"
    clean = {
        "mode": mode,
        "center_lat": round(safe_float((cfg or {}).get("center_lat"), 0.0, -90.0, 90.0), 6),
        "center_lng": round(safe_float((cfg or {}).get("center_lng"), 0.0, -180.0, 180.0), 6),
        "radius_m": round(safe_float((cfg or {}).get("radius_m"), 200.0, 10.0, 50000.0), 2),
        "polygon": _normalize_polygon((cfg or {}).get("polygon")),
        "auto_rth": bool((cfg or {}).get("auto_rth", True)),
    }
    with _geofence_lock:
        _geofence_cfg = copy.deepcopy(clean)
    save_gcs_config({"geofence": clean})
    return clean


def check_geofence_violation(lat: float, lng: float) -> bool:
    """Evaluate active geofence against live GPS and trigger RTH with 15s cooldown on breach."""
    global _last_geofence_rth_mono, _last_geofence_rth_ts
    la = safe_float(lat, 0.0, -90.0, 90.0)
    ln = safe_float(lng, 0.0, -180.0, 180.0)
    if abs(la) < 0.0001 and abs(ln) < 0.0001:
        return False

    gf = load_geofence_config()
    mode = gf.get("mode", "off")
    violated = False
    if mode == "circle":
        c_lat = gf.get("center_lat", 0.0)
        c_lng = gf.get("center_lng", 0.0)
        if abs(c_lat) > 0.0001 or abs(c_lng) > 0.0001:
            violated = haversine_m(la, ln, c_lat, c_lng) > float(gf.get("radius_m", 200.0))
    elif mode == "polygon":
        poly = gf.get("polygon") or []
        if len(poly) >= 3:
            violated = not point_in_polygon(la, ln, poly)

    with telemetry_lock:
        latest_telemetry["geofence_violated"] = violated

    if violated and gf.get("auto_rth", True):
        now_m = time.monotonic()
        should_rth = False
        with _geofence_lock:
            if (_last_geofence_rth_mono == 0.0) or ((now_m - _last_geofence_rth_mono) >= GEOFENCE_RTH_COOLDOWN_SEC):
                _last_geofence_rth_mono = now_m
                _last_geofence_rth_ts = time.time()
                should_rth = True
        if should_rth:
            enqueue_serial_cmd("CMD:0,90,10")
            bridge_log.warning("[GEOFENCE] Vuot ranh gioi (%s) tai %.5f, %.5f -> Gui RTH CMD:0,90,10", mode, la, ln)
    return violated


def plan_polygon_lawnmower(
    polygon: list,
    spacing_m: float = 15.0,
    heading_deg: float = 0.0,
    max_waypoints: int = POLYGON_MAX_WAYPOINTS,
) -> list:
    """Generate optimal rotated lawnmower zig-zag waypoints clipped inside a polygon (<= max_waypoints)."""
    pts = _normalize_polygon(polygon)
    if len(pts) < 3:
        return []
    spacing = max(2.0, min(500.0, safe_float(spacing_m, 15.0, 2.0, 500.0)))
    max_wp = max(2, min(POLYGON_MAX_WAYPOINTS, safe_int(max_waypoints, POLYGON_MAX_WAYPOINTS, 2, 64)))

    lat0 = sum(p[0] for p in pts) / len(pts)
    lng0 = sum(p[1] for p in pts) / len(pts)
    m_per_lat = 111320.0
    m_per_lng = 111320.0 * max(0.1, math.cos(math.radians(lat0)))

    theta = math.radians(safe_float(heading_deg, 0.0) % 360.0)
    cos_t = math.cos(theta)
    sin_t = math.sin(theta)

    def _to_rot(la, ln):
        x = (ln - lng0) * m_per_lng
        y = (la - lat0) * m_per_lat
        return x * cos_t + y * sin_t, -x * sin_t + y * cos_t

    def _to_ll(xr, yr):
        x = xr * cos_t - yr * sin_t
        y = xr * sin_t + yr * cos_t
        return round(lat0 + (y / m_per_lat), 6), round(lng0 + (x / m_per_lng), 6)

    rot_poly = [_to_rot(p[0], p[1]) for p in pts]
    ys = [p[1] for p in rot_poly]
    y_min, y_max = min(ys), max(ys)
    span_y = max(0.0, y_max - y_min)

    def _scan_with_spacing(step_m: float) -> list:
        if span_y <= 0.5:
            y_lines = [(y_min + y_max) * 0.5]
        else:
            y_lines = []
            cur_y = y_min + min(step_m * 0.5, span_y * 0.25)
            while cur_y < y_max - 1e-4:
                y_lines.append(cur_y)
                cur_y += step_m
            if not y_lines:
                y_lines.append((y_min + y_max) * 0.5)

        out_wps = []
        n_v = len(rot_poly)
        for line_idx, y_scan in enumerate(y_lines):
            xs_hit = []
            for i in range(n_v):
                x1, y1 = rot_poly[i]
                x2, y2 = rot_poly[(i + 1) % n_v]
                if (y1 <= y_scan < y2) or (y2 <= y_scan < y1):
                    t = (y_scan - y1) / ((y2 - y1) or 1e-12)
                    xs_hit.append(x1 + t * (x2 - x1))
            xs_hit.sort()
            segs = []
            for k in range(0, len(xs_hit) - 1, 2):
                xa, xb = xs_hit[k], xs_hit[k + 1]
                if (xb - xa) > 0.2:
                    nudge = min(0.05, (xb - xa) * 0.1)
                    segs.append((xa + nudge, xb - nudge))
                elif (xb - xa) > 1e-3:
                    mid_x = (xa + xb) * 0.5
                    segs.append((mid_x, mid_x))
            if not segs:
                continue
            if line_idx % 2 == 1:
                segs = [(b, a) for (a, b) in reversed(segs)]
            for sx, ex in segs:
                for px in (sx, ex):
                    la, ln = _to_ll(px, y_scan)
                    if not out_wps or abs(out_wps[-1]["lat"] - la) > 1e-6 or abs(out_wps[-1]["lng"] - ln) > 1e-6:
                        out_wps.append({"lat": la, "lng": ln})
        return out_wps

    waypoints = _scan_with_spacing(spacing)
    if len(waypoints) > max_wp:
        scale = max(1.2, (len(waypoints) / float(max_wp)) * 1.1)
        waypoints = _scan_with_spacing(spacing * scale)
    if len(waypoints) > max_wp:
        step = (len(waypoints) - 1) / float(max_wp - 1)
        waypoints = [waypoints[int(round(i * step))] for i in range(max_wp)]
    return waypoints[:max_wp]


def derive_cam_snapshot_url(stream_url: str) -> str:
    """Convert MJPEG :81/stream URL to /capture URL for fast snapshot polling."""
    if not stream_url:
        return ""
    try:
        parts = urllib.parse.urlsplit(stream_url)
        host = parts.hostname or ""
        if not host:
            return ""
        if ":81" in parts.netloc or (parts.port == 81 and parts.path.endswith("/stream")):
            new_netloc = host if parts.scheme == "http" else f"{host}"
            return urllib.parse.urlunsplit((parts.scheme, new_netloc, "/capture", "", ""))
        if parts.path.endswith("/stream"):
            new_path = parts.path[:-7] + "/capture"
            return urllib.parse.urlunsplit((parts.scheme, parts.netloc, new_path, "", ""))
    except Exception:
        pass
    return stream_url


def is_valid_camera_url(url: str) -> bool:
    """Validate ESP32-CAM URL (allow LAN/.local, block loopback/localhost/link-local/DNS-rebinding SSRF)."""
    if not isinstance(url, str):
        return False
    if url == "":
        return True
    if len(url) > 512:
        return False
    if any(ch.isspace() or ord(ch) < 32 or ord(ch) == 127 for ch in url):
        return False
    low = url.lower()
    if any(ph in low for ph in ("placeholder", "your_cam", "your-cam", "your_url", "your_ip", "changeme")):
        return False
    try:
        parsed = urllib.parse.urlsplit(url)
    except ValueError:
        return False
    if parsed.scheme.lower() not in ("http", "https"):
        return False
    if parsed.username is not None or parsed.password is not None:
        return False
    host = (parsed.hostname or "").lower().rstrip(".")
    if not host:
        return False
    try:
        port = parsed.port
    except ValueError:
        return False
    if port is not None and not (1 <= port <= 65535):
        return False
    if host in ("localhost", "ip6-localhost", "metadata", "metadata.google.internal", "169.254.169.254") or host.endswith(".localhost"):
        return False

    def _is_safe_ip(ip_obj) -> bool:
        if ip_obj.version == 6 and ip_obj.ipv4_mapped is not None:
            ip_obj = ip_obj.ipv4_mapped
        return not (ip_obj.is_loopback or ip_obj.is_link_local or ip_obj.is_unspecified or ip_obj.is_multicast)

    try:
        ip_obj = ipaddress.ip_address(host)
    except ValueError:
        if "." not in host:
            return False
        parts = host.split(".")
        if all(p.isdigit() or p.startswith("0x") for p in parts):
            return False
        if not all(
            part and len(part) <= 63 and not part.startswith("-") and not part.endswith("-")
            and re.match(r"^[a-z0-9-]+$", part)
            for part in parts
        ):
            return False
        try:
            infos = socket.getaddrinfo(host, port or (443 if parsed.scheme.lower() == "https" else 80), type=socket.SOCK_STREAM)
        except OSError:
            return False
        if not infos:
            return False
        for info in infos:
            sockaddr = info[4]
            if not sockaddr:
                continue
            addr_str = str(sockaddr[0]).split("%", 1)[0]
            try:
                resolved_ip = ipaddress.ip_address(addr_str)
            except ValueError:
                return False
            if not _is_safe_ip(resolved_ip):
                return False
        return True
    return _is_safe_ip(ip_obj)


class _NoUnsafeRedirectHandler(urllib.request.HTTPRedirectHandler):
    """Block HTTP redirects to unsafe or cross-host targets during camera proxy fetches."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        resolved = urllib.parse.urljoin(req.full_url, newurl)
        orig_parts = urllib.parse.urlsplit(req.full_url)
        new_parts = urllib.parse.urlsplit(resolved)
        if not is_valid_camera_url(resolved):
            raise urllib.error.HTTPError(resolved, 403, "Blocked unsafe redirect target", headers, fp)
        if (new_parts.hostname or "").lower() != (orig_parts.hostname or "").lower() or new_parts.scheme.lower() != orig_parts.scheme.lower():
            raise urllib.error.HTTPError(resolved, 403, "Blocked cross-host redirect", headers, fp)
        return super().redirect_request(req, fp, code, msg, headers, resolved)


_cam_opener = urllib.request.build_opener(_NoUnsafeRedirectHandler)


def load_cam_config() -> dict:
    """Read ESP32-CAM Stream/Snapshot config from cam_config.json."""
    default_cfg = {
        "stream_url": "",
        "snapshot_url": "",
        "mode": "auto",
        "enabled": False,
        "label": "ESP32-CAM USV",
    }
    with config_lock:
        if not os.path.exists(CAM_CONFIG_FILE):
            return default_cfg
        try:
            with open(CAM_CONFIG_FILE, "r", encoding="utf-8") as fh:
                data = json.load(fh)
            if isinstance(data, dict):
                if isinstance(data.get("stream_url"), str) and is_valid_camera_url(data["stream_url"]):
                    default_cfg["stream_url"] = data["stream_url"]
                if isinstance(data.get("snapshot_url"), str) and is_valid_camera_url(data["snapshot_url"]):
                    default_cfg["snapshot_url"] = data["snapshot_url"]
                if data.get("mode") in ("auto", "surface_shore", "underwater"):
                    default_cfg["mode"] = data["mode"]
                if "enabled" in data:
                    default_cfg["enabled"] = bool(data["enabled"])
                if isinstance(data.get("label"), str):
                    lbl = sanitize_serial_line(data["label"])[:64]
                    if lbl:
                        default_cfg["label"] = lbl
            return default_cfg
        except Exception as exc:
            bridge_log.debug("Lỗi đọc cam_config.json: %s", exc)
            return default_cfg


def save_cam_config(cfg: dict) -> bool:
    """Atomically write cam_config.json."""
    with config_lock:
        return atomic_write_json(CAM_CONFIG_FILE, cfg)


_BUOY_HOST_RE = re.compile(
    r"^[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?(?:\.[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?)*$"
)


def _is_valid_buoy_host(host: str) -> bool:
    """Validate non-empty safe hostname or IP address for direct Wi-Fi buoy UDP target."""
    if not isinstance(host, str):
        return False
    h = host.strip()
    if not h or len(h) > 253:
        return False
    if any(ord(ch) <= 32 or ord(ch) >= 127 for ch in h):
        return False
    try:
        ip_obj = ipaddress.ip_address(h)
        return not (ip_obj.is_unspecified or ip_obj.is_multicast)
    except ValueError:
        return bool(_BUOY_HOST_RE.match(h))


def load_buoy_wifi_config() -> dict:
    """Read buoy_wifi_config.json safely under config_lock with mtime caching."""
    global _buoy_wifi_cfg_cache
    default_cfg = {"enabled": True, "buoy_ip": "192.168.5.1", "udp_port": 4210}
    with config_lock:
        path = BUOY_WIFI_CONFIG_PATH
        try:
            st = os.stat(path)
            mtime_ns = st.st_mtime_ns
        except OSError:
            _buoy_wifi_cfg_cache = None
            return dict(default_cfg)
        if (
            _buoy_wifi_cfg_cache is not None
            and _buoy_wifi_cfg_cache[0] == path
            and _buoy_wifi_cfg_cache[1] == mtime_ns
        ):
            return dict(_buoy_wifi_cfg_cache[2])
        cfg = dict(default_cfg)
        try:
            with open(path, "r", encoding="utf-8") as bf:
                loaded = json.load(bf)
            if isinstance(loaded, dict):
                if "enabled" in loaded:
                    cfg["enabled"] = is_truthy(loaded["enabled"])
                raw_ip = str(loaded.get("buoy_ip") or "").strip()
                if _is_valid_buoy_host(raw_ip):
                    cfg["buoy_ip"] = raw_ip
                raw_port = loaded.get("udp_port")
                if not isinstance(raw_port, bool):
                    try:
                        p_val = int(str(raw_port).strip())
                        if 1024 <= p_val <= 65535:
                            cfg["udp_port"] = p_val
                    except (TypeError, ValueError):
                        pass
        except Exception as exc:
            bridge_log.debug("Lỗi đọc buoy_wifi_config.json: %s", exc)
        _buoy_wifi_cfg_cache = (path, mtime_ns, dict(cfg))
        return cfg


def save_buoy_wifi_config(cfg: dict) -> bool:
    """Atomically save buoy_wifi_config.json under config_lock."""
    global _buoy_wifi_cfg_cache
    clean_cfg = {
        "enabled": is_truthy((cfg or {}).get("enabled", True)),
        "buoy_ip": str((cfg or {}).get("buoy_ip") or "192.168.5.1").strip(),
        "udp_port": safe_int((cfg or {}).get("udp_port", 4210), 4210, 1024, 65535),
    }
    if not _is_valid_buoy_host(clean_cfg["buoy_ip"]):
        clean_cfg["buoy_ip"] = "192.168.5.1"
    with config_lock:
        ok = atomic_write_json(BUOY_WIFI_CONFIG_PATH, clean_cfg)
        if ok:
            try:
                mtime_ns = os.stat(BUOY_WIFI_CONFIG_PATH).st_mtime_ns
                _buoy_wifi_cfg_cache = (BUOY_WIFI_CONFIG_PATH, mtime_ns, dict(clean_cfg))
            except OSError:
                _buoy_wifi_cfg_cache = None
        return ok


def build_telemetry_snapshot() -> dict:
    """Build a thread-safe telemetry snapshot enriched with Wi-Fi buoy and joystick state."""
    wifi_cfg = load_buoy_wifi_config()
    now_ts = time.time()
    now_mono = time.monotonic()
    with telemetry_lock:
        snap = copy.deepcopy(latest_telemetry)
        rx_mono = last_usv_rx_mono
        wifi_rx_ts = last_wifi_rx_ts
        joy_snap = dict(last_joy_state)
    wifi_online = (wifi_rx_ts > 0.0) and ((now_ts - wifi_rx_ts) < 3.5)
    wifi_age = round(max(0.0, now_ts - wifi_rx_ts), 2) if wifi_rx_ts > 0.0 else None
    if rx_mono > 0.0:
        age = round(max(0.0, now_mono - rx_mono), 1)
        snap["age"] = age
        snap["online"] = age < 12.0
    else:
        snap["age"] = 0
        snap["online"] = wifi_online
    snap["mot_l"] = joy_snap["mot_l"]
    snap["mot_r"] = joy_snap["mot_r"]
    is_wifi_active = wifi_online or (snap.get("link_tier") == "WIFI_20HZ")
    snap["link_mode"] = "WIFI" if is_wifi_active else "LORA/4G"
    if wifi_online and snap.get("link_tier") != "WIFI_20HZ":
        snap["link_tier"] = "WIFI_20HZ"
    snap["wifi_buoy_online"] = wifi_online
    snap["wifi_buoy_ip"] = wifi_cfg.get("buoy_ip", "192.168.5.1")
    snap["wifi_rx_age_s"] = wifi_age
    return snap


def send_joy_command(thr, steer, winch=None) -> dict:
    """Mix differential joystick thrust/steer and send via Wi-Fi UDP with LoRa Serial fallback."""
    global last_joy_state
    thr_v = safe_int(thr, 0, -100, 100)
    str_v = safe_int(steer, 0, -100, 100)
    w_v = safe_int(winch, 0, 0, 37) if winch is not None and str(winch).strip() != "" else 0
    mot_l = max(-100, min(100, thr_v + str_v))
    mot_r = max(-100, min(100, thr_v - str_v))
    now_ts = time.time()

    with telemetry_lock:
        last_joy_state = {
            "thr": thr_v,
            "str": str_v,
            "mot_l": mot_l,
            "mot_r": mot_r,
            "ts": round(now_ts, 3),
        }
        latest_telemetry["mot_l"] = mot_l
        latest_telemetry["mot_r"] = mot_r
        rx_ts = last_wifi_rx_ts
        sock_ref = wifi_buoy_udp_sock

    cfg = load_buoy_wifi_config()
    wifi_sent = False
    if cfg.get("enabled") and cfg.get("buoy_ip"):
        pkt = f"JOY:{thr_v},{str_v},{w_v}".encode("utf-8")
        target = (cfg["buoy_ip"], int(cfg["udp_port"]))
        if sock_ref is not None:
            try:
                sock_ref.sendto(pkt, target)
                wifi_sent = True
            except OSError:
                wifi_sent = False
        else:
            try:
                with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as tmp_sock:
                    tmp_sock.sendto(pkt, target)
                wifi_sent = True
            except OSError:
                wifi_sent = False

    wifi_fresh = (rx_ts > 0.0) and ((now_ts - rx_ts) < 3.0)
    lora_enqueued = False
    if (not wifi_fresh) or (not wifi_sent):
        motor_pwm = max(-255, min(255, int(round((thr_v / 100.0) * 255))))
        rudder_deg = max(0, min(180, int(round(90 + (str_v / 100.0) * 90))))
        lora_enqueued = enqueue_serial_cmd(f"CMD:{motor_pwm},{rudder_deg},{w_v}")

    if wifi_sent and not lora_enqueued:
        route = "WIFI"
    elif wifi_sent and lora_enqueued:
        route = "WIFI+LORA"
    else:
        route = "LORA"

    return {
        "ok": True,
        "thr": thr_v,
        "str": str_v,
        "mot_l": mot_l,
        "mot_r": mot_r,
        "route": route,
    }


def enqueue_victim_cmd(conf: int, lat: float, lng: float, auto_drop: int) -> str:
    """Pack VICTIM:<conf>,<lat>,<lng>,<drop>*XX into the serial command queue."""
    payload = f"VICTIM:{int(conf)},{float(lat):.6f},{float(lng):.6f},{1 if auto_drop else 0}"
    crc = calc_keyed_crc8(payload)
    signed = f"{payload}*{crc:02X}"
    enqueue_serial_cmd(signed)
    return signed


def _read_csv_header_map(csv_path: str) -> dict:
    """Read the first header row of a CSV file to build a column name -> index map."""
    try:
        with open(csv_path, "r", newline="", encoding="utf-8-sig", errors="replace") as f:
            reader = csv.reader(f)
            first = next(reader, None)
            if first and first[0].lstrip("\ufeff") == "ThoiGian":
                return {col.lstrip("\ufeff").strip(): idx for idx, col in enumerate(first)}
    except Exception:
        pass
    return {}


def init_history_cache_from_csv():
    """Load recent CSV rows into RAM history_cache using csv.reader (supports legacy & unified headers)."""
    if not os.path.exists(CSV_FILE_PATH):
        return
    try:
        col_map = _read_csv_header_map(CSV_FILE_PATH)
        file_size = os.path.getsize(CSV_FILE_PATH)
        read_bytes = min(file_size, 180 * 1024)
        with open(CSV_FILE_PATH, "rb") as f:
            if file_size > read_bytes:
                f.seek(file_size - read_bytes)
            raw = f.read().decode("utf-8-sig", errors="replace")
        lines = [ln for ln in raw.splitlines() if ln.strip()]
        if file_size > read_bytes and lines:
            # Drop potentially partial first line after seek
            lines = lines[1:]

        parsed_rows = []
        for r in csv.reader(lines[-500:]):
            if not r or len(r) < 16:
                continue
            c0 = r[0].lstrip("\ufeff").strip()
            if c0 == "ThoiGian":
                col_map = {col.lstrip("\ufeff").strip(): idx for idx, col in enumerate(r)}
                continue
            try:
                def get_col(name: str, fallback_idx: int, default=""):
                    idx = col_map.get(name, fallback_idx)
                    return r[idx] if 0 <= idx < len(r) else default

                ph_v = safe_float(get_col("pH", 2))
                do_v = safe_float(get_col("DO_mgL", 3))
                tds_v = safe_float(get_col("TDS_ppm", 4))
                ntu_v = safe_float(get_col("NTU", 6))
                tmp_v = safe_float(get_col("NhietNuoc_C", 7))
                if "WQI" in col_map and col_map["WQI"] < len(r):
                    raw_wqi = r[col_map["WQI"]].strip()
                    wqi_v = safe_int(raw_wqi) if raw_wqi.isdigit() else calc_wqi(ph_v, do_v, tds_v, ntu_v, tmp_v)
                else:
                    wqi_v = calc_wqi(ph_v, do_v, tds_v, ntu_v, tmp_v)

                parsed_rows.append({
                    "time": c0,
                    "seq": safe_int(get_col("Seq", 1)),
                    "ph": ph_v,
                    "do": do_v,
                    "tds": tds_v,
                    "ec": safe_float(get_col("EC_uScm", 5)),
                    "ntu": ntu_v,
                    "temp": tmp_v,
                    "depth": safe_float(get_col("DoSau_m", 8)),
                    "amp": safe_float(get_col("Dong_A", 9)),
                    "bat": safe_float(get_col("Pin_V", 10)),
                    "lat": safe_float(get_col("Lat", 14)),
                    "lng": safe_float(get_col("Lng", 15)),
                    "wqi": wqi_v,
                })
            except Exception:
                continue
        with telemetry_lock:
            history_cache.extend(parsed_rows)
        bridge_log.info("Đã nạp %d bản ghi lịch sử vào bộ đệm RAM tức thì.", len(parsed_rows))
    except Exception as exc:
        bridge_log.debug("Lỗi nạp cache lịch sử: %s", exc)


def append_offline_csv(d: dict, port_name: str):
    """Persist validated telemetry to BOM-safe unified CSV and RAM history_cache."""
    try:
        now_str = dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        row_dict = dict(d)
        row_dict["time"] = now_str
        row_dict["src"] = f"ESP32-Live ({port_name})"
        append_csv_row(CSV_FILE_PATH, row_dict, max_bytes=10 * 1024 * 1024, backups=3)

        hist_entry = {
            "time": now_str,
            "seq": d["seq"],
            "ph": d["ph"],
            "do": d["do"],
            "tds": d["tds"],
            "ec": d["ec"],
            "ntu": d["ntu"],
            "temp": d["temp"],
            "depth": d["dep"],
            "amp": d["amp"],
            "bat": d["bat"],
            "lat": d["lat"],
            "lng": d["lng"],
            "wqi": d.get("wqi", 0),
        }
        with telemetry_lock:
            history_cache.append(hist_entry)
    except OSError as exc:
        bridge_log.debug("Lỗi ghi CSV: %s", exc)


def detect_gcs_candidate_ports(preferred_port=None):
    """Detect candidate USB-Serial COM ports, skipping virtual Bluetooth ports."""
    if list_ports is None:
        return [(preferred_port, "Explicit Port")] if preferred_port else []
    try:
        ports = list(list_ports.comports())
    except Exception:
        ports = []

    filtered = []
    for p in ports:
        desc = (p.description or "").lower()
        hwid = (p.hwid or "").lower()
        if "bluetooth" in desc or "bth" in hwid:
            continue
        filtered.append(p)

    def port_rank(p):
        desc = f"{p.description or ''} {p.manufacturer or ''} {p.hwid or ''}".lower()
        if any(k in desc for k in ("10c4:ea60", "cp210", "ch340", "ch341", "ch343", "ch910", "ftdi")):
            return (0, p.device)
        if any(k in desc for k in ("usb", "serial", "uart", "espressif")):
            return (1, p.device)
        return (2, p.device)

    sorted_ports = sorted(filtered, key=port_rank)
    candidates = [(p.device, p.description or "USB-Serial") for p in sorted_ports]
    if preferred_port:
        candidates = [(preferred_port, "Explicit Port")] + [c for c in candidates if c[0].upper() != preferred_port.upper()]
    return candidates


USV_PACKET_RE = re.compile(r"USV:([^*\r\n]+)\*([0-9A-Fa-f]{2})")
PRF_PACKET_RE = re.compile(r"PRF:([^*\r\n]+)\*([0-9A-Fa-f]{2})")
BIN_PACKET_RE = re.compile(r"BIN:([0-9A-Fa-f]{172})\b")


def parse_usv_telemetry(line: str, port_name: str = "SERIAL") -> bool:
    """Parse and verify USV:, PRF:, or BIN: telemetry line and update latest_telemetry."""
    global last_usv_rx_mono
    is_shared_log = (port_name == "SHARED-LOG")
    try:
        rssi_val = None
        snr_val = None
        link_m = re.search(r"\bLINK:([A-Za-z0-9_]+)", line)
        detected_tier = "WIFI_20HZ" if port_name == "WIFI-UDP" else (link_m.group(1).upper() if link_m else None)
        if "RSSI:" in line and "SNR:" in line:
            try:
                r_part = line.split("RSSI:")[1].split()[0]
                s_part = line.split("SNR:")[1].split()[0]
                rssi_val = int(float(r_part))
                snr_val = float(s_part)
            except Exception:
                pass

        if "BIN:" in line:
            bm = BIN_PACKET_RE.search(line)
            if bm:
                try:
                    raw_bin = bytes.fromhex(bm.group(1))
                    tele_bin = unpack_binary_telemetry_v5(raw_bin)
                except ValueError as bin_exc:
                    with telemetry_lock:
                        latest_telemetry["crc_err"] += 1
                    if not is_shared_log:
                        bridge_log.warning("Goi BIN V5 khong hop le (%s) -> bo goi!", bin_exc)
                    return False

                last_usv_rx_mono = time.monotonic()
                with telemetry_lock:
                    latest_telemetry["online"] = True
                    latest_telemetry["port"] = port_name
                    if rssi_val is not None:
                        latest_telemetry["rssi"] = rssi_val
                    if snr_val is not None:
                        latest_telemetry["snr"] = snr_val
                    for k, v in tele_bin.items():
                        latest_telemetry[k] = v
                    latest_telemetry["age"] = 0
                    latest_telemetry["crc_ok"] += 1
                    if detected_tier and detected_tier != latest_telemetry.get("link_tier"):
                        latest_telemetry["link_tier"] = detected_tier
                        latest_telemetry["ho_cnt"] = int(latest_telemetry.get("ho_cnt", 0)) + 1

                    st_v = tele_bin.get("stage", 0)
                    layer_obj = {
                        "v": True,
                        "ph": tele_bin["ph"],
                        "tds": tele_bin["tds"],
                        "ntu": tele_bin["ntu"],
                        "t": tele_bin["temp"],
                        "do": tele_bin["do"],
                    }
                    if st_v == 3:
                        latest_telemetry["prf"]["s"] = layer_obj
                    elif st_v == 5:
                        latest_telemetry["prf"]["m"] = layer_obj
                    elif st_v == 8:
                        latest_telemetry["prf"]["b"] = layer_obj
                    snapshot = copy.deepcopy(latest_telemetry)

                if tele_bin.get("gps_fix"):
                    check_geofence_violation(tele_bin["lat"], tele_bin["lng"])
                if not is_shared_log:
                    bridge_log.info(
                        "BIN-V5 #%d (HMAC+CRC OK) | pH %.2f | TDS %.0f | NTU %.1f | %.1fC | Pin %.2fV (%d%%) | DoSau %.2fm",
                        tele_bin["seq"], tele_bin["ph"], tele_bin["tds"], tele_bin["ntu"],
                        tele_bin["temp"], tele_bin["bat"], tele_bin["batpct"], tele_bin["dep"],
                    )
                    append_offline_csv(snapshot, port_name)
                return True

        if "[GCS-RAW-RX" in line or "PRF:" in line or "[USV-TX-PRF]" in line:
            pm = PRF_PACKET_RE.search(line)
            if pm:
                prf_payload, crc_hex = pm.group(1), pm.group(2)
                if not verify_crc8(prf_payload, crc_hex, prefix="PRF:"):
                    with telemetry_lock:
                        latest_telemetry["crc_err"] += 1
                    if not is_shared_log:
                        bridge_log.warning("CRC-8 sai tren goi PRF (nhan *%s) -> bo goi!", crc_hex)
                    return False
                layers = prf_payload.split(";")
                if len(layers) >= 3:
                    def _parse_layer(raw_layer):
                        vals = [safe_float(x) for x in raw_layer.split(",")[:5]]
                        while len(vals) < 4:
                            vals.append(0.0)
                        do_v = vals[4] if len(vals) >= 5 else estimate_virtual_do(vals[3], vals[1], vals[0], vals[2])
                        return {"v": True, "ph": vals[0], "tds": vals[1], "ntu": vals[2], "t": vals[3], "do": do_v}

                    s_obj = _parse_layer(layers[0])
                    m_obj = _parse_layer(layers[1])
                    b_obj = _parse_layer(layers[2])
                    last_usv_rx_mono = time.monotonic()
                    with telemetry_lock:
                        latest_telemetry["online"] = True
                        latest_telemetry["prf"]["s"] = s_obj
                        latest_telemetry["prf"]["m"] = m_obj
                        latest_telemetry["prf"]["b"] = b_obj
                        latest_telemetry["crc_ok"] += 1
                        if detected_tier and detected_tier != latest_telemetry.get("link_tier"):
                            latest_telemetry["link_tier"] = detected_tier
                            latest_telemetry["ho_cnt"] = int(latest_telemetry.get("ho_cnt", 0)) + 1
                        prf_snap = copy.deepcopy(latest_telemetry)
                    if not is_shared_log:
                        bridge_log.info(
                            "PRF 3 tang (CRC-8 OK *%s): Mat(0.3m) pH=%.2f TDS=%.0f NTU=%.0f T=%.1fC DO=%.2f | Giua(1.0m) pH=%.2f DO=%.2f | Day(1.8m) pH=%.2f DO=%.2f",
                            crc_hex, s_obj["ph"], s_obj["tds"], s_obj["ntu"], s_obj["t"], s_obj["do"],
                            m_obj["ph"], m_obj["do"], b_obj["ph"], b_obj["do"]
                        )
                        if is_valid_discord_webhook(load_gcs_config().get("discord", "")):
                            threading.Thread(
                                target=send_discord_webhook_py,
                                args=(prf_snap, "profile"),
                                daemon=True,
                            ).start()
                    return True

        if "[GCS-RX " in line and "USV:" not in line:
            return False

        um = USV_PACKET_RE.search(line)
        if not um:
            if "[GCS-RAW-RX" in line and "USV:" in line:
                with telemetry_lock:
                    latest_telemetry["crc_err"] += 1
                if not is_shared_log:
                    bridge_log.warning("Goi USV bi cat cut hoac thieu ma *CRC -> bo goi: %s", line[:100])
            return False

        payload, crc_hex = um.group(1), um.group(2)
        if not verify_crc8(payload, crc_hex, prefix="USV:"):
            with telemetry_lock:
                latest_telemetry["crc_err"] += 1
            if not is_shared_log:
                bridge_log.warning("CRC-8 sai (nhan *%s) -> bo goi: USV:%s", crc_hex, payload[:80])
            return False

        f = payload.split(",")
        if len(f) < 24:
            if not is_shared_log:
                bridge_log.warning("Goi USV thieu truong (%d < 24) -> bo goi", len(f))
            return False

        ph = safe_float(f[0])
        tds = safe_float(f[1])
        ntu = safe_float(f[2])
        temp = safe_float(f[3])
        amp = safe_float(f[4])
        bat = safe_float(f[5])
        roll = safe_float(f[6])
        ct1 = safe_int(f[7]) if len(f) > 7 else 0
        ct2 = safe_int(f[8]) if len(f) > 8 else 0
        pitch = safe_float(f[9]) if len(f) > 9 else 0.0
        hdg = safe_float(f[10]) if len(f) > 10 else 0.0
        lat = safe_float(f[11]) if len(f) > 11 else 0.0
        lng = safe_float(f[12]) if len(f) > 12 else 0.0
        stage = safe_int(f[13]) if len(f) > 13 else 0
        alr = safe_int(f[14]) if len(f) > 14 else 0
        seq = safe_int(f[15]) if len(f) > 15 else 1
        do_val = safe_float(f[16]) if len(f) > 16 else 0.0
        hwm = safe_int(f[17]) if len(f) > 17 else 0
        wqi = safe_int(f[18]) if len(f) > 18 else 0
        mtmp = safe_float(f[19]) if len(f) > 19 else 0.0
        ec_val = safe_float(f[20]) if len(f) > 20 else tds * 2.0
        dep_val = safe_float(f[21]) if len(f) > 21 else 0.0
        adf_val = safe_int(f[22]) if len(f) > 22 else 0
        s3t = safe_float(f[23]) if len(f) > 23 else 0.0
        sats = safe_int(f[24]) if len(f) > 24 else 0
        spd = safe_float(f[25]) if len(f) > 25 else 0.0
        alt = safe_float(f[26]) if len(f) > 26 else 0.0
        homed = safe_float(f[27]) if len(f) > 27 else 0.0
        flags2 = safe_int(f[28]) if len(f) > 28 else 0
        tgthdg = safe_float(f[29]) if len(f) > 29 else 0.0
        dist_f = safe_float(f[30], -1.0) if len(f) > 30 else -1.0
        solv = safe_float(f[31], 0.0) if len(f) > 31 else 0.0
        bstv = safe_float(f[32], 0.0) if len(f) > 32 else 0.0
        solw = safe_float(f[33], 0.0) if len(f) > 33 else 0.0
        samp = safe_float(f[34], 0.0) if len(f) > 34 else 0.0
        pwrst = safe_int(f[35], 0) if len(f) > 35 else 0
        dist_l = safe_float(f[36], -1.0) if len(f) > 36 else -1.0
        dist_r = safe_float(f[37], -1.0) if len(f) > 37 else -1.0
        pos_dists = [v for v in (dist_f, dist_l, dist_r) if v > 0.0]
        dist = min(pos_dists) if pos_dists else -1.0
        ph_mv = safe_int(f[38], 0) if len(f) > 38 else 0
        tds_mv = safe_int(f[39], 0) if len(f) > 39 else 0
        ntu_mv = safe_int(f[40], 0) if len(f) > 40 else 0
        acs_mv = safe_int(f[41], 0) if len(f) > 41 else 0
        bat_mv = safe_int(f[42], 0) if len(f) > 42 else 0
        s3_heap_kb = safe_int(f[43], 0) if len(f) > 43 else 0
        s3_bflags = safe_int(f[44], 0) if len(f) > 44 else 0

        gps_fix = bool((flags2 & 0x0002) if len(f) >= 29 else (sats >= 4 and (abs(lat) > 0.001 or abs(lng) > 0.001)))
        bat_pct = calc_battery_percent(bat)
        watt_val = round(bat * amp, 2)

        last_usv_rx_mono = time.monotonic()
        with telemetry_lock:
            latest_telemetry["online"] = True
            latest_telemetry["port"] = port_name
            if rssi_val is not None:
                latest_telemetry["rssi"] = rssi_val
            if snr_val is not None:
                latest_telemetry["snr"] = snr_val
            latest_telemetry["seq"] = seq
            latest_telemetry["ph"] = ph
            latest_telemetry["tds"] = tds
            latest_telemetry["ec"] = ec_val
            latest_telemetry["ntu"] = ntu
            latest_telemetry["temp"] = temp
            latest_telemetry["mtmp"] = mtmp
            latest_telemetry["amp"] = amp
            latest_telemetry["bat"] = round(bat, 2)
            latest_telemetry["batpct"] = bat_pct
            latest_telemetry["watt"] = watt_val
            latest_telemetry["roll"] = roll
            latest_telemetry["ct1"] = ct1
            latest_telemetry["ct2"] = ct2
            latest_telemetry["pitch"] = pitch
            latest_telemetry["hdg"] = hdg
            latest_telemetry["lat"] = lat
            latest_telemetry["lng"] = lng
            latest_telemetry["gps_fix"] = gps_fix
            latest_telemetry["do"] = do_val
            latest_telemetry["hwm"] = hwm
            latest_telemetry["wqi"] = wqi
            latest_telemetry["dep"] = dep_val
            latest_telemetry["adf"] = adf_val
            latest_telemetry["stage"] = stage
            latest_telemetry["alr"] = alr
            latest_telemetry["flags2"] = flags2
            latest_telemetry["s3t"] = s3t
            latest_telemetry["sats"] = sats
            latest_telemetry["spd"] = spd
            latest_telemetry["alt"] = alt
            latest_telemetry["homed"] = homed
            latest_telemetry["tgthdg"] = tgthdg
            latest_telemetry["dist"] = dist
            latest_telemetry["dist_f"] = dist_f
            latest_telemetry["dist_l"] = dist_l
            latest_telemetry["dist_r"] = dist_r
            latest_telemetry["solv"] = solv
            latest_telemetry["bstv"] = bstv
            latest_telemetry["solw"] = solw
            latest_telemetry["samp"] = samp
            latest_telemetry["pwrst"] = pwrst
            if len(f) >= 45:
                latest_telemetry["ph_mv"] = ph_mv
                latest_telemetry["tds_mv"] = tds_mv
                latest_telemetry["ntu_mv"] = ntu_mv
                latest_telemetry["acs_mv"] = acs_mv
                latest_telemetry["bat_mv"] = bat_mv
                latest_telemetry["s3_heap"] = s3_heap_kb * 1024
                latest_telemetry["s3_bflags"] = s3_bflags
            latest_telemetry["fw"] = FW_VERSION
            latest_telemetry["proto"] = 3
            latest_telemetry["age"] = 0
            latest_telemetry["qcvn"] = calc_qcvn08_grade(ph, do_val, ntu, tds)
            latest_telemetry["qcvn_cls"] = evaluate_qcvn_status(ph, tds, ntu, temp, do_val, adf_val)
            latest_telemetry["crc_ok"] += 1
            if detected_tier and detected_tier != latest_telemetry.get("link_tier"):
                latest_telemetry["link_tier"] = detected_tier
                latest_telemetry["ho_cnt"] = int(latest_telemetry.get("ho_cnt", 0)) + 1

            if stage == 3:
                latest_telemetry["prf"]["s"] = {"v": True, "ph": ph, "tds": tds, "ntu": ntu, "t": temp, "do": do_val}
            elif stage == 5:
                latest_telemetry["prf"]["m"] = {"v": True, "ph": ph, "tds": tds, "ntu": ntu, "t": temp, "do": do_val}
            elif stage == 8:
                latest_telemetry["prf"]["b"] = {"v": True, "ph": ph, "tds": tds, "ntu": ntu, "t": temp, "do": do_val}

            snapshot = copy.deepcopy(latest_telemetry)

        if gps_fix:
            check_geofence_violation(lat, lng)

        if not is_shared_log:
            ok_hw = [HW_NAMES[i] for i in range(len(HW_NAMES)) if (hwm & (1 << i))]
            missing_hw = [HW_NAMES[i] for i in range(len(HW_NAMES)) if not (hwm & (1 << i))]
            hw_str = f"HW: {len(ok_hw)}/{len(HW_NAMES)}" + (f" | THIEU: {','.join(missing_hw)}" if missing_hw else " (100% OK)")
            if dist_l >= 0 or dist_r >= 0:
                dist_log = f"{max(0.0, dist_f):.0f}/{max(0.0, dist_l):.0f}/{max(0.0, dist_r):.0f}cm"
            else:
                dist_log = f"{dist:.0f}cm" if dist >= 0 else "--"
            bridge_log.info(
                "RX #%d (CRC*%s OK) | pH %.2f | TDS %.0f (EC %.0f) | NTU %.0f | %.1fC | Pin %.2fV (%d%%) | Sol %.1fV/%.1fW | Bst %.1fV | Dist %s | DoSau %.2fm | %s",
                seq, crc_hex, ph, tds, ec_val, ntu, temp, bat, bat_pct, solv, solw, bstv, dist_log, dep_val, hw_str
            )
            append_offline_csv(snapshot, port_name)
        return True
    except Exception as exc:
        bridge_log.debug("Loi phan tich goi: %s", exc)
        return False


def handle_raw_line(line: str, source: str = "SERIAL") -> bool:
    """Record a raw line into raw_lines_buffer and parse USV:/PRF:/BIN: telemetry."""
    global raw_line_seq
    txt = (line or "").strip()
    if not txt:
        return False
    with telemetry_lock:
        raw_line_seq += 1
        raw_lines_buffer.append((raw_line_seq, source, txt))
    if "USV:" in txt or "PRF:" in txt or "BIN:" in txt:
        return parse_usv_telemetry(txt, port_name=source)
    return False


def buoy_wifi_udp_thread():
    """Daemon UDP bridge for direct Wi-Fi buoy telemetry RX and PING_USV keepalive TX."""
    global wifi_buoy_udp_sock, last_wifi_rx_ts
    while True:
        sock = None
        try:
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sock.bind(("0.0.0.0", 0))
            sock.settimeout(0.25)
            with telemetry_lock:
                wifi_buoy_udp_sock = sock
            last_ping_mono = 0.0
            last_ping_target = None
            bridge_log.info("[WIFI-UDP] Direct buoy UDP bridge listening on ephemeral port %d", sock.getsockname()[1])

            while True:
                cfg = load_buoy_wifi_config()
                now_m = time.monotonic()
                target = (cfg.get("buoy_ip", ""), int(cfg.get("udp_port", 4210)))
                if cfg.get("enabled") and target[0] and (
                    target != last_ping_target or (now_m - last_ping_mono) >= 2.0
                ):
                    last_ping_mono = now_m
                    last_ping_target = target
                    try:
                        sock.sendto(b"PING_USV", target)
                    except OSError:
                        pass

                try:
                    data, _addr = sock.recvfrom(4096)
                except (socket.timeout, BlockingIOError):
                    continue
                except OSError:
                    break

                if not data:
                    continue
                decoded = data.decode("utf-8", errors="replace")
                for raw_ln in decoded.splitlines():
                    ln = raw_ln.strip()
                    if not ln:
                        continue
                    if "USV:" in ln or "PRF:" in ln or "BIN:" in ln:
                        if handle_raw_line(ln, source="WIFI"):
                            with telemetry_lock:
                                last_wifi_rx_ts = time.time()
                    elif ln.startswith(("PONG", "ACK")):
                        with telemetry_lock:
                            last_wifi_rx_ts = time.time()
        except Exception as exc:
            bridge_log.debug("[WIFI-UDP] UDP bridge error: %s", exc)
        finally:
            with telemetry_lock:
                if wifi_buoy_udp_sock is sock:
                    wifi_buoy_udp_sock = None
            if sock is not None:
                try:
                    sock.close()
                except OSError:
                    pass
        time.sleep(1.0)


def serial_reader_thread(preferred_port=None):
    """Single Serial I/O thread with DTR/RTS pre-open disable, 12s silence cooldown, and SHARED-LOG fallback."""
    global raw_line_seq, last_usv_rx_mono
    log_tail_pos = 0
    silent_ports = {}

    while True:
        now_m = time.monotonic()
        silent_ports = {p: exp for p, exp in silent_ports.items() if exp > now_m}
        all_candidates = detect_gcs_candidate_ports(preferred_port) if serial is not None else []
        candidates = [(p, d) for (p, d) in all_candidates if p not in silent_ports]
        if not candidates and all_candidates:
            candidates = all_candidates

        opened_ser = None
        opened_port = None
        opened_desc = ""

        if serial is not None:
            for port_dev, port_desc in candidates:
                try:
                    s = serial.Serial()
                    s.port = port_dev
                    s.baudrate = 115200
                    s.timeout = 0.15
                    s.write_timeout = 0.5
                    s.dtr = False
                    s.rts = False
                    s.open()
                    opened_ser = s
                    opened_port = port_dev
                    opened_desc = port_desc
                    break
                except (serial.SerialException, OSError):
                    continue

        if opened_ser is not None:
            bridge_log.info("==================================================================")
            bridge_log.info("ChemStation AI Bridge v%s | Đã mở cổng %s (%s) @ 115200 baud", FW_VERSION, opened_port, opened_desc)
            bridge_log.info("Chế độ: Đọc/Ghi 2 chiều Serial + Xác thực CRC-8 phần cứng + Stream Web 3D")
            bridge_log.info("==================================================================")
            with telemetry_lock:
                latest_telemetry["port"] = opened_port

            port_open_mono = time.monotonic()
            valid_frames_on_port = 0

            try:
                while True:
                    serial_write_err = False
                    while not cmd_queue.empty():
                        try:
                            cmd_str = cmd_queue.get_nowait()
                            opened_ser.write(cmd_str.encode("utf-8"))
                            opened_ser.flush()
                            bridge_log.info("[TX-CMD -> %s] %s", opened_port, cmd_str.strip())
                        except (serial.SerialException, OSError) as w_exc:
                            bridge_log.warning("Lỗi ghi lệnh Serial (%s): %s -> ngắt để kết nối lại!", opened_port, w_exc)
                            serial_write_err = True
                            break
                        except Exception as w_exc:
                            bridge_log.warning("Lỗi hàng đợi lệnh Serial (%s): %s", opened_port, w_exc)
                    if serial_write_err:
                        break

                    raw = opened_ser.readline()
                    if not raw:
                        if valid_frames_on_port == 0 and (time.monotonic() - port_open_mono) > 12.0:
                            bridge_log.warning("Cổng %s im lặng >12s (không có khung [GCS-/USV:/PRF:) -> tạm nghỉ 30s, thử cổng khác.", opened_port)
                            silent_ports[opened_port] = time.monotonic() + 30.0
                            break
                        continue

                    txt = raw.decode("utf-8", errors="replace").strip()
                    if not txt:
                        continue

                    with telemetry_lock:
                        raw_line_seq += 1
                        raw_lines_buffer.append((raw_line_seq, opened_port, txt))

                    bridge_log.debug("RX [%s]: %s", opened_port, txt)

                    if "IP: http://" in txt:
                        try:
                            ip_str = txt.split("IP: http://")[1].split()[0]
                            with telemetry_lock:
                                latest_telemetry["ip"] = ip_str
                                latest_telemetry["sta"] = True
                        except Exception:
                            pass

                    if "GCS-Chip:" in txt:
                        try:
                            gcst_str = txt.split("GCS-Chip:")[1].split("C")[0].strip()
                            with telemetry_lock:
                                latest_telemetry["gcst"] = safe_float(gcst_str, latest_telemetry.get("gcst", 0.0))
                        except Exception:
                            pass

                    is_gcs_frame = "[GCS-" in txt
                    if is_gcs_frame:
                        valid_frames_on_port += 1
                        last_usv_rx_mono = time.monotonic()
                        with telemetry_lock:
                            latest_telemetry["online"] = True

                    if "USV:" in txt or "PRF:" in txt or "BIN:" in txt:
                        if parse_usv_telemetry(txt, port_name=opened_port):
                            valid_frames_on_port += 1
            except (serial.SerialException, OSError) as r_exc:
                bridge_log.warning("Mất kết nối cổng %s: %s. Đang chuyển sang chế độ dự phòng...", opened_port, r_exc)
            finally:
                with telemetry_lock:
                    last_usv_rx_mono = 0.0
                    latest_telemetry["online"] = False
                try:
                    opened_ser.close()
                except Exception:
                    pass
            time.sleep(1.0)
        else:
            if os.path.exists(LOG_FILE_PATH):
                try:
                    with open(LOG_FILE_PATH, "r", encoding="utf-8", errors="replace") as lf:
                        lf.seek(0, os.SEEK_END)
                        end_pos = lf.tell()
                        if log_tail_pos == 0 or log_tail_pos > end_pos:
                            log_tail_pos = max(0, end_pos - 4096)
                        lf.seek(log_tail_pos)
                        new_lines = lf.readlines()
                        log_tail_pos = lf.tell()
                        for ln in new_lines:
                            if "USV:" in ln or "PRF:" in ln or "BIN:" in ln:
                                parse_usv_telemetry(ln.strip(), port_name="SHARED-LOG")
                except OSError:
                    pass
            time.sleep(2.0)


def _refresh_ai_summary_bg(ph: float, tds: float, ntu: float, temp: float, do_val: float, cache_key):
    if _ai_client is None:
        return
    try:
        res = _ai_client.analyze_water_data(ph=ph, tds=tds, ntu=ntu, temp=temp, do_val=do_val, mode="auto")
        if res and not str(res).startswith("[Lỗi"):
            with _ai_cache_lock:
                _ai_advice_cache["ts"] = time.monotonic()
                _ai_advice_cache["key"] = cache_key
                _ai_advice_cache["summary"] = str(res).strip()[:600]
    except Exception:
        pass
    finally:
        with _ai_cache_lock:
            _ai_advice_cache["inflight"] = False


def generate_ai_advice(t: dict) -> dict:
    """ChemStation AI Co-Pilot: QCVN 08:2023 diagnostics + per-cell battery check + optional async AI note."""
    ph = t.get("ph", 0.0)
    tds = t.get("tds", 0.0)
    ntu = t.get("ntu", 0.0)
    do_val = t.get("do", 0.0)
    temp = t.get("temp", 0.0)
    dep = t.get("dep", 0.0)
    bat = t.get("bat", 0.0)
    ct1 = t.get("ct1", 0)

    diagnostics = []
    actions = []
    risk_level = "AN TOÀN (A1)"
    badge_color = "emerald"

    if ph <= 0.1 and tds <= 0.1:
        diag_msg = "Chưa nhận được tín hiệu cảm biến từ Phao USV. Vui lòng bật nguồn phao hoặc kiểm tra sóng LoRa."
        rec_msg = "Kiểm tra cổng kết nối USB của trạm bờ hoặc bật chế độ Mô Phỏng (Demo) để trải nghiệm."
        return {
            "status": "CHỜ DỮ LIỆU",
            "risk_level": "CHƯA KẾT NỐI",
            "badge_color": "slate",
            "diagnosis": diag_msg,
            "recommendation": rec_msg,
            "diagnostics": [diag_msg],
            "recommendations": [rec_msg],
            "suggested_cmd": None,
        }

    if ph > 0.1:
        if ph < 5.5:
            diagnostics.append(f"Độ pH rất thấp ({ph:.2f}): Nước có tính axit mạnh, có thể do mưa axit hoặc nước thải công nghiệp.")
            risk_level = "Ô NHIỄM NGUY HIỂM (B2)"
            badge_color = "red"
        elif ph < 6.5:
            diagnostics.append(f"Độ pH hơi thấp ({ph:.2f}): Tính axit nhẹ, cần theo dõi xu hướng biến thiên.")
            if risk_level != "Ô NHIỄM NGUY HIỂM (B2)":
                risk_level = "CẢNH BÁO (B1)"
                badge_color = "amber"
        elif ph > 9.0:
            diagnostics.append(f"Độ pH rất cao ({ph:.2f}): Môi trường kiềm mạnh hoặc hiện tượng tảo nở hoa (Eutrophication).")
            risk_level = "Ô NHIỄM NGUY HIỂM (B2)"
            badge_color = "red"

    if tds > 1200:
        diagnostics.append(f"TDS vượt mức ({tds:.0f} ppm): Tổng chất rắn hòa tan cao, nguy cơ xâm nhập mặn hoặc nhiễm ion kim loại.")
        risk_level = "Ô NHIỄM NGUY HIỂM (B2)"
        badge_color = "red"
    elif tds > 500:
        diagnostics.append(f"TDS ở mức khá cao ({tds:.0f} ppm): Vượt ngưỡng khuyến nghị sinh hoạt trực tiếp.")
        if risk_level == "AN TOÀN (A1)":
            risk_level = "CẢNH BÁO (B1)"
            badge_color = "amber"

    if ntu > 150:
        diagnostics.append(f"Độ đục cao ({ntu:.0f} NTU): Nước bị vẩn đục nặng do phù sa lơ lửng hoặc dòng xả đáy.")
        risk_level = "Ô NHIỄM NGUY HIỂM (B2)"
        badge_color = "red"
    elif ntu > 50:
        diagnostics.append(f"Độ đục vừa phải ({ntu:.0f} NTU): Phù hợp tưới tiêu nhưng cần lắng lọc cho sinh hoạt.")

    if do_val > 0.1 and do_val < 4.0:
        diagnostics.append(f"Oxy hòa tan DO cạn kiệt ({do_val:.2f} mg/L): Nguy cơ ngạt thở cho thủy sinh vật và bốc mùi yếm khí.")
        risk_level = "Ô NHIỄM NGUY HIỂM (B2)"
        badge_color = "red"

    if ct1 == 1:
        diagnostics.append("Cảnh báo Công tắc CT1 kích hoạt: Lồng tời đã chạm đáy bùn hồ. Tự động bảo vệ chống kẹt cáp!")
        actions.append("Kích hoạt thu tời khẩn cấp về 0.0m.")

    cells = calc_battery_cell_count(bat)
    if cells > 0:
        v_cell = bat / cells
        if v_cell < 3.26:
            diagnostics.append(f"Điện áp Pin {cells}S thấp ({bat:.2f}V, {v_cell:.2f}V/cell): Dưới ngưỡng an toàn của cell Li-ion.")
            actions.append("Kích hoạt lệnh Tự hành về Home GPS (GOTO_HOME) trước khi cạn pin.")

    if not diagnostics:
        diagnostics.append(f"Mọi thông số (pH={ph:.2f}, TDS={tds:.0f}ppm, NTU={ntu:.0f}, DO={do_val:.2f}mg/L, T={temp:.1f}°C) đều nằm trong giới hạn QCVN 08:2023/BTNMT mức A1/A2.")

    if not actions:
        if dep < 0.5:
            actions.append("Thực hiện đo phân tầng tự động 3 mức độ sâu (0.3m -> 1.0m -> 1.8m) để khảo sát cột nước.")
        else:
            actions.append("Kích hoạt bơm lấy mẫu tự động 20s để lưu mẫu phân tích phòng thí nghiệm.")

    ai_note = ""
    if _ai_client is not None:
        cache_key = (round(ph, 1), round(tds, -1), round(ntu, -1), round(temp, 0), round(do_val, 1))
        now_m = time.monotonic()
        trigger_bg = False
        with _ai_cache_lock:
            if _ai_advice_cache["key"] == cache_key and (now_m - _ai_advice_cache["ts"]) < 60.0:
                ai_note = _ai_advice_cache["summary"]
            elif not _ai_advice_cache["inflight"] and (now_m - _ai_advice_cache["ts"]) >= 30.0:
                _ai_advice_cache["inflight"] = True
                trigger_bg = True
        if trigger_bg:
            threading.Thread(
                target=_refresh_ai_summary_bg,
                args=(ph, tds, ntu, temp, do_val, cache_key),
                daemon=True,
            ).start()

    q_grade = calc_qcvn08_grade(ph, do_val, ntu, tds)
    out = {
        "status": "ĐÃ PHÂN TÍCH",
        "grade": q_grade,
        "risk_level": risk_level,
        "badge_color": badge_color,
        "diagnosis": " | ".join(diagnostics),
        "recommendation": " | ".join(actions),
        "diagnostics": diagnostics,
        "recommendations": actions,
        "timestamp": dt.datetime.now().strftime("%H:%M:%S"),
    }
    if ai_note:
        out["ai_model_note"] = ai_note
    return out


def is_valid_discord_webhook(url: str) -> bool:
    u = str(url or "").strip()
    return u.startswith("https://discord.com/api/webhooks/") or u.startswith("https://discordapp.com/api/webhooks/")


def send_discord_webhook_py(tele: dict, mode: str = "tele", custom_msg: str = None, webhook_url: str = None):
    """Send a synchronized ChemStation AI v5.0 embed to Discord Webhook."""
    url = str(webhook_url or load_gcs_config().get("discord") or os.environ.get("DISCORD_WEBHOOK_URL", "")).strip()
    if not is_valid_discord_webhook(url):
        return False, 0, "Discord Webhook URL chưa cấu hình hoặc không hợp lệ"

    t = tele or {}
    seq = safe_int(t.get("seq"), 0)
    ph = safe_float(t.get("ph"), 0.0)
    do_v = safe_float(t.get("do"), 0.0)
    tds = safe_float(t.get("tds"), 0.0)
    ec = safe_float(t.get("ec"), 0.0)
    ntu = safe_float(t.get("ntu"), 0.0)
    temp = safe_float(t.get("temp"), 0.0)
    bat = safe_float(t.get("bat"), 0.0)
    batpct = safe_int(t.get("batpct"), 0)
    amp = safe_float(t.get("amp"), 0.0)
    solv = safe_float(t.get("solv"), 0.0)
    solw = safe_float(t.get("solw"), 0.0)
    bstv = safe_float(t.get("bstv"), 0.0)
    dep = safe_float(t.get("dep"), 0.0)
    df = safe_float(t.get("dist_f"), -1.0)
    dl = safe_float(t.get("dist_l"), -1.0)
    dr = safe_float(t.get("dist_r"), -1.0)
    wqi = safe_int(t.get("wqi"), 0)
    qcvn = str(t.get("qcvn") or calc_qcvn08_grade(ph, do_v, ntu, tds))
    tier = str(t.get("link_tier") or t.get("link_mode") or "LORA_RF")
    ho_cnt = safe_int(t.get("ho_cnt"), 0)
    rssi = safe_int(t.get("rssi"), -110)
    snr = safe_float(t.get("snr"), 0.0)
    hwm = safe_int(t.get("hwm"), 0)
    ok_hw = sum(1 for i in range(len(HW_NAMES)) if (hwm & (1 << i)))
    alr = safe_int(t.get("alr"), 0)
    lat = safe_float(t.get("lat"), 0.0)
    lng = safe_float(t.get("lng"), 0.0)
    sats = safe_int(t.get("sats"), 0)

    if mode == "test":
        title = custom_msg or "✅ [TEST ĐỒNG BỘ] KẾT NỐI DISCORD WEBHOOK TỪ CHEMSTATION PC/GCS THÀNH CÔNG!"
        color = 0x00E8C6
    elif mode == "alert":
        title = custom_msg or "🚨 [CẢNH BÁO KHẨN CẤP] USV PHÁT HIỆN SỰ CỐ / Ô NHIỄM!"
        color = 0xFF445C
    elif mode == "profile":
        title = custom_msg or "🔬 [HỒ SƠ ĐO 3 TẦNG] KẾT QUẢ QUAN TRẮC MẶT - GIỮA - ĐÁY"
        color = 0x38BDF8
    else:
        title = custom_msg or f"🌊 [USV CHEMSTATION] BÁO CÁO QUAN TRẮC ĐỒNG BỘ | GÓI #{seq}"
        color = 0x2AEE92 if wqi >= 75 else (0xFFB224 if wqi >= 50 else 0xFF445C)

    dist_txt = f"LD/T:{max(0.0, df):.0f} L:{max(0.0, dl):.0f} R:{max(0.0, dr):.0f} cm" if max(df, dl, dr) > 0 else "--"
    prf = t.get("prf") or {}
    if mode == "profile" and any((prf.get(k) or {}).get("v") for k in ("s", "m", "b")):
        s, m, b = prf.get("s") or {}, prf.get("m") or {}, prf.get("b") or {}
        water_val = (
            f"• **Mặt (0.3m)**: pH `{safe_float(s.get('ph')):0.2f}` | TDS `{safe_float(s.get('tds')):0.0f}` | DO `{safe_float(s.get('do')):0.2f}`\n"
            f"• **Giữa (1.0m)**: pH `{safe_float(m.get('ph')):0.2f}` | TDS `{safe_float(m.get('tds')):0.0f}` | DO `{safe_float(m.get('do')):0.2f}`\n"
            f"• **Đáy (1.8m)**: pH `{safe_float(b.get('ph')):0.2f}` | TDS `{safe_float(b.get('tds')):0.0f}` | DO `{safe_float(b.get('do')):0.2f}`"
        )
    else:
        water_val = (
            f"• **pH**: `{ph:.2f}` | **DO**: `{do_v:.2f} mg/L`\n"
            f"• **TDS**: `{tds:.0f} ppm` (`EC {ec:.0f}`) | **NTU**: `{ntu:.0f}`\n"
            f"• **Nhiệt**: `{temp:.1f}°C` | **WQI**: `{wqi}/100` (`QCVN {qcvn}`)"
        )

    payload = {
        "username": "USV ChemStation AI v5.0",
        "embeds": [{
            "title": title,
            "color": color,
            "fields": [
                {"name": "🧪 CHẤT LƯỢNG NƯỚC", "value": water_val, "inline": False},
                {"name": "📡 TRI-LINK & CẢM BIẾN", "value": f"• **Link**: `{tier}` (**HO#{ho_cnt}**) | **RF**: `{rssi}dBm / SNR {snr:.1f}`\n• **LiDAR/JSN**: `{dist_txt}` | **Tời**: `{dep:.2f} m`\n• **Phần cứng**: `{ok_hw}/{len(HW_NAMES)} OK` | **Alerts**: `0x{alr:02X}`", "inline": True},
                {"name": "⚡ NĂNG LƯỢNG & GPS", "value": f"• **Pin**: `{bat:.2f}V ({batpct}%)` | **I**: `{amp:.2f}A`\n• **Solar**: `{solv:.1f}V/{solw:.1f}W` | **Boost**: `{bstv:.1f}V`\n• **GPS**: `{lat:.5f}, {lng:.5f}` (`{sats} SV`)", "inline": True},
            ],
            "footer": {"text": f"ChemStation AI {FW_VERSION} • Đồng bộ PC ↔ GCS ↔ Phao ↔ Cloud"},
            "timestamp": dt.datetime.now(dt.timezone.utc).isoformat(),
        }],
    }
    try:
        req = urllib.request.Request(
            url,
            data=json.dumps(_sanitize_json_val(payload), allow_nan=False).encode("utf-8"),
            headers={"Content-Type": "application/json", "User-Agent": f"ChemStation-Py/{FW_VERSION}"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=10) as resp:
            ok = resp.status in (200, 204)
            with telemetry_lock:
                latest_telemetry["discord_last_status"] = int(resp.status)
                if ok:
                    latest_telemetry["discord_ok"] = int(latest_telemetry.get("discord_ok", 0)) + 1
            return ok, int(resp.status), ""
    except urllib.error.HTTPError as he:
        with telemetry_lock:
            latest_telemetry["discord_last_status"] = int(he.code)
        return False, int(he.code), f"Discord HTTP {he.code}"
    except Exception as exc:
        with telemetry_lock:
            latest_telemetry["discord_last_status"] = -1
        return False, -1, str(exc)


def discord_auto_reporter_thread():
    """Background worker sending periodic 60s reports and instant critical alerts to Discord."""
    last_tele_ts = 0.0
    last_alert_ts = 0.0
    while True:
        time.sleep(2.0)
        cfg = load_gcs_config()
        url = (cfg.get("discord") or "").strip()
        if not is_valid_discord_webhook(url):
            continue
        snap = build_telemetry_snapshot()
        if not snap.get("online"):
            continue
        now_m = time.monotonic()
        alr = safe_int(snap.get("alr"), 0)
        leak = bool(safe_int(snap.get("s3_bflags"), 0) & 0x08)
        sar_on = bool((snap.get("sar") or {}).get("active"))
        is_crit = leak or sar_on or (alr & 0x0F) != 0
        if is_crit and (now_m - last_alert_ts >= 60.0):
            last_alert_ts = now_m
            send_discord_webhook_py(snap, mode="alert", webhook_url=url)
        elif now_m - last_tele_ts >= 60.0:
            last_tele_ts = now_m
            send_discord_webhook_py(snap, mode="tele", webhook_url=url)


def fetch_thermal_snapshot() -> dict:
    """Fetch thermal array from ESP32-CAM /thermal (SSRF-checked) or fall back to buoy telemetry."""
    cam_cfg = load_cam_config()
    cam_url = (cam_cfg.get("snapshot_url") or cam_cfg.get("stream_url") or "").strip()
    if cam_url:
        try:
            parts = urllib.parse.urlsplit(cam_url)
            if parts.scheme in ("http", "https") and parts.netloc:
                thermal_url = urllib.parse.urlunsplit((parts.scheme, parts.netloc, "/thermal", "", ""))
                if is_valid_camera_url(thermal_url):
                    req = urllib.request.Request(thermal_url, headers={"User-Agent": "USV-Thermal-Bridge/1.0"})
                    with _cam_opener.open(req, timeout=1.5) as resp:
                        if resp.status == 200:
                            raw_txt = resp.read(262144).decode("utf-8", errors="replace")
                            payload = json.loads(raw_txt)
                            if isinstance(payload, dict):
                                grid = payload.get("grid") if isinstance(payload.get("grid"), list) else []
                                return {
                                    "ok": True,
                                    "source": "esp32_cam",
                                    "min_c": payload.get("min_c"),
                                    "max_c": payload.get("max_c"),
                                    "avg_c": payload.get("avg_c"),
                                    "hotspot_pct": payload.get("hotspot_pct"),
                                    "grid": grid,
                                }
        except Exception:
            pass

    snap = build_telemetry_snapshot()
    if snap.get("has_thermal"):
        return {
            "ok": True,
            "source": "telemetry_proxy",
            "min_c": None,
            "max_c": snap.get("thermal_max_c"),
            "avg_c": None,
            "hotspot_pct": None,
            "grid": [],
        }
    return {
        "ok": True,
        "source": "offline",
        "min_c": None,
        "max_c": None,
        "avg_c": None,
        "hotspot_pct": None,
        "grid": [],
    }


def _compute_series_stats(values: list) -> dict:
    """Compute count, mean, median, sample SD, min, max for finite numeric values."""
    clean = []
    for v in values:
        try:
            f = float(v)
            if math.isfinite(f):
                clean.append(f)
        except (TypeError, ValueError):
            continue
    n = len(clean)
    if n == 0:
        return {"count": 0, "mean": None, "median": None, "sd": None, "min": None, "max": None}
    s = sorted(clean)
    mean_v = sum(s) / n
    mid = n // 2
    median_v = s[mid] if (n % 2 == 1) else ((s[mid - 1] + s[mid]) / 2.0)
    sd_v = math.sqrt(sum((x - mean_v) ** 2 for x in s) / (n - 1)) if n >= 2 else 0.0
    return {
        "count": n,
        "mean": round(mean_v, 3),
        "median": round(median_v, 3),
        "sd": round(sd_v, 3),
        "min": round(s[0], 3),
        "max": round(s[-1], 3),
    }


def build_stratified_csv_bytes(rows: list, snap: dict) -> bytes:
    """Build UTF-8 CSV export containing QCVN 08:2023 rank and 3-depth stratification markers."""
    import io

    buf = io.StringIO()
    writer = csv.writer(buf)
    writer.writerow([
        "Timestamp", "Layer", "Depth_m", "pH", "DO_mgL", "TDS_ppm",
        "NTU", "Temp_C", "WQI", "QCVN_08_2023", "Stratification_Note",
    ])
    now_str = dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    prf = (snap or {}).get("prf") or {}
    strat = evaluate_stratification_anomaly(prf.get("s") or {}, prf.get("m") or {}, prf.get("b") or {})
    strat_note = ",".join(strat.get("anomalies") or []) or ("NORMAL" if strat.get("valid") else "N/A")

    for key, label, depth_m in (("s", "Surface_0.3m", 0.3), ("m", "Mid_1.0m", 1.0), ("b", "Bottom_1.8m", 1.8)):
        layer = prf.get(key)
        if isinstance(layer, dict) and layer.get("v"):
            ph = safe_float(layer.get("ph"), 0.0)
            do_v = safe_float(layer.get("do"), 0.0)
            tds = safe_float(layer.get("tds"), 0.0)
            ntu = safe_float(layer.get("ntu"), 0.0)
            temp = safe_float(layer.get("t"), 0.0)
            wqi = calc_wqi(ph, do_v, tds, ntu, temp)
            grade = calc_qcvn08_grade(ph, do_v, ntu, tds)
            writer.writerow([now_str, label, f"{depth_m:.1f}", f"{ph:.2f}", f"{do_v:.2f}", f"{tds:.0f}", f"{ntu:.1f}", f"{temp:.1f}", wqi, grade, strat_note])

    for r in (rows or []):
        ph = safe_float(r.get("ph"), 0.0)
        do_v = safe_float(r.get("do"), 0.0)
        tds = safe_float(r.get("tds"), 0.0)
        ntu = safe_float(r.get("ntu"), 0.0)
        temp = safe_float(r.get("temp"), 0.0)
        dep = safe_float(r.get("depth"), 0.0)
        wqi = safe_int(r.get("wqi"), 0) or calc_wqi(ph, do_v, tds, ntu, temp)
        grade = calc_qcvn08_grade(ph, do_v, ntu, tds)
        layer_tag = "Bottom" if dep >= 1.4 else ("Mid" if dep >= 0.7 else "Surface")
        writer.writerow([
            str(r.get("time") or now_str),
            layer_tag,
            f"{dep:.2f}",
            f"{ph:.2f}",
            f"{do_v:.2f}",
            f"{tds:.0f}",
            f"{ntu:.1f}",
            f"{temp:.1f}",
            wqi,
            grade,
            "SURVEY_ROW",
        ])

    return buf.getvalue().encode("utf-8-sig")


def build_report_brief_html(rows: list, snap: dict) -> str:
    """Render self-contained printable KHKT Scientific Report Brief HTML."""
    now_str = dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    rows = rows or []
    metrics = [
        ("pH", [r.get("ph") for r in rows if safe_float(r.get("ph"), 0.0) > 0.0]),
        ("DO (mg/L)", [r.get("do") for r in rows if safe_float(r.get("do"), 0.0) > 0.0]),
        ("TDS (ppm)", [r.get("tds") for r in rows if safe_float(r.get("tds"), 0.0) > 0.0]),
        ("Turbidity (NTU)", [r.get("ntu") for r in rows if safe_float(r.get("ntu"), 0.0) >= 0.0]),
        ("Water Temp (C)", [r.get("temp") for r in rows if safe_float(r.get("temp"), 0.0) > 0.0]),
        ("VN-WQI", [r.get("wqi") for r in rows if safe_int(r.get("wqi"), 0) > 0]),
    ]

    def _fmt(v):
        return "--" if v is None else f"{v:.2f}" if isinstance(v, float) else str(v)

    stat_rows_html = []
    for label, vals in metrics:
        st = _compute_series_stats(vals)
        stat_rows_html.append(
            f"<tr><td>{saxutils.escape(label)}</td><td>{st['count']}</td>"
            f"<td>{_fmt(st['mean'])}</td><td>{_fmt(st['median'])}</td>"
            f"<td>{_fmt(st['sd'])}</td><td>{_fmt(st['min'])}</td><td>{_fmt(st['max'])}</td></tr>"
        )

    grades = {"A": 0, "B": 0, "C": 0, "D": 0}
    for r in rows:
        g = calc_qcvn08_grade(
            safe_float(r.get("ph"), 0.0),
            safe_float(r.get("do"), 0.0),
            safe_float(r.get("ntu"), 0.0),
            safe_float(r.get("tds"), 0.0),
        )
        if g in grades:
            grades[g] += 1
    total_graded = sum(grades.values())

    route_m = 0.0
    prev_pt = None
    for r in rows:
        la = safe_float(r.get("lat"), 0.0)
        ln = safe_float(r.get("lng"), 0.0)
        if abs(la) < 0.001 and abs(ln) < 0.001:
            continue
        if prev_pt is not None:
            route_m += haversine_m(prev_pt[0], prev_pt[1], la, ln)
        prev_pt = (la, ln)

    prf = (snap or {}).get("prf") or {}
    strat = evaluate_stratification_anomaly(prf.get("s") or {}, prf.get("m") or {}, prf.get("b") or {})
    strat_rows = []
    for key, title in (("s", "Mat (0.3m)"), ("m", "Giua (1.0m)"), ("b", "Day (1.8m)")):
        ly = prf.get(key) or {}
        if ly.get("v"):
            strat_rows.append(
                f"<tr><td>{title}</td><td>{safe_float(ly.get('ph'), 0.0):.2f}</td>"
                f"<td>{safe_float(ly.get('do'), 0.0):.2f}</td><td>{safe_float(ly.get('tds'), 0.0):.0f}</td>"
                f"<td>{safe_float(ly.get('ntu'), 0.0):.1f}</td><td>{safe_float(ly.get('t'), 0.0):.1f}</td></tr>"
            )
    if not strat_rows:
        strat_rows.append("<tr><td colspan='6'>Chua co du lieu phan tang 3 do sau</td></tr>")

    qcvn_items = " | ".join(
        f"Muc {k}: {v} ({(v * 100.0 / total_graded):.1f}%)" if total_graded else f"Muc {k}: 0"
        for k, v in grades.items()
    )
    anomalies_str = ", ".join(strat.get("anomalies") or []) or "Khong phat hien bat thuong phan tang"

    return f"""<!DOCTYPE html>
<html lang="vi">
<head>
<meta charset="utf-8">
<title>ChemStation AI USV - KHKT Scientific Report Brief</title>
<style>
  body {{ font-family: Arial, Helvetica, sans-serif; color: #0f172a; margin: 28px; line-height: 1.45; }}
  h1 {{ font-size: 20px; margin: 0 0 6px; color: #0b3c5d; }}
  h2 {{ font-size: 15px; margin: 18px 0 8px; border-bottom: 1px solid #cbd5e1; padding-bottom: 4px; color: #0f172a; }}
  .meta {{ font-size: 12px; color: #475569; margin-bottom: 14px; }}
  table {{ width: 100%; border-collapse: collapse; margin-bottom: 12px; font-size: 13px; }}
  th, td {{ border: 1px solid #cbd5e1; padding: 6px 8px; text-align: left; }}
  th {{ background: #f1f5f9; }}
  .box {{ background: #f8fafc; border: 1px solid #cbd5e1; padding: 10px 12px; border-radius: 6px; font-size: 13px; }}
  .btn {{ padding: 8px 14px; background: #0284c7; color: #fff; border: 0; border-radius: 5px; cursor: pointer; font-size: 13px; }}
  @media print {{ .no-print {{ display: none; }} body {{ margin: 12mm; }} }}
</style>
</head>
<body>
  <div class="no-print" style="float:right"><button class="btn" onclick="window.print()">In / Luu PDF</button></div>
  <h1>CHEMSTATION AI USV - BAO CAO KHOA HOC KHKT</h1>
  <div class="meta">Firmware: {saxutils.escape(str(FW_VERSION))} | Timestamp Seal: {saxutils.escape(now_str)} | Tong mau khao sat: {len(rows)} | Quãng duong GPS: {route_m:.1f} m ({route_m / 1000.0:.3f} km)</div>

  <h2>1. Thong ke mo ta chat luong nuoc (Mean, Median, SD, Min, Max)</h2>
  <table>
    <thead><tr><th>Chi tieu</th><th>N</th><th>Mean</th><th>Median</th><th>SD</th><th>Min</th><th>Max</th></tr></thead>
    <tbody>{"".join(stat_rows_html)}</tbody>
  </table>

  <h2>2. Phan bo chat luong nuoc theo QCVN 08:2023/BTNMT</h2>
  <div class="box">{saxutils.escape(qcvn_items)}</div>

  <h2>3. Tom tat phan tang 3 do sau (Surface / Mid / Bottom)</h2>
  <table>
    <thead><tr><th>Tang nuoc</th><th>pH</th><th>DO (mg/L)</th><th>TDS (ppm)</th><th>NTU</th><th>Nhiet do (C)</th></tr></thead>
    <tbody>{"".join(strat_rows)}</tbody>
  </table>
  <div class="box">
    Delta T (Day - Mat): {strat.get('delta_temp_bot_surf', 0.0):.2f} C |
    Delta pH (Day - Mat): {strat.get('delta_ph_bot_surf', 0.0):.2f} |
    Delta DO (Mat - Day): {strat.get('delta_do_surf_bot', 0.0):.2f} mg/L |
    Chan doan: <strong>{saxutils.escape(anomalies_str)}</strong>
  </div>
</body>
</html>"""


class GcsWebHandler(BaseHTTPRequestHandler):
    timeout = 10

    def log_message(self, format, *args):
        pass

    def end_headers(self):
        self.send_header("X-Content-Type-Options", "nosniff")
        super().end_headers()

    def send_cors_headers(self):
        origin = (self.headers.get("Origin") or "").strip()
        self.send_header("Vary", "Origin")
        if _is_allowed_origin(origin):
            self.send_header("Access-Control-Allow-Origin", origin)
            self.send_header("Access-Control-Allow-Credentials", "true")
            self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
            self.send_header("Access-Control-Allow-Headers", "Content-Type, X-GCS-Token")
            if (self.headers.get("Access-Control-Request-Private-Network") or "").lower() == "true":
                self.send_header("Access-Control-Allow-Private-Network", "true")

    def _is_csrf_safe(self) -> bool:
        """Verify Origin and Sec-Fetch-Site headers on state-changing POST requests."""
        origin = (self.headers.get("Origin") or "").strip()
        sec_site = (self.headers.get("Sec-Fetch-Site") or "").strip().lower()
        host_hdr = (self.headers.get("Host") or "").strip().lower()

        if origin:
            if not _is_allowed_origin(origin):
                try:
                    origin_netloc = urllib.parse.urlsplit(origin).netloc.lower()
                except ValueError:
                    origin_netloc = ""
                if not (host_hdr and origin_netloc == host_hdr):
                    self._send_json(403, {"ok": False, "err": "Forbidden: Cross-site Origin rejected"})
                    return False

        if sec_site == "cross-site" and not (origin and _is_allowed_origin(origin)):
            self._send_json(403, {"ok": False, "err": "Forbidden: Cross-site Sec-Fetch-Site rejected"})
            return False

        return True

    def _send_json(self, code: int, obj: dict, extra_headers: list = None):
        clean_obj = _sanitize_json_val(obj)
        payload_bytes = json.dumps(clean_obj, ensure_ascii=False, allow_nan=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(payload_bytes)))
        self.send_cors_headers()
        if extra_headers:
            for k, v in extra_headers:
                self.send_header(k, v)
        self.end_headers()
        self.wfile.write(payload_bytes)

    def _get_session_cookie(self) -> str:
        raw_cookie = self.headers.get("Cookie") or ""
        for part in raw_cookie.split(";"):
            k, _, v = part.strip().partition("=")
            if k == "gcs_session" and v:
                return v.strip()
        return ""

    def _check_auth_quiet(self) -> bool:
        req_tok = (self.headers.get("X-GCS-Token") or "").strip()
        if req_tok and hmac.compare_digest(req_tok, GCS_ADMIN_TOKEN):
            return True
        sid = self._get_session_cookie()
        if not sid:
            return False
        now = time.monotonic()
        with _auth_lock:
            expired = [k for k, exp in _sessions.items() if exp <= now]
            for k in expired:
                _sessions.pop(k, None)
            for stored_sid, exp in _sessions.items():
                if hmac.compare_digest(sid, stored_sid) and exp > now:
                    return True
        return False

    def _is_authorized(self, query=None) -> bool:
        if self._check_auth_quiet():
            return True
        self._send_json(401, {"ok": False, "err": "Unauthorized: Valid X-GCS-Token or session required"})
        return False

    def do_OPTIONS(self):
        self.send_response(204)
        self.send_cors_headers()
        self.end_headers()

    def do_POST(self):
        url_parts = urllib.parse.urlparse(self.path)
        path = url_parts.path
        if not self._is_csrf_safe():
            return

        raw_len = self.headers.get("Content-Length")
        try:
            content_length = int(raw_len) if raw_len is not None else 0
        except ValueError:
            self._send_json(400, {"ok": False, "err": "Invalid Content-Length"})
            return
        if content_length < 0 or content_length > MAX_BODY_BYTES:
            self._send_json(413, {"ok": False, "err": "Payload Too Large"})
            return

        body = self.rfile.read(content_length).decode("utf-8", errors="replace") if content_length > 0 else ""
        ctype_hdr = (self.headers.get("Content-Type") or "").split(";", 1)[0].strip().lower()
        req_data = {}
        if body.strip():
            if ctype_hdr == "application/x-www-form-urlencoded":
                parsed_qs = urllib.parse.parse_qs(body, keep_blank_values=True)
                req_data = {k: (v[0] if len(v) == 1 else v) for k, v in parsed_qs.items()}
            else:
                try:
                    parsed_json = json.loads(body)
                    if isinstance(parsed_json, dict):
                        req_data = parsed_json
                except Exception:
                    req_data = {}

        if path == "/api/login":
            client_ip = self.client_address[0] if self.client_address else "unknown"
            now = time.monotonic()
            with _auth_lock:
                expired_ips = [
                    ip for ip, rec in _login_failures.items()
                    if (now - rec.get("ts", 0.0)) > LOGIN_FAIL_TTL_SEC and rec.get("lock_until", 0.0) <= now
                ]
                for ip in expired_ips:
                    _login_failures.pop(ip, None)
                fail_rec = _login_failures.get(client_ip)
                if fail_rec and fail_rec.get("lock_until", 0.0) > now:
                    retry_after = round(fail_rec["lock_until"] - now, 1)
                    self._send_json(429, {"ok": False, "err": f"Too many failed logins, retry in {retry_after}s"})
                    return

            tok = str(req_data.get("token", "")).strip()
            if tok and hmac.compare_digest(tok, GCS_ADMIN_TOKEN):
                sid = secrets.token_urlsafe(32)
                with _auth_lock:
                    _login_failures.pop(client_ip, None)
                    while len(_sessions) >= MAX_SESSIONS:
                        _sessions.popitem(last=False)
                    _sessions[sid] = time.monotonic() + SESSION_TTL_SEC
                cookie_val = f"gcs_session={sid}; HttpOnly; SameSite=Strict; Path=/; Max-Age={SESSION_TTL_SEC}"
                self._send_json(200, {"ok": True}, extra_headers=[("Set-Cookie", cookie_val)])
                return

            with _auth_lock:
                rec = _login_failures.pop(client_ip, {"count": 0, "lock_until": 0.0, "ts": now})
                rec["count"] += 1
                rec["ts"] = now
                if rec["count"] >= LOGIN_FAIL_LIMIT:
                    rec["lock_until"] = now + LOGIN_LOCKOUT_SEC
                    rec["count"] = 0
                while len(_login_failures) >= LOGIN_FAIL_MAX_IPS:
                    _login_failures.popitem(last=False)
                _login_failures[client_ip] = rec
            self._send_json(401, {"ok": False, "err": "Invalid token"})
            return

        if path == "/api/ai_consult":
            if not self._is_authorized():
                return
            with telemetry_lock:
                snapshot = copy.deepcopy(latest_telemetry)
            advice = generate_ai_advice(snapshot)
            self._send_json(200, advice)
            return

        elif path == "/api/cmd":
            query = urllib.parse.parse_qs(url_parts.query)
            for k, v in req_data.items():
                if isinstance(v, list):
                    query[k] = [str(x) for x in v]
                else:
                    query[k] = [str(v)]
            self.handle_cmd_request(query)
            return

        elif path == "/api/cam_config":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            cfg = load_cam_config()
            raw_url = req_data.get("url")
            stream_url = req_data.get("stream_url", raw_url)
            snap_url = req_data.get("snapshot_url")
            if stream_url is not None:
                su = str(stream_url).strip()
                if not is_valid_camera_url(su):
                    self._send_json(400, {"ok": False, "err": "Invalid or blocked camera URL"})
                    return
                cfg["stream_url"] = su
                cfg["enabled"] = bool(su)
                if snap_url is None:
                    cfg["snapshot_url"] = derive_cam_snapshot_url(su)
            if snap_url is not None:
                snu = str(snap_url).strip()
                if not is_valid_camera_url(snu):
                    self._send_json(400, {"ok": False, "err": "Invalid or blocked snapshot URL"})
                    return
                cfg["snapshot_url"] = snu
            if req_data.get("mode") in ("auto", "surface_shore", "underwater"):
                cfg["mode"] = req_data["mode"]
            if "enabled" in req_data:
                cfg["enabled"] = bool(req_data["enabled"])
            if isinstance(req_data.get("label"), str):
                lbl = sanitize_serial_line(req_data["label"])[:64]
                if lbl:
                    cfg["label"] = lbl
            save_cam_config(cfg)
            self._send_json(200, {
                "ok": True,
                "url": cfg.get("stream_url", ""),
                "stream_url": cfg.get("stream_url", ""),
                "snapshot_url": cfg.get("snapshot_url", ""),
                "mode": cfg.get("mode", "auto"),
                "config": cfg,
            })
            return

        elif path == "/api/vision_report":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            objs = req_data.get("objects") if isinstance(req_data.get("objects"), list) else []
            zones = req_data.get("zones") if isinstance(req_data.get("zones"), dict) else {}
            people_cnt = safe_int(req_data.get("people_count", 0), 0, 0, 50)
            victim_conf = safe_int(req_data.get("victim_conf", 0), 0, 0, 100)
            v_lat = safe_float(req_data.get("victim_lat", 0.0), 0.0, -90.0, 90.0)
            v_lng = safe_float(req_data.get("victim_lng", 0.0), 0.0, -180.0, 180.0)
            with telemetry_lock:
                latest_telemetry["vision"] = {
                    "people_count": people_cnt,
                    "objects": objs[:24],
                    "zones": zones,
                    "domain": str(req_data.get("domain", "auto"))[:24],
                    "sea_state": str(req_data.get("sea_state", "--"))[:48],
                    "clarity": safe_int(req_data.get("underwater_clarity", req_data.get("clarity", 0)), 0, 0, 100),
                    "ts": int(time.time()),
                }
                if victim_conf >= 75:
                    latest_telemetry["sar"] = {
                        "active": True,
                        "conf": victim_conf,
                        "lat": v_lat,
                        "lng": v_lng,
                        "dep": False,
                        "ts": int(time.time()),
                    }
            self._send_json(200, {"ok": True, "queued": ""})
            return

        elif path == "/api/sar_victim":
            global _last_sar_drop_ts
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            conf = safe_int(req_data.get("conf", query.get("conf", ["85"])[0]), 85, 0, 100)
            lat = safe_float(req_data.get("lat", query.get("lat", ["0"])[0]), 0.0, -90.0, 90.0)
            lng = safe_float(req_data.get("lng", query.get("lng", ["0"])[0]), 0.0, -180.0, 180.0)
            drop = 1 if is_truthy(req_data.get("drop", req_data.get("auto_drop", query.get("drop", ["0"])[0]))) else 0
            if drop:
                now_m = time.monotonic()
                with _sar_lock:
                    if (now_m - _last_sar_drop_ts) < SAR_DROP_COOLDOWN_SEC:
                        self._send_json(429, {"ok": False, "err": "SAR CO2 drop rate-limited"})
                        return
                    _last_sar_drop_ts = now_m
            with telemetry_lock:
                latest_telemetry["sar"] = {
                    "active": True,
                    "conf": conf,
                    "lat": lat,
                    "lng": lng,
                    "dep": bool(drop),
                    "ts": int(time.time()),
                }
            queued_cmd = enqueue_victim_cmd(conf, lat, lng, drop)
            self._send_json(200, {"ok": True, "cmd": queued_cmd})
            return

        elif path == "/api/survey_grid":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            wps = req_data.get("waypoints") if isinstance(req_data.get("waypoints"), list) else []
            pts_raw = str(req_data.get("pts") or (query.get("pts") or [""])[0] or "").strip()
            coords = []
            for item in wps[:WAYPOINT_MAX_COUNT]:
                if isinstance(item, dict):
                    la = safe_float(item.get("lat"), 0.0, -90.0, 90.0)
                    ln = safe_float(item.get("lng"), 0.0, -180.0, 180.0)
                    if abs(la) > 0.0001 or abs(ln) > 0.0001:
                        coords.append((la, ln))
            if not coords and pts_raw:
                for chunk in pts_raw.split(";")[:WAYPOINT_MAX_COUNT]:
                    parts = [p.strip() for p in chunk.split(",")]
                    if len(parts) >= 2:
                        la = safe_float(parts[0], 0.0, -90.0, 90.0)
                        ln = safe_float(parts[1], 0.0, -180.0, 180.0)
                        if abs(la) > 0.0001 or abs(ln) > 0.0001:
                            coords.append((la, ln))
            if not coords:
                self._send_json(400, {"ok": False, "err": "Không có tọa độ điểm lưới hợp lệ!"})
                return
            enq = ["WP_CLEAR"] + [f"WP_ADD:{la:.6f},{ln:.6f}" for (la, ln) in coords] + ["WP_START"]
            sent = 0
            for c_str in enq:
                if enqueue_serial_cmd(c_str):
                    sent += 1
                else:
                    break
            self._send_json(200, {"ok": True, "count": len(coords), "enqueued": sent})
            return

        elif path == "/api/config":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            cfg = load_gcs_config()
            for k in ("url", "discord", "ssid"):
                if k in req_data and req_data[k] is not None:
                    val = sanitize_serial_line(str(req_data[k]))
                    if k == "url" and val and not val.startswith("https://"):
                        self._send_json(400, {"ok": False, "err": "url must start with https://"})
                        return
                    if k == "discord" and val and not (
                        val.startswith("https://discord.com/api/webhooks/")
                        or val.startswith("https://discordapp.com/api/webhooks/")
                    ):
                        self._send_json(400, {"ok": False, "err": "Invalid Discord webhook URL"})
                        return
                    cfg[k] = val[:512]
            save_gcs_config(cfg)
            if "url" in req_data and cfg.get("url"):
                enqueue_serial_cmd(f"SYNC_URL:{cfg['url']}")
            if "discord" in req_data:
                enqueue_serial_cmd(f"DC_URL:{cfg.get('discord', '')}")
            self._send_json(200, {"ok": True})
            return

        elif path == "/api/discord_test":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            test_url = str(req_data.get("url") or req_data.get("discord") or req_data.get("webhook") or (query.get("url") or [""])[0] or "").strip()
            snap = build_telemetry_snapshot()
            ok, st_code, err_msg = send_discord_webhook_py(snap, mode="test", webhook_url=test_url or None)
            self._send_json(200 if ok else 400, {"ok": ok, "status": st_code, "err": err_msg})
            return

        elif path == "/api/wifi_buoy_config":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            cfg = load_buoy_wifi_config()
            if "enabled" in req_data and req_data["enabled"] is not None:
                cfg["enabled"] = is_truthy(req_data["enabled"])
            if "buoy_ip" in req_data and req_data["buoy_ip"] is not None:
                ip_val = str(req_data["buoy_ip"]).strip()
                if not _is_valid_buoy_host(ip_val):
                    self._send_json(400, {"ok": False, "err": "Invalid buoy_ip"})
                    return
                cfg["buoy_ip"] = ip_val
            if "udp_port" in req_data and req_data["udp_port"] is not None:
                raw_port = req_data["udp_port"]
                if isinstance(raw_port, bool):
                    self._send_json(400, {"ok": False, "err": "udp_port must be 1024..65535"})
                    return
                try:
                    port_val = int(str(raw_port).strip())
                except (TypeError, ValueError):
                    self._send_json(400, {"ok": False, "err": "udp_port must be 1024..65535"})
                    return
                if not (1024 <= port_val <= 65535):
                    self._send_json(400, {"ok": False, "err": "udp_port must be 1024..65535"})
                    return
                cfg["udp_port"] = port_val
            save_buoy_wifi_config(cfg)
            now_ts = time.time()
            with telemetry_lock:
                rx_ts = last_wifi_rx_ts
                joy_snap = dict(last_joy_state)
            wifi_online = (rx_ts > 0.0) and ((now_ts - rx_ts) < 3.5)
            wifi_age = round(max(0.0, now_ts - rx_ts), 2) if rx_ts > 0.0 else None
            self._send_json(200, {
                "ok": True,
                "enabled": cfg["enabled"],
                "buoy_ip": cfg["buoy_ip"],
                "udp_port": cfg["udp_port"],
                "config": cfg,
                "wifi_buoy_online": wifi_online,
                "wifi_rx_age_s": wifi_age,
                "last_joy_state": joy_snap,
            })
            return

        elif path == "/api/joy":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            thr_raw = req_data.get("thr", query.get("thr", ["0"])[0])
            str_raw = req_data.get("str", req_data.get("steer", query.get("str", query.get("steer", ["0"]))[0]))
            winch_raw = req_data.get("winch", req_data.get("w", query.get("winch", query.get("w", [None]))[0]))
            res = send_joy_command(thr_raw, str_raw, winch_raw)
            self._send_json(200, res)
            return

        elif path == "/api/cmd_hmac":
            global _cmd_last_seq
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            for k, v in req_data.items():
                query[k] = [str(x) for x in v] if isinstance(v, list) else [str(v)]

            packet_raw = str(req_data.get("packet") or (query.get("packet") or [""])[0] or "").strip()
            if packet_raw:
                if "*" not in packet_raw or "~" not in packet_raw or ":" not in packet_raw:
                    self._send_json(400, {"ok": False, "err": "Malformed signed packet"})
                    return
                body_part, crc_part = packet_raw.rsplit("*", 1)
                if not verify_crc8(body_part, crc_part, prefix=""):
                    self._send_json(403, {"ok": False, "err": "Invalid packet CRC-8"})
                    return
                cmd_part, tail_part = body_part.rsplit("~", 1)
                seq_part, sig_part = tail_part.split(":", 1)
                with _cmd_hmac_lock:
                    if not verify_hmac_command(cmd_part, seq_part, sig_part, last_seq=_cmd_last_seq):
                        self._send_json(403, {"ok": False, "err": "Invalid or replayed HMAC signature"})
                        return
                    _cmd_last_seq = safe_int(seq_part, _cmd_last_seq)
                out_cmd = sanitize_serial_line(cmd_part) if is_truthy(req_data.get("unwrap")) else sanitize_serial_line(packet_raw)
                enq = 1 if (out_cmd and enqueue_serial_cmd(out_cmd)) else 0
                self._send_json(200, {"ok": True, "enqueued": enq, "cmds": [out_cmd] if enq else [], "seq": _cmd_last_seq})
                return

            cmds_to_send = self._translate_query_cmds(query)
            if not cmds_to_send and "cmd" in req_data and req_data["cmd"] is not None:
                c_raw = sanitize_serial_line(str(req_data["cmd"]))
                if c_raw:
                    cmds_to_send.append(c_raw)
            if not cmds_to_send:
                self._send_json(400, {"ok": False, "err": "No command specified"})
                return

            seq_raw = req_data.get("seq", req_data.get("hmac_seq", (query.get("seq") or query.get("hmac_seq") or [0])[0]))
            sig_raw = str(req_data.get("sig", req_data.get("hmac_sig", (query.get("sig") or query.get("hmac_sig") or [""])[0])) or "").strip()
            target_cmd = sanitize_serial_line(str(req_data.get("cmd") or cmds_to_send[0]))
            with _cmd_hmac_lock:
                if not verify_hmac_command(target_cmd, seq_raw, sig_raw, last_seq=_cmd_last_seq):
                    self._send_json(403, {"ok": False, "err": "Invalid or replayed HMAC signature"})
                    return
                _cmd_last_seq = safe_int(seq_raw, _cmd_last_seq)
                seq_used = _cmd_last_seq

            forward_signed = is_truthy(req_data.get("forward_signed"))
            clean_cmds = []
            enqueued = 0
            for c_str in cmds_to_send:
                out_c = sign_hmac_command(c_str, seq_used) if forward_signed else sanitize_serial_line(c_str)
                if out_c and enqueue_serial_cmd(out_c):
                    enqueued += 1
                    clean_cmds.append(out_c)
            self._send_json(200, {"ok": True, "enqueued": enqueued, "cmds": clean_cmds, "seq": seq_used})
            return

        elif path == "/api/geofence":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            mode = str(req_data.get("mode", "off")).strip().lower()
            if mode not in ("circle", "polygon", "off"):
                self._send_json(400, {"ok": False, "err": "mode must be circle, polygon, or off"})
                return
            poly = _normalize_polygon(req_data.get("polygon"))
            if mode == "polygon" and len(poly) < 3:
                self._send_json(400, {"ok": False, "err": "polygon mode requires >= 3 valid vertices"})
                return
            saved = save_geofence_config({
                "mode": mode,
                "center_lat": req_data.get("center_lat", 0.0),
                "center_lng": req_data.get("center_lng", 0.0),
                "radius_m": req_data.get("radius_m", 200.0),
                "polygon": poly,
                "auto_rth": is_truthy(req_data.get("auto_rth", True)),
            })
            self._send_json(200, {"ok": True, "geofence": saved})
            return

        elif path == "/api/mission/polygon":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            poly = _normalize_polygon(req_data.get("polygon"))
            if len(poly) < 3:
                self._send_json(400, {"ok": False, "err": "polygon requires >= 3 valid [lat, lng] vertices"})
                return
            spacing_m = safe_float(req_data.get("spacing_m", 15.0), 15.0, 2.0, 500.0)
            heading_deg = safe_float(req_data.get("heading_deg", 0.0), 0.0, -360.0, 360.0)
            waypoints = plan_polygon_lawnmower(poly, spacing_m=spacing_m, heading_deg=heading_deg, max_waypoints=POLYGON_MAX_WAYPOINTS)
            if not waypoints:
                self._send_json(400, {"ok": False, "err": "Unable to generate waypoints inside polygon"})
                return
            enqueued = 0
            if is_truthy(req_data.get("auto_start")):
                cmds = ["WP_CLR"] + [f"WP_ADD:{wp['lat']:.6f},{wp['lng']:.6f}" for wp in waypoints] + ["WP_START"]
                for c_str in cmds:
                    if enqueue_serial_cmd(c_str):
                        enqueued += 1
                    else:
                        break
            self._send_json(200, {"ok": True, "waypoints": waypoints, "count": len(waypoints), "enqueued": enqueued})
            return

        self._send_json(404, {"ok": False, "err": "Not Found"})

    def _serve_public_file(self, rel_path: str, content_type_override: str = None) -> bool:
        """Serve a file contained strictly inside PUBLIC_DIR."""
        rel_clean = rel_path.lstrip("/").replace("\\", "/")
        if not rel_clean or ".." in rel_clean.split("/"):
            return False
        real_pub = os.path.realpath(PUBLIC_DIR)
        real_target = os.path.realpath(os.path.join(real_pub, rel_clean))
        if not (real_target == real_pub or real_target.startswith(real_pub + os.sep)):
            return False
        if not os.path.isfile(real_target):
            return False

        ext = os.path.splitext(real_target)[1].lower()
        mime_map = {
            ".html": "text/html; charset=utf-8",
            ".js": "application/javascript; charset=utf-8",
            ".json": "application/json; charset=utf-8",
            ".css": "text/css; charset=utf-8",
            ".png": "image/png",
            ".jpg": "image/jpeg",
            ".jpeg": "image/jpeg",
            ".svg": "image/svg+xml",
            ".ico": "image/x-icon",
            ".webp": "image/webp",
        }
        if os.path.basename(real_target) == "manifest.json":
            ctype = "application/manifest+json; charset=utf-8"
        else:
            ctype = content_type_override or mime_map.get(ext, "application/octet-stream")

        with open(real_target, "rb") as f:
            data = f.read()
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(data)))
        self.send_cors_headers()
        self.end_headers()
        self.wfile.write(data)
        return True

    def do_GET(self):
        url_parts = urllib.parse.urlparse(self.path)
        path = url_parts.path

        if path == "/api/telemetry":
            self._send_json(200, build_telemetry_snapshot())
            return

        elif path == "/api/diag":
            snap = build_telemetry_snapshot()
            cfg = load_gcs_config()
            w_cfg = load_buoy_wifi_config()
            with telemetry_lock:
                rx_mono = last_usv_rx_mono
                raw_cnt = len(raw_lines_buffer)
            s_port = str(snap.get("port", "") or "")
            rx_age = round(max(0.0, time.monotonic() - rx_mono), 1) if rx_mono > 0 else 0.0
            dc_cfg = is_valid_discord_webhook(cfg.get("discord", ""))
            gs_cfg = bool(cfg.get("url", "").startswith("https://"))
            self._send_json(200, {
                "ok": True,
                "fw": FW_VERSION,
                "online": snap.get("online", False),
                "link_tier": snap.get("link_tier", "LORA_RF"),
                "link_mode": snap.get("link_mode", "LORA/4G"),
                "ho_cnt": snap.get("ho_cnt", 0),
                "serial_port": s_port,
                "serial_rx_age_s": rx_age,
                "queue_len": cmd_queue.qsize(),
                "raw_lines_count": raw_cnt,
                "wifi_buoy_online": snap.get("wifi_buoy_online", False),
                "wifi_buoy_ip": w_cfg.get("buoy_ip", "192.168.5.1"),
                "wifi_udp_port": w_cfg.get("udp_port", 4210),
                "wifi_rx_age_s": snap.get("wifi_rx_age_s"),
                "mot_l": snap.get("mot_l", 0),
                "mot_r": snap.get("mot_r", 0),
                "hwm": snap.get("hwm", 0),
                "adf": snap.get("adf", 0),
                "adc_mv": [snap.get("ph_mv", 0), snap.get("tds_mv", 0), snap.get("ntu_mv", 0), snap.get("acs_mv", 0), snap.get("bat_mv", 0)],
                "s3_heap": snap.get("s3_heap", 0),
                "s3_bflags": snap.get("s3_bflags", 0),
                "crc_ok": snap.get("crc_ok", 0),
                "crc_err": snap.get("crc_err", 0),
                "sim4g_trb": snap.get("sim4g_trb", True),
                "trilink": snap.get("trilink", 0),
                "discord_configured": dc_cfg,
                "discord_ok": snap.get("discord_ok", 0),
                "discord_last_status": snap.get("discord_last_status", 0),
                "gsheets_configured": gs_cfg,
                "sync": {
                    "discord_configured": dc_cfg,
                    "discord_ok": snap.get("discord_ok", 0),
                    "discord_last_status": snap.get("discord_last_status", 0),
                    "gsheets_configured": gs_cfg,
                    "serial_port": s_port,
                    "wifi_buoy_online": snap.get("wifi_buoy_online", False),
                },
                "telemetry": snap,
            })
            return

        elif path == "/api/discord_test":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            test_url = str((query.get("url") or [""])[0] or "").strip()
            snap = build_telemetry_snapshot()
            ok, st_code, err_msg = send_discord_webhook_py(snap, mode="test", webhook_url=test_url or None)
            self._send_json(200 if ok else 400, {"ok": ok, "status": st_code, "err": err_msg})
            return

        elif path == "/api/stream":
            self.close_connection = True
            try:
                self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            except Exception:
                pass
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream; charset=utf-8")
            self.send_header("Cache-Control", "no-cache")
            self.send_header("X-Accel-Buffering", "no")
            self.send_cors_headers()
            self.end_headers()
            try:
                while True:
                    snap = build_telemetry_snapshot()
                    payload = json.dumps(_sanitize_json_val(snap), ensure_ascii=False, allow_nan=False)
                    self.wfile.write(f"data: {payload}\n\n".encode("utf-8"))
                    self.wfile.flush()
                    time.sleep(0.1)
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, TimeoutError, OSError):
                pass
            return

        elif path == "/api/wifi_buoy_config":
            cfg = load_buoy_wifi_config()
            now_ts = time.time()
            with telemetry_lock:
                rx_ts = last_wifi_rx_ts
                joy_snap = dict(last_joy_state)
            wifi_online = (rx_ts > 0.0) and ((now_ts - rx_ts) < 3.5)
            wifi_age = round(max(0.0, now_ts - rx_ts), 2) if rx_ts > 0.0 else None
            self._send_json(200, {
                "ok": True,
                "enabled": cfg["enabled"],
                "buoy_ip": cfg["buoy_ip"],
                "udp_port": cfg["udp_port"],
                "config": cfg,
                "wifi_buoy_online": wifi_online,
                "wifi_rx_age_s": wifi_age,
                "last_joy_state": joy_snap,
            })
            return

        elif path == "/api/health":
            with telemetry_lock:
                rx_mono = last_usv_rx_mono
            rx_age = round(max(0.0, time.monotonic() - rx_mono), 1) if rx_mono > 0 else 0.0
            self._send_json(200, {
                "ok": True,
                "pid": os.getpid(),
                "uptime_s": round(max(0.0, time.monotonic() - _server_start_mono), 1),
                "threads": threading.active_count(),
                "rss_mb": _get_process_rss_mb(),
                "serial_rx_age_s": rx_age,
                "queue_len": cmd_queue.qsize(),
            })
            return

        elif path == "/api/auth_status":
            self._send_json(200, {"authenticated": bool(self._check_auth_quiet())})
            return

        elif path == "/api/ai_consult":
            if not self._is_authorized():
                return
            with telemetry_lock:
                snapshot = copy.deepcopy(latest_telemetry)
            advice = generate_ai_advice(snapshot)
            self._send_json(200, advice)
            return

        elif path == "/api/history":
            with telemetry_lock:
                rows_out = copy.deepcopy(list(history_cache))
            self._send_json(200, {"ok": True, "count": len(rows_out), "rows": rows_out})
            return

        elif path == "/api/healer_status":
            status_obj = {"status": "IDLE", "total_checks": 0, "issues_detected": 0, "issues_healed": 0, "recent_incidents": []}
            if os.path.exists(HEALER_STATUS_PATH):
                try:
                    with open(HEALER_STATUS_PATH, "r", encoding="utf-8") as hf:
                        status_obj = json.load(hf)
                except Exception:
                    pass
            self._send_json(200, status_obj)
            return

        elif path == "/api/config":
            if not self._is_authorized():
                return
            cfg = load_gcs_config()
            out = dict(cfg)
            out["authorized"] = True
            self._send_json(200, out)
            return

        elif path == "/api/login":
            ok = self._check_auth_quiet()
            self._send_json(200 if ok else 401, {"ok": ok})
            return

        elif path == "/api/raw_line":
            if not self._is_authorized():
                return
            query = urllib.parse.parse_qs(url_parts.query)
            since_id = safe_int(query.get("since", ["0"])[0], 0)
            with telemetry_lock:
                max_id = raw_line_seq
                lines_out = [
                    {"id": seq_id, "port": p_name, "line": ln}
                    for (seq_id, p_name, ln) in raw_lines_buffer
                    if seq_id > since_id
                ]
            self._send_json(200, {"lines": lines_out, "max_id": max_id})
            return

        elif path in ("/api/cmd", "/api/sar_victim", "/api/joy"):
            self._send_json(405, {"ok": False, "err": "Method Not Allowed (use POST)"})
            return

        elif path == "/api/cam_config":
            cfg = load_cam_config()
            self._send_json(200, {
                "ok": True,
                "url": cfg.get("stream_url", ""),
                "stream_url": cfg.get("stream_url", ""),
                "snapshot_url": cfg.get("snapshot_url", ""),
                "mode": cfg.get("mode", "auto"),
                "config": cfg,
            })
            return

        elif path == "/api/cam_stream":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            cam_url = str((query.get("url") or [""])[0] or "").strip()
            if not cam_url:
                cam_url = load_cam_config().get("stream_url", "")
            if not cam_url or not is_valid_camera_url(cam_url):
                self._send_json(400, {"ok": False, "err": "Invalid or blocked camera URL"})
                return
            if not CAM_STREAM_SEMAPHORE.acquire(blocking=False):
                self._send_json(503, {"ok": False, "err": "Too many concurrent camera streams (max 3)"})
                return
            headers_sent = False
            try:
                try:
                    self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                except Exception:
                    pass
                try:
                    req = urllib.request.Request(cam_url, headers={"User-Agent": "USV-LiveStream/3.0"})
                    with _cam_opener.open(req, timeout=8.0) as res:
                        raw_ctype = str(res.headers.get("Content-Type") or "multipart/x-mixed-replace;boundary=chemstation_cam_frame_7482")
                        ctype = raw_ctype.replace("\r", "").replace("\n", "").strip()
                        base_mime = ctype.split(";", 1)[0].strip().lower()
                        if base_mime not in _ALLOWED_CAM_STREAM_MIMES:
                            self._send_json(502, {"ok": False, "err": f"Disallowed camera stream MIME: {base_mime}"})
                            return
                        self.send_response(200)
                        self.send_header("Content-Type", ctype)
                        self.send_header("Cache-Control", "no-store, no-cache, must-revalidate")
                        self.send_header("Connection", "close")
                        self.send_cors_headers()
                        self.end_headers()
                        headers_sent = True
                        while True:
                            chunk = res.read(4096)
                            if not chunk:
                                break
                            self.wfile.write(chunk)
                            self.wfile.flush()
                except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, TimeoutError):
                    pass
                except Exception as exc:
                    if not headers_sent:
                        try:
                            self._send_json(502, {"ok": False, "err": f"Stream proxy error: {exc}"})
                        except Exception:
                            pass
            finally:
                CAM_STREAM_SEMAPHORE.release()
            return

        elif path == "/api/cam_proxy":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            cam_url = str((query.get("url") or [""])[0] or "").strip()
            if not cam_url:
                cfg = load_cam_config()
                cam_url = cfg.get("snapshot_url") or cfg.get("stream_url") or ""
            prefer_capture = str((query.get("prefer_capture") or ["1"])[0] or "1") != "0"
            if not cam_url or not is_valid_camera_url(cam_url):
                self._send_json(400, {"ok": False, "err": "Invalid or blocked camera URL"})
                return

            def fetch_single_frame(target_url: str, timeout_s: float):
                req = urllib.request.Request(target_url, headers={"User-Agent": "USV-OmniVision-Proxy/2.0"})
                with _cam_opener.open(req, timeout=timeout_s) as res:
                    raw_ctype = str(res.headers.get("Content-Type") or "image/jpeg")
                    ctype = raw_ctype.replace("\r", "").replace("\n", "").strip()
                    base_mime = ctype.split(";", 1)[0].strip().lower()
                    if base_mime == "multipart/x-mixed-replace" or "multipart" in base_mime:
                        raw_buf = b""
                        deadline = time.time() + min(2.5, timeout_s)
                        while time.time() < deadline and len(raw_buf) < 2_097_152:
                            chunk = res.read(16384)
                            if not chunk:
                                break
                            raw_buf += chunk
                            soi = raw_buf.find(b"\xff\xd8")
                            if soi >= 0:
                                eoi = raw_buf.find(b"\xff\xd9", soi + 2)
                                if eoi >= 0:
                                    return raw_buf[soi : eoi + 2], "image/jpeg"
                        return b"", "image/jpeg"
                    if base_mime not in _ALLOWED_CAM_PROXY_MIMES:
                        raise ValueError(f"Disallowed camera proxy MIME: {base_mime}")
                    return res.read(4_194_304), base_mime

            try:
                raw_buf = b""
                ctype = "image/jpeg"
                if prefer_capture and ("/stream" in cam_url or ":81" in cam_url):
                    snap_candidate = derive_cam_snapshot_url(cam_url)
                    if snap_candidate and snap_candidate != cam_url and is_valid_camera_url(snap_candidate):
                        try:
                            raw_buf, ctype = fetch_single_frame(snap_candidate, 1.8)
                        except Exception:
                            raw_buf = b""
                if not raw_buf:
                    raw_buf, ctype = fetch_single_frame(cam_url, 4.0)
                if not raw_buf:
                    self._send_json(502, {"ok": False, "err": "Empty camera frame"})
                    return
                self.send_response(200)
                self.send_header("Content-Type", ctype)
                self.send_header("Cache-Control", "no-store")
                self.send_cors_headers()
                self.send_header("Content-Length", str(len(raw_buf)))
                self.end_headers()
                self.wfile.write(raw_buf)
            except Exception as exc:
                self._send_json(502, {"ok": False, "err": f"Camera proxy error: {exc}"})
            return

        elif path == "/api/vision_report":
            with telemetry_lock:
                vis = copy.deepcopy(latest_telemetry.get("vision") or {})
                sar = copy.deepcopy(latest_telemetry.get("sar") or {})
            self._send_json(200, {"ok": True, "vision": vis, "sar": sar})
            return

        elif path == "/api/geofence":
            gf = load_geofence_config()
            with telemetry_lock:
                violated = bool(latest_telemetry.get("geofence_violated", False))
            with _geofence_lock:
                last_rth = _last_geofence_rth_ts
            self._send_json(200, {"ok": True, "geofence": gf, "violated": violated, "last_rth_ts": last_rth})
            return

        elif path == "/api/thermal":
            self._send_json(200, fetch_thermal_snapshot())
            return

        elif path == "/api/export/gpx":
            if not self._is_authorized():
                return
            with telemetry_lock:
                rows = copy.deepcopy(list(history_cache))
            now_str = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
            utc_now_iso = dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
            gpx_lines = [
                '<?xml version="1.0" encoding="UTF-8"?>',
                '<gpx version="1.1" creator="ChemStation AI USV Server" xmlns="http://www.topografix.com/GPX/1/1">',
                "  <metadata>",
                "    <name>USV Water Quality Survey</name>",
                f"    <time>{saxutils.escape(utc_now_iso)}</time>",
                "  </metadata>",
                "  <trk>",
                "    <name>USV_Survey_Track</name>",
                "    <trkseg>",
            ]
            for r in rows:
                lat = r.get("lat", 0.0)
                lng = r.get("lng", 0.0)
                if abs(lat) < 0.001 and abs(lng) < 0.001:
                    continue
                dep = r.get("depth", 0.0)
                t_raw = str(r.get("time", "")).strip()
                t_iso = ""
                if t_raw:
                    try:
                        parsed_dt = dt.datetime.strptime(t_raw, "%Y-%m-%d %H:%M:%S")
                        t_iso = parsed_dt.astimezone(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
                    except Exception:
                        t_iso = t_raw
                wqi = r.get("wqi", 0)
                ph = r.get("ph", 0.0)
                tds = r.get("tds", 0.0)
                ntu = r.get("ntu", 0.0)
                gpx_lines.append(f'      <trkpt lat="{lat:.6f}" lon="{lng:.6f}">')
                gpx_lines.append(f"        <ele>{-dep:.2f}</ele>")
                if t_iso:
                    gpx_lines.append(f"        <time>{saxutils.escape(t_iso)}</time>")
                gpx_lines.append(f"        <desc>WQI:{wqi} pH:{ph:.2f} TDS:{tds:.0f} NTU:{ntu:.0f}</desc>")
                gpx_lines.append("      </trkpt>")
            gpx_lines.append("    </trkseg>")
            gpx_lines.append("  </trk>")
            gpx_lines.append("</gpx>")
            gpx_bytes = "\n".join(gpx_lines).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/gpx+xml; charset=utf-8")
            self.send_header("Content-Disposition", f'attachment; filename="usv_survey_{now_str}.gpx"')
            self.send_header("Content-Length", str(len(gpx_bytes)))
            self.send_cors_headers()
            self.end_headers()
            self.wfile.write(gpx_bytes)
            return

        elif path == "/api/export/csv":
            if not self._is_authorized():
                return
            now_str = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
            if os.path.exists(CSV_FILE_PATH):
                file_size = os.path.getsize(CSV_FILE_PATH)
                self.send_response(200)
                self.send_header("Content-Type", "text/csv; charset=utf-8")
                self.send_header("Content-Disposition", f'attachment; filename="usv_survey_{now_str}.csv"')
                self.send_header("Content-Length", str(file_size))
                self.send_cors_headers()
                self.end_headers()
                with open(CSV_FILE_PATH, "rb") as f:
                    while True:
                        chunk = f.read(65536)
                        if not chunk:
                            break
                        self.wfile.write(chunk)
            else:
                csv_bytes = b"No data recorded yet\n"
                self.send_response(200)
                self.send_header("Content-Type", "text/csv; charset=utf-8")
                self.send_header("Content-Disposition", f'attachment; filename="usv_survey_{now_str}.csv"')
                self.send_header("Content-Length", str(len(csv_bytes)))
                self.send_cors_headers()
                self.end_headers()
                self.wfile.write(csv_bytes)
            return

        elif path == "/api/export/stratified_csv":
            if not self._is_authorized():
                return
            now_str = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
            with telemetry_lock:
                rows = copy.deepcopy(list(history_cache))
            snap = build_telemetry_snapshot()
            csv_bytes = build_stratified_csv_bytes(rows, snap)
            self.send_response(200)
            self.send_header("Content-Type", "text/csv; charset=utf-8")
            self.send_header("Content-Disposition", f'attachment; filename="usv_stratified_{now_str}.csv"')
            self.send_header("Content-Length", str(len(csv_bytes)))
            self.send_cors_headers()
            self.end_headers()
            self.wfile.write(csv_bytes)
            return

        elif path == "/api/export/report_brief":
            if not self._is_authorized():
                return
            with telemetry_lock:
                rows = copy.deepcopy(list(history_cache))
            snap = build_telemetry_snapshot()
            html_bytes = build_report_brief_html(rows, snap).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(html_bytes)))
            self.send_cors_headers()
            self.end_headers()
            self.wfile.write(html_bytes)
            return

        elif path in ("/console", "/console.html"):
            if self._serve_public_file("console.html"):
                return

        elif path in ("/cockpit", "/pilot", "/cockpit.html"):
            if self._serve_public_file("cockpit.html"):
                return

        elif path in ("/cloud", "/mobile", "/cloud.html"):
            if self._serve_public_file("cloud_dashboard_mobile.html"):
                return

        elif path in ("/map", "/gps", "/satellite", "/map.html"):
            if self._serve_public_file("map.html"):
                return

        elif path in ("/model3d", "/hardware3d", "/hardware_3d", "/hardware_3d.html"):
            if self._serve_public_file("hardware_3d.html"):
                return

        elif path in ("/diag", "/xray", "/diag.html"):
            if self._serve_public_file("diag.html"):
                return

        elif path in ("/", "", "/sentinel", "/dashboard", "/studio", "/ai", "/sentinel.html", "/index.html"):
            if self._serve_public_file("index.html"):
                return
            if self._serve_public_file("aqua_sentinel_dashboard.html"):
                return
            html_dash = self.load_dashboard_html().encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(html_dash)))
            self.send_cors_headers()
            self.end_headers()
            self.wfile.write(html_dash)
            return

        elif path in ("/3d", "/3d.html"):
            html_3d = self.load_3d_html().encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(html_3d)))
            self.send_cors_headers()
            self.end_headers()
            self.wfile.write(html_3d)
            return

        else:
            if self._serve_public_file(path):
                return

        self._send_json(404, {"ok": False, "err": f"Not Found: {path}"})

    def _translate_query_cmds(self, query) -> list:
        """Translate high-level dashboard query/body parameters into USV serial commands."""
        def _flag(key: str) -> bool:
            return key in query and bool(query[key]) and is_truthy(query[key][0])

        m_val = safe_int(query.get("m", ["0"])[0], 0, -255, 255)
        r_val = safe_int(query.get("r", ["90"])[0], 90, 0, 180)
        cmds_to_send = []

        if _flag("auto") or query.get("w", [""])[0] == "3":
            cmds_to_send.append("CMD:0,90,3")
        elif _flag("winch_home") or query.get("w", [""])[0] == "2":
            cmds_to_send.append("CMD:0,90,2")
        elif _flag("winch_down") or query.get("w", [""])[0] == "1":
            cmds_to_send.append("CMD:0,90,1")
        elif _flag("winch_stop") or query.get("w", [""])[0] == "7":
            cmds_to_send.append("CMD:0,90,7")
        elif _flag("clean"):
            cmds_to_send.append("CMD:0,90,19")
        elif _flag("sample"):
            cmds_to_send.append("CMD:0,90,18")
        elif _flag("inch_dn") or _flag("inch_down"):
            cmds_to_send.append("CMD:0,90,14")
        elif _flag("inch_up"):
            cmds_to_send.append("CMD:0,90,15")
        elif _flag("hdg_on"):
            cmds_to_send.append("CMD:0,90,4")
        elif _flag("hdg_off"):
            cmds_to_send.append("CMD:0,90,5")
        elif _flag("emerg") or _flag("estop"):
            cmds_to_send.append("CMD:0,90,8")
        elif _flag("report"):
            cmds_to_send.append("CMD:0,90,13")
        elif "gear" in query:
            g = safe_int(query["gear"][0], 1, 0, 2)
            with telemetry_lock:
                latest_telemetry["gear"] = g
        elif "page" in query:
            pg = safe_int(query["page"][0], 0, 0, 10)
            cmds_to_send.append(f"PAGE:{pg}")
        elif _flag("caljoy"):
            cmds_to_send.append("CAL_JOY")
        elif _flag("goto"):
            cmds_to_send.append("CMD:0,90,10")
        elif _flag("stopall"):
            cmds_to_send.append("CMD:0,90,11")
        elif _flag("anchor_on"):
            cmds_to_send.append("CMD:0,90,16")
        elif _flag("anchor_off"):
            cmds_to_send.append("CMD:0,90,17")
        elif "btn" in query:
            b = safe_int(query["btn"][0], 1, 1, 4)
            cmds_to_send.append(f"BTN:{b}")
        elif "btn_long" in query:
            b = safe_int(query["btn_long"][0], 1, 1, 4)
            cmds_to_send.append(f"BTN_LONG:{b}")
        elif "cal_ph" in query:
            raw_pt = safe_int(query["cal_ph"][0], 7)
            if raw_pt in (918, 920):
                pt = 918
            elif raw_pt in (4, 7, 9, 10, 400, 401, 686, 700, 1001):
                pt = raw_pt
            else:
                pt = 7
            cmds_to_send.append(f"CMD:{pt},90,20")
        elif "dp_rad" in query:
            dm = safe_int(query["dp_rad"][0], 20, 5, 100)
            cmds_to_send.append(f"CMD:{dm},90,21")
        elif "tx_int" in query:
            ms = safe_int(query["tx_int"][0], 160, 100, 5000)
            cmds_to_send.append(f"CMD:{ms},90,22")
        elif _flag("obs_on"):
            cmds_to_send.append("CMD:0,90,23")
        elif _flag("obs_off"):
            cmds_to_send.append("CMD:0,90,24")
        elif _flag("siren_off"):
            cmds_to_send.append("CMD:0,90,25")
        elif _flag("find_buoy"):
            cmds_to_send.append("CMD:1,90,34")
        elif "siren" in query:
            pat = safe_int(query["siren"][0], 1, 0, 99)
            cmds_to_send.append(f"CMD:{pat},90,34")
        elif "lora_pwr" in query:
            pwr = safe_int(query["lora_pwr"][0], 20, 10, 20)
            cmds_to_send.append(f"LORA_PWR:{pwr}")
        elif "lora_prof" in query:
            prof = safe_int(query["lora_prof"][0], 0, 0, 4)
            cmds_to_send.append(f"LORA_PROF:{prof}")
        elif "adr" in query:
            cmds_to_send.append("ADR:1" if _flag("adr") else "ADR:0")
        elif "sim4g_turbo" in query:
            v = 1 if _flag("sim4g_turbo") else 0
            cmds_to_send.append(f"CMD:{v},90,38")
        elif "trilink" in query:
            md = safe_int(query["trilink"][0], 0, 0, 2)
            cmds_to_send.append(f"CMD:{md},90,39")
        elif _flag("debris"):
            cmds_to_send.append("CMD:0,90,40")
        elif "bin_mode" in query:
            bm = safe_int(query["bin_mode"][0], 0, 0, 2)
            cmds_to_send.append(f"CMD:{bm},90,41")
        elif "cpu_mhz" in query:
            mhz = safe_int(query["cpu_mhz"][0], 160, 80, 240)
            if mhz in (80, 160, 240):
                cmds_to_send.append(f"CPU:{mhz}")
        elif _flag("wp_abort"):
            cmds_to_send.append("CMD:0,90,36")
        elif _flag("ping"):
            cmds_to_send.append("PING:1")
        elif "cells" in query:
            cells_val = safe_int(query["cells"][0], 0, 0, 4)
            cmds_to_send.append(f"CMD:{cells_val},90,27")
        elif _flag("eco_on"):
            cmds_to_send.append("CMD:1,90,28")
        elif _flag("eco_off"):
            cmds_to_send.append("CMD:0,90,28")
        elif _flag("ota_on"):
            cmds_to_send.append("CMD:0,90,29")
        elif _flag("ota_off"):
            cmds_to_send.append("CMD:0,90,30")
        elif "mag_mount" in query:
            mm = safe_int(query["mag_mount"][0], 1, 0, 12)
            cmds_to_send.append(f"CMD:{mm},90,31")
        elif _flag("mag_north"):
            cmds_to_send.append("CMD:0,90,32")
        elif _flag("mag_spin"):
            cmds_to_send.append("CMD:0,90,33")
        elif _flag("tare"):
            cmds_to_send.append("CMD:0,90,9")
        elif _flag("sethome") or _flag("home"):
            cmds_to_send.append("CMD:0,90,6")
        elif "hdg" in query:
            deg = safe_int(query["hdg"][0], 0, 0, 359)
            cmds_to_send.append(f"CMD:{deg},90,12")
        elif "cbat" in query:
            bv = safe_float(query["cbat"][0], 12.0, 3.0, 18.0)
            cmds_to_send.append(f"CAL_BAT:{bv:.2f}")
        elif _flag("pushprf"):
            cmds_to_send.append("PUSHPRF")
        elif _flag("push"):
            cmds_to_send.append("PUSH")
        elif "w" in query or "m" in query or "r" in query:
            w_val = safe_int(query.get("w", ["0"])[0], 0, 0, 45)
            cmds_to_send.append(f"CMD:{m_val},{r_val},{w_val}")
        return cmds_to_send

    def handle_cmd_request(self, query):
        global _cmd_last_seq
        if not self._is_authorized(query):
            return

        cmds_to_send = self._translate_query_cmds(query)
        if not cmds_to_send and "cmd" in query and query["cmd"]:
            raw_c = sanitize_serial_line(query["cmd"][0])
            if raw_c:
                cmds_to_send.append(raw_c)

        if "hmac_seq" in query or "hmac_sig" in query:
            seq_val = (query.get("hmac_seq") or ["0"])[0]
            sig_val = (query.get("hmac_sig") or [""])[0]
            target_cmd = sanitize_serial_line((query.get("cmd") or [cmds_to_send[0] if cmds_to_send else ""])[0])
            with _cmd_hmac_lock:
                if not verify_hmac_command(target_cmd, seq_val, sig_val, last_seq=_cmd_last_seq):
                    self._send_json(403, {"ok": False, "err": "Invalid or replayed HMAC signature"})
                    return
                _cmd_last_seq = safe_int(seq_val, _cmd_last_seq)

        enqueued = 0
        clean_cmds = []
        for cmd_str in cmds_to_send:
            sanitized = sanitize_serial_line(cmd_str)
            if sanitized and enqueue_serial_cmd(sanitized):
                enqueued += 1
                clean_cmds.append(sanitized)

        self._send_json(200, {"ok": True, "enqueued": enqueued, "cmds": clean_cmds})

    def load_3d_html(self):
        """Load 3D WebGL map HTML from public/water_map_3d.html or firmware gzip PROGMEM fallback."""
        fpath = os.path.join(PUBLIC_DIR, "water_map_3d.html")
        if os.path.isfile(fpath):
            with open(fpath, "r", encoding="utf-8") as f:
                return f.read()

        header_path = os.path.join(BASE_DIR, "src", "ground_station", "web_3d_map.h")
        if os.path.exists(header_path):
            with open(header_path, "r", encoding="utf-8") as f:
                content = f.read()
            gz_m = re.search(r"WEB_3D_MAP_HTML_GZ\[\]\s*PROGMEM\s*=\s*\{(.*?)\};", content, re.DOTALL)
            if gz_m:
                try:
                    raw_bytes = bytes(int(h, 16) for h in re.findall(r"0x([0-9a-fA-F]{2})", gz_m.group(1)))
                    return zlib.decompress(raw_bytes, 16 + zlib.MAX_WBITS).decode("utf-8")
                except Exception:
                    pass
            m = re.search(r'R"rawliteral\((.*?)\)rawliteral"', content, re.DOTALL)
            if m:
                return m.group(1)
        return "<h1>Không tìm thấy tài nguyên Bản đồ 3D trong thư mục public/.</h1>"

    def load_dashboard_html(self):
        """Load dashboard HTML safely from public/index.html or fallback C++ header."""
        idx_path = os.path.join(PUBLIC_DIR, "index.html")
        if os.path.isfile(idx_path):
            try:
                with open(idx_path, "r", encoding="utf-8") as f:
                    return f.read()
            except OSError:
                pass
        for rel in ("src/ground_station/gcs_web.cpp", "src/ground_station/main.cpp"):
            gcs_cpp_path = os.path.join(BASE_DIR, *rel.split("/"))
            if os.path.exists(gcs_cpp_path):
                try:
                    with open(gcs_cpp_path, "r", encoding="utf-8") as f:
                        cpp_content = f.read()
                    m = re.search(
                        r'WEB_DASHBOARD_HTML\[\]\s*PROGMEM\s*=\s*R"rawliteral\((.*?)\)rawliteral"',
                        cpp_content,
                        re.DOTALL,
                    )
                    if m:
                        return m.group(1)
                except OSError:
                    pass
        return "<h1>Dashboard not found in public/</h1>"


class ReusableThreadingHTTPServer(ThreadingHTTPServer):
    allow_reuse_address = False if sys.platform == "win32" else True
    daemon_threads = True

    def server_bind(self):
        if sys.platform == "win32" and hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            try:
                self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
            except OSError:
                pass
        super().server_bind()


def google_sheets_sync_worker():
    """Batch-sync real LoRa telemetry packets to Google Sheets with exponential backoff."""
    last_queued_seq = -1
    batch_buf = []
    last_flush_mono = time.monotonic()
    fail_streak = 0
    next_retry_mono = 0.0

    while True:
        try:
            time.sleep(2.0)
            with telemetry_lock:
                snap = copy.deepcopy(latest_telemetry)
            cur_seq = snap.get("seq", 0)
            if cur_seq > 0 and cur_seq != last_queued_seq and snap.get("port") != "SHARED-LOG":
                last_queued_seq = cur_seq
                hwm = snap.get("hwm", 0)
                ok_cnt = sum(1 for i in range(len(HW_NAMES)) if (hwm & (1 << i)))
                hw_pct = (ok_cnt * 100) // len(HW_NAMES)
                alr = snap.get("alr", 0)
                batch_buf.append({
                    "seq": cur_seq,
                    "time": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
                    "ph": snap.get("ph", 0.0),
                    "do": snap.get("do", 0.0),
                    "tds": snap.get("tds", 0),
                    "ec": snap.get("ec", 0),
                    "ntu": snap.get("ntu", 0.0),
                    "temp": snap.get("temp", 0.0),
                    "dep": snap.get("dep", 0.0),
                    "bat": snap.get("bat", 0.0),
                    "amp": snap.get("amp", 0.0),
                    "watt": snap.get("watt", 0.0),
                    "roll": snap.get("roll", 0.0),
                    "pitch": snap.get("pitch", 0.0),
                    "hdg": snap.get("hdg", 0.0),
                    "lat": snap.get("lat", 0.0),
                    "lng": snap.get("lng", 0.0),
                    "sats": snap.get("sats", 0),
                    "spd": snap.get("spd", 0.0),
                    "alt": snap.get("alt", 0.0),
                    "homed": snap.get("homed", 0.0),
                    "tgthdg": snap.get("tgthdg", 0.0),
                    "hwm": hwm,
                    "hw": hw_pct,
                    "flags2": snap.get("flags2", 0),
                    "rssi": snap.get("rssi", 0),
                    "snr": snap.get("snr", 0.0),
                    "adf": snap.get("adf", 0),
                    "alr": alr,
                    "alarm": 1 if alr else 0,
                    "dist": snap.get("dist", -1.0),
                    "solv": snap.get("solv", 0.0),
                    "bstv": snap.get("bstv", 0.0),
                    "solw": snap.get("solw", 0.0),
                    "samp": snap.get("samp", 0.0),
                    "pwrst": snap.get("pwrst", 0),
                    "wqi": snap.get("wqi", 0),
                    "fw": FW_VERSION,
                    "src": "GCS_LORA_BRIDGE",
                })
                if len(batch_buf) > 50:
                    batch_buf = batch_buf[-50:]

            now_m = time.monotonic()
            if not batch_buf or now_m < next_retry_mono:
                continue
            if now_m - last_flush_mono < 15.0 and len(batch_buf) < 25:
                continue

            cfg = load_gcs_config()
            gas_url = (cfg.get("url") or "").strip()
            if not gas_url or not gas_url.startswith("https://") or "YOUR_SCRIPT_ID" in gas_url:
                last_flush_mono = now_m
                continue

            payload = {"mode": "batch", "batch": batch_buf[:50]}
            api_token = _get_gsheet_api_token()
            if api_token:
                payload["token"] = api_token
            req = urllib.request.Request(
                gas_url,
                data=json.dumps(_sanitize_json_val(payload), allow_nan=False).encode("utf-8"),
                headers={
                    "Content-Type": "application/json",
                    "User-Agent": f"USV-GCS-Bridge/{FW_VERSION}",
                },
                method="POST",
            )
            with urllib.request.urlopen(req, timeout=10) as res:
                resp_text = res.read(256).decode("utf-8", errors="ignore").strip()
                if res.status == 200 and resp_text.startswith("OK"):
                    sent_n = len(payload["batch"])
                    batch_buf = batch_buf[sent_n:]
                    last_flush_mono = now_m
                    fail_streak = 0
                    next_retry_mono = 0.0
                    bridge_log.info("[CLOUD-SYNC] Batch sync %d goi len Google Sheets OK (%s)!", sent_n, resp_text)
                else:
                    last_flush_mono = now_m
                    fail_streak = min(fail_streak + 1, 6)
                    next_retry_mono = now_m + min(2.0 * (2 ** fail_streak), 120.0)
                    bridge_log.debug("[CLOUD-SYNC] Apps Script tu choi/ban: %s", resp_text[:80])
        except Exception as e:
            now_m = time.monotonic()
            last_flush_mono = now_m
            fail_streak = min(fail_streak + 1, 6)
            next_retry_mono = now_m + min(2.0 * (2 ** fail_streak), 120.0)
            bridge_log.debug("[CLOUD-SYNC] Loi dong bo: %s", e)


def start_server(port=8080, bind_host=None):
    t_wifi = threading.Thread(target=buoy_wifi_udp_thread, daemon=True)
    t_wifi.start()
    if bind_host is None:
        env_host = os.environ.get("GCS_BIND_HOST", "").strip()
        bind_host = env_host if env_host else ("0.0.0.0" if "--lan" in sys.argv else "127.0.0.1")
    server = ReusableThreadingHTTPServer((bind_host, port), GcsWebHandler)
    display_host = "localhost" if bind_host in ("0.0.0.0", "127.0.0.1") else bind_host
    url = f"http://{display_host}:{port}/3d"
    print("\n" + "=" * 65)
    print(" [✓] TRẠM ĐIỀU KHIỂN GCS WEB DASHBOARD & 3D MAP ĐÃ SẴN SÀNG!")
    print(f" [👉] BIND HOST:          {bind_host}:{port}")
    print(f" [👉] BẢN ĐỒ 3D WEBGL:    {url}")
    print(f" [👉] DASHBOARD TỔNG HỢP: http://{display_host}:{port}")
    print(f" [🔐] GCS_ADMIN_TOKEN:    {GCS_ADMIN_TOKEN}")
    print("=" * 65)

    if "--no-browser" not in sys.argv:
        try:
            webbrowser.open(url)
        except Exception:
            pass

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    pref_port = None
    port = 8080
    for arg in sys.argv[1:]:
        if arg.upper().startswith("COM") or arg.startswith("/dev/"):
            pref_port = arg
        elif arg.isdigit():
            port = int(arg)
            if not (1 <= port <= 65535):
                print(f"[!] Cổng HTTP không hợp lệ ({port}). Phải nằm trong khoảng 1..65535.", file=sys.stderr)
                sys.exit(2)

    init_history_cache_from_csv()
    t = threading.Thread(target=serial_reader_thread, args=(pref_port,), daemon=True)
    t.start()
    t_hb = threading.Thread(target=heartbeat_writer_thread, daemon=True)
    t_hb.start()
    t_sync = threading.Thread(target=google_sheets_sync_worker, daemon=True)
    t_sync.start()
    t_dc = threading.Thread(target=discord_auto_reporter_thread, daemon=True)
    t_dc.start()
    start_server(port)
