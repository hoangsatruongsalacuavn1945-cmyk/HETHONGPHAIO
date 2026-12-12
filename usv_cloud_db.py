#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""SQLite WAL ingestion & device heartbeat store for USV ChemStation AI Server."""

import csv
import io
import os
import sqlite3
import threading
import time
from datetime import datetime, timezone

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
DB_PATH = os.path.join(BASE_DIR, "data", "usv_cloud_telemetry.db")

_db_lock = threading.RLock()
_db_ready = False
_cached_row_count = None
_tls = threading.local()
_open_conns = set()


def close_all_connections() -> None:
    """Close all tracked thread-local SQLite connections (safe for DB_PATH rotation/cleanup)."""
    with _db_lock:
        conns = list(_open_conns)
        _open_conns.clear()
        for c in conns:
            try:
                c.close()
            except Exception:
                pass
        if getattr(_tls, "conn", None) is not None:
            try:
                _tls.conn.close()
            except Exception:
                pass
            _tls.conn = None
            _tls.db_path = None


def _opt_float(row: dict, key: str, default: float = -1.0) -> float:
    """Extract float from row without treating 0.0 as missing/falsy."""
    if not isinstance(row, dict):
        return default
    val = row.get(key)
    if val is None or val == "":
        return default
    try:
        return float(val)
    except (TypeError, ValueError):
        return default


def _opt_int(row: dict, key: str, default: int = 0) -> int:
    """Extract int from row without treating 0 as missing/falsy."""
    if not isinstance(row, dict):
        return default
    val = row.get(key)
    if val is None or val == "":
        return default
    try:
        return int(float(val))
    except (TypeError, ValueError):
        return default


def _get_conn() -> sqlite3.Connection:
    """Return a persistent thread-local SQLite connection configured for WAL mode."""
    conn = getattr(_tls, "conn", None)
    conn_path = getattr(_tls, "db_path", None)
    if conn is not None and conn in _open_conns and conn_path == DB_PATH:
        return conn
    if conn is not None:
        try:
            _open_conns.discard(conn)
            conn.close()
        except Exception:
            pass
    conn = sqlite3.connect(DB_PATH, timeout=5.0, check_same_thread=False)
    conn.execute("PRAGMA journal_mode=WAL;")
    conn.execute("PRAGMA synchronous=NORMAL;")
    conn.execute("PRAGMA busy_timeout=5000;")
    with _db_lock:
        _open_conns.add(conn)
    _tls.conn = conn
    _tls.db_path = DB_PATH
    return conn


def init_db(db_path: str = None) -> bool:
    global DB_PATH, _db_ready, _cached_row_count
    with _db_lock:
        if db_path and db_path != DB_PATH:
            close_all_connections()
            DB_PATH = db_path
            _db_ready = False
            _cached_row_count = None
        os.makedirs(os.path.dirname(os.path.abspath(DB_PATH)), exist_ok=True)
        conn = _get_conn()
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS telemetry_records (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                ts_epoch REAL NOT NULL,
                device_id TEXT NOT NULL,
                client_ip TEXT NOT NULL,
                link_tier TEXT,
                seq INTEGER,
                ph REAL, tds REAL, ntu REAL, temp REAL, do_val REAL, wqi REAL, qcvn TEXT,
                bat REAL, amp REAL, solv REAL, solw REAL,
                lat REAL, lng REAL, hdg REAL, dep REAL,
                dist_f REAL, dist_l REAL, dist_r REAL,
                sonar_f_cm REAL, lidar_cm REAL, ads1115 INTEGER,
                pollution_sev REAL,
                air_temp REAL DEFAULT 0.0,
                air_hum REAL DEFAULT 0.0,
                dew_point REAL DEFAULT 0.0,
                hcsr04_cm REAL DEFAULT -1.0,
                cam_ai_class INTEGER DEFAULT 0,
                cam_ai_label TEXT DEFAULT '',
                cam_algae_pct INTEGER DEFAULT 0,
                cam_mud_pct INTEGER DEFAULT 0,
                cam_oil_pct INTEGER DEFAULT 0,
                cam_debris_pct INTEGER DEFAULT 0,
                cam_anomaly INTEGER DEFAULT 0,
                cam_person_detected INTEGER DEFAULT 0,
                lidar_pwm INTEGER DEFAULT 180
            );
            """
        )
        existing_cols = {
            str(r[1]) for r in conn.execute("PRAGMA table_info(telemetry_records)").fetchall()
        }
        for col_name, col_def in (
            ("air_temp", "REAL DEFAULT 0.0"),
            ("air_hum", "REAL DEFAULT 0.0"),
            ("dew_point", "REAL DEFAULT 0.0"),
            ("hcsr04_cm", "REAL DEFAULT -1.0"),
            ("cam_ai_class", "INTEGER DEFAULT 0"),
            ("cam_ai_label", "TEXT DEFAULT ''"),
            ("cam_algae_pct", "INTEGER DEFAULT 0"),
            ("cam_mud_pct", "INTEGER DEFAULT 0"),
            ("cam_oil_pct", "INTEGER DEFAULT 0"),
            ("cam_debris_pct", "INTEGER DEFAULT 0"),
            ("cam_anomaly", "INTEGER DEFAULT 0"),
            ("cam_person_detected", "INTEGER DEFAULT 0"),
            ("lidar_pwm", "INTEGER DEFAULT 180"),
        ):
            if col_name not in existing_cols:
                conn.execute(f"ALTER TABLE telemetry_records ADD COLUMN {col_name} {col_def};")
        conn.execute("CREATE INDEX IF NOT EXISTS idx_tele_dev_ts ON telemetry_records(device_id, ts_epoch DESC);")
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS device_heartbeats (
                device_id TEXT PRIMARY KEY,
                client_ip TEXT NOT NULL,
                link_tier TEXT,
                last_seen_epoch REAL NOT NULL,
                rssi INTEGER,
                packets_rx INTEGER NOT NULL DEFAULT 1
            );
            """
        )
        conn.commit()
        if _cached_row_count is None:
            _cached_row_count = int(conn.execute("SELECT COUNT(*) FROM telemetry_records").fetchone()[0])
        _db_ready = True
        return True


def record_telemetry(row: dict, device_id: str = "USV-BUOY-01", client_ip: str = "", pollution_sev: float = 0.0) -> int:
    global _cached_row_count
    now_ep = time.time()
    dev = (device_id or "USV-BUOY-01")[:48]
    ip = (client_ip or "")[:48]
    link = str(row.get("link_tier") or "WIFI_CLOUD")[:32]
    rssi = _opt_int(row, "rssi", 0)
    cam_ai = row.get("cam_ai") if isinstance(row.get("cam_ai"), dict) else {}
    cam_cls = _opt_int(row, "cam_ai_class", _opt_int(cam_ai, "class_id", 0))
    cam_lbl = str(row.get("cam_ai_label") if row.get("cam_ai_label") not in (None, "") else (cam_ai.get("label") or ""))[:24]
    cam_alg = _opt_int(row, "cam_algae_pct", _opt_int(cam_ai, "algae_pct", 0))
    cam_mud = _opt_int(row, "cam_mud_pct", _opt_int(cam_ai, "mud_pct", 0))
    cam_oil = _opt_int(row, "cam_oil_pct", _opt_int(cam_ai, "oil_pct", 0))
    cam_deb = _opt_int(row, "cam_debris_pct", _opt_int(cam_ai, "debris_pct", 0))
    cam_anom_raw = row.get("cam_anomaly") if "cam_anomaly" in row else cam_ai.get("anomaly", 0)
    cam_anom = 1 if bool(cam_anom_raw) else 0
    cam_person_raw = row.get("cam_person_detected") if "cam_person_detected" in row else cam_ai.get("person_detected", 0)
    cam_person = 1 if bool(cam_person_raw) else 0
    lidar_pwm = _opt_int(row, "lidar_pwm", 180)
    wqi_val = _opt_float(row, "vn_wqi", _opt_float(row, "wqi", 0.0))

    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        try:
            conn.execute(
                """
                INSERT INTO telemetry_records (
                    ts_epoch, device_id, client_ip, link_tier, seq,
                    ph, tds, ntu, temp, do_val, wqi, qcvn,
                    bat, amp, solv, solw, lat, lng, hdg, dep,
                    dist_f, dist_l, dist_r, sonar_f_cm, lidar_cm, ads1115, pollution_sev,
                    air_temp, air_hum, dew_point, hcsr04_cm,
                    cam_ai_class, cam_ai_label, cam_algae_pct, cam_mud_pct,
                    cam_oil_pct, cam_debris_pct, cam_anomaly, cam_person_detected, lidar_pwm
                ) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
                """,
                (
                    now_ep, dev, ip, link, _opt_int(row, "seq", 0),
                    _opt_float(row, "ph", 0.0), _opt_float(row, "tds", 0.0),
                    _opt_float(row, "ntu", 0.0), _opt_float(row, "temp", 0.0),
                    _opt_float(row, "do", 0.0), wqi_val,
                    str(row.get("qcvn") or "--")[:24],
                    _opt_float(row, "bat", 0.0), _opt_float(row, "amp", 0.0),
                    _opt_float(row, "solv", 0.0), _opt_float(row, "solw", 0.0),
                    _opt_float(row, "lat", 0.0), _opt_float(row, "lng", 0.0),
                    _opt_float(row, "hdg", 0.0), _opt_float(row, "dep", 0.0),
                    _opt_float(row, "dist_f", -1.0), _opt_float(row, "dist_l", -1.0),
                    _opt_float(row, "dist_r", -1.0), _opt_float(row, "sonar_f_cm", -1.0),
                    _opt_float(row, "lidar_cm", -1.0), 1 if row.get("ads1115") else 0,
                    float(pollution_sev or 0.0),
                    _opt_float(row, "air_temp", 0.0), _opt_float(row, "air_hum", 0.0),
                    _opt_float(row, "dew_point", 0.0), _opt_float(row, "hcsr04_cm", -1.0),
                    cam_cls, cam_lbl, cam_alg, cam_mud, cam_oil, cam_deb, cam_anom, cam_person, lidar_pwm,
                ),
            )
            conn.execute(
                """
                INSERT INTO device_heartbeats (device_id, client_ip, link_tier, last_seen_epoch, rssi, packets_rx)
                VALUES (?, ?, ?, ?, ?, 1)
                ON CONFLICT(device_id) DO UPDATE SET
                    client_ip = excluded.client_ip,
                    link_tier = excluded.link_tier,
                    last_seen_epoch = excluded.last_seen_epoch,
                    rssi = excluded.rssi,
                    packets_rx = device_heartbeats.packets_rx + 1
                """,
                (dev, ip, link, now_ep, rssi),
            )
            conn.commit()
            if _cached_row_count is None:
                _cached_row_count = int(conn.execute("SELECT COUNT(*) FROM telemetry_records").fetchone()[0])
            else:
                _cached_row_count += 1
            return int(_cached_row_count)
        except sqlite3.Error as exc:
            try:
                conn.rollback()
            except Exception:
                pass
            if isinstance(exc, sqlite3.OperationalError):
                try:
                    _open_conns.discard(conn)
                    conn.close()
                except Exception:
                    pass
                _tls.conn = None
            raise


def get_db_summary() -> dict:
    global _cached_row_count
    now_ep = time.time()
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        if _cached_row_count is None:
            total = int(conn.execute("SELECT COUNT(*) FROM telemetry_records").fetchone()[0])
            _cached_row_count = total
        else:
            total = int(_cached_row_count)
        rows = conn.execute(
            "SELECT device_id, client_ip, link_tier, last_seen_epoch, rssi, packets_rx "
            "FROM device_heartbeats ORDER BY last_seen_epoch DESC LIMIT 12"
        ).fetchall()
        devices = []
        for d_id, ip, link, last_ep, rssi, pkts in rows:
            age_s = round(max(0.0, now_ep - float(last_ep)), 1)
            devices.append({
                "device_id": d_id,
                "ip": ip,
                "link_tier": link,
                "age_s": age_s,
                "online": age_s <= 15.0,
                "rssi": rssi,
                "packets_rx": pkts,
            })
        size_kb = round(os.path.getsize(DB_PATH) / 1024.0, 1) if os.path.exists(DB_PATH) else 0.0
        return {"total_rows": total, "db_size_kb": size_kb, "devices": devices}


def _sanitize_csv_cell(val):
    """Neutralize spreadsheet formula injection characters (=, +, -, @, tab, CR, LF) in string cells."""
    if isinstance(val, str) and val:
        stripped = val.lstrip(" \t\r\n")
        if val[0] in ("=", "+", "-", "@", "\t", "\r", "\n") or (stripped and stripped[0] in ("=", "+", "-", "@")):
            return "'" + val
    return val


def export_csv_bytes(limit: int = 5000) -> bytes:
    """Export recent SQLite telemetry rows as UTF-8 BOM CSV bytes."""
    safe_limit = max(1, min(int(limit or 5000), 20000))
    cols = [
        "id", "ts_epoch", "ts_iso", "device_id", "client_ip", "link_tier", "seq",
        "ph", "tds", "ntu", "temp", "do_val", "wqi", "qcvn",
        "bat", "amp", "solv", "solw", "lat", "lng", "hdg", "dep",
        "dist_f", "dist_l", "dist_r", "sonar_f_cm", "lidar_cm", "ads1115", "pollution_sev",
        "air_temp", "air_hum", "dew_point", "hcsr04_cm",
        "cam_ai_class", "cam_ai_label", "cam_algae_pct", "cam_mud_pct",
        "cam_oil_pct", "cam_debris_pct", "cam_anomaly", "cam_person_detected", "lidar_pwm",
    ]
    buf = io.StringIO()
    writer = csv.writer(buf)
    writer.writerow(cols)
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        rows = conn.execute(
            """
            SELECT id, ts_epoch, device_id, client_ip, link_tier, seq,
                   ph, tds, ntu, temp, do_val, wqi, qcvn,
                   bat, amp, solv, solw, lat, lng, hdg, dep,
                   dist_f, dist_l, dist_r, sonar_f_cm, lidar_cm, ads1115, pollution_sev,
                   COALESCE(air_temp, 0.0), COALESCE(air_hum, 0.0), COALESCE(dew_point, 0.0), COALESCE(hcsr04_cm, -1.0),
                   COALESCE(cam_ai_class, 0), COALESCE(cam_ai_label, ''), COALESCE(cam_algae_pct, 0), COALESCE(cam_mud_pct, 0),
                   COALESCE(cam_oil_pct, 0), COALESCE(cam_debris_pct, 0), COALESCE(cam_anomaly, 0), COALESCE(cam_person_detected, 0), COALESCE(lidar_pwm, 180)
            FROM telemetry_records
            ORDER BY id DESC
            LIMIT ?
            """,
            (safe_limit,),
        ).fetchall()
    for r in rows:
        ts_ep = float(r[1] or 0.0)
        ts_iso = datetime.fromtimestamp(ts_ep, tz=timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        writer.writerow([_sanitize_csv_cell(c) for c in (r[0], f"{ts_ep:.3f}", ts_iso, *r[2:])])
    return buf.getvalue().encode("utf-8-sig")
