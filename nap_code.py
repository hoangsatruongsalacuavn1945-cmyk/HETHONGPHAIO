#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
TOOL NẠP CODE & MONITOR TỰ ĐỘNG — CHEMSTATION AI v5.0
Tự động nhận diện bo mạch phần cứng:
  - ESP32-S3 -> Nạp Firmware Phao Quan Trắc Nước Tự Hành (USV Buoy)
  - ESP32    -> Nạp Firmware Trạm Bờ Thu LoRa & Web 3D (Ground Station GCS)
  - ESP32-CAM -> Nạp Firmware Camera AI (OV2640)
"""

import argparse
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


def _read_serial_banner(port, baud=115200, timeout_s=1.0):
    """Đọc nhanh banner Serial (non-blocking trong timeout_s) để nhận diện firmware đang chạy."""
    if serial is None:
        return ""
    ser = None
    chunks = []
    try:
        ser = serial.Serial()
        ser.port = port
        ser.baudrate = baud
        ser.timeout = 0.05
        ser.dtr = False
        ser.rts = False
        ser.open()
        deadline = time.monotonic() + max(0.1, float(timeout_s))
        while time.monotonic() < deadline:
            waiting = getattr(ser, "in_waiting", 0)
            data = ser.read(waiting or 128)
            if data:
                text = data.decode("utf-8", errors="ignore")
                chunks.append(text)
                joined = "".join(chunks)
                if "[GCS-" in joined or "[ESP32-CAM]" in joined or "[CAM]" in joined or "ESP32-S3" in joined.upper():
                    break
            else:
                time.sleep(0.05)
    except Exception:
        pass
    finally:
        if ser is not None:
            try:
                ser.close()
            except Exception:
                pass
    return "".join(chunks)


def probe_esp32_role(port, chip=None, banner_timeout=1.0):
    """
    Nhận diện vai trò bo mạch tại `port`:
      - ESP32-S3 (chip hoặc banner) -> 'esp32-s3-devkitc-1'
      - Banner '[GCS-'              -> 'esp32dev_gcs'
      - Banner '[ESP32-CAM]'/'[CAM]'-> 'esp32cam'
    Trả về tên môi trường PlatformIO hoặc None nếu chưa xác định rõ.
    """
    detected_chip = chip or detect_chip_type(port)
    if detected_chip == "esp32s3":
        return "esp32-s3-devkitc-1"

    banner = _read_serial_banner(port, timeout_s=banner_timeout)
    if "[GCS-" in banner:
        return "esp32dev_gcs"
    if "[ESP32-CAM]" in banner or "[CAM]" in banner:
        return "esp32cam"
    if "ESP32-S3" in banner.upper():
        return "esp32-s3-devkitc-1"
    return None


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


ENV_CHOICES = ("esp32-s3-devkitc-1", "esp32dev_gcs", "esp32cam")


def _prompt_env_for_port(port, allow_skip=False):
    print(f"\n>>> Chưa xác định rõ firmware tại {port}. Vui lòng chọn:")
    print("   [1] Phao USV ChemStation AI (esp32-s3-devkitc-1)")
    print("   [2] Trạm Bờ GCS (esp32dev_gcs)")
    print("   [3] Camera ESP32-CAM (esp32cam)")
    if allow_skip:
        print("   [0] Bỏ qua cổng này")
    while True:
        ans = input("Chọn mục tiêu [1, 2, 3" + (", 0" if allow_skip else "") + "]: ").strip()
        if ans == "1":
            return "esp32-s3-devkitc-1"
        if ans == "2":
            return "esp32dev_gcs"
        if ans == "3":
            return "esp32cam"
        if allow_skip and ans == "0":
            return None
        print("[!] Lựa chọn không hợp lệ.")


def flash_all_connected_boards(auto_yes=False):
    """Quét tất cả cổng COM đang kết nối, nhận diện vai trò và nạp lần lượt từng bo mạch."""
    ports = get_available_ports()
    if not ports:
        print("\n[!] Không tìm thấy cổng COM nào kết nối qua cáp USB.")
        return False

    print(f"\n[+] Đang quét {len(ports)} cổng COM để nhận diện vai trò bo mạch...")
    targets = []
    for p in ports:
        chip = detect_chip_type(p.device)
        role = probe_esp32_role(p.device, chip=chip)
        label = role if role else f"CHUA_RO ({chip.upper()})"
        print(f"   - {p.device}: {p.description} -> {label}")
        if role is None:
            if not auto_yes and sys.stdin.isatty():
                role = _prompt_env_for_port(p.device, allow_skip=True)
            else:
                print(f"   [!] Bỏ qua {p.device} do chưa xác định được vai trò (dùng --port/--env để ép nạp).")
        if role:
            targets.append((p.device, role))

    if not targets:
        print("\n[X] Không có bo mạch hợp lệ nào để nạp.")
        return False

    if not auto_yes and sys.stdin.isatty():
        summary = ", ".join(f"{port}=>{env}" for port, env in targets)
        confirm = input(f"\nXác nhận nạp {len(targets)} mạch ({summary})? (Y/n): ").strip().lower()
        if confirm not in ("", "y", "yes"):
            print("[!] Đã hủy thao tác nạp hàng loạt.")
            return False

    ok_count = 0
    for port, env_name in targets:
        if flash_firmware(env_name, port):
            ok_count += 1

    print("\n" + "=" * 65)
    print(f" [✓] KẾT QUẢ NẠP HÀNG LOẠT: {ok_count}/{len(targets)} bo mạch thành công.")
    print("=" * 65)
    return ok_count == len(targets)


def _run_interactive():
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

    print(f"\n[+] Đang nhận diện dòng chip & banner tại {selected_port}...")
    chip = detect_chip_type(selected_port)
    probed_role = probe_esp32_role(selected_port, chip=chip)
    print(f"    Chip: {chip.upper()} | Vai trò gợi ý: {probed_role or 'chưa rõ'}")

    target_env = None
    if probed_role == "esp32-s3-devkitc-1" or chip == "esp32s3":
        print("\n>>> Phát hiện mạch: ESP32-S3 DevKitC-1 (PHAO USV CHEMSTATION AI)")
        target_env = "esp32-s3-devkitc-1"
    elif chip == "esp32":
        default_opt = "2" if probed_role == "esp32cam" else "1"
        print("\n>>> Phát hiện mạch dòng ESP32. Chọn firmware mục tiêu:")
        print("   [1] Trạm Bờ GCS (esp32dev_gcs)" + (" [Tự nhận diện]" if probed_role == "esp32dev_gcs" else ""))
        print("   [2] Camera ESP32-CAM (esp32cam)" + (" [Tự nhận diện]" if probed_role == "esp32cam" else ""))
        ans = input(f"Chọn mục tiêu [1 hoặc 2, mặc định {default_opt}]: ").strip() or default_opt
        target_env = "esp32cam" if ans == "2" else "esp32dev_gcs"
    else:
        target_env = _prompt_env_for_port(selected_port, allow_skip=False)

    confirm = input(f"\nXác nhận nạp firmware [{target_env}] vào cổng {selected_port}? (Y/n): ").strip().lower()
    if confirm not in ("", "y", "yes"):
        print("[!] Đã hủy thao tác nạp code.")
        return

    ok = flash_firmware(target_env, selected_port)
    if ok:
        ans_mon = input("\nBạn có muốn mở Serial Monitor theo dõi log thời gian thực? (Y/n): ").strip().lower()
        if ans_mon in ("", "y", "yes"):
            monitor_serial(selected_port)


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description="ChemStation AI — Tool nạp firmware tự động")
    parser.add_argument("--all", action="store_true", help="Tự động nhận diện và nạp toàn bộ bo mạch đang cắm")
    parser.add_argument("--port", help="Cổng COM mục tiêu (ví dụ: COM11)")
    parser.add_argument("--env", choices=ENV_CHOICES, help="Môi trường PlatformIO mục tiêu")
    parser.add_argument("-y", "--yes", action="store_true", help="Bỏ qua xác nhận thủ công")
    return parser.parse_args(argv)


def main(argv=None):
    args = parse_args(argv)
    print("=" * 65)
    print("   CHEMSTATION AI v5.2-PRO — TOOL NẠP CODE PHẦN CỨNG THỰC TẾ")
    print("=" * 65)

    if serial is None or list_ports is None:
        print("[X] Thiếu thư viện pyserial. Vui lòng cài đặt: pip install pyserial")
        return 1

    if not PIO_PATH or not os.path.exists(PIO_PATH):
        print("[X] Không tìm thấy PlatformIO CLI (pio). Vui lòng kiểm tra cài đặt PlatformIO.")
        return 1

    if args.all:
        return 0 if flash_all_connected_boards(auto_yes=args.yes) else 1

    if args.port or args.env:
        target_port = args.port
        target_env = args.env
        if not target_port:
            ports = get_available_ports()
            if not ports:
                print("[X] Không tìm thấy cổng COM nào kết nối.")
                return 1
            for p in ports:
                if probe_esp32_role(p.device) == target_env:
                    target_port = p.device
                    break
            if not target_port and len(ports) == 1:
                target_port = ports[0].device
            if not target_port:
                print(f"[X] Không tự xác định được cổng COM cho môi trường [{target_env}]. Vui lòng chỉ định --port.")
                return 1
        if not target_env:
            target_env = probe_esp32_role(target_port)
            if not target_env:
                if not args.yes and sys.stdin.isatty():
                    target_env = _prompt_env_for_port(target_port, allow_skip=False)
                else:
                    print(f"[X] Không nhận diện được vai trò tại {target_port}. Vui lòng chỉ định --env.")
                    return 1
        return 0 if flash_firmware(target_env, target_port) else 1

    _run_interactive()
    return 0


if __name__ == "__main__":
    sys.exit(main())
