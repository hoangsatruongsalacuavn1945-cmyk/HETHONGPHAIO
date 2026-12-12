#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""One-click full-system sync & update: bundle LCD source -> run tests -> flash ESP32s -> broadcast config -> deploy Firebase."""

import argparse
import json
import os
import shutil
import subprocess
import sys
import time

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CFG_PATH = os.path.join(ROOT_DIR, "gcs_local_config.json")
PIO_EXE = os.path.join(os.path.expanduser("~"), ".platformio", "penv", "Scripts", "pio.exe")


def run_step(cmd, cwd=ROOT_DIR, check=True):
    print(f"\n>>> {' '.join(cmd)}")
    res = subprocess.run(cmd, cwd=cwd)
    if check and res.returncode != 0:
        raise RuntimeError(f"Command failed with exit code {res.returncode}: {' '.join(cmd)}")
    return res.returncode


def rebuild_lcd_bundle():
    files = []
    for rel_p in ("src/ground_station/gcs_ui_tft.cpp", "src/ground_station/gcs_config.h"):
        abs_p = os.path.join(ROOT_DIR, *rel_p.split("/"))
        if not os.path.isfile(abs_p):
            raise FileNotFoundError(f"Missing LCD source file: {abs_p}")
        with open(abs_p, "r", encoding="utf-8", errors="replace") as fh:
            txt = fh.read()
        files.append({"path": rel_p, "lines": len(txt.splitlines()), "content": txt})
    out_p = os.path.join(ROOT_DIR, "public", "lcd_code_bundle.json")
    tmp_p = f"{out_p}.tmp.{os.getpid()}"
    try:
        with open(tmp_p, "w", encoding="utf-8") as fh:
            json.dump({"ok": True, "files": files}, fh, ensure_ascii=False)
        os.replace(tmp_p, out_p)
    except Exception:
        if os.path.exists(tmp_p):
            try:
                os.remove(tmp_p)
            except OSError:
                pass
        raise
    print(f"[SYNC] Rebuilt {out_p} ({len(files)} files)")


def detect_board_ports():
    """Return dict {'s3': COMx or None, 'gcs': COMy or None} using USB bridge descriptions."""
    out = {"s3": None, "gcs": None}
    try:
        from serial.tools import list_ports
        for p in list_ports.comports():
            desc = (p.description or "").upper()
            if "BLUETOOTH" in desc:
                continue
            if "CH343" in desc or "USB JTAG" in desc or "ESP32-S3" in desc or getattr(p, "vid", None) == 0x303A:
                out["s3"] = p.device
            elif "CH340" in desc or "CP210" in desc or "FTDI" in desc or getattr(p, "vid", None) == 0x1A86:
                out["gcs"] = p.device
    except Exception as exc:
        print(f"[WARN] Could not scan COM ports: {exc}")
    return out


def push_serial_sync(port_name: str, cfg: dict):
    """Push latest SYNC_URL, DC_URL, and WIFI_SET over USB Serial after reset."""
    try:
        import serial
    except ImportError:
        print("[WARN] pyserial not installed; skipping Serial sync.")
        return

    cmds = []
    if cfg.get("url") and str(cfg["url"]).startswith("https://"):
        cmds.append(f"SYNC_URL:{cfg['url']}")
    if cfg.get("discord"):
        cmds.append(f"DC_URL:{cfg['discord']}")
    if cfg.get("ssid"):
        cmds.append(f"WIFI_SET:{cfg['ssid']},{cfg.get('wifi_pass', '')}")

    if not cmds:
        print(f"[SYNC] No saved URL/Discord/WiFi in gcs_local_config.json for {port_name}.")
        return

    time.sleep(2.5)
    try:
        ser = serial.Serial()
        ser.port = port_name
        ser.baudrate = 115200
        ser.timeout = 1.0
        ser.write_timeout = 1.0
        ser.dtr = False
        ser.rts = False
        ser.open()
        with ser:
            ser.reset_input_buffer()
            for cmd in cmds:
                ser.write((cmd + "\n").encode("utf-8"))
                ser.flush()
                time.sleep(0.35)
                print(f"[SYNC -> {port_name}] Sent {cmd.split(':')[0]}")
    except Exception as exc:
        print(f"[WARN] Serial sync failed on {port_name}: {exc}")


def main():
    parser = argparse.ArgumentParser(description="ChemStation AI 1-Click Update & Module Sync")
    parser.add_argument("--web-only", action="store_true", help="Skip PlatformIO firmware compile & flash")
    parser.add_argument("--no-deploy", action="store_true", help="Skip Firebase Hosting deploy")
    args = parser.parse_args()

    rebuild_lcd_bundle()
    run_step([sys.executable, "tools/update_3d_map_h.py"])
    run_step([sys.executable, "tests/test_all_suite.py"])

    cfg = {}
    if os.path.isfile(CFG_PATH):
        with open(CFG_PATH, "r", encoding="utf-8") as fh:
            cfg = json.load(fh)

    if not args.web_only and os.path.isfile(PIO_EXE):
        ports = detect_board_ports()
        print(f"[DISCOVERY] Detected USB boards: ESP32-S3={ports['s3']} | ESP32-GCS={ports['gcs']}")
        if ports["s3"]:
            run_step([PIO_EXE, "run", "-e", "esp32-s3-devkitc-1", "-t", "upload", "--upload-port", ports["s3"]])
            push_serial_sync(ports["s3"], cfg)
        if ports["gcs"]:
            run_step([PIO_EXE, "run", "-e", "esp32dev_gcs", "-t", "upload", "--upload-port", ports["gcs"]])
            push_serial_sync(ports["gcs"], cfg)
        if not ports["s3"] and not ports["gcs"]:
            print("[INFO] No ESP32 USB ports detected; verifying PlatformIO builds only...")
            run_step([PIO_EXE, "run", "-e", "esp32-s3-devkitc-1"])
            run_step([PIO_EXE, "run", "-e", "esp32dev_gcs"])
            run_step([PIO_EXE, "run", "-e", "esp32cam"])

    if not args.no_deploy:
        fb_exe = shutil.which("firebase.cmd") or shutil.which("firebase") or "firebase"
        run_step([fb_exe, "deploy", "--only", "hosting", "--non-interactive"])

    print("\n[DONE] Toàn bộ Web, Cloud & Các Module đã được cập nhật và đồng bộ!")


if __name__ == "__main__":
    main()
