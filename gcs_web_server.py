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
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
import xml.sax.saxutils as saxutils
import zlib
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler

import water_analytics_ai as wai
import hydrology_advanced_ai as hai
import cloud_ops_extensions as cloud_ops
import usv_cloud_db as cloud_db
import gcs_ops_center as opsc

from usv_protocol import (
    CAM_AI_LABELS,
    FW_VERSION,
    HW_NAMES,
    WINCH_CMD_MAX,
    append_csv_row,
    atomic_write_json,
    calc_battery_cell_count,
    calc_battery_percent,
    calc_keyed_crc8,
    calc_qcvn08_grade,
    calc_tech_ref_grade,
    calc_wqi,
    estimate_do_sat_ref,
    estimate_virtual_do,
    evaluate_qcvn_status,
    evaluate_stratification_anomaly,
    load_or_create_local_admin_token,
    _CSV_LOCK,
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
FIELD_NOTES_PATH = os.path.join(DATA_DIR, "field_notes.json")
HMAC_SEQ_PATH = os.path.join(DATA_DIR, "hmac_seq.json")
CALIBRATION_AUDIT_PATH = os.path.join(DATA_DIR, "calibration_audit.json")
device_registry = cloud_ops.PerDeviceRegistry(os.path.join(DATA_DIR, "device_registry.json"))
ota_registry = cloud_ops.OtaReleaseRegistry(os.path.join(DATA_DIR, "ota_manifest.json"))
incident_escalator = cloud_ops.IncidentEscalator()
fleet_manager = cloud_ops.MultiUsvFleetManager()
_api_rate_limiter = cloud_ops.TokenBucketLimiter(rate_per_sec=20.0, burst=60.0)
config_lock = threading.Lock()
field_notes_lock = threading.Lock()

# --- v7.2 Operations Center: audit log / backup / metrics -------------------
OPS_BACKUP_DIR = os.path.join(BASE_DIR, "backups")
OPS_AUDIT_PATH = os.path.join(LOG_DIR, "audit.jsonl")
OPS_BACKUP_KEEP = max(1, min(60, safe_int(os.environ.get("GCS_BACKUP_KEEP"), 7)))
OPS_BACKUP_INTERVAL_H = max(1.0, min(168.0, safe_float(os.environ.get("GCS_BACKUP_INTERVAL_H"), 12.0)))
OPS_DIGEST_HOUR = max(0, min(23, safe_int(os.environ.get("GCS_DIGEST_HOUR"), 7)))
OPS_RESTORE_MAX_BYTES = 16 * 1024 * 1024
AUDIT_POST_PATHS = frozenset({
    "/api/cmd", "/api/cmd_hmac", "/api/config", "/api/geofence", "/api/cam_config",
    "/api/cam_control", "/api/field_notes", "/api/cloud_cmds", "/api/sar_victim",
    "/api/sync_modules", "/api/wifi_buoy_config", "/api/lidar_pwm", "/api/ai_train",
    "/api/discord_test", "/api/joy",
})
audit_log = opsc.AuditLog(OPS_AUDIT_PATH)
metrics = opsc.MetricsRegistry(max_series=600)


def _ops_actor(handler) -> str:
    """Nhan dang actor da duoc che - khong bao gio ghi token that vao audit."""
    try:
        req_tok = (handler.headers.get("X-GCS-Token") or "").strip()
        if req_tok and hmac.compare_digest(req_tok, GCS_ADMIN_TOKEN):
            masked = (GCS_ADMIN_TOKEN[:2] + "****" + GCS_ADMIN_TOKEN[-2:]) if len(GCS_ADMIN_TOKEN) >= 8 else "****"
            return f"token:{masked}"
        if handler._get_session_cookie():
            return "session"
    except (AttributeError, TypeError, ValueError):
        pass
    return "anonymous"


def _restore_sqlite_from_file(src_path: str) -> bool:
    """Phuc hoi DB: dong moi ket noi, thay file, mo lai. Tra ve True neu thanh cong."""
    src = os.path.abspath(str(src_path or ""))
    live = os.path.abspath(str(cloud_db.DB_PATH))
    if not os.path.isfile(src):
        return False
    try:
        cloud_db.close_all_connections()
    except Exception:
        pass
    try:
        os.replace(src, live)
    except OSError:
        return False
    try:
        cloud_db.init_db()
    except Exception:
        return False
    return True


backup_mgr = opsc.BackupManager(
    OPS_BACKUP_DIR,
    configs_dir=BASE_DIR,
    data_dir=DATA_DIR,
    db_path_fn=lambda: cloud_db.DB_PATH,
    extra_files_fn=lambda: [
        GCS_CFG_PATH,
        CAM_CONFIG_FILE,
        BUOY_WIFI_CONFIG_PATH,
        FIELD_NOTES_PATH,
        CALIBRATION_AUDIT_PATH,
        HEALER_STATUS_PATH,
        os.path.join(DATA_DIR, "device_registry.json"),
        os.path.join(DATA_DIR, "ota_manifest.json"),
    ],
    db_restore_fn=_restore_sqlite_from_file,
    keep=OPS_BACKUP_KEEP,
)


def _post_discord_plain(text: str, url: str) -> bool:
    """Gui mot tin nhan van ban thuong len Discord webhook."""
    if not is_valid_discord_webhook(url):
        return False
    payload = json.dumps({"content": str(text)[:1900]}, ensure_ascii=False).encode("utf-8")
    req = urllib.request.Request(
        url, data=payload, method="POST",
        headers={"Content-Type": "application/json", "User-Agent": "USV-OpsCenter/7.2"},
    )
    try:
        with urllib.request.urlopen(req, timeout=8) as resp:
            return 200 <= int(resp.status) < 300
    except (urllib.error.URLError, OSError, ValueError):
        return False


def build_daily_digest_text() -> str:
    """Tong hop bao cao van hanh ngay tu du lieu thuc te (khong bia so)."""
    try:
        snap = build_synced_telemetry_snapshot()
    except Exception:
        snap = {}
    try:
        nodes = build_nodes_snapshot()
    except Exception:
        nodes = {}
    try:
        db_sum = cloud_db.get_db_summary()
    except Exception:
        db_sum = {}
    extra = []
    try:
        with _ingest_lock:
            extra.append(f"Ban ghi ingest nhan duoc: `{_ingest_rx_count}`")
    except Exception:
        pass
    diag = snap.get("gcs_diag") if isinstance(snap.get("gcs_diag"), dict) else {}
    if diag:
        extra.append(
            "Google Sheets: OK `{ok}` - HTTP `{http}` - da day `{cnt}` lan".format(
                ok=diag.get("gs_ok", "—"), http=diag.get("gs_http", "—"), cnt=diag.get("gs_cnt", "—")
            )
        )
        extra.append(
            "Discord: HTTP `{http}` - da gui `{cnt}` lan".format(
                http=diag.get("dc_http", "—"), cnt=diag.get("dc_cnt", "—")
            )
        )
    extra.append(f"Hang doi lenh: `{cmd_queue.qsize()}`")
    return opsc.build_daily_digest(
        uptime_s=time.monotonic() - _server_start_mono,
        nodes=nodes,
        db_summary=db_sum,
        audit_stats=audit_log.stats(),
        backups=backup_mgr.list_backups(),
        telemetry=snap,
        is_demo=bool(snap.get("is_demo")),
        extra_lines=extra,
    )


def build_ops_status_payload() -> dict:
    """Trang thai tong hop cho trang /ops."""
    try:
        snap = build_synced_telemetry_snapshot()
    except Exception:
        snap = {}
    try:
        nodes_raw = build_nodes_snapshot()
    except Exception:
        nodes_raw = {}
    nodes = {}
    for key in ("esp32_s3", "esp32_gcs", "esp32_cam"):
        node = nodes_raw.get(key) if isinstance(nodes_raw.get(key), dict) else {}
        nodes[key] = {
            "online": bool(node.get("online")),
            "age_s": node.get("age_s"),
            "status": node.get("status") if node.get("status") is not None else None,
        }
    backups = backup_mgr.list_backups()
    up_s = time.monotonic() - _server_start_mono
    try:
        db_sum = cloud_db.get_db_summary()
    except Exception:
        db_sum = {}
    healer_info = {"available": False}
    if os.path.isfile(HEALER_STATUS_PATH):
        try:
            with open(HEALER_STATUS_PATH, "r", encoding="utf-8") as hf:
                loaded_h = json.load(hf)
            if isinstance(loaded_h, dict):
                restarts = loaded_h.get("restarts")
                if restarts is None:
                    restarts = loaded_h.get("server_restarts")
                if restarts is None:
                    restarts = loaded_h.get("restart_count")
                healer_info = {
                    "available": True,
                    "status": loaded_h.get("status"),
                    "restarts": restarts,
                    "issues_healed": loaded_h.get("issues_healed"),
                    "last_check": loaded_h.get("last_check"),
                }
        except (OSError, ValueError):
            healer_info = {"available": False}
    gcs_diag = snap.get("gcs_diag") if isinstance(snap.get("gcs_diag"), dict) else {}
    return {
        "ok": True,
        "ops_version": opsc.OPS_VERSION,
        "fw": FW_VERSION,
        "uptime_s": round(up_s, 1),
        "uptime_human": opsc.format_uptime(up_s),
        "nodes": nodes,
        "db": db_sum,
        "audit": audit_log.stats(),
        "backups": backups[:10],
        "backup_count": len(backups),
        "backup_keep": backup_mgr.keep,
        "backup_interval_h": OPS_BACKUP_INTERVAL_H,
        "digest_hour": OPS_DIGEST_HOUR,
        "cmd_queue_len": cmd_queue.qsize(),
        "discord_configured": is_valid_discord_webhook(load_gcs_config().get("discord", "")),
        "healer": healer_info,
        "channels": {
            "discord": {
                "configured": is_valid_discord_webhook(load_gcs_config().get("discord", "")),
                "http": gcs_diag.get("dc_http"),
                "cnt": gcs_diag.get("dc_cnt"),
            },
            "sheets": {
                "ok": gcs_diag.get("gs_ok"),
                "http": gcs_diag.get("gs_http"),
                "cnt": gcs_diag.get("gs_cnt"),
            },
        },
        "metrics_series": metrics.snapshot().get("_series", 0),
        "retention_days": os.environ.get("GCS_DB_RETENTION_DAYS", "30"),
        "offline_alert_min": os.environ.get("GCS_OFFLINE_ALERT_MIN", "15"),
        "is_demo": bool(snap.get("is_demo")),
        "demo_scenario": snap.get("demo_scenario", "off"),
    }


def build_metrics_snapshot_text() -> str:
    """Cap nhat gauge va xuat Prometheus text exposition."""
    try:
        snap = build_synced_telemetry_snapshot()
    except Exception:
        snap = {}
    try:
        nodes = build_nodes_snapshot()
    except Exception:
        nodes = {}
    metrics.set("gcs_uptime_seconds", round(time.monotonic() - _server_start_mono, 1))
    metrics.set("gcs_is_demo", 1 if snap.get("is_demo") else 0)
    try:
        db_sum = cloud_db.get_db_summary()
    except Exception:
        db_sum = {}
    if isinstance(db_sum, dict) and db_sum:
        metrics.set("gcs_db_rows", safe_float(db_sum.get("row_count"), 0.0))
        metrics.set("gcs_db_size_kb", safe_float(db_sum.get("size_kb"), 0.0))
    ast = audit_log.stats()
    metrics.set("gcs_audit_entries", safe_float(ast.get("entries"), 0.0))
    metrics.set("gcs_audit_size_kb", safe_float(ast.get("size_kb"), 0.0))
    backups = backup_mgr.list_backups()
    metrics.set("gcs_backups_count", float(len(backups)))
    if backups:
        metrics.set("gcs_last_backup_size_kb", safe_float(backups[0].get("size_kb"), 0.0))
    for key in ("esp32_s3", "esp32_gcs", "esp32_cam"):
        node = nodes.get(key) if isinstance(nodes.get(key), dict) else {}
        metrics.set("gcs_node_online", 1 if node.get("online") else 0, labels={"node": key})
        if node.get("age_s") is not None:
            metrics.set("gcs_node_data_age_seconds", safe_float(node.get("age_s"), 0.0), labels={"node": key})
    metrics.set("gcs_cmd_queue_len", float(cmd_queue.qsize()))
    if os.path.isfile(HEALER_STATUS_PATH):
        try:
            with open(HEALER_STATUS_PATH, "r", encoding="utf-8") as hf:
                loaded_h = json.load(hf)
            if isinstance(loaded_h, dict):
                restarts = loaded_h.get("restarts")
                if restarts is None:
                    restarts = loaded_h.get("server_restarts")
                if restarts is None:
                    restarts = loaded_h.get("restart_count")
                if restarts is not None:
                    metrics.set("gcs_healer_restarts_total", float(safe_int(restarts, 0)))
        except (OSError, ValueError, TypeError):
            pass
    for key, name in (
        ("ph", "gcs_water_ph"), ("do", "gcs_water_do_mg_l"), ("tds", "gcs_water_tds_ppm"),
        ("ntu", "gcs_water_ntu"), ("temp", "gcs_water_temp_c"), ("bat", "gcs_battery_volts"),
        ("batpct", "gcs_battery_percent"), ("seq", "gcs_telemetry_seq"),
    ):
        raw = snap.get(key)
        if isinstance(raw, (int, float)) and math.isfinite(float(raw)):
            metrics.set(name, float(raw))
    return metrics.render()


def ops_backup_worker():
    """Sao luu dinh ky SQLite + cau hinh moi GCS_BACKUP_INTERVAL_H gio."""
    time.sleep(120)
    while True:
        try:
            res = backup_mgr.create(tag="auto")
            if res.get("ok"):
                audit_log.write("backup_auto", actor="scheduler", ok=True,
                                name=res.get("name"), size_kb=res.get("size_kb"))
                bridge_log.info("Ops backup: %s (%.1f KB)", res.get("name"), safe_float(res.get("size_kb"), 0.0))
            else:
                audit_log.write("backup_auto", actor="scheduler", ok=False, err=res.get("err"))
        except Exception as exc:
            bridge_log.debug("Ops backup loop error: %s", exc)
        time.sleep(max(3600.0, OPS_BACKUP_INTERVAL_H * 3600.0))


def ops_daily_digest_worker():
    """Gui bao cao van hanh ngay len Discord vao gio GCS_DIGEST_HOUR (mac dinh 07:00).

    Trang thai ngay da gui duoc luu vao data/ops_digest_state.json de khong gui lap
    khi khoi dong lai. Neu server tat luc 07:00 thi se gui bu khi bat lai.
    """
    state_path = os.path.join(DATA_DIR, "ops_digest_state.json")
    while True:
        try:
            now = dt.datetime.now()
            today = now.strftime("%Y-%m-%d")
            last_sent = ""
            try:
                with open(state_path, "r", encoding="utf-8") as fh:
                    last_sent = str((json.load(fh) or {}).get("last_digest_date") or "")
            except (OSError, ValueError):
                last_sent = ""
            if now.hour >= OPS_DIGEST_HOUR and last_sent != today:
                url = (load_gcs_config().get("discord") or "").strip()
                if is_valid_discord_webhook(url) and _post_discord_plain(build_daily_digest_text(), url):
                    try:
                        with open(state_path, "w", encoding="utf-8") as fh:
                            json.dump({"last_digest_date": today,
                                       "sent_at": dt.datetime.now().isoformat(timespec="seconds")}, fh)
                    except OSError:
                        pass
                    audit_log.write("digest_auto", actor="scheduler", ok=True, date=today)
        except Exception as exc:
            bridge_log.debug("Ops digest loop error: %s", exc)
        time.sleep(300)


showcase_sim = wai.ShowcaseSimulator()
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
SSE_STREAM_SEMAPHORE = threading.BoundedSemaphore(12)

_ALLOWED_CAM_PROXY_MIMES = frozenset({"image/jpeg", "image/jpg", "image/png", "image/webp", "image/gif"})
_ALLOWED_CAM_STREAM_MIMES = frozenset({"multipart/x-mixed-replace", "image/jpeg", "image/jpg", "image/png", "image/webp"})

GCS_ADMIN_TOKEN = load_or_create_local_admin_token(GCS_CFG_PATH)
GAS_DEFAULT_URL = os.environ.get("GAS_DEFAULT_URL", "").strip()

_OCTET_RE = r"(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)"
ALLOWED_ORIGIN_RE = re.compile(
    rf"^https://usv-aqua-sentinel\.web\.app$"
    rf"|^https://[a-zA-Z0-9-]+\.(?:onrender\.com|up\.railway\.app|fly\.dev|trycloudflare\.com|ts\.net|ngrok-free\.app)$"
    rf"|^http://(?:localhost|127\.0\.0\.1|192\.168\.{_OCTET_RE}\.{_OCTET_RE}|10\.{_OCTET_RE}\.{_OCTET_RE}\.{_OCTET_RE})(?::\d{{1,5}})?$"
)

_auth_lock = threading.Lock()
_sessions = collections.OrderedDict()
_login_failures = collections.OrderedDict()
_sar_lock = threading.Lock()
_last_sar_drop_ts = 0.0

_ai_cache_lock = threading.Lock()
_ai_advice_cache = {"ts": 0.0, "key": None, "summary": "", "inflight": False}

def _load_hmac_seq() -> int:
    try:
        if os.path.isfile(HMAC_SEQ_PATH):
            with open(HMAC_SEQ_PATH, "r", encoding="utf-8") as f:
                obj = json.load(f)
            if isinstance(obj, dict):
                return max(0, safe_int(obj.get("last_seq"), 0))
    except Exception:
        pass
    return 0


def _save_hmac_seq(seq_val: int) -> None:
    try:
        os.makedirs(os.path.dirname(os.path.abspath(HMAC_SEQ_PATH)), exist_ok=True)
        atomic_write_json(HMAC_SEQ_PATH, {"last_seq": int(seq_val), "ts": round(time.time(), 2)})
    except Exception:
        pass


_cmd_hmac_lock = threading.Lock()
_cmd_last_seq = _load_hmac_seq()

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
_cloud_cmd_lock = threading.Lock()
_cloud_pending_cmds = collections.deque(maxlen=32)  # (mono_ts, cmd_str)
CLOUD_CMD_TTL_SEC = 60.0
raw_lines_buffer = collections.deque(maxlen=200)
history_cache = collections.deque(maxlen=1000)
raw_line_seq = 0
last_usv_rx_mono = 0.0
wifi_buoy_udp_sock = None
last_wifi_rx_ts = 0.0
last_joy_state = {"thr": 0, "str": 0, "mot_l": 0, "mot_r": 0, "ts": 0}
_joy_udp_seq = 0
_buoy_wifi_cfg_cache = None
_sse_lock = threading.Lock()
_sse_clients_count = 0
_active_bind_host = ""


def _default_node_entry(device_id: str) -> dict:
    return {
        "last_seen_mono": 0.0,
        "device_id": device_id,
        "ip": "",
        "link_tier": "",
        "rssi": None,
        "snr": None,
        "temp_c": None,
        "heap": 0,
        "fw": "",
        "seq": 0,
        "src": "",
        "s3_online_reported": None,
        "s3_age_s": None,
        "tft_page": 0,
        "pkt_drop": 0,
    }


_node_registry = {
    "esp32_s3": _default_node_entry("USV-BUOY-S3"),
    "esp32_gcs": _default_node_entry("USV-GCS-ESP32"),
}


def _update_node_seen_locked(role: str, **fields) -> None:
    """Update _node_registry[role] assuming telemetry_lock is already held."""
    if role not in _node_registry:
        _node_registry[role] = _default_node_entry(role.upper())
    entry = _node_registry[role]
    ts_mono = fields.pop("last_seen_mono", None)
    entry["last_seen_mono"] = float(ts_mono) if ts_mono is not None else time.monotonic()
    for k, v in fields.items():
        if v is not None and k in entry:
            entry[k] = v


def _update_node_seen(role: str, **fields) -> None:
    """Thread-safe update of _node_registry[role] under telemetry_lock."""
    with telemetry_lock:
        _update_node_seen_locked(role, **fields)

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
    "sonar_f_cm": -1.0,
    "sonar_ok": False,
    "hcsr04_cm": -1.0,
    "hcsr04_ok": False,
    "rear_obs_stop": False,
    "lidar_cm": -1.0,
    "lidar_hz": 0.0,
    "lidar_rpm": 0,
    "air_temp": 0.0,
    "air_hum": 0.0,
    "dew_point": 0.0,
    "heat_idx": 0.0,
    "dht_ok": False,
    "hull_cond_warn": False,
    "sound_spd_ms": None,
    "ads_mask": 0,
    "ads_mv": [0.0, 0.0, 0.0, 0.0],
    "ads_span_mv": [0.0, 0.0, 0.0, 0.0],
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
    "tft_page": 0,
    "gear": 1,
    "auto": False,
    "obs_avoid": False,
    "rth": False,
    "anchor": False,
    "cam_flash": False,
    "tft_ms": 0,
    "tft_max_ms": 0,
    "lora_poll_us": 0,
    "gcs_heap": 0,
    "gcs_min_heap": 0,
    "max_alloc_heap": 0,
    "gcs_temp": None,
    "pkt_drop": 0,
    "lora_rec": 0,
    "lora_lbt": 0,
    "stage": 0,
    "age": None,
    "crc_ok": 0,
    "crc_err": 0,
    "prf": {
        "s": {"v": False, "ph": 0.0, "tds": 0.0, "ntu": 0.0, "t": 0.0, "do": 0.0},
        "m": {"v": False, "ph": 0.0, "tds": 0.0, "ntu": 0.0, "t": 0.0, "do": 0.0},
        "b": {"v": False, "ph": 0.0, "tds": 0.0, "ntu": 0.0, "t": 0.0, "do": 0.0},
    },
    "sta": False,
    "wifi": None,
    "ip": "127.0.0.1",
    "fw": FW_VERSION,
    "proto": 3,
    "boot": 1,
    "mot_l": 0,
    "mot_r": 0,
    "link_mode": "LORA/4G",
    "link_tier": "LORA_RF",
    "ho_cnt": 0,
    "adr": True,
    "lora_prof": 0,
    "bin_mode": 2,
    "sim4g_trb": None,
    "trilink": 0,
    "discord_ok": 0,
    "discord_last_status": 0,
    "wifi_buoy_online": False,
    "wifi_buoy_ip": "192.168.5.1",
    "wifi_rx_age_s": None,
    "dr_active": False,
    "has_thermal": False,
    "ph_slope_pct": None,
    "thermal_max_c": 0.0,
    "thermal_obj_c": None,
    "thermal_amb_c": None,
    "thermal_dt_c": None,
    "thermal_sensor": "NONE",
    "lidar_pwm": 180,
    "geofence_violated": False,
    "cam_ai": {
        "ok": False,
        "class_id": 0,
        "label": "CHUA_CO",
        "algae_pct": 0,
        "mud_pct": 0,
        "oil_pct": 0,
        "debris_pct": 0,
        "bright_pct": 0,
        "person_pct": 0,
        "person_detected": False,
        "person_box": [0, 0, 0, 0],
        "infer_ms": 0,
        "model_ver": "",
        "anomaly": False,
    },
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


def enqueue_priority_estop(cmd: str = "CMD:0,90,8") -> bool:
    """Flush queued non-emergency commands and enqueue an immediate E-STOP command."""
    clean = sanitize_serial_line(cmd) or "CMD:0,90,8"
    while True:
        try:
            cmd_queue.get_nowait()
        except queue.Empty:
            break
    return enqueue_serial_cmd(clean)


_ALLOWED_RAW_CMD_PREFIXES = (
    "CMD:", "PING:", "PAGE:", "GEAR:", "BTN:", "BTN_LONG:",
    "CAL_JOY", "CAL_BAT:", "LORA_PWR:", "LORA_PROF:", "ADR:", "CPU:",
    "WIFI_SET:", "PUSH", "PUSHPRF", "TFT_RECOVER", "MENU_EXEC:",
    "CAM_FLASH:", "CAM_AUTOFLASH:", "CAM_WB:", "SCAN_ADC", "STAT",
    "STATUS", "HMI:", "HMAC:", "WP:",
)


def _is_allowed_raw_cmd(cmd_str: str) -> bool:
    if not cmd_str:
        return False
    up = cmd_str.strip().upper()
    return any(up == p or up.startswith(p) for p in _ALLOWED_RAW_CMD_PREFIXES)


def is_truthy(val) -> bool:
    """Parse boolean/numeric/string flag safely without treating '0' or 'false' as True."""
    if isinstance(val, bool):
        return val
    if isinstance(val, (int, float)):
        return math.isfinite(val) and val != 0
    if val is None:
        return False
    return str(val).strip().lower() in ("1", "true", "yes", "on")


def is_cloud_only_mode() -> bool:
    """Return True when running headless in Cloud-only mode (no local USB/UDP scan)."""
    return is_truthy(os.environ.get("GCS_CLOUD_ONLY", "0"))


def enqueue_cloud_cmd(line: str, priority: bool = False, cmd_id: str = "") -> bool:
    """Queue a sanitized command for ESP32 devices polling cloud /api/ingest or /api/cloud_cmds."""
    clean = sanitize_serial_line(line)
    if not clean:
        return False
    now_m = time.monotonic()
    entry = (now_m, clean, str(cmd_id or "").strip())
    with _cloud_cmd_lock:
        if priority:
            _cloud_pending_cmds.clear()
            _cloud_pending_cmds.appendleft(entry)
        else:
            _cloud_pending_cmds.append(entry)
    return True


def drain_cloud_pending_cmds_with_ids(max_items: int = 8) -> tuple:
    """Purge expired cloud commands and pop up to max_items FIFO (cmds, cmd_ids)."""
    now_m = time.monotonic()
    cmds = []
    cmd_ids = []
    with _cloud_cmd_lock:
        while _cloud_pending_cmds and (now_m - _cloud_pending_cmds[0][0]) > CLOUD_CMD_TTL_SEC:
            _cloud_pending_cmds.popleft()
        limit = max(1, min(int(max_items), 32))
        while _cloud_pending_cmds and len(cmds) < limit:
            item = _cloud_pending_cmds.popleft()
            cmd_str = item[1]
            c_id = item[2] if len(item) >= 3 else ""
            cmds.append(cmd_str)
            if c_id:
                cmd_ids.append(c_id)
    return cmds, cmd_ids


def drain_cloud_pending_cmds(max_items: int = 8) -> list:
    """Purge expired cloud commands and pop up to max_items FIFO commands."""
    cmds, _ = drain_cloud_pending_cmds_with_ids(max_items=max_items)
    return cmds


def get_cloud_cmd_queue_len() -> int:
    """Return number of unexpired commands waiting in the cloud command queue."""
    now_m = time.monotonic()
    with _cloud_cmd_lock:
        while _cloud_pending_cmds and (now_m - _cloud_pending_cmds[0][0]) > CLOUD_CMD_TTL_SEC:
            _cloud_pending_cmds.popleft()
        return len(_cloud_pending_cmds)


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
    env_discord = os.environ.get("DISCORD_WEBHOOK_URL", "").strip()
    cfg = {"url": GAS_DEFAULT_URL, "discord": env_discord, "ssid": "", "wifi_pass": ""}
    with config_lock:
        if os.path.exists(GCS_CFG_PATH):
            try:
                with open(GCS_CFG_PATH, "r", encoding="utf-8") as cf:
                    loaded = json.load(cf)
                if isinstance(loaded, dict):
                    for k in ("url", "discord", "ssid", "wifi_pass"):
                        if isinstance(loaded.get(k), str):
                            cfg[k] = loaded[k]
            except Exception:
                pass
    if not str(cfg.get("discord") or "").strip() and env_discord:
        cfg["discord"] = env_discord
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
_RFC1918_NETS = (
    ipaddress.ip_network("10.0.0.0/8"),
    ipaddress.ip_network("172.16.0.0/12"),
    ipaddress.ip_network("192.168.0.0/16"),
)


class _NoRedirectHandler(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


_buoy_opener = urllib.request.build_opener(_NoRedirectHandler())


def _is_valid_buoy_host(host: str) -> bool:
    """Validate RFC1918 IPv4 or .local mDNS hostname for direct Wi-Fi buoy UDP target."""
    if not isinstance(host, str):
        return False
    h = host.strip()
    if not h or len(h) > 253:
        return False
    if any(ord(ch) <= 32 or ord(ch) >= 127 for ch in h):
        return False
    try:
        ip_obj = ipaddress.ip_address(h)
        if ip_obj.version == 6 and ip_obj.ipv4_mapped is not None:
            ip_obj = ip_obj.ipv4_mapped
        if ip_obj.version != 4:
            return False
        if ip_obj.is_loopback or ip_obj.is_link_local or ip_obj.is_unspecified or ip_obj.is_multicast:
            return False
        return any(ip_obj in net for net in _RFC1918_NETS)
    except ValueError:
        low = h.lower().rstrip(".")
        if low in ("localhost", "ip6-localhost") or low.endswith(".localhost"):
            return False
        if not low.endswith(".local"):
            return False
        if not _BUOY_HOST_RE.match(low):
            return False
        try:
            infos = socket.getaddrinfo(low, 80, type=socket.SOCK_STREAM)
            for info in infos:
                resolved_ip = ipaddress.ip_address(info[4][0].split("%")[0])
                if resolved_ip.version == 6 and resolved_ip.ipv4_mapped is not None:
                    resolved_ip = resolved_ip.ipv4_mapped
                if resolved_ip.version != 4 or not any(resolved_ip in net for net in _RFC1918_NETS):
                    return False
        except OSError:
            pass
        return True


def _sanitize_wifi_field(val: str) -> str:
    """Strip serial control chars and forbidden WIFI_SET delimiters (, | ~ * :)."""
    cleaned = sanitize_serial_line(val)
    return re.sub(r"[,|~*:]", "", cleaned)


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


def build_nodes_snapshot() -> dict:
    """Build thread-safe multi-node health snapshot for esp32_s3, esp32_gcs, esp32_cam, and server."""
    now_ts = time.time()
    now_mono = time.monotonic()
    with telemetry_lock:
        s3 = dict(_node_registry["esp32_s3"])
        gcs = dict(_node_registry["esp32_gcs"])
        wifi_rx_ts = last_wifi_rx_ts
        hwm = safe_int(latest_telemetry.get("hwm"), 0)
        alr = safe_int(latest_telemetry.get("alr"), 0)
        lt_link_tier = latest_telemetry.get("link_tier") or ""
        lt_rssi = latest_telemetry.get("rssi")
        lt_s3t = latest_telemetry.get("s3t")
        lt_s3_heap = latest_telemetry.get("s3_heap", 0)
        lt_seq = latest_telemetry.get("seq", 0)
        lt_fw = latest_telemetry.get("fw") or FW_VERSION
        lt_port = latest_telemetry.get("port") or ""
        lt_gcs_temp = latest_telemetry.get("gcs_temp")
        lt_gcs_heap = latest_telemetry.get("gcs_heap", 0)
        lt_tft_page = latest_telemetry.get("tft_page", 0)
        lt_pkt_drop = latest_telemetry.get("pkt_drop", 0)

    wifi_buoy_online = (wifi_rx_ts > 0.0) and ((now_ts - wifi_rx_ts) < 3.5)
    s3_mono = float(s3.get("last_seen_mono") or 0.0)
    if s3_mono > 0.0:
        s3_age_s = round(max(0.0, now_mono - s3_mono), 1)
    elif wifi_buoy_online:
        s3_age_s = round(max(0.0, now_ts - wifi_rx_ts), 1)
    else:
        s3_age_s = None
    s3_online = bool((s3_age_s is not None and s3_age_s <= 15.0) or wifi_buoy_online)

    ok_cnt = sum(1 for i in range(len(HW_NAMES)) if (hwm & (1 << i)))
    hw_pct = (ok_cnt * 100) // len(HW_NAMES) if HW_NAMES else 100
    if not s3_online:
        s3_status = "OFFLINE"
    elif hw_pct < 80 or alr != 0:
        s3_status = "DEGRADED"
    else:
        s3_status = "ONLINE"

    gcs_mono = float(gcs.get("last_seen_mono") or 0.0)
    gcs_age_s = round(max(0.0, now_mono - gcs_mono), 1) if gcs_mono > 0.0 else None
    gcs_online = bool(gcs_age_s is not None and gcs_age_s <= 15.0)
    gcs_status = "ONLINE" if gcs_online else "OFFLINE"

    with _cam_upload_lock:
        cam_ts = float(_cam_latest_meta.get("ts_mono") or 0.0)
        cam_age_s = round(max(0.0, now_mono - cam_ts), 1) if cam_ts > 0.0 else None
        cam_online = bool(cam_ts > 0.0 and cam_age_s is not None and cam_age_s <= 30.0)
        cam_frames_rx = int(_cam_latest_meta.get("frames_rx") or 0)
        cam_ip = _cam_latest_meta.get("source_ip") or ""
        cam_ai = dict(_cam_latest_meta.get("ai") or {})

    with _ingest_lock:
        ing_cnt = int(_ingest_rx_count)
    with _sse_lock:
        sse_cnt = int(_sse_clients_count)

    eff_host = _active_bind_host or os.environ.get("GCS_BIND_HOST", "").strip() or ("0.0.0.0" if "--lan" in sys.argv else "127.0.0.1")
    bind_mode = "LAN_CLOUD" if eff_host == "0.0.0.0" else ("LOCAL" if eff_host in ("127.0.0.1", "localhost") else eff_host)

    return {
        "esp32_s3": {
            "online": s3_online,
            "status": s3_status,
            "age_s": s3_age_s,
            "link_tier": s3.get("link_tier") or lt_link_tier,
            "rssi": s3.get("rssi") if s3.get("rssi") is not None else lt_rssi,
            "temp_c": s3.get("temp_c") if s3.get("temp_c") is not None else lt_s3t,
            "heap": s3.get("heap") or lt_s3_heap,
            "ip": s3.get("ip") or "",
            "seq": s3.get("seq") or lt_seq,
            "fw": s3.get("fw") or lt_fw,
            "src": s3.get("src") or lt_port,
        },
        "esp32_gcs": {
            "online": gcs_online,
            "status": gcs_status,
            "age_s": gcs_age_s,
            "link_tier": gcs.get("link_tier") or lt_link_tier,
            "rssi": gcs.get("rssi"),
            "temp_c": gcs.get("temp_c") if gcs.get("temp_c") is not None else lt_gcs_temp,
            "heap": gcs.get("heap") or lt_gcs_heap,
            "ip": gcs.get("ip") or "",
            "tft_page": gcs.get("tft_page") if gcs.get("tft_page") is not None else lt_tft_page,
            "pkt_drop": gcs.get("pkt_drop") if gcs.get("pkt_drop") is not None else lt_pkt_drop,
            "s3_online": gcs.get("s3_online_reported") if gcs.get("s3_online_reported") is not None else s3_online,
        },
        "esp32_cam": {
            "online": cam_online,
            "status": "ONLINE" if cam_online else "OFFLINE",
            "age_s": cam_age_s,
            "frames_rx": cam_frames_rx,
            "ip": cam_ip,
            "ai_label": cam_ai.get("label", "CHUA_CO"),
            "person_detected": bool(cam_ai.get("person_detected", False)),
        },
        "server": {
            "online": True,
            "uptime_s": round(max(0.0, now_mono - _server_start_mono), 1),
            "ingest_rx_count": ing_cnt,
            "sse_clients": sse_cnt,
            "bind_mode": bind_mode,
        },
    }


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
        snap["age"] = None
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
    snap["nodes"] = build_nodes_snapshot()
    return snap


def send_joy_command(thr, steer, winch=None) -> dict:
    """Mix differential joystick thrust/steer and send via Wi-Fi UDP with LoRa Serial fallback."""
    global last_joy_state, _joy_udp_seq
    thr_v = safe_int(thr, 0, -100, 100)
    str_v = safe_int(steer, 0, -100, 100)
    w_v = safe_int(winch, 0, 0, WINCH_CMD_MAX) if winch is not None and str(winch).strip() != "" else 0
    if w_v in (1, 2, 3):
        thr_v = 0
        str_v = 0
    mot_l = max(-100, min(100, thr_v + str_v))
    mot_r = max(-100, min(100, thr_v - str_v))
    now_ts = time.time()

    with telemetry_lock:
        if latest_telemetry.get("geofence_violated") and thr_v != 0:
            bridge_log.warning("[GEOFENCE] Joy thrust active (%d,%d) while geofence violated", thr_v, str_v)
        _joy_udp_seq = max(int(now_ts) & 0xFFFFFFFF, _joy_udp_seq + 1)
        joy_seq = _joy_udp_seq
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
        pkt = sign_hmac_command(f"JOY:{thr_v},{str_v},{w_v}", seq=joy_seq).encode("utf-8")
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
        with _CSV_LOCK:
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
            "seq": safe_int(d.get("seq"), 0),
            "ph": safe_float(d.get("ph"), 0.0),
            "do": safe_float(d.get("do"), 0.0),
            "tds": safe_float(d.get("tds"), 0.0),
            "ec": safe_float(d.get("ec"), 0.0),
            "ntu": safe_float(d.get("ntu"), 0.0),
            "temp": safe_float(d.get("temp"), 0.0),
            "depth": safe_float(d.get("dep", d.get("depth")), 0.0),
            "amp": safe_float(d.get("amp"), 0.0),
            "bat": safe_float(d.get("bat"), 0.0),
            "lat": safe_float(d.get("lat"), 0.0),
            "lng": safe_float(d.get("lng"), 0.0),
            "wqi": safe_int(d.get("wqi"), 0),
        }
        with telemetry_lock:
            history_cache.append(hist_entry)
    except OSError as exc:
        bridge_log.debug("Lỗi ghi CSV: %s", exc)


def load_field_notes() -> list:
    """Load persisted field observation notes from JSON safely."""
    with field_notes_lock:
        if not os.path.exists(FIELD_NOTES_PATH):
            return []
        try:
            with open(FIELD_NOTES_PATH, "r", encoding="utf-8") as fh:
                data = json.load(fh)
            if isinstance(data, list):
                return [wai.sanitize_field_note(x) for x in data[-200:]]
        except Exception:
            pass
        return []


def append_field_note(raw_note: dict) -> dict:
    """Sanitize and atomically append a field observation note."""
    clean = wai.sanitize_field_note(raw_note)
    with field_notes_lock:
        notes = []
        if os.path.exists(FIELD_NOTES_PATH):
            try:
                with open(FIELD_NOTES_PATH, "r", encoding="utf-8") as fh:
                    loaded = json.load(fh)
                if isinstance(loaded, list):
                    notes = loaded[-199:]
            except Exception:
                notes = []
        notes.append(clean)
        atomic_write_json(FIELD_NOTES_PATH, notes)
    return clean


def _get_analytics_context(query: dict = None, include_history: bool = True) -> tuple:
    """Return (sample, history, is_demo, rain_mm_h, scenario) without mutating live storage."""
    q = query or {}
    demo_req = "demo" in q and is_truthy(q["demo"][0])
    sc_req = (q.get("scenario", [""])[0] or "").strip().lower()
    rain_override = safe_float(q.get("rain", [None])[0], None) if "rain" in q else None

    if demo_req or showcase_sim.is_active():
        if demo_req and sc_req in wai.VALID_SHOWCASE_SCENARIOS and sc_req != "off":
            tmp_sim = wai.ShowcaseSimulator()
            tmp_sim.set_scenario(sc_req, rain_mm_h=rain_override)
            bundle = tmp_sim.generate_snapshot()
        else:
            bundle = showcase_sim.generate_snapshot()
        rain = rain_override if rain_override is not None else bundle["rain_mm_h"]
        rows_out = bundle["history"] if include_history else []
        return bundle["sample"], rows_out, True, rain, bundle["sample"].get("scenario", showcase_sim.scenario)

    snap = build_telemetry_snapshot()
    if include_history:
        with telemetry_lock:
            rows = copy.deepcopy(list(history_cache))
    else:
        rows = []
    rain = rain_override if rain_override is not None else 0.0
    return snap, rows, False, rain, "off"


def _compute_sync_analytics_fields(sample: dict, rows: list, rain_mm_h: float = 0.0) -> dict:
    """Compute synchronized VN-WQI, QCVN 08, stratification, flood & anomaly metadata."""
    ph = safe_float(sample.get("ph"), 0.0)
    do_v = safe_float(sample.get("do"), 0.0)
    ntu = safe_float(sample.get("ntu"), 0.0)
    tds = safe_float(sample.get("tds"), 0.0)
    temp = safe_float(sample.get("temp"), 25.0)
    adf = safe_int(sample.get("adf"), 0)

    vn_wqi_info = wai.calc_vn_wqi(ph, do_v, ntu, tds, temp)
    qual = wai.classify_sample_quality(sample)
    qcvn_label = wai.evaluate_qcvn_status(ph, tds, ntu, temp, do_v, adf=adf)

    prf = sample.get("prf")
    if not isinstance(prf, dict):
        with telemetry_lock:
            prf = copy.deepcopy(latest_telemetry.get("prf", {}))
    strat = wai.analyze_stratification_risk(
        prf.get("s", {}) if isinstance(prf, dict) else {},
        prf.get("m", {}) if isinstance(prf, dict) else {},
        prf.get("b", {}) if isinstance(prf, dict) else {},
    )
    flood = wai.evaluate_flood_risk(rows, rain_mm_h=rain_mm_h)
    return {
        "vn_wqi": vn_wqi_info.get("wqi", 0),
        "vn_wqi_grade": vn_wqi_info.get("grade", ""),
        "vn_wqi_color": vn_wqi_info.get("color", "#22d3ee"),
        "quality_flag": qual.get("flag", "GOOD"),
        "quality_score": qual.get("score", 100),
        "qcvn_label": qcvn_label,
        "strat_risk": strat.get("risk_level", "CHUA_DO"),
        "strat_delta_t": strat.get("delta_t_surf_bot", 0.0),
        "strat_delta_do": strat.get("delta_do_surf_bot", 0.0),
        "flood_level": flood.get("level", "BINH_THUONG"),
        "flood_score": flood.get("score", 0),
        "sync_ts": round(time.time(), 2),
    }


def build_synced_telemetry_snapshot(query: dict = None, cached_sync: dict = None) -> dict:
    """Return telemetry synchronized in RAM with active Showcase/Demo & analytics metadata."""
    sample, rows, is_demo, rain_mm_h, scenario = _get_analytics_context(query, include_history=(cached_sync is None))
    snap = sample if (not is_demo and isinstance(sample, dict)) else build_telemetry_snapshot()

    if is_demo and isinstance(sample, dict):
        demo_keys = (
            "seq", "lat", "lng", "ph", "tds", "ntu", "temp", "do", "ec",
            "bat", "amp", "depth", "level_cm", "wqi", "adf", "hwm", "prf",
        )
        for k in demo_keys:
            if k in sample and sample[k] is not None:
                snap[k] = copy.deepcopy(sample[k])
        if "depth" in sample and sample["depth"] is not None:
            snap["depth_m"] = sample["depth"]
        snap["online"] = True
        snap["link_tier"] = snap.get("link_tier") or "DEMO_SIM"
        snap["link_mode"] = f"DEMO/{scenario.upper()}"
        snap["rssi"] = safe_int(sample.get("rssi"), -68)
        snap["snr"] = safe_float(sample.get("snr"), 8.5)
        snap["roll"] = safe_float(sample.get("roll"), 1.2)
        snap["pitch"] = safe_float(sample.get("pitch"), -0.8)
        snap["hdg"] = safe_float(sample.get("hdg"), 124.0)
        snap["mot_l"] = safe_int(sample.get("mot_l"), 28)
        snap["mot_r"] = safe_int(sample.get("mot_r"), 32)
        snap["is_demo"] = True
        snap["demo_scenario"] = scenario
        snap["demo_rain_mm_h"] = rain_mm_h
        snap["demo_banner"] = sample.get("demo_banner", wai.DEMO_BANNER_VI)
        sync_source = snap
    else:
        snap["is_demo"] = False
        snap["demo_scenario"] = "off"
        snap["demo_rain_mm_h"] = 0.0
        snap["demo_banner"] = ""
        sync_source = snap

    if cached_sync is None:
        cached_sync = _compute_sync_analytics_fields(sync_source, rows, rain_mm_h=rain_mm_h)
    snap.update(cached_sync)
    return snap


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
        if any(k in desc for k in ("1a86:7523", "10c4:ea60", "cp210", "ch340", "ch341", "ch343", "ch910", "ftdi")):
            return (0, p.device)
        if "303a:1001" in desc or "usb jtag" in desc:
            return (2, p.device)
        if any(k in desc for k in ("usb", "serial", "uart", "espressif")):
            return (1, p.device)
        return (3, p.device)

    sorted_ports = sorted(filtered, key=port_rank)
    candidates = [(p.device, p.description or "USB-Serial") for p in sorted_ports]
    if preferred_port:
        candidates = [(preferred_port, "Explicit Port")] + [c for c in candidates if c[0].upper() != preferred_port.upper()]
    return candidates


USV_PACKET_RE = re.compile(r"USV:([^*\r\n]+)\*([0-9A-Fa-f]{2})")
PRF_PACKET_RE = re.compile(r"PRF:([^*\r\n]+)\*([0-9A-Fa-f]{2})")
ENV_PACKET_RE = re.compile(r"ENV:([^*\r\n]+)\*([0-9A-Fa-f]{2})")
CAM_AI_PACKET_RE = re.compile(r"CAM_AI:([^*\r\n]+)\*([0-9A-Fa-f]{2})")
BIN_PACKET_RE = re.compile(r"BIN:([0-9A-Fa-f]{172})\b")

_live_db_lock = threading.Lock()
_last_live_db_mono = 0.0
_last_bin_seq = None
_last_bin_mono = 0.0


def _persist_live_db_throttled(snapshot: dict, port_name: str):
    """Persist validated live telemetry into SQLite cloud_db at most once every 2.0s."""
    global _last_live_db_mono
    now_m = time.monotonic()
    with _live_db_lock:
        if (now_m - _last_live_db_mono) < 2.0:
            return
        _last_live_db_mono = now_m
    try:
        poll_sev, _ = _calc_point_pollution(
            safe_float(snapshot.get("ph"), 0.0),
            safe_float(snapshot.get("tds"), 0.0),
            safe_float(snapshot.get("ntu"), 0.0),
            safe_float(snapshot.get("do"), 0.0),
            safe_float(snapshot.get("wqi"), 0.0),
            "composite",
        )
        cloud_db.record_telemetry(
            snapshot,
            device_id=f"USV-{port_name}"[:48],
            client_ip=str(snapshot.get("ip") or ""),
            pollution_sev=poll_sev,
        )
    except Exception as exc:
        bridge_log.debug("Live DB persist error: %s", exc)


def parse_usv_telemetry(line: str, port_name: str = "SERIAL") -> bool:
    """Parse and verify USV:, PRF:, ENV:, CAM_AI:, or BIN: telemetry line and update latest_telemetry."""
    global last_usv_rx_mono, _last_bin_seq, _last_bin_mono
    is_shared_log = (port_name == "SHARED-LOG")
    try:
        rssi_val = None
        snr_val = None
        link_m = re.search(r"\bLINK:([A-Za-z0-9_]+)", line)
        detected_tier = "WIFI_20HZ" if port_name in ("WIFI", "WIFI-UDP") else (link_m.group(1).upper() if link_m else None)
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

                with telemetry_lock:
                    last_usv_rx_mono = time.monotonic()
                    latest_telemetry["online"] = True
                    latest_telemetry["port"] = port_name
                    if not is_shared_log:
                        _last_bin_seq = tele_bin.get("seq")
                        _last_bin_mono = last_usv_rx_mono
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
                    if not is_shared_log:
                        _update_node_seen_locked(
                            "esp32_s3",
                            last_seen_mono=last_usv_rx_mono,
                            link_tier=detected_tier or latest_telemetry.get("link_tier"),
                            rssi=rssi_val,
                            snr=snr_val,
                            temp_c=tele_bin.get("s3t"),
                            heap=tele_bin.get("s3_heap"),
                            fw=FW_VERSION,
                            seq=tele_bin.get("seq"),
                            src=port_name,
                        )
                        if port_name not in ("WIFI", "WIFI-UDP") and not port_name.startswith("CLOUD"):
                            _update_node_seen_locked(
                                "esp32_gcs",
                                link_tier=detected_tier or latest_telemetry.get("link_tier"),
                                rssi=rssi_val,
                                snr=snr_val,
                                src=port_name,
                                s3_online_reported=True,
                            )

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
                    _persist_live_db_throttled(snapshot, port_name)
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
                    with telemetry_lock:
                        last_usv_rx_mono = time.monotonic()
                        latest_telemetry["online"] = True
                        latest_telemetry["prf"]["s"] = s_obj
                        latest_telemetry["prf"]["m"] = m_obj
                        latest_telemetry["prf"]["b"] = b_obj
                        latest_telemetry["crc_ok"] += 1
                        if detected_tier and detected_tier != latest_telemetry.get("link_tier"):
                            latest_telemetry["link_tier"] = detected_tier
                            latest_telemetry["ho_cnt"] = int(latest_telemetry.get("ho_cnt", 0)) + 1
                        if not is_shared_log:
                            _update_node_seen_locked(
                                "esp32_s3",
                                last_seen_mono=last_usv_rx_mono,
                                link_tier=detected_tier or latest_telemetry.get("link_tier"),
                                rssi=rssi_val,
                                snr=snr_val,
                                src=port_name,
                            )
                            if port_name not in ("WIFI", "WIFI-UDP") and not port_name.startswith("CLOUD"):
                                _update_node_seen_locked("esp32_gcs", src=port_name, s3_online_reported=True)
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

        if "ENV:" in line:
            em = ENV_PACKET_RE.search(line)
            if em:
                env_payload, env_crc = em.group(1), em.group(2)
                if not verify_crc8(env_payload, env_crc, prefix="ENV:"):
                    with telemetry_lock:
                        latest_telemetry["crc_err"] += 1
                    if not is_shared_log:
                        bridge_log.warning("CRC-8 sai tren goi ENV (nhan *%s) -> bo goi!", env_crc)
                    return False
                ef = env_payload.split(",")
                if len(ef) >= 13:
                    air_t = safe_float(ef[0], 0.0)
                    air_h = safe_float(ef[1], 0.0)
                    dew_p = safe_float(ef[2], 0.0)
                    sr04_cm = safe_float(ef[3], 0.0)
                    sonar_f_cm = safe_float(ef[4], 0.0)
                    lidar_cm = safe_float(ef[5], 0.0)
                    lidar_hz = safe_float(ef[6], 0.0)
                    ads_mask = safe_int(ef[7], 0)
                    ads_mv = [round(safe_float(ef[8 + i], 0.0), 1) for i in range(4)]
                    eflags = safe_int(ef[12], 0)
                    dht_ok = bool(eflags & 0x01)
                    sr04_ok = bool(eflags & 0x02)
                    sonar_ok = bool(eflags & 0x04)
                    lidar_ok = bool(eflags & 0x08) or lidar_hz > 0.2
                    ads_ok = bool(eflags & 0x10)
                    cond_warn = bool(eflags & 0x20)
                    rear_stop = bool(eflags & 0x40)
                    lidar_pwm_val = None
                    if len(ef) >= 14 and ef[13].strip() != "":
                        lidar_pwm_val = safe_int(ef[13], None, 0, 255)
                    with telemetry_lock:
                        last_usv_rx_mono = time.monotonic()
                        latest_telemetry["online"] = True
                        latest_telemetry["crc_ok"] += 1
                        latest_telemetry["dht_ok"] = dht_ok
                        latest_telemetry["air_temp"] = round(air_t, 1) if dht_ok else 0.0
                        latest_telemetry["air_hum"] = round(air_h, 0) if dht_ok else 0.0
                        latest_telemetry["dew_point"] = round(dew_p, 1) if dht_ok else 0.0
                        latest_telemetry["hull_cond_warn"] = dht_ok and cond_warn
                        latest_telemetry["sound_spd_ms"] = round(331.3 + 0.606 * air_t, 2) if dht_ok else None
                        latest_telemetry["hcsr04_ok"] = sr04_ok
                        latest_telemetry["hcsr04_cm"] = round(sr04_cm, 1) if sr04_ok else -1.0
                        latest_telemetry["sonar_ok"] = sonar_ok
                        latest_telemetry["sonar_f_cm"] = round(sonar_f_cm, 1) if sonar_ok else -1.0
                        latest_telemetry["lidar_cm"] = round(lidar_cm, 1) if lidar_ok else -1.0
                        latest_telemetry["lidar_hz"] = round(lidar_hz, 1) if lidar_ok else 0.0
                        latest_telemetry["lidar_rpm"] = int(round(lidar_hz * 60.0)) if lidar_ok else 0
                        latest_telemetry["rear_obs_stop"] = rear_stop
                        latest_telemetry["ads_mask"] = ads_mask
                        latest_telemetry["ads_mv"] = ads_mv
                        if lidar_pwm_val is not None:
                            latest_telemetry["lidar_pwm"] = lidar_pwm_val
                        if ads_ok:
                            latest_telemetry["s3_bflags"] = int(latest_telemetry.get("s3_bflags", 0) or 0) | 0x80
                        if not is_shared_log:
                            _update_node_seen_locked(
                                "esp32_s3",
                                last_seen_mono=last_usv_rx_mono,
                                link_tier=detected_tier or latest_telemetry.get("link_tier"),
                                rssi=rssi_val,
                                snr=snr_val,
                                src=port_name,
                            )
                            if port_name not in ("WIFI", "WIFI-UDP") and not port_name.startswith("CLOUD"):
                                _update_node_seen_locked("esp32_gcs", src=port_name, s3_online_reported=True)
                    with _buoy_diag_cache_lock:
                        global _buoy_diag_cache_mono, _buoy_diag_cache_data
                        _buoy_diag_cache_mono = time.monotonic()
                        diag_upd = {
                            "ok": True,
                            "ads1115": 1 if ads_ok else 0,
                            "ads_mask": ads_mask,
                            "ads_mv": ads_mv,
                            "sonar_ok": sonar_ok,
                            "sonar_f_cm": sonar_f_cm if sonar_ok else 0.0,
                            "hcsr04_ok": sr04_ok,
                            "hcsr04_cm": sr04_cm if sr04_ok else 0.0,
                            "lidar_ok": lidar_ok,
                            "lidar_cm": lidar_cm if lidar_ok else 0.0,
                            "lidar_hz": lidar_hz if lidar_ok else 0.0,
                            "lidar_rpm": int(round(lidar_hz * 60.0)) if lidar_ok else 0,
                            "dht_ok": dht_ok,
                            "air_temp": air_t if dht_ok else 0.0,
                            "air_hum": air_h if dht_ok else 0.0,
                            "dew_point": dew_p if dht_ok else 0.0,
                            "hull_cond_warn": dht_ok and cond_warn,
                            "rear_obs_stop": rear_stop,
                            "dist_src": "FUSED" if (sonar_ok and lidar_ok) else ("LIDAR" if lidar_ok else ("SONAR" if sonar_ok else "NONE")),
                        }
                        if lidar_pwm_val is not None:
                            diag_upd["lidar_pwm"] = lidar_pwm_val
                        _buoy_diag_cache_data.update(diag_upd)
                    return True

        if "CAM_AI:" in line:
            cm = CAM_AI_PACKET_RE.search(line)
            if cm:
                cam_payload, cam_crc = cm.group(1), cm.group(2)
                if not verify_crc8(cam_payload, cam_crc, prefix="CAM_AI:"):
                    with telemetry_lock:
                        latest_telemetry["crc_err"] += 1
                    if not is_shared_log:
                        bridge_log.warning("CRC-8 sai tren goi CAM_AI (nhan *%s) -> bo goi!", cam_crc)
                    return False
                cf = cam_payload.split(",")
                if len(cf) >= 7:
                    ai_cls = safe_int(cf[0], 0, 0, 10)
                    ai_alg = safe_int(cf[1], 0, 0, 100)
                    ai_mud = safe_int(cf[2], 0, 0, 100)
                    ai_oil = safe_int(cf[3], 0, 0, 100)
                    ai_deb = safe_int(cf[4], 0, 0, 100)
                    ai_brt = safe_int(cf[5], 0, 0, 100)
                    ai_flags = safe_int(cf[6], 0, 0, 255)
                    ai_lbl = CAM_AI_LABELS.get(ai_cls, "NUOC SACH")
                    ai_anom = bool(ai_flags & 0x04)
                    ai_obj = {
                        "ok": True,
                        "class_id": ai_cls,
                        "label": ai_lbl,
                        "algae_pct": ai_alg,
                        "mud_pct": ai_mud,
                        "oil_pct": ai_oil,
                        "debris_pct": ai_deb,
                        "bright_pct": ai_brt,
                        "flags": ai_flags,
                        "underwater": bool(ai_flags & 0x01),
                        "auto_flash": bool(ai_flags & 0x02),
                        "anomaly": ai_anom,
                        "person_detected": bool(ai_flags & 0x08) or (ai_cls == 5),
                    }
                    with _cam_upload_lock:
                        _cam_latest_meta["ai"].update(ai_obj)
                        cam_ai_full = dict(_cam_latest_meta["ai"])
                    with telemetry_lock:
                        last_usv_rx_mono = time.monotonic()
                        latest_telemetry["online"] = True
                        latest_telemetry["crc_ok"] += 1
                        latest_telemetry["cam_ai"] = cam_ai_full
                        if not is_shared_log:
                            _update_node_seen_locked("esp32_s3", last_seen_mono=last_usv_rx_mono, src=port_name)
                            if port_name not in ("WIFI", "WIFI-UDP") and not port_name.startswith("CLOUD"):
                                _update_node_seen_locked("esp32_gcs", src=port_name, s3_online_reported=True)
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

        with telemetry_lock:
            now_rx_m = time.monotonic()
            is_recent_bin = (_last_bin_mono > 0.0) and ((now_rx_m - _last_bin_mono) < 2.5)
            last_usv_rx_mono = now_rx_m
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
            ph_slope_in = safe_int(f[45], None, 0, 200) if len(f) >= 48 else None
            th_max_in = safe_float(f[46], None) if len(f) >= 48 else None
            ct_bits_in = safe_int(f[47], None, 0, 255) if len(f) >= 48 else None
            if len(f) >= 45:
                if not (is_recent_bin and ph_mv == 0 and tds_mv == 0 and ntu_mv == 0 and acs_mv == 0):
                    latest_telemetry["ph_mv"] = ph_mv
                    latest_telemetry["tds_mv"] = tds_mv
                    latest_telemetry["ntu_mv"] = ntu_mv
                    latest_telemetry["acs_mv"] = acs_mv
                latest_telemetry["bat_mv"] = bat_mv
                latest_telemetry["s3_heap"] = s3_heap_kb * 1024
                latest_telemetry["s3_bflags"] = s3_bflags
            if ph_slope_in is not None:
                latest_telemetry["ph_slope_pct"] = ph_slope_in
            if th_max_in is not None:
                latest_telemetry["thermal_max_c"] = th_max_in
            if ct_bits_in is not None:
                latest_telemetry["ct_bits"] = ct_bits_in
                latest_telemetry["dr_active"] = bool(ct_bits_in & 0x04)
                latest_telemetry["has_thermal"] = bool(ct_bits_in & 0x08)
            latest_telemetry["fw"] = FW_VERSION
            latest_telemetry["proto"] = 3
            latest_telemetry["age"] = 0
            latest_telemetry["qcvn"] = calc_qcvn08_grade(ph, do_val, ntu, tds)
            latest_telemetry["qcvn_cls"] = evaluate_qcvn_status(ph, tds, ntu, temp, do_val, adf_val)
            if not (is_recent_bin and _last_bin_seq == seq):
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

            if not is_shared_log:
                _update_node_seen_locked(
                    "esp32_s3",
                    last_seen_mono=now_rx_m,
                    link_tier=detected_tier or latest_telemetry.get("link_tier"),
                    rssi=rssi_val,
                    snr=snr_val,
                    temp_c=s3t,
                    heap=(s3_heap_kb * 1024) if len(f) >= 45 else None,
                    fw=FW_VERSION,
                    seq=seq,
                    src=port_name,
                )
                if port_name not in ("WIFI", "WIFI-UDP") and not port_name.startswith("CLOUD"):
                    _update_node_seen_locked(
                        "esp32_gcs",
                        link_tier=detected_tier or latest_telemetry.get("link_tier"),
                        rssi=rssi_val,
                        snr=snr_val,
                        src=port_name,
                        s3_online_reported=True,
                    )

            snapshot = copy.deepcopy(latest_telemetry)
            is_bin_dup = (
                (_last_bin_seq is not None)
                and (seq == _last_bin_seq)
                and ((last_usv_rx_mono - _last_bin_mono) < 1.5)
            )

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
            if not is_bin_dup:
                append_offline_csv(snapshot, port_name)
                _persist_live_db_throttled(snapshot, port_name)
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
    if "USV:" in txt or "PRF:" in txt or "BIN:" in txt or "ENV:" in txt or "CAM_AI:" in txt:
        return parse_usv_telemetry(txt, port_name=source)
    return False


def buoy_wifi_udp_thread():
    """Daemon UDP bridge for direct Wi-Fi buoy telemetry RX and signed PING_USV keepalive TX."""
    global wifi_buoy_udp_sock, last_wifi_rx_ts, _joy_udp_seq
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
                buoy_ip_cfg = str(cfg.get("buoy_ip", "") or "").strip()
                target = (buoy_ip_cfg, int(cfg.get("udp_port", 4210)))
                if cfg.get("enabled") and target[0] and (
                    target != last_ping_target or (now_m - last_ping_mono) >= 2.0
                ):
                    last_ping_mono = now_m
                    last_ping_target = target
                    try:
                        with telemetry_lock:
                            _joy_udp_seq = max(int(time.time()) & 0xFFFFFFFF, _joy_udp_seq + 1)
                            ping_seq = _joy_udp_seq
                        signed_ping = sign_hmac_command("PING_USV", seq=ping_seq).encode("utf-8")
                        sock.sendto(signed_ping, target)
                    except OSError:
                        pass

                try:
                    data, addr = sock.recvfrom(4096)
                except (socket.timeout, BlockingIOError):
                    continue
                except OSError:
                    break

                if not data:
                    continue
                src_ip = addr[0] if addr else ""
                if buoy_ip_cfg and src_ip and src_ip not in (buoy_ip_cfg, "127.0.0.1", "::1"):
                    bridge_log.debug("[WIFI-UDP] Rejected packet from unexpected source IP: %s", src_ip)
                    continue

                strict_hmac = os.environ.get("GCS_STRICT_UDP_HMAC", "0").strip() == "1"
                decoded = data.decode("utf-8", errors="replace")
                for raw_ln in decoded.splitlines():
                    ln = raw_ln.strip()
                    if not ln:
                        continue
                    if strict_hmac and not ln.startswith("BIN:"):
                        # Allow only packets carrying ~<seq>:<8HEX> valid HMAC when strict mode enabled
                        m_hm = re.match(r"^(.*)~(\d+):([0-9A-Fa-f]{8})(?:\*([0-9A-Fa-f]{2}))?$", ln)
                        if not m_hm or not verify_hmac_command(m_hm.group(1), m_hm.group(2), m_hm.group(3), last_seq=0):
                            bridge_log.warning("[WIFI-UDP] Dropped unsigned/invalid HMAC UDP packet in strict mode")
                            continue
                        ln = m_hm.group(1)
                    if "USV:" in ln or "PRF:" in ln or "BIN:" in ln or "ENV:" in ln or "CAM_AI:" in ln:
                        if handle_raw_line(ln, source="WIFI"):
                            with telemetry_lock:
                                last_wifi_rx_ts = time.time()
                                _update_node_seen_locked("esp32_s3", ip=src_ip or None, link_tier="WIFI_20HZ", src="WIFI")
                    elif ln.startswith(("PONG", "ACK")):
                        with telemetry_lock:
                            last_wifi_rx_ts = time.time()
                            _update_node_seen_locked("esp32_s3", ip=src_ip or None, link_tier="WIFI_20HZ", src="WIFI")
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


_GCS_DIAG_KV_RE = re.compile(r"([A-Za-z0-9_]+)\s*[:=]\s*([^\s,|]+)")


def _parse_gcs_diag_line(txt: str) -> bool:
    """Parse [GCS-DIAG] / [GCS-VSPI-BENCH] and GCS Thermal lines into latest_telemetry."""
    if not txt:
        return False
    upd = {}
    if "GCS-Chip:" in txt:
        try:
            gcst_v = safe_float(txt.split("GCS-Chip:")[1].split("C")[0].strip(), None)
            if gcst_v is not None:
                upd["gcst"] = gcst_v
                upd["gcs_temp"] = gcst_v
        except Exception:
            pass
    if "GCS Thermal:" in txt:
        m_t = re.search(r"Temp\s*:\s*([+-]?\d+(?:\.\d+)?)\s*C?", txt, re.IGNORECASE)
        if m_t:
            t_v = safe_float(m_t.group(1), None)
            if t_v is not None:
                upd["gcs_temp"] = t_v
                upd["gcst"] = t_v
    if "[GCS-DIAG]" in txt or "[GCS-VSPI-BENCH]" in txt:
        int_map = {
            "tft_page": ("tft_page", 0, 20),
            "page": ("tft_page", 0, 20),
            "gear": ("gear", 0, 5),
            "lora_prof": ("lora_prof", 0, 4),
            "prof": ("lora_prof", 0, 4),
            "bin_mode": ("bin_mode", 0, 2),
            "bin": ("bin_mode", 0, 2),
            "tft_ms": ("tft_ms", 0, None),
            "tft_max_ms": ("tft_max_ms", 0, None),
            "tft_max": ("tft_max_ms", 0, None),
            "lora_poll_us": ("lora_poll_us", 0, None),
            "lora_us": ("lora_poll_us", 0, None),
            "gcs_heap": ("gcs_heap", 0, None),
            "heap": ("gcs_heap", 0, None),
            "gcs_min_heap": ("gcs_min_heap", 0, None),
            "min_heap": ("gcs_min_heap", 0, None),
            "mheap": ("gcs_min_heap", 0, None),
            "max_alloc_heap": ("max_alloc_heap", 0, None),
            "max_alloc": ("max_alloc_heap", 0, None),
            "maxblk": ("max_alloc_heap", 0, None),
            "pkt_drop": ("pkt_drop", 0, None),
            "drop": ("pkt_drop", 0, None),
            "lora_rec": ("lora_rec", 0, None),
            "rec": ("lora_rec", 0, None),
            "lora_lbt": ("lora_lbt", 0, None),
            "lbt": ("lora_lbt", 0, None),
            "tri": ("trilink", 0, 2),
            "trilink": ("trilink", 0, 2),
            "ho": ("ho_cnt", 0, None),
            "ho_cnt": ("ho_cnt", 0, None),
            "midx": ("menu_idx", 0, 23),
            "lpwm": ("lidar_pwm", 0, 255),
            "lidar_pwm": ("lidar_pwm", 0, 255),
            "brx": ("bin_rx", 0, None),
            "bin_rx": ("bin_rx", 0, None),
        }
        bool_map = {
            "auto": "auto",
            "obs_avoid": "obs_avoid",
            "obs": "obs_avoid",
            "rth": "rth",
            "anchor": "anchor",
            "neo": "anchor",
            "anc": "anchor",
            "cam_flash": "cam_flash",
            "flash": "cam_flash",
            "fl": "cam_flash",
            "adr": "adr",
            "sim4g_trb": "sim4g_trb",
            "trb": "sim4g_trb",
            "lrdy": "lora_ready",
            "lora_ready": "lora_ready",
            "caf": "cam_auto_flash",
            "cam_af": "cam_auto_flash",
            "cuw": "cam_underwater",
            "cam_uw": "cam_underwater",
            "eco": "solar_eco",
            "solar_eco": "solar_eco",
        }
        for raw_k, raw_v in _GCS_DIAG_KV_RE.findall(txt):
            kl = raw_k.lower()
            if kl in int_map:
                dest_k, lo, hi = int_map[kl]
                iv = safe_int(raw_v, None, lo, hi)
                if iv is not None:
                    upd[dest_k] = iv
            elif kl in bool_map:
                upd[bool_map[kl]] = is_truthy(raw_v)
            elif kl == "tier":
                upd["link_tier"] = str(raw_v).strip().upper()[:24]
            elif kl in ("gcs_temp", "temp"):
                fv = safe_float(raw_v.rstrip("Cc°"), None)
                if fv is not None:
                    upd["gcs_temp"] = fv
                    upd["gcst"] = fv
    if not upd:
        return False
    with telemetry_lock:
        latest_telemetry.update(upd)
        _update_node_seen_locked(
            "esp32_gcs",
            temp_c=upd.get("gcs_temp"),
            heap=upd.get("gcs_heap"),
            tft_page=upd.get("tft_page"),
            pkt_drop=upd.get("pkt_drop"),
            link_tier=upd.get("link_tier"),
            src="SERIAL_DIAG",
        )
    return True


def serial_reader_thread(preferred_port=None):
    """Single Serial I/O thread with DTR/RTS pre-open disable, 12s silence cooldown, and cmd_queue safety."""
    global raw_line_seq, last_usv_rx_mono
    silent_ports = {}

    while True:
        now_m = time.monotonic()
        silent_ports = {p: exp for p, exp in silent_ports.items() if exp > now_m}
        all_candidates = detect_gcs_candidate_ports(preferred_port) if serial is not None else []
        candidates = [(p, d) for (p, d) in all_candidates if p not in silent_ports]
        if not candidates and all_candidates:
            wait_s = min(2.0, max(0.2, min(silent_ports.values()) - now_m))
            time.sleep(wait_s)
            continue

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
            last_rx_mono = port_open_mono
            valid_frames_on_port = 0

            try:
                while True:
                    serial_write_err = False
                    while not cmd_queue.empty():
                        cmd_str = None
                        try:
                            cmd_str = cmd_queue.get_nowait()
                        except queue.Empty:
                            break
                        try:
                            opened_ser.write(cmd_str.encode("utf-8"))
                            opened_ser.flush()
                            bridge_log.info("[TX-CMD -> %s] %s", opened_port, cmd_str.strip())
                        except (serial.SerialException, OSError) as w_exc:
                            rest = []
                            while not cmd_queue.empty():
                                try:
                                    rest.append(cmd_queue.get_nowait())
                                except queue.Empty:
                                    break
                            for item in [cmd_str] + rest:
                                try:
                                    cmd_queue.put_nowait(item)
                                except queue.Full:
                                    break
                            bridge_log.warning("Lỗi ghi lệnh Serial (%s): %s -> giữ lệnh & ngắt để kết nối lại!", opened_port, w_exc)
                            serial_write_err = True
                            break
                        except Exception as w_exc:
                            bridge_log.warning("Lỗi hàng đợi lệnh Serial (%s): %s", opened_port, w_exc)
                    if serial_write_err:
                        break

                    raw = opened_ser.readline()
                    if raw:
                        txt = raw.decode("utf-8", errors="replace").strip()
                        if txt:
                            last_rx_mono = time.monotonic()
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
                                        _update_node_seen_locked("esp32_gcs", ip=ip_str, src=opened_port)
                                except Exception:
                                    pass

                            _parse_gcs_diag_line(txt)

                            if "[GCS-" in txt:
                                valid_frames_on_port += 1

                            if "USV:" in txt or "PRF:" in txt or "BIN:" in txt or "ENV:" in txt or "CAM_AI:" in txt:
                                if parse_usv_telemetry(txt, port_name=opened_port):
                                    valid_frames_on_port += 1

                    if valid_frames_on_port == 0 and (time.monotonic() - port_open_mono) > 12.0:
                        bridge_log.warning("Cổng %s im lặng >12s (không có khung [GCS-/USV:/PRF:) -> tạm nghỉ 30s, thử cổng khác.", opened_port)
                        silent_ports[opened_port] = time.monotonic() + 30.0
                        break
                    if valid_frames_on_port > 0 and (time.monotonic() - last_rx_mono) > 15.0:
                        bridge_log.warning("Cổng %s treo im >15s sau khi nhận dữ liệu -> đóng & mở lại COM!", opened_port)
                        break
            except (serial.SerialException, OSError) as r_exc:
                bridge_log.warning("Mất kết nối cổng %s: %s. Đang chuyển sang chế độ dự phòng...", opened_port, r_exc)
            finally:
                now_ts = time.time()
                now_m_fin = time.monotonic()
                with _ingest_lock:
                    ing_fresh = (_ingest_last_mono > 0.0) and ((now_m_fin - _ingest_last_mono) < 12.0)
                with telemetry_lock:
                    wifi_fresh = (last_wifi_rx_ts > 0.0) and ((now_ts - last_wifi_rx_ts) < 3.5)
                    if not wifi_fresh and not ing_fresh:
                        last_usv_rx_mono = 0.0
                        latest_telemetry["online"] = False
                try:
                    opened_ser.close()
                except Exception:
                    pass
            time.sleep(1.0)
        else:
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
    risk_level = "AN TOÀN (Mức A)"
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
            risk_level = "Ô NHIỄM NẶNG (Mức D)"
            badge_color = "red"
        elif ph < 6.0:
            diagnostics.append(f"Độ pH dưới ngưỡng 6.0 ({ph:.2f}): Không đạt QCVN 08:2023 Mức A-C.")
            risk_level = "Ô NHIỄM NẶNG (Mức D)"
            badge_color = "red"
        elif ph < 6.5:
            diagnostics.append(f"Độ pH hơi thấp ({ph:.2f}): Thuộc dải Mức B/C (6.0-8.5), cần theo dõi xu hướng.")
            if risk_level == "AN TOÀN (Mức A)":
                risk_level = "CẢNH BÁO (Mức B)"
                badge_color = "amber"
        elif ph > 9.0:
            diagnostics.append(f"Độ pH rất cao ({ph:.2f}): Môi trường kiềm mạnh hoặc hiện tượng tảo nở hoa (Eutrophication).")
            risk_level = "Ô NHIỄM NẶNG (Mức D)"
            badge_color = "red"
        elif ph > 8.5:
            diagnostics.append(f"Độ pH vượt 8.5 ({ph:.2f}): Vượt ngưỡng QCVN 08:2023.")
            risk_level = "Ô NHIỄM NẶNG (Mức D)"
            badge_color = "red"

    if tds > 1200:
        diagnostics.append(f"TDS tham chiếu cao ({tds:.0f} ppm): Nguy cơ xâm nhập mặn hoặc nhiễm ion hòa tan.")
        risk_level = "Ô NHIỄM NẶNG (Mức D)"
        badge_color = "red"
    elif tds > 500:
        diagnostics.append(f"TDS tham chiếu khá cao ({tds:.0f} ppm): Khuyến nghị lọc khi cấp sinh hoạt.")
        if risk_level == "AN TOÀN (Mức A)":
            risk_level = "CẢNH BÁO (Mức B)"
            badge_color = "amber"

    if ntu > 150:
        diagnostics.append(f"Độ đục tham chiếu cao ({ntu:.0f} NTU): Phù sa lơ lửng cao.")
        risk_level = "Ô NHIỄM NẶNG (Mức D)"
        badge_color = "red"
    elif ntu > 50:
        diagnostics.append(f"Độ đục tham chiếu vừa phải ({ntu:.0f} NTU): Phù hợp tưới tiêu, cần lắng lọc cho sinh hoạt.")
        if risk_level == "AN TOÀN (Mức A)":
            risk_level = "CẢNH BÁO (Mức C)"
            badge_color = "amber"

    if do_val > 0.1 and do_val < 4.0:
        diagnostics.append(f"Oxy tham chiếu DO thấp ({do_val:.2f} mg/L): Dưới ngưỡng Mức C (4.0 mg/L) QCVN 08:2023.")
        risk_level = "Ô NHIỄM NẶNG (Mức D)"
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
        diagnostics.append(f"Mọi thông số (pH={ph:.2f}, TDS={tds:.0f}ppm, NTU={ntu:.0f}, DO_ref={do_val:.2f}mg/L, T={temp:.1f}°C) đều đạt QCVN 08:2023/BTNMT Mức A/B.")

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


def evaluate_emergency_conditions(tele: dict, prev_online: bool = False, prev_hwm: int = 0, cam_ai: dict = None) -> list:
    """Return list of active emergency reasons requiring immediate Discord dispatch."""
    t = tele or {}
    is_online = bool(t.get("online"))
    if prev_online and not is_online:
        return ["MẤT KẾT NỐI PHAO USV ĐỘT NGỘT (OFFLINE)"]
    if not is_online:
        return []

    hwm = safe_int(t.get("hwm"), 0)
    alr = safe_int(t.get("alr"), 0)
    bflags = safe_int(t.get("s3_bflags"), 0)
    leak = bool(bflags & 0x08)
    sar_on = bool((t.get("sar") or {}).get("active"))
    ct1 = safe_int(t.get("ct1"), 0)
    ph = safe_float(t.get("ph"), 0.0)
    do_v = safe_float(t.get("do"), 0.0)
    ntu = safe_float(t.get("ntu"), 0.0)
    bat = safe_float(t.get("bat"), 0.0)
    batpct = safe_int(t.get("batpct"), 0)
    roll = safe_float(t.get("roll"), 0.0)
    pitch = safe_float(t.get("pitch"), 0.0)

    reasons = []
    if leak:
        reasons.append("RÒ NƯỚC KHOANG IP67")
    if sar_on:
        reasons.append("KÍCH HOẠT SOS / CỨU NẠN")
    if (alr & 0x0F) != 0:
        reasons.append(f"CẢNH BÁO PHẦN CỨNG KHẨN (alr=0x{alr:02X})")
    if ct1 == 1:
        reasons.append("TỜI CHẠM BÙN ĐÁY (CT1=1)")
    if abs(roll) > 15.0 or abs(pitch) > 15.0:
        reasons.append(f"NGHIÊNG NGUY CƠ LẬT (Roll {roll:.1f}° / Pitch {pitch:.1f}°)")
    bat_cells_cfg = safe_int(t.get("cells"), 0)
    cells_calc = calc_battery_cell_count(bat, bat_cells_cfg) if bat > 0.1 else 0
    v_cell_disc = (bat / cells_calc) if cells_calc > 0 else 0.0
    if cells_calc > 0 and v_cell_disc < 3.45:
        reasons.append(f"PIN CẠN NGUY HIỂM ({bat:.2f}V / {v_cell_disc:.2f}V-cell / {batpct}%)")
    if ph > 0.1 and (ph < 5.5 or ph > 9.0):
        reasons.append(f"Ô NHIỄM pH CẤP TÍNH (pH={ph:.2f})")
    if 0.1 < do_v < 3.5:
        reasons.append(f"THIẾU OXY DO CẤP TÍNH (DO={do_v:.2f} mg/L)")
    if ntu > 100.0:
        reasons.append(f"ĐỘ ĐỤC VƯỢT NGƯỠNG KHẨN ({ntu:.0f} NTU)")
    dht_ok = bool(t.get("dht_ok"))
    air_hum = safe_float(t.get("air_hum"), 0.0)
    hull_cond = bool(t.get("hull_cond_warn"))
    if dht_ok and (hull_cond or air_hum >= 85.0):
        reasons.append(f"NGUY CƠ NGƯNG TỤ ẨM KHOANG IP67 (RH={air_hum:.0f}%)")
    if bool(t.get("rear_obs_stop")):
        reasons.append("CẢM BIẾN HC-SR04 #2 CHẶN LÙI KHẨN (<30cm)")
    vis = cam_ai if isinstance(cam_ai, dict) else (t.get("cam_ai") if isinstance(t.get("cam_ai"), dict) else {})
    if vis.get("ok"):
        oil_pct = safe_int(vis.get("oil_pct"), 0)
        algae_pct = safe_int(vis.get("algae_pct"), 0)
        debris_pct = safe_int(vis.get("debris_pct"), 0)
        if oil_pct >= 25:
            reasons.append(f"ESP32-CAM AI: VÁNG DẦU BỀ MẶT ({oil_pct}%)")
        elif algae_pct >= 35:
            reasons.append(f"ESP32-CAM AI: TẢO NỞ HOA ({algae_pct}%)")
        elif debris_pct >= 35:
            reasons.append(f"ESP32-CAM AI: RÁC BỀ MẶT ({debris_pct}%)")
        elif vis.get("anomaly"):
            reasons.append(f"ESP32-CAM AI BẤT THƯỜNG ({vis.get('label', 'ANOMALY')})")
    if prev_online and prev_hwm != 0 and (prev_hwm & ~hwm) != 0:
        dropped = [HW_NAMES[i] for i in range(len(HW_NAMES)) if (prev_hwm & (1 << i)) and not (hwm & (1 << i))]
        if dropped:
            reasons.append(f"MẤT CẢM BIẾN ĐỘT NGỘT: {', '.join(dropped)}")
    return reasons


def send_discord_webhook_py(
    tele: dict,
    mode: str = "tele",
    custom_msg: str = None,
    webhook_url: str = None,
    emergency_reasons: list = None,
):
    """Send a synchronized, rich 6-field ChemStation AI v5.0 embed to Discord Webhook."""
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
    watt = safe_float(t.get("watt"), round(bat * amp, 2) if (bat > 0 and amp > 0) else 0.0)
    solv = safe_float(t.get("solv"), 0.0)
    solw = safe_float(t.get("solw"), 0.0)
    bstv = safe_float(t.get("bstv"), 0.0)
    s3t = safe_float(t.get("s3t"), 0.0)
    gcst = safe_float(t.get("gcst"), 0.0)
    mtmp = safe_float(t.get("mtmp"), 0.0)
    s3_heap = safe_int(t.get("s3_heap"), 0)
    dep = safe_float(t.get("dep") if t.get("dep") is not None else t.get("depth_m"), 0.0)
    ct1 = safe_int(t.get("ct1"), 0)
    ct2 = safe_int(t.get("ct2"), 0)
    mot_l = safe_int(t.get("mot_l"), 0)
    mot_r = safe_int(t.get("mot_r"), 0)
    gear = safe_int(t.get("gear"), 1)
    is_auto = bool(t.get("auto"))
    df = safe_float(t.get("dist_f"), -1.0)
    dl = safe_float(t.get("dist_l"), -1.0)
    dr = safe_float(t.get("dist_r"), -1.0)
    wqi = safe_int(t.get("vn_wqi") if t.get("vn_wqi") is not None else t.get("wqi"), 0)
    qcvn = str(t.get("qcvn_label") or t.get("qcvn") or calc_qcvn08_grade(ph, do_v, ntu, tds))
    q_flag = str(t.get("quality_flag") or "--")
    strat_risk = str(t.get("strat_risk") or "CHUA_DO")
    strat_dt = t.get("strat_delta_t")
    strat_ddo = t.get("strat_delta_do")
    flood_lvl = str(t.get("flood_level") or "--")
    tier = str(t.get("link_tier") or t.get("link_mode") or "LORA_RF")
    port = str(t.get("port") or "--")
    ho_cnt = safe_int(t.get("ho_cnt"), 0)
    rssi = safe_int(t.get("rssi"), -110)
    snr = safe_float(t.get("snr"), 0.0)
    crc_ok = safe_int(t.get("crc_ok"), 0)
    crc_err = safe_int(t.get("crc_err"), 0)
    is_online = bool(t.get("online"))
    hwm = safe_int(t.get("hwm"), 0)
    ok_hw_list = [HW_NAMES[i] for i in range(len(HW_NAMES)) if (hwm & (1 << i))]
    missing_hw_list = [HW_NAMES[i] for i in range(len(HW_NAMES)) if not (hwm & (1 << i))]
    ok_hw = len(ok_hw_list)
    alr = safe_int(t.get("alr"), 0)
    adf = safe_int(t.get("adf"), 0)
    lat = safe_float(t.get("lat"), 0.0)
    lng = safe_float(t.get("lng"), 0.0)
    sats = safe_int(t.get("sats"), 0)
    hdg = safe_float(t.get("hdg"), 0.0)
    spd = safe_float(t.get("spd"), 0.0)
    homed = safe_float(t.get("homed"), 0.0)
    roll = safe_float(t.get("roll"), 0.0)
    pitch = safe_float(t.get("pitch"), 0.0)
    ph_mv = safe_int(t.get("ph_mv"), 0)
    tds_mv = safe_int(t.get("tds_mv"), 0)
    ntu_mv = safe_int(t.get("ntu_mv"), 0)
    acs_mv = safe_int(t.get("acs_mv"), 0)
    bat_mv = safe_int(t.get("bat_mv"), 0)
    bflags = safe_int(t.get("s3_bflags"), 0)
    leak = bool(bflags & 0x08)

    if mode == "test":
        title = custom_msg or "✅ [TEST ĐỒNG BỘ] KẾT NỐI DISCORD WEBHOOK TỪ CHEMSTATION PC/GCS THÀNH CÔNG!"
        color = 0x00E8C6
    elif mode == "alert":
        title = custom_msg or "🚨 [CẢNH BÁO KHẨN CẤP TỨC THÌ] USV PHÁT HIỆN SỰ CỐ / Ô NHIỄM!"
        color = 0xFF2E4C
    elif mode == "profile":
        title = custom_msg or "🔬 [HỒ SƠ ĐO 3 TẦNG] KẾT QUẢ QUAN TRẮC MẶT - GIỮA - ĐÁY"
        color = 0x38BDF8
    elif not is_online:
        title = custom_msg or f"⛔ [CHƯA KẾT NỐI PHAO] BÁO CÁO TRẠNG THÁI THỰC | GÓI #{seq}"
        color = 0xFF445C
    else:
        title = custom_msg or f"🌊 [CẬP NHẬT 1 PHÚT] USV CHEMSTATION • GÓI #{seq}"
        color = 0x2AEE92 if wqi >= 75 else (0xFFB224 if wqi >= 50 else 0xFF445C)

    prf = t.get("prf") or {}
    if not is_online:
        water_val = (
            "⛔ **CHƯA KẾT NỐI PHAO** — Chưa nhận được gói tin cảm biến thực\n"
            "• **pH**: `--` | **DO**: `--` | **TDS/EC**: `-- ppm / -- µS`\n"
            "• **NTU**: `--` | **Nhiệt**: `-- °C` | **VN-WQI**: `--` (`--`)\n"
            "• **Phân tầng**: `--` | **Ngập lụt**: `--`"
        )
        nav_val = (
            "• **GPS**: `CHƯA FIX GPS` (`0 SV`)\n"
            "• **Hướng / Tốc độ / Home**: `--°` | `-- km/h` | `-- m`\n"
            "• **IMU Roll/Pitch**: `--° / --°`\n"
            "• **Tời / CT1-CT2**: `-- m` (`--`)\n"
            "• **Động cơ L/R**: `--% / --%` (`Mode: OFFLINE`)"
        )
        power_val = (
            "• **Pin 3S**: `-- V (--%)` | **Dòng/Công suất**: `-- A / -- W`\n"
            "• **Solar / Boost**: `-- V / -- W` | `Boost -- V`\n"
            "• **Nhiệt S3 / GCS / Motor**: `-- / -- / -- °C`\n"
            "• **RAM S3**: `-- B` | **Khoang IP67**: `CHỜ TÍN HIỆU`"
        )
        rf_val = (
            "• **Tri-Link / Cổng**: `OFFLINE` (`--`) | **HO**: `#0`\n"
            "• **LoRa RF**: `-- dBm / SNR --` | **CRC OK/Err**: `0/0`\n"
            "• **LiDAR / 3x JSN**: `--`\n"
            "• **ADC Thô (mV)**: `pH:-- | TDS:-- | NTU:-- | ACS:-- | BAT:--`"
        )
        hw_val = (
            f"✅ **CÓ (0/{len(HW_NAMES)})**: `Không có`\n"
            f"❌ **KHÔNG ({len(HW_NAMES)}/{len(HW_NAMES)})**: `{', '.join(HW_NAMES)}`"
        )
        alert_val = (
            "⛔ **TRẠNG THÁI**: Chưa nhận được gói tin thực từ Phao USV / Trạm Bờ.\n"
            "• **Chu kỳ cập nhật**: `Mỗi 60s (1 phút)` khi có phao online • **Khẩn cấp**: `Báo tức thì 0s`"
        )
    else:
        if mode == "profile" and any((prf.get(k) or {}).get("v") for k in ("s", "m", "b")):
            s, m, b = prf.get("s") or {}, prf.get("m") or {}, prf.get("b") or {}
            water_val = (
                f"• **Mặt (0.3m)**: pH `{safe_float(s.get('ph')):0.2f}` | TDS `{safe_float(s.get('tds')):0.0f}` | T `{safe_float(s.get('t')):0.1f}°C` | DO `{safe_float(s.get('do')):0.2f}`\n"
                f"• **Giữa (1.0m)**: pH `{safe_float(m.get('ph')):0.2f}` | TDS `{safe_float(m.get('tds')):0.0f}` | T `{safe_float(m.get('t')):0.1f}°C` | DO `{safe_float(m.get('do')):0.2f}`\n"
                f"• **Đáy (1.8m)**: pH `{safe_float(b.get('ph')):0.2f}` | TDS `{safe_float(b.get('tds')):0.0f}` | T `{safe_float(b.get('t')):0.1f}°C` | DO `{safe_float(b.get('do')):0.2f}`"
            )
        else:
            do_str = f"`{do_v:.2f} mg/L`" if do_v > 0 else "`-- (Chưa cắm)`"
            dt_txt = f"{safe_float(strat_dt):.1f}°C" if strat_dt is not None else "--"
            ddo_txt = f"{safe_float(strat_ddo):.2f}" if strat_ddo is not None else "--"
            water_val = (
                f"• **pH**: `{ph:.2f}` | **DO**: {do_str} | **Chất lượng mẫu**: `{q_flag}`\n"
                f"• **TDS**: `{tds:.0f} ppm` (`EC {ec:.0f} µS/cm`) | **NTU**: `{ntu:.1f}`\n"
                f"• **Nhiệt nước**: `{temp:.1f}°C` | **VN-WQI**: `{wqi}/100` (`{qcvn}`)\n"
                f"• **Phân tầng**: `{strat_risk}` (`ΔT {dt_txt} / ΔDO {ddo_txt}`) | **Ngập lụt**: `{flood_lvl}`"
            )
        has_gps = abs(lat) >= 0.001 or abs(lng) >= 0.001
        gps_str = f"`{lat:.5f}, {lng:.5f}` (`{sats} SV`)" if has_gps else "`CHƯA FIX GPS` (`0 SV`)"
        home_str = f"`{homed:.1f} m`" if has_gps else "`-- m`"
        nav_val = (
            f"• **GPS**: {gps_str}\n"
            f"• **Hướng / Tốc độ / Home**: `{hdg:.0f}°` | `{spd:.1f} km/h` | {home_str}\n"
            f"• **IMU Roll / Pitch**: `{roll:+.1f}° / {pitch:+.1f}°`\n"
            f"• **Tời**: `{dep:.2f} m` (`CT1={ct1} CT2={ct2}`)\n"
            f"• **Động cơ L/R**: `{mot_l}% / {mot_r}%` (`Gear {gear} | {'AUTO' if is_auto else 'TAY'}`)"
        )
        ip67_str = "🚨 RÒ NƯỚC!" if leak else ("⚠️ ẨM CAO!" if bool(t.get("hull_cond_warn")) else "🛡️ KHÔ RÁO OK")
        dht_txt = (
            f"{safe_float(t.get('air_temp')):.1f}°C / {safe_float(t.get('air_hum')):.0f}% (DP {safe_float(t.get('dew_point')):.1f}°C)"
            if t.get("dht_ok")
            else "Chưa cắm"
        )
        power_val = (
            f"• **Pin 3S**: `{bat:.2f}V ({batpct}%)` | **Tải**: `{amp:.2f}A / {watt:.1f}W`\n"
            f"• **Solar / Boost**: `{solv:.1f}V / {solw:.1f}W` | `Boost {bstv:.1f}V`\n"
            f"• **Nhiệt S3 / GCS / Motor**: `{s3t:.1f} / {gcst:.1f} / {mtmp:.1f}°C`\n"
            f"• **DHT11 Khoang**: `{dht_txt}` | **IP67**: `{ip67_str}`"
        )
        sr04_txt = f" | SR04:{safe_float(t.get('hcsr04_cm')):.0f}cm" if t.get("hcsr04_ok") else ""
        ldr_hz_txt = f" ({safe_float(t.get('lidar_hz')):.1f}Hz)" if safe_float(t.get("lidar_hz")) > 0 else ""
        dist_txt = f"F:{df:.0f} L:{dl:.0f} R:{dr:.0f}{sr04_txt} cm{ldr_hz_txt}" if (max(df, dl, dr) > 0 or t.get("hcsr04_ok")) else "--"
        ads_tag = "ADS1115 16b" if (bflags & 0x80) else "ADC 12b"
        rf_val = (
            f"• **Tri-Link / Cổng**: `{tier}` (`{port}`) | **HO**: `#{ho_cnt}`\n"
            f"• **LoRa RF**: `{rssi} dBm / SNR {snr:.1f}` | **CRC OK/Err**: `{crc_ok}/{crc_err}`\n"
            f"• **LiDAR / JSN / HC-SR04**: `{dist_txt}`\n"
            f"• **{ads_tag} (mV)**: `pH:{ph_mv} TDS:{tds_mv} NTU:{ntu_mv} ACS:{acs_mv} BAT:{bat_mv}`"
        )
        ok_preview = ", ".join(ok_hw_list) if ok_hw_list else "Không có"
        miss_preview = ", ".join(missing_hw_list) if missing_hw_list else f"Đủ {len(HW_NAMES)}/{len(HW_NAMES)}"
        hw_val = (
            f"✅ **CÓ ({ok_hw}/{len(HW_NAMES)})**: `{ok_preview}`\n"
            f"❌ **KHÔNG ({len(missing_hw_list)}/{len(HW_NAMES)})**: `{miss_preview}`"
        )

        reasons = list(emergency_reasons) if emergency_reasons else evaluate_emergency_conditions(t)
        if not reasons:
            if missing_hw_list:
                reasons.append(f"Thiếu/chưa cắm {len(missing_hw_list)} linh kiện")
            if alr != 0:
                reasons.append(f"Hardware Flag `0x{alr:02X}`")
        if reasons:
            alert_line = f"⚠️ **CẢNH BÁO**: {' • '.join(reasons)}"
        else:
            alert_line = "✅ **TRẠNG THÁI**: Toàn bộ chỉ số & phần cứng trong ngưỡng an toàn."
        cam_ai_t = t.get("cam_ai") if isinstance(t.get("cam_ai"), dict) else {}
        cam_line = ""
        if cam_ai_t.get("ok"):
            cam_line = (
                f"\n• **Edge Vision AI**: `{cam_ai_t.get('label', 'NUOC SACH')}` "
                f"(Tảo {safe_int(cam_ai_t.get('algae_pct'), 0)}% | Bùn {safe_int(cam_ai_t.get('mud_pct'), 0)}% | "
                f"Dầu {safe_int(cam_ai_t.get('oil_pct'), 0)}% | Rác {safe_int(cam_ai_t.get('debris_pct'), 0)}%)"
            )
        alert_val = (
            f"{alert_line}{cam_line}\n"
            f"• **Chu kỳ cập nhật**: `Mỗi 60s (1 phút)` | **Khẩn cấp**: `Báo tức thì 0s`"
        )

    payload = {
        "username": "USV ChemStation AI v5.0",
        "embeds": [{
            "title": str(title)[:250],
            "color": color,
            "fields": [
                {"name": "🧪 CHẤT LƯỢNG NƯỚC & PHÂN TÍCH", "value": water_val[:1000], "inline": False},
                {"name": "🧭 ĐỊNH VỊ GPS, IMU & TỜI / ĐỘNG CƠ", "value": nav_val[:1000], "inline": True},
                {"name": "⚡ NĂNG LƯỢNG, NHIỆT MCU & AN TOÀN IP67", "value": power_val[:1000], "inline": True},
                {"name": "📡 TRI-LINK RF, KHOẢNG CÁCH & ADC THÔ (mV)", "value": rf_val[:1000], "inline": False},
                {"name": "🔍 KIỂM TRA THẬT 14 LINH KIỆN (CÓ / KHÔNG)", "value": hw_val[:1000], "inline": False},
                {"name": "🚨 CẢNH BÁO & CHẾ ĐỘ CẬP NHẬT (1 PHÚT / KHẨN CẤP TỨC THÌ)", "value": alert_val[:1000], "inline": False},
            ],
            "footer": {"text": f"ChemStation AI {FW_VERSION} • Đồng bộ PC ↔ GCS ↔ Phao ↔ Cloud"},
            "timestamp": dt.datetime.now(dt.timezone.utc).isoformat(),
        }],
    }
    if mode == "alert":
        payload["content"] = "🚨 **CẢNH BÁO KHẨN CẤP TỨC THÌ TỪ USV CHEMSTATION!**"

    attach_jpg = b""
    if mode == "alert":
        with _cam_upload_lock:
            c_ts = float(_cam_latest_meta.get("ts_mono", 0.0) or 0.0)
            c_ai = dict(_cam_latest_meta.get("ai") or {})
            c_jpg = _cam_latest_jpeg
        tele_cam = t.get("cam_ai") if isinstance(t.get("cam_ai"), dict) else {}
        is_cam_anom = bool(c_ai.get("anomaly") or tele_cam.get("anomaly"))
        if is_cam_anom and c_jpg and c_ts > 0.0 and (time.monotonic() - c_ts) <= 30.0:
            attach_jpg = c_jpg
            payload["embeds"][0]["image"] = {"url": "attachment://cam_anomaly.jpg"}

    try:
        json_bytes = json.dumps(_sanitize_json_val(payload), allow_nan=False).encode("utf-8")
        if attach_jpg:
            boundary = f"----ChemStationAI{secrets.token_hex(8)}"
            body_bytes = b"".join([
                f"--{boundary}\r\nContent-Disposition: form-data; name=\"payload_json\"\r\nContent-Type: application/json\r\n\r\n".encode("utf-8"),
                json_bytes,
                f"\r\n--{boundary}\r\nContent-Disposition: form-data; name=\"files[0]\"; filename=\"cam_anomaly.jpg\"\r\nContent-Type: image/jpeg\r\n\r\n".encode("utf-8"),
                attach_jpg,
                f"\r\n--{boundary}--\r\n".encode("utf-8"),
            ])
            req_ctype = f"multipart/form-data; boundary={boundary}"
        else:
            body_bytes = json_bytes
            req_ctype = "application/json"

        req = urllib.request.Request(
            url,
            data=body_bytes,
            headers={"Content-Type": req_ctype, "User-Agent": f"ChemStation-Py/{FW_VERSION}"},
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
    """Background worker sending periodic 60s reports and instant 0s emergency alerts to Discord."""
    last_tele_ts = 0.0
    last_alert_ts = 0.0
    last_crit_sig = ()
    prev_online = False
    prev_hwm = 0
    while True:
        time.sleep(1.0)
        try:
            cfg = load_gcs_config()
            url = (cfg.get("discord") or "").strip()
            if not is_valid_discord_webhook(url):
                continue
            snap = build_synced_telemetry_snapshot()
            if snap.get("is_demo") or showcase_sim.is_active():
                continue
            with _cam_upload_lock:
                cam_ai_snap = dict(_cam_latest_meta.get("ai") or {})
            if cam_ai_snap.get("ok") and not (isinstance(snap.get("cam_ai"), dict) and snap["cam_ai"].get("ok")):
                snap["cam_ai"] = cam_ai_snap
            with telemetry_lock:
                hist_rows = list(history_cache)[-30:]
            advisory = wai.build_explainable_advisory(snap, hist_rows, profile=snap.get("prf"), cam_ai=cam_ai_snap)
            now_m = time.monotonic()
            reasons = evaluate_emergency_conditions(snap, prev_online=prev_online, prev_hwm=prev_hwm, cam_ai=cam_ai_snap)
            for adv_a in advisory.get("alerts") or []:
                if adv_a.get("level") == "CRITICAL" and adv_a.get("code") in ("SURFACE_OIL_SLICK", "ALGAE_BLOOM_CORRELATED"):
                    title_s = str(adv_a.get("title") or "")
                    if title_s and title_s not in reasons:
                        reasons.append(title_s)
            if reasons:
                crit_sig = tuple(sorted(reasons))
                if crit_sig != last_crit_sig or (now_m - last_alert_ts >= 20.0):
                    last_alert_ts = now_m
                    last_crit_sig = crit_sig
                    send_discord_webhook_py(snap, mode="alert", webhook_url=url, emergency_reasons=reasons)
            else:
                last_crit_sig = ()
                if last_tele_ts == 0.0 or (now_m - last_tele_ts >= 60.0):
                    last_tele_ts = now_m
                    send_discord_webhook_py(snap, mode="tele", webhook_url=url)
            prev_online = bool(snap.get("online"))
            prev_hwm = safe_int(snap.get("hwm"), 0)
        except Exception as exc:
            bridge_log.debug("Discord reporter loop error: %s", exc)


def db_retention_worker():
    """Prune old SQLite telemetry rows every 6h (GCS_DB_RETENTION_DAYS, 0 = disabled)."""
    try:
        days = int(os.environ.get("GCS_DB_RETENTION_DAYS", "30") or 30)
    except Exception:
        days = 30
    if days <= 0:
        return
    while True:
        try:
            res = cloud_db.prune_old_records(retention_days=days)
            if res.get("deleted"):
                bridge_log.info(
                    "DB retention: deleted=%s remaining=%s retention_days=%s",
                    res.get("deleted"), res.get("remaining"), res.get("retention_days"),
                )
        except Exception as exc:
            bridge_log.debug("DB retention loop error: %s", exc)
        time.sleep(6 * 3600)


def node_offline_watchdog_thread():
    """Alert Discord once when a node drops offline longer than GCS_OFFLINE_ALERT_MIN minutes."""
    try:
        threshold_min = max(1, int(os.environ.get("GCS_OFFLINE_ALERT_MIN", "15") or 15))
    except Exception:
        threshold_min = 15
    threshold_s = threshold_min * 60
    ever_online = set()
    offline_alerted = {}
    time.sleep(45)
    while True:
        try:
            url = (load_gcs_config().get("discord") or "").strip()
            nodes = build_nodes_snapshot()
            for key, label in (("esp32_s3", "Phao ESP32-S3"), ("esp32_gcs", "Tram bo ESP32 GCS")):
                node = nodes.get(key) or {}
                online = bool(node.get("online"))
                age = node.get("age_s")
                if online:
                    ever_online.add(key)
                    if offline_alerted.get(key):
                        offline_alerted[key] = False
                        if is_valid_discord_webhook(url):
                            try:
                                snap = build_synced_telemetry_snapshot()
                                send_discord_webhook_py(
                                    snap, mode="alert", webhook_url=url,
                                    emergency_reasons=[f"{label} DA KET NOI LAI (RECOVERED)"],
                                )
                            except Exception:
                                pass
                elif key in ever_online and not offline_alerted.get(key):
                    if age is None or float(age) >= threshold_s:
                        offline_alerted[key] = True
                        if is_valid_discord_webhook(url):
                            try:
                                snap = build_synced_telemetry_snapshot()
                                reason = f"MAT KET NOI {label} > {threshold_min} phut"
                                if age is not None:
                                    reason += f" (lan cuoi {round(float(age) / 60.0, 1)} phut truoc)"
                                send_discord_webhook_py(
                                    snap, mode="alert", webhook_url=url, emergency_reasons=[reason]
                                )
                            except Exception:
                                pass
        except Exception as exc:
            bridge_log.debug("Offline watchdog loop error: %s", exc)
        time.sleep(30)


_thermal_cache_lock = threading.Lock()
_thermal_cache_mono = 0.0
_thermal_cache_data = None


def _compute_thermal_snapshot() -> dict:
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
    wifi_cfg = load_buoy_wifi_config()
    buoy_ip = str(wifi_cfg.get("buoy_ip") or "").strip()
    if wifi_cfg.get("enabled") and buoy_ip and snap.get("wifi_buoy_online"):
        try:
            buoy_therm_url = f"http://{buoy_ip}/api/thermal"
            req = urllib.request.Request(buoy_therm_url, headers={"User-Agent": "USV-Thermal-Bridge/1.0"})
            with urllib.request.urlopen(req, timeout=1.2) as resp:
                if resp.status == 200:
                    payload = json.loads(resp.read(65536).decode("utf-8", errors="replace"))
                    if isinstance(payload, dict) and payload.get("has_thermal"):
                        return {
                            "ok": True,
                            "source": "usv_buoy_wifi",
                            "sensor": payload.get("sensor", "MLX90614"),
                            "min_c": payload.get("min_c"),
                            "max_c": payload.get("max_c"),
                            "avg_c": payload.get("avg_c"),
                            "obj_c": payload.get("obj_c", payload.get("max_c")),
                            "amb_c": payload.get("amb_c", payload.get("min_c")),
                            "delta_water_c": payload.get("delta_water_c"),
                            "fov_deg": payload.get("fov_deg"),
                            "hotspot_pct": payload.get("hotspot_pct"),
                            "grid": payload.get("grid") if isinstance(payload.get("grid"), list) else [],
                        }
        except Exception:
            pass
    if snap.get("has_thermal"):
        obj_c = snap.get("thermal_obj_c") if snap.get("thermal_obj_c") is not None else snap.get("thermal_max_c")
        dt_c = snap.get("thermal_dt_c") if snap.get("thermal_dt_c") is not None else snap.get("thermal_delta_water_c")
        return {
            "ok": True,
            "source": "telemetry_proxy",
            "sensor": snap.get("thermal_sensor", "THERMAL"),
            "min_c": snap.get("thermal_amb_c"),
            "max_c": snap.get("thermal_max_c"),
            "avg_c": obj_c,
            "obj_c": obj_c,
            "amb_c": snap.get("thermal_amb_c"),
            "delta_water_c": dt_c,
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


def fetch_thermal_snapshot() -> dict:
    """Return 1.5s TTL cached thermal array snapshot from ESP32-CAM or buoy telemetry."""
    global _thermal_cache_mono, _thermal_cache_data
    now_m = time.monotonic()
    with _thermal_cache_lock:
        if _thermal_cache_data is not None and (now_m - _thermal_cache_mono) < 1.5:
            return dict(_thermal_cache_data)
    data = _compute_thermal_snapshot()
    with _thermal_cache_lock:
        _thermal_cache_mono = time.monotonic()
        _thermal_cache_data = data
        return dict(data)


_lidar_cache_lock = threading.Lock()
_lidar_fetch_lock = threading.Lock()
_lidar_pwm_inflight_lock = threading.Lock()
_lidar_cache_mono = 0.0
_lidar_cache_data = None

_buoy_diag_cache_lock = threading.Lock()
_buoy_diag_fetch_lock = threading.Lock()
_buoy_diag_cache_mono = 0.0
_buoy_diag_cache_data = {}

_cam_upload_lock = threading.Lock()
_cam_disk_lock = threading.Lock()
_cam_latest_jpeg = b""
_cam_latest_meta = {
    "ts_mono": 0.0,
    "frames_rx": 0,
    "size_bytes": 0,
    "source_ip": "",
    "last_ai_save_mono": 0.0,
    "ai": {
        "ok": False,
        "class_id": 0,
        "label": "CHUA_CO",
        "algae_pct": 0,
        "mud_pct": 0,
        "oil_pct": 0,
        "debris_pct": 0,
        "bright_pct": 0,
        "person_pct": 0,
        "person_detected": False,
        "person_box": [0, 0, 0, 0],
        "infer_ms": 0,
        "model_ver": "",
        "anomaly": False,
        "snapshots_saved": 0,
    },
}
_ingest_lock = threading.Lock()
_ingest_rx_count = 0
_ingest_last_mono = 0.0
_ingest_last_alert_mono = 0.0
_server_start_mono = time.monotonic()

_ai_train_lock = threading.Lock()
_ai_train_state = {
    "running": False,
    "pid": 0,
    "started_at": None,
    "finished_at": None,
    "returncode": None,
    "mode": "",
    "epochs": 0,
    "log_tail": [],
    "last_err": "",
}


def _get_ai_dataset_counts() -> dict:
    """Count labeled JPEG/PNG samples in dataset/person and dataset/background."""
    ds_root = os.path.join(BASE_DIR, "dataset")
    out = {"person": 0, "background": 0, "total": 0, "dir": ds_root}
    exts = (".jpg", ".jpeg", ".png")
    for cls_name in ("person", "background"):
        cls_dir = os.path.join(ds_root, cls_name)
        if os.path.isdir(cls_dir):
            try:
                cnt = sum(1 for fn in os.listdir(cls_dir) if fn.lower().endswith(exts))
            except OSError:
                cnt = 0
            out[cls_name] = cnt
    out["total"] = out["person"] + out["background"]
    return out


def _load_person_tinyml_report() -> dict:
    """Load models/person_tinyml_report.json safely if available."""
    rep_path = os.path.join(BASE_DIR, "models", "person_tinyml_report.json")
    if not os.path.exists(rep_path):
        return {"ok": False, "err": "Chua co bao cao huan luyen person_tinyml_report.json"}
    try:
        with open(rep_path, "r", encoding="utf-8") as rfh:
            data = json.load(rfh)
        if isinstance(data, dict):
            return data
    except Exception as exc:
        return {"ok": False, "err": f"Loi doc report: {exc}"}
    return {"ok": False, "err": "Invalid report"}


def _save_dataset_jpeg(label_name: str, raw_img: bytes) -> dict:
    """Atomically store a validated JPEG sample into dataset/<label_name>/."""
    cls_dir = os.path.join(BASE_DIR, "dataset", label_name)
    os.makedirs(cls_dir, exist_ok=True)
    fname = f"{label_name}_{int(time.time() * 1000)}_{secrets.token_hex(3)}.jpg"
    dst = os.path.join(cls_dir, fname)
    tmp_path = None
    try:
        with tempfile.NamedTemporaryFile(dir=cls_dir, prefix=".lbl_", suffix=".tmp", delete=False) as tfh:
            tmp_path = tfh.name
            tfh.write(raw_img)
            tfh.flush()
        os.replace(tmp_path, dst)
    except OSError:
        if tmp_path and os.path.exists(tmp_path):
            try:
                os.remove(tmp_path)
            except OSError:
                pass
        raise
    return {"filename": fname, "size": len(raw_img), "counts": _get_ai_dataset_counts()}


def _start_ai_train_job(mode: str, epochs: int, synth_count: int) -> tuple[bool, str]:
    """Launch TinyPersonNet training script asynchronously with allowlisted CLI args."""
    script_path = os.path.join(BASE_DIR, "tools", "train_person_tinyml.py")
    if not os.path.exists(script_path):
        return False, "Khong tim thay tools/train_person_tinyml.py"

    cli_args = [
        sys.executable,
        script_path,
        "--epochs", str(int(epochs)),
        "--out-header", os.path.join(BASE_DIR, "src", "esp32_cam", "person_model_weights.h"),
        "--out-report", os.path.join(BASE_DIR, "models", "person_tinyml_report.json"),
    ]
    if mode == "synthetic":
        cli_args.extend(["--bootstrap-synthetic", "--synth-count", str(int(synth_count))])
    elif mode == "real":
        cli_args.extend(["--data-dir", os.path.join(BASE_DIR, "dataset")])
    elif mode == "mixed":
        cli_args.extend(["--data-dir", os.path.join(BASE_DIR, "dataset"), "--mix-synth", str(int(synth_count))])
    else:
        return False, "Che do huan luyen khong hop le"

    with _ai_train_lock:
        if _ai_train_state["running"]:
            return False, "Dang co tien trinh huan luyen AI chay nen"
        _ai_train_state["running"] = True
        _ai_train_state["pid"] = 0
        _ai_train_state["started_at"] = dt.datetime.now(dt.timezone.utc).isoformat()
        _ai_train_state["finished_at"] = None
        _ai_train_state["returncode"] = None
        _ai_train_state["mode"] = mode
        _ai_train_state["epochs"] = int(epochs)
        _ai_train_state["log_tail"] = [f"[START] mode={mode} epochs={epochs} synth={synth_count}"]
        _ai_train_state["last_err"] = ""

    def _worker():
        proc = None
        try:
            proc = subprocess.Popen(
                cli_args,
                cwd=BASE_DIR,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                encoding="utf-8",
                errors="replace",
                shell=False,
            )
            with _ai_train_lock:
                _ai_train_state["pid"] = int(proc.pid or 0)
            if proc.stdout is not None:
                for raw_line in proc.stdout:
                    line = raw_line.rstrip("\r\n")
                    if not line:
                        continue
                    with _ai_train_lock:
                        tail = list(_ai_train_state["log_tail"])
                        tail.append(line[-240:])
                        _ai_train_state["log_tail"] = tail[-60:]
            rc = proc.wait(timeout=300)
            with _ai_train_lock:
                _ai_train_state["returncode"] = int(rc)
                _ai_train_state["finished_at"] = dt.datetime.now(dt.timezone.utc).isoformat()
                _ai_train_state["running"] = False
                if rc != 0:
                    _ai_train_state["last_err"] = f"Trainer exited with code {rc}"
        except Exception as exc:
            if proc is not None and proc.poll() is None:
                try:
                    proc.kill()
                except Exception:
                    pass
            with _ai_train_lock:
                _ai_train_state["returncode"] = -1
                _ai_train_state["finished_at"] = dt.datetime.now(dt.timezone.utc).isoformat()
                _ai_train_state["running"] = False
                _ai_train_state["last_err"] = str(exc)

    threading.Thread(target=_worker, name="tinyml-trainer", daemon=True).start()
    return True, "started"


def _fetch_buoy_diag_snapshot(max_age_s: float = 1.0) -> dict:
    """Fetch /api/diag from ESP32-S3 Wi-Fi server with singleflight guard and short cache."""
    global _buoy_diag_cache_mono, _buoy_diag_cache_data
    now = time.monotonic()
    with _buoy_diag_cache_lock:
        if _buoy_diag_cache_mono > 0.0 and (now - _buoy_diag_cache_mono) < max_age_s:
            return dict(_buoy_diag_cache_data)

    with _buoy_diag_fetch_lock:
        now = time.monotonic()
        with _buoy_diag_cache_lock:
            if _buoy_diag_cache_mono > 0.0 and (now - _buoy_diag_cache_mono) < max_age_s:
                return dict(_buoy_diag_cache_data)

        w_cfg = load_buoy_wifi_config()
        buoy_ip = (w_cfg.get("buoy_ip") or "").strip()
        if not (w_cfg.get("enabled") and buoy_ip):
            with _buoy_diag_cache_lock:
                _buoy_diag_cache_mono = time.monotonic()
                _buoy_diag_cache_data = {}
            return {}

        data = {}
        try:
            if _is_valid_buoy_host(buoy_ip):
                req = urllib.request.Request(f"http://{buoy_ip}/api/diag", headers={"User-Agent": "USV-Diag-Bridge/1.0"})
                with _buoy_opener.open(req, timeout=0.45) as resp:
                    if resp.status == 200:
                        parsed = json.loads(resp.read(32768).decode("utf-8", errors="replace"))
                        if isinstance(parsed, dict) and parsed.get("ok"):
                            data = parsed
        except Exception:
            data = {}

        with _buoy_diag_cache_lock:
            _buoy_diag_cache_mono = time.monotonic()
            _buoy_diag_cache_data = data
            return dict(data)


def _compute_lidar_sectors(pts: list) -> dict:
    sectors = {str(s * 45): 0 for s in range(8)}
    for item in pts:
        if not isinstance(item, (list, tuple)) or len(item) < 2:
            continue
        ang = float(item[0])
        mm = int(item[1])
        if mm <= 0:
            continue
        for s in range(8):
            target = s * 45.0
            d_ang = abs(ang - target)
            if d_ang > 180.0:
                d_ang = 360.0 - d_ang
            if d_ang <= 12.0:
                key = str(s * 45)
                if sectors[key] == 0 or mm < sectors[key]:
                    sectors[key] = mm
                break
    return sectors


def _get_live_usv_pose_water() -> dict:
    with telemetry_lock:
        rx_mono = last_usv_rx_mono
        t = copy.deepcopy(latest_telemetry)
    has_buoy = bool(rx_mono > 0 and (time.monotonic() - rx_mono) <= 10.0)
    bdiag = _fetch_buoy_diag_snapshot(max_age_s=1.0) if has_buoy else {}
    sonar_ok = bool(has_buoy and (bdiag.get("sonar_ok", False) or t.get("sonar_ok", False)))
    sonar_f_cm = safe_float(bdiag.get("sonar_f_cm") if bdiag.get("sonar_ok") else t.get("sonar_f_cm"), -1.0) if sonar_ok else -1.0
    hcsr04_ok = bool(has_buoy and (bdiag.get("hcsr04_ok", False) or t.get("hcsr04_ok", False)))
    hcsr04_cm = safe_float(bdiag.get("hcsr04_cm") if bdiag.get("hcsr04_ok") else t.get("hcsr04_cm"), -1.0) if hcsr04_ok else -1.0
    dht_ok = bool(has_buoy and (bdiag.get("dht_ok", False) or t.get("dht_ok", False)))
    ads_active = bool(has_buoy and (bool(int(t.get("s3_bflags", 0) or 0) & 0x80) or bool(bdiag.get("ads1115", 0))))
    dist_src = str(bdiag.get("dist_src") or "NONE") if has_buoy else "NONE"
    return {
        "has_buoy": has_buoy,
        "lat": safe_float(t.get("lat"), 0.0) if has_buoy else 0.0,
        "lng": safe_float(t.get("lng"), 0.0) if has_buoy else 0.0,
        "gps_fix": bool(t.get("gps_fix", False)) if has_buoy else False,
        "hdg": safe_float(t.get("hdg"), 0.0) if has_buoy else 0.0,
        "roll": safe_float(t.get("roll"), 0.0) if has_buoy else 0.0,
        "pitch": safe_float(t.get("pitch"), 0.0) if has_buoy else 0.0,
        "ph": safe_float(t.get("ph"), 0.0) if has_buoy else 0.0,
        "tds": safe_float(t.get("tds"), 0.0) if has_buoy else 0.0,
        "do_val": safe_float(t.get("do"), 0.0) if has_buoy else 0.0,
        "temp": safe_float(t.get("temp"), 0.0) if has_buoy else 0.0,
        "ntu": safe_float(t.get("ntu"), 0.0) if has_buoy else 0.0,
        "depth": safe_float(t.get("dep"), 0.0) if has_buoy else 0.0,
        "bat": safe_float(t.get("bat"), 0.0) if has_buoy else 0.0,
        "dist_f": safe_float(t.get("dist_f"), -1.0) if has_buoy else -1.0,
        "dist_l": safe_float(t.get("dist_l"), -1.0) if has_buoy else -1.0,
        "dist_r": safe_float(t.get("dist_r"), -1.0) if has_buoy else -1.0,
        "sonar_ok": sonar_ok,
        "sonar_f_cm": sonar_f_cm,
        "hcsr04_ok": hcsr04_ok,
        "hcsr04_cm": hcsr04_cm,
        "dht_ok": dht_ok,
        "air_temp": safe_float(bdiag.get("air_temp") if bdiag.get("dht_ok") else t.get("air_temp"), 0.0) if dht_ok else 0.0,
        "air_hum": safe_float(bdiag.get("air_hum") if bdiag.get("dht_ok") else t.get("air_hum"), 0.0) if dht_ok else 0.0,
        "sound_spd_ms": safe_float(
            bdiag.get("sound_spd_ms") if bdiag.get("sound_spd_ms") is not None else t.get("sound_spd_ms"),
            None,
        ),
        "ads1115": ads_active,
        "dist_src": dist_src,
    }


def _fetch_live_lidar_scan() -> dict:
    """Poll ESP32-S3 Wi-Fi (/api/lidar) or local Mega 2560 bench bridge (127.0.0.1:8765) with singleflight & 45 ms cache."""
    global _lidar_cache_mono, _lidar_cache_data
    now = time.monotonic()
    with _lidar_cache_lock:
        if _lidar_cache_data is not None:
            ttl = 1.0 if _lidar_cache_data.get("source") == "none" else 0.045
            if (now - _lidar_cache_mono) < ttl:
                return _lidar_cache_data

    with _lidar_fetch_lock:
        now = time.monotonic()
        with _lidar_cache_lock:
            if _lidar_cache_data is not None:
                ttl = 1.0 if _lidar_cache_data.get("source") == "none" else 0.045
                if (now - _lidar_cache_mono) < ttl:
                    return _lidar_cache_data

        source = "none"
        raw_obj = None

        w_cfg = load_buoy_wifi_config()
        buoy_ip = (w_cfg.get("buoy_ip") or "").strip()
        if w_cfg.get("enabled") and buoy_ip and _is_valid_buoy_host(buoy_ip):
            try:
                req = urllib.request.Request(f"http://{buoy_ip}/api/lidar", headers={"User-Agent": "USV-Lidar-Bridge/1.0"})
                with _buoy_opener.open(req, timeout=0.30) as resp:
                    if resp.status == 200:
                        data = json.loads(resp.read(65536).decode("utf-8", errors="replace"))
                        if isinstance(data, dict) and data.get("has_lidar"):
                            raw_obj = data
                            source = f"ESP32-S3 ({buoy_ip})"
            except Exception:
                pass

        if raw_obj is None:
            try:
                req = urllib.request.Request("http://127.0.0.1:8765/api/scan", headers={"User-Agent": "USV-Lidar-Bridge/1.0"})
                with urllib.request.urlopen(req, timeout=0.35) as resp:
                    if resp.status == 200:
                        data = json.loads(resp.read(131072).decode("utf-8", errors="replace"))
                        if isinstance(data, dict):
                            raw_obj = data
                            st_port = (data.get("status") or {}).get("port") or "COM15"
                            source = f"Mega Bench ({st_port})"
            except Exception:
                pass

        usv_info = _get_live_usv_pose_water()

        if raw_obj is not None and "status" in raw_obj:
            status = dict(raw_obj.get("status") or {})
            status["source"] = source
            pts = raw_obj.get("points") or []
            sectors = raw_obj.get("sectors") or _compute_lidar_sectors(pts)
            res = {"ok": True, "source": source, "status": status, "sectors": sectors, "points": pts, "usv": usv_info}
        elif raw_obj is not None and "pts" in raw_obj:
            pts = raw_obj.get("pts") or []
            ok_p = safe_int(raw_obj.get("pkts_ok"), 0)
            bad_p = safe_int(raw_obj.get("pkts_bad"), 0)
            tot_p = ok_p + bad_p
            cs_pct = round(100.0 * ok_p / tot_p, 1) if tot_p > 0 else 0.0
            hz = safe_float(raw_obj.get("hz"), 0.0)
            res = {
                "ok": True,
                "source": source,
                "status": {
                    "connected": bool(raw_obj.get("has_lidar", False)),
                    "source": source,
                    "port": buoy_ip,
                    "baud": 115200,
                    "pwm": safe_int(raw_obj.get("pwm"), 180),
                    "error": "" if raw_obj.get("has_lidar") else "Chưa nhận gói YDS2MD trên ESP32-S3",
                    "point_count": len(pts),
                    "min_mm": safe_int(raw_obj.get("min_mm"), 0),
                    "min_deg": safe_float(raw_obj.get("min_deg"), 0.0),
                    "pkts_ok": ok_p,
                    "pkts_bad": bad_p,
                    "cs_pct": cs_pct,
                    "pts_s": int(round(len(pts) * hz)) if hz > 0 else len(pts),
                    "scan_hz": hz,
                    "rpm": safe_int(raw_obj.get("rpm"), 0),
                },
                "sectors": _compute_lidar_sectors(pts),
                "points": pts,
                "usv": usv_info,
            }
        else:
            res = {
                "ok": True,
                "source": "none",
                "status": {
                    "connected": False,
                    "source": "none",
                    "port": "",
                    "baud": 0,
                    "pwm": 180,
                    "error": "Chưa có luồng LiDAR (chưa nối Phao ESP32-S3 hoặc cầu COM15 :8765)",
                    "point_count": 0,
                    "min_mm": 0,
                    "min_deg": 0.0,
                    "pkts_ok": 0,
                    "pkts_bad": 0,
                    "cs_pct": 0.0,
                    "pts_s": 0,
                    "scan_hz": 0.0,
                    "rpm": 0,
                },
                "sectors": {str(s * 45): 0 for s in range(8)},
                "points": [],
                "usv": usv_info,
            }

        with _lidar_cache_lock:
            _lidar_cache_mono = time.monotonic()
            _lidar_cache_data = res
        return res


def _forward_lidar_pwm(val: int) -> dict:
    val = max(0, min(255, int(val)))
    with telemetry_lock:
        latest_telemetry["lidar_pwm"] = val
    w_cfg = load_buoy_wifi_config()
    buoy_ip = (w_cfg.get("buoy_ip") or "").strip()
    sources = []
    if _lidar_pwm_inflight_lock.acquire(blocking=False):
        try:
            if w_cfg.get("enabled") and buoy_ip and _is_valid_buoy_host(buoy_ip):
                try:
                    buoy_tok = (os.environ.get("USV_OTA_TOKEN") or GCS_ADMIN_TOKEN or "").strip()
                    hdrs = {"X-GCS-Token": buoy_tok} if buoy_tok else {}
                    req = urllib.request.Request(f"http://{buoy_ip}/api/lidar_pwm?val={val}", data=b"", headers=hdrs, method="POST")
                    with _buoy_opener.open(req, timeout=0.45) as resp:
                        if resp.status == 200:
                            sources.append(f"ESP32-S3 ({buoy_ip})")
                except Exception:
                    pass
            try:
                req = urllib.request.Request(f"http://127.0.0.1:8765/api/pwm?val={val}")
                with urllib.request.urlopen(req, timeout=0.45) as resp:
                    if resp.status == 200:
                        sources.append("Mega Bench (COM15)")
            except Exception:
                pass
        finally:
            _lidar_pwm_inflight_lock.release()
    if enqueue_serial_cmd(f"CMD:{val},90,42"):
        sources.append("LoRa CMD:42")
    return {
        "ok": len(sources) > 0,
        "pwm": val,
        "source": " + ".join(sources) if sources else "none",
        "cmd": f"CMD:{val},90,42",
    }


def _calc_point_pollution(ph: float, tds: float, ntu: float, do_val: float, wqi: float, metric: str = "composite") -> tuple:
    """Compute QCVN 08:2023 water pollution severity (0..100) and classification label."""
    ntu_s = min(100.0, max(0.0, ntu)) if ntu > 0.0 else 0.0
    ph_s = min(100.0, abs(ph - 7.0) / 2.5 * 100.0) if ph > 0.5 else 0.0
    tds_s = min(100.0, max(0.0, tds / 1500.0 * 100.0)) if tds > 0.0 else 0.0
    do_s = min(100.0, max(0.0, (7.0 - do_val) / 5.0 * 100.0)) if do_val > 0.0 else 0.0

    m = (metric or "composite").strip().lower()
    if m == "ntu":
        sev = ntu_s
    elif m == "ph":
        sev = ph_s
    elif m == "tds":
        sev = tds_s
    elif m == "do":
        sev = do_s
    else:
        base_comp = 0.55 * ntu_s + 0.25 * ph_s + 0.20 * do_s
        sev = max(max(0.0, 100.0 - wqi), base_comp) if wqi > 0.0 else max(ntu_s, ph_s, tds_s, do_s)
    sev = round(min(100.0, max(0.0, sev)), 1)

    if sev < 15.0:
        grade = "Mức A (Tốt - Sinh hoạt)"
    elif sev < 35.0:
        grade = "Mức B (Trung bình - Thủy sản/Tưới tiêu)"
    elif sev < 65.0:
        grade = "Mức C (Xấu - Công nghiệp sau XL)"
    else:
        grade = "Mức D (Ô nhiễm nặng)"
    return sev, grade


def _build_pollution_map_payload(metric: str = "composite", query: dict = None) -> dict:
    """Build 3D regional water pollution coordinates (local meters + QCVN severity) from real GPS samples or active demo."""
    m = (metric or "composite").strip().lower()
    if m not in ("composite", "ntu", "ph", "tds", "do"):
        m = "composite"

    sample, rows, is_demo, _, scenario = _get_analytics_context(query)
    raw_pts = []

    if is_demo:
        base_lat = safe_float(sample.get("lat"), 10.97425)
        base_lng = safe_float(sample.get("lng"), 106.99248)
        for idx, r in enumerate((rows or [])[-24:]):
            ang = idx * 0.55
            rad_deg = (1.5 + (idx % 5) * 0.9) / 111320.0
            r_lat = safe_float(r.get("lat"), 0.0)
            r_lng = safe_float(r.get("lng"), 0.0)
            if abs(r_lat) <= 0.001 or abs(r_lng) <= 0.001:
                r_lat = base_lat + rad_deg * math.cos(ang)
                r_lng = base_lng + rad_deg * math.sin(ang)
            raw_pts.append({
                "lat": r_lat,
                "lng": r_lng,
                "ph": safe_float(r.get("ph"), 0.0),
                "tds": safe_float(r.get("tds"), 0.0),
                "ntu": safe_float(r.get("ntu"), 0.0),
                "do": safe_float(r.get("do"), 0.0),
                "temp": safe_float(r.get("temp"), 0.0),
                "depth": safe_float(r.get("depth"), 0.3),
                "wqi": safe_float(r.get("wqi"), 0.0),
                "time": str(r.get("time") or ""),
            })
        source = f"DEMO_SHOWCASE ({scenario})"
    else:
        for r in (rows or [])[-200:]:
            r_lat = safe_float(r.get("lat"), 0.0)
            r_lng = safe_float(r.get("lng"), 0.0)
            if abs(r_lat) > 0.001 and abs(r_lng) > 0.001:
                raw_pts.append({
                    "lat": r_lat,
                    "lng": r_lng,
                    "ph": safe_float(r.get("ph"), 0.0),
                    "tds": safe_float(r.get("tds"), 0.0),
                    "ntu": safe_float(r.get("ntu"), 0.0),
                    "do": safe_float(r.get("do"), 0.0),
                    "temp": safe_float(r.get("temp"), 0.0),
                    "depth": safe_float(r.get("depth"), 0.0),
                    "wqi": safe_float(r.get("wqi"), 0.0),
                    "time": str(r.get("time") or ""),
                })
        live_up = bool(sample.get("online", False))
        has_live_water = live_up and (
            safe_float(sample.get("ph"), 0.0) > 0.5
            or safe_float(sample.get("ntu"), 0.0) > 0.0
            or safe_float(sample.get("tds"), 0.0) > 0.0
            or safe_float(sample.get("wqi"), 0.0) > 0.0
        )
        if has_live_water:
            s_lat = safe_float(sample.get("lat"), 0.0)
            s_lng = safe_float(sample.get("lng"), 0.0)
            if abs(s_lat) > 0.001 and abs(s_lng) > 0.001:
                raw_pts.append({
                    "lat": s_lat,
                    "lng": s_lng,
                    "ph": safe_float(sample.get("ph"), 0.0),
                    "tds": safe_float(sample.get("tds"), 0.0),
                    "ntu": safe_float(sample.get("ntu"), 0.0),
                    "do": safe_float(sample.get("do"), 0.0),
                    "temp": safe_float(sample.get("temp"), 0.0),
                    "depth": safe_float(sample.get("dep"), 0.0),
                    "wqi": safe_float(sample.get("wqi"), 0.0),
                    "time": "LIVE",
                })
                source = "LIVE+HISTORY"
            elif raw_pts:
                source = "HISTORY_GPS"
            else:
                raw_pts.append({
                    "lat": 0.0,
                    "lng": 0.0,
                    "ph": safe_float(sample.get("ph"), 0.0),
                    "tds": safe_float(sample.get("tds"), 0.0),
                    "ntu": safe_float(sample.get("ntu"), 0.0),
                    "do": safe_float(sample.get("do"), 0.0),
                    "temp": safe_float(sample.get("temp"), 0.0),
                    "depth": safe_float(sample.get("dep"), 0.0),
                    "wqi": safe_float(sample.get("wqi"), 0.0),
                    "time": "LIVE_LOCAL",
                })
                source = "LIVE_LOCAL"
        else:
            source = "HISTORY_GPS" if raw_pts else "EMPTY"

    if not raw_pts:
        return {
            "ok": True,
            "metric": m,
            "source": "EMPTY",
            "is_demo": is_demo,
            "origin_lat": 0.0,
            "origin_lng": 0.0,
            "span_m": 6.0,
            "point_count": 0,
            "summary": {"avg_severity": 0.0, "max_severity": 0.0, "hotspots": 0, "worst_qcvn": "CHUA_CO_MAU"},
            "points": [],
        }

    origin_lat = raw_pts[-1]["lat"]
    origin_lng = raw_pts[-1]["lng"]
    cos_lat = math.cos(math.radians(origin_lat)) if abs(origin_lat) > 0.001 else 1.0

    projected = []
    for p in raw_pts:
        if abs(origin_lat) > 0.001 and abs(p["lat"]) > 0.001:
            xm = round((p["lng"] - origin_lng) * 111320.0 * cos_lat, 2)
            zm = round(-(p["lat"] - origin_lat) * 111320.0, 2)
        else:
            xm, zm = 0.0, 0.0
        sev, grade = _calc_point_pollution(p["ph"], p["tds"], p["ntu"], p["do"], p["wqi"], m)
        entry = {
            "x": xm,
            "z": zm,
            "depth": round(p["depth"], 2),
            "lat": round(p["lat"], 6),
            "lng": round(p["lng"], 6),
            "ph": round(p["ph"], 2),
            "tds": round(p["tds"], 1),
            "ntu": round(p["ntu"], 1),
            "do": round(p["do"], 2),
            "temp": round(p["temp"], 1),
            "wqi": round(p["wqi"], 1),
            "severity": sev,
            "grade": grade,
            "time": p["time"],
        }
        if projected and abs(projected[-1]["x"] - xm) < 0.15 and abs(projected[-1]["z"] - zm) < 0.15:
            projected[-1] = entry
        else:
            projected.append(entry)

    projected = projected[-80:]
    sevs = [x["severity"] for x in projected]
    max_sev = max(sevs)
    worst_pt = max(projected, key=lambda x: x["severity"])
    max_r = max([math.hypot(x["x"], x["z"]) for x in projected] + [6.0])
    return {
        "ok": True,
        "metric": m,
        "source": source,
        "is_demo": is_demo,
        "origin_lat": round(origin_lat, 6),
        "origin_lng": round(origin_lng, 6),
        "span_m": round(max_r, 2),
        "point_count": len(projected),
        "summary": {
            "avg_severity": round(sum(sevs) / len(sevs), 1),
            "max_severity": round(max_sev, 1),
            "hotspots": sum(1 for s in sevs if s >= 55.0),
            "worst_qcvn": worst_pt["grade"],
        },
        "points": projected,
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
            writer.writerow([sanitize_csv_cell(x) for x in (now_str, label, f"{depth_m:.1f}", f"{ph:.2f}", f"{do_v:.2f}", f"{tds:.0f}", f"{ntu:.1f}", f"{temp:.1f}", wqi, grade, strat_note)])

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
        writer.writerow([sanitize_csv_cell(x) for x in (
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
        )])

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
        self.send_header("X-Frame-Options", "SAMEORIGIN")
        self.send_header("Referrer-Policy", "strict-origin-when-cross-origin")
        self.send_header("Permissions-Policy", "camera=(self), microphone=(), geolocation=(self)")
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
        try:
            metrics.inc("gcs_http_responses_total", labels={"code": str(code)})
        except Exception:
            pass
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

    def _send_download(self, content_type: str, filename: str, payload_bytes: bytes):
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Disposition", f'attachment; filename="{filename}"')
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(payload_bytes)))
        self.send_cors_headers()
        self.end_headers()
        self.wfile.write(payload_bytes)

    def _send_text(self, code: int, content_type: str, text: str):
        payload = str(text).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(payload)))
        self.send_cors_headers()
        self.end_headers()
        self.wfile.write(payload)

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

    def _is_ingest_authorized(self) -> bool:
        if self._check_auth_quiet():
            return True
        usv_key = (self.headers.get("X-USV-Key") or "").strip()
        env_key = (os.environ.get("USV_INGEST_KEY") or "").strip()
        if usv_key and (
            hmac.compare_digest(usv_key, GCS_ADMIN_TOKEN)
            or (env_key and hmac.compare_digest(usv_key, env_key))
            or device_registry.verify_device_key(usv_key)
        ):
            return True
        self._send_json(401, {"ok": False, "err": "Unauthorized: Valid X-USV-Key or X-GCS-Token required"})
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

        # ---------------- v7.2 audit trail cho thao tac thay doi trang thai ----------------
        if path in AUDIT_POST_PATHS:
            audit_log.write("mutation_request", actor=_ops_actor(self), ip=self.client_address[0],
                            ok=True, path=path, body_bytes=content_length)

        # ---------------- v7.2 Operations Center ----------------
        if path in ("/api/ops/backup", "/api/ops/restore", "/api/ops/digest"):
            if not _api_rate_limiter.allow(self.client_address[0]):
                self._send_json(429, {"ok": False, "err": "Qua nhieu yeu cau"})
                return
            if not self._is_authorized():
                return
            q = urllib.parse.parse_qs(url_parts.query)

            if path == "/api/ops/backup":
                res = backup_mgr.create(tag="manual")
                audit_log.write("backup_create", actor=_ops_actor(self), ip=self.client_address[0],
                                ok=bool(res.get("ok")), name=res.get("name"), size_kb=res.get("size_kb"))
                self._send_json(200 if res.get("ok") else 500, res)
                return

            if path == "/api/ops/digest":
                if 0 < content_length <= 65536:
                    self.rfile.read(content_length)
                send_it = is_truthy((q.get("send") or ["0"])[0])
                text = build_daily_digest_text()
                delivered = False
                if send_it:
                    url = (load_gcs_config().get("discord") or "").strip()
                    delivered = _post_discord_plain(text, url)
                audit_log.write("digest", actor=_ops_actor(self), ip=self.client_address[0],
                                ok=True, sent=bool(delivered))
                self._send_json(200, {"ok": True, "digest": text, "discord_sent": bool(delivered)})
                return

            if content_length <= 0:
                self._send_json(400, {"ok": False, "err": "Thieu du lieu zip"})
                return
            if content_length > OPS_RESTORE_MAX_BYTES:
                self._send_json(413, {"ok": False, "err": f"Tep qua lon (>{OPS_RESTORE_MAX_BYTES // (1024 * 1024)} MB)"})
                return
            raw = self.rfile.read(content_length)
            res = backup_mgr.restore(raw, allow_db=True)
            audit_log.write("backup_restore", actor=_ops_actor(self), ip=self.client_address[0],
                            ok=bool(res.get("ok")), restored=res.get("restored"),
                            db_restored=res.get("db_restored"), skipped=res.get("skipped"))
            self._send_json(200 if res.get("ok") else 400, res)
            return

        if path == "/api/cam_upload":
            if content_length <= 0 or content_length > 512 * 1024:
                if 0 < content_length <= 65536:
                    self.rfile.read(content_length)
                self._send_json(413 if content_length > 512 * 1024 else 400, {"ok": False, "err": "Invalid JPEG size"})
                return
            if content_length <= 65536:
                raw_img = self.rfile.read(content_length)
                if not self._is_ingest_authorized():
                    return
            else:
                if not self._is_ingest_authorized():
                    return
                raw_img = self.rfile.read(content_length)
            if len(raw_img) < 128 or not raw_img.startswith(b"\xff\xd8"):
                self._send_json(400, {"ok": False, "err": "Payload is not a valid JPEG"})
                return
            client_ip = self.client_address[0] if self.client_address else ""
            ai_cls = safe_int(self.headers.get("X-AI-Class"), 0, 0, 10)
            ai_lbl_raw = sanitize_serial_line(self.headers.get("X-AI-Label") or "")
            ai_lbl = (ai_lbl_raw[:24] if ai_lbl_raw else "CHUA_CO")
            ai_alg = safe_int(self.headers.get("X-AI-Algae"), 0, 0, 100)
            ai_mud = safe_int(self.headers.get("X-AI-Mud"), 0, 0, 100)
            ai_oil = safe_int(self.headers.get("X-AI-Oil"), 0, 0, 100)
            ai_deb = safe_int(self.headers.get("X-AI-Debris"), 0, 0, 100)
            ai_brt = safe_int(self.headers.get("X-AI-Bright"), 0, 0, 100)
            ai_pers = safe_int(self.headers.get("X-AI-Person"), 0, 0, 100)
            ai_pers_det = is_truthy(self.headers.get("X-AI-Person-Detected")) or (ai_cls == 5)
            ai_pers_thresh_raw = self.headers.get("X-AI-Person-Thresh")
            ai_pers_thresh = safe_int(ai_pers_thresh_raw, None, 30, 95) if ai_pers_thresh_raw is not None else None
            ai_box_raw = str(self.headers.get("X-AI-Person-Box") or "").strip()
            ai_box = [0, 0, 0, 0]
            if ai_box_raw:
                bparts = ai_box_raw.split(",")
                if len(bparts) >= 4:
                    ai_box = [safe_int(bparts[k], 0, 0, 100) for k in range(4)]
            ai_inf_ms = safe_int(self.headers.get("X-AI-Infer-Ms"), 0, 0, 60000)
            ai_mod_ver = sanitize_serial_line(self.headers.get("X-AI-Model-Ver") or "")[:40]
            ai_anom = is_truthy(self.headers.get("X-AI-Anomaly")) or ai_pers_det
            has_ai_hdr = (
                (self.headers.get("X-AI-Label") is not None)
                or (self.headers.get("X-AI-Class") is not None)
                or (self.headers.get("X-AI-Person") is not None)
                or (self.headers.get("X-AI-Person-Detected") is not None)
            )
            now_mono = time.monotonic()
            save_anom_snap = False
            with _cam_upload_lock:
                global _cam_latest_jpeg, _cam_latest_meta
                _cam_latest_jpeg = raw_img
                _cam_latest_meta["ts_mono"] = now_mono
                _cam_latest_meta["frames_rx"] += 1
                _cam_latest_meta["size_bytes"] = len(raw_img)
                _cam_latest_meta["source_ip"] = client_ip
                if has_ai_hdr:
                    _cam_latest_meta["ai"].update({
                        "ok": True,
                        "class_id": ai_cls,
                        "label": ai_lbl,
                        "algae_pct": ai_alg,
                        "mud_pct": ai_mud,
                        "oil_pct": ai_oil,
                        "debris_pct": ai_deb,
                        "bright_pct": ai_brt,
                        "person_pct": ai_pers,
                        "person_detected": ai_pers_det,
                        **({"person_thresh": ai_pers_thresh} if ai_pers_thresh is not None else {}),
                        "person_box": ai_box,
                        "infer_ms": ai_inf_ms,
                        "model_ver": ai_mod_ver,
                        "anomaly": ai_anom,
                    })
                if ai_anom and (now_mono - float(_cam_latest_meta.get("last_ai_save_mono", 0.0))) >= 8.0:
                    _cam_latest_meta["last_ai_save_mono"] = now_mono
                    _cam_latest_meta["ai"]["snapshots_saved"] = int(_cam_latest_meta["ai"].get("snapshots_saved", 0)) + 1
                    save_anom_snap = True
                frames_rx = _cam_latest_meta["frames_rx"]
                ai_snapshot = dict(_cam_latest_meta["ai"])
            if has_ai_hdr:
                with telemetry_lock:
                    latest_telemetry["cam_ai"] = dict(ai_snapshot)
            with _cam_disk_lock:
                try:
                    data_dir = DATA_DIR
                    os.makedirs(data_dir, exist_ok=True)
                    cam_dst = os.path.join(data_dir, "cam_latest.jpg")
                    cam_tmp = None
                    try:
                        with tempfile.NamedTemporaryFile(dir=data_dir, prefix=".cam_", suffix=".tmp", delete=False) as cfh:
                            cam_tmp = cfh.name
                            cfh.write(raw_img)
                            cfh.flush()
                        os.replace(cam_tmp, cam_dst)
                    except OSError:
                        if cam_tmp and os.path.exists(cam_tmp):
                            try:
                                os.remove(cam_tmp)
                            except OSError:
                                pass
                    if save_anom_snap:
                        snap_dir = os.path.join(data_dir, "ai_snapshots")
                        os.makedirs(snap_dir, exist_ok=True)
                        safe_lbl = "".join(ch if ch.isalnum() or ch in ("_", "-") else "_" for ch in ai_lbl)[:16] or "ANOM"
                        snap_path = os.path.join(snap_dir, f"ai_{int(time.time())}_{safe_lbl}.jpg")
                        with open(snap_path, "wb") as sfh:
                            sfh.write(raw_img)
                        saved_list = sorted(
                            (os.path.join(snap_dir, fn) for fn in os.listdir(snap_dir) if fn.endswith(".jpg")),
                            key=lambda p: os.path.getmtime(p),
                        )
                        for old_p in saved_list[:-30]:
                            try:
                                os.remove(old_p)
                            except OSError:
                                pass
                except OSError:
                    pass
            self._send_json(200, {"ok": True, "size": len(raw_img), "frames_rx": frames_rx, "ai": ai_snapshot})
            return

        ctype_raw = (self.headers.get("Content-Type") or "").split(";", 1)[0].strip().lower()
        if path == "/api/ai_dataset/label" and ctype_raw == "image/jpeg":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            label_name = str((query.get("label") or [""])[0] or "").strip().lower()
            if label_name not in ("person", "background"):
                self._send_json(400, {"ok": False, "err": "label phải là 'person' hoặc 'background'"})
                return
            if content_length <= 0 or content_length > 512 * 1024:
                self._send_json(413 if content_length > 512 * 1024 else 400, {"ok": False, "err": "Invalid JPEG size"})
                return
            raw_img = self.rfile.read(content_length)
            if len(raw_img) < 128 or not raw_img.startswith(b"\xff\xd8"):
                self._send_json(400, {"ok": False, "err": "Payload is not a valid JPEG"})
                return
            try:
                saved_info = _save_dataset_jpeg(label_name, raw_img)
                self._send_json(200, {"ok": True, "label": label_name, **saved_info})
            except OSError as exc:
                self._send_json(500, {"ok": False, "err": f"Không lưu được ảnh mẫu: {exc}"})
            return

        if content_length < 0 or content_length > MAX_BODY_BYTES:
            self._send_json(413, {"ok": False, "err": "Payload Too Large"})
            return

        body = self.rfile.read(content_length).decode("utf-8", errors="replace") if content_length > 0 else ""
        ctype_hdr = (self.headers.get("Content-Type") or "").split(";", 1)[0].strip().lower()
        req_data = {}
        if body.strip():
            stripped_body = body.lstrip()
            if ctype_hdr == "application/x-www-form-urlencoded" and not stripped_body.startswith("{"):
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

        elif path == "/api/ingest":
            if not self._is_ingest_authorized():
                return
            if not isinstance(req_data, dict) or not req_data:
                self._send_json(400, {"ok": False, "err": "Invalid JSON telemetry payload"})
                return
            global _ingest_rx_count, _ingest_last_mono
            client_ip = self.client_address[0] if self.client_address else ""
            device_id = sanitize_serial_line(str(req_data.get("device_id") or "USV-GCS-01")) or "USV-GCS-01"
            node_role = str(req_data.get("node_role") or "").strip().lower()
            heartbeat_only = is_truthy(req_data.get("heartbeat_only"))
            raw_s3_on = req_data.get("s3_online")
            if raw_s3_on is None:
                s3_online_in = None
            elif isinstance(raw_s3_on, bool):
                s3_online_in = raw_s3_on
            elif isinstance(raw_s3_on, str):
                s3_online_in = is_truthy(raw_s3_on)
            else:
                s3_online_in = bool(raw_s3_on)

            link_tier = sanitize_serial_line(str(req_data.get("link_tier") or "WIFI_CLOUD")) or "WIFI_CLOUD"
            fw_in = sanitize_serial_line(str(req_data.get("fw") or ""))[:40]
            s3_age_in = safe_float(req_data.get("s3_age_s"), None) if req_data.get("s3_age_s") is not None else None
            gcs_rssi_in = safe_int(req_data.get("gcs_rssi"), None) if req_data.get("gcs_rssi") is not None else None

            gcs_diag_in = req_data.get("gcs_diag") if isinstance(req_data.get("gcs_diag"), dict) else None
            gcs_diag_upd = {}
            if gcs_diag_in is not None:
                for dk, lo, hi in (
                    ("tft_page", 0, 20), ("gear", 0, 5), ("lora_prof", 0, 4), ("bin_mode", 0, 2),
                    ("tft_ms", 0, None), ("tft_max_ms", 0, None),
                    ("lora_poll_us", 0, None), ("gcs_heap", 0, None), ("gcs_min_heap", 0, None),
                    ("max_alloc_heap", 0, None), ("pkt_drop", 0, None), ("lora_rec", 0, None), ("lora_lbt", 0, None),
                ):
                    if gcs_diag_in.get(dk) is not None:
                        v = safe_int(gcs_diag_in.get(dk), None, lo, hi)
                        if v is not None:
                            gcs_diag_upd[dk] = v
                for bk in ("auto", "obs_avoid", "rth", "anchor", "cam_flash", "adr", "sim4g_trb"):
                    if bk in gcs_diag_in and gcs_diag_in.get(bk) is not None:
                        gcs_diag_upd[bk] = is_truthy(gcs_diag_in.get(bk))
                if gcs_diag_in.get("gcs_temp") is not None:
                    gt = safe_float(gcs_diag_in.get("gcs_temp"), None)
                    if gt is not None:
                        gcs_diag_upd["gcs_temp"] = gt
                        gcs_diag_upd["gcst"] = gt
            for top_dk, lo, hi in (("tft_page", 0, 20), ("gcs_heap", 0, None), ("pkt_drop", 0, None)):
                if top_dk not in gcs_diag_upd and req_data.get(top_dk) is not None:
                    v = safe_int(req_data.get(top_dk), None, lo, hi)
                    if v is not None:
                        gcs_diag_upd[top_dk] = v
            if "gcs_temp" not in gcs_diag_upd and req_data.get("gcs_temp") is not None:
                gt = safe_float(req_data.get("gcs_temp"), None)
                if gt is not None:
                    gcs_diag_upd["gcs_temp"] = gt
                    gcs_diag_upd["gcst"] = gt
            if gcs_rssi_in is not None:
                gcs_diag_upd["gcs_rssi"] = gcs_rssi_in

            if heartbeat_only or (node_role == "gcs_esp32" and s3_online_in is False):
                gcs_rssi_val = gcs_rssi_in if gcs_rssi_in is not None else (
                    safe_int(req_data.get("rssi"), None) if req_data.get("rssi") is not None else None
                )
                with telemetry_lock:
                    if gcs_diag_upd:
                        latest_telemetry.update(gcs_diag_upd)
                    _update_node_seen_locked(
                        "esp32_gcs",
                        device_id=device_id,
                        ip=client_ip,
                        link_tier=link_tier,
                        rssi=gcs_rssi_val,
                        temp_c=gcs_diag_upd.get("gcs_temp"),
                        heap=gcs_diag_upd.get("gcs_heap"),
                        fw=fw_in or None,
                        src=f"CLOUD:{client_ip}",
                        s3_online_reported=s3_online_in,
                        s3_age_s=s3_age_in,
                        tft_page=gcs_diag_upd.get("tft_page"),
                        pkt_drop=gcs_diag_upd.get("pkt_drop"),
                    )
                cloud_db.record_telemetry(
                    {
                        **gcs_diag_upd,
                        "link_tier": link_tier,
                        "rssi": gcs_rssi_val if gcs_rssi_val is not None else 0,
                    },
                    device_id=device_id,
                    client_ip=client_ip,
                )
                ack_in = req_data.get("ack_ids")
                if isinstance(ack_in, list) and ack_in:
                    try:
                        cloud_db.ack_commands([str(x) for x in ack_in[:32]])
                    except Exception:
                        pass
                with _ingest_lock:
                    _ingest_rx_count += 1
                    _ingest_last_mono = time.monotonic()
                pending_cmds, pending_cmd_ids = drain_cloud_pending_cmds_with_ids()
                if pending_cmd_ids:
                    try:
                        cloud_db.mark_commands_delivered(pending_cmd_ids)
                    except Exception:
                        pass
                self._send_json(200, {
                    "ok": True,
                    "heartbeat": True,
                    "pending_cmds": pending_cmds,
                    "pending_cmd_ids": pending_cmd_ids,
                    "nodes": build_nodes_snapshot(),
                })
                return

            ph = safe_float(req_data.get("ph"), 0.0)
            tds = safe_float(req_data.get("tds"), 0.0)
            ntu = safe_float(req_data.get("ntu"), 0.0)
            temp = safe_float(req_data.get("temp"), 0.0)
            do_val = safe_float(req_data.get("do"), 0.0)
            if do_val <= 0.0 and (ph > 0.5 or ntu > 0.0 or tds > 0.0):
                do_val = estimate_virtual_do(temp if temp > 0 else 25.0, tds, ph if ph > 0 else 7.0, ntu)
            wqi = safe_float(req_data.get("wqi"), 0.0)
            if wqi <= 0.0 and (ph > 0.5 or tds > 0.0 or ntu > 0.0):
                wqi = float(calc_wqi(ph if ph > 0 else 7.0, do_val, tds, ntu, temp if temp > 0 else 25.0))
            qcvn_lbl = calc_qcvn08_grade(ph, do_val, ntu, tds) if (ph > 0.5 or tds > 0.0 or ntu > 0.0) else "CHUA_CO_MAU"
            poll_sev, poll_grade = _calc_point_pollution(ph, tds, ntu, do_val, wqi, "composite")

            bat = safe_float(req_data.get("bat"), 0.0)
            amp = safe_float(req_data.get("amp"), 0.0)
            solv = safe_float(req_data.get("solv"), 0.0)
            solw = safe_float(req_data.get("solw"), 0.0)
            bstv = safe_float(req_data.get("bstv"), 0.0)
            lat = safe_float(req_data.get("lat"), 0.0)
            lng = safe_float(req_data.get("lng"), 0.0)
            hdg = safe_float(req_data.get("hdg"), 0.0)
            roll = safe_float(req_data.get("roll"), 0.0)
            pitch = safe_float(req_data.get("pitch"), 0.0)
            dep = safe_float(req_data.get("dep"), 0.0)
            dist_f = safe_float(req_data.get("dist_f"), -1.0)
            dist_l = safe_float(req_data.get("dist_l"), -1.0)
            dist_r = safe_float(req_data.get("dist_r"), -1.0)
            sonar_f_cm = safe_float(req_data.get("sonar_f_cm"), dist_f)
            lidar_cm = safe_float(req_data.get("lidar_cm"), dist_f)
            hcsr04_cm = safe_float(req_data.get("hcsr04_cm"), -1.0)
            hcsr04_ok = bool(req_data.get("hcsr04_ok", hcsr04_cm > 0.0))
            air_temp = safe_float(req_data.get("air_temp"), 0.0)
            air_hum = safe_float(req_data.get("air_hum"), 0.0)
            dew_point = safe_float(req_data.get("dew_point"), 0.0)
            dht_ok = bool(req_data.get("dht_ok", air_hum > 0.0))
            hull_cond_warn = bool(req_data.get("hull_cond_warn", dht_ok and air_hum >= 82.0))
            lidar_hz = safe_float(req_data.get("lidar_hz"), 0.0)
            seq = safe_int(req_data.get("seq"), 0)
            hwm = safe_int(req_data.get("hwm"), 0)
            alr = safe_int(req_data.get("alr"), 0)
            s3_bflags = safe_int(req_data.get("s3_bflags"), 0)
            if req_data.get("ads1115"):
                s3_bflags |= 0x80
            rssi = safe_int(req_data.get("rssi"), -70)
            snr = safe_float(req_data.get("snr"), 0.0)
            bat_cells = calc_battery_cell_count(bat) if bat > 0.5 else 3
            batpct_in = safe_int(req_data.get("batpct"), None, 0, 100) if req_data.get("batpct") is not None else None
            bat_pct = batpct_in if batpct_in is not None else (calc_battery_percent(bat, bat_cells) if bat > 0.5 else 0)
            ec = round(tds * 2.0, 1) if tds > 0.0 else 0.0
            watt_val = round(bat * amp, 2)
            gps_fix = abs(lat) > 0.001 or abs(lng) > 0.001
            sats_in = safe_int(req_data.get("sats"), None, 0, 99) if req_data.get("sats") is not None else None
            spd_in = safe_float(req_data.get("spd"), None) if req_data.get("spd") is not None else None

            s3_temp_raw = req_data.get("s3_temp") if req_data.get("s3_temp") is not None else req_data.get("s3t")
            s3_temp_in = safe_float(s3_temp_raw, None) if s3_temp_raw is not None else None
            s3_heap_in = safe_int(req_data.get("s3_heap"), None, 0, None) if req_data.get("s3_heap") is not None else None

            winch_mode_raw = req_data.get("winch_mode")
            winch_mode_val = None
            if winch_mode_raw is not None and str(winch_mode_raw).strip() != "":
                if isinstance(winch_mode_raw, int) and not isinstance(winch_mode_raw, bool):
                    winch_mode_val = winch_mode_raw
                else:
                    winch_mode_val = sanitize_serial_line(str(winch_mode_raw))[:24]

            th_obj_in = safe_float(req_data.get("thermal_obj_c"), None) if req_data.get("thermal_obj_c") is not None else None
            th_amb_in = safe_float(req_data.get("thermal_amb_c"), None) if req_data.get("thermal_amb_c") is not None else None
            th_max_in = safe_float(req_data.get("thermal_max_c"), None) if req_data.get("thermal_max_c") is not None else None
            th_dt_raw = req_data.get("thermal_delta_water_c") if req_data.get("thermal_delta_water_c") is not None else req_data.get("thermal_dt_c")
            th_dt_in = safe_float(th_dt_raw, None) if th_dt_raw is not None else None
            th_sensor_in = sanitize_serial_line(str(req_data.get("thermal_sensor") or ""))[:24]
            has_thermal_in = (
                is_truthy(req_data.get("has_thermal"))
                if req_data.get("has_thermal") is not None
                else (th_obj_in is not None or th_amb_in is not None or th_max_in is not None)
            )
            if th_max_in is None and th_obj_in is not None:
                th_max_in = th_obj_in
            thermal_touched = bool(
                req_data.get("has_thermal") is not None
                or th_obj_in is not None
                or th_amb_in is not None
                or th_max_in is not None
                or th_dt_in is not None
                or th_sensor_in
            )

            lidar_pwm_in = safe_int(req_data.get("lidar_pwm"), None, 0, 255) if req_data.get("lidar_pwm") is not None else None
            lidar_rpm_in = safe_int(req_data.get("lidar_rpm"), None, 0, 10000) if req_data.get("lidar_rpm") is not None else None
            lidar_rpm_val = lidar_rpm_in if (lidar_rpm_in is not None and lidar_rpm_in > 0) else (int(round(lidar_hz * 60.0)) if lidar_hz > 0.2 else 0)
            pos_dists = [v for v in (dist_f, dist_l, dist_r) if v > 0.0]
            dist_min = safe_float(req_data.get("dist"), min(pos_dists) if pos_dists else -1.0)
            sonar_ok_in = bool(req_data.get("sonar_ok", sonar_f_cm > 0.0))

            cam_ai_in = req_data.get("cam_ai") if isinstance(req_data.get("cam_ai"), dict) else None
            cam_ai_snap = None
            if cam_ai_in is not None and bool(cam_ai_in.get("ok")):
                raw_cls = cam_ai_in.get("class_id") if cam_ai_in.get("class_id") is not None else cam_ai_in.get("class")
                ai_cls_in = safe_int(raw_cls, 0, 0, 10)
                ai_lbl_in = sanitize_serial_line(str(cam_ai_in.get("label") or ""))[:24] or CAM_AI_LABELS.get(ai_cls_in, "NUOC SACH")
                raw_alg = cam_ai_in.get("algae_pct") if cam_ai_in.get("algae_pct") is not None else cam_ai_in.get("algae")
                raw_mud = cam_ai_in.get("mud_pct") if cam_ai_in.get("mud_pct") is not None else cam_ai_in.get("mud")
                raw_oil = cam_ai_in.get("oil_pct") if cam_ai_in.get("oil_pct") is not None else cam_ai_in.get("oil")
                raw_deb = cam_ai_in.get("debris_pct") if cam_ai_in.get("debris_pct") is not None else cam_ai_in.get("debris")
                raw_brt = cam_ai_in.get("bright_pct") if cam_ai_in.get("bright_pct") is not None else cam_ai_in.get("bright")
                raw_per = cam_ai_in.get("person_pct") if cam_ai_in.get("person_pct") is not None else cam_ai_in.get("person")
                per_det_in = bool(cam_ai_in.get("person_detected")) or (ai_cls_in == 5)
                with _cam_upload_lock:
                    cam_upd = {
                        "ok": True,
                        "class_id": ai_cls_in,
                        "label": ai_lbl_in,
                        "algae_pct": safe_int(raw_alg, 0, 0, 100),
                        "mud_pct": safe_int(raw_mud, 0, 0, 100),
                        "oil_pct": safe_int(raw_oil, 0, 0, 100),
                        "debris_pct": safe_int(raw_deb, 0, 0, 100),
                        "bright_pct": safe_int(raw_brt, 0, 0, 100),
                        "person_pct": safe_int(raw_per, 0, 0, 100),
                        "person_detected": per_det_in,
                        "anomaly": bool(cam_ai_in.get("anomaly", False)),
                    }
                    if cam_ai_in.get("fps_x10") is not None:
                        cam_upd["fps_x10"] = safe_int(cam_ai_in.get("fps_x10"), 0, 0, 2000)
                    if cam_ai_in.get("flash_duty") is not None:
                        cam_upd["flash_duty"] = safe_int(cam_ai_in.get("flash_duty"), 0, 0, 255)
                    if cam_ai_in.get("flags") is not None:
                        cam_upd["flags"] = safe_int(cam_ai_in.get("flags"), 0, 0, 255)
                    if isinstance(cam_ai_in.get("person_box"), (list, tuple)) and len(cam_ai_in["person_box"]) == 4:
                        cam_upd["person_box"] = [safe_int(x, 0, 0, 100) for x in cam_ai_in["person_box"]]
                    if cam_ai_in.get("infer_ms") is not None:
                        cam_upd["infer_ms"] = safe_int(cam_ai_in.get("infer_ms"), 0, 0, 60000)
                    if cam_ai_in.get("model_ver"):
                        cam_upd["model_ver"] = sanitize_serial_line(str(cam_ai_in.get("model_ver")))[:40]
                    _cam_latest_meta["ai"].update(cam_upd)
                    cam_ai_snap = dict(_cam_latest_meta["ai"])

            is_s3_ingest = (
                node_role == "buoy_s3"
                or ("S3" in device_id.upper() and node_role != "gcs_esp32")
                or (node_role == "gcs_esp32" and s3_online_in is True and not heartbeat_only)
                or (node_role != "gcs_esp32" and not heartbeat_only and s3_online_in is not False)
            )
            is_gcs_ingest = (
                node_role == "gcs_esp32"
                or "GCS" in device_id.upper()
                or gcs_diag_in is not None
            )

            with telemetry_lock:
                global last_usv_rx_mono
                tele_upd = {
                    "ph": round(ph, 2), "tds": round(tds, 1), "ec": ec, "ntu": round(ntu, 1),
                    "temp": round(temp, 2), "do": round(do_val, 2), "wqi": int(round(wqi)),
                    "qcvn": qcvn_lbl, "bat": round(bat, 2), "batpct": bat_pct, "amp": round(amp, 2),
                    "watt": watt_val,
                    "solv": round(solv, 2), "solw": round(solw, 1), "bstv": round(bstv, 2),
                    "lat": round(lat, 6), "lng": round(lng, 6), "gps_fix": gps_fix,
                    "hdg": round(hdg, 1), "roll": round(roll, 1), "pitch": round(pitch, 1),
                    "dep": round(dep, 2), "dist": round(dist_min, 1),
                    "dist_f": round(dist_f, 1), "dist_l": round(dist_l, 1), "dist_r": round(dist_r, 1),
                    "sonar_f_cm": round(sonar_f_cm, 1), "sonar_ok": sonar_ok_in,
                    "lidar_cm": round(lidar_cm, 1),
                    "seq": seq, "hwm": hwm, "alr": alr,
                    "s3_bflags": s3_bflags, "rssi": rssi, "snr": snr, "link_tier": link_tier,
                    "link_mode": link_tier, "port": f"CLOUD:{client_ip}",
                    "dht_ok": dht_ok, "air_temp": round(air_temp, 1), "air_hum": round(air_hum, 0),
                    "dew_point": round(dew_point, 1), "hull_cond_warn": hull_cond_warn,
                    "hcsr04_ok": hcsr04_ok, "hcsr04_cm": round(hcsr04_cm, 1),
                    "lidar_hz": round(lidar_hz, 1),
                    "lidar_rpm": lidar_rpm_val,
                    "online": True,
                }
                if dht_ok:
                    tele_upd["sound_spd_ms"] = round(331.3 + 0.606 * air_temp, 2)
                if lidar_pwm_in is not None:
                    tele_upd["lidar_pwm"] = lidar_pwm_in
                if cam_ai_snap is not None:
                    tele_upd["cam_ai"] = cam_ai_snap
                if s3_temp_in is not None:
                    tele_upd["s3t"] = round(s3_temp_in, 2)
                if s3_heap_in is not None:
                    tele_upd["s3_heap"] = s3_heap_in
                if fw_in:
                    tele_upd["fw"] = fw_in
                if winch_mode_val is not None:
                    tele_upd["winch_mode"] = winch_mode_val
                if sats_in is not None:
                    tele_upd["sats"] = sats_in
                if spd_in is not None:
                    tele_upd["spd"] = round(spd_in, 2)
                if thermal_touched:
                    tele_upd["has_thermal"] = bool(has_thermal_in)
                    if th_obj_in is not None:
                        tele_upd["thermal_obj_c"] = round(th_obj_in, 2)
                    if th_amb_in is not None:
                        tele_upd["thermal_amb_c"] = round(th_amb_in, 2)
                    if th_max_in is not None:
                        tele_upd["thermal_max_c"] = round(th_max_in, 2)
                    if th_dt_in is not None:
                        tele_upd["thermal_dt_c"] = round(th_dt_in, 2)
                        tele_upd["thermal_delta_water_c"] = round(th_dt_in, 2)
                    if th_sensor_in:
                        tele_upd["thermal_sensor"] = th_sensor_in
                if gcs_diag_upd:
                    tele_upd.update(gcs_diag_upd)
                latest_telemetry.update(tele_upd)
                now_ing_mono = time.monotonic()
                if is_s3_ingest:
                    last_usv_rx_mono = now_ing_mono
                    _update_node_seen_locked(
                        "esp32_s3",
                        last_seen_mono=now_ing_mono,
                        device_id=device_id if node_role != "gcs_esp32" else None,
                        ip=client_ip if node_role != "gcs_esp32" else None,
                        link_tier=link_tier,
                        rssi=rssi,
                        snr=snr,
                        temp_c=s3_temp_in,
                        heap=s3_heap_in,
                        fw=fw_in or None,
                        seq=seq,
                        src=f"CLOUD:{client_ip}",
                    )
                if is_gcs_ingest:
                    _update_node_seen_locked(
                        "esp32_gcs",
                        last_seen_mono=now_ing_mono,
                        device_id=device_id if (node_role == "gcs_esp32" or "GCS" in device_id.upper()) else None,
                        ip=client_ip,
                        link_tier=link_tier,
                        rssi=gcs_rssi_in,
                        temp_c=gcs_diag_upd.get("gcs_temp"),
                        heap=gcs_diag_upd.get("gcs_heap"),
                        fw=fw_in or None,
                        src=f"CLOUD:{client_ip}",
                        s3_online_reported=s3_online_in,
                        s3_age_s=s3_age_in,
                        tft_page=gcs_diag_upd.get("tft_page"),
                        pkt_drop=gcs_diag_upd.get("pkt_drop"),
                    )
                snap_for_csv = dict(latest_telemetry)

            if thermal_touched:
                with _thermal_cache_lock:
                    global _thermal_cache_data
                    _thermal_cache_data = None

            if gps_fix:
                check_geofence_violation(lat, lng)

            with _buoy_diag_cache_lock:
                global _buoy_diag_cache_mono, _buoy_diag_cache_data
                _buoy_diag_cache_mono = time.monotonic()
                bdiag_upd = {
                    "ok": True,
                    "ads1115": 1 if (s3_bflags & 0x80) else 0,
                    "sonar_ok": sonar_f_cm > 0,
                    "sonar_f_cm": sonar_f_cm if sonar_f_cm > 0 else 0.0,
                    "hcsr04_ok": hcsr04_ok,
                    "hcsr04_cm": hcsr04_cm if hcsr04_ok else 0.0,
                    "lidar_ok": lidar_cm > 0,
                    "lidar_cm": lidar_cm if lidar_cm > 0 else 0.0,
                    "lidar_hz": lidar_hz,
                    "lidar_rpm": lidar_rpm_val,
                    "dht_ok": dht_ok,
                    "air_temp": air_temp,
                    "air_hum": air_hum,
                    "dew_point": dew_point,
                    "hull_cond_warn": hull_cond_warn,
                    "dist_src": "FUSED" if (sonar_f_cm > 0 and lidar_cm > 0) else ("LIDAR" if lidar_cm > 0 else ("SONAR" if sonar_f_cm > 0 else "NONE")),
                }
                if lidar_pwm_in is not None:
                    bdiag_upd["lidar_pwm"] = lidar_pwm_in
                if s3_temp_in is not None:
                    bdiag_upd["s3_temp"] = round(s3_temp_in, 2)
                if s3_heap_in is not None:
                    bdiag_upd["s3_heap"] = s3_heap_in
                if fw_in:
                    bdiag_upd["fw"] = fw_in
                if winch_mode_val is not None:
                    bdiag_upd["winch_mode"] = winch_mode_val
                if thermal_touched:
                    bdiag_upd["has_thermal"] = bool(has_thermal_in)
                    if th_obj_in is not None:
                        bdiag_upd["thermal_obj_c"] = round(th_obj_in, 2)
                    if th_amb_in is not None:
                        bdiag_upd["thermal_amb_c"] = round(th_amb_in, 2)
                    if th_max_in is not None:
                        bdiag_upd["thermal_max_c"] = round(th_max_in, 2)
                    if th_dt_in is not None:
                        bdiag_upd["thermal_dt_c"] = round(th_dt_in, 2)
                        bdiag_upd["thermal_delta_water_c"] = round(th_dt_in, 2)
                    if th_sensor_in:
                        bdiag_upd["thermal_sensor"] = th_sensor_in
                _buoy_diag_cache_data.update(bdiag_upd)

            append_offline_csv(snap_for_csv, f"CLOUD-{device_id}")
            db_rows = cloud_db.record_telemetry(
                {**snap_for_csv, "vn_wqi": wqi, "sonar_f_cm": sonar_f_cm, "lidar_cm": lidar_cm, "ads1115": bool(s3_bflags & 0x80)},
                device_id=device_id, client_ip=client_ip, pollution_sev=poll_sev,
            )
            with _ingest_lock:
                global _ingest_last_alert_mono
                _ingest_rx_count += 1
                _ingest_last_mono = time.monotonic()
                now_alert_m = _ingest_last_mono
                can_alert = (now_alert_m - _ingest_last_alert_mono) >= 30.0
                if can_alert:
                    reasons = evaluate_emergency_conditions({**snap_for_csv, "online": True})
                    dc_url = (load_gcs_config().get("discord") or "").strip()
                    if reasons and is_valid_discord_webhook(dc_url):
                        _ingest_last_alert_mono = now_alert_m
                        threading.Thread(
                            target=send_discord_webhook_py,
                            args=(snap_for_csv,),
                            kwargs={"mode": "alert", "webhook_url": dc_url, "emergency_reasons": reasons},
                            daemon=True,
                        ).start()

            ack_in = req_data.get("ack_ids")
            if isinstance(ack_in, list) and ack_in:
                try:
                    cloud_db.ack_commands([str(x) for x in ack_in[:32]])
                except Exception:
                    pass
            try:
                cloud_db.update_shadow_reported(
                    device_id,
                    {
                        "ph": round(ph, 2),
                        "dep": round(dep, 2),
                        "bat": round(bat, 2),
                        "wqi": int(round(wqi)),
                        "qcvn": qcvn_lbl,
                        "lidar_pwm": lidar_pwm_in,
                    },
                )
            except Exception:
                pass
            if is_s3_ingest:
                try:
                    fleet_manager.update_buoy(
                        device_id, lat=lat, lng=lng, bat=bat, wqi=wqi, qcvn=qcvn_lbl, rssi=rssi or 0
                    )
                except Exception:
                    pass
            if is_s3_ingest or is_gcs_ingest:
                pending_cmds, pending_cmd_ids = drain_cloud_pending_cmds_with_ids()
                if pending_cmd_ids:
                    try:
                        cloud_db.mark_commands_delivered(pending_cmd_ids)
                    except Exception:
                        pass
            else:
                pending_cmds, pending_cmd_ids = [], []
            self._send_json(200, {
                "ok": True,
                "vn_wqi": int(round(wqi)),
                "qcvn": qcvn_lbl,
                "pollution_sev": poll_sev,
                "pollution_grade": poll_grade,
                "db_rows": db_rows,
                "pending_cmds": pending_cmds,
                "pending_cmd_ids": pending_cmd_ids,
                "nodes": build_nodes_snapshot(),
            })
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
            for k in ("url", "discord", "ssid", "wifi_pass", "firebase_rtdb_url"):
                if k in req_data and req_data[k] is not None:
                    val = _sanitize_wifi_field(str(req_data[k])) if k in ("ssid", "wifi_pass") else sanitize_serial_line(str(req_data[k]))
                    if k == "url" and val and not val.startswith("https://"):
                        self._send_json(400, {"ok": False, "err": "url must start with https://"})
                        return
                    if k == "firebase_rtdb_url" and val and not (
                        val.startswith("https://") and (".firebasedatabase.app" in val or ".firebaseio.com" in val)
                    ):
                        self._send_json(400, {"ok": False, "err": "Invalid Firebase RTDB URL"})
                        return
                    if k == "discord" and val and not (
                        val.startswith("https://discord.com/api/webhooks/")
                        or val.startswith("https://discordapp.com/api/webhooks/")
                    ):
                        self._send_json(400, {"ok": False, "err": "Invalid Discord webhook URL"})
                        return
                    cfg[k] = val[:512]
            save_gcs_config(cfg)
            dispatched = []
            if "url" in req_data and cfg.get("url"):
                cmd_u = f"SYNC_URL:{cfg['url']}"
                enqueue_serial_cmd(cmd_u)
                dispatched.append(cmd_u)
            if "discord" in req_data:
                cmd_d = f"DC_URL:{cfg.get('discord', '')}"
                enqueue_serial_cmd(cmd_d)
                dispatched.append(cmd_d)
            if "ssid" in req_data and cfg.get("ssid"):
                clean_ssid = _sanitize_wifi_field(cfg["ssid"])
                clean_pass = _sanitize_wifi_field(cfg.get("wifi_pass", ""))
                if clean_ssid:
                    cmd_w = f"WIFI_SET:{clean_ssid},{clean_pass}"
                    enqueue_serial_cmd(cmd_w)
                    dispatched.append("WIFI_SET:" + clean_ssid)
            self._send_json(200, {"ok": True, "dispatched": dispatched})
            return

        elif path == "/api/sync_modules":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            cfg = load_gcs_config()
            dispatched = []
            if cfg.get("url") and str(cfg["url"]).startswith("https://"):
                cmd_u = f"SYNC_URL:{cfg['url']}"
                enqueue_serial_cmd(cmd_u)
                dispatched.append("SYNC_URL")
            if cfg.get("discord") and is_valid_discord_webhook(cfg.get("discord", "")):
                cmd_d = f"DC_URL:{cfg['discord']}"
                enqueue_serial_cmd(cmd_d)
                dispatched.append("DC_URL")
            if cfg.get("ssid"):
                clean_ssid = _sanitize_wifi_field(cfg["ssid"])
                clean_pass = _sanitize_wifi_field(cfg.get("wifi_pass", ""))
                if clean_ssid:
                    cmd_w = f"WIFI_SET:{clean_ssid},{clean_pass}"
                    enqueue_serial_cmd(cmd_w)
                    dispatched.append(f"WIFI_SET:{clean_ssid}")
            self._send_json(200, {"ok": True, "dispatched": dispatched})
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
                if ":" not in tail_part:
                    self._send_json(400, {"ok": False, "err": "Malformed HMAC trailer"})
                    return
                seq_part, sig_part = tail_part.split(":", 1)
                with _cmd_hmac_lock:
                    if not verify_hmac_command(cmd_part, seq_part, sig_part, last_seq=_cmd_last_seq):
                        self._send_json(403, {"ok": False, "err": "Invalid or replayed HMAC signature"})
                        return
                    _cmd_last_seq = safe_int(seq_part, _cmd_last_seq)
                    _save_hmac_seq(_cmd_last_seq)
                    seq_resp = _cmd_last_seq
                out_cmd = sanitize_serial_line(cmd_part) if is_truthy(req_data.get("unwrap")) else sanitize_serial_line(packet_raw)
                enq = 1 if (out_cmd and enqueue_serial_cmd(out_cmd)) else 0
                c_ids = []
                if enq:
                    is_estop = cmd_part.strip() == "CMD:0,90,8"
                    c_id = ""
                    try:
                        c_id = cloud_db.record_command_queued(out_cmd, priority=is_estop)
                    except Exception:
                        c_id = ""
                    enqueue_cloud_cmd(out_cmd, priority=is_estop, cmd_id=c_id)
                    if c_id:
                        c_ids.append(c_id)
                self._send_json(200, {"ok": True, "enqueued": enq, "cmds": [out_cmd] if enq else [], "cmd_ids": c_ids, "seq": seq_resp})
                return

            cmds_to_send = self._translate_query_cmds(query)
            if not cmds_to_send and "cmd" in req_data and req_data["cmd"] is not None:
                c_raw = sanitize_serial_line(str(req_data["cmd"]))
                if c_raw:
                    if not _is_allowed_raw_cmd(c_raw):
                        self._send_json(400, {"ok": False, "err": "Disallowed raw cmd prefix"})
                        return
                    cmds_to_send.append(c_raw)
            if not cmds_to_send:
                self._send_json(400, {"ok": False, "err": "No command specified"})
                return
            if len(cmds_to_send) != 1:
                self._send_json(400, {"ok": False, "err": "HMAC commands must bind to exactly 1 command"})
                return

            seq_raw = req_data.get("seq", req_data.get("hmac_seq", (query.get("seq") or query.get("hmac_seq") or [0])[0]))
            sig_raw = str(req_data.get("sig", req_data.get("hmac_sig", (query.get("sig") or query.get("hmac_sig") or [""])[0])) or "").strip()
            target_cmd = sanitize_serial_line(cmds_to_send[0])
            explicit_cmd = sanitize_serial_line(str(req_data.get("cmd") or "")) if ("cmd" in req_data and req_data["cmd"] is not None) else ""
            if explicit_cmd and explicit_cmd != target_cmd:
                self._send_json(400, {"ok": False, "err": "HMAC cmd mismatch"})
                return
            with _cmd_hmac_lock:
                if not verify_hmac_command(target_cmd, seq_raw, sig_raw, last_seq=_cmd_last_seq):
                    self._send_json(403, {"ok": False, "err": "Invalid or replayed HMAC signature"})
                    return
                _cmd_last_seq = safe_int(seq_raw, _cmd_last_seq)
                _save_hmac_seq(_cmd_last_seq)
                seq_used = _cmd_last_seq

            forward_signed = is_truthy(req_data.get("forward_signed"))
            clean_cmds = []
            cmd_ids = []
            enqueued = 0
            for c_str in cmds_to_send:
                out_c = sign_hmac_command(c_str, seq_used) if forward_signed else sanitize_serial_line(c_str)
                is_estop = c_str == "CMD:0,90,8"
                ok_enq = enqueue_priority_estop(out_c) if is_estop else (bool(out_c) and enqueue_serial_cmd(out_c))
                if ok_enq:
                    c_id = ""
                    try:
                        c_id = cloud_db.record_command_queued(out_c, priority=is_estop)
                    except Exception:
                        c_id = ""
                    enqueue_cloud_cmd(out_c, priority=is_estop, cmd_id=c_id)
                    enqueued += 1
                    clean_cmds.append(out_c)
                    if c_id:
                        cmd_ids.append(c_id)
            self._send_json(200, {"ok": True, "enqueued": enqueued, "cmds": clean_cmds, "cmd_ids": cmd_ids, "seq": seq_used})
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
                cmds = ["WP_CLEAR"] + [f"WP_ADD:{wp['lat']:.6f},{wp['lng']:.6f}" for wp in waypoints] + ["WP_START"]
                for c_str in cmds:
                    if enqueue_serial_cmd(c_str):
                        enqueued += 1
                    else:
                        break
            self._send_json(200, {"ok": True, "waypoints": waypoints, "count": len(waypoints), "enqueued": enqueued})
            return

        elif path == "/api/demo_showcase":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            sc = req_data.get("scenario", "off")
            rain_v = req_data.get("rain_mm_h", None)
            try:
                state = showcase_sim.set_scenario(sc, rain_mm_h=rain_v)
            except ValueError as exc:
                self._send_json(400, {"ok": False, "err": str(exc)})
                return
            self._send_json(200, {"ok": True, **state})
            return

        elif path == "/api/field_notes":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            snap = build_telemetry_snapshot()
            payload = dict(req_data)
            if "lat" not in payload:
                payload["lat"] = snap.get("lat", 0.0)
            if "lng" not in payload:
                payload["lng"] = snap.get("lng", 0.0)
            saved = append_field_note(payload)
            self._send_json(200, {"ok": True, "note": saved})
            return

        elif path == "/api/lidar_pwm":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            val = safe_int(req_data.get("val", (query.get("val") or ["180"])[0]), 180, 0, 255)
            self._send_json(200, _forward_lidar_pwm(val))
            return

        elif path == "/api/cam_control":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            var_name = str(req_data.get("var", (query.get("var") or [""])[0]) or "").strip().lower()
            allowed_vars = {"led", "auto_flash", "underwater", "ai_snap", "framesize", "quality", "speed_preset", "person_thresh"}
            if var_name not in allowed_vars:
                self._send_json(400, {"ok": False, "err": "Unsupported camera var"})
                return
            val_int = safe_int(req_data.get("val", (query.get("val") or ["0"])[0]), 0, 0, 255)
            cam_cfg = load_cam_config()
            base_src = str(cam_cfg.get("snapshot_url") or cam_cfg.get("stream_url") or "http://192.168.4.20/capture").strip()
            parsed_cam = urllib.parse.urlparse(base_src)
            cam_host = parsed_cam.hostname or "192.168.4.20"
            cam_port = parsed_cam.port
            if cam_port in (81, None):
                ctrl_url = f"http://{cam_host}/control?var={urllib.parse.quote(var_name)}&val={val_int}"
            else:
                ctrl_url = f"http://{cam_host}:{cam_port}/control?var={urllib.parse.quote(var_name)}&val={val_int}"
            if not is_valid_camera_url(ctrl_url):
                self._send_json(400, {"ok": False, "err": "Invalid or blocked camera control URL"})
                return
            try:
                creq = urllib.request.Request(
                    ctrl_url,
                    data=b"",
                    headers={"User-Agent": "USV-CAM-CTRL/1.0", "X-GCS-Token": GCS_ADMIN_TOKEN},
                    method="POST",
                )
                with _cam_opener.open(creq, timeout=1.5) as resp:
                    body_txt = resp.read(2048).decode("utf-8", errors="replace")
                self._send_json(200, {"ok": True, "var": var_name, "val": val_int, "cam_reply": body_txt})
            except Exception as exc:
                self._send_json(502, {"ok": False, "var": var_name, "val": val_int, "err": f"ESP32-CAM offline: {exc}"})
            return

        elif path == "/api/ai_dataset/label":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            label_name = str(req_data.get("label", (query.get("label") or [""])[0]) or "").strip().lower()
            if label_name not in ("person", "background"):
                self._send_json(400, {"ok": False, "err": "label phải là 'person' hoặc 'background'"})
                return
            src_mode = str(req_data.get("source", (query.get("source") or ["latest"])[0]) or "latest").strip().lower()
            if src_mode != "latest":
                self._send_json(400, {"ok": False, "err": "JSON mode chỉ hỗ trợ source='latest' (hoặc upload image/jpeg)"})
                return
            with _cam_upload_lock:
                jpg_bytes = _cam_latest_jpeg
            if not jpg_bytes:
                fallback_path = os.path.join(DATA_DIR, "cam_latest.jpg")
                if os.path.exists(fallback_path):
                    try:
                        with open(fallback_path, "rb") as ffh:
                            jpg_bytes = ffh.read(512 * 1024 + 1)
                    except OSError:
                        jpg_bytes = b""
            if not jpg_bytes or len(jpg_bytes) < 128 or not jpg_bytes.startswith(b"\xff\xd8"):
                self._send_json(404, {"ok": False, "err": "Chưa có khung hình JPEG hợp lệ từ ESP32-CAM"})
                return
            try:
                saved_info = _save_dataset_jpeg(label_name, jpg_bytes)
                self._send_json(200, {"ok": True, "label": label_name, **saved_info})
            except OSError as exc:
                self._send_json(500, {"ok": False, "err": f"Không lưu được ảnh mẫu: {exc}"})
            return

        elif path == "/api/ai_train":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            mode = str(req_data.get("mode", (query.get("mode") or ["synthetic"])[0]) or "synthetic").strip().lower()
            if mode not in ("synthetic", "real", "mixed"):
                self._send_json(400, {"ok": False, "err": "mode phải là 'synthetic', 'real' hoặc 'mixed'"})
                return
            epochs = safe_int(req_data.get("epochs", (query.get("epochs") or ["32"])[0]), 32, 5, 80)
            synth_count = safe_int(req_data.get("synth_count", (query.get("synth_count") or ["1800"])[0]), 1800, 120, 5000)
            counts = _get_ai_dataset_counts()
            if mode in ("real", "mixed") and (counts["person"] < 10 or counts["background"] < 10):
                self._send_json(
                    400,
                    {
                        "ok": False,
                        "err": f"Cần tối thiểu 10 ảnh mỗi lớp (hiện có person={counts['person']}, background={counts['background']})",
                        "dataset": counts,
                    },
                )
                return
            ok_start, msg_start = _start_ai_train_job(mode, epochs, synth_count)
            if not ok_start:
                status_code = 409 if "chay nen" in msg_start else 500
                self._send_json(status_code, {"ok": False, "err": msg_start})
                return
            self._send_json(202, {"ok": True, "status": "started", "mode": mode, "epochs": epochs, "synth_count": synth_count})
            return

        elif path == "/api/shadow/desired":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            dev_id = sanitize_serial_line(str(req_data.get("device_id") or "USV-S3-01")) or "USV-S3-01"
            desired_in = req_data.get("desired") if isinstance(req_data.get("desired"), dict) else req_data
            shadow = cloud_db.update_shadow_desired(dev_id, desired_in)
            if isinstance(desired_in, dict):
                if is_truthy(desired_in.get("estop")):
                    enqueue_priority_estop("CMD:0,90,8")
                    c_id = cloud_db.record_command_queued("CMD:0,90,8", device_id=dev_id, priority=True)
                    enqueue_cloud_cmd("CMD:0,90,8", priority=True, cmd_id=c_id)
                elif is_truthy(desired_in.get("rth")):
                    enqueue_serial_cmd("CMD:0,90,10")
                    c_id = cloud_db.record_command_queued("CMD:0,90,10", device_id=dev_id, priority=False)
                    enqueue_cloud_cmd("CMD:0,90,10", priority=False, cmd_id=c_id)
            self._send_json(200, {"ok": True, "shadow": shadow})
            return

        elif path == "/api/shadow/ack":
            if not self._is_ingest_authorized():
                return
            ack_ids = req_data.get("ack_ids") if isinstance(req_data.get("ack_ids"), list) else []
            acked = cloud_db.ack_commands([str(x) for x in ack_ids[:32]])
            self._send_json(200, {"ok": True, "acked": acked})
            return

        elif path == "/api/calibration/nist":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            audit = hai.evaluate_nist_calibration(
                ph_points=req_data.get("ph_points"),
                ec_std_uscm=safe_float(req_data.get("ec_std_uscm"), 1413.0),
                ec_meas_uscm=safe_float(req_data.get("ec_meas_uscm"), None) if req_data.get("ec_meas_uscm") is not None else None,
                temp_c=safe_float(req_data.get("temp_c"), 25.0),
                ntu_points=req_data.get("ntu_points"),
                ph_opamp_gain=safe_float(req_data.get("ph_opamp_gain"), 3.0426),
            )
            atomic_write_json(CALIBRATION_AUDIT_PATH, audit)
            self._send_json(200, audit)
            return

        elif path == "/api/fleet/voronoi_plan":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            poly = req_data.get("polygon") or []
            n_buoys = safe_int(req_data.get("n_buoys", 2), 2, 1, 5)
            self._send_json(200, cloud_ops.partition_polygon_for_fleet(poly, n_buoys=n_buoys))
            return

        elif path == "/api/incidents/ack":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            inc_id = str(req_data.get("id") or "").strip()
            self._send_json(200, {"ok": incident_escalator.ack_incident(inc_id), "id": inc_id})
            return

        elif path == "/api/ota/register":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            entry = ota_registry.register_release(
                role=str(req_data.get("role") or "usv_buoy"),
                version=str(req_data.get("version") or "7.0.0"),
                sha256_hex=str(req_data.get("sha256") or ""),
                url=str(req_data.get("url") or ""),
                signature=str(req_data.get("ed25519_sig") or ""),
                min_bat_pct=safe_int(req_data.get("min_bat_pct", 60), 60, 20, 100),
            )
            self._send_json(200, {"ok": True, "release": entry})
            return

        elif path == "/api/devices/registry":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            action = str(req_data.get("action") or "register").strip().lower()
            dev_id = sanitize_serial_line(str(req_data.get("device_id") or ""))
            if not dev_id:
                self._send_json(400, {"ok": False, "err": "device_id required"})
                return
            if action == "revoke":
                ok_rev = device_registry.revoke_device(dev_id)
                self._send_json(200, {"ok": ok_rev, "device_id": dev_id, "revoked": ok_rev})
            else:
                rec = device_registry.register_device(
                    dev_id,
                    role=str(req_data.get("role") or "buoy"),
                    key=req_data.get("key"),
                )
                self._send_json(200, {"ok": True, "device": rec})
            return

        elif path == "/api/science/bathymetry_dod":
            cur_pts = req_data.get("current_points") or []
            base_pts = req_data.get("baseline_points")
            cell_a = safe_float(req_data.get("cell_area_m2"), 4.0, 0.25, 1000.0)
            self._send_json(200, hai.compute_bathymetry_volume_dod(cur_pts, base_pts, cell_area_m2=cell_a))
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
        global _sse_clients_count
        url_parts = urllib.parse.urlparse(self.path)
        path = url_parts.path

        # ---------------- v7.2 Operations Center ----------------
        if path == "/metrics":
            self._send_text(200, "text/plain; version=0.0.4; charset=utf-8", build_metrics_snapshot_text())
            return

        if path in ("/api/ops/status", "/api/ops/audit", "/api/ops/backups"):
            if not _api_rate_limiter.allow(self.client_address[0]):
                self._send_json(429, {"ok": False, "err": "Qua nhieu yeu cau"})
                return
            if not self._is_authorized():
                return
            if path == "/api/ops/audit":
                q = urllib.parse.parse_qs(url_parts.query)
                limit = safe_int((q.get("limit") or ["100"])[0], 100)
                self._send_json(200, {"ok": True, "entries": audit_log.tail(limit), "stats": audit_log.stats()})
                return
            if path == "/api/ops/backups":
                self._send_json(200, {"ok": True, "backups": backup_mgr.list_backups(), "keep": backup_mgr.keep})
                return
            self._send_json(200, build_ops_status_payload())
            return

        if path == "/api/ops/backup_file":
            if not _api_rate_limiter.allow(self.client_address[0]):
                self._send_json(429, {"ok": False, "err": "Qua nhieu yeu cau"})
                return
            if not self._is_authorized():
                return
            q = urllib.parse.parse_qs(url_parts.query)
            nm = os.path.basename((q.get("name") or [""])[0])
            blob = backup_mgr.open_backup(nm)
            if blob is None:
                self._send_json(404, {"ok": False, "err": "Khong tim thay ban sao luu"})
                return
            audit_log.write("backup_download", actor=_ops_actor(self), ip=self.client_address[0],
                            ok=True, name=nm, bytes=len(blob))
            self._send_download("application/zip", nm, blob)
            return

        if path == "/api/telemetry":
            query = urllib.parse.parse_qs(url_parts.query)
            self._send_json(200, build_synced_telemetry_snapshot(query))
            return

        elif path == "/api/diag":
            snap = build_synced_telemetry_snapshot()
            hw_snap = build_telemetry_snapshot()
            cfg = load_gcs_config()
            w_cfg = load_buoy_wifi_config()
            with telemetry_lock:
                rx_mono = last_usv_rx_mono
                raw_cnt = len(raw_lines_buffer)
            s_port = str(snap.get("port", "") or "")
            rx_age = round(max(0.0, time.monotonic() - rx_mono), 1) if rx_mono > 0 else None
            dc_cfg = is_valid_discord_webhook(cfg.get("discord", ""))
            gs_cfg = bool(cfg.get("url", "").startswith("https://"))
            is_buoy_up = bool(hw_snap.get("online", False) or hw_snap.get("wifi_buoy_online", False))
            bdiag = _fetch_buoy_diag_snapshot(max_age_s=1.0) if is_buoy_up else {}
            ads_flag = bool(hw_snap.get("online", False)) and bool(int(hw_snap.get("s3_bflags", 0) or 0) & 0x80)
            ads_active = bool(bdiag.get("ads1115", 0)) or ads_flag
            sonar_ok = bool(is_buoy_up and (bdiag.get("sonar_ok", False) or hw_snap.get("sonar_ok", False)))
            lidar_ok = bool(is_buoy_up and (bdiag.get("lidar_ok", False) or safe_float(hw_snap.get("lidar_cm"), -1.0) > 0))
            hcsr04_ok = bool(is_buoy_up and (bdiag.get("hcsr04_ok", False) or hw_snap.get("hcsr04_ok", False)))
            dht_ok = bool(is_buoy_up and (bdiag.get("dht_ok", False) or hw_snap.get("dht_ok", False)))
            db_sum = cloud_db.get_db_summary()
            with _ingest_lock:
                ing_cnt = _ingest_rx_count
            with _cam_upload_lock:
                c_ts = _cam_latest_meta["ts_mono"]
                cam_online = bool(c_ts > 0 and (time.monotonic() - c_ts) <= 30.0)
                cam_frames_rx = int(_cam_latest_meta["frames_rx"])
                cam_ai_diag = dict(_cam_latest_meta.get("ai") or {})
            ads_mv_diag = bdiag.get("ads_mv") if isinstance(bdiag.get("ads_mv"), list) else hw_snap.get("ads_mv", [])
            ads_span_diag = bdiag.get("ads_span_mv") if isinstance(bdiag.get("ads_span_mv"), list) else hw_snap.get("ads_span_mv", [])
            lidar_hz_out = safe_float(bdiag.get("lidar_hz") or hw_snap.get("lidar_hz"), 0.0) if is_buoy_up else 0.0
            lidar_rpm_out = safe_int(bdiag.get("lidar_rpm") or hw_snap.get("lidar_rpm"), 0) if is_buoy_up else 0
            if lidar_rpm_out == 0 and lidar_hz_out > 0.2:
                lidar_rpm_out = int(round(lidar_hz_out * 60.0))
            raw_snd_diag = bdiag.get("sound_spd_ms") if bdiag.get("sound_spd_ms") is not None else hw_snap.get("sound_spd_ms")
            crc_ok_n = int(snap.get("crc_ok", 0) or 0)
            pkt_drop_n = int(hw_snap.get("pkt_drop", 0) or 0)
            if (crc_ok_n + pkt_drop_n) > 0:
                pdr_pct = round(100.0 * crc_ok_n / (crc_ok_n + pkt_drop_n), 1)
                if pdr_pct >= 95.0:
                    rf_health = "EXCELLENT"
                elif pdr_pct >= 85.0:
                    rf_health = "GOOD"
                elif pdr_pct >= 65.0:
                    rf_health = "DEGRADED"
                else:
                    rf_health = "CRITICAL"
            else:
                pdr_pct = None
                rf_health = "STANDBY"
            self._send_json(200, {
                "ok": True,
                "fw": FW_VERSION,
                "online": snap.get("online", False),
                "is_demo": snap.get("is_demo", False),
                "demo_scenario": snap.get("demo_scenario", "off"),
                "link_tier": snap.get("link_tier", "LORA_RF"),
                "link_mode": snap.get("link_mode", "LORA/4G"),
                "ho_cnt": snap.get("ho_cnt", 0),
                "serial_port": s_port,
                "com_port": s_port,
                "pdr_pct": pdr_pct,
                "rf_health": rf_health,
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
                "ads1115": ads_active,
                "ads_mv": ads_mv_diag if isinstance(ads_mv_diag, list) else [],
                "ads_span_mv": ads_span_diag if isinstance(ads_span_diag, list) else [],
                "ads_mask": safe_int(bdiag.get("ads_mask") if bdiag else hw_snap.get("ads_mask"), 0),
                "sonar_f_cm": safe_float(bdiag.get("sonar_f_cm") if bdiag.get("sonar_ok") else hw_snap.get("sonar_f_cm"), -1.0) if sonar_ok else -1.0,
                "sonar_ok": sonar_ok,
                "hcsr04_cm": safe_float(bdiag.get("hcsr04_cm") if bdiag.get("hcsr04_ok") else hw_snap.get("hcsr04_cm"), -1.0) if hcsr04_ok else -1.0,
                "hcsr04_ok": hcsr04_ok,
                "rear_obs_stop": bool(bdiag.get("rear_obs_stop", hw_snap.get("rear_obs_stop", False))) if is_buoy_up else False,
                "lidar_cm": safe_float(bdiag.get("lidar_cm") if bdiag.get("lidar_ok") else hw_snap.get("lidar_cm"), -1.0) if lidar_ok else -1.0,
                "lidar_ok": lidar_ok,
                "lidar_hz": lidar_hz_out,
                "lidar_rpm": lidar_rpm_out,
                "lidar_pwm": safe_int(
                    bdiag.get("lidar_pwm") if (isinstance(bdiag, dict) and bdiag.get("lidar_pwm") is not None)
                    else (hw_snap.get("lidar_pwm") if hw_snap.get("lidar_pwm") is not None else 180),
                    180, 0, 255,
                ),
                "dht_ok": dht_ok,
                "air_temp": safe_float(bdiag.get("air_temp") if bdiag.get("dht_ok") else hw_snap.get("air_temp"), 0.0) if dht_ok else 0.0,
                "air_hum": safe_float(bdiag.get("air_hum") if bdiag.get("dht_ok") else hw_snap.get("air_hum"), 0.0) if dht_ok else 0.0,
                "dew_point": safe_float(bdiag.get("dew_point") if bdiag.get("dht_ok") else hw_snap.get("dew_point"), 0.0) if dht_ok else 0.0,
                "heat_idx": safe_float(bdiag.get("heat_idx") if bdiag.get("dht_ok") else hw_snap.get("heat_idx"), 0.0) if dht_ok else 0.0,
                "hull_cond_warn": bool(bdiag.get("hull_cond_warn", hw_snap.get("hull_cond_warn", False))) if dht_ok else False,
                "sound_spd_ms": safe_float(raw_snd_diag, None),
                "dist_src": str(bdiag.get("dist_src", "NONE")) if is_buoy_up else "NONE",
                "s3_heap": snap.get("s3_heap", 0),
                "s3_bflags": snap.get("s3_bflags", 0),
                "crc_ok": snap.get("crc_ok", 0),
                "crc_err": snap.get("crc_err", 0),
                "sim4g_trb": snap.get("sim4g_trb", None),
                "trilink": snap.get("trilink", 0),
                "has_thermal": bool(snap.get("has_thermal", False)),
                "thermal_max_c": safe_float(snap.get("thermal_max_c"), 0.0),
                "thermal_obj_c": snap.get("thermal_obj_c"),
                "thermal_amb_c": snap.get("thermal_amb_c"),
                "thermal_dt_c": snap.get("thermal_dt_c"),
                "thermal_sensor": snap.get("thermal_sensor", "NONE"),
                "tft_page": hw_snap.get("tft_page", 0),
                "gear": hw_snap.get("gear", 1),
                "auto": bool(hw_snap.get("auto", False)),
                "obs_avoid": bool(hw_snap.get("obs_avoid", False)),
                "rth": bool(hw_snap.get("rth", False)),
                "anchor": bool(hw_snap.get("anchor", False)),
                "cam_flash": bool(hw_snap.get("cam_flash", False)),
                "tft_ms": hw_snap.get("tft_ms", 0),
                "tft_max_ms": hw_snap.get("tft_max_ms", 0),
                "lora_poll_us": hw_snap.get("lora_poll_us", 0),
                "gcs_heap": hw_snap.get("gcs_heap", 0),
                "gcs_min_heap": hw_snap.get("gcs_min_heap", 0),
                "max_alloc_heap": hw_snap.get("max_alloc_heap", 0),
                "gcs_temp": hw_snap.get("gcs_temp"),
                "pkt_drop": hw_snap.get("pkt_drop", 0),
                "adr": bool(hw_snap.get("adr", True)),
                "lora_prof": hw_snap.get("lora_prof", 0),
                "bin_mode": hw_snap.get("bin_mode", 2),
                "bin_rx": hw_snap.get("bin_rx", 0),
                "lora_ready": bool(hw_snap.get("lora_ready", True if snap.get("online") else False)),
                "menu_idx": hw_snap.get("menu_idx", 0),
                "cam_auto_flash": bool(hw_snap.get("cam_auto_flash", False)),
                "cam_underwater": bool(hw_snap.get("cam_underwater", False)),
                "solar_eco": bool(hw_snap.get("solar_eco", False)),
                "lora_rec": hw_snap.get("lora_rec", 0),
                "lora_lbt": hw_snap.get("lora_lbt", 0),
                "discord_configured": dc_cfg,
                "discord_ok": snap.get("discord_ok", 0),
                "discord_last_status": snap.get("discord_last_status", 0),
                "gsheets_configured": gs_cfg,
                "cloud_db_rows": db_sum.get("total_rows", 0),
                "cloud_db_kb": db_sum.get("db_size_kb", 0.0),
                "ingest_rx_count": ing_cnt,
                "cam_online": cam_online,
                "cam_frames_rx": cam_frames_rx,
                "cam_ai": cam_ai_diag,
                "sync": {
                    "discord_configured": dc_cfg,
                    "discord_ok": snap.get("discord_ok", 0),
                    "discord_last_status": snap.get("discord_last_status", 0),
                    "gsheets_configured": gs_cfg,
                    "serial_port": s_port,
                    "wifi_buoy_online": snap.get("wifi_buoy_online", False),
                    "is_demo": snap.get("is_demo", False),
                    "demo_scenario": snap.get("demo_scenario", "off"),
                    "vn_wqi": snap.get("vn_wqi", 0),
                    "flood_level": snap.get("flood_level", "BINH_THUONG"),
                    "strat_risk": snap.get("strat_risk", "CHUA_DO"),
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
            if not SSE_STREAM_SEMAPHORE.acquire(blocking=False):
                self._send_json(503, {"ok": False, "err": "Too many concurrent SSE streams"})
                return
            with _sse_lock:
                _sse_clients_count += 1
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
                last_sync_mono = 0.0
                cached_sync = None
                last_demo_sc = None
                while True:
                    now_m = time.monotonic()
                    cur_sc = showcase_sim.scenario
                    if cached_sync is None or (now_m - last_sync_mono) >= 0.5 or cur_sc != last_demo_sc:
                        snap = build_synced_telemetry_snapshot()
                        cached_sync = {
                            k: snap.get(k)
                            for k in (
                                "vn_wqi", "vn_wqi_grade", "vn_wqi_color",
                                "quality_flag", "quality_score", "qcvn_label",
                                "strat_risk", "strat_delta_t", "strat_delta_do",
                                "flood_level", "flood_score", "sync_ts",
                            )
                        }
                        last_sync_mono = now_m
                        last_demo_sc = cur_sc
                    else:
                        snap = build_synced_telemetry_snapshot(cached_sync=cached_sync)
                    payload = json.dumps(_sanitize_json_val(snap), ensure_ascii=False, allow_nan=False)
                    self.wfile.write(f"data: {payload}\n\n".encode("utf-8"))
                    self.wfile.flush()
                    time.sleep(0.1)
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, TimeoutError, OSError):
                pass
            finally:
                with _sse_lock:
                    _sse_clients_count = max(0, _sse_clients_count - 1)
                SSE_STREAM_SEMAPHORE.release()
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
            with _ingest_lock:
                ing_cnt = int(_ingest_rx_count)
            rx_age = round(max(0.0, time.monotonic() - rx_mono), 1) if rx_mono > 0 else 0.0
            nodes = build_nodes_snapshot()
            cfg_h = load_gcs_config()
            db_path_h = str(getattr(cloud_db, "DB_PATH", "") or "")
            try:
                db_mb = round(os.path.getsize(db_path_h) / (1024.0 * 1024.0), 2) if db_path_h and os.path.exists(db_path_h) else 0.0
            except Exception:
                db_mb = 0.0
            with telemetry_lock:
                dc_status_h = safe_int(latest_telemetry.get("discord_last_status"), 0)
            self._send_json(200, {
                "ok": True,
                "pid": os.getpid(),
                "cloud_only": is_cloud_only_mode(),
                "uptime_s": round(max(0.0, time.monotonic() - _server_start_mono), 1),
                "threads": threading.active_count(),
                "rss_mb": _get_process_rss_mb(),
                "serial_rx_age_s": rx_age,
                "ingest_rx_count": ing_cnt,
                "queue_len": cmd_queue.qsize(),
                "cloud_cmd_queue_len": get_cloud_cmd_queue_len(),
                "nodes": {
                    k: {
                        "online": bool((nodes.get(k) or {}).get("online")),
                        "status": (nodes.get(k) or {}).get("status"),
                        "age_s": (nodes.get(k) or {}).get("age_s"),
                    }
                    for k in ("esp32_s3", "esp32_gcs", "esp32_cam")
                },
                "discord_configured": is_valid_discord_webhook((cfg_h.get("discord") or "").strip()),
                "discord_last_status": dc_status_h,
                "db_size_mb": db_mb,
                "db_retention_days": safe_int(os.environ.get("GCS_DB_RETENTION_DAYS", "30"), 30),
                "offline_alert_min": safe_int(os.environ.get("GCS_OFFLINE_ALERT_MIN", "15"), 15),
            })
            return

        elif path == "/api/cloud_cmds":
            if not self._is_ingest_authorized():
                return
            p_cmds, p_ids = drain_cloud_pending_cmds_with_ids()
            if p_ids:
                try:
                    cloud_db.mark_commands_delivered(p_ids)
                except Exception:
                    pass
            self._send_json(200, {"ok": True, "pending_cmds": p_cmds, "pending_cmd_ids": p_ids})
            return

        elif path == "/api/nodes":
            self._send_json(200, {"ok": True, "ts": time.time(), **build_nodes_snapshot()})
            return

        elif path == "/api/auth_status":
            self._send_json(200, {"ok": True, "authenticated": bool(self._check_auth_quiet())})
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
            status_obj = {"ok": True, "status": "IDLE", "total_checks": 0, "issues_detected": 0, "issues_healed": 0, "recent_incidents": []}
            if os.path.exists(HEALER_STATUS_PATH):
                try:
                    with open(HEALER_STATUS_PATH, "r", encoding="utf-8") as hf:
                        loaded = json.load(hf)
                    if isinstance(loaded, dict):
                        status_obj = loaded
                except Exception:
                    pass
            status_obj.setdefault("ok", True)
            self._send_json(200, status_obj)
            return

        elif path == "/api/config":
            if not self._is_authorized():
                return
            cfg = load_gcs_config()
            out = dict(cfg)
            if out.get("wifi_pass"):
                out["wifi_pass"] = "***"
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
            self._send_json(200, {"ok": True, "lines": lines_out, "max_id": max_id})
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

        elif path == "/api/server_status":
            db_sum = cloud_db.get_db_summary()
            with _cam_upload_lock:
                cam_ts = _cam_latest_meta["ts_mono"]
                cam_age = round(max(0.0, time.monotonic() - cam_ts), 1) if cam_ts > 0 else None
                cam_info = {
                    "online": bool(cam_ts > 0 and cam_age <= 30.0),
                    "age_s": cam_age,
                    "frames_rx": _cam_latest_meta["frames_rx"],
                    "size_bytes": _cam_latest_meta["size_bytes"],
                    "source_ip": _cam_latest_meta["source_ip"],
                    "ai": dict(_cam_latest_meta.get("ai") or {}),
                }
            with _ingest_lock:
                ing_cnt = _ingest_rx_count
                ing_age = round(max(0.0, time.monotonic() - _ingest_last_mono), 1) if _ingest_last_mono > 0 else None
            self._send_json(200, {
                "ok": True,
                "uptime_s": int(max(0, time.monotonic() - _server_start_mono)),
                "ingest_rx_count": ing_cnt,
                "ingest_age_s": ing_age,
                "db": db_sum,
                "cam": cam_info,
                "endpoints": {
                    "ingest": "/api/ingest",
                    "cam_upload": "/api/cam_upload",
                    "pollution_map": "/api/pollution_map",
                    "lidar_scan": "/api/lidar_scan",
                },
            })
            return

        elif path == "/api/cam/status":
            with _cam_upload_lock:
                cam_ts = _cam_latest_meta["ts_mono"]
                cam_age = round(max(0.0, time.monotonic() - cam_ts), 1) if cam_ts > 0 else None
                cam_online = bool(cam_ts > 0 and cam_age <= 30.0)
                resp_obj = {
                    "ok": True,
                    "online": cam_online,
                    "age_s": cam_age,
                    "frames_rx": _cam_latest_meta["frames_rx"],
                    "size_bytes": _cam_latest_meta["size_bytes"],
                    "source_ip": _cam_latest_meta["source_ip"],
                    "latest_url": "/api/cam/latest.jpg",
                    "ai": dict(_cam_latest_meta.get("ai") or {}),
                }
            self._send_json(200, resp_obj)
            return

        elif path == "/api/ai_model_status":
            with _ai_train_lock:
                train_snap = {
                    "running": _ai_train_state["running"],
                    "pid": _ai_train_state["pid"],
                    "started_at": _ai_train_state["started_at"],
                    "finished_at": _ai_train_state["finished_at"],
                    "returncode": _ai_train_state["returncode"],
                    "mode": _ai_train_state["mode"],
                    "epochs": _ai_train_state["epochs"],
                    "log_tail": list(_ai_train_state["log_tail"]),
                    "last_err": _ai_train_state["last_err"],
                }
            self._send_json(200, {
                "ok": True,
                "report": _load_person_tinyml_report(),
                "dataset": _get_ai_dataset_counts(),
                "train": train_snap,
            })
            return

        elif path == "/api/cam/latest.jpg":
            with _cam_upload_lock:
                jpg_bytes = _cam_latest_jpeg
                cam_ts = _cam_latest_meta["ts_mono"]
            if not jpg_bytes or cam_ts <= 0 or (time.monotonic() - cam_ts) > 120.0:
                self._send_json(404, {"ok": False, "err": "Chưa có khung hình mới từ ESP32-CAM"})
                return
            self.send_response(200)
            self.send_header("Content-Type", "image/jpeg")
            self.send_header("Cache-Control", "no-store, no-cache, must-revalidate")
            self.send_header("Content-Length", str(len(jpg_bytes)))
            self.send_cors_headers()
            self.end_headers()
            self.wfile.write(jpg_bytes)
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
            self.close_connection = True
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

        elif path == "/api/lidar_scan":
            self._send_json(200, _fetch_live_lidar_scan())
            return

        elif path == "/api/pollution_map":
            qs = urllib.parse.parse_qs(url_parts.query)
            metric = str((qs.get("metric") or ["composite"])[0] or "composite")
            self._send_json(200, _build_pollution_map_payload(metric=metric, query=qs))
            return

        elif path == "/api/lidar_pwm":
            with telemetry_lock:
                cur_pwm = safe_int(latest_telemetry.get("lidar_pwm"), 180, 0, 255)
            self._send_json(200, {"ok": True, "pwm": cur_pwm, "lidar_pwm": cur_pwm, "readonly": True})
            return

        elif path == "/api/cloud_export_csv":
            qs = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(qs):
                return
            try:
                lim = int((qs.get("limit") or ["5000"])[0])
            except ValueError:
                lim = 5000
            raw_csv = cloud_db.export_csv_bytes(limit=lim)
            self.send_response(200)
            self.send_header("Content-Type", "text/csv; charset=utf-8")
            self.send_header("Content-Disposition", 'attachment; filename="usv_cloud_telemetry.csv"')
            self.send_header("Content-Length", str(len(raw_csv)))
            self.send_cors_headers()
            self.end_headers()
            self.wfile.write(raw_csv)
            return

        elif path == "/api/lidar_export_csv":
            qs = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(qs):
                return
            snap = _fetch_live_lidar_scan()
            usv = snap.get("usv") or {}
            lines = ["lat,lng,hdg,roll,pitch,angle_deg,dist_mm,x_m,z_m,intensity"]
            for pt in snap.get("points") or []:
                if not isinstance(pt, (list, tuple)) or len(pt) < 2:
                    continue
                ang = safe_float(pt[0], 0.0)
                mm = safe_int(pt[1], 0)
                if mm <= 0:
                    continue
                inten = safe_int(pt[2], 0) if len(pt) > 2 else 0
                rad = math.radians(ang)
                rm = mm / 1000.0
                lines.append(
                    f"{safe_float(usv.get('lat'), 0.0):.6f},{safe_float(usv.get('lng'), 0.0):.6f},"
                    f"{safe_float(usv.get('hdg'), 0.0):.1f},{safe_float(usv.get('roll'), 0.0):.1f},{safe_float(usv.get('pitch'), 0.0):.1f},"
                    f"{ang:.2f},{mm},{rm * math.sin(rad):.4f},{-rm * math.cos(rad):.4f},{inten}"
                )
            raw = ("\n".join(lines) + "\n").encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/csv; charset=utf-8")
            self.send_header("Content-Disposition", 'attachment; filename="usv_lidar_3d_scan.csv"')
            self.send_header("Content-Length", str(len(raw)))
            self.send_cors_headers()
            self.end_headers()
            self.wfile.write(raw)
            return

        elif path == "/api/lidar_stream":
            if not SSE_STREAM_SEMAPHORE.acquire(blocking=False):
                self._send_json(503, {"ok": False, "err": "Too many concurrent SSE streams"})
                return
            with _sse_lock:
                _sse_clients_count += 1
            self.close_connection = True
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.send_header("Connection", "close")
            self.send_cors_headers()
            self.end_headers()
            try:
                while True:
                    snap = _fetch_live_lidar_scan()
                    msg = ("data: " + json.dumps(_sanitize_json_val(snap), separators=(",", ":"), allow_nan=False) + "\n\n").encode("utf-8")
                    self.wfile.write(msg)
                    self.wfile.flush()
                    time.sleep(0.066)
            except (BrokenPipeError, ConnectionResetError, OSError):
                return
            finally:
                with _sse_lock:
                    _sse_clients_count = max(0, _sse_clients_count - 1)
                SSE_STREAM_SEMAPHORE.release()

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
            csv_bytes = b"No data recorded yet\n"
            with _CSV_LOCK:
                if os.path.exists(CSV_FILE_PATH):
                    with open(CSV_FILE_PATH, "rb") as f:
                        csv_bytes = f.read()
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

        elif path == "/api/analytics":
            query = urllib.parse.parse_qs(url_parts.query)
            sample, rows, is_demo, rain_v, sc_name = _get_analytics_context(query)
            with _cam_upload_lock:
                cam_ai_snap = dict(_cam_latest_meta.get("ai") or {})
            advisory = wai.build_explainable_advisory(
                sample, rows, profile=sample.get("prf"), rain_mm_h=rain_v,
                cam_ai=(sample.get("cam_ai") if isinstance(sample.get("cam_ai"), dict) and sample["cam_ai"].get("ok") else cam_ai_snap),
            )
            self._send_json(200, {
                "ok": True,
                "is_demo": is_demo,
                "demo_banner": wai.DEMO_BANNER_VI if is_demo else "",
                "scenario": sc_name,
                "sample": sample,
                **advisory,
            })
            return

        elif path == "/api/science/intelligence":
            query = urllib.parse.parse_qs(url_parts.query)
            sample, rows, is_demo, _, sc_name = _get_analytics_context(query)
            tan_v = safe_float((query.get("tan") or ["1.0"])[0], 1.0, 0.0, 50.0)
            species_v = str((query.get("species") or ["shrimp"])[0] or "shrimp").strip().lower()
            wb_v = str((query.get("water_body") or ["lake"])[0] or "lake").strip().lower()
            intel = hai.build_full_science_intelligence(
                sample, rows, profile=sample.get("prf"), tan_mgl=tan_v, species=species_v, water_body=wb_v
            )
            intel["is_demo"] = is_demo
            intel["scenario"] = sc_name
            intel["chain_status"] = cloud_db.verify_evidence_chain(limit=100)
            intel["shadow"] = cloud_db.get_device_shadow("USV-S3-01")
            self._send_json(200, intel)
            return

        elif path == "/api/legal_citations":
            query = urllib.parse.parse_qs(url_parts.query)
            sample, _, is_demo, _, _ = _get_analytics_context(query)
            wb_v = str((query.get("water_body") or ["lake"])[0] or "lake").strip().lower()
            res_cit = hai.evaluate_environmental_law_citations(sample, water_body=wb_v)
            res_cit["is_demo"] = is_demo
            self._send_json(200, res_cit)
            return

        elif path == "/api/audit/verify_chain":
            query = urllib.parse.parse_qs(url_parts.query)
            lim = safe_int((query.get("limit") or ["500"])[0], 500, 1, 5000)
            self._send_json(200, cloud_db.verify_evidence_chain(limit=lim))
            return

        elif path == "/api/shadow":
            query = urllib.parse.parse_qs(url_parts.query)
            dev_id = sanitize_serial_line((query.get("device_id") or ["USV-S3-01"])[0]) or "USV-S3-01"
            self._send_json(200, {
                "ok": True,
                "shadow": cloud_db.get_device_shadow(dev_id),
                "commands": cloud_db.get_recent_commands(20),
            })
            return

        elif path == "/api/calibration/nist":
            if os.path.isfile(CALIBRATION_AUDIT_PATH):
                try:
                    with open(CALIBRATION_AUDIT_PATH, "r", encoding="utf-8") as cfh:
                        self._send_json(200, json.load(cfh))
                        return
                except (OSError, ValueError):
                    pass
            self._send_json(200, {"ok": True, "calibrated": False})
            return

        elif path == "/api/export/fair_bundle":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            _, rows, _, _, _ = _get_analytics_context(query)
            cal_data = None
            if os.path.isfile(CALIBRATION_AUDIT_PATH):
                try:
                    with open(CALIBRATION_AUDIT_PATH, "r", encoding="utf-8") as cfh:
                        cal_data = json.load(cfh)
                except (OSError, ValueError):
                    cal_data = None
            chain_st = cloud_db.verify_evidence_chain(limit=500)
            bundle = hai.build_fair_science_bundle(rows, cal_audit=cal_data, chain_status=chain_st)
            raw_b = json.dumps(bundle, ensure_ascii=False, indent=2).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Disposition", 'attachment; filename="chemstation_fair_bundle.json"')
            self.send_header("Content-Length", str(len(raw_b)))
            self.send_cors_headers()
            self.end_headers()
            self.wfile.write(raw_b)
            return

        elif path == "/metrics":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            with telemetry_lock:
                snap = copy.deepcopy(latest_telemetry)
                rx_mono = last_usv_rx_mono
            with _ingest_lock:
                ing_cnt = int(_ingest_rx_count)
            health = {
                "uptime_s": round(max(0.0, time.monotonic() - _server_start_mono), 1),
                "ingest_rx_count": ing_cnt,
                "rss_mb": _get_process_rss_mb(),
                "serial_rx_age_s": round(max(0.0, time.monotonic() - rx_mono), 1) if rx_mono > 0 else 0.0,
            }
            prom_txt = cloud_ops.render_prometheus_metrics(
                snap, health, cloud_db.verify_evidence_chain(limit=100), build_nodes_snapshot()
            ).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; version=0.0.4; charset=utf-8")
            self.send_header("Content-Length", str(len(prom_txt)))
            self.end_headers()
            self.wfile.write(prom_txt)
            return

        elif path == "/api/fleet":
            self._send_json(200, fleet_manager.get_fleet_snapshot())
            return

        elif path == "/api/incidents":
            self._send_json(200, {"ok": True, "incidents": incident_escalator.list_incidents()})
            return

        elif path == "/api/ota/manifest":
            query = urllib.parse.parse_qs(url_parts.query)
            role_q = (query.get("role") or [None])[0]
            self._send_json(200, ota_registry.get_manifest(role=role_q))
            return

        elif path == "/api/devices/registry":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            self._send_json(200, {"ok": True, "devices": device_registry.list_devices()})
            return

        elif path == "/api/replay":
            query = urllib.parse.parse_qs(url_parts.query)
            sample, rows, is_demo, _, sc_name = _get_analytics_context(query)
            self._send_json(200, {
                "ok": True,
                "is_demo": is_demo,
                "demo_banner": wai.DEMO_BANNER_VI if is_demo else "",
                "scenario": sc_name,
                "count": len(rows),
                "points": rows,
            })
            return

        elif path == "/api/demo_showcase":
            self._send_json(200, {"ok": True, **showcase_sim.get_state()})
            return

        elif path == "/api/field_notes":
            notes = load_field_notes()
            self._send_json(200, {"ok": True, "count": len(notes), "notes": notes})
            return

        elif path == "/api/export/geojson":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            now_str = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
            _, rows, is_demo, _, _ = _get_analytics_context(query)
            gj = json.dumps(wai.build_geojson_export(rows, is_demo=is_demo), ensure_ascii=False).encode("utf-8")
            self._send_download("application/geo+json; charset=utf-8", f"chemstation_track_{now_str}.geojson", gj)
            return

        elif path == "/api/export/kml":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            now_str = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
            _, rows, _, _, _ = _get_analytics_context(query)
            kml_bytes = wai.build_kml_export(rows, title="ChemStation AI Survey Track")
            self._send_download("application/vnd.google-earth.kml+xml; charset=utf-8", f"chemstation_track_{now_str}.kml", kml_bytes)
            return

        elif path == "/api/export/xlsx":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            now_str = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
            sample, rows, is_demo, rain_v, _ = _get_analytics_context(query)
            with _cam_upload_lock:
                cam_ai_snap = dict(_cam_latest_meta.get("ai") or {})
            advisory = wai.build_explainable_advisory(
                sample, rows, profile=sample.get("prf"), rain_mm_h=rain_v,
                cam_ai=(sample.get("cam_ai") if isinstance(sample.get("cam_ai"), dict) and sample["cam_ai"].get("ok") else cam_ai_snap),
            )
            xlsx_bytes = wai.build_xlsx_report_bytes(rows, advisory, load_field_notes(), is_demo=is_demo)
            self._send_download("application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", f"chemstation_report_{now_str}.xlsx", xlsx_bytes)
            return

        elif path == "/api/lcd_code":
            lcd_files = []
            for rel_p in ("src/ground_station/gcs_ui_tft.cpp", "src/ground_station/gcs_config.h"):
                abs_p = os.path.join(BASE_DIR, rel_p.replace("/", os.sep))
                if os.path.isfile(abs_p):
                    with open(abs_p, "r", encoding="utf-8", errors="replace") as fh:
                        txt = fh.read()
                    lcd_files.append({
                        "path": rel_p,
                        "lines": txt.count("\n") + (1 if txt else 0),
                        "content": txt,
                    })
            self._send_json(200, {"ok": True, "files": lcd_files})
            return

        elif path == "/api/export/full_report_html":
            query = urllib.parse.parse_qs(url_parts.query)
            if not self._is_authorized(query):
                return
            sample, rows, is_demo, rain_v, _ = _get_analytics_context(query)
            with _cam_upload_lock:
                cam_ai_snap = dict(_cam_latest_meta.get("ai") or {})
            advisory = wai.build_explainable_advisory(
                sample, rows, profile=sample.get("prf"), rain_mm_h=rain_v,
                cam_ai=(sample.get("cam_ai") if isinstance(sample.get("cam_ai"), dict) and sample["cam_ai"].get("ok") else cam_ai_snap),
            )
            html_bytes = wai.build_printable_html_report(rows, advisory, load_field_notes(), is_demo=is_demo).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(html_bytes)))
            self.send_cors_headers()
            self.end_headers()
            self.wfile.write(html_bytes)
            return

        elif path in ("/ops", "/ops.html", "/operations"):
            if self._serve_public_file("ops.html"):
                return

        elif path in ("/console", "/console.html"):
            if self._serve_public_file("console.html"):
                return

        elif path in ("/cockpit", "/pilot", "/cockpit.html"):
            if self._serve_public_file("cockpit.html"):
                return

        elif path in ("/cloud", "/mobile", "/app", "/cloud.html"):
            if self._serve_public_file("cloud_dashboard_mobile.html"):
                return

        elif path in ("/map", "/gps", "/satellite", "/map.html"):
            if self._serve_public_file("map.html"):
                return

        elif path in ("/model3d", "/hardware3d", "/hardware_3d", "/hardware_3d.html"):
            if self._serve_public_file("hardware_3d.html"):
                return

        elif path in ("/lidar3d", "/lidar_3d", "/lidar_3d.html"):
            if self._serve_public_file("lidar_3d.html"):
                return

        elif path in ("/ai_studio", "/ai_studio.html", "/sar_ai"):
            if self._serve_public_file("ai_studio.html"):
                return

        elif path in ("/diag", "/xray", "/diag.html"):
            if self._serve_public_file("diag.html"):
                return

        elif path in ("/lcd", "/tft", "/mfd", "/lcd.html", "/lcd_screen.html"):
            if self._serve_public_file("lcd_screen.html"):
                return

        elif path in ("/twin", "/ar", "/sandbox", "/digital_twin_lab.html"):
            if self._serve_public_file("digital_twin_lab.html"):
                return

        elif path in ("/public_widget", "/park", "/public_widget.html"):
            if self._serve_public_file("public_widget.html"):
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
        elif "auto" in query and not _flag("auto"):
            cmds_to_send.append("CMD:0,90,2")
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
            cmds_to_send.append(f"GEAR:{g}")
        elif _flag("tft_recover"):
            cmds_to_send.append("TFT_RECOVER")
        elif "tft_page" in query or "page" in query:
            pg = safe_int((query.get("tft_page") or query.get("page"))[0], 0, 0, 10)
            cmds_to_send.append(f"PAGE:{pg}")
        elif "menu_exec" in query:
            idx = safe_int(query["menu_exec"][0], 0, 0, 23)
            cmds_to_send.append(f"MENU_EXEC:{idx}")
        elif "cam_flash" in query:
            duty = safe_int(query["cam_flash"][0], 0, 0, 255)
            cmds_to_send.append(f"CAM_FLASH:{duty}")
        elif "cam_af" in query:
            v = 1 if _flag("cam_af") else 0
            cmds_to_send.append(f"CAM_AUTOFLASH:{v}")
        elif "cam_wb" in query:
            v = 1 if _flag("cam_wb") else 0
            cmds_to_send.append(f"CAM_WB:{v}")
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
        elif "lidar_pwm" in query:
            lp = safe_int(query["lidar_pwm"][0], 180, 0, 255)
            cmds_to_send.append(f"CMD:{lp},90,42")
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
            if raw_c.startswith("WIFI_SET:") and "," in raw_c[9:]:
                w_parts = raw_c[9:].split(",", 1)
                raw_c = f"WIFI_SET:{_sanitize_wifi_field(w_parts[0])},{_sanitize_wifi_field(w_parts[1])}"
            if raw_c:
                if not _is_allowed_raw_cmd(raw_c):
                    self._send_json(400, {"ok": False, "err": "Disallowed raw cmd prefix"})
                    return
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
                _save_hmac_seq(_cmd_last_seq)

        enqueued = 0
        clean_cmds = []
        cmd_ids = []
        for cmd_str in cmds_to_send:
            sanitized = sanitize_serial_line(cmd_str)
            is_estop = sanitized == "CMD:0,90,8"
            ok_enq = enqueue_priority_estop(sanitized) if is_estop else (bool(sanitized) and enqueue_serial_cmd(sanitized))
            if ok_enq:
                c_id = ""
                try:
                    c_id = cloud_db.record_command_queued(sanitized, priority=is_estop)
                except Exception:
                    c_id = ""
                enqueue_cloud_cmd(sanitized, priority=is_estop, cmd_id=c_id)
                enqueued += 1
                clean_cmds.append(sanitized)
                if c_id:
                    cmd_ids.append(c_id)

        self._send_json(200, {"ok": True, "enqueued": enqueued, "cmds": clean_cmds, "cmd_ids": cmd_ids})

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
    global _active_bind_host
    cloud_only = is_cloud_only_mode()
    if not cloud_only:
        t_wifi = threading.Thread(target=buoy_wifi_udp_thread, daemon=True)
        t_wifi.start()
    if bind_host is None:
        env_host = os.environ.get("GCS_BIND_HOST", "").strip()
        bind_host = env_host if env_host else ("0.0.0.0" if ("--lan" in sys.argv or cloud_only) else "127.0.0.1")
    _active_bind_host = bind_host
    server = ReusableThreadingHTTPServer((bind_host, port), GcsWebHandler)
    display_host = "localhost" if bind_host in ("0.0.0.0", "127.0.0.1") else bind_host
    url = f"http://{display_host}:{port}/3d"
    print("\n" + "=" * 65)
    print(" [✓] TRẠM ĐIỀU KHIỂN GCS WEB DASHBOARD & 3D MAP ĐÃ SẴN SÀNG!")
    if cloud_only:
        print(" [☁] CHE DO CLOUD-ONLY (Khong quet cong USB Serial / UDP LAN)")
    print(f" [👉] BIND HOST:          {bind_host}:{port}")
    print(f" [👉] BẢN ĐỒ 3D WEBGL:    {url}")
    print(f" [👉] DASHBOARD TỔNG HỢP: http://{display_host}:{port}")
    tok_masked = (GCS_ADMIN_TOKEN[:4] + "****" + GCS_ADMIN_TOKEN[-2:]) if len(GCS_ADMIN_TOKEN) >= 8 else "****"
    print(f" [🔐] GCS_ADMIN_TOKEN:    {tok_masked} (lưu tại {os.path.basename(GCS_CFG_PATH)})")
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


def firebase_rtdb_sync_worker():
    """Background worker mirroring live node snapshots to Firebase RTDB when configured."""
    fail_streak = 0
    next_retry_mono = 0.0
    while True:
        time.sleep(3.0)
        now_m = time.monotonic()
        if now_m < next_retry_mono:
            continue
        cfg = load_gcs_config()
        rtdb_url = (os.environ.get("FIREBASE_RTDB_URL") or cfg.get("firebase_rtdb_url") or "").strip().rstrip("/")
        if not rtdb_url or not rtdb_url.startswith("https://") or (
            ".firebasedatabase.app" not in rtdb_url and ".firebaseio.com" not in rtdb_url
        ):
            continue
        ingest_key = (os.environ.get("USV_INGEST_KEY") or GCS_ADMIN_TOKEN or "").strip()
        if not ingest_key:
            continue
        snap = build_telemetry_snapshot()
        nodes = snap.get("nodes") or {}
        if not isinstance(nodes, dict):
            continue
        try:
            pushed_any = False
            for node_name in ("esp32_s3", "esp32_gcs", "esp32_cam"):
                nd = nodes.get(node_name) or {}
                if not nd.get("online"):
                    continue
                if node_name == "esp32_s3":
                    data_obj = {k: v for k, v in snap.items() if k not in ("nodes", "prf")}
                    data_obj["node_role"] = "buoy_s3"
                elif node_name == "esp32_gcs":
                    data_obj = dict(nd)
                    data_obj["node_role"] = "gcs_esp32"
                    data_obj["gcs_online"] = True
                else:
                    data_obj = dict(nd)
                    data_obj["cam_ai"] = snap.get("cam_ai") or {}
                data_obj["server_ts"] = {".sv": "timestamp"}
                body = json.dumps({"_k": ingest_key, "data": data_obj}, ensure_ascii=False).encode("utf-8")
                req = urllib.request.Request(
                    f"{rtdb_url}/live/{node_name}.json",
                    data=body,
                    method="PUT",
                    headers={"Content-Type": "application/json"},
                )
                with urllib.request.urlopen(req, timeout=4) as resp:
                    _ = resp.status
                pushed_any = True
            if pushed_any:
                fail_streak = 0
        except Exception as exc:
            fail_streak = min(fail_streak + 1, 6)
            next_retry_mono = time.monotonic() + min(3.0 * (2 ** fail_streak), 120.0)
            bridge_log.debug("[RTDB-SYNC] Loi day Firebase RTDB: %s", exc)


if __name__ == "__main__":
    pref_port = None
    port = 8080
    try:
        env_port = int(os.environ.get("PORT", "8080") or 8080)
        if 1 <= env_port <= 65535:
            port = env_port
    except (TypeError, ValueError):
        port = 8080
    for arg in sys.argv[1:]:
        if arg.upper().startswith("COM") or arg.startswith("/dev/"):
            pref_port = arg
        elif arg.isdigit():
            port = int(arg)
            if not (1 <= port <= 65535):
                print(f"[!] Cổng HTTP không hợp lệ ({port}). Phải nằm trong khoảng 1..65535.", file=sys.stderr)
                sys.exit(2)

    cloud_db.init_db()
    init_history_cache_from_csv()
    if not is_cloud_only_mode() or pref_port is not None:
        t = threading.Thread(target=serial_reader_thread, args=(pref_port,), daemon=True)
        t.start()
    t_hb = threading.Thread(target=heartbeat_writer_thread, daemon=True)
    t_hb.start()
    t_sync = threading.Thread(target=google_sheets_sync_worker, daemon=True)
    t_sync.start()
    t_rtdb = threading.Thread(target=firebase_rtdb_sync_worker, daemon=True)
    t_rtdb.start()
    t_dc = threading.Thread(target=discord_auto_reporter_thread, daemon=True)
    t_dc.start()
    t_ret = threading.Thread(target=db_retention_worker, daemon=True)
    t_ret.start()
    t_wd = threading.Thread(target=node_offline_watchdog_thread, daemon=True)
    t_wd.start()
    t_bk = threading.Thread(target=ops_backup_worker, daemon=True)
    t_bk.start()
    t_dg = threading.Thread(target=ops_daily_digest_worker, daemon=True)
    t_dg.start()
    audit_log.write("server_start", actor="system", ok=True, ops_version=opsc.OPS_VERSION, fw=FW_VERSION)
    start_server(port)
