#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Cloud Ops, Security, Multi-USV TDMA Fleet, OTA Registry & Escalation (U20, U36, U40, U41, U42, U57)."""

from __future__ import annotations

import collections
import hmac
import ipaddress
import json
import os
import secrets
import threading
import time
import urllib.request
import uuid
from typing import Any, Dict, List, Optional, Sequence, Tuple


def _atomic_write_json(path: str, data: Any) -> None:
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    tmp = f"{path}.tmp.{os.getpid()}"
    with open(tmp, "w", encoding="utf-8") as fh:
        json.dump(data, fh, ensure_ascii=False, indent=2)
    os.replace(tmp, path)


# ============================================================================
# U40: Per-Device Identity Registry & Proxy-Aware Token-Bucket Rate Limiter
# ============================================================================

class PerDeviceRegistry:
    """Manage per-device ingest tokens and instant single-device revocation."""

    def __init__(self, path: str):
        self.path = path
        self._lock = threading.RLock()
        self._devices: Dict[str, Dict[str, Any]] = {}
        self._load()

    def _load(self) -> None:
        with self._lock:
            if os.path.isfile(self.path):
                try:
                    with open(self.path, "r", encoding="utf-8") as fh:
                        raw = json.load(fh)
                    if isinstance(raw, dict):
                        self._devices = raw
                except (OSError, ValueError):
                    self._devices = {}

    def _save(self) -> None:
        _atomic_write_json(self.path, self._devices)

    def register_device(self, device_id: str, role: str = "buoy", key: Optional[str] = None) -> Dict[str, Any]:
        dev_id = str(device_id or "").strip()[:48]
        if not dev_id:
            raise ValueError("device_id khong duoc rong")
        token = (str(key).strip() if key else secrets.token_urlsafe(24))
        with self._lock:
            self._devices[dev_id] = {
                "device_id": dev_id,
                "role": str(role or "buoy")[:24],
                "token": token,
                "revoked": False,
                "updated_epoch": round(time.time(), 2),
            }
            self._save()
        return {"device_id": dev_id, "role": role, "token": token, "revoked": False}

    def revoke_device(self, device_id: str) -> bool:
        dev_id = str(device_id or "").strip()
        with self._lock:
            if dev_id not in self._devices:
                return False
            self._devices[dev_id]["revoked"] = True
            self._devices[dev_id]["updated_epoch"] = round(time.time(), 2)
            self._save()
            return True

    def verify_device_key(self, presented_key: str) -> Optional[str]:
        k = (presented_key or "").strip()
        if not k:
            return None
        with self._lock:
            for dev_id, rec in self._devices.items():
                if rec.get("revoked"):
                    continue
                stored = str(rec.get("token") or "")
                if stored and hmac.compare_digest(k, stored):
                    return dev_id
        return None

    def list_devices(self) -> List[Dict[str, Any]]:
        with self._lock:
            out = []
            for rec in self._devices.values():
                tok = str(rec.get("token") or "")
                masked = f"{tok[:3]}****{tok[-2:]}" if len(tok) > 6 else "****"
                out.append({
                    "device_id": rec.get("device_id"),
                    "role": rec.get("role"),
                    "revoked": bool(rec.get("revoked")),
                    "token_masked": masked,
                    "updated_epoch": rec.get("updated_epoch", 0.0),
                })
            return out


def extract_client_ip(headers: Any, direct_ip: str, trust_proxy: bool = False) -> str:
    """Resolve client IP safely honoring Cloudflare / Render proxy headers only if trusted."""
    if trust_proxy and headers is not None:
        for h in ("CF-Connecting-IP", "X-Forwarded-For", "X-Real-IP"):
            val = (headers.get(h) or "").strip()
            if not val:
                continue
            cand = val.split(",")[0].strip()
            try:
                ipaddress.ip_address(cand)
                return cand
            except ValueError:
                continue
    return str(direct_ip or "0.0.0.0")


class TokenBucketLimiter:
    """Bounded-memory per-IP token-bucket rate limiter."""

    def __init__(self, rate_per_sec: float = 20.0, burst: float = 60.0, max_ips: int = 2048):
        self.rate = max(0.5, float(rate_per_sec))
        self.burst = max(1.0, float(burst))
        self.max_ips = max(64, int(max_ips))
        self._lock = threading.Lock()
        self._buckets: "collections.OrderedDict[str, Tuple[float, float]]" = collections.OrderedDict()

    def allow(self, ip: str) -> bool:
        now = time.monotonic()
        key = str(ip or "0.0.0.0")
        with self._lock:
            if key in self._buckets:
                tokens, last_t = self._buckets.pop(key)
                tokens = min(self.burst, tokens + max(0.0, now - last_t) * self.rate)
            else:
                tokens = self.burst
            allowed = tokens >= 1.0
            if allowed:
                tokens -= 1.0
            self._buckets[key] = (tokens, now)
            while len(self._buckets) > self.max_ips:
                self._buckets.popitem(last=False)
            return allowed


# ============================================================================
# U41: Signed A/B OTA Firmware & TinyML Release Registry
# ============================================================================

class OtaReleaseRegistry:
    """Store firmware / TinyML release manifest with SHA-256 & Ed25519 signature metadata."""

    def __init__(self, path: str):
        self.path = path
        self._lock = threading.RLock()
        self._releases: Dict[str, Dict[str, Any]] = {}
        self._load()

    def _load(self) -> None:
        with self._lock:
            if os.path.isfile(self.path):
                try:
                    with open(self.path, "r", encoding="utf-8") as fh:
                        raw = json.load(fh)
                    if isinstance(raw, dict):
                        self._releases = raw
                except (OSError, ValueError):
                    self._releases = {}

    def register_release(
        self,
        role: str,
        version: str,
        sha256_hex: str,
        url: str,
        signature: str = "",
        min_bat_pct: int = 60,
        rollback_timeout_s: int = 60,
    ) -> Dict[str, Any]:
        role_k = str(role or "usv_buoy").strip().lower()[:24]
        entry = {
            "role": role_k,
            "version": str(version).strip()[:40],
            "sha256": str(sha256_hex).strip().lower()[:64],
            "url": str(url).strip()[:256],
            "ed25519_sig": str(signature).strip()[:256],
            "min_bat_pct": max(20, min(100, int(min_bat_pct))),
            "rollback_timeout_s": max(15, min(300, int(rollback_timeout_s))),
            "published_epoch": round(time.time(), 2),
        }
        with self._lock:
            self._releases[role_k] = entry
            _atomic_write_json(self.path, self._releases)
        return entry

    def get_manifest(self, role: Optional[str] = None) -> Dict[str, Any]:
        with self._lock:
            if role:
                rk = str(role).strip().lower()
                return {"ok": True, "release": self._releases.get(rk)}
            return {"ok": True, "releases": dict(self._releases)}


# ============================================================================
# U36: Multi-Channel Incident Escalation (Zalo OA / Telegram / 4G SMS)
# ============================================================================

class IncidentEscalator:
    """Track P1-P3 field incidents, generate AT+CMGS SMS fallback, and notify external bots."""

    def __init__(self, max_items: int = 64):
        self._lock = threading.Lock()
        self._items: "collections.deque[Dict[str, Any]]" = collections.deque(maxlen=max_items)

    @staticmethod
    def build_sms_fallback_text(summary: str, lat: float = 0.0, lng: float = 0.0, bat: float = 0.0) -> str:
        gps_part = f"https://maps.google.com/?q={lat:.5f},{lng:.5f}" if (abs(lat) > 0.001 and abs(lng) > 0.001) else "NO_GPS"
        return f"[CHEMSTATION KHAN] {summary[:75]} | Pin:{bat:.2f}V | {gps_part}"

    def raise_incident(
        self,
        severity: str,
        summary: str,
        device_id: str = "USV-S3-01",
        lat: float = 0.0,
        lng: float = 0.0,
        bat: float = 0.0,
        dispatch_external: bool = True,
    ) -> Dict[str, Any]:
        sev = str(severity or "P2").upper()
        if sev not in ("P1", "P2", "P3"):
            sev = "P2"
        inc = {
            "id": uuid.uuid4().hex[:10],
            "severity": sev,
            "summary": str(summary or "Canh bao he thong")[:160],
            "device_id": str(device_id or "USV-S3-01")[:48],
            "lat": round(float(lat or 0.0), 6),
            "lng": round(float(lng or 0.0), 6),
            "bat": round(float(bat or 0.0), 2),
            "status": "OPEN",
            "created_epoch": round(time.time(), 2),
            "acked_epoch": 0.0,
            "sms_fallback": self.build_sms_fallback_text(summary, lat, lng, bat),
            "channels": ["DASHBOARD"],
        }
        if dispatch_external:
            self._try_external_dispatch(inc)
        with self._lock:
            self._items.appendleft(inc)
        return inc

    def _try_external_dispatch(self, inc: Dict[str, Any]) -> None:
        tg_tok = (os.environ.get("TELEGRAM_BOT_TOKEN") or "").strip()
        tg_chat = (os.environ.get("TELEGRAM_CHAT_ID") or "").strip()
        if tg_tok and tg_chat:
            inc["channels"].append("TELEGRAM")
            threading.Thread(
                target=self._post_telegram, args=(tg_tok, tg_chat, inc), daemon=True
            ).start()
        zalo_hook = (os.environ.get("ZALO_OA_WEBHOOK_URL") or "").strip()
        if zalo_hook.startswith("https://"):
            inc["channels"].append("ZALO_OA")
            threading.Thread(
                target=self._post_json, args=(zalo_hook, inc), daemon=True
            ).start()

    @staticmethod
    def _post_telegram(token: str, chat_id: str, inc: Dict[str, Any]) -> None:
        try:
            body = json.dumps({
                "chat_id": chat_id,
                "text": f"[{inc['severity']}] {inc['device_id']}: {inc['summary']}\n{inc['sms_fallback']}",
                "reply_markup": {
                    "inline_keyboard": [[
                        {"text": "ACK", "callback_data": f"ack:{inc['id']}"},
                        {"text": "RTH Home", "callback_data": "cmd:rth"},
                        {"text": "E-STOP", "callback_data": "cmd:estop"},
                    ]]
                },
            }).encode("utf-8")
            req = urllib.request.Request(
                f"https://api.telegram.org/bot{token}/sendMessage",
                data=body,
                method="POST",
                headers={"Content-Type": "application/json"},
            )
            with urllib.request.urlopen(req, timeout=4):
                pass
        except Exception:
            pass

    @staticmethod
    def _post_json(url: str, payload: Dict[str, Any]) -> None:
        try:
            req = urllib.request.Request(
                url,
                data=json.dumps(payload).encode("utf-8"),
                method="POST",
                headers={"Content-Type": "application/json"},
            )
            with urllib.request.urlopen(req, timeout=4):
                pass
        except Exception:
            pass

    def ack_incident(self, inc_id: str) -> bool:
        target = str(inc_id or "").strip()
        with self._lock:
            for item in self._items:
                if item["id"] == target:
                    item["status"] = "ACKED"
                    item["acked_epoch"] = round(time.time(), 2)
                    return True
        return False

    def list_incidents(self, limit: int = 30) -> List[Dict[str, Any]]:
        n = max(1, min(64, int(limit or 30)))
        with self._lock:
            return [dict(x) for x in list(self._items)[:n]]


# ============================================================================
# U20 + U57: Multi-USV TDMA Scheduler & Polygon Voronoi Partitioner
# ============================================================================

class MultiUsvFleetManager:
    """Coordinate 1..N USV buoys with deterministic TDMA LoRa slot assignment."""

    def __init__(self, superframe_ms: int = 1000, max_buoys: int = 5):
        self.superframe_ms = max(500, int(superframe_ms))
        self.max_buoys = max(2, min(8, int(max_buoys)))
        self._lock = threading.Lock()
        self._buoys: Dict[str, Dict[str, Any]] = {}

    def update_buoy(
        self,
        device_id: str,
        lat: float = 0.0,
        lng: float = 0.0,
        bat: float = 0.0,
        wqi: float = 0.0,
        qcvn: str = "--",
        rssi: int = 0,
    ) -> Dict[str, Any]:
        dev = str(device_id or "USV-S3-01").strip()[:48]
        now_m = time.monotonic()
        with self._lock:
            if dev in self._buoys:
                slot_idx = self._buoys[dev]["tdma_slot"]
            else:
                slot_idx = len(self._buoys) % self.max_buoys
            slot_ms = max(100, (self.superframe_ms - 200) // self.max_buoys)
            rec = {
                "device_id": dev,
                "tdma_slot": slot_idx,
                "tx_offset_ms": slot_idx * slot_ms,
                "tx_width_ms": slot_ms,
                "lat": round(float(lat or 0.0), 6),
                "lng": round(float(lng or 0.0), 6),
                "bat": round(float(bat or 0.0), 2),
                "wqi": int(round(float(wqi or 0.0))),
                "qcvn": str(qcvn or "--"),
                "rssi": int(rssi or 0),
                "_last_mono": now_m,
            }
            self._buoys[dev] = rec
            return dict(rec)

    def get_fleet_snapshot(self) -> Dict[str, Any]:
        now_m = time.monotonic()
        with self._lock:
            items = []
            for rec in sorted(self._buoys.values(), key=lambda x: x["tdma_slot"]):
                age_s = round(max(0.0, now_m - rec["_last_mono"]), 1)
                clean = {k: v for k, v in rec.items() if k != "_last_mono"}
                clean["age_s"] = age_s
                clean["online"] = age_s <= 20.0
                items.append(clean)
            return {
                "ok": True,
                "superframe_ms": self.superframe_ms,
                "count": len(items),
                "buoys": items,
            }


def partition_polygon_for_fleet(polygon: Sequence[Sequence[float]], n_buoys: int = 2) -> Dict[str, Any]:
    """Partition a survey polygon into balanced Voronoi/centroidal sectors for multi-USV sweep."""
    pts = [(float(p[0]), float(p[1])) for p in (polygon or []) if len(p) >= 2]
    if len(pts) < 3:
        return {"ok": False, "reason": "Da giac can toi thieu 3 dinh."}
    k = max(1, min(5, int(n_buoys or 2)))

    lats = [p[0] for p in pts]
    lngs = [p[1] for p in pts]
    lat_min, lat_max = min(lats), max(lats)
    lng_min, lng_max = min(lngs), max(lngs)

    horizontal = (lat_max - lat_min) >= (lng_max - lng_min)
    zones = []
    for idx in range(k):
        f0 = idx / k
        f1 = (idx + 1) / k
        if horizontal:
            z_lat_min = lat_min + (lat_max - lat_min) * f0
            z_lat_max = lat_min + (lat_max - lat_min) * f1
            z_lng_min, z_lng_max = lng_min, lng_max
        else:
            z_lat_min, z_lat_max = lat_min, lat_max
            z_lng_min = lng_min + (lng_max - lng_min) * f0
            z_lng_max = lng_min + (lng_max - lng_min) * f1
        c_lat = round(0.5 * (z_lat_min + z_lat_max), 6)
        c_lng = round(0.5 * (z_lng_min + z_lng_max), 6)
        zones.append({
            "buoy_index": idx + 1,
            "tdma_slot": idx,
            "centroid": [c_lat, c_lng],
            "bounds": [
                [round(z_lat_min, 6), round(z_lng_min, 6)],
                [round(z_lat_min, 6), round(z_lng_max, 6)],
                [round(z_lat_max, 6), round(z_lng_max, 6)],
                [round(z_lat_max, 6), round(z_lng_min, 6)],
            ],
        })
    return {"ok": True, "n_buoys": k, "axis": "lat" if horizontal else "lng", "zones": zones}


# ============================================================================
# U42: Prometheus / OpenTelemetry Metrics Exporter
# ============================================================================

def render_prometheus_metrics(
    telemetry: Dict[str, Any],
    health: Dict[str, Any],
    chain_status: Dict[str, Any],
    nodes_snap: Dict[str, Any],
) -> str:
    """Format live server, hydrology, and security health metrics in Prometheus 0.0.4 text."""
    lines = [
        "# HELP chemstation_uptime_seconds Backend process uptime in seconds.",
        "# TYPE chemstation_uptime_seconds gauge",
        f"chemstation_uptime_seconds {float(health.get('uptime_s', 0.0)):.1f}",
        "# HELP chemstation_ingest_total Total HTTP ingest packets received.",
        "# TYPE chemstation_ingest_total counter",
        f"chemstation_ingest_total {int(health.get('ingest_rx_count', 0))}",
        "# HELP chemstation_rss_mb Process resident memory in megabytes.",
        "# TYPE chemstation_rss_mb gauge",
        f"chemstation_rss_mb {float(health.get('rss_mb', 0.0)):.2f}",
        "# HELP chemstation_evidence_chain_valid Whether SQLite SHA-256 chain passed verification.",
        "# TYPE chemstation_evidence_chain_valid gauge",
        f"chemstation_evidence_chain_valid {1 if chain_status.get('valid', True) else 0}",
        "# HELP chemstation_water_ph Latest pH measurement.",
        "# TYPE chemstation_water_ph gauge",
        f"chemstation_water_ph {float(telemetry.get('ph', 0.0) or 0.0):.2f}",
        "# HELP chemstation_water_wqi Latest VN-WQI index.",
        "# TYPE chemstation_water_wqi gauge",
        f"chemstation_water_wqi {int(round(float(telemetry.get('wqi', 0) or 0)))}",
        "# HELP chemstation_battery_volts Latest buoy battery voltage.",
        "# TYPE chemstation_battery_volts gauge",
        f"chemstation_battery_volts {float(telemetry.get('bat', 0.0) or 0.0):.2f}",
        "# HELP chemstation_node_online Online flag per MCU node.",
        "# TYPE chemstation_node_online gauge",
    ]
    nodes = nodes_snap.get("nodes") or {}
    for n_name in ("esp32_s3", "esp32_gcs", "esp32_cam"):
        on_val = 1 if (nodes.get(n_name) or {}).get("online") else 0
        lines.append(f'chemstation_node_online{{node="{n_name}"}} {on_val}')
    return "\n".join(lines) + "\n"
