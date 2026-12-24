#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""SQLite WAL ingestion & device heartbeat store for USV ChemStation AI Server."""

import csv
import hashlib
import io
import json
import os
import sqlite3
import threading
import time
import uuid
from datetime import datetime, timezone

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
DB_PATH = os.path.join(BASE_DIR, "data", "usv_cloud_telemetry.db")

_db_lock = threading.RLock()
_db_ready = False
_cached_row_count = None
_last_chain_hash = None
_shared_conn = None
_shared_db_path = None
_open_conns = set()


def _canonical_telemetry_payload(
    ts_epoch: float,
    device_id: str,
    seq: int,
    ph: float,
    tds: float,
    ntu: float,
    temp: float,
    do_val: float,
    wqi: float,
    qcvn: str,
    lat: float,
    lng: float,
    dep: float,
) -> str:
    return (
        f"{float(ts_epoch):.3f}|{device_id}|{int(seq)}|"
        f"{float(ph):.4f}|{float(tds):.3f}|{float(ntu):.3f}|{float(temp):.3f}|{float(do_val):.4f}|"
        f"{float(wqi):.3f}|{qcvn}|{float(lat):.6f}|{float(lng):.6f}|{float(dep):.3f}"
    )


def _sha256_hex(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def close_all_connections() -> None:
    """Close shared and tracked SQLite connections safely."""
    global _shared_conn, _shared_db_path
    with _db_lock:
        conns = list(_open_conns)
        _open_conns.clear()
        if _shared_conn is not None and _shared_conn not in conns:
            conns.append(_shared_conn)
        _shared_conn = None
        _shared_db_path = None
        for c in conns:
            try:
                c.close()
            except Exception:
                pass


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
    """Return the shared persistent SQLite connection under _db_lock (prevents FD leak under ThreadingHTTPServer)."""
    global _shared_conn, _shared_db_path
    with _db_lock:
        if _shared_conn is not None and _shared_db_path == DB_PATH:
            return _shared_conn
        if _shared_conn is not None:
            try:
                _open_conns.discard(_shared_conn)
                _shared_conn.close()
            except Exception:
                pass
            _shared_conn = None
            _shared_db_path = None
        conn = sqlite3.connect(DB_PATH, timeout=5.0, check_same_thread=False)
        conn.execute("PRAGMA journal_mode=WAL;")
        conn.execute("PRAGMA synchronous=NORMAL;")
        conn.execute("PRAGMA busy_timeout=5000;")
        _open_conns.add(conn)
        _shared_conn = conn
        _shared_db_path = DB_PATH
        return conn


def init_db(db_path: str = None) -> bool:
    global DB_PATH, _db_ready, _cached_row_count, _last_chain_hash
    with _db_lock:
        if db_path and db_path != DB_PATH:
            close_all_connections()
            DB_PATH = db_path
            _db_ready = False
            _cached_row_count = None
            _last_chain_hash = None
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
                lidar_pwm INTEGER DEFAULT 180,
                payload_sha256 TEXT DEFAULT '',
                chain_hash TEXT DEFAULT ''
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
            ("payload_sha256", "TEXT DEFAULT ''"),
            ("chain_hash", "TEXT DEFAULT ''"),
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
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS device_shadows (
                device_id TEXT PRIMARY KEY,
                desired_json TEXT NOT NULL DEFAULT '{}',
                reported_json TEXT NOT NULL DEFAULT '{}',
                version INTEGER NOT NULL DEFAULT 1,
                updated_epoch REAL NOT NULL
            );
            """
        )
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS command_ledger (
                cmd_id TEXT PRIMARY KEY,
                device_id TEXT NOT NULL,
                cmd_str TEXT NOT NULL,
                status TEXT NOT NULL,
                priority INTEGER NOT NULL DEFAULT 0,
                created_epoch REAL NOT NULL,
                delivered_epoch REAL DEFAULT 0.0,
                acked_epoch REAL DEFAULT 0.0
            );
            """
        )
        conn.commit()
        if _cached_row_count is None:
            _cached_row_count = int(conn.execute("SELECT COUNT(*) FROM telemetry_records").fetchone()[0])
        if _last_chain_hash is None:
            row_ch = conn.execute(
                "SELECT chain_hash FROM telemetry_records WHERE chain_hash != '' ORDER BY id DESC LIMIT 1"
            ).fetchone()
            _last_chain_hash = str(row_ch[0]) if row_ch and row_ch[0] else "GENESIS"
        _db_ready = True
        return True


def record_telemetry(row: dict, device_id: str = "USV-BUOY-01", client_ip: str = "", pollution_sev: float = 0.0) -> int:
    global _cached_row_count, _last_chain_hash
    now_ep = round(time.time(), 3)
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

    seq_val = _opt_int(row, "seq", 0)
    ph_val = round(_opt_float(row, "ph", 0.0), 4)
    tds_val = round(_opt_float(row, "tds", 0.0), 3)
    ntu_val = round(_opt_float(row, "ntu", 0.0), 3)
    temp_val = round(_opt_float(row, "temp", 0.0), 3)
    do_val = round(_opt_float(row, "do", 0.0), 4)
    wqi_r = round(wqi_val, 3)
    qcvn_s = str(row.get("qcvn") or "--")[:24]
    lat_val = round(_opt_float(row, "lat", 0.0), 6)
    lng_val = round(_opt_float(row, "lng", 0.0), 6)
    dep_val = round(_opt_float(row, "dep", 0.0), 3)

    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        prev_hash = _last_chain_hash or "GENESIS"
        canon = _canonical_telemetry_payload(
            now_ep, dev, seq_val, ph_val, tds_val, ntu_val, temp_val, do_val, wqi_r, qcvn_s, lat_val, lng_val, dep_val
        )
        pay_sha = _sha256_hex(canon)
        chain_sha = _sha256_hex(f"{prev_hash}|{pay_sha}")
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
                    cam_oil_pct, cam_debris_pct, cam_anomaly, cam_person_detected, lidar_pwm,
                    payload_sha256, chain_hash
                ) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
                """,
                (
                    now_ep, dev, ip, link, seq_val,
                    ph_val, tds_val, ntu_val, temp_val, do_val, wqi_r, qcvn_s,
                    _opt_float(row, "bat", 0.0), _opt_float(row, "amp", 0.0),
                    _opt_float(row, "solv", 0.0), _opt_float(row, "solw", 0.0),
                    lat_val, lng_val, _opt_float(row, "hdg", 0.0), dep_val,
                    _opt_float(row, "dist_f", -1.0), _opt_float(row, "dist_l", -1.0),
                    _opt_float(row, "dist_r", -1.0), _opt_float(row, "sonar_f_cm", -1.0),
                    _opt_float(row, "lidar_cm", -1.0), 1 if row.get("ads1115") else 0,
                    float(pollution_sev or 0.0),
                    _opt_float(row, "air_temp", 0.0), _opt_float(row, "air_hum", 0.0),
                    _opt_float(row, "dew_point", 0.0), _opt_float(row, "hcsr04_cm", -1.0),
                    cam_cls, cam_lbl, cam_alg, cam_mud, cam_oil, cam_deb, cam_anom, cam_person, lidar_pwm,
                    pay_sha, chain_sha,
                ),
            )
            _last_chain_hash = chain_sha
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
                global _shared_conn, _shared_db_path
                try:
                    _open_conns.discard(conn)
                    conn.close()
                except Exception:
                    pass
                if _shared_conn is conn:
                    _shared_conn = None
                    _shared_db_path = None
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


def verify_evidence_chain(limit: int = 500) -> dict:
    """Verify SHA-256 payload & linked chain hashes over recent telemetry records."""
    safe_limit = max(1, min(int(limit or 500), 5000))
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        rows = conn.execute(
            """
            SELECT id, ts_epoch, device_id, seq, ph, tds, ntu, temp, do_val, wqi, qcvn,
                   lat, lng, dep, COALESCE(payload_sha256, ''), COALESCE(chain_hash, '')
            FROM telemetry_records
            WHERE chain_hash != ''
            ORDER BY id DESC
            LIMIT ?
            """,
            (safe_limit,),
        ).fetchall()
        rows.reverse()
        if not rows:
            return {"ok": True, "valid": True, "checked_rows": 0, "head_hash": "GENESIS", "broken_ids": []}
        first_id = int(rows[0][0])
        prev_row = conn.execute(
            "SELECT chain_hash FROM telemetry_records WHERE id < ? AND chain_hash != '' ORDER BY id DESC LIMIT 1",
            (first_id,),
        ).fetchone()
        prev_hash = str(prev_row[0]) if prev_row and prev_row[0] else "GENESIS"

    broken: list[int] = []
    for r in rows:
        rec_id = int(r[0])
        canon = _canonical_telemetry_payload(
            r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13]
        )
        exp_pay = _sha256_hex(canon)
        exp_chain = _sha256_hex(f"{prev_hash}|{exp_pay}")
        stored_pay = str(r[14] or "")
        stored_chain = str(r[15] or "")
        if stored_pay != exp_pay or stored_chain != exp_chain:
            broken.append(rec_id)
        prev_hash = stored_chain or exp_chain

    return {
        "ok": True,
        "valid": len(broken) == 0,
        "checked_rows": len(rows),
        "head_hash": prev_hash,
        "broken_ids": broken,
    }


def _load_json_dict(raw: str) -> dict:
    try:
        parsed = json.loads(raw or "{}")
        return parsed if isinstance(parsed, dict) else {}
    except (TypeError, ValueError):
        return {}


def update_shadow_desired(device_id: str, desired_patch: dict) -> dict:
    dev = (device_id or "USV-S3-01")[:48]
    now_ep = round(time.time(), 3)
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        row = conn.execute(
            "SELECT desired_json, reported_json, version FROM device_shadows WHERE device_id = ?",
            (dev,),
        ).fetchone()
        desired = _load_json_dict(row[0]) if row else {}
        reported = _load_json_dict(row[1]) if row else {}
        ver = (int(row[2]) + 1) if row else 1
        if isinstance(desired_patch, dict):
            for k, v in desired_patch.items():
                if v is None:
                    desired.pop(str(k), None)
                else:
                    desired[str(k)] = v
        conn.execute(
            """
            INSERT INTO device_shadows (device_id, desired_json, reported_json, version, updated_epoch)
            VALUES (?, ?, ?, ?, ?)
            ON CONFLICT(device_id) DO UPDATE SET
                desired_json = excluded.desired_json,
                version = excluded.version,
                updated_epoch = excluded.updated_epoch
            """,
            (dev, json.dumps(desired, ensure_ascii=False), json.dumps(reported, ensure_ascii=False), ver, now_ep),
        )
        conn.commit()
    return get_device_shadow(dev)


def update_shadow_reported(device_id: str, reported_patch: dict) -> dict:
    dev = (device_id or "USV-S3-01")[:48]
    now_ep = round(time.time(), 3)
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        row = conn.execute(
            "SELECT desired_json, reported_json, version FROM device_shadows WHERE device_id = ?",
            (dev,),
        ).fetchone()
        desired = _load_json_dict(row[0]) if row else {}
        reported = _load_json_dict(row[1]) if row else {}
        ver = (int(row[2]) + 1) if row else 1
        if isinstance(reported_patch, dict):
            for k, v in reported_patch.items():
                if v is not None:
                    reported[str(k)] = v
        conn.execute(
            """
            INSERT INTO device_shadows (device_id, desired_json, reported_json, version, updated_epoch)
            VALUES (?, ?, ?, ?, ?)
            ON CONFLICT(device_id) DO UPDATE SET
                reported_json = excluded.reported_json,
                version = excluded.version,
                updated_epoch = excluded.updated_epoch
            """,
            (dev, json.dumps(desired, ensure_ascii=False), json.dumps(reported, ensure_ascii=False), ver, now_ep),
        )
        conn.commit()
    return get_device_shadow(dev)


def get_device_shadow(device_id: str = "USV-S3-01") -> dict:
    dev = (device_id or "USV-S3-01")[:48]
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        row = conn.execute(
            "SELECT desired_json, reported_json, version, updated_epoch FROM device_shadows WHERE device_id = ?",
            (dev,),
        ).fetchone()
    if not row:
        return {"device_id": dev, "version": 0, "updated_epoch": 0.0, "desired": {}, "reported": {}, "delta": {}}
    desired = _load_json_dict(row[0])
    reported = _load_json_dict(row[1])
    delta = {k: v for k, v in desired.items() if reported.get(k) != v}
    return {
        "device_id": dev,
        "version": int(row[2]),
        "updated_epoch": float(row[3]),
        "desired": desired,
        "reported": reported,
        "delta": delta,
    }


def record_command_queued(cmd_str: str, device_id: str = "USV-S3-01", priority: bool = False) -> str:
    cmd_id = uuid.uuid4().hex[:12]
    now_ep = round(time.time(), 3)
    dev = (device_id or "USV-S3-01")[:48]
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        conn.execute(
            """
            INSERT INTO command_ledger (cmd_id, device_id, cmd_str, status, priority, created_epoch)
            VALUES (?, ?, ?, 'QUEUED', ?, ?)
            """,
            (cmd_id, dev, str(cmd_str)[:128], 1 if priority else 0, now_ep),
        )
        conn.commit()
    return cmd_id


def mark_commands_delivered(cmd_ids: list) -> int:
    clean_ids = [str(x).strip() for x in (cmd_ids or []) if str(x).strip()]
    if not clean_ids:
        return 0
    now_ep = round(time.time(), 3)
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        marks = ",".join("?" for _ in clean_ids)
        cur = conn.execute(
            f"UPDATE command_ledger SET status = 'DELIVERED', delivered_epoch = ? WHERE cmd_id IN ({marks}) AND status = 'QUEUED'",
            [now_ep, *clean_ids],
        )
        conn.commit()
        return int(cur.rowcount or 0)


def ack_commands(cmd_ids: list) -> int:
    clean_ids = [str(x).strip() for x in (cmd_ids or []) if str(x).strip()]
    if not clean_ids:
        return 0
    now_ep = round(time.time(), 3)
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        marks = ",".join("?" for _ in clean_ids)
        cur = conn.execute(
            f"UPDATE command_ledger SET status = 'ACKED', acked_epoch = ? WHERE cmd_id IN ({marks})",
            [now_ep, *clean_ids],
        )
        conn.commit()
        return int(cur.rowcount or 0)


def get_recent_commands(limit: int = 20) -> list:
    safe_limit = max(1, min(int(limit or 20), 100))
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        rows = conn.execute(
            """
            SELECT cmd_id, device_id, cmd_str, status, priority, created_epoch, delivered_epoch, acked_epoch
            FROM command_ledger
            ORDER BY created_epoch DESC
            LIMIT ?
            """,
            (safe_limit,),
        ).fetchall()
    return [
        {
            "cmd_id": r[0],
            "device_id": r[1],
            "cmd_str": r[2],
            "status": r[3],
            "priority": bool(r[4]),
            "created_epoch": float(r[5] or 0.0),
            "delivered_epoch": float(r[6] or 0.0),
            "acked_epoch": float(r[7] or 0.0),
        }
        for r in rows
    ]


def prune_old_records(retention_days: int = 30, max_rows: int = 400000) -> dict:
    """Prune telemetry rows older than retention_days and cap total stored rows.

    The newest rows (and therefore the newest SHA-256 evidence chain) are always
    preserved; only the oldest rows are trimmed so the SQLite file stays bounded
    on a 24/7 cloud server.

    Returns {"ok", "deleted", "remaining", "retention_days"}.
    """
    global _cached_row_count
    try:
        days = max(0, int(retention_days or 0))
    except Exception:
        days = 30
    try:
        cap = max(1000, int(max_rows or 400000))
    except Exception:
        cap = 400000

    deleted = 0
    with _db_lock:
        if not _db_ready:
            init_db()
        conn = _get_conn()
        if days > 0:
            cutoff = time.time() - (days * 86400.0)
            cur = conn.execute("DELETE FROM telemetry_records WHERE ts_epoch < ?", (cutoff,))
            deleted += int(cur.rowcount or 0)
        total = int(conn.execute("SELECT COUNT(*) FROM telemetry_records").fetchone()[0])
        if total > cap:
            overflow = total - cap
            cur = conn.execute(
                "DELETE FROM telemetry_records WHERE id IN "
                "(SELECT id FROM telemetry_records ORDER BY id ASC LIMIT ?)",
                (overflow,),
            )
            deleted += int(cur.rowcount or 0)
        conn.commit()
        remaining = int(conn.execute("SELECT COUNT(*) FROM telemetry_records").fetchone()[0])
        _cached_row_count = remaining
        try:
            conn.execute("PRAGMA wal_checkpoint(TRUNCATE);")
        except Exception:
            pass
    return {"ok": True, "deleted": deleted, "remaining": remaining, "retention_days": days}
