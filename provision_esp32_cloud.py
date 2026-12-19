#!/usr/bin/env python3
"""1-command helper to point ESP32-S3, ESP32 GCS, or ESP32-CAM to a 24/7 Cloud Server."""

from __future__ import annotations

import argparse
import json
import os
import sys
import time
from urllib.parse import urlparse, urlunparse


BASE_DIR = os.path.dirname(os.path.abspath(__file__))
DEFAULT_CFG_PATH = os.path.join(BASE_DIR, "gcs_local_config.json")


def normalize_target_url(base_url: str, role: str = "buoy") -> str:
    """Normalize a user-provided Cloud Server or Firebase RTDB URL for the target board role."""
    raw = (base_url or "").strip()
    if not raw:
        raise ValueError("URL may chu khong duoc de trong")
    if not raw.startswith(("http://", "https://")):
        raise ValueError("URL phai bat dau bang http:// hoac https://")

    parsed = urlparse(raw)
    if not parsed.netloc:
        raise ValueError("URL thieu ten mien hoac IP may chu")

    host_l = parsed.netloc.lower()
    is_rtdb = ".firebasedatabase.app" in host_l or ".firebaseio.com" in host_l
    clean_path = (parsed.path or "").rstrip("/")

    if is_rtdb:
        for suffix in ("/api/ingest", "/api/cam_upload"):
            if clean_path.endswith(suffix):
                clean_path = clean_path[: -len(suffix)]
        return urlunparse((parsed.scheme, parsed.netloc, clean_path, "", "", "")).rstrip("/")

    role_l = (role or "buoy").strip().lower()
    expected_ep = "/api/cam_upload" if role_l == "cam" else "/api/ingest"
    if not clean_path or clean_path == "/":
        clean_path = expected_ep
    elif role_l == "cam" and clean_path.endswith("/api/ingest"):
        clean_path = clean_path[: -len("/api/ingest")] + "/api/cam_upload"
    elif role_l != "cam" and not clean_path.endswith("/api/ingest"):
        clean_path = clean_path + expected_ep

    return urlunparse((parsed.scheme, parsed.netloc, clean_path, "", parsed.query, ""))


def resolve_ingest_key(cli_key: str | None = None, cfg_path: str = DEFAULT_CFG_PATH) -> str:
    """Resolve ingest key from CLI, environment variables, or local gcs_local_config.json."""
    if cli_key and cli_key.strip():
        return cli_key.strip()
    for env_name in ("USV_INGEST_KEY", "GCS_ADMIN_TOKEN"):
        val = (os.environ.get(env_name) or "").strip()
        if val:
            return val
    if os.path.isfile(cfg_path):
        try:
            with open(cfg_path, "r", encoding="utf-8") as fh:
                cfg = json.load(fh)
            for k in ("usv_ingest_key", "admin_token", "gcs_admin_token"):
                val = str(cfg.get(k) or "").strip()
                if val:
                    return val
        except (OSError, ValueError):
            pass
    return ""


def resolve_discord_url(cli_url: str | None = None, cfg_path: str = DEFAULT_CFG_PATH) -> str:
    """Resolve Discord Webhook URL from CLI, DISCORD_WEBHOOK_URL env, or gcs_local_config.json."""
    cand = (cli_url or "").strip()
    if not cand:
        cand = (os.environ.get("DISCORD_WEBHOOK_URL") or "").strip()
    if not cand and os.path.isfile(cfg_path):
        try:
            with open(cfg_path, "r", encoding="utf-8") as fh:
                cfg = json.load(fh)
            cand = str(cfg.get("discord") or "").strip()
        except (OSError, ValueError):
            cand = ""
    if cand and not (
        cand.startswith("https://discord.com/api/webhooks/")
        or cand.startswith("https://discordapp.com/api/webhooks/")
    ):
        raise ValueError("Discord Webhook URL phai bat dau bang https://discord.com/api/webhooks/")
    return cand


def _mask_secret(secret: str) -> str:
    if not secret:
        return "<EMPTY>"
    if len(secret) <= 6:
        return "***"
    return f"{secret[:3]}****{secret[-2:]}"


def provision_port(
    port: str,
    target_url: str | None,
    ingest_key: str,
    role: str = "buoy",
    baud: int = 115200,
    timeout_s: float = 4.0,
    discord_url: str = "",
    test_discord: bool = False,
) -> dict:
    """Send SRV_URL, optional SRV_KEY, and optional DC_URL / DISCORD_TEST over USB Serial without reset."""
    try:
        import serial  # type: ignore
    except ImportError as exc:
        raise RuntimeError("Thieu pyserial. Hay cai dat: pip install pyserial") from exc

    cmds: list[str] = []
    if target_url:
        cmds.append(f"SRV_URL:{target_url}")
    if ingest_key and target_url:
        cmds.append(f"SRV_KEY:{ingest_key}")
    if discord_url:
        cmds.append(f"DC_URL:{discord_url}")
    if test_discord:
        cmds.append("DISCORD_TEST")

    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.2
    ser.write_timeout = 1.0
    ser.dtr = False
    ser.rts = False

    lines: list[str] = []
    try:
        ser.open()
        time.sleep(0.35)
        try:
            ser.reset_input_buffer()
        except Exception:
            pass
        for cmd in cmds:
            ser.write((cmd + "\n").encode("utf-8"))
            ser.flush()
            time.sleep(0.25)

        wait_sec = max(8.0 if test_discord else 1.0, float(timeout_s))
        deadline = time.monotonic() + wait_sec
        while time.monotonic() < deadline:
            raw = ser.readline()
            if not raw:
                continue
            txt = raw.decode("utf-8", errors="ignore").strip()
            if txt:
                lines.append(txt)
    finally:
        try:
            if ser.is_open:
                ser.close()
        except Exception:
            pass

    joined = "\n".join(lines)
    ack_url = ("SRV_URL" in joined) or ("srv_url" in joined) or ("Luu" in joined) or ("Da luu" in joined)
    ack_dc = ("Discord Webhook URL" in joined) or ("DC_URL" in joined) or ("[GCS-DISCORD]" in joined)
    return {
        "port": port,
        "role": role,
        "target_url": target_url or "",
        "key_sent": bool(ingest_key and target_url),
        "discord_sent": bool(discord_url),
        "ack_url": ack_url,
        "ack_discord": ack_dc,
        "rx_lines": lines,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Cau hinh nhanh ESP32-S3 / ESP32 GCS / ESP32-CAM day du lieu thang len Cloud Server 24/7 va Discord."
    )
    parser.add_argument("--url", default="", help="URL Render Cloud (vd: https://app.onrender.com) hoac Firebase RTDB")
    parser.add_argument("--port", required=True, help="Cong COM/tty, nhieu cong cach nhau bang dau phay (vd: COM13,COM14)")
    parser.add_argument(
        "--role",
        default="buoy",
        choices=("buoy", "gcs", "cam"),
        help="Loai bo mac dinh (buoy/gcs -> /api/ingest, cam -> /api/cam_upload)",
    )
    parser.add_argument("--key", default=None, help="USV_INGEST_KEY / GCS_ADMIN_TOKEN (tu dong doc env/config neu bo trong)")
    parser.add_argument("--discord", default=None, help="Discord Webhook URL nap vao NVS Tram bo GCS (DC_URL)")
    parser.add_argument("--sync-discord", action="store_true", help="Tu dong lay Discord Webhook tu env/gcs_local_config.json")
    parser.add_argument("--test-discord", action="store_true", help="Gui lenh DISCORD_TEST kiem tra gui thu Discord ngay")
    parser.add_argument("--baud", type=int, default=115200, help="Toc do Serial baud (mac dinh 115200)")
    args = parser.parse_args(argv)

    target_url = normalize_target_url(args.url, role=args.role) if args.url.strip() else ""
    discord_url = resolve_discord_url(args.discord) if (args.discord is not None or args.sync_discord) else ""
    if not target_url and not discord_url and not args.test_discord:
        print("[!] Can cung cap --url hoac --discord / --sync-discord / --test-discord.", file=sys.stderr)
        return 2

    ingest_key = resolve_ingest_key(args.key) if target_url else ""
    ports = [p.strip() for p in args.port.split(",") if p.strip()]
    if not ports:
        print("[!] Khong co cong Serial hop le trong --port.", file=sys.stderr)
        return 2

    if target_url:
        print(f"[CLOUD-PROVISION] Target URL ({args.role}): {target_url}")
        print(f"[CLOUD-PROVISION] Ingest Key: {_mask_secret(ingest_key)}")
    if discord_url:
        print(f"[CLOUD-PROVISION] Discord Webhook: CAU HINH ({len(discord_url)} ky tu, da an URL)")

    had_error = False
    for port in ports:
        try:
            res = provision_port(
                port,
                target_url or None,
                ingest_key,
                role=args.role,
                baud=args.baud,
                discord_url=discord_url,
                test_discord=bool(args.test_discord),
            )
            print(
                f"[OK] {port}: SRV_URL={bool(res['target_url'])} (ACK={res['ack_url']}) | "
                f"DC_URL={res['discord_sent']} (ACK={res['ack_discord']})"
            )
            for ln in res["rx_lines"][:12]:
                if "SRV_KEY" not in ln and "DC_URL" not in ln and "discord.com/api/webhooks" not in ln:
                    print(f"     <- {ln}")
        except Exception as exc:
            had_error = True
            print(f"[ERR] {port}: {exc}", file=sys.stderr)
    return 1 if had_error else 0


if __name__ == "__main__":
    raise SystemExit(main())
