# -*- coding: utf-8 -*-
"""
Live 3D YDS2MD-3-1 LiDAR Server (COM15 @ 250000 bps passthrough -> SSE 15 Hz)
- Decodes verified AA 55 3-byte intensity packets from Arduino Mega 2560
- Zero Fake Data: strictly emits fresh (<= 0.75 s) hardware measurements
- Serves Three.js WebGL 3D map (lidar_3d.html) on http://127.0.0.1:8765
"""
import json
import math
import os
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import serial
import serial.tools.list_ports

HOST = "127.0.0.1"
PORT = 8765
SERIAL_BAUD = 250000
PREFERRED_PORT = "COM15"
FRESH_TTL_S = 0.75
BASE_DIR = os.path.dirname(os.path.abspath(__file__))
HTML_PATH = os.path.join(BASE_DIR, "lidar_3d.html")


class LidarState:
    def __init__(self):
        self.lock = threading.Lock()
        self.ser = None
        self.port_name = PREFERRED_PORT
        self.connected = False
        self.error_msg = "Đang kết nối cổng COM..."
        self.pwm = 180

        # 720 bins at 0.5 deg resolution: (exact_deg, dist_mm, intensity, ts)
        self.bins = [None] * 720
        self.prev_start_deg = None

        # 1-second rolling telemetry counters
        self.win_start = time.monotonic()
        self.win_bytes = 0
        self.win_pkts_ok = 0
        self.win_pkts_bad = 0
        self.win_pts = 0
        self.win_revs = 0
        self.win_int_sum = 0

        self.stats = {
            "bytes_s": 0,
            "pkts_ok": 0,
            "pkts_bad": 0,
            "cs_pct": 0.0,
            "pts_s": 0,
            "scan_hz": 0.0,
            "rpm": 0,
            "avg_intensity": 0,
        }

    def find_mega_port(self):
        ports = [
            p for p in serial.tools.list_ports.comports()
            if "Bluetooth" not in (p.description or "")
        ]
        for p in ports:
            if p.device.upper() == PREFERRED_PORT:
                return p.device
        return ports[0].device if ports else None

    def set_pwm(self, val):
        val = max(0, min(255, int(val)))
        with self.lock:
            self.pwm = val
            ser = self.ser
        if ser is not None:
            try:
                ser.write(bytes([0xFE, val]))
                return True, val
            except Exception as exc:
                with self.lock:
                    self.error_msg = f"Lỗi gửi PWM: {exc}"
                return False, val
        return False, val

    def _roll_window_if_due(self, now):
        dt = now - self.win_start
        if dt < 1.0:
            return
        tot_pkts = self.win_pkts_ok + self.win_pkts_bad
        cs_pct = (100.0 * self.win_pkts_ok / tot_pkts) if tot_pkts > 0 else 0.0
        scan_hz = self.win_revs / dt
        self.stats = {
            "bytes_s": int(round(self.win_bytes / dt)),
            "pkts_ok": self.win_pkts_ok,
            "pkts_bad": self.win_pkts_bad,
            "cs_pct": round(cs_pct, 1),
            "pts_s": int(round(self.win_pts / dt)),
            "scan_hz": round(scan_hz, 1),
            "rpm": int(round(scan_hz * 60.0)),
            "avg_intensity": int(round(self.win_int_sum / self.win_pts)) if self.win_pts > 0 else 0,
        }
        self.win_start = now
        self.win_bytes = 0
        self.win_pkts_ok = 0
        self.win_pkts_bad = 0
        self.win_pts = 0
        self.win_revs = 0
        self.win_int_sum = 0

    def process_packet(self, ct, lsn, fsa, lsa, cs, payload, now):
        calc = 0x55AA ^ (ct | (lsn << 8)) ^ fsa ^ lsa
        for k in range(lsn):
            b0 = payload[3 * k]
            w = payload[3 * k + 1] | (payload[3 * k + 2] << 8)
            calc ^= b0
            calc ^= w

        if calc != cs:
            with self.lock:
                self.win_pkts_bad += 1
                self._roll_window_if_due(now)
            return False

        a_start = (fsa >> 1) / 64.0
        a_end = (lsa >> 1) / 64.0
        diff = (a_end - a_start) % 360.0

        samples = []
        int_sum = 0
        for k in range(lsn):
            inten = payload[3 * k]
            raw_d = payload[3 * k + 1] | (payload[3 * k + 2] << 8)
            dist_mm = raw_d >> 2
            if 80 <= dist_mm <= 12000:
                ang = (a_start + (diff * k / (lsn - 1) if lsn > 1 else 0.0)) % 360.0
                idx = int(round(ang * 2.0)) % 720
                samples.append((idx, round(ang, 2), dist_mm, inten))
                int_sum += inten

        with self.lock:
            self.win_pkts_ok += 1
            if self.prev_start_deg is not None and a_start < self.prev_start_deg - 180.0:
                self.win_revs += 1
            self.prev_start_deg = a_start
            for idx, ang, dist_mm, inten in samples:
                self.bins[idx] = (ang, dist_mm, inten, now)
            self.win_pts += len(samples)
            self.win_int_sum += int_sum
            self._roll_window_if_due(now)
        return True

    def get_snapshot(self):
        now = time.monotonic()
        with self.lock:
            self._roll_window_if_due(now)
            pts = []
            sectors = {str(s * 45): 0 for s in range(8)}
            min_mm = None
            min_deg = 0.0
            for item in self.bins:
                if item is None:
                    continue
                ang, dist_mm, inten, ts = item
                if (now - ts) > FRESH_TTL_S:
                    continue
                pts.append([ang, dist_mm, inten])
                if min_mm is None or dist_mm < min_mm:
                    min_mm = dist_mm
                    min_deg = ang
                for s in range(8):
                    target = s * 45.0
                    d_ang = abs(ang - target)
                    if d_ang > 180.0:
                        d_ang = 360.0 - d_ang
                    if d_ang <= 12.0:
                        key = str(s * 45)
                        if sectors[key] == 0 or dist_mm < sectors[key]:
                            sectors[key] = dist_mm
                        break

            pts.sort(key=lambda x: x[0])
            payload = {
                "status": {
                    "connected": self.connected,
                    "port": self.port_name or "",
                    "baud": SERIAL_BAUD,
                    "pwm": self.pwm,
                    "error": self.error_msg if not self.connected else "",
                    "point_count": len(pts),
                    "min_mm": min_mm if min_mm is not None else 0,
                    "min_deg": round(min_deg, 1),
                    **self.stats,
                },
                "sectors": sectors,
                "points": pts,
            }
            return payload


STATE = LidarState()


def serial_reader_loop():
    buf = bytearray()
    while True:
        port = STATE.find_mega_port()
        if not port:
            with STATE.lock:
                STATE.connected = False
                STATE.ser = None
                STATE.error_msg = "Không tìm thấy cổng USB Arduino Mega 2560"
            time.sleep(1.5)
            continue

        ser = None
        try:
            ser = serial.Serial(port, SERIAL_BAUD, timeout=0.05)
            time.sleep(1.9)  # Wait for Mega 2560 bootloader reset
            ser.reset_input_buffer()
            with STATE.lock:
                STATE.ser = ser
                STATE.port_name = port
                STATE.connected = True
                STATE.error_msg = ""
                pwm_val = STATE.pwm
            ser.write(bytes([0xFE, pwm_val]))
            buf.clear()
            print(f"[LIDAR-3D] Connected {port} @ {SERIAL_BAUD} bps (PWM={pwm_val})", flush=True)

            while True:
                chunk = ser.read(1024)
                now = time.monotonic()
                if chunk:
                    with STATE.lock:
                        STATE.win_bytes += len(chunk)
                    buf.extend(chunk)
                else:
                    with STATE.lock:
                        STATE._roll_window_if_due(now)

                # Parse all complete AA 55 3-byte packets in buffer
                while len(buf) >= 10:
                    idx = buf.find(b"\xAA\x55")
                    if idx < 0:
                        if buf[-1] == 0xAA:
                            del buf[:-1]
                        else:
                            buf.clear()
                        break
                    if idx > 0:
                        del buf[:idx]
                    if len(buf) < 10:
                        break
                    ct = buf[2]
                    lsn = buf[3]
                    if lsn == 0 or lsn > 80:
                        del buf[:2]
                        continue
                    pkt_len = 10 + lsn * 3
                    if len(buf) < pkt_len:
                        break
                    fsa = buf[4] | (buf[5] << 8)
                    lsa = buf[6] | (buf[7] << 8)
                    cs = buf[8] | (buf[9] << 8)
                    payload = bytes(buf[10:pkt_len])
                    ok = STATE.process_packet(ct, lsn, fsa, lsa, cs, payload, now)
                    if ok:
                        del buf[:pkt_len]
                    else:
                        del buf[:2]
        except Exception as exc:
            with STATE.lock:
                STATE.connected = False
                STATE.ser = None
                STATE.error_msg = f"Mất kết nối {port}: {exc}"
            print(f"[LIDAR-3D] Serial error on {port}: {exc}", flush=True)
            if ser is not None:
                try:
                    ser.close()
                except Exception:
                    pass
            time.sleep(1.5)


class LidarHttpHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        return

    def _send_json(self, code, obj):
        raw = json.dumps(obj, separators=(",", ":")).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(raw)

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path

        if path in ("/", "/index.html", "/lidar_3d.html"):
            try:
                with open(HTML_PATH, "rb") as f:
                    body = f.read()
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)
            except FileNotFoundError:
                self.send_error(404, "Missing lidar_3d.html")
            return

        if path == "/api/scan":
            self._send_json(200, STATE.get_snapshot())
            return

        if path == "/api/pwm":
            qs = urllib.parse.parse_qs(parsed.query)
            try:
                val = int(qs.get("val", ["180"])[0])
            except ValueError:
                self._send_json(400, {"ok": False, "error": "Invalid val"})
                return
            ok, clamped = STATE.set_pwm(val)
            self._send_json(200, {"ok": ok, "pwm": clamped})
            return

        if path == "/api/export_csv":
            snap = STATE.get_snapshot()
            lines = ["angle_deg,dist_mm,x_m,z_m,intensity"]
            for ang, dist_mm, inten in snap["points"]:
                rad = math.radians(ang)
                r_m = dist_mm / 1000.0
                x_m = r_m * math.sin(rad)
                z_m = -r_m * math.cos(rad)
                lines.append(f"{ang:.2f},{dist_mm},{x_m:.4f},{z_m:.4f},{inten}")
            raw = ("\n".join(lines) + "\n").encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/csv; charset=utf-8")
            self.send_header("Content-Disposition", 'attachment; filename="yds2md_3d_scan.csv"')
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)
            return

        if path == "/events":
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.send_header("Connection", "keep-alive")
            self.end_headers()
            try:
                while True:
                    snap = STATE.get_snapshot()
                    msg = ("data: " + json.dumps(snap, separators=(",", ":")) + "\n\n").encode("utf-8")
                    self.wfile.write(msg)
                    self.wfile.flush()
                    time.sleep(0.066)  # ~15 Hz
            except (BrokenPipeError, ConnectionResetError, OSError):
                return

        self.send_error(404, "Not found")


def main():
    t = threading.Thread(target=serial_reader_loop, daemon=True)
    t.start()
    server = ThreadingHTTPServer((HOST, PORT), LidarHttpHandler)
    print(f"[LIDAR-3D] Serving WebGL 3D LiDAR Map at http://{HOST}:{PORT}/", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
