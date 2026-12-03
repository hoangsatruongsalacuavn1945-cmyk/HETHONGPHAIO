#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Automated test suite for ChemStation AI v5.0 (CRC-8, Telemetry, QCVN 08:2023, WQI, Battery, RTCA, Grid, SSOT)."""

import copy
import json
import math
import os
import re
import sys
import tempfile
import unittest

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if ROOT_DIR not in sys.path:
    sys.path.insert(0, ROOT_DIR)

import gcs_web_server as gcs  # noqa: E402


def cpp_reference_crc8(text: str, salt: int = 0xA7) -> int:
    crc = salt & 0xFF
    for b in text.encode("utf-8"):
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0x31) & 0xFF if (crc & 0x80) else (crc << 1) & 0xFF
    return crc


class RtcaReferenceGuard:
    """Reference Python mirror of RtcaSensorGuard in include/usv_common.h."""

    def __init__(self):
        self.ring = []
        self.base_init = False
        self.baseline_ema = 0.0
        self.cum_score = 0.0
        self.streak = 0
        self.confirmed = False

    def push_and_evaluate(self, raw_val: float, inst_delta: float, cum_thresh: float, min_streak: int = 3) -> float:
        if math.isnan(raw_val) or math.isinf(raw_val):
            return self.baseline_ema
        if len(self.ring) < 5:
            self.ring.append(raw_val)
        else:
            self.ring = self.ring[1:] + [raw_val]
        median = sorted(self.ring)[len(self.ring) // 2]
        if not self.base_init:
            self.baseline_ema = median
            self.base_init = True
            return median
        diff = abs(median - self.baseline_ema)
        if diff >= inst_delta:
            self.streak = min(255, self.streak + 1)
            self.cum_score += diff
            if self.streak >= min_streak and self.cum_score >= cum_thresh:
                self.confirmed = True
        else:
            self.baseline_ema = self.baseline_ema * 0.90 + median * 0.10
            self.cum_score = max(0.0, self.cum_score * 0.45 - 0.1)
            if self.streak > 0:
                self.streak -= 1
            if self.streak == 0 and self.cum_score < (cum_thresh * 0.3):
                self.confirmed = False
        return median


def ray_cast_point_in_poly(lat: float, lng: float, polygon: list) -> bool:
    inside = False
    n = len(polygon)
    j = n - 1
    for i in range(n):
        yi, xi = polygon[i]
        yj, xj = polygon[j]
        if ((yi > lat) != (yj > lat)) and (lng < (xj - xi) * (lat - yi) / ((yj - yi) or 1e-12) + xi):
            inside = not inside
        j = i
    return inside


class TestChemStationSuite(unittest.TestCase):
    def setUp(self):
        self._tmpdir = tempfile.TemporaryDirectory()
        self._orig_csv = gcs.CSV_FILE_PATH
        self._orig_tele = copy.deepcopy(gcs.latest_telemetry)
        self._orig_hist = list(gcs.history_cache)
        gcs.CSV_FILE_PATH = os.path.join(self._tmpdir.name, "test_offline.csv")

    def tearDown(self):
        with gcs.telemetry_lock:
            gcs.latest_telemetry.clear()
            gcs.latest_telemetry.update(copy.deepcopy(self._orig_tele))
        gcs.history_cache.clear()
        gcs.history_cache.extend(self._orig_hist)
        while not gcs.cmd_queue.empty():
            try:
                gcs.cmd_queue.get_nowait()
            except Exception:
                break
        gcs.CSV_FILE_PATH = self._orig_csv
        self._tmpdir.cleanup()

    def test_01_keyed_crc8_parity_and_verify(self):
        payload = "USV:7.12,240,12,27.5,0.45,12.18,1.2,0,1,0.5,180.0,10.77690,106.70090,0,0,42,7.60,16383,94,31.0,480,0.00,0,39.5"
        expected = cpp_reference_crc8(payload)
        self.assertEqual(gcs.calc_keyed_crc8(payload), expected)
        hex_crc = f"{expected:02X}"
        self.assertTrue(gcs.verify_crc8(payload[4:], hex_crc, prefix="USV:"))
        self.assertTrue(gcs.verify_crc8(payload, hex_crc, prefix="USV:"))
        self.assertFalse(gcs.verify_crc8(payload[4:] + "9", hex_crc, prefix="USV:"))
        self.assertFalse(gcs.verify_crc8(payload[4:], "", prefix="USV:"))
        self.assertFalse(gcs.verify_crc8(payload[4:], "ZZ", prefix="USV:"))

    def test_02_parse_45_field_and_24_field_usv_packets(self):
        fields_45 = [
            "7.15", "320", "18", "28.2", "0.85", "12.05", "0.4", "0", "1", "0.2",
            "185.0", "10.77689", "106.70098", "3", "0", "108", "7.45", "16383", "92", "32.1",
            "640", "0.30", "0", "41.2", "9", "2.4", "4.5", "12.3", "514", "180.0",
            "145.0", "17.8", "12.4", "14.2", "-1.15", "1", "160.0", "170.0",
            "1520", "410", "320", "1680", "2802", "184", "162",
        ]
        self.assertEqual(len(fields_45), 45)
        body = "USV:" + ",".join(fields_45)
        pkt = f"{body}*{gcs.calc_keyed_crc8(body):02X}"
        ok = gcs.parse_usv_telemetry(f"[GCS-RAW-RX len={len(pkt)}] RSSI:-74 SNR:8.5 | {pkt}", port_name="TEST")
        self.assertTrue(ok)
        with gcs.telemetry_lock:
            t = copy.deepcopy(gcs.latest_telemetry)
        self.assertEqual(t["seq"], 108)
        self.assertAlmostEqual(t["ph"], 7.15, places=2)
        self.assertAlmostEqual(t["tds"], 320.0, places=1)
        self.assertAlmostEqual(t["ntu"], 18.0, places=1)
        self.assertEqual(t["sats"], 9)
        self.assertAlmostEqual(t["dist_f"], 145.0, places=1)
        self.assertAlmostEqual(t["dist_l"], 160.0, places=1)
        self.assertAlmostEqual(t["dist_r"], 170.0, places=1)
        self.assertEqual(t["ph_mv"], 1520)
        self.assertEqual(t["s3_heap"], 184 * 1024)
        self.assertEqual(t["s3_bflags"], 162)
        self.assertEqual(t["qcvn"], "A")
        self.assertTrue(t["prf"]["s"]["v"])  # stage == 3 populates surface layer

        # Corrupt CRC must fail and increment crc_err
        prev_err = t["crc_err"]
        bad_ok = gcs.parse_usv_telemetry(f"[GCS-RAW-RX len=90] RSSI:-80 SNR:5.0 | {body}*00", port_name="TEST")
        self.assertFalse(bad_ok)
        self.assertEqual(gcs.latest_telemetry["crc_err"], prev_err + 1)

        # Backward-compatible 24-field packet
        body_24 = "USV:" + ",".join(fields_45[:24])
        pkt_24 = f"{body_24}*{gcs.calc_keyed_crc8(body_24):02X}"
        self.assertTrue(gcs.parse_usv_telemetry(pkt_24, port_name="LEGACY"))

    def test_03_parse_15_and_12_field_prf_packets(self):
        prf15 = "PRF:7.10,250,8,29.0,7.50;7.05,280,14,27.5,6.80;6.90,340,38,25.2,5.90"
        pkt15 = f"{prf15}*{gcs.calc_keyed_crc8(prf15):02X}"
        self.assertTrue(gcs.parse_usv_telemetry(pkt15, port_name="TEST"))
        self.assertAlmostEqual(gcs.latest_telemetry["prf"]["s"]["do"], 7.50, places=2)
        self.assertAlmostEqual(gcs.latest_telemetry["prf"]["b"]["do"], 5.90, places=2)

        prf12 = "PRF:7.10,250,8,29.0;7.05,280,14,27.5;6.90,340,38,25.2"
        pkt12 = f"{prf12}*{gcs.calc_keyed_crc8(prf12):02X}"
        self.assertTrue(gcs.parse_usv_telemetry(pkt12, port_name="TEST"))
        self.assertGreater(gcs.latest_telemetry["prf"]["b"]["do"], 5.0)

    def test_04_qcvn08_2023_worst_parameter_and_wqi(self):
        self.assertEqual(gcs.calc_qcvn08_grade(0.0, 0.0, 0.0, 0.0), "--")
        self.assertEqual(gcs.calc_wqi(0.0, 0.0, 0.0, 0.0, 0.0), 0)
        self.assertEqual(gcs.calc_qcvn08_grade(7.2, 6.8, 12.0, 300.0), "A")
        self.assertEqual(gcs.calc_qcvn08_grade(6.3, 6.5, 10.0, 300.0), "B")
        self.assertEqual(gcs.calc_qcvn08_grade(7.0, 4.4, 10.0, 300.0), "C")
        self.assertEqual(gcs.calc_qcvn08_grade(5.7, 7.0, 5.0, 200.0), "D")
        self.assertEqual(gcs.calc_qcvn08_grade(8.8, 7.0, 5.0, 200.0), "D")
        self.assertEqual(gcs.calc_qcvn08_grade(7.2, 3.8, 5.0, 200.0), "D")
        self.assertEqual(gcs.calc_qcvn08_grade(7.2, 7.0, 120.0, 200.0), "D")
        self.assertEqual(gcs.calc_qcvn08_grade(7.2, 7.0, 10.0, 1300.0), "D")
        self.assertIn("MỨC A", gcs.evaluate_qcvn_status(7.2, 300.0, 10.0, 28.0, 6.8))
        self.assertIn("MỨC D", gcs.evaluate_qcvn_status(5.5, 300.0, 10.0, 28.0, 6.8))
        self.assertGreaterEqual(gcs.calc_wqi(7.2, 7.5, 250.0, 5.0, 27.0), 85)

    def test_05_battery_curve_and_rtca_bubble_rejection(self):
        self.assertEqual(gcs.calc_battery_percent(0.0), 0)
        self.assertEqual(gcs.calc_battery_percent(9.5), 0)
        self.assertGreaterEqual(gcs.calc_battery_percent(11.1), 30)
        self.assertEqual(gcs.calc_battery_percent(12.6), 100)

        guard = RtcaReferenceGuard()
        for _ in range(5):
            guard.push_and_evaluate(7.1, 0.8, 2.0, min_streak=3)
        self.assertFalse(guard.confirmed)
        # Single air-bubble outlier (11.5) is absorbed by Median-5 without false alarm
        guard.push_and_evaluate(11.5, 0.8, 2.0, min_streak=3)
        self.assertFalse(guard.confirmed)
        # Sustained shift (3+ samples) must trigger dual-threshold alarm
        for _ in range(5):
            guard.push_and_evaluate(4.8, 0.8, 2.0, min_streak=3)
        self.assertTrue(guard.confirmed)

    def test_06_firmware_constants_and_lawnmower_geometry(self):
        with open(os.path.join(ROOT_DIR, "include", "usv_common.h"), "r", encoding="utf-8") as fh:
            hdr = fh.read()
        expected_macros = {
            "LORA_SF": "7",
            "LORA_CR": "5",
            "LORA_PREAMBLE_LEN": "6",
            "LORA_BW_HZ": "500E3",
            "LORA_DEFAULT_PROFILE": "0",
            "LORA_TX_POWER_DBM": "20",
            "WINCH_CMD_LORA_PROFILE": "37",
            "SIREN_PAT_MISSION_DONE": "9",
            "SIREN_PAT_WATER_ALARM": "10",
            "SIREN_PAT_LOST_LINK": "11",
            "BAT_SOC_CAM_CUTOFF_PCT": "30",
            "BAT_SOC_FORCE_RTH_PCT": "20",
            "ADS1115_I2C_ADDR": "0x48",
        }
        for key, val in expected_macros.items():
            m = re.search(rf"(?:#define\s+{key}\s+|{key}\s*=\s*){re.escape(val)}\b", hdr)
            self.assertIsNotNone(m, f"Missing or mismatched {key}={val} in include/usv_common.h")

        # Verify ESP32-CAM TCP_NODELAY & Python zero-buffering MJPEG live stream proxy
        with open(os.path.join(ROOT_DIR, "src", "esp32_cam", "main.cpp"), "r", encoding="utf-8") as fh:
            cam_src = fh.read()
        self.assertIn("TCP_NODELAY", cam_src)
        with open(os.path.join(ROOT_DIR, "gcs_web_server.py"), "r", encoding="utf-8") as fh:
            srv_src = fh.read()
        self.assertIn("/api/cam_stream", srv_src)

        # Verify vertical compass polarity auto-inversion & 4-domain AI vision markers
        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "config_pins.h"), "r", encoding="utf-8") as fh:
            pins_hdr = fh.read()
        self.assertIn("magInvertDir", pins_hdr)
        with open(os.path.join(ROOT_DIR, "public", "omni_vision_ai.js"), "r", encoding="utf-8") as fh:
            vis_js = fh.read()
        self.assertIn("COCO_VI_DICT", vis_js)
        m_dict = re.search(r"const\s+COCO_VI_DICT\s*=\s*\{(.*?)\};", vis_js, re.DOTALL)
        self.assertIsNotNone(m_dict)
        self.assertGreaterEqual(len(re.findall(r":\s*'", m_dict.group(1))), 75)

        # Validate point-in-polygon zig-zag grid invariants used by Lawnmower planner
        poly = [(10.7700, 106.7000), (10.7700, 106.7010), (10.7710, 106.7010), (10.7710, 106.7000)]
        waypoints = []
        row_idx = 0
        lat = 10.7701
        while lat <= 10.77091:
            lngs = [106.7001, 106.7005, 106.7009]
            if row_idx % 2 == 1:
                lngs.reverse()
            for ln in lngs:
                if ray_cast_point_in_poly(lat, ln, poly):
                    waypoints.append((lat, ln))
            row_idx += 1
            lat += 0.0002
        self.assertGreaterEqual(len(waypoints), 9)
        self.assertLess(waypoints[3][1], waypoints[2][1] + 1e-9)

    def test_07_single_source_of_truth_and_repo_hygiene(self):
        required_public = [
            "index.html",
            "water_map_3d.html",
            "map.html",
            "console.html",
            "cloud_dashboard_mobile.html",
            "omni_vision_ai.js",
            "sw.js",
            "manifest.json",
        ]
        for fname in required_public:
            self.assertTrue(os.path.exists(os.path.join(ROOT_DIR, "public", fname)), f"Missing public/{fname}")
        self.assertEqual(os.path.basename(gcs.PUBLIC_DIR), "public")

        # No duplicate root HTML or BOM Excel in root
        for forbidden_root in ("index.html", "water_map_3d.html", "test_3d.html", "Danh_Sach_Linh_Kien_USV_Chemstations.xlsx"):
            self.assertFalse(os.path.exists(os.path.join(ROOT_DIR, forbidden_root)), f"Duplicate in root: {forbidden_root}")
        self.assertTrue(os.path.exists(os.path.join(ROOT_DIR, "docs", "Danh_Sach_Linh_Kien_USV_Chemstations.xlsx")))

        with open(os.path.join(ROOT_DIR, "firebase.json"), "r", encoding="utf-8") as fh:
            fb = json.load(fh)
        self.assertEqual(fb["hosting"]["public"], "public")

        for mod in (
            "src/usv_buoy/config_pins.h",
            "src/usv_buoy/sensors_water.cpp",
            "src/usv_buoy/winch_ctrl.cpp",
            "src/usv_buoy/nav_pid.cpp",
            "src/usv_buoy/comms_lora_4g.cpp",
            "src/usv_buoy/failsafe_power.cpp",
            "src/ground_station/gcs_config.h",
            "src/ground_station/gcs_comms.cpp",
            "src/ground_station/gcs_ui_tft.cpp",
            "src/ground_station/gcs_web.cpp",
            "src/ground_station/web_3d_map.h",
            "src/ground_station/web_vision_js.h",
            "src/esp32_cam/main.cpp",
        ):
            self.assertTrue(os.path.exists(os.path.join(ROOT_DIR, *mod.split("/"))), f"Missing module: {mod}")

    def test_08_http_security_auth_cors_csrf_crlf_ssrf_and_pwa(self):
        import threading
        import urllib.error
        import urllib.request

        server = gcs.ReusableThreadingHTTPServer(("127.0.0.1", 0), gcs.GcsWebHandler)
        port = server.server_address[1]
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        base = f"http://127.0.0.1:{port}"
        try:
            def _req(path, method="GET", body=None, headers=None):
                data = json.dumps(body).encode("utf-8") if isinstance(body, dict) else body
                req = urllib.request.Request(base + path, data=data, headers=headers or {}, method=method)
                try:
                    with urllib.request.urlopen(req, timeout=5) as resp:
                        return resp.status, dict(resp.headers), resp.read().decode("utf-8", "replace")
                except urllib.error.HTTPError as e:
                    return e.code, dict(e.headers), e.read().decode("utf-8", "replace")

            # 1) Loopback bypass must be gone: unauthenticated /api/cmd -> 401
            code, _, _ = _req("/api/cmd?m=120&r=90", method="POST", body={})
            self.assertEqual(code, 401)

            # 2) Unauthenticated /api/config POST -> 401
            code, _, _ = _req("/api/config", method="POST", body={"url": "https://example.com"})
            self.assertEqual(code, 401)

            # 3) Login with wrong token -> 401, with valid token -> 200 + gcs_session HttpOnly cookie
            code, _, _ = _req("/api/login", method="POST", body={"token": "wrong-tok"}, headers={"Content-Type": "application/json"})
            self.assertEqual(code, 401)
            code, hdrs, _ = _req(
                "/api/login",
                method="POST",
                body={"token": gcs.GCS_ADMIN_TOKEN},
                headers={"Content-Type": "application/json", "Origin": "http://127.0.0.1:8080"},
            )
            self.assertEqual(code, 200)
            set_cookie = hdrs.get("Set-Cookie", "")
            self.assertIn("gcs_session=", set_cookie)
            self.assertIn("HttpOnly", set_cookie)
            self.assertEqual(hdrs.get("Access-Control-Allow-Origin"), "http://127.0.0.1:8080")
            cookie_pair = set_cookie.split(";", 1)[0]

            # 4) Evil origin must NOT get CORS ACAO
            code, evil_hdrs, _ = _req("/api/telemetry", headers={"Origin": "https://evil.example"})
            self.assertEqual(code, 200)
            self.assertIsNone(evil_hdrs.get("Access-Control-Allow-Origin"))

            # 5) CRLF serial injection blocked in /api/config even when authorized
            orig_cfg = gcs.load_gcs_config()
            try:
                code, _, _ = _req(
                    "/api/config",
                    method="POST",
                    body={"url": "https://script.google.com/ok\r\nCMD:255,45,0\n"},
                    headers={"Content-Type": "application/json", "Cookie": cookie_pair},
                )
                self.assertEqual(code, 200)
                queued = []
                while not gcs.cmd_queue.empty():
                    queued.append(gcs.cmd_queue.get_nowait())
                self.assertEqual(len(queued), 1)
                self.assertTrue(all("\n" not in q[:-1] and "\r" not in q for q in queued))
                self.assertFalse(any(q.startswith("CMD:") for q in queued))
                self.assertTrue(queued[0].startswith("SYNC_URL:https://"))
            finally:
                gcs.save_gcs_config(orig_cfg)

            # 6) SSRF /api/cam_proxy: 401 unauthenticated, 400 loopback blocked when authorized
            code, _, _ = _req("/api/cam_proxy?url=http://127.0.0.1:8888/")
            self.assertEqual(code, 401)
            code, _, _ = _req("/api/cam_proxy?url=http://127.0.0.1:8888/", headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(code, 400)

            # 7) Static PWA routes & 404 handling
            code, h_sw, _ = _req("/sw.js")
            self.assertEqual(code, 200)
            self.assertIn("javascript", h_sw.get("Content-Type", "").lower())
            code, h_mf, _ = _req("/manifest.json")
            self.assertEqual(code, 200)
            self.assertIn("json", h_mf.get("Content-Type", "").lower())
            code, _, _ = _req("/nonexistent_audit_probe_404")
            self.assertEqual(code, 404)
        finally:
            server.shutdown()
            server.server_close()

    def test_09_open_water_sonar_sentinel_and_csv_no_bom_roundtrip(self):
        import usv_protocol

        fields_45 = [
            "7.20", "280", "9", "28.5", "0.50", "12.10", "0.2", "0", "1", "0.1",
            "180.0", "21.05482", "105.82145", "0", "0", "205", "7.30", "16383", "91", "31.0",
            "560", "0.00", "0", "40.5", "10", "0.0", "5.0", "0.0", "16386", "180.0",
            "-1.0", "0.0", "0.0", "0.0", "0.0", "1", "-1.0", "-1.0",
            "1500", "350", "180", "1650", "2810", "180", "128",
        ]
        body = "USV:" + ",".join(fields_45)
        pkt = f"{body}*{gcs.calc_keyed_crc8(body):02X}"
        self.assertTrue(gcs.parse_usv_telemetry(pkt, port_name="TEST-OPEN"))
        with gcs.telemetry_lock:
            self.assertEqual(gcs.latest_telemetry["dist"], -1.0)
            self.assertEqual(gcs.latest_telemetry["wqi"], 91)

        # Append a second row and confirm NO \ufeff BOM leaks into row 2+ and WQI survives roundtrip
        row2 = list(fields_45)
        row2[15] = "206"
        row2[18] = "77"
        body2 = "USV:" + ",".join(row2)
        self.assertTrue(gcs.parse_usv_telemetry(f"{body2}*{gcs.calc_keyed_crc8(body2):02X}", port_name="TEST-OPEN"))

        with open(gcs.CSV_FILE_PATH, "rb") as cf:
            raw_bytes = cf.read()
        self.assertEqual(raw_bytes.count(b"\xef\xbb\xbf"), 1)
        gcs.history_cache.clear()
        gcs.init_history_cache_from_csv()
        with gcs.telemetry_lock:
            hist = list(gcs.history_cache)
        self.assertEqual(len(hist), 2)
        self.assertFalse(hist[1]["time"].startswith("\ufeff"))
        self.assertEqual(hist[1]["wqi"], 77)
        self.assertEqual(usv_protocol.CSV_HEADER[23], "WQI")

    def test_10_gsheets_bridge_payload_contract_and_busy_retry(self):
        import urllib.request
        import gsheets_live_bridge as br

        d = {
            "ph": 7.12, "tds": 300.0, "ntu": 12.0, "temp": 27.5, "amp": 0.60, "bat": 12.10,
            "roll": 0.4, "ct1": 1, "ct2": 0, "pitch": 0.2, "hdg": 180.0,
            "lat": 21.05482, "lng": 105.82145, "stage": 3, "alerts": 2, "seq": 77,
            "do": 7.4, "hw": 0x00FF, "wqi": 88, "mpuT": 31.0, "ec": 600, "depth": 1.15,
            "adcFault": 4, "s3ChipT": 40.0, "sats": 10, "spd": 1.2, "alt": 6.5,
            "homed": 12.0, "flags2": 0x0022, "tgtHdg": 95.0, "dist": -1.0,
            "distL": -1.0, "distR": -1.0, "solv": 17.5, "bstv": 12.4, "solw": 11.2,
            "samp": 0.4, "pwrst": 1,
        }
        payload, _, _, _, _ = br.build_tele_payload(d, "TEST")
        self.assertEqual(payload["dep"], 1.15)
        self.assertEqual(payload["tgthdg"], 95.0)
        self.assertEqual(payload["hwm"], 0x00FF)
        self.assertEqual(payload["hw"], (8 * 100) // len(br.HW_NAMES))
        self.assertEqual(payload["alr"], 2)
        self.assertEqual(payload["alarm"], 1)
        self.assertEqual(payload["adf"], 4)
        self.assertTrue(payload["time"].endswith("Z"))

        tmp_csv = os.path.join(self._tmpdir.name, "bridge.csv")
        uploader = br.Uploader("https://example.com/exec", "sheet123", tmp_csv, retries=1, timeout=5)

        class _BusyResp:
            status = 200
            def __enter__(self): return self
            def __exit__(self, *a): return False
            def read(self, n=-1): return b"BUSY: he thong dang ghi du lieu, thu lai sau."

        orig_open = urllib.request.urlopen
        urllib.request.urlopen = lambda req, timeout=15: _BusyResp()
        try:
            self.assertFalse(uploader.post_json(payload))
            self.assertEqual(len(uploader.retry_queue), 1)
        finally:
            urllib.request.urlopen = orig_open

    def test_11_auto_healer_per_cell_battery_guard(self):
        import chemstation_auto_healer as ah

        sent = []
        orig_snap = ah.get_telemetry_snapshot
        orig_cmd = ah.send_emergency_command
        ah._last_rth_cmd_ts = 0.0
        try:
            ah.send_emergency_command = lambda q: sent.append(q) or True
            # Full 1S (4.20V) and full 2S (8.40V) must NOT trigger RTH
            ah.get_telemetry_snapshot = lambda: {"bat": 4.20, "batpct": 100, "alr": 0, "flags2": 0, "ct1": 0, "adf": 0}
            ah.check_and_heal_hardware_telemetry()
            ah.get_telemetry_snapshot = lambda: {"bat": 8.40, "batpct": 100, "alr": 0, "flags2": 0, "ct1": 0, "adf": 0}
            ah.check_and_heal_hardware_telemetry()
            self.assertEqual(sent, [])
        finally:
            ah.get_telemetry_snapshot = orig_snap
            ah.send_emergency_command = orig_cmd

    def test_12_js_contracts_and_no_hardcoded_admin_token(self):
        for rel in ("public/water_map_3d.html", "public/index.html", "public/omni_vision_ai.js", "public/usv_core.js"):
            with open(os.path.join(ROOT_DIR, *rel.split("/")), encoding="utf-8") as fh:
                txt = fh.read()
            self.assertNotIn("chemstation2026", txt, f"Hardcoded token leaked in {rel}")

        with open(os.path.join(ROOT_DIR, "public", "water_map_3d.html"), encoding="utf-8") as fh:
            map3d = fh.read()
        self.assertLess(map3d.index("let waypoints = [];"), map3d.index("buildGridAndAnchorMesh();"))
        self.assertLess(map3d.index("const HW_NAMES_LIST"), map3d.index("function updateHardwareModalLive"))

        with open(os.path.join(ROOT_DIR, "src", "ground_station", "gcs_web.cpp"), encoding="utf-8") as fh:
            gcs_web = fh.read()
        self.assertNotIn('<iframe id="frame3D" src="/3d"', gcs_web)
        self.assertIn('data-src="/3d"', gcs_web)

        with open(os.path.join(ROOT_DIR, ".gitignore"), encoding="utf-8") as fh:
            gi = fh.read()
        for entry in ("include/usv_secrets.h", "gcs_local_config.json", "gsheets_retry_queue.json"):
            self.assertIn(entry, gi)

    def test_13_nan_inf_overflow_and_wqi_salinity(self):
        import usv_protocol

        # Non-finite and overflow values must fall back to default (never clamp NaN to min_val)
        for bad in ("nan", "NaN", "inf", "-inf", "Infinity", "1e400", float("nan"), float("inf"), float("-inf")):
            self.assertEqual(usv_protocol.safe_int(bad, default=42, min_val=0, max_val=100), 42)
            self.assertEqual(usv_protocol.safe_float(bad, default=-1.0, min_val=0.0, max_val=14.0), -1.0)
            self.assertIsNone(usv_protocol.to_int(bad))
            self.assertIsNone(usv_protocol.to_float(bad))

        # Battery cell cutoffs 4.55 / 8.65 / 12.95
        self.assertEqual(usv_protocol.calc_battery_cell_count(4.20), 1)
        self.assertEqual(usv_protocol.calc_battery_cell_count(4.55), 1)
        self.assertEqual(usv_protocol.calc_battery_cell_count(4.60), 2)
        self.assertEqual(usv_protocol.calc_battery_cell_count(8.40), 2)
        self.assertEqual(usv_protocol.calc_battery_cell_count(8.65), 2)
        self.assertEqual(usv_protocol.calc_battery_cell_count(8.70), 3)
        self.assertEqual(usv_protocol.calc_battery_cell_count(12.60), 3)
        self.assertEqual(usv_protocol.calc_battery_cell_count(12.95), 3)
        self.assertEqual(usv_protocol.calc_battery_cell_count(13.20), 4)

        # calc_wqi must pass tds into do_saturation_mgl(temp_c, tds)
        seen_args = []
        orig_sat = usv_protocol.do_saturation_mgl

        def _spy_sat(t, tds_val=0.0):
            seen_args.append((t, tds_val))
            return orig_sat(t, tds_val)

        usv_protocol.do_saturation_mgl = _spy_sat
        try:
            wqi_res = usv_protocol.calc_wqi(7.2, 6.8, 12000.0, 5.0, 28.0)
            self.assertGreater(wqi_res, 0)
            self.assertEqual(seen_args[-1], (28.0, 12000.0))
        finally:
            usv_protocol.do_saturation_mgl = orig_sat

        # Mirror sensor-fault bounds in evaluate_qcvn_status
        self.assertIn("LỖI CẢM BIẾN", usv_protocol.evaluate_qcvn_status(7.0, 200.0, 5.0, -127.0, 7.0))
        self.assertIn("LỖI CẢM BIẾN", usv_protocol.evaluate_qcvn_status(7.0, 200.0, 5.0, 85.0, 7.0))
        self.assertIn("LỖI CẢM BIẾN", usv_protocol.evaluate_qcvn_status(7.0, 15000.0, 5.0, 28.0, 7.0))
        self.assertIn("LỖI CẢM BIẾN", usv_protocol.evaluate_qcvn_status(7.0, 200.0, 3500.0, 28.0, 7.0))
        self.assertIn("LỖI CẢM BIẾN", usv_protocol.evaluate_qcvn_status(7.0, 200.0, 5.0, 28.0, 30.0))

    def test_14_get_csrf_blocked_falsey_flags_and_ssrf_dns(self):
        import socket
        import threading
        import urllib.error
        import urllib.request

        server = gcs.ReusableThreadingHTTPServer(("127.0.0.1", 0), gcs.GcsWebHandler)
        port = server.server_address[1]
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        base = f"http://127.0.0.1:{port}"
        try:
            def _req(path, method="GET", body=None, headers=None):
                if isinstance(body, dict):
                    data = json.dumps(body).encode("utf-8")
                elif isinstance(body, str):
                    data = body.encode("utf-8")
                else:
                    data = body
                req = urllib.request.Request(base + path, data=data, headers=headers or {}, method=method)
                try:
                    with urllib.request.urlopen(req, timeout=5) as resp:
                        return resp.status, dict(resp.headers), resp.read().decode("utf-8", "replace")
                except urllib.error.HTTPError as e:
                    return e.code, dict(e.headers), e.read().decode("utf-8", "replace")

            # 1) /api/auth_status returns 200 with boolean authenticated + X-Content-Type-Options: nosniff
            code, hdrs, txt = _req("/api/auth_status")
            self.assertEqual(code, 200)
            self.assertEqual(hdrs.get("X-Content-Type-Options"), "nosniff")
            self.assertFalse(json.loads(txt)["authenticated"])

            code, _, txt = _req("/api/auth_status", headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(code, 200)
            self.assertTrue(json.loads(txt)["authenticated"])

            # 2) /api/cmd and /api/sar_victim blocked on GET (405)
            self.assertEqual(_req("/api/cmd?estop=1")[0], 405)
            self.assertEqual(_req("/api/sar_victim?conf=90")[0], 405)

            # 3) Sensitive GET endpoints gated behind auth
            for ep in ("/api/raw_line?since=0", "/api/config", "/api/export/csv", "/api/export/gpx", "/api/ai_consult"):
                self.assertEqual(_req(ep)[0], 401, f"Expected 401 for unauthenticated {ep}")
                self.assertEqual(_req(ep, headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN})[0], 200, f"Expected 200 for authorized {ep}")

            # 4) Login cookie uses SameSite=Strict and cross-site POST is blocked with 403
            code, hdrs, _ = _req("/api/login", method="POST", body={"token": gcs.GCS_ADMIN_TOKEN}, headers={"Content-Type": "application/json"})
            self.assertEqual(code, 200)
            self.assertIn("SameSite=Strict", hdrs.get("Set-Cookie", ""))
            code, _, _ = _req("/api/cmd", method="POST", body={"ping": 1}, headers={"Content-Type": "application/json", "Origin": "https://evil.example", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(code, 403)

            # 5) Falsey boolean flags (JSON & form-urlencoded) must NOT trigger E-Stop
            while not gcs.cmd_queue.empty():
                gcs.cmd_queue.get_nowait()
            code, _, txt = _req("/api/cmd", method="POST", body={"estop": False}, headers={"Content-Type": "application/json", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(code, 200)
            self.assertEqual(json.loads(txt)["enqueued"], 0)
            code, _, txt = _req("/api/cmd", method="POST", body="estop=0&goto=false", headers={"Content-Type": "application/x-www-form-urlencoded", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(code, 200)
            self.assertEqual(json.loads(txt)["enqueued"], 0)
            self.assertTrue(gcs.cmd_queue.empty())

            # 6) /api/vision_report does not actuate CO2 drop; /api/survey_grid supports up to 32 waypoints
            code, _, txt = _req("/api/vision_report", method="POST", body={"victim_conf": 95, "auto_drop": True}, headers={"Content-Type": "application/json", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(code, 200)
            self.assertEqual(json.loads(txt).get("queued"), "")
            self.assertFalse(gcs.latest_telemetry["sar"]["dep"])

            wps = [{"lat": 10.77 + i * 0.0001, "lng": 106.70 + i * 0.0001} for i in range(20)]
            code, _, txt = _req("/api/survey_grid", method="POST", body={"waypoints": wps}, headers={"Content-Type": "application/json", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(code, 200)
            self.assertEqual(json.loads(txt)["count"], 20)

            # 7) SSRF DNS check + LAN IP allowed + NaN JSON safety
            self.assertTrue(gcs.is_valid_camera_url("http://192.168.4.20:81/stream"))
            orig_getaddrinfo = socket.getaddrinfo
            socket.getaddrinfo = lambda h, p, *a, **kw: [(socket.AF_INET, socket.SOCK_STREAM, 6, "", ("127.0.0.1", 80))]
            try:
                self.assertFalse(gcs.is_valid_camera_url("http://rebind.example/stream"))
            finally:
                socket.getaddrinfo = orig_getaddrinfo

            with gcs.telemetry_lock:
                gcs.latest_telemetry["ph"] = float("nan")
            code, _, txt = _req("/api/telemetry")
            self.assertEqual(code, 200)
            self.assertIsNone(json.loads(txt)["ph"])
        finally:
            server.shutdown()
            server.server_close()

    def test_15_healer_token_sharing_and_profile_retry_queue(self):
        import urllib.request
        import usv_protocol
        import chemstation_auto_healer as ah
        import gsheets_live_bridge as br

        # 1) load_or_create_local_admin_token generates, persists, and reuses token without env var
        cfg_file = os.path.join(self._tmpdir.name, "local_cfg.json")
        orig_env = os.environ.pop("GCS_ADMIN_TOKEN", None)
        try:
            tok1 = usv_protocol.load_or_create_local_admin_token(cfg_file)
            tok2 = usv_protocol.load_or_create_local_admin_token(cfg_file)
            self.assertGreaterEqual(len(tok1), 12)
            self.assertEqual(tok1, tok2)
        finally:
            if orig_env is not None:
                os.environ["GCS_ADMIN_TOKEN"] = orig_env

        # 2) Auto-healer must NOT update cooldown when send_emergency_command fails
        orig_snap = ah.get_telemetry_snapshot
        orig_cmd = ah.send_emergency_command
        orig_ct1 = ah._last_ct1_cmd_ts
        ah._last_ct1_cmd_ts = 0.0
        try:
            ah.get_telemetry_snapshot = lambda: {"ct1": 1, "adf": 0, "bat": 12.2, "batpct": 90, "alr": 0, "flags2": 0}
            ah.send_emergency_command = lambda q: False
            ah.check_and_heal_hardware_telemetry()
            self.assertEqual(ah._last_ct1_cmd_ts, 0.0)
        finally:
            ah.get_telemetry_snapshot = orig_snap
            ah.send_emergency_command = orig_cmd
            ah._last_ct1_cmd_ts = orig_ct1

        # 3) Profile items in retry_queue are flushed as mode="profile" (not wrapped in mode="batch")
        tmp_csv = os.path.join(self._tmpdir.name, "retry.csv")
        uploader = br.Uploader("https://example.com/exec", "sheet123", tmp_csv, retries=1, timeout=5)
        uploader.retry_queue.clear()
        uploader.retry_queue.append({"mode": "profile", "ph1": 7.1, "src": "TEST"})
        uploader.retry_queue.append({"mode": "tele", "seq": 10, "ph": 7.2})

        posted = []

        class _OkResp:
            status = 200
            def __init__(self, body_b): self._b = body_b
            def __enter__(self): return self
            def __exit__(self, *a): return False
            def read(self, n=-1): return self._b

        def _mock_open(req, timeout=15):
            obj = json.loads(req.data.decode("utf-8"))
            posted.append(obj)
            if obj.get("mode") == "batch":
                return _OkResp(b"OK_BATCH_1")
            return _OkResp(b"OK_PROFILE")

        orig_open = urllib.request.urlopen
        urllib.request.urlopen = _mock_open
        try:
            uploader.flush_retry_queue()
            self.assertEqual(len(uploader.retry_queue), 0)
            self.assertTrue(any(p.get("mode") == "profile" and p.get("ph1") == 7.1 for p in posted))
            self.assertTrue(any(p.get("mode") == "batch" and len(p.get("batch", [])) == 1 for p in posted))

            # 4) send_discord_report tolerates None fields
            ok_dc = br.send_discord_report(
                {"seq": None, "ph": None, "do": None, "tds": None, "bat": None, "amp": None, "dist": None},
                webhook_url="https://discord.com/api/webhooks/123/abc",
            )
            self.assertTrue(ok_dc)
        finally:
            urllib.request.urlopen = orig_open

    def test_16_apps_script_formula_sanitization_and_contracts(self):
        import subprocess

        gs_path = os.path.join(ROOT_DIR, "google_sheets_script.gs")
        node_script = r"""
const fs = require('fs');
const vm = require('vm');
const code = fs.readFileSync(process.argv[1], 'utf8');
const propsMap = { API_SECRET_TOKEN: 'secret123' };
const ctx = {
  Date, Math, Number, String, Array, Object, JSON, RegExp, Error,
  isNaN, isFinite, encodeURIComponent, decodeURIComponent,
  Logger: { log() {} },
  Utilities: { formatDate: () => '2026-11-27' },
  PropertiesService: {
    getScriptProperties: () => ({
      getProperty: (k) => (k in propsMap ? propsMap[k] : null),
      setProperty: (k, v) => { propsMap[k] = String(v); }
    })
  },
  LockService: { getScriptLock: () => ({ tryLock: () => true, releaseLock: () => {} }) },
  ContentService: {
    MimeType: { TEXT: 'TEXT', JSON: 'JSON' },
    createTextOutput: (s) => ({
      _text: s,
      setMimeType() { return this; }
    })
  },
  SpreadsheetApp: {
    getActiveSpreadsheet: () => ({
      getName: () => 'TestSheet',
      getUrl: () => 'https://docs.google.com/spreadsheets/d/test',
      getSheetByName: () => null,
      insertSheet: () => ({
        getLastRow: () => 1,
        getLastColumn: () => 30,
        getRange: () => ({
          setValues() { return this; },
          setFontWeight() { return this; },
          setBackground() { return this; },
          setNumberFormats() { return this; },
          setBackgrounds() { return this; },
          setFontColors() { return this; },
          setFontWeights() { return this; },
          getValues: () => [[]]
        }),
        setFrozenRows() {},
        appendRow() {}
      })
    })
  },
  MailApp: { sendEmail() {} },
  UrlFetchApp: { fetch: () => ({ getResponseCode: () => 204 }) }
};
vm.runInNewContext(code, ctx);
const assert = (cond, msg) => { if (!cond) throw new Error(msg); };
assert(ctx.sanitizeCell_('=CMD|calc') === "'=CMD|calc", 'sanitize = failed');
assert(ctx.sanitizeCell_('+1+1') === "'+1+1", 'sanitize + failed');
assert(ctx.sanitizeCell_('-1') === "'-1", 'sanitize - failed');
assert(ctx.sanitizeCell_('@SUM(A1)') === "'@SUM(A1)", 'sanitize @ failed');
assert(ctx.sanitizeCell_('ESP32') === 'ESP32', 'safe text altered');
assert(ctx.numOrBlank_('NaN') === '', 'NaN not blank');
assert(ctx.numOrBlank_('Infinity') === '', 'Infinity not blank');
assert(ctx.numOrBlank_(0) === 0, 'zero became blank');
const emptyBatch = ctx.writeTelemetryBatch_(ctx.SpreadsheetApp.getActiveSpreadsheet(), []);
assert(emptyBatch && emptyBatch.count === 0 && emptyBatch.notify === null, 'empty batch contract failed');
const alarmBody = ctx.buildAlarmBody_({ seq: 0, ph: 0, do: 0, tds: 0, ec: 0, ntu: 0, temp: 0, bat: 0, lat: 0, lng: 0, sats: 0 }, 'OK');
assert(alarmBody.includes('pH: 0') && alarmBody.includes('DO: 0 mg/L'), 'alarm body zero rendering failed');
const getStatus = ctx.doGet({ parameter: { mode: 'status' } });
assert(JSON.parse(getStatus._text).ok === true, 'doGet mode=status blocked unexpectedly');
const unauthPost = ctx.doPost({ parameter: {}, postData: { contents: JSON.stringify({ mode: 'tele', ph: 7.0 }) } });
assert(unauthPost._text === 'ERR_UNAUTHORIZED', 'unauthenticated write not blocked');
console.log('APPS_SCRIPT_VM_OK');
"""
        res = subprocess.run(["node", "-e", node_script, gs_path], capture_output=True, text=True, timeout=15)
        self.assertEqual(res.returncode, 0, f"Node check failed: {res.stderr}\n{res.stdout}")
        self.assertIn("APPS_SCRIPT_VM_OK", res.stdout)

    def test_17_healer_circuit_breaker_and_heartbeat_watchdog(self):
        import collections
        import subprocess
        import time
        import urllib.request
        import chemstation_auto_healer as ah

        orig_hb = ah.HEARTBEAT_PATH
        orig_status = ah.HEALER_STATUS_PATH
        orig_open = urllib.request.urlopen
        orig_popen = subprocess.Popen
        orig_sleep = time.sleep
        orig_time_fn = time.time
        orig_is_resp = ah.is_gcs_server_responding
        orig_probe = ah.probe_gcs_server_health
        orig_term = ah._terminate_managed_proc
        orig_ts = ah._restart_timestamps
        orig_until = ah._circuit_open_until
        orig_trips = ah._circuit_trip_count
        orig_healthy = ah._healthy_since_ts
        orig_proc = ah._spawned_gcs_proc
        orig_stats = copy.deepcopy(dict(ah.healer_stats))
        orig_incidents = list(ah.healer_stats["recent_incidents"])

        fake_now = [1700000000.0]

        class _MockResp:
            def __init__(self, payload_dict, status=200):
                self.status = status
                self._b = json.dumps(payload_dict).encode("utf-8")

            def __enter__(self):
                return self

            def __exit__(self, *a):
                return False

            def read(self, n=-1):
                return self._b

        class _DummyProc:
            def __init__(self, pid=4242):
                self.pid = pid

            def poll(self):
                return None

        try:
            ah.HEARTBEAT_PATH = os.path.join(self._tmpdir.name, "hb.json")
            ah.HEALER_STATUS_PATH = os.path.join(self._tmpdir.name, "healer_status.json")
            ah._restart_timestamps = collections.deque(maxlen=20)
            ah._circuit_open_until = 0.0
            ah._circuit_trip_count = 0
            ah._healthy_since_ts = 0.0
            ah._spawned_gcs_proc = None
            ah.healer_stats["circuit_state"] = "CLOSED"
            ah.healer_stats["recent_incidents"] = collections.deque(maxlen=30)

            time.time = lambda: fake_now[0]
            time.sleep = lambda s: None

            # 1) Stale heartbeat with DIFFERENT pid must NOT false-trigger deadlock
            with open(ah.HEARTBEAT_PATH, "w", encoding="utf-8") as fh:
                json.dump({"pid": 9999, "ts": fake_now[0] - 60.0}, fh)
            urllib.request.urlopen = lambda req, timeout=2.5: _MockResp({"ok": True, "pid": 4242, "rss_mb": 42.0})
            ok, reason = ah.probe_gcs_server_health()
            self.assertTrue(ok, f"Different PID stale heartbeat falsely tripped: {reason}")

            # 2) Stale heartbeat with MATCHING live pid MUST trigger HEARTBEAT_STALE
            with open(ah.HEARTBEAT_PATH, "w", encoding="utf-8") as fh:
                json.dump({"pid": 4242, "ts": fake_now[0] - 60.0}, fh)
            ok, reason = ah.probe_gcs_server_health()
            self.assertFalse(ok)
            self.assertIn("HEARTBEAT_STALE", reason)

            # 3) Fresh heartbeat + RSS > MAX_RSS_MB MUST trigger MEMORY_LEAK
            with open(ah.HEARTBEAT_PATH, "w", encoding="utf-8") as fh:
                json.dump({"pid": 4242, "ts": fake_now[0] - 1.0}, fh)
            urllib.request.urlopen = lambda req, timeout=2.5: _MockResp({"ok": True, "pid": 4242, "rss_mb": 620.5})
            ok, reason = ah.probe_gcs_server_health()
            self.assertFalse(ok)
            self.assertIn("MEMORY_LEAK", reason)

            # 4) Circuit breaker: 5 restarts in window allowed, 6th opens circuit (180s -> 360s -> 600s)
            spawns = []
            subprocess.Popen = lambda *a, **kw: spawns.append(a) or _DummyProc(4242)
            ah._terminate_managed_proc = lambda: None
            ah.is_gcs_server_responding = lambda: False

            for _ in range(5):
                fake_now[0] += 5.0
                ah.restart_gcs_server_process("SERVER_DOWN")
            self.assertEqual(len(spawns), 5)
            self.assertEqual(ah.healer_stats["circuit_state"], "CLOSED")

            # 6th attempt trips circuit breaker with 180s cooldown
            fake_now[0] += 5.0
            ah.restart_gcs_server_process("SERVER_DOWN")
            self.assertEqual(len(spawns), 5)
            self.assertEqual(ah.healer_stats["circuit_state"], "OPEN")
            self.assertAlmostEqual(ah._circuit_open_until - fake_now[0], 180.0, places=2)
            self.assertEqual(ah.healer_stats["recent_incidents"][-1]["category"], "CIRCUIT_BREAKER_OPEN")
            self.assertFalse(ah.healer_stats["recent_incidents"][-1]["healed"])

            # While open, restarts are skipped
            fake_now[0] += 60.0
            ah.restart_gcs_server_process("SERVER_DOWN")
            self.assertEqual(len(spawns), 5)

            # After 180s cooldown expires, timestamps still inside 300s window trip 360s cooldown
            fake_now[0] += 125.0
            ah.restart_gcs_server_process("SERVER_DOWN")
            self.assertEqual(len(spawns), 5)
            self.assertAlmostEqual(ah._circuit_open_until - fake_now[0], 360.0, places=2)

            # Trip #3 inside window caps at 600s
            ah._restart_timestamps = collections.deque([fake_now[0] - 10.0] * 5, maxlen=20)
            fake_now[0] += 361.0
            ah._restart_timestamps = collections.deque([fake_now[0] - 10.0] * 5, maxlen=20)
            ah.restart_gcs_server_process("SERVER_DOWN")
            self.assertAlmostEqual(ah._circuit_open_until - fake_now[0], 600.0, places=2)

            # 5) Healthy >= HEALTHY_RESET_SEC resets circuit breaker to CLOSED
            ah.probe_gcs_server_health = lambda: (True, "OK")
            ah.check_and_heal_server_health()
            self.assertEqual(ah.healer_stats["circuit_state"], "OPEN")
            fake_now[0] += ah.HEALTHY_RESET_SEC + 1.0
            ah.check_and_heal_server_health()
            self.assertEqual(ah.healer_stats["circuit_state"], "CLOSED")
            self.assertEqual(ah._circuit_trip_count, 0)
            self.assertEqual(ah._circuit_open_until, 0.0)
        finally:
            ah.HEARTBEAT_PATH = orig_hb
            ah.HEALER_STATUS_PATH = orig_status
            urllib.request.urlopen = orig_open
            subprocess.Popen = orig_popen
            time.sleep = orig_sleep
            time.time = orig_time_fn
            ah.is_gcs_server_responding = orig_is_resp
            ah.probe_gcs_server_health = orig_probe
            ah._terminate_managed_proc = orig_term
            ah._restart_timestamps = orig_ts
            ah._circuit_open_until = orig_until
            ah._circuit_trip_count = orig_trips
            ah._healthy_since_ts = orig_healthy
            ah._spawned_gcs_proc = orig_proc
            ah.healer_stats.clear()
            ah.healer_stats.update(orig_stats)
            ah.healer_stats["recent_incidents"] = collections.deque(orig_incidents, maxlen=30)

    def test_18_health_endpoint_adr_and_3pt_ph_cmd(self):
        import threading
        import urllib.error
        import urllib.request

        server = gcs.ReusableThreadingHTTPServer(("127.0.0.1", 0), gcs.GcsWebHandler)
        port = server.server_address[1]
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        base = f"http://127.0.0.1:{port}"
        try:
            def _req(path, method="GET", body=None, headers=None):
                data = json.dumps(body).encode("utf-8") if isinstance(body, dict) else body
                req = urllib.request.Request(base + path, data=data, headers=headers or {}, method=method)
                try:
                    with urllib.request.urlopen(req, timeout=5) as resp:
                        return resp.status, json.loads(resp.read().decode("utf-8", "replace"))
                except urllib.error.HTTPError as e:
                    return e.code, json.loads(e.read().decode("utf-8", "replace"))

            code, h_obj = _req("/api/health")
            self.assertEqual(code, 200)
            self.assertTrue(h_obj.get("ok"))
            self.assertEqual(h_obj.get("pid"), os.getpid())
            for k in ("uptime_s", "threads", "rss_mb", "serial_rx_age_s", "queue_len"):
                self.assertIn(k, h_obj)
                self.assertIsInstance(h_obj[k], (int, float))

            hdrs = {"Content-Type": "application/json", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN}
            for payload, expected_cmd in [
                ({"adr": 1}, "ADR:1"),
                ({"adr": 0}, "ADR:0"),
                ({"cal_ph": 401}, "CMD:401,90,20"),
                ({"cal_ph": 686}, "CMD:686,90,20"),
                ({"cal_ph": 700}, "CMD:700,90,20"),
                ({"cal_ph": 918}, "CMD:918,90,20"),
                ({"cal_ph": 920}, "CMD:918,90,20"),
            ]:
                c, res_obj = _req("/api/cmd", method="POST", body=payload, headers=hdrs)
                self.assertEqual(c, 200)
                self.assertEqual(res_obj.get("cmds"), [expected_cmd])
                queued = gcs.cmd_queue.get_nowait()
                self.assertEqual(queued, expected_cmd + "\n")
        finally:
            server.shutdown()
            server.server_close()

    def test_19_khkt_validation_suite_all_6_analyzers(self):
        import csv
        from tools import khkt_validation_suite as kvs

        tpl_dir = os.path.join(self._tmpdir.name, "khkt_tpl")
        paths = kvs.generate_templates(tpl_dir)
        self.assertEqual(len(paths), 6)
        for p in paths:
            self.assertTrue(os.path.isfile(p))
            with open(p, "r", encoding="utf-8", newline="") as fh:
                rows = list(csv.DictReader(fh))
            self.assertEqual(len(rows), 0, f"Template {p} must contain no fake data rows")

        self.assertTrue(kvs.run_self_test())

        do_res = kvs.analyze_virtual_do([
            {"temp_c": 26.0, "tds_ppm": 200.0, "ph": 7.2, "ntu": 5.0, "ref_do_mgl": 7.77},
            {"temp_c": 30.0, "tds_ppm": 500.0, "ph": 7.4, "ntu": 20.0, "ref_do_mgl": 7.18},
        ])
        self.assertEqual(do_res["n"], 2)
        self.assertEqual(do_res["temp_range"], (26.0, 30.0))

        gl_res = kvs.analyze_ground_loop([
            {"mode": "tds_off", "ph_val": 7.00},
            {"mode": "tds_continuous", "ph_val": 7.50},
            {"mode": "tds_mux_ads1115", "ph_val": 7.05},
        ])
        self.assertAlmostEqual(gl_res["drift_reduction_pct"], 90.0, places=1)

        vis_res = kvs.analyze_vision_eval([
            {"clarity": "clear", "lighting": "day", "gt_person": 1, "pred_person": 1, "threshold_used": 0.45, "e2e_latency_ms": 100.0},
            {"clarity": "turbid", "lighting": "dusk", "gt_person": 0, "pred_person": 1, "threshold_used": 0.55, "e2e_latency_ms": 200.0},
        ])
        self.assertAlmostEqual(vis_res["precision"], 0.5, places=3)
        self.assertAlmostEqual(vis_res["recall"], 1.0, places=3)
        self.assertAlmostEqual(vis_res["e2e_avg_ms"], 150.0, places=2)

    def test_20_new_firmware_and_vision_upgrade_contracts(self):
        checks = [
            (os.path.join("src", "usv_buoy", "sensors_water.cpp"), ["phSlopeAlk", "phDriftWarning", "RAW_RTCA,"]),
            (os.path.join("src", "usv_buoy", "comms_lora_4g.cpp"), ["rfAuthFailCount"]),
            (os.path.join("src", "ground_station", "main.cpp"), ["gcsLoraAdrEnabled", "gcsPktDropCount", "gcsBootStrapMask", "[GCS-VSPI-BENCH]"]),
            (os.path.join("public", "omni_vision_ai.js"), ["calcDynamicConfidenceThreshold", "sarConfirmStreak", "lastFrameArrivalPerfMs"]),
        ]
        for rel, symbols in checks:
            fpath = os.path.join(ROOT_DIR, rel)
            with open(fpath, "r", encoding="utf-8") as fh:
                src = fh.read()
            for sym in symbols:
                self.assertIn(sym, src, f"Missing {sym} in {rel}")

    def test_21_dual_motor_wifi_direct_and_cockpit_contracts(self):
        checks = [
            (os.path.join("src", "usv_buoy", "config_pins.h"), ["USE_DUAL_MOTOR_L298N", "PIN_MOTOR_R_PWM", "USV_WIFI_UDP_PORT"]),
            (os.path.join("src", "usv_buoy", "nav_pid.cpp"), ["driveDualMotorRaw", "applyDifferentialCommand", "updateSmoothDualMotor"]),
            (os.path.join("src", "usv_buoy", "comms_lora_4g.cpp"), ["startUsvWifiDirect", "updateUsvWifiDirectUdp", "/api/live", "/api/joy"]),
            ("gcs_web_server.py", ["buoy_wifi_udp_thread", "send_joy_command", "/api/joy", "/api/stream", "/api/wifi_buoy_config", "cockpit.html"]),
            (os.path.join("public", "cockpit.html"), ["vectorHelmSvg", "mixDifferential", "/api/joy", "/api/stream", "/api/wifi_buoy_config"]),
            (os.path.join("public", "hardware_3d.html"), ["dual_thrusters_l298n", "lidar_tfmini", "jsn_sr04t_3ch"]),
            ("firebase.json", ["/cockpit", "/model3d"]),
        ]
        for rel, symbols in checks:
            fpath = os.path.join(ROOT_DIR, rel)
            with open(fpath, "r", encoding="utf-8") as fh:
                src = fh.read()
            for sym in symbols:
                self.assertIn(sym, src, f"Missing {sym} in {rel}")

    def test_22_gcs_tft_upgraded_ui_and_menu_contracts(self):
        checks = [
            (os.path.join("src", "ground_station", "gcs_config.h"), ["TOTAL_TFT_PAGES      7", "BGR565", "C_ABYSS_BG", "C_AQUA", "GCS_MENU_COUNT"]),
            (os.path.join("src", "ground_station", "gcs_ui_tft.cpp"), ["drawStaticScreenPage6", "drawMenuPageTFT", "drawNavalCard", "pctL", "pctR", "LD:", "VSPI", "STRAP:"]),
            (os.path.join("src", "ground_station", "gcs_comms.cpp"), ["executeGcsMenuItem", "CMD:401,90,20", "CMD:686,90,20", "CMD:918,90,20"]),
            (os.path.join("src", "ground_station", "main.cpp"), ["executeGcsMenuItem", "gcsMenuIdx", 'activeCtrlSrc = "MENU"']),
            (os.path.join("src", "ground_station", "gcs_web.cpp"), ["setTftPage(6)", "repeat(7,1fr)"]),
        ]
        for rel, symbols in checks:
            fpath = os.path.join(ROOT_DIR, rel)
            with open(fpath, "r", encoding="utf-8") as fh:
                src = fh.read()
            for sym in symbols:
                self.assertIn(sym, src, f"Missing {sym} in {rel}")

    def test_23_trilink_handover_4g_turbo_and_dual_ap_diag_contracts(self):
        checks = [
            (os.path.join("include", "usv_common.h"), ["WINCH_CMD_SIM4G_TURBO", "WINCH_CMD_WIFI_LINK_MODE", "ActiveLinkTier", "TRI_LINK_UDP_PORT", "TRI_LINK_SIM4G_TURBO_MS"]),
            (os.path.join("src", "usv_buoy", "comms_lora_4g.cpp"), ["updateUsvTriLinkHandover", "sim4gTurboEnabled", "usvDnsServer", '"/api/diag"', "usvI2cFoundMask"]),
            (os.path.join("src", "ground_station", "main.cpp"), ["processIncomingBuoyPacket", "gcsActiveLinkTier", "gcsHandoverCount", "LINK_WIFI_DIRECT"]),
            (os.path.join("src", "ground_station", "gcs_web.cpp"), ['"/diag"', '"/api/diag"', "sim4g_turbo", "trilink"]),
            (os.path.join("src", "ground_station", "gcs_ui_tft.cpp"), ["LINK_WIFI_DIRECT", "SIM 4G Turbo"]),
            ("gcs_web_server.py", ["sim4g_turbo", "trilink"]),
            (os.path.join("public", "cockpit.html"), ["sim4g_turbo", "trilink"]),
        ]
        for rel, symbols in checks:
            fpath = os.path.join(ROOT_DIR, rel)
            with open(fpath, "r", encoding="utf-8") as fh:
                src = fh.read()
            for sym in symbols:
                self.assertIn(sym, src, f"Missing {sym} in {rel}")

    def test_24_full_system_sync_discord_diag_and_mfd_lcd(self):
        import threading
        import urllib.error
        import urllib.request
        from unittest import mock

        # 1) Verify raw USB forwarding with LINK:WIFI_20HZ and valid *CRC8
        fields_45 = [
            "7.15", "310", "8", "27.8", "0.45", "12.25", "0.3", "0", "1", "0.1",
            "180.0", "21.05482", "105.82145", "0", "0", "301", "7.40", "16383", "94", "30.0",
            "620", "0.00", "0", "41.2", "12", "0.0", "6.2", "0.0", "16386", "180.0",
            "165.0", "0.0", "0.0", "0.0", "0.0", "2", "135.0", "148.0",
            "1510", "360", "175", "1655", "2820", "180", "128",
        ]
        body = "USV:" + ",".join(fields_45)
        raw_line = f"[GCS-RAW-RX len=220] LINK:WIFI_20HZ RSSI:-54 SNR:9.5 | {body}*{gcs.calc_keyed_crc8(body):02X}"
        self.assertTrue(gcs.parse_usv_telemetry(raw_line, port_name="TEST-RAW"))
        with gcs.telemetry_lock:
            self.assertEqual(gcs.latest_telemetry.get("link_tier"), "WIFI_20HZ")

        # 2) Verify /diag, /api/diag, /api/discord_test & /api/config (SYNC_URL + DC_URL)
        while not gcs.cmd_queue.empty():
            gcs.cmd_queue.get_nowait()

        server = gcs.ReusableThreadingHTTPServer(("127.0.0.1", 0), gcs.GcsWebHandler)
        port = server.server_address[1]
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        base = f"http://127.0.0.1:{port}"
        orig_cfg = gcs.load_gcs_config()
        try:
            def _req(path, method="GET", body=None, headers=None):
                data = json.dumps(body).encode("utf-8") if isinstance(body, dict) else body
                req = urllib.request.Request(base + path, data=data, headers=headers or {}, method=method)
                try:
                    with urllib.request.urlopen(req, timeout=5) as resp:
                        return resp.status, dict(resp.headers), resp.read().decode("utf-8", "replace")
                except urllib.error.HTTPError as e:
                    return e.code, dict(e.headers), e.read().decode("utf-8", "replace")

            code, _, html_diag = _req("/diag")
            self.assertEqual(code, 200)
            self.assertIn("UsvCore", html_diag)

            code, _, raw_diag = _req("/api/diag")
            self.assertEqual(code, 200)
            diag_json = json.loads(raw_diag)
            self.assertIn("sync", diag_json)
            self.assertIn("telemetry", diag_json)
            self.assertIn("ho_cnt", diag_json["telemetry"])

            # Auth gate on /api/discord_test
            code, _, _ = _req("/api/discord_test", method="POST", body={})
            self.assertEqual(code, 401)

            hdrs = {"Content-Type": "application/json", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN}
            with mock.patch.object(gcs, "send_discord_webhook_py", return_value=(True, 204, "")) as m_dc:
                code, _, raw_dc = _req(
                    "/api/discord_test",
                    method="POST",
                    body={"webhook": "https://discord.com/api/webhooks/123456/testtoken"},
                    headers=hdrs,
                )
                self.assertEqual(code, 200)
                self.assertTrue(json.loads(raw_dc).get("ok"))
                m_dc.assert_called_once()

            code, _, _ = _req(
                "/api/config",
                method="POST",
                body={
                    "url": "https://script.google.com/macros/s/demo/exec",
                    "discord": "https://discord.com/api/webhooks/123456/testtoken",
                },
                headers=hdrs,
            )
            self.assertEqual(code, 200)
            queued = []
            while not gcs.cmd_queue.empty():
                queued.append(gcs.cmd_queue.get_nowait())
            self.assertTrue(any(q.startswith("SYNC_URL:https://") for q in queued))
            self.assertTrue(any(q.startswith("DC_URL:https://") for q in queued))
        finally:
            gcs.save_gcs_config(orig_cfg)
            while not gcs.cmd_queue.empty():
                gcs.cmd_queue.get_nowait()
            server.shutdown()
            server.server_close()

        # 3) Verify source contracts across firmware, bridge, MFD LCD & web portals
        checks = [
            (os.path.join("src", "ground_station", "main.cpp"), ["[GCS-RAW-RX", "syncLocalLoraProfileIfCmd37", "DC_URL:", "DISCORD_TEST"]),
            (os.path.join("src", "ground_station", "gcs_comms.cpp"), ["getActiveLinkTierName", "gcsHandoverCount", "LiDAR/JSN"]),
            (os.path.join("src", "ground_station", "gcs_config.h"), ["C_SKY_DEEP", "C_SEA_DEEP", "C_LED_OFF"]),
            (os.path.join("src", "ground_station", "gcs_ui_tft.cpp"), ["C_SKY_DEEP", "C_SEA_DEEP", "WIFI 20Hz", "drawTriLinkBar"]),
            ("gsheets_live_bridge.py", ["discordapp.com/api/webhooks/", "v5.0-SOLAR-SONAR-PRO", "LiDAR/JSN"]),
            (os.path.join("public", "diag.html"), ["/api/diag", "/api/discord_test", "UsvCore"]),
            (os.path.join("public", "index.html"), ['href="/diag"']),
            (os.path.join("public", "cockpit.html"), ['href="/diag"']),
            ("firebase.json", ["/diag", "/xray"]),
        ]
        for rel, symbols in checks:
            fpath = os.path.join(ROOT_DIR, rel)
            with open(fpath, "r", encoding="utf-8") as fh:
                src = fh.read()
            for sym in symbols:
                self.assertIn(sym, src, f"Missing {sym} in {rel}")

    def test_25_binary_86b_telemetry_parity_and_hotplug_lora(self):
        import usv_protocol as proto

        self.assertEqual(proto.BINARY_TELE_STRUCT.size, 86)
        self.assertLess(proto.BINARY_TELE_STRUCT.size, 90)

        sample = {
            "seq": 777,
            "lat": 21.05482,
            "lng": 105.82145,
            "ph": 7.24,
            "tds": 315.0,
            "ntu": 14.5,
            "temp": 28.6,
            "amp": -1.12,
            "bat": 12.18,
            "do": 7.42,
            "roll": -2.3,
            "pitch": 1.8,
            "hdg": 182.5,
            "depth": 1.05,
            "mpuT": 31.4,
            "ec": 630.0,
            "s3ChipT": 42.1,
            "spd": 1.85,
            "alt": 5.4,
            "homed": 22.8,
            "tgtHdg": 180.0,
            "dist": 135.0,
            "distL": 180.0,
            "distR": 210.0,
            "solv": 17.65,
            "bstv": 12.35,
            "solw": 15.8,
            "hw": 16383,
            "flags2": 0x4106,
            "s3_bflags": 0x80,
            "bat_mv": 2832,
            "stage": 4,
            "alerts": 0,
            "wqi": 93,
            "sats": 10,
            "pwrst": 1,
            "adcFault": 0,
            "ct1": 0,
            "ct2": 1,
            "dr_active": True,
            "has_thermal": True,
            "s3_heap_kb": 184,
            "ph_slope_pct": 98,
            "thermal_max_c": 36.4,
        }
        raw = proto.pack_binary_telemetry_v5(sample)
        self.assertEqual(len(raw), 86)
        unpacked = proto.unpack_binary_telemetry_v5(raw)
        self.assertEqual(unpacked["seq"], 777)
        self.assertAlmostEqual(unpacked["ph"], 7.24, places=2)
        self.assertAlmostEqual(unpacked["amp"], -1.12, places=2)
        self.assertAlmostEqual(unpacked["thermal_max_c"], 36.4, places=1)
        self.assertEqual(unpacked["ph_slope_pct"], 98)
        self.assertTrue(unpacked["dr_active"])
        self.assertTrue(unpacked["has_thermal"])

        bad_crc = bytearray(raw)
        bad_crc[-1] ^= 0xFF
        with self.assertRaises(ValueError):
            proto.unpack_binary_telemetry_v5(bytes(bad_crc))

        bad_mac = bytearray(raw)
        bad_mac[10] ^= 0x01
        with self.assertRaises(ValueError):
            proto.unpack_binary_telemetry_v5(bytes(bad_mac))

        self.assertTrue(gcs.parse_usv_telemetry("BIN:" + raw.hex().upper(), port_name="TEST-BIN"))
        with gcs.telemetry_lock:
            self.assertEqual(gcs.latest_telemetry.get("seq"), 777)
            self.assertAlmostEqual(gcs.latest_telemetry.get("thermal_max_c"), 36.4, places=1)

        checks = [
            (os.path.join("include", "usv_common.h"), ["sizeof(UsvBinaryTelemetryV5) == 86", "WINCH_CMD_REVERSE_DEBRIS", "WINCH_CMD_BINARY_TELE_MODE"]),
            (os.path.join("src", "usv_buoy", "comms_lora_4g.cpp"), ["sendBinaryTelemetryFrame", "sx1278ReadReg(0x42)"]),
            (os.path.join("src", "ground_station", "gcs_comms.cpp"), ["gcsPushLog", "gcsLoraReady"]),
            (os.path.join("src", "ground_station", "main.cpp"), ["processIncomingBinaryTelemetryV5", "BIN_MODE:"]),
        ]
        for rel, symbols in checks:
            fpath = os.path.join(ROOT_DIR, rel)
            with open(fpath, "r", encoding="utf-8") as fh:
                src = fh.read()
            for sym in symbols:
                self.assertIn(sym, src, f"Missing {sym} in {rel}")

    def test_26_hmac_cmd_geofence_polygon_and_pdf_brief(self):
        import threading
        import urllib.error
        import urllib.request
        import usv_protocol as proto

        while not gcs.cmd_queue.empty():
            gcs.cmd_queue.get_nowait()

        server = gcs.ReusableThreadingHTTPServer(("127.0.0.1", 0), gcs.GcsWebHandler)
        port = server.server_address[1]
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        base = f"http://127.0.0.1:{port}"
        orig_cfg = gcs.load_gcs_config()
        orig_gf = gcs.load_geofence_config()
        orig_seq = gcs._cmd_last_seq
        try:
            def _req(path, method="GET", body=None, headers=None):
                data = json.dumps(body).encode("utf-8") if isinstance(body, dict) else body
                req = urllib.request.Request(base + path, data=data, headers=headers or {}, method=method)
                try:
                    with urllib.request.urlopen(req, timeout=5) as resp:
                        return resp.status, dict(resp.headers), resp.read().decode("utf-8", "replace")
                except urllib.error.HTTPError as e:
                    return e.code, dict(e.headers), e.read().decode("utf-8", "replace")

            hdrs = {"Content-Type": "application/json", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN}
            # 1) Signed HMAC command succeeds; forged/replayed rejected with 403
            seq_ok = max(1000, int(orig_seq) + 10)
            pkt = proto.sign_hmac_command("CMD:0,90,40", seq_ok)
            c, _, raw_ok = _req("/api/cmd_hmac", method="POST", body={"packet": pkt, "unwrap": 1}, headers=hdrs)
            self.assertEqual(c, 200)
            self.assertTrue(json.loads(raw_ok).get("ok"))
            self.assertEqual(gcs.cmd_queue.get_nowait().strip(), "CMD:0,90,40")

            # Replay same seq -> 403
            c, _, _ = _req("/api/cmd_hmac", method="POST", body={"packet": pkt, "unwrap": 1}, headers=hdrs)
            self.assertEqual(c, 403)

            # 2) Geofence setup + violation auto-RTH
            c, _, raw_gf = _req("/api/geofence", method="POST", body={
                "mode": "circle", "center_lat": 21.05482, "center_lng": 105.82145, "radius_m": 40.0, "auto_rth": True
            }, headers=hdrs)
            self.assertEqual(c, 200)
            self.assertTrue(json.loads(raw_gf)["geofence"]["mode"] == "circle")
            with gcs._geofence_lock:
                gcs._last_geofence_rth_ts = 0.0
            self.assertTrue(gcs.check_geofence_violation(21.05680, 105.82145))
            self.assertEqual(gcs.cmd_queue.get_nowait().strip(), "CMD:0,90,10")

            # 3) Polygon Lawnmower mission generation
            poly = [
                [21.05460, 105.82120],
                [21.05460, 105.82180],
                [21.05510, 105.82180],
                [21.05510, 105.82120],
            ]
            c, _, raw_poly = _req("/api/mission/polygon", method="POST", body={
                "polygon": poly, "spacing_m": 15.0, "heading_deg": 35.0, "auto_start": False
            }, headers=hdrs)
            self.assertEqual(c, 200)
            poly_res = json.loads(raw_poly)
            self.assertGreaterEqual(poly_res["count"], 2)

            # 4) Stratified CSV & PDF Report Brief
            c, _, csv_txt = _req("/api/export/stratified_csv", headers=hdrs)
            self.assertEqual(c, 200)
            self.assertIn("QCVN", csv_txt)

            c, _, brief_html = _req("/api/export/report_brief", headers=hdrs)
            self.assertEqual(c, 200)
            self.assertIn("QCVN 08:2023", brief_html)
        finally:
            gcs._cmd_last_seq = orig_seq
            gcs.save_geofence_config(orig_gf)
            gcs.save_gcs_config(orig_cfg)
            while not gcs.cmd_queue.empty():
                gcs.cmd_queue.get_nowait()
            server.shutdown()
            server.server_close()

        for rel, symbols in [
            (os.path.join("public", "usv_core.js"), ["signCommandHmac32", "startGamepadPolling", "generatePolygonLawnmower", "openPdfReportBrief"]),
            (os.path.join("public", "index.html"), ["tacHmacPreview", "tacGamepadPill", "/api/export/report_brief"]),
        ]:
            with open(os.path.join(ROOT_DIR, rel), "r", encoding="utf-8") as fh:
                src = fh.read()
            for sym in symbols:
                self.assertIn(sym, src, f"Missing {sym} in {rel}")

    def test_27_ph_nernst_rtca_winch_shoal_dr_and_dp_burst(self):
        import usv_protocol as proto

        # Verify healthy electrode vs aging electrode
        good = proto.diagnose_ph_electrode_health(2675.0, 2500.0, 2365.0, 25.0)
        self.assertGreater(good["slope_pct"], 85.0)
        self.assertFalse(good["aging_warn"])

        aged = proto.diagnose_ph_electrode_health(2580.0, 2410.0, 2390.0, 25.0)
        self.assertLess(aged["slope_pct"], 85.0)
        self.assertTrue(aged["aging_warn"])

        # Verify stratification inversion & benthic hypoxia alerts
        anom = proto.evaluate_stratification_anomaly(
            {"valid": True, "temp": 26.0, "ph": 7.2, "do": 7.1},
            {"valid": True, "temp": 26.5, "ph": 7.0, "do": 5.2},
            {"valid": True, "temp": 28.4, "ph": 6.5, "do": 3.2},
        )
        self.assertTrue(anom["valid"])
        self.assertTrue(anom["thermal_inversion"])
        self.assertTrue(anom["benthic_hypoxia"])

        checks = [
            (os.path.join("include", "usv_common.h"), ["evalPh3PointQuadraticNernst", "diagnosePhElectrode", "pushAndEvaluateAdaptive", "evaluateStratificationProfile", "BAT_PRO_T2_ECO_CELL_V"]),
            (os.path.join("src", "usv_buoy", "sensors_water.cpp"), ["evalPh3PointQuadraticNernst", "pushAndEvaluateAdaptive", "autoDetectThermalCamera"]),
            (os.path.join("src", "usv_buoy", "winch_ctrl.cpp"), ["lakeMaxSafeDepthM", "[USV-SHOAL]"]),
            (os.path.join("src", "usv_buoy", "nav_pid.cpp"), ["updateDeadReckoning", "updateVirtualAnchorDP", "startReverseDebrisClear"]),
            (os.path.join("src", "usv_buoy", "failsafe_power.cpp"), ["proEcoDerateActive", "BAT_PRO_T3_RTH_CELL_V"]),
        ]
        for rel, symbols in checks:
            with open(os.path.join(ROOT_DIR, rel), "r", encoding="utf-8") as fh:
                src = fh.read()
            for sym in symbols:
                self.assertIn(sym, src, f"Missing {sym} in {rel}")

    def test_28_thermal_cam_cpl_shader_and_auto_healer_sqlite(self):
        import threading
        import urllib.request
        import chemstation_auto_healer as healer
        from tools import khkt_validation_suite as kvs

        # 1) Statistical KPIs & TN1..TN6 benchmark builder
        stats = kvs.calc_mean_median_sd([10.0, 12.0, 14.0])
        self.assertAlmostEqual(stats["mean"], 12.0, places=3)
        self.assertAlmostEqual(stats["median"], 12.0, places=3)
        fit = kvs.calc_r2_and_rmse([1.0, 2.0, 3.0], [1.1, 1.9, 3.0])
        self.assertGreater(fit["r2"], 0.98)
        self.assertLess(fit["rmse"], 0.15)
        self.assertEqual(len(kvs.build_tn1_tn6_benchmark_plan()), 6)

        # 2) Auto-Healer LocalSqliteVault archival
        db_path = os.path.join(self._tmpdir.name, "vault_test.db")
        vault = healer.LocalSqliteVault(db_path=db_path)
        try:
            self.assertTrue(vault.archive_telemetry({"seq": 55, "ph": 7.1, "tds": 250, "ntu": 8, "temp": 28.0, "bat": 12.1, "wqi": 92, "qcvn": "A"}))
            self.assertTrue(vault.record_incident_db("TEST_EVENT", "Sample detail", "NOOP", True))
            cnt = vault.get_recent_counts()
            self.assertGreaterEqual(cnt["snapshots"], 1)
            self.assertGreaterEqual(cnt["events"], 1)
        finally:
            vault.close()

        # 3) /api/thermal GET endpoint
        server = gcs.ReusableThreadingHTTPServer(("127.0.0.1", 0), gcs.GcsWebHandler)
        port = server.server_address[1]
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        try:
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/api/thermal", timeout=5) as resp:
                self.assertEqual(resp.status, 200)
                th = json.loads(resp.read().decode("utf-8", "replace"))
            self.assertTrue(th.get("ok"))
            self.assertIn("max_c", th)
            self.assertIn("source", th)
        finally:
            server.shutdown()
            server.server_close()

        checks = [
            (os.path.join("src", "esp32_cam", "main.cpp"), ['"/thumb"', '"/thermal"', "OV2640_RADIOMETRIC", "AMG8833"]),
            (os.path.join("public", "omni_vision_ai.js"), ["omniGlCanvas", "omniBtnCpl", "omniBtnThermal", "omniBtnSarSiren"]),
            (os.path.join("public", "sw.js"), ["aqua-sentinel-v7"]),
            (os.path.join("docs", "HO_SO_THIET_KE_PRO_VA_6_THUC_NGHIEM_KHKT.md"), ["TN1", "TN6", "UsvBinaryTelemetryV5"]),
        ]
        for rel, symbols in checks:
            with open(os.path.join(ROOT_DIR, rel), "r", encoding="utf-8") as fh:
                src = fh.read()
            for sym in symbols:
                self.assertIn(sym, src, f"Missing {sym} in {rel}")


if __name__ == "__main__":
    unittest.main(verbosity=2)
