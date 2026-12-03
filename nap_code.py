#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
TOOL NẠP CODE & MONITOR TỰ ĐỘNG — CHEMSTATION AI v5.0
Tự động nhận diện bo mạch phần cứng:
  - ESP32-S3 -> Nạp Firmware Phao Quan Trắc Nước Tự Hành (USV Buoy)
  - ESP32    -> Nạp Firmware Trạm Bờ Thu LoRa & Web 3D (Ground Station GCS)
  - ESP32-CAM -> Nạp Firmware Camera AI (OV2640)
"""

import os
import shutil
import subprocess
import sys
import time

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

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
PIO_PATH = shutil.which("pio") or os.path.expanduser(r"~\.platformio\penv\Scripts\pio.exe")
ESPTOOL_PATH = os.path.expanduser(r"~\.platformio\packages\tool-esptoolpy\esptool.py")
PYTHON_PIO = os.path.expanduser(r"~\.platformio\penv\Scripts\python.exe")


def get_available_ports():
    ports = list(list_ports.comports())
    valid_ports = []
    for p in ports:
        desc = (p.description or "").lower()
        hwid = (p.hwid or "").lower()
        if "bluetooth" in desc or "bth" in hwid:
            continue
        valid_ports.append(p)
    return valid_ports


def detect_chip_type(port):
    """Nhận diện dòng chip ESP32 hay ESP32-S3 bằng esptool hoặc VID:PID."""
    if os.path.exists(ESPTOOL_PATH) and os.path.exists(PYTHON_PIO):
        try:
            cmd = [PYTHON_PIO, ESPTOOL_PATH, "--port", port, "--baud", "115200", "chip_id"]
            res = subprocess.run(cmd, capture_output=True, text=True, timeout=8, cwd=BASE_DIR)
            out = (res.stdout + res.stderr).lower()
            if "esp32-s3" in out:
                return "esp32s3"
            if "esp32" in out:
                return "esp32"
        except Exception:
            pass

    for p in list_ports.comports():
        if p.device.upper() == port.upper():
            hwid = (p.hwid or "").lower()
            desc = (p.description or "").lower()
            if "303a:1001" in hwid or "1a86:55d3" in hwid or "ch343" in desc or "s3" in desc or "jtag" in desc:
                return "esp32s3"
            if "10c4:ea60" in hwid or "cp210" in desc or "1a86:7523" in hwid or "ch340" in desc:
                return "esp32"

    return "unknown"


def flash_firmware(env_name, port):
    print(f"\n[+] Đang tiến hành nạp firmware cho môi trường [{env_name}] tại cổng {port}...")
    cmd = [PIO_PATH, "run", "-e", env_name, "-t", "upload", "--upload-port", port]
    res = subprocess.run(cmd, cwd=BASE_DIR)
    if res.returncode == 0:
        print("\n" + "=" * 60)
        print(f" [✓] NẠP CODE THÀNH CÔNG 100% CHO [{env_name}]!")
        print("=" * 60)
        return True
    print(f"\n[X] Nạp thất bại (Exit code: {res.returncode}). Vui lòng kiểm tra cáp USB và cổng COM.")
    return False


def monitor_serial(port, baud=115200):
    print(f"\n[+] Khởi chạy Serial Monitor tại cổng {port} ({baud} bps)...")
    print("    (Nhấn Ctrl+C để thoát Serial Monitor)\n")
    ser = None
    try:
        ser = serial.Serial()
        ser.port = port
        ser.baudrate = baud
        ser.timeout = 0.1
        ser.dtr = False
        ser.rts = False
        ser.open()
        while True:
            line = ser.readline()
            if line:
                try:
                    print(line.decode("utf-8", errors="replace"), end="")
                except Exception:
                    pass
    except KeyboardInterrupt:
        print("\n[+] Đã thoát Serial Monitor.")
    except Exception as e:
        print(f"[!] Lỗi Serial: {e}")
    finally:
        if ser is not None:
            try:
                ser.close()
            except Exception:
                pass


def main():
    print("=" * 65)
    print("   CHEMSTATION AI v5.0 — TOOL NẠP CODE PHẦN CỨNG THỰC TẾ")
    print("=" * 65)

    if serial is None or list_ports is None:
        print("[X] Thiếu thư viện pyserial. Vui lòng cài đặt: pip install pyserial")
        return

    if not PIO_PATH or not os.path.exists(PIO_PATH):
        print("[X] Không tìm thấy PlatformIO CLI (pio). Vui lòng kiểm tra cài đặt PlatformIO.")
        return

    ports = get_available_ports()
    if not ports:
        print("\n[!] Không tìm thấy cổng COM nào kết nối qua cáp USB.")
        print("    -> Vui lòng cắm cáp Type-C / Micro-USB từ mạch vào máy tính.")
        print("    Đang chờ cắm cáp (nhấn Ctrl+C để dừng)...")
        for _ in range(15):
            time.sleep(1)
            ports = get_available_ports()
            if ports:
                break

    if not ports:
        print("\n[X] Hết thời gian chờ. Không tìm thấy mạch ESP32.")
        return

    print(f"\n[+] Tìm thấy {len(ports)} cổng COM khả dụng:")
    for idx, p in enumerate(ports):
        print(f"   [{idx + 1}] {p.device}: {p.description}")

    selected_port = None
    if len(ports) == 1:
        selected_port = ports[0].device
        print(f"\n[+] Tự động chọn cổng duy nhất: {selected_port}")
    else:
        while True:
            choice = input(f"\nChọn cổng COM để nạp [1-{len(ports)}] (Mặc định 1): ").strip()
            if choice == "":
                selected_port = ports[0].device
                break
            if choice.isdigit():
                idx = int(choice)
                if 1 <= idx <= len(ports):
                    selected_port = ports[idx - 1].device
                    break
            print(f"[!] Lựa chọn không hợp lệ. Vui lòng nhập số từ 1 đến {len(ports)}.")

    print(f"\n[+] Đang nhận diện dòng chip tại {selected_port}...")
    chip = detect_chip_type(selected_port)
    print(f"    Kết quả: {chip.upper()}")

    target_env = None
    if chip == "esp32s3":
        print("\n>>> Phát hiện mạch: ESP32-S3 DevKitC-1 (PHAO USV CHEMSTATION AI)")
        target_env = "esp32-s3-devkitc-1"
    elif chip == "esp32":
        print("\n>>> Phát hiện mạch dòng ESP32. Chọn firmware mục tiêu:")
        print("   [1] Trạm Bờ GCS (esp32dev_gcs)")
        print("   [2] Camera ESP32-CAM (esp32cam)")
        ans = input("Chọn mục tiêu [1 hoặc 2, mặc định 1]: ").strip()
        target_env = "esp32cam" if ans == "2" else "esp32dev_gcs"
    else:
        print("\n>>> Không thể tự động xác định dòng chip. Vui lòng chọn:")
        print("   [1] Phao USV ChemStation AI (esp32-s3-devkitc-1)")
        print("   [2] Trạm Bờ GCS (esp32dev_gcs)")
        print("   [3] Camera ESP32-CAM (esp32cam)")
        while True:
            ans = input("Chọn mục tiêu [1, 2 hoặc 3]: ").strip()
            if ans == "1":
                target_env = "esp32-s3-devkitc-1"
                break
            if ans == "2":
                target_env = "esp32dev_gcs"
                break
            if ans == "3":
                target_env = "esp32cam"
                break
            print("[!] Vui lòng nhập 1, 2 hoặc 3.")

    confirm = input(f"\nXác nhận nạp firmware [{target_env}] vào cổng {selected_port}? (Y/n): ").strip().lower()
    if confirm not in ("", "y", "yes"):
        print("[!] Đã hủy thao tác nạp code.")
        return

    ok = flash_firmware(target_env, selected_port)
    if ok:
        ans_mon = input("\nBạn có muốn mở Serial Monitor theo dõi log thời gian thực? (Y/n): ").strip().lower()
        if ans_mon in ("", "y", "yes"):
            monitor_serial(selected_port)


if __name__ == "__main__":
    main()
