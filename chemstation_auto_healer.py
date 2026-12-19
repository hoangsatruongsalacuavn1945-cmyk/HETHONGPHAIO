#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
CHEMSTATION AI — AUTONOMOUS SELF-HEALING ENGINE (Hardened)
- Per-cell battery protection (1S..4S safe, never trips goto=1 on healthy 1S/2S packs).
- Managed Popen lifecycle with terminate/taskkill fallback when psutil is absent.
- Accurate healing counters (issues_healed increments only after verified recovery).
- No external CSV/log os.replace() races (gcs_web_server/usv_protocol handle rotation).
"""

import atexit
import collections
import datetime as dt
import gc
import json
import logging
import multiprocessing
import os
import signal
import sqlite3
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

from usv_protocol import atomic_write_json, calc_battery_cell_count, load_or_create_local_admin_token

if sys.platform == "win32":
    try:
        sys.stdout.reconfigure(encoding="utf-8")
        sys.stderr.reconfigure(encoding="utf-8")
    except Exception:
        pass

try:
    import psutil
except ImportError:
    psutil = None

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(BASE_DIR, "logs"), exist_ok=True)
os.makedirs(os.path.join(BASE_DIR, "data"), exist_ok=True)
LOG_HEALER_PATH = os.path.join(BASE_DIR, "logs", "auto_healing_audit.log")
HEALER_STATUS_PATH = os.path.join(BASE_DIR, "data", "auto_healer_status.json")
HEARTBEAT_PATH = os.path.join(BASE_DIR, "data", "gcs_server_heartbeat.json")
SQLITE_VAULT_PATH = os.path.join(BASE_DIR, "data", "chemstation_backup.db")
SERVER_URL = "http://127.0.0.1:8080"
GCS_CFG_PATH = os.path.join(BASE_DIR, "gcs_local_config.json")
GCS_ADMIN_TOKEN = load_or_create_local_admin_token(GCS_CFG_PATH)
GCS_SCRIPT = os.path.join(BASE_DIR, "gcs_web_server.py")

MAX_RESTARTS_WINDOW = 5
RESTART_WINDOW_SEC = 300.0
CIRCUIT_BASE_COOLDOWN_SEC = 180.0
CIRCUIT_MAX_COOLDOWN_SEC = 600.0
HEALTHY_RESET_SEC = 120.0
HEARTBEAT_STALE_SEC = 20.0
MAX_RSS_MB = 512.0
SERIAL_STALE_SEC = 25.0

_last_ct1_cmd_ts = 0.0
_last_clean_cmd_ts = 0.0
_last_rth_cmd_ts = 0.0
_last_leak_cmd_ts = 0.0
_last_jam_cmd_ts = 0.0
_last_cam_debris_ts = 0.0
_last_cam_oil_ts = 0.0
_last_cam_person_ts = 0.0
_last_serial_nudge_ts = 0.0
_last_com_stale_db_ts = 0.0
_last_gc_ts = 0.0
_last_archived_seq = None
_last_archived_ts = 0.0
_spawned_gcs_proc = None
_py_mtimes = {}
_restart_timestamps = collections.deque(maxlen=20)
_circuit_open_until = 0.0
_circuit_trip_count = 0
_healthy_since_ts = 0.0

healer_log = logging.getLogger("auto_healer")
healer_log.setLevel(logging.INFO)
healer_log.handlers.clear()
_fmt = logging.Formatter("%(asctime)s [AUTO-HEALER] %(message)s", "%Y-%m-%d %H:%M:%S")

_sh = logging.StreamHandler(sys.stdout)
_sh.setFormatter(_fmt)
healer_log.addHandler(_sh)

try:
    from logging.handlers import RotatingFileHandler
    _fh = RotatingFileHandler(LOG_HEALER_PATH, maxBytes=2 * 1024 * 1024, backupCount=3, encoding="utf-8")
    _fh.setFormatter(_fmt)
    healer_log.addHandler(_fh)
except Exception:
    pass

healer_stats = {
    "status": "RUNNING",
    "circuit_state": "CLOSED",
    "uptime_start": dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
    "total_checks": 0,
    "issues_detected": 0,
    "issues_healed": 0,
    "server_restarts": 0,
    "safety_cmds_sent": 0,
    "recent_incidents": collections.deque(maxlen=30),
}
stats_lock = threading.Lock()


class LocalSqliteVault:
    """Thread-safe WAL-mode SQLite vault for telemetry snapshots, profiles, and healing events."""

    def __init__(self, db_path: str = SQLITE_VAULT_PATH):
        self.db_path = db_path
        self._lock = threading.Lock()
        self._last_profile_sig = None
        parent = os.path.dirname(os.path.abspath(db_path))
        if parent:
            os.makedirs(parent, exist_ok=True)
        self._conn = sqlite3.connect(self.db_path, check_same_thread=False, timeout=5.0)
        self._init_schema()

    def _init_schema(self):
        with self._lock:
            cur = self._conn.cursor()
            cur.execute("PRAGMA journal_mode=WAL;")
            cur.execute("PRAGMA synchronous=NORMAL;")
            cur.execute("PRAGMA busy_timeout=5000;")
            cur.execute(
                """
                CREATE TABLE IF NOT EXISTS telemetry_snapshots (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    ts TEXT NOT NULL,
                    seq INTEGER,
                    ph REAL,
                    do_mgl REAL,
                    tds REAL,
                    ntu REAL,
                    temp REAL,
                    bat REAL,
                    wqi INTEGER,
                    lat REAL,
                    lng REAL,
                    link_tier TEXT,
                    raw_json TEXT
                )
                """
            )
            cur.execute(
                """
                CREATE TABLE IF NOT EXISTS profile_layers (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    ts TEXT NOT NULL,
                    layer TEXT NOT NULL,
                    depth_m REAL,
                    ph REAL,
                    do_mgl REAL,
                    tds REAL,
                    ntu REAL,
                    temp REAL
                )
                """
            )
            cur.execute(
                """
                CREATE TABLE IF NOT EXISTS healing_events (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    ts TEXT NOT NULL,
                    category TEXT NOT NULL,
                    detail TEXT,
                    action_taken TEXT,
                    healed INTEGER NOT NULL DEFAULT 1
                )
                """
            )
            self._conn.commit()

    def archive_telemetry(self, tele_dict: dict) -> bool:
        """Persist a telemetry snapshot and valid 3-depth profile layers into SQLite."""
        if not isinstance(tele_dict, dict) or not tele_dict:
            return False
        now_str = dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        try:
            raw_json = json.dumps(tele_dict, ensure_ascii=False, default=str)
        except Exception:
            raw_json = "{}"
        with self._lock:
            try:
                cur = self._conn.cursor()
                cur.execute(
                    """
                    INSERT INTO telemetry_snapshots
                    (ts, seq, ph, do_mgl, tds, ntu, temp, bat, wqi, lat, lng, link_tier, raw_json)
                    VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                    """,
                    (
                        now_str,
                        int(tele_dict.get("seq") or 0),
                        float(tele_dict.get("ph") or 0.0),
                        float(tele_dict.get("do") or 0.0),
                        float(tele_dict.get("tds") or 0.0),
                        float(tele_dict.get("ntu") or 0.0),
                        float(tele_dict.get("temp") or 0.0),
                        float(tele_dict.get("bat") or 0.0),
                        int(tele_dict.get("wqi") or 0),
                        float(tele_dict.get("lat") or 0.0),
                        float(tele_dict.get("lng") or 0.0),
                        str(tele_dict.get("link_tier") or ""),
                        raw_json,
                    ),
                )
                prf = tele_dict.get("prf")
                if isinstance(prf, dict):
                    depth_map = {"s": ("surface", 0.3), "m": ("mid", 1.0), "b": ("bottom", 1.8)}
                    sig_items = []
                    valid_layers = []
                    for key, (layer_name, depth_m) in depth_map.items():
                        layer = prf.get(key)
                        if isinstance(layer, dict) and layer.get("v"):
                            vals = (
                                round(float(layer.get("ph") or 0.0), 2),
                                round(float(layer.get("do") or 0.0), 2),
                                round(float(layer.get("tds") or 0.0), 1),
                                round(float(layer.get("ntu") or 0.0), 1),
                                round(float(layer.get("t", layer.get("temp", 0.0)) or 0.0), 2),
                            )
                            sig_items.append((layer_name, vals))
                            valid_layers.append((layer_name, depth_m, vals))
                    prof_sig = tuple(sig_items)
                    if valid_layers and prof_sig != self._last_profile_sig:
                        self._last_profile_sig = prof_sig
                        for layer_name, depth_m, (v_ph, v_do, v_tds, v_ntu, v_temp) in valid_layers:
                            cur.execute(
                                """
                                INSERT INTO profile_layers
                                (ts, layer, depth_m, ph, do_mgl, tds, ntu, temp)
                                VALUES (?, ?, ?, ?, ?, ?, ?, ?)
                                """,
                                (now_str, layer_name, depth_m, v_ph, v_do, v_tds, v_ntu, v_temp),
                            )
                self._conn.commit()
                return True
            except Exception as exc:
                try:
                    self._conn.rollback()
                except Exception:
                    pass
                healer_log.warning("SQLite archive_telemetry failed: %s", exc)
                return False

    def record_incident_db(self, category: str, detail: str, action_taken: str, healed: bool = True) -> bool:
        """Persist an auto-healer incident into healing_events table."""
        now_str = dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        with self._lock:
            try:
                cur = self._conn.cursor()
                cur.execute(
                    """
                    INSERT INTO healing_events (ts, category, detail, action_taken, healed)
                    VALUES (?, ?, ?, ?, ?)
                    """,
                    (now_str, str(category), str(detail), str(action_taken), 1 if healed else 0),
                )
                self._conn.commit()
                return True
            except Exception as exc:
                try:
                    self._conn.rollback()
                except Exception:
                    pass
                healer_log.warning("SQLite record_incident_db failed: %s", exc)
                return False

    def get_recent_counts(self) -> dict:
        """Return total archived record counts across all 3 SQLite vault tables (5s TTL cache)."""
        now_m = time.monotonic()
        cached = getattr(self, "_counts_cache", None)
        if cached and (now_m - getattr(self, "_counts_cache_mono", 0.0)) < 5.0:
            return dict(cached)
        with self._lock:
            try:
                cur = self._conn.cursor()
                snap_cnt = cur.execute("SELECT COUNT(*) FROM telemetry_snapshots").fetchone()[0]
                prof_cnt = cur.execute("SELECT COUNT(*) FROM profile_layers").fetchone()[0]
                evt_cnt = cur.execute("SELECT COUNT(*) FROM healing_events").fetchone()[0]
                res = {
                    "snapshots": int(snap_cnt),
                    "profiles": int(prof_cnt),
                    "events": int(evt_cnt),
                }
                self._counts_cache = dict(res)
                self._counts_cache_mono = time.monotonic()
                return res
            except Exception as exc:
                healer_log.warning("SQLite get_recent_counts failed: %s", exc)
                return dict(cached) if cached else {"snapshots": 0, "profiles": 0, "events": 0}

    def close(self):
        with self._lock:
            try:
                self._conn.close()
            except Exception:
                pass


vault = LocalSqliteVault()


def persist_healer_status():
    """Atomically write auto_healer_status.json."""
    try:
        with stats_lock:
            snap = dict(healer_stats)
            snap["recent_incidents"] = list(healer_stats["recent_incidents"])
            snap["last_check"] = dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
        try:
            snap["vault"] = vault.get_recent_counts()
        except Exception:
            pass
        atomic_write_json(HEALER_STATUS_PATH, snap)
    except Exception:
        pass


def record_incident(category: str, detail: str, action_taken: str, healed: bool = True):
    """Record incident; increment issues_healed only when recovery actually succeeded."""
    now_str = dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    entry = {
        "time": now_str,
        "category": category,
        "detail": detail,
        "action": action_taken,
        "healed": bool(healed),
    }
    with stats_lock:
        healer_stats["issues_detected"] += 1
        if healed:
            healer_stats["issues_healed"] += 1
        healer_stats["recent_incidents"].append(entry)
    try:
        vault.record_incident_db(category, detail, action_taken, healed=healed)
    except Exception:
        pass
    persist_healer_status()
    if healed:
        healer_log.warning("[SỰ CỐ ĐÃ KHẮC PHỤC] %s: %s -> HÀNH ĐỘNG: %s", category, detail, action_taken)
    else:
        healer_log.error("[SỰ CỐ CHƯA KHẮC PHỤC] %s: %s -> HÀNH ĐỘNG: %s", category, detail, action_taken)


def probe_gcs_server_health():
    """Probe /api/health, heartbeat freshness, and RSS memory limit. Returns (ok, reason)."""
    health_data = None
    try:
        req = urllib.request.Request(f"{SERVER_URL}/api/health", headers={"User-Agent": "ChemStationAutoHealer/1.0"})
        with urllib.request.urlopen(req, timeout=2.5) as resp:
            if resp.status != 200:
                return False, "SERVER_DOWN"
            raw = resp.read().decode("utf-8", errors="replace")
            health_data = json.loads(raw) if raw else {}
    except Exception:
        return False, "SERVER_DOWN"

    if not isinstance(health_data, dict) or not health_data.get("ok", True):
        return False, "SERVER_DOWN"

    try:
        rss_mb = float(health_data.get("rss_mb", 0.0) or 0.0)
    except (TypeError, ValueError):
        rss_mb = 0.0
    if rss_mb > MAX_RSS_MB:
        return False, f"MEMORY_LEAK (RSS {rss_mb:.1f}MB > {MAX_RSS_MB:.0f}MB)"

    live_pids = set()
    h_pid = health_data.get("pid")
    if isinstance(h_pid, int) and h_pid > 0:
        live_pids.add(h_pid)
    if _spawned_gcs_proc is not None:
        try:
            if _spawned_gcs_proc.poll() is None and _spawned_gcs_proc.pid:
                live_pids.add(_spawned_gcs_proc.pid)
        except Exception:
            pass

    if live_pids and os.path.exists(HEARTBEAT_PATH):
        try:
            with open(HEARTBEAT_PATH, "r", encoding="utf-8") as hbf:
                hb = json.load(hbf)
            hb_pid = hb.get("pid")
            hb_ts = float(hb.get("ts", 0.0) or 0.0)
            if hb_pid in live_pids and hb_ts > 0.0:
                hb_age = time.time() - hb_ts
                if hb_age > HEARTBEAT_STALE_SEC:
                    return False, f"HEARTBEAT_STALE (age {hb_age:.1f}s > {HEARTBEAT_STALE_SEC:.0f}s, pid={hb_pid})"
        except Exception:
            pass

    return True, "OK"


def is_gcs_server_responding() -> bool:
    """Check if local GCS Web Server is healthy via /api/health, heartbeat, and RSS guard."""
    ok, _ = probe_gcs_server_health()
    return ok


def get_telemetry_snapshot() -> dict:
    """Fetch telemetry snapshot from local GCS Web Server."""
    try:
        req = urllib.request.Request(f"{SERVER_URL}/api/telemetry", headers={"User-Agent": "ChemStationAutoHealer/1.0"})
        with urllib.request.urlopen(req, timeout=2.5) as resp:
            if resp.status == 200:
                return json.loads(resp.read().decode("utf-8"))
    except Exception:
        pass
    return {}


def send_emergency_command(query_str: str) -> bool:
    """Send authenticated emergency command via POST /api/cmd and X-GCS-Token header."""
    global GCS_ADMIN_TOKEN
    for attempt in range(2):
        try:
            url = f"{SERVER_URL}/api/cmd?{query_str}"
            headers = {"User-Agent": "ChemStationAutoHealer/1.0", "Content-Type": "application/json"}
            if GCS_ADMIN_TOKEN:
                headers["X-GCS-Token"] = GCS_ADMIN_TOKEN
            req = urllib.request.Request(url, data=b"{}", headers=headers, method="POST")
            with urllib.request.urlopen(req, timeout=2.5) as resp:
                return resp.status == 200
        except urllib.error.HTTPError as he:
            if he.code == 401 and attempt == 0:
                GCS_ADMIN_TOKEN = load_or_create_local_admin_token(GCS_CFG_PATH)
                continue
            healer_log.warning("Gửi lệnh khẩn cấp (%s) thất bại: %s", query_str, he)
            return False
        except Exception as exc:
            healer_log.warning("Gửi lệnh khẩn cấp (%s) thất bại: %s", query_str, exc)
            return False
    return False


def _is_gcs_server_cmdline(cmdline_list) -> bool:
    """Strict script matching for gcs_web_server.py in process cmdline arguments."""
    if not cmdline_list:
        return False
    target_abs = os.path.normcase(os.path.abspath(GCS_SCRIPT))
    for arg in cmdline_list[1:]:
        s = str(arg).strip()
        if not s:
            continue
        if os.path.basename(s).lower() == "gcs_web_server.py" or os.path.normcase(os.path.abspath(s)) == target_abs:
            return True
    return False


def _terminate_managed_proc():
    """Terminate previously spawned gcs_web_server.py handle or lingering GCS processes."""
    global _spawned_gcs_proc
    if _spawned_gcs_proc is not None:
        try:
            if _spawned_gcs_proc.poll() is None:
                pid = _spawned_gcs_proc.pid
                _spawned_gcs_proc.terminate()
                try:
                    _spawned_gcs_proc.wait(timeout=3.0)
                except subprocess.TimeoutExpired:
                    _spawned_gcs_proc.kill()
                    try:
                        _spawned_gcs_proc.wait(timeout=3.0)
                    except subprocess.TimeoutExpired:
                        pass
                    if sys.platform == "win32" and _spawned_gcs_proc.poll() is None:
                        subprocess.run(["taskkill", "/PID", str(pid), "/T", "/F"], capture_output=True, timeout=3)
                        try:
                            _spawned_gcs_proc.wait(timeout=3.0)
                        except subprocess.TimeoutExpired:
                            pass
                healer_log.info("Đã dừng tiến trình GCS quản lý PID: %d", pid)
        except Exception:
            pass
        _spawned_gcs_proc = None

    if psutil:
        for p in psutil.process_iter(["pid", "name", "cmdline"]):
            try:
                pname = (p.info.get("name") or "").lower()
                cmdline_list = p.info.get("cmdline") or []
                argv0 = os.path.basename(str(cmdline_list[0])).lower() if cmdline_list else ""
                is_python = ("python" in pname) or ("python" in argv0)
                if is_python and _is_gcs_server_cmdline(cmdline_list) and p.pid != os.getpid():
                    p.terminate()
                    try:
                        p.wait(timeout=3)
                    except Exception:
                        p.kill()
                        try:
                            p.wait(timeout=5)
                        except Exception:
                            pass
                    healer_log.info("Đã chấm dứt tiến trình cũ PID: %d", p.pid)
            except Exception:
                pass
    elif sys.platform == "win32":
        try:
            ps_cmd = (
                "Get-CimInstance Win32_Process | "
                "Where-Object { $_.Name -match '^python' -and $_.CommandLine -match '(^|[\\\\/\\s\"\\x27])gcs_web_server\\.py([\\s\"\\x27]|$)' } | "
                "Select-Object -ExpandProperty ProcessId"
            )
            res = subprocess.run(
                ["powershell", "-NoProfile", "-Command", ps_cmd],
                capture_output=True, text=True, timeout=5,
            )
            if res.returncode == 0:
                for tok in res.stdout.splitlines():
                    tok = tok.strip()
                    if not tok.isdigit():
                        continue
                    pid = int(tok)
                    if pid != os.getpid():
                        subprocess.run(["taskkill", "/PID", str(pid), "/T", "/F"], capture_output=True, timeout=3)
                        healer_log.info("Đã chấm dứt tiến trình cũ (taskkill) PID: %d", pid)
        except Exception:
            pass


def restart_gcs_server_process(reason: str = "SERVER_DOWN"):
    """Stop unresponsive GCS Web Server and respawn with sliding-window circuit breaker."""
    global _spawned_gcs_proc, _circuit_open_until, _circuit_trip_count
    now = time.time()

    if now < _circuit_open_until:
        with stats_lock:
            healer_stats["circuit_state"] = "OPEN"
        return

    while _restart_timestamps and (now - _restart_timestamps[0]) > RESTART_WINDOW_SEC:
        _restart_timestamps.popleft()

    if len(_restart_timestamps) >= MAX_RESTARTS_WINDOW:
        cooldown = min(CIRCUIT_MAX_COOLDOWN_SEC, CIRCUIT_BASE_COOLDOWN_SEC * (2 ** _circuit_trip_count))
        _circuit_trip_count += 1
        _circuit_open_until = now + cooldown
        with stats_lock:
            healer_stats["circuit_state"] = "OPEN"
        record_incident(
            "CIRCUIT_BREAKER_OPEN",
            f"Vượt ngưỡng {MAX_RESTARTS_WINDOW} lần restart trong {int(RESTART_WINDOW_SEC)}s ({reason})",
            f"Mở Circuit Breaker nghỉ {int(cooldown)}s (trip #{_circuit_trip_count})",
            healed=False,
        )
        return

    _restart_timestamps.append(now)
    healer_log.info("Đang tự động tái khởi động tiến trình GCS Web Server (%s)...", reason)
    _terminate_managed_proc()

    category = "MEMORY_LEAK" if reason.startswith("MEMORY_LEAK") else (
        "HEARTBEAT_DEADLOCK" if reason.startswith("HEARTBEAT_STALE") else "SERVER_DOWN"
    )
    try:
        child_env = os.environ.copy()
        child_env["GCS_ADMIN_TOKEN"] = GCS_ADMIN_TOKEN
        _spawned_gcs_proc = subprocess.Popen(
            [sys.executable, GCS_SCRIPT, "--no-browser"],
            cwd=BASE_DIR,
            env=child_env,
            shell=False,
        )
        with stats_lock:
            healer_stats["server_restarts"] += 1
        recovered = False
        deadline = time.monotonic() + 12.0
        while time.monotonic() < deadline:
            if _spawned_gcs_proc.poll() is not None:
                break
            if is_gcs_server_responding():
                recovered = True
                break
            time.sleep(0.5)
        record_incident(
            category,
            f"GCS Web Server gặp sự cố: {reason}",
            "Đã khởi chạy lại gcs_web_server.py" + (" và xác nhận 200 OK" if recovered else " (chưa phản hồi)"),
            healed=recovered,
        )
    except Exception as exc:
        healer_log.error("Lỗi khi khởi chạy lại server: %s", exc)
        record_incident(category, f"GCS Web Server gặp sự cố ({reason})", f"Lỗi Popen: {exc}", healed=False)


def check_and_heal_server_health():
    """Check GCS Web Server health, recover if down/stalled/leaking, and reset circuit breaker."""
    global _healthy_since_ts, _circuit_trip_count, _circuit_open_until
    ok, reason = probe_gcs_server_health()
    now = time.time()
    if ok:
        if _healthy_since_ts <= 0.0:
            _healthy_since_ts = now
        if (now - _healthy_since_ts) >= HEALTHY_RESET_SEC:
            changed = False
            with stats_lock:
                if healer_stats.get("circuit_state") != "CLOSED":
                    healer_stats["circuit_state"] = "CLOSED"
                    changed = True
            if _circuit_trip_count > 0 or _circuit_open_until > 0.0 or len(_restart_timestamps) > 0:
                _circuit_trip_count = 0
                _circuit_open_until = 0.0
                _restart_timestamps.clear()
            if changed:
                healer_log.info("GCS Server ổn định >= %.0fs -> Đóng lại Circuit Breaker (CLOSED).", HEALTHY_RESET_SEC)
                persist_healer_status()
        return

    _healthy_since_ts = 0.0
    if now >= _circuit_open_until:
        healer_log.warning("Phát hiện sự cố GCS Server (%s)! Đang kích hoạt chu trình tự phục hồi...", reason)
    restart_gcs_server_process(reason=reason)


def check_and_heal_hardware_telemetry(tele: dict = None):
    """Monitor telemetry for mud contact, ADC saturation, low battery, hull leak, motor jam & CAM AI."""
    global _last_ct1_cmd_ts, _last_clean_cmd_ts, _last_rth_cmd_ts
    global _last_leak_cmd_ts, _last_jam_cmd_ts, _last_cam_debris_ts, _last_cam_oil_ts, _last_cam_person_ts
    t = tele if isinstance(tele, dict) else get_telemetry_snapshot()
    if not t or t.get("online") is False or t.get("is_demo"):
        return

    now = time.time()

    if t.get("ct1") == 1 and (now - _last_ct1_cmd_ts > 35.0):
        ok = send_emergency_command("winch_home=1")
        if ok:
            _last_ct1_cmd_ts = now
            with stats_lock:
                healer_stats["safety_cmds_sent"] += 1
        record_incident("MUD_BOTTOM_CONTACT", "Lồng tời chạm đáy bùn (CT1=1)", "Kích hoạt thu tời khẩn cấp về Home 0.0m", healed=ok)

    if t.get("adf", 0) > 0 and (now - _last_clean_cmd_ts > 35.0):
        ok = send_emergency_command("clean=1")
        if ok:
            _last_clean_cmd_ts = now
            with stats_lock:
                healer_stats["safety_cmds_sent"] += 1
        record_incident("ADC_SATURATION", f"Cảm biến bị bão hòa ADC (Mã lỗi {t.get('adf')})", "Kích hoạt sục rửa đầu dò tự động", healed=ok)

    bat_val = float(t.get("bat", 0.0) or 0.0)
    bat_pct = int(t.get("batpct", 0) or 0)
    alr = int(t.get("alr", 0) or 0)
    flags2 = int(t.get("flags2", 0) or 0)
    s3_bflags = int(t.get("s3_bflags", 0) or 0)
    samp_val = float(t.get("samp", 0.0) or 0.0)
    forced_cells = int(t.get("bat_cells") or os.environ.get("USV_BATTERY_CELLS", "0") or 0)
    cells = calc_battery_cell_count(bat_val, forced_cells=forced_cells)
    v_cell = (bat_val / cells) if cells > 0 else 0.0
    is_low_bat = (cells > 0 and v_cell < 3.26) or bool(alr & 0x02) or (bat_val > 1.0 and 0 <= bat_pct <= 15)

    if is_low_bat and (now - _last_rth_cmd_ts > 60.0):
        if not (flags2 & 0x0001):
            ok = send_emergency_command("goto=1")
            if ok:
                _last_rth_cmd_ts = now
                with stats_lock:
                    healer_stats["safety_cmds_sent"] += 1
            record_incident(
                "LOW_BATTERY_RTH",
                f"Pin {cells}S yếu ({bat_val:.2f}V, {v_cell:.2f}V/cell, {bat_pct}%)",
                "Kích hoạt Phao tự hành quay về Home GPS",
                healed=ok,
            )

    if (s3_bflags & 0x08) and (now - _last_leak_cmd_ts > 60.0):
        ok_rth = send_emergency_command("goto=1")
        ok_siren = send_emergency_command("siren=1")
        ok = ok_rth and ok_siren
        if ok:
            _last_leak_cmd_ts = now
        if ok_rth or ok_siren:
            with stats_lock:
                healer_stats["safety_cmds_sent"] += (1 if ok_rth else 0) + (1 if ok_siren else 0)
        record_incident(
            "HULL_LEAK_RTH",
            f"Phát hiện rò nước khoang IP67 (s3_bflags=0x{s3_bflags:02X})",
            "Kích hoạt RTH khẩn cấp (goto=1) & bật còi báo động (siren=1)",
            healed=ok,
        )

    if (alr & 0x01) and (now - _last_jam_cmd_ts > 45.0):
        ok = send_emergency_command("debris=1")
        if ok:
            _last_jam_cmd_ts = now
            with stats_lock:
                healer_stats["safety_cmds_sent"] += 1
        record_incident(
            "MOTOR_JAM_DEBRIS_CLEAR",
            f"Cảnh báo kẹt/quá dòng chân vịt (alr=0x{alr:02X})",
            "Kích hoạt đảo chiều chân vịt gỡ rác (debris=1)",
            healed=ok,
        )

    cam_ai = t.get("cam_ai") if isinstance(t.get("cam_ai"), dict) else {}
    if cam_ai.get("ok"):
        debris_pct = int(cam_ai.get("debris_pct", 0) or 0)
        oil_pct = int(cam_ai.get("oil_pct", 0) or 0)
        person_det = bool(cam_ai.get("person_detected")) or (int(cam_ai.get("class_id", 0) or 0) == 5)
        person_pct = int(cam_ai.get("person_pct", 0) or 0)
        if person_det and (now - _last_cam_person_ts > 30.0):
            ok = send_emergency_command("siren=1")
            if ok:
                _last_cam_person_ts = now
                with stats_lock:
                    healer_stats["safety_cmds_sent"] += 1
            record_incident(
                "CAM_PERSON_SAR_ALERT",
                f"ESP32-CAM AI phat hien nguoi / nan nhan SAR ({person_pct}%)",
                "Kich hoat coi SAR khan cap & chup luu anh hien truong (siren=1)",
                healed=ok,
            )
        if debris_pct >= 45 and (now - _last_cam_debris_ts > 60.0):
            ok = send_emergency_command("debris=1")
            if ok:
                _last_cam_debris_ts = now
                with stats_lock:
                    healer_stats["safety_cmds_sent"] += 1
            record_incident(
                "CAM_DEBRIS_GUARD",
                f"ESP32-CAM AI phát hiện rác/bèo dày đặc ({debris_pct}%)",
                "Kích hoạt gỡ rác chân vịt tự động (debris=1)",
                healed=ok,
            )
        sampling_active = (
            bool(t.get("auto"))
            or int(t.get("stage", 0) or 0) > 0
            or bool(t.get("sampling"))
            or ("stage" not in t and "auto" not in t and samp_val > 0.0)
        )
        if oil_pct >= 35 and sampling_active and (now - _last_cam_oil_ts > 60.0):
            ok = send_emergency_command("stopall=1")
            if ok:
                _last_cam_oil_ts = now
                with stats_lock:
                    healer_stats["safety_cmds_sent"] += 1
            record_incident(
                "CAM_OIL_GUARD",
                f"ESP32-CAM AI phát hiện váng dầu ({oil_pct}%) khi đang lấy mẫu (stage={t.get('stage', 0)})",
                "Tạm dừng khẩn cấp bơm lấy mẫu & động cơ (stopall=1)",
                healed=ok,
            )


def check_and_verify_python_code():
    """Verify syntax of core Python modules via py_compile only when mtime changes."""
    py_files = [
        "gcs_web_server.py",
        "usv_protocol.py",
        "water_analytics_ai.py",
        "usv_cloud_db.py",
        "gsheets_live_bridge.py",
        "chemstation_auto_healer.py",
    ]
    for fname in py_files:
        fpath = os.path.join(BASE_DIR, fname)
        if os.path.exists(fpath):
            try:
                mtime = os.path.getmtime(fpath)
                if _py_mtimes.get(fname) == mtime:
                    continue
                _py_mtimes[fname] = mtime
                res = subprocess.run([sys.executable, "-m", "py_compile", fpath], capture_output=True, text=True, timeout=5)
                if res.returncode != 0:
                    record_incident("SYNTAX_ERROR", f"File {fname} gặp lỗi cú pháp: {res.stderr[:100]}", "Đã cảnh báo lỗi biên dịch Python", healed=False)
            except Exception:
                pass


def get_diag_snapshot() -> dict:
    """Fetch diagnostics snapshot from local GCS Web Server /api/diag."""
    try:
        req = urllib.request.Request(f"{SERVER_URL}/api/diag", headers={"User-Agent": "ChemStationAutoHealer/2.0"})
        with urllib.request.urlopen(req, timeout=2.5) as resp:
            if resp.status == 200:
                return json.loads(resp.read().decode("utf-8"))
    except Exception:
        pass
    return {}


def _mp_watchdog_worker(q):
    """Lightweight worker process ping for multiprocessing watchdog verification."""
    try:
        q.put({"pid": os.getpid(), "ts": time.time()})
    except Exception:
        pass


def run_multiprocessing_watchdog_step(timeout_s: float = 1.5) -> dict:
    """Run a bounded multiprocessing Queue health check without breaking single-process tests."""
    t0 = time.monotonic()
    try:
        ctx = multiprocessing.get_context("spawn")
        q = ctx.Queue(maxsize=2)
        proc = ctx.Process(target=_mp_watchdog_worker, args=(q,), daemon=True)
        proc.start()
        proc.join(timeout=max(0.2, float(timeout_s)))
        if proc.is_alive():
            proc.terminate()
            proc.join(timeout=0.5)
            return {"ok": False, "err": "watchdog_timeout"}
        item = q.get_nowait() if not q.empty() else {}
        try:
            q.close()
        except Exception:
            pass
        return {
            "ok": bool(item.get("pid")),
            "worker_pid": item.get("pid"),
            "latency_ms": round((time.monotonic() - t0) * 1000.0, 2),
        }
    except Exception as exc:
        return {"ok": False, "err": str(exc)}


def check_and_heal_once(verify_code: bool = False, archive: bool = True) -> dict:
    """Execute one full Auto-Healer v2.0 cycle: health, telemetry, SQLite vault, COM watchdog, and GC."""
    global _last_serial_nudge_ts, _last_com_stale_db_ts, _last_gc_ts
    global _last_archived_seq, _last_archived_ts
    with stats_lock:
        healer_stats["total_checks"] += 1

    check_and_heal_server_health()
    t = get_telemetry_snapshot()
    check_and_heal_hardware_telemetry(t)

    now = time.time()
    archived = False
    if archive and isinstance(t, dict) and t:
        is_online = bool(t.get("online"))
        cur_seq = t.get("seq")
        if (is_online and cur_seq != _last_archived_seq) or ((now - _last_archived_ts) >= 60.0):
            archived = vault.archive_telemetry(t)
            if archived:
                _last_archived_seq = cur_seq
                _last_archived_ts = now

    diag = get_diag_snapshot()
    rx_age = None
    raw_age = (
        diag.get("serial_rx_age_s")
        if isinstance(diag, dict) and "serial_rx_age_s" in diag
        else (t.get("age") if isinstance(t, dict) else None)
    )
    if raw_age is not None:
        try:
            rx_age = float(raw_age)
        except (TypeError, ValueError):
            rx_age = None

    serial_port = str((diag or {}).get("serial_port") or (t or {}).get("port") or "")
    is_offline_stale = rx_age is not None and rx_age >= SERIAL_STALE_SEC
    nudged = False
    if is_offline_stale and serial_port not in ("", "AUTO") and (now - _last_serial_nudge_ts > 45.0):
        _last_serial_nudge_ts = now
        nudged = send_emergency_command("ping=1")
    if is_offline_stale and (now - _last_com_stale_db_ts >= 60.0):
        _last_com_stale_db_ts = now
        vault.record_incident_db(
            "COM_PORT_STALE",
            f"Serial/Telemetry stale (age={rx_age}, port={serial_port or 'AUTO'})",
            "Gửi PING đánh thức kết nối & lưu snapshot SQLite",
            healed=nudged,
        )

    if (now - _last_gc_ts) >= 60.0:
        _last_gc_ts = now
        gc.collect()

    if verify_code:
        check_and_verify_python_code()

    persist_healer_status()
    return {
        "ok": True,
        "archived": archived,
        "nudged": nudged,
        "vault": vault.get_recent_counts(),
    }


def autonomous_healing_loop():
    """Main autonomous self-healing loop."""
    healer_log.info("==================================================================")
    healer_log.info("CHEMSTATION AI — AUTO-HEALER v2.0 ENGINE ĐÃ KHỞI CHẠY")
    healer_log.info("==================================================================")

    last_code_check = 0.0
    try:
        while True:
            try:
                now = time.time()
                need_verify = (now - last_code_check) > 30.0
                if need_verify:
                    last_code_check = now
                check_and_heal_once(verify_code=need_verify, archive=True)
            except Exception as loop_exc:
                healer_log.error("Ngoại lệ trong vòng lặp Healer: %s", loop_exc)

            time.sleep(2.0)
    except KeyboardInterrupt:
        healer_log.info("Auto-Healer dừng bởi người dùng. Đang dọn tiến trình con...")
        _terminate_managed_proc()
        vault.close()


def _terminate_spawned_proc_only():
    """Terminate only the child gcs_web_server.py process directly spawned by this healer."""
    global _spawned_gcs_proc
    if _spawned_gcs_proc is None:
        return
    try:
        if _spawned_gcs_proc.poll() is None:
            pid = _spawned_gcs_proc.pid
            _spawned_gcs_proc.terminate()
            try:
                _spawned_gcs_proc.wait(timeout=3.0)
            except subprocess.TimeoutExpired:
                _spawned_gcs_proc.kill()
                try:
                    _spawned_gcs_proc.wait(timeout=3.0)
                except subprocess.TimeoutExpired:
                    pass
                if sys.platform == "win32" and _spawned_gcs_proc.poll() is None:
                    subprocess.run(["taskkill", "/PID", str(pid), "/T", "/F"], capture_output=True, timeout=3)
                    try:
                        _spawned_gcs_proc.wait(timeout=3.0)
                    except subprocess.TimeoutExpired:
                        pass
            healer_log.info("Đã dừng tiến trình GCS quản lý PID: %d", pid)
    except Exception:
        pass
    _spawned_gcs_proc = None


def _cleanup_on_exit():
    try:
        _terminate_spawned_proc_only()
    except Exception:
        pass
    try:
        vault.close()
    except Exception:
        pass


def _handle_sigterm(_signum, _frame):
    _cleanup_on_exit()
    raise SystemExit(0)


atexit.register(_cleanup_on_exit)
try:
    signal.signal(signal.SIGTERM, _handle_sigterm)
except Exception:
    pass


if __name__ == "__main__":
    autonomous_healing_loop()
