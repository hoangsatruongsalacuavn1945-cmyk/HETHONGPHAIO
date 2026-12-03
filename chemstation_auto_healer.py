#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
CHEMSTATION AI — AUTONOMOUS SELF-HEALING ENGINE (Hardened)
- Per-cell battery protection (1S..4S safe, never trips goto=1 on healthy 1S/2S packs).
- Managed Popen lifecycle with terminate/taskkill fallback when psutil is absent.
- Accurate healing counters (issues_healed increments only after verified recovery).
- No external CSV/log os.replace() races (gcs_web_server/usv_protocol handle rotation).
"""

import collections
import datetime as dt
import json
import logging
import os
import subprocess
import sys
import threading
import time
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

_last_ct1_cmd_ts = 0.0
_last_clean_cmd_ts = 0.0
_last_rth_cmd_ts = 0.0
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


def persist_healer_status():
    """Atomically write auto_healer_status.json."""
    try:
        with stats_lock:
            snap = dict(healer_stats)
            snap["recent_incidents"] = list(healer_stats["recent_incidents"])
            snap["last_check"] = dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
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
    try:
        url = f"{SERVER_URL}/api/cmd?{query_str}"
        headers = {"User-Agent": "ChemStationAutoHealer/1.0", "Content-Type": "application/json"}
        if GCS_ADMIN_TOKEN:
            headers["X-GCS-Token"] = GCS_ADMIN_TOKEN
        req = urllib.request.Request(url, data=b"{}", headers=headers, method="POST")
        with urllib.request.urlopen(req, timeout=2.5) as resp:
            return resp.status == 200
    except Exception as exc:
        healer_log.warning("Gửi lệnh khẩn cấp (%s) thất bại: %s", query_str, exc)
        return False


def _terminate_managed_proc():
    """Terminate previously spawned gcs_web_server.py handle or psutil processes."""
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
                    if sys.platform == "win32":
                        subprocess.run(["taskkill", "/PID", str(pid), "/F"], capture_output=True, timeout=3)
                healer_log.info("Đã dừng tiến trình GCS quản lý PID: %d", pid)
        except Exception:
            pass
        _spawned_gcs_proc = None

    if psutil:
        for p in psutil.process_iter(["pid", "name", "cmdline"]):
            try:
                cmdline = " ".join(p.info.get("cmdline") or [])
                if "gcs_web_server.py" in cmdline and p.pid != os.getpid():
                    p.kill()
                    try:
                        p.wait(timeout=5)
                    except Exception:
                        pass
                    healer_log.info("Đã chấm dứt tiến trình cũ PID: %d", p.pid)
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
        time.sleep(2.0)
        recovered = is_gcs_server_responding()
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


def check_and_heal_hardware_telemetry():
    """Monitor telemetry for mud contact, ADC saturation, and per-cell low battery."""
    global _last_ct1_cmd_ts, _last_clean_cmd_ts, _last_rth_cmd_ts
    t = get_telemetry_snapshot()
    if not t:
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
    cells = calc_battery_cell_count(bat_val)
    v_cell = (bat_val / cells) if cells > 0 else 0.0
    is_low_bat = (cells > 0 and v_cell < 3.26) or bool(alr & 0x02) or (bat_val > 1.0 and 0 < bat_pct <= 15)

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


def check_and_verify_python_code():
    """Verify syntax of core Python modules via py_compile only when mtime changes."""
    py_files = ["usv_protocol.py", "gcs_web_server.py", "gsheets_live_bridge.py", "ai_client.py", "export_components_to_excel.py"]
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


def autonomous_healing_loop():
    """Main autonomous self-healing loop."""
    healer_log.info("==================================================================")
    healer_log.info("CHEMSTATION AI — AUTO-HEALER ENGINE ĐÃ KHỞI CHẠY")
    healer_log.info("==================================================================")

    last_code_check = 0.0
    try:
        while True:
            try:
                with stats_lock:
                    healer_stats["total_checks"] += 1

                check_and_heal_server_health()
                check_and_heal_hardware_telemetry()

                now = time.time()
                if now - last_code_check > 30.0:
                    last_code_check = now
                    check_and_verify_python_code()

                persist_healer_status()
            except Exception as loop_exc:
                healer_log.error("Ngoại lệ trong vòng lặp Healer: %s", loop_exc)

            time.sleep(2.0)
    except KeyboardInterrupt:
        healer_log.info("Auto-Healer dừng bởi người dùng. Đang dọn tiến trình con...")
        _terminate_managed_proc()


if __name__ == "__main__":
    autonomous_healing_loop()
