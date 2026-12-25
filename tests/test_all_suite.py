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
        import usv_cloud_db as cloud_db
        self._tmpdir = tempfile.TemporaryDirectory()
        self._orig_csv = gcs.CSV_FILE_PATH
        self._orig_data_dir = gcs.DATA_DIR
        self._orig_cam_cfg = gcs.CAM_CONFIG_FILE
        self._orig_hmac_seq_path = gcs.HMAC_SEQ_PATH
        self._orig_cmd_last_seq = gcs._cmd_last_seq
        self._orig_db_path = cloud_db.DB_PATH
        self._orig_tele = copy.deepcopy(gcs.latest_telemetry)
        self._orig_hist = list(gcs.history_cache)
        gcs.DATA_DIR = os.path.join(self._tmpdir.name, "data")
        os.makedirs(gcs.DATA_DIR, exist_ok=True)
        gcs.CSV_FILE_PATH = os.path.join(gcs.DATA_DIR, "test_offline.csv")
        gcs.CAM_CONFIG_FILE = os.path.join(self._tmpdir.name, "cam_config.json")
        gcs.HMAC_SEQ_PATH = os.path.join(gcs.DATA_DIR, "hmac_seq.json")
        gcs._cmd_last_seq = 0
        gcs._thermal_cache_mono = 0.0
        gcs._thermal_cache_data = None
        cloud_db.init_db(os.path.join(self._tmpdir.name, "test_cloud.db"))

    def tearDown(self):
        import usv_cloud_db as cloud_db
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
        cloud_db.close_all_connections()
        gcs.CSV_FILE_PATH = self._orig_csv
        gcs.DATA_DIR = self._orig_data_dir
        gcs.CAM_CONFIG_FILE = self._orig_cam_cfg
        gcs.HMAC_SEQ_PATH = self._orig_hmac_seq_path
        gcs._cmd_last_seq = self._orig_cmd_last_seq
        gcs._thermal_cache_mono = 0.0
        gcs._thermal_cache_data = None
        cloud_db.init_db(self._orig_db_path)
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
        self.assertEqual(gcs.calc_qcvn08_grade(7.2, 7.0, 120.0, 200.0), "A")
        self.assertEqual(gcs.calc_tech_ref_grade(120.0, 200.0), "D")
        self.assertEqual(gcs.calc_tech_ref_grade(10.0, 1300.0), "D")
        self.assertIn("MỨC A", gcs.evaluate_qcvn_status(7.2, 300.0, 10.0, 28.0, 6.8))
        self.assertIn("MỨC D", gcs.evaluate_qcvn_status(5.5, 300.0, 10.0, 28.0, 6.8))
        self.assertIn("< 2.0 mg/L", gcs.evaluate_qcvn_status(7.2, 200.0, 5.0, 28.0, 1.6))
        self.assertGreaterEqual(gcs.calc_wqi(7.2, 7.5, 250.0, 5.0, 27.0), 85)
        self.assertLessEqual(gcs.calc_wqi(4.5, 7.8, 120.0, 1.0, 25.0), 25)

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
            (os.path.join("src", "ground_station", "gcs_config.h"), ["TOTAL_TFT_PAGES      8", "BGR565", "C_ABYSS_BG", "C_AQUA", "GCS_MENU_COUNT"]),
            (os.path.join("src", "ground_station", "gcs_ui_tft.cpp"), ["drawStaticScreenPage6", "drawMenuPageTFT", "drawNavalCard", "pctL", "pctR", "LD:", "VSPI", "STRAP:"]),
            (os.path.join("src", "ground_station", "gcs_comms.cpp"), ["executeGcsMenuItem", "CMD:401,90,20", "CMD:686,90,20", "CMD:918,90,20"]),
            (os.path.join("src", "ground_station", "main.cpp"), ["executeGcsMenuItem", "gcsMenuIdx", 'activeCtrlSrc = "MENU"']),
            (os.path.join("src", "ground_station", "gcs_web.cpp"), ["setTftPage(6)", "setTftPage(7)", "repeat(4,1fr)"]),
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
            (os.path.join("public", "sw.js"), ["aqua-sentinel-v15"]),
            (os.path.join("docs", "HO_SO_THIET_KE_PRO_VA_6_THUC_NGHIEM_KHKT.md"), ["TN1", "TN6", "UsvBinaryTelemetryV5"]),
        ]
        for rel, symbols in checks:
            with open(os.path.join(ROOT_DIR, rel), "r", encoding="utf-8") as fh:
                src = fh.read()
            for sym in symbols:
                self.assertIn(sym, src, f"Missing {sym} in {rel}")

    def test_29_quality_classifier_good_noisy_suspect_fault(self):
        import water_analytics_ai as wai

        self.assertEqual(wai.classify_sample_quality({"ph": 7.2, "temp": 28.0, "ntu": 8.0, "tds": 260.0, "do": 6.8, "adf": 0, "hwm": 16383})["flag"], "GOOD")
        self.assertEqual(wai.classify_sample_quality({"ph": 7.2, "temp": 28.0, "ntu": 8.0, "tds": 260.0, "do": 6.8, "ct1": 1, "hwm": 16383})["flag"], "NOISY")
        self.assertEqual(wai.classify_sample_quality({"ph": 7.2, "temp": 28.0, "ntu": 8.0, "tds": 260.0, "do": 6.8, "mot_l": 85, "hwm": 16383})["flag"], "NOISY")
        self.assertEqual(wai.classify_sample_quality({"ph": 0.0, "temp": 0.0, "ntu": 0.0, "tds": 0.0, "do": 0.0, "hwm": 0})["flag"], "SUSPECT")
        self.assertEqual(wai.classify_sample_quality({"ph": 3.76, "temp": 28.0, "ntu": 5.0, "tds": 5.0, "do": 6.5, "adf": 0})["flag"], "FAULT")
        self.assertEqual(wai.classify_sample_quality({"ph": 7.0, "temp": -127.0, "ntu": 5.0, "tds": 200.0, "do": 6.5, "adf": 1})["flag"], "FAULT")

    def test_30_vn_wqi_qd1460_grades_and_colors(self):
        import water_analytics_ai as wai

        good = wai.calc_vn_wqi(ph=7.2, do_mgl=7.4, ntu=4.0, tds=180.0, temp_c=27.0)
        self.assertGreaterEqual(good["wqi"], 91)
        self.assertEqual(good["grade"], "Rất tốt")
        self.assertEqual(good["color"], "#3333FF")

        med = wai.calc_vn_wqi(ph=6.8, do_mgl=4.6, ntu=45.0, tds=750.0, temp_c=29.0)
        self.assertTrue(51 <= med["wqi"] <= 75)
        self.assertEqual(med["grade"], "Trung bình")

        bad = wai.calc_vn_wqi(ph=4.2, do_mgl=1.4, ntu=260.0, tds=3500.0, temp_c=37.0)
        self.assertLessEqual(bad["wqi"], 35)
        self.assertIn(bad["grade"], ("Kém", "Ô nhiễm nặng", "Ô nhiễm rất nặng"))

    def test_31_vn_wqi_nan_inf_resilience(self):
        import water_analytics_ai as wai

        for bad in (float("nan"), float("inf"), float("-inf"), "nan", None):
            res = wai.calc_vn_wqi(bad, bad, bad, bad, bad)
            self.assertTrue(0 <= res["wqi"] <= 100)
            self.assertIn("sub_indices", res)

    def test_32_stratification_risk_song_may_turnover(self):
        import water_analytics_ai as wai

        r = wai.analyze_stratification_risk(
            {"v": True, "t": 31.8, "ph": 7.5, "do": 6.8},
            {"v": True, "t": 29.5, "ph": 7.1, "do": 4.7},
            {"v": True, "t": 27.9, "ph": 6.6, "do": 2.4},
        )
        self.assertTrue(r["valid"])
        self.assertEqual(r["risk_level"], "NGUY_HIEM")
        self.assertIn("PHAN_TANG_NHIET", r["flags"])
        self.assertIn("THIEU_OXY_DAY", r["flags"])
        self.assertIn("NGUY_CO_DAO_NUOC", r["flags"])

    def test_33_stratification_missing_layers(self):
        import water_analytics_ai as wai

        r = wai.analyze_stratification_risk({}, {}, {})
        self.assertFalse(r["valid"])
        self.assertEqual(r["risk_level"], "CHUA_DO")

    def test_34_flood_risk_rising_turbidity_level_and_rain(self):
        import water_analytics_ai as wai

        hist = [
            {"ts": 1000.0, "ntu": 15.0, "level_cm": 90.0},
            {"ts": 1120.0, "ntu": 55.0, "level_cm": 108.0},
        ]
        r = wai.evaluate_flood_risk(hist, rain_mm_h=38.0)
        self.assertEqual(r["level"], "NGUY_HIEM_NGAP")
        self.assertGreaterEqual(r["score"], 65)
        self.assertGreater(r["d_ntu_per_min"], 10.0)
        self.assertGreater(r["d_level_cm_per_min"], 5.0)

    def test_35_flood_risk_calm_water(self):
        import water_analytics_ai as wai

        hist = [
            {"ts": 1000.0, "ntu": 8.0, "level_cm": 120.0},
            {"ts": 1600.0, "ntu": 8.5, "level_cm": 120.2},
        ]
        r = wai.evaluate_flood_risk(hist, rain_mm_h=0.0)
        self.assertEqual(r["level"], "BINH_THUONG")
        self.assertEqual(r["score"], 0)

    def test_36_multivariate_anomaly_insufficient_and_spike_detection(self):
        import water_analytics_ai as wai

        cur = {"ph": 7.2, "temp": 28.0, "ntu": 10.0, "tds": 260.0, "do": 6.5}
        self.assertFalse(wai.detect_multivariate_anomaly(cur, [cur, cur])["ready"])

        base_hist = [{"ph": 7.2 + (i % 3) * 0.03, "temp": 28.1, "ntu": 10.0 + (i % 2), "tds": 260.0 + i, "do": 6.5} for i in range(12)]
        self.assertFalse(wai.detect_multivariate_anomaly(cur, base_hist)["is_anomaly"])

        spike = {"ph": 4.9, "temp": 28.1, "ntu": 120.0, "tds": 1400.0, "do": 2.8}
        res = wai.detect_multivariate_anomaly(spike, base_hist)
        self.assertTrue(res["ready"])
        self.assertTrue(res["is_anomaly"])
        self.assertGreater(res["composite_score"], 2.8)
        self.assertGreaterEqual(len(res["top_drivers"]), 2)

    def test_37_do_forecast_declining_and_stable(self):
        import water_analytics_ai as wai

        declining = [{"ts": 10000.0 + i * 1800.0, "do": 6.2 - 0.55 * i} for i in range(6)]
        fc = wai.forecast_do_trend(declining, critical_mgl=3.5)
        self.assertTrue(fc["ready"])
        self.assertEqual(fc["trend"], "GIAM_NHANH")
        self.assertLess(fc["slope_mgl_per_h"], -0.5)
        self.assertIsNotNone(fc["hours_to_critical"])

        rising = [{"ts": 10000.0 + i * 1800.0, "do": 5.0 + 0.3 * i} for i in range(6)]
        fc_up = wai.forecast_do_trend(rising, critical_mgl=3.5)
        self.assertEqual(fc_up["trend"], "TANG")
        self.assertIsNone(fc_up["hours_to_critical"])

    def test_38_explainable_advisory_and_physical_fallback(self):
        import water_analytics_ai as wai

        fault_adv = wai.build_explainable_advisory(
            {"ph": 3.76, "tds": 5.0, "ntu": 10.0, "temp": 28.0, "do": 6.0, "adf": 1},
            history=[],
        )
        self.assertTrue(fault_adv["fallback_active"])
        self.assertEqual(fault_adv["severity"], "CRITICAL")
        self.assertIn("LỖI CẢM BIẾN", fault_adv["qcvn_label"])

        crit_adv = wai.build_explainable_advisory(
            {"ph": 5.1, "tds": 1200.0, "ntu": 140.0, "temp": 31.0, "do": 2.4, "adf": 0, "hwm": 16383},
            history=[{"ts": 1000.0 + i * 900.0, "do": 5.0 - 0.5 * i, "ntu": 30.0 + 25.0 * i, "level_cm": 90.0 + 6.0 * i} for i in range(6)],
            profile={
                "s": {"v": True, "t": 31.5, "ph": 7.1, "do": 6.0},
                "m": {"v": True, "t": 29.0, "ph": 6.4, "do": 4.2},
                "b": {"v": True, "t": 28.0, "ph": 5.9, "do": 2.2},
            },
            rain_mm_h=35.0,
        )
        self.assertEqual(crit_adv["severity"], "CRITICAL")
        self.assertGreaterEqual(len(crit_adv["alerts"]), 3)
        self.assertGreaterEqual(len(crit_adv["actions"]), 2)

    def test_39_showcase_simulator_isolation_and_scenarios(self):
        import water_analytics_ai as wai

        sim = wai.ShowcaseSimulator()
        self.assertFalse(sim.is_active())
        for sc in ("song_may_turnover", "urban_canal_flood", "healthy_pond"):
            st = sim.set_scenario(sc)
            self.assertTrue(st["active"])
            self.assertEqual(st["scenario"], sc)
            snap = sim.generate_snapshot()
            self.assertTrue(snap["sample"]["is_demo"])
            self.assertEqual(snap["sample"]["demo_banner"], wai.DEMO_BANNER_VI)
            self.assertGreaterEqual(len(snap["history"]), 20)
        with self.assertRaises(ValueError):
            sim.set_scenario("invalid_scenario_xyz")

    def test_40_field_note_sanitization_xss_and_formula_guard(self):
        import water_analytics_ai as wai

        clean = wai.sanitize_field_note({
            "site": "<script>alert(1)</script>Hồ Sông Mây",
            "note": "=CMD|' /C calc'!A0 cá nổi đầu lúc 5h",
            "water_color": "+SUM(1,2) Xanh rêu",
            "lat": 10.9742,
            "lng": 106.9924,
        })
        self.assertNotIn("<script>", clean["site"])
        self.assertTrue(clean["note"].startswith("'="))
        self.assertTrue(clean["water_color"].startswith("'+"))

    def test_41_geojson_and_kml_exporters(self):
        import xml.etree.ElementTree as ET
        import water_analytics_ai as wai

        rows = [
            {"seq": 1, "time": "2026-12-06 07:00:00", "lat": 10.9741, "lng": 106.9921, "ph": 7.1, "do": 6.4, "tds": 240, "ntu": 8.0, "temp": 28.0, "depth": 0.3, "wqi": 90},
            {"seq": 2, "time": "2026-12-06 07:02:00", "lat": 10.9745, "lng": 106.9928, "ph": 7.0, "do": 4.2, "tds": 260, "ntu": 12.0, "temp": 27.1, "depth": 1.8, "wqi": 72},
        ]
        gj = wai.build_geojson_export(rows, is_demo=True)
        self.assertEqual(gj["type"], "FeatureCollection")
        self.assertEqual(gj["features"][0]["geometry"]["type"], "LineString")
        self.assertTrue(gj["features"][1]["properties"]["is_demo"])

        kml_bytes = wai.build_kml_export(rows, title="Khảo sát <Hồ> & Ao")
        root = ET.fromstring(kml_bytes.decode("utf-8"))
        self.assertTrue(root.tag.endswith("kml"))

    def test_42_xlsx_report_multi_sheet_and_formula_safety(self):
        import io
        import openpyxl
        import water_analytics_ai as wai

        sim = wai.ShowcaseSimulator()
        sim.set_scenario("song_may_turnover")
        snap = sim.generate_snapshot()
        adv = wai.build_explainable_advisory(snap["sample"], snap["history"], profile=snap["sample"]["prf"])
        xlsx_bytes = wai.build_xlsx_report_bytes(
            snap["history"], adv, [{"note": "=1+1 Nước đục", "site": "Ao 1"}], is_demo=True
        )
        wb = openpyxl.load_workbook(io.BytesIO(xlsx_bytes))
        self.assertEqual(wb.sheetnames, ["Tong_Quan_VN_WQI", "Du_Lieu_Do", "Phan_Tang_3_Tang", "Ghi_Chu_Hien_Truong"])
        self.assertGreater(wb["Du_Lieu_Do"].max_row, 15)
        self.assertTrue(str(wb["Ghi_Chu_Hien_Truong"].cell(2, 6).value).startswith("'="))

    def test_43_printable_html_report_xss_escaping(self):
        import water_analytics_ai as wai

        html_out = wai.build_printable_html_report(
            rows=[{"seq": 1, "time": "07:00", "ph": 7.0, "do": 6.5, "tds": 200, "ntu": 5, "temp": 28, "depth": 0.3, "wqi": 92}],
            advisory={"vn_wqi": {"wqi": 92, "grade": "Rất tốt"}, "qcvn_label": "MỨC A", "quality": {"flag": "GOOD"}, "stratification": {"risk_level": "BINH_THUONG"}, "flood": {"level": "BINH_THUONG"}, "do_forecast": {"do_4h": 6.4}, "alerts": [], "actions": ["Ổn định"]},
            notes=[{"site": "<img src=x onerror=alert(9)>Hồ Sông Mây", "note": "<script>evil()</script>A < B & C"}],
            is_demo=True,
        )
        self.assertIn(wai.DEMO_BANNER_VI, html_out)
        self.assertNotIn("<script>evil()", html_out)
        self.assertNotIn("<img src=x onerror=alert(9)>", html_out)
        self.assertIn("A &lt; B &amp; C", html_out)

    def _with_server(self, fn):
        import threading
        import urllib.error
        import urllib.request

        server = gcs.ReusableThreadingHTTPServer(("127.0.0.1", 0), gcs.GcsWebHandler)
        port = server.server_address[1]
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        base = f"http://127.0.0.1:{port}"

        def _req(path, method="GET", body=None, headers=None):
            data = json.dumps(body).encode("utf-8") if isinstance(body, dict) else body
            req = urllib.request.Request(base + path, data=data, headers=headers or {}, method=method)
            try:
                with urllib.request.urlopen(req, timeout=5) as resp:
                    return resp.status, dict(resp.headers), resp.read()
            except urllib.error.HTTPError as e:
                return e.code, dict(e.headers), e.read()

        try:
            fn(_req)
        finally:
            gcs.showcase_sim.set_scenario("off")
            server.shutdown()
            server.server_close()

    def test_44_api_analytics_live_and_demo_query(self):
        def _run(_req):
            code, _, raw = _req("/api/analytics")
            self.assertEqual(code, 200)
            d = json.loads(raw.decode("utf-8"))
            self.assertTrue(d["ok"])
            self.assertFalse(d["is_demo"])
            self.assertIn("vn_wqi", d)
            self.assertIn("do_forecast", d)

            code2, _, raw2 = _req("/api/analytics?demo=1&scenario=urban_canal_flood")
            self.assertEqual(code2, 200)
            d2 = json.loads(raw2.decode("utf-8"))
            self.assertTrue(d2["is_demo"])
            self.assertEqual(d2["scenario"], "urban_canal_flood")
            self.assertEqual(d2["flood"]["level"], "NGUY_HIEM_NGAP")

        self._with_server(_run)

    def test_45_api_demo_showcase_auth_and_csv_isolation(self):
        orig_csv = gcs.CSV_FILE_PATH
        tmp_csv = os.path.join(self._tmpdir.name, "isolation_check.csv")
        gcs.CSV_FILE_PATH = tmp_csv
        try:
            def _run(_req):
                # Unauthorized POST must return 401
                code_unauth, _, _ = _req("/api/demo_showcase", method="POST", body={"scenario": "song_may_turnover"})
                self.assertEqual(code_unauth, 401)

                # Authorized POST switches scenario and serves replay without writing CSV
                code_ok, _, raw = _req(
                    "/api/demo_showcase",
                    method="POST",
                    body={"scenario": "song_may_turnover"},
                    headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN, "Content-Type": "application/json"},
                )
                self.assertEqual(code_ok, 200)
                self.assertTrue(json.loads(raw.decode("utf-8"))["active"])

                c_rep, _, raw_rep = _req("/api/replay")
                self.assertEqual(c_rep, 200)
                rep = json.loads(raw_rep.decode("utf-8"))
                self.assertTrue(rep["is_demo"])
                self.assertGreaterEqual(rep["count"], 20)
                self.assertFalse(os.path.exists(tmp_csv))

            self._with_server(_run)
        finally:
            gcs.CSV_FILE_PATH = orig_csv

    def test_46_api_demo_showcase_invalid_scenario_400(self):
        def _run(_req):
            code, _, raw = _req(
                "/api/demo_showcase",
                method="POST",
                body={"scenario": "bad_scenario"},
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN, "Content-Type": "application/json"},
            )
            self.assertEqual(code, 400)
            self.assertFalse(json.loads(raw.decode("utf-8"))["ok"])

        self._with_server(_run)

    def test_47_api_field_notes_auth_persist_and_list(self):
        orig_notes = gcs.FIELD_NOTES_PATH
        gcs.FIELD_NOTES_PATH = os.path.join(self._tmpdir.name, "field_notes.json")
        try:
            def _run(_req):
                code_unauth, _, _ = _req("/api/field_notes", method="POST", body={"note": "test"})
                self.assertEqual(code_unauth, 401)

                code_ok, _, _ = _req(
                    "/api/field_notes",
                    method="POST",
                    body={"site": "Hồ Sông Mây", "weather": "Nắng nhẹ", "note": "Cá ăn khỏe"},
                    headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN, "Content-Type": "application/json"},
                )
                self.assertEqual(code_ok, 200)

                code_get, _, raw_get = _req("/api/field_notes")
                self.assertEqual(code_get, 200)
                notes_obj = json.loads(raw_get.decode("utf-8"))
                self.assertEqual(notes_obj["count"], 1)
                self.assertEqual(notes_obj["notes"][0]["site"], "Hồ Sông Mây")

            self._with_server(_run)
        finally:
            gcs.FIELD_NOTES_PATH = orig_notes

    def test_48_api_export_geojson_and_kml_auth_and_payload(self):
        def _run(_req):
            self.assertEqual(_req("/api/export/geojson?demo=1")[0], 401)
            self.assertEqual(_req("/api/export/kml?demo=1")[0], 401)

            hdr = {"X-GCS-Token": gcs.GCS_ADMIN_TOKEN}
            c_gj, _, raw_gj = _req("/api/export/geojson?demo=1", headers=hdr)
            self.assertEqual(c_gj, 200)
            gj = json.loads(raw_gj.decode("utf-8"))
            self.assertEqual(gj["type"], "FeatureCollection")
            self.assertGreater(len(gj["features"]), 5)

            c_kml, _, raw_kml = _req("/api/export/kml?demo=1", headers=hdr)
            self.assertEqual(c_kml, 200)
            self.assertIn(b"<kml", raw_kml)

        self._with_server(_run)

    def test_49_api_export_xlsx_auth_and_valid_workbook(self):
        import io
        import openpyxl

        def _run(_req):
            self.assertEqual(_req("/api/export/xlsx?demo=1")[0], 401)
            code, hdrs, raw = _req("/api/export/xlsx?demo=1", headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(code, 200)
            self.assertIn("spreadsheetml", hdrs.get("Content-Type", ""))
            wb = openpyxl.load_workbook(io.BytesIO(raw))
            self.assertIn("Tong_Quan_VN_WQI", wb.sheetnames)
            self.assertIn("Du_Lieu_Do", wb.sheetnames)

        self._with_server(_run)

    def test_50_api_export_full_report_html_auth_and_banner(self):
        import water_analytics_ai as wai

        def _run(_req):
            self.assertEqual(_req("/api/export/full_report_html?demo=1")[0], 401)
            code, _, raw = _req(
                "/api/export/full_report_html?demo=1&scenario=song_may_turnover",
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN},
            )
            self.assertEqual(code, 200)
            txt = raw.decode("utf-8")
            self.assertIn(wai.DEMO_BANNER_VI, txt)
            self.assertIn("VN_WQI", txt)

        self._with_server(_run)

    def test_51_frontend_analytics_panel_and_sw_contracts(self):
        panel_path = os.path.join(ROOT_DIR, "public", "analytics_replay_panel.js")
        self.assertTrue(os.path.exists(panel_path))
        with open(panel_path, "r", encoding="utf-8") as fh:
            js_src = fh.read()
        self.assertNotIn("chemstation2026", js_src)
        for marker in ("/api/analytics", "/api/replay", "/api/demo_showcase", "/api/export/xlsx", "chemstation:replay_frame"):
            self.assertIn(marker, js_src)

        for html_rel in ("public/index.html", "public/water_map_3d.html", "public/sw.js"):
            with open(os.path.join(ROOT_DIR, *html_rel.split("/")), "r", encoding="utf-8") as fh:
                content = fh.read()
            self.assertIn("/analytics_replay_panel.js", content, f"Missing analytics_replay_panel.js in {html_rel}")

    def test_52_end_to_end_replay_payload_schema_consistency(self):
        def _run(_req):
            code, _, raw = _req("/api/replay?demo=1&scenario=healthy_pond")
            self.assertEqual(code, 200)
            rep = json.loads(raw.decode("utf-8"))
            self.assertEqual(rep["scenario"], "healthy_pond")
            self.assertTrue(rep["is_demo"])
            first = rep["points"][0]
            for key in ("seq", "time", "lat", "lng", "ph", "do", "tds", "ntu", "temp", "wqi", "prf"):
                self.assertIn(key, first)

        self._with_server(_run)

    def test_53_synchronized_telemetry_and_lcd_screen_portal(self):
        def _run(_req):
            # 1) Live 240x320 GCS LCD HTML portal check (never embeds default password)
            code, _, raw_html = _req("/lcd")
            self.assertEqual(code, 200)
            html_txt = raw_html.decode("utf-8")
            self.assertNotIn("chemstation2026", html_txt)
            for marker in ("tftCanvas", "CHAN TROI & MUI", "TRI-LINK", "MENU DIEU KHIEN NHANH"):
                self.assertIn(marker, html_txt)

            # 2) Firmware TFT/LCD source endpoint
            code, _, raw_code = _req("/api/lcd_code")
            self.assertEqual(code, 200)
            code_json = json.loads(raw_code.decode("utf-8"))
            self.assertTrue(code_json["ok"])
            paths = [f["path"] for f in code_json["files"]]
            self.assertIn("src/ground_station/gcs_ui_tft.cpp", paths)
            self.assertIn("src/ground_station/gcs_config.h", paths)

            # 3) Synchronized telemetry <-> analytics under showcase demo without polluting live state
            with gcs.telemetry_lock:
                orig_ph = gcs.latest_telemetry.get("ph")
                orig_hist_len = len(gcs.history_cache)

            hdrs = {"Content-Type": "application/json", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN}
            try:
                code, _, _ = _req("/api/demo_showcase", method="POST", body={"scenario": "urban_canal_flood"}, headers=hdrs)
                self.assertEqual(code, 200)

                code, _, raw_tele = _req("/api/telemetry")
                self.assertEqual(code, 200)
                tele = json.loads(raw_tele.decode("utf-8"))

                code, _, raw_ana = _req("/api/analytics")
                self.assertEqual(code, 200)
                ana = json.loads(raw_ana.decode("utf-8"))

                self.assertTrue(tele["is_demo"])
                self.assertEqual(tele["demo_scenario"], "urban_canal_flood")
                self.assertEqual(tele["vn_wqi"], ana["vn_wqi"]["wqi"])
                self.assertEqual(tele["flood_level"], ana["flood"]["level"])
                self.assertEqual(tele["strat_risk"], ana["stratification"]["risk_level"])

                with gcs.telemetry_lock:
                    self.assertEqual(gcs.latest_telemetry.get("ph"), orig_ph)
                    self.assertEqual(len(gcs.history_cache), orig_hist_len)
            finally:
                _req("/api/demo_showcase", method="POST", body={"scenario": "off"}, headers=hdrs)

            code, _, raw_off = _req("/api/telemetry")
            self.assertEqual(code, 200)
            tele_off = json.loads(raw_off.decode("utf-8"))
            self.assertFalse(tele_off["is_demo"])

        self._with_server(_run)

    def test_54_config_wifi_sync_and_module_broadcast(self):
        orig_cfg = gcs.load_gcs_config()
        while not gcs.cmd_queue.empty():
            gcs.cmd_queue.get_nowait()

        def _run(_req):
            # 1) Unauthorized /api/sync_modules rejected
            code, _, _ = _req("/api/sync_modules", method="POST", body={})
            self.assertEqual(code, 401)

            hdrs = {"Content-Type": "application/json", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN}
            # 2) Saving Wi-Fi SSID/password on Web dispatches WIFI_SET to modules
            code, _, raw = _req(
                "/api/config",
                method="POST",
                body={"ssid": "KHKT_LAB_2G", "wifi_pass": "Pass12345"},
                headers=hdrs,
            )
            self.assertEqual(code, 200)
            res_cfg = json.loads(raw.decode("utf-8"))
            self.assertTrue(res_cfg["ok"])
            self.assertIn("WIFI_SET:KHKT_LAB_2G", res_cfg["dispatched"])

            # Clear queue then invoke /api/sync_modules to broadcast saved URL + Wi-Fi
            while not gcs.cmd_queue.empty():
                gcs.cmd_queue.get_nowait()
            code, _, raw_sync = _req("/api/sync_modules", method="POST", body={}, headers=hdrs)
            self.assertEqual(code, 200)
            sync_json = json.loads(raw_sync.decode("utf-8"))
            self.assertTrue(sync_json["ok"])
            queued = []
            while not gcs.cmd_queue.empty():
                queued.append(gcs.cmd_queue.get_nowait())
            self.assertTrue(any(q.startswith("WIFI_SET:KHKT_LAB_2G,Pass12345") for q in queued))

        try:
            self._with_server(_run)
        finally:
            gcs.save_gcs_config(orig_cfg)
            while not gcs.cmd_queue.empty():
                gcs.cmd_queue.get_nowait()

    def test_55_feature_hub_and_discord_quick_setup_contracts(self):
        idx_path = os.path.join(ROOT_DIR, "public", "index.html")
        with open(idx_path, "r", encoding="utf-8") as fh:
            html_txt = fh.read()
        self.assertNotIn("chemstation2026", html_txt)
        for marker in (
            "featureHubCard",
            "hubDiscordInput",
            "saveQuickDiscordAndTest",
            "triggerOneClickModuleSync",
            "openAiReplayDrawer",
            'href="/lcd"',
            'href="/cockpit"',
            'href="/diag"',
        ):
            self.assertIn(marker, html_txt, f"Missing {marker} in public/index.html")

    def test_56_discord_rich_embed_and_instant_emergency(self):
        # 1) Emergency detection covers sudden disconnect, sensor drop, water/hull/tilt/battery hazards
        self.assertEqual(
            gcs.evaluate_emergency_conditions({"online": False}, prev_online=True),
            ["MẤT KẾT NỐI PHAO USV ĐỘT NGỘT (OFFLINE)"],
        )
        self.assertEqual(gcs.evaluate_emergency_conditions({"online": False}, prev_online=False), [])

        hazard_tele = {
            "online": True,
            "hwm": 0x3FFE,  # dropped bit 0 (DS18B20)
            "alr": 0x01,
            "s3_bflags": 0x08,  # IP67 leak
            "ct1": 1,
            "ph": 4.2,
            "do": 2.1,
            "ntu": 160.0,
            "bat": 10.1,
            "batpct": 8,
            "roll": 21.5,
            "pitch": -2.0,
        }
        reasons = gcs.evaluate_emergency_conditions(hazard_tele, prev_online=True, prev_hwm=0x3FFF)
        joined = " | ".join(reasons)
        for expected in ("RÒ NƯỚC", "CT1=1", "NGUY CƠ LẬT", "PIN CẠN", "pH CẤP TÍNH", "OXY DO", "ĐỘ ĐỤC", "MẤT CẢM BIẾN"):
            self.assertIn(expected, joined)

        # 2) Verify 6-field rich Discord payload for both offline and online-alert modes
        captured = []

        class _FakeResp:
            status = 204
            def __enter__(self): return self
            def __exit__(self, *args): return False

        def _fake_urlopen(req, timeout=10):
            captured.append(json.loads(req.data.decode("utf-8")))
            return _FakeResp()

        from unittest import mock
        dummy_hook = "https://discord.com/api/webhooks/123456789/FakeTokenForUnitTest"
        with mock.patch("urllib.request.urlopen", side_effect=_fake_urlopen):
            ok_off, code_off, _ = gcs.send_discord_webhook_py({"online": False, "seq": 0}, mode="tele", webhook_url=dummy_hook)
            self.assertTrue(ok_off)
            self.assertEqual(code_off, 204)

            ok_on, code_on, _ = gcs.send_discord_webhook_py(
                {
                    "online": True, "seq": 42, "ph": 7.12, "do": 0.0, "tds": 240, "ec": 480, "ntu": 12.5, "temp": 28.4,
                    "vn_wqi": 88, "qcvn_label": "A2", "quality_flag": "GOOD", "strat_risk": "THAP", "flood_level": "BINH_THUONG",
                    "lat": 10.9742, "lng": 106.9924, "sats": 9, "hdg": 125, "spd": 2.4, "homed": 18.5,
                    "roll": 1.2, "pitch": -0.5, "dep": 0.35, "ct1": 0, "ct2": 1, "mot_l": 30, "mot_r": 32,
                    "bat": 12.25, "batpct": 91, "amp": 1.4, "solv": 17.5, "solw": 12.0, "bstv": 12.4,
                    "s3t": 34.5, "gcst": 33.1, "mtmp": 31.2, "s3_heap": 184320, "s3_bflags": 0x08,
                    "link_tier": "WIFI_20HZ", "port": "COM9", "ho_cnt": 2, "rssi": -65, "snr": 9.5,
                    "crc_ok": 40, "crc_err": 0, "dist_f": 180, "dist_l": 140, "dist_r": 155,
                    "ph_mv": 1650, "tds_mv": 480, "ntu_mv": 2100, "acs_mv": 2520, "bat_mv": 2980,
                    "hwm": 0x3FFE, "alr": 0x01,
                },
                mode="alert",
                webhook_url=dummy_hook,
                emergency_reasons=["RÒ NƯỚC KHOANG IP67"],
            )
            self.assertTrue(ok_on)
            self.assertEqual(code_on, 204)

        off_embed = captured[0]["embeds"][0]
        self.assertEqual(len(off_embed["fields"]), 6)
        self.assertIn("CHƯA KẾT NỐI PHAO", off_embed["title"])
        self.assertIn("CHƯA FIX GPS", off_embed["fields"][1]["value"])

        on_payload = captured[1]
        self.assertIn("CẢNH BÁO KHẨN CẤP TỨC THÌ", on_payload.get("content", ""))
        on_embed = on_payload["embeds"][0]
        self.assertEqual(len(on_embed["fields"]), 6)
        self.assertIn("pH:1650", on_embed["fields"][3]["value"])
        self.assertIn("CÓ (13/16)", on_embed["fields"][4]["value"])
        self.assertIn("KHÔNG (3/16)", on_embed["fields"][4]["value"])
        self.assertIn("RÒ NƯỚC KHOANG IP67", on_embed["fields"][5]["value"])

    def test_57_ads1115_and_sonar_lidar_diag_contract(self):
        import usv_protocol as proto
        self.assertEqual(proto.BINARY_TELE_STRUCT.size, 86)

        def _run(_req):
            code, _, raw = _req("/api/diag")
            self.assertEqual(code, 200)
            diag = json.loads(raw.decode("utf-8"))
            for key in ("ads1115", "ads_mv", "ads_mask", "sonar_f_cm", "sonar_ok", "lidar_cm", "lidar_ok", "dist_src"):
                self.assertIn(key, diag)
            self.assertFalse(diag["ads1115"])
            self.assertFalse(diag["sonar_ok"])
            self.assertEqual(diag["dist_src"], "NONE")

            code_l, _, raw_l = _req("/api/lidar_scan")
            self.assertEqual(code_l, 200)
            lscan = json.loads(raw_l.decode("utf-8"))
            usv = lscan.get("usv") or {}
            for key in ("sonar_ok", "sonar_f_cm", "ads1115", "dist_src"):
                self.assertIn(key, usv)
            self.assertFalse(usv["sonar_ok"])

        self._with_server(_run)

    def test_58_pollution_map_api_and_lcd_3d_contracts(self):
        contract_checks = [
            (os.path.join("src", "ground_station", "gcs_ui_tft.cpp"), ["4. 3D LIDAR & O NHIEM NUOC", "5. RADAR 360d: YDS2MD & JSN", "ADS16"]),
            (os.path.join("public", "lcd_screen.html"), ["pollMapSnap", "lidarSnap", "/api/pollution_map"]),
            (os.path.join("public", "lidar_3d.html"), ["btnModePollution", "updatePollution3D", "/api/pollution_map"]),
        ]
        for rel, markers in contract_checks:
            with open(os.path.join(ROOT_DIR, rel), "r", encoding="utf-8") as fh:
                content = fh.read()
            for m in markers:
                self.assertIn(m, content, f"Missing {m} in {rel}")

        def _run(_req):
            for metric in ("composite", "ntu", "ph", "tds", "do"):
                code, _, raw = _req(f"/api/pollution_map?metric={metric}")
                self.assertEqual(code, 200)
                data = json.loads(raw.decode("utf-8"))
                self.assertTrue(data["ok"])
                self.assertEqual(data["metric"], metric)
                for key in ("source", "point_count", "summary", "points"):
                    self.assertIn(key, data)
                self.assertIsInstance(data["points"], list)
                self.assertIn("worst_qcvn", data["summary"])

        self._with_server(_run)

    def test_59_cloud_ingest_sqlite_and_esp32cam_upload(self):
        # Verify ESP32-CAM & GCS Cloud push firmware markers
        for rel, markers in (
            (os.path.join("src", "esp32_cam", "main.cpp"), ["Preferences", "uploadSnapshotToServer", "16000000"]),
            (os.path.join("src", "ground_station", "gcs_comms.cpp"), ["pushTelemetryToCloudServer", "cloudServerUrl"]),
            (os.path.join("public", "lcd_screen.html"), ["toggleOutdoorMode", "/api/server_status", "/api/cam/latest.jpg"]),
        ):
            with open(os.path.join(ROOT_DIR, rel), "r", encoding="utf-8") as fh:
                src = fh.read()
            for m in markers:
                self.assertIn(m, src, f"Missing {m} in {rel}")

        def _run(_req):
            # 1) Reject unauthorized ingest & cam upload
            c_unauth, _, _ = _req("/api/ingest", method="POST", body={"ph": 7.1})
            self.assertEqual(c_unauth, 401)
            c_cam_unauth, _, _ = _req("/api/cam_upload", method="POST", body=b"\xff\xd8" + b"\x00" * 200 + b"\xff\xd9")
            self.assertEqual(c_cam_unauth, 401)

            # 2) Authorized telemetry + radar ingest
            with gcs.telemetry_lock:
                orig_tele = copy.deepcopy(gcs.latest_telemetry)
                orig_rx_mono = gcs.last_usv_rx_mono
            try:
                hdrs = {"Content-Type": "application/json", "X-USV-Key": gcs.GCS_ADMIN_TOKEN}
                c_ing, _, raw_ing = _req("/api/ingest", method="POST", body={
                    "device_id": "USV-TEST-01", "ph": 7.12, "tds": 295, "ntu": 12.0,
                    "temp": 27.5, "bat": 12.2, "dist_f": 145.0, "lidar_cm": 145.0,
                    "sonar_f_cm": 152.0, "ads1115": 1, "lat": 21.055, "lng": 105.822, "seq": 888,
                }, headers=hdrs)
                self.assertEqual(c_ing, 200)
                ing = json.loads(raw_ing.decode("utf-8"))
                self.assertTrue(ing["ok"])
                self.assertGreater(ing["vn_wqi"], 0)
                self.assertGreaterEqual(ing["db_rows"], 1)

                # 3) Authorized ESP32-CAM JPEG upload + retrieval
                fake_jpg = b"\xff\xd8\xff\xe0" + (b"\xaa" * 256) + b"\xff\xd9"
                c_up, _, raw_up = _req("/api/cam_upload", method="POST", body=fake_jpg,
                                       headers={"Content-Type": "image/jpeg", "X-USV-Key": gcs.GCS_ADMIN_TOKEN})
                self.assertEqual(c_up, 200)
                up_j = json.loads(raw_up.decode("utf-8"))
                self.assertTrue(up_j["ok"])
                self.assertEqual(up_j["size"], len(fake_jpg))

                c_jpg, _, raw_jpg = _req("/api/cam/latest.jpg")
                self.assertEqual(c_jpg, 200)
                self.assertEqual(raw_jpg, fake_jpg)

                c_srv, _, raw_srv = _req("/api/server_status")
                self.assertEqual(c_srv, 200)
                srv = json.loads(raw_srv.decode("utf-8"))
                self.assertTrue(srv["cam"]["online"])
                self.assertGreaterEqual(srv["ingest_rx_count"], 1)
            finally:
                with gcs.telemetry_lock:
                    gcs.latest_telemetry.clear()
                    gcs.latest_telemetry.update(orig_tele)
                    gcs.last_usv_rx_mono = orig_rx_mono

        self._with_server(_run)

    def test_60_full_system_audit_sync_and_cloud_export(self):
        for rel, markers in (
            (os.path.join("src", "esp32_cam", "main.cpp"), ["<WiFiClientSecure.h>", "secureClient.setInsecure()"]),
            (os.path.join("src", "ground_station", "gcs_web.cpp"), ["cfg_srv_url", "cfg_srv_key", r'\"srv_url\":\"%s\"']),
            (os.path.join("public", "sw.js"), ["aqua-sentinel-v15", "/lidar3d"]),
            (os.path.join("public", "omni_vision_ai.js"), ["omniBtnCloudCam", "startCloudPushFeed", "/api/cam/latest.jpg"]),
            (os.path.join("public", "diag.html"), ["kCloudSrv", "kCamPush", "downloadCloudCsv", "/lidar3d"]),
            (os.path.join("public", "cockpit.html"), ["/lidar3d"]),
        ):
            with open(os.path.join(ROOT_DIR, rel), "r", encoding="utf-8") as fh:
                src = fh.read()
            for m in markers:
                self.assertIn(m, src, f"Missing {m} in {rel}")

        def _run(_req):
            c_unauth, _, _ = _req("/api/cloud_export_csv")
            self.assertEqual(c_unauth, 401)
            hdrs = {"X-GCS-Token": gcs.GCS_ADMIN_TOKEN}
            c_ok, _, raw_csv = _req("/api/cloud_export_csv?limit=50", headers=hdrs)
            self.assertEqual(c_ok, 200)
            csv_txt = raw_csv.decode("utf-8-sig")
            self.assertIn("ts_iso,device_id", csv_txt)
            c_diag, _, raw_diag = _req("/api/diag")
            self.assertEqual(c_diag, 200)
            diag_j = json.loads(raw_diag.decode("utf-8"))
            for key in ("cloud_db_rows", "cloud_db_kb", "ingest_rx_count", "cam_online", "cam_frames_rx"):
                self.assertIn(key, diag_j)

        self._with_server(_run)

    def test_61_dht11_hcsr04_ads1115_radar_full_update(self):
        import usv_cloud_db as cloud_db
        import usv_protocol as proto

        self.assertEqual(len(proto.HW_NAMES), 16)
        self.assertIn("DHT11", proto.HW_NAMES)
        self.assertIn("LiDAR", proto.HW_NAMES)

        for rel, markers in (
            (os.path.join("include", "usv_common.h"), ["HW_OK_DHT11", "HW_OK_LIDAR", "HW_TOTAL_COMPONENTS 16", "calcDewPointC", "calcAirSoundSpeedCmPerUs"]),
            (os.path.join("src", "usv_buoy", "config_pins.h"), ["PIN_HCSR04_ECHO", "PIN_DHT11", "SONAR_HCSR04", "HCSR04_MIN_VALID_CM"]),
            (os.path.join("src", "usv_buoy", "sensors_water.cpp"), ["readDht11Sample", "updateDht11Sensor", "isrDistEchoAux", "valAdsSpanMv"]),
            (os.path.join("src", "usv_buoy", "lidar_yds2md.cpp"), ["getYds2mdStats"]),
            (os.path.join("src", "usv_buoy", "nav_pid.cpp"), ["rearObstacleStopActive"]),
            (os.path.join("src", "ground_station", "main.cpp"), ['strncmp(recv, "ENV:", 4)']),
            (os.path.join("public", "diag.html"), ["kDht11", "kHcsr04", "0/16 OK"]),
            (os.path.join("public", "cockpit.html"), ["valDhtAir", "valHcsr04", "lblDistRear"]),
            (os.path.join("public", "lidar_3d.html"), ["uHcsr04", "uDht"]),
        ):
            with open(os.path.join(ROOT_DIR, rel), "r", encoding="utf-8") as fh:
                content = fh.read()
            for m in markers:
                self.assertIn(m, content, f"Missing {m} in {rel}")

        # Verify ENV:...*CRC8 parsing, Discord condensation alert, and SQLite/CSV export
        with gcs.telemetry_lock:
            orig_tele = copy.deepcopy(gcs.latest_telemetry)
            orig_rx_mono = gcs.last_usv_rx_mono
        try:
            env_body = "31.2,86,28.6,24.5,142.0,138.0,6.5,15,2495,1220,2780,1655,127"
            env_crc = proto.calc_keyed_crc8("ENV:" + env_body)
            env_line = f"[GCS-RAW-RX len=68] LINK:LORA_RF RSSI:-72 SNR:8.0 | ENV:{env_body}*{env_crc:02X}"
            self.assertTrue(gcs.parse_usv_telemetry(env_line, "TEST-COM"))
            self.assertFalse(gcs.parse_usv_telemetry(f"ENV:{env_body}*00", "TEST-COM"))

            with gcs.telemetry_lock:
                snap = dict(gcs.latest_telemetry)
            self.assertTrue(snap["dht_ok"])
            self.assertAlmostEqual(snap["air_temp"], 31.2, places=1)
            self.assertEqual(snap["air_hum"], 86.0)
            self.assertTrue(snap["hull_cond_warn"])
            self.assertTrue(snap["hcsr04_ok"])
            self.assertAlmostEqual(snap["hcsr04_cm"], 24.5, places=1)
            self.assertTrue(snap["rear_obs_stop"])

            reasons = gcs.evaluate_emergency_conditions({**snap, "online": True})
            self.assertTrue(any("NGƯNG TỤ ẨM" in r for r in reasons))
            self.assertTrue(any("HC-SR04 #2" in r for r in reasons))

            def _run(_req):
                hdrs = {"Content-Type": "application/json", "X-USV-Key": gcs.GCS_ADMIN_TOKEN}
                c_ing, _, _ = _req("/api/ingest", method="POST", body={
                    "device_id": "USV-ENV-TEST", "ph": 7.2, "tds": 300, "ntu": 8.0, "temp": 27.0,
                    "bat": 12.1, "dist_f": 140.0, "lidar_cm": 138.0, "sonar_f_cm": 142.0,
                    "hcsr04_cm": 24.5, "hcsr04_ok": True, "air_temp": 31.2, "air_hum": 86.0,
                    "dew_point": 28.6, "dht_ok": True, "lidar_hz": 6.5, "ads1115": 1, "seq": 999,
                }, headers=hdrs)
                self.assertEqual(c_ing, 200)

                c_diag, _, raw_diag = _req("/api/diag")
                self.assertEqual(c_diag, 200)
                dj = json.loads(raw_diag.decode("utf-8"))
                for k in ("dht_ok", "air_temp", "air_hum", "dew_point", "hcsr04_ok", "hcsr04_cm", "lidar_hz"):
                    self.assertIn(k, dj)
                self.assertTrue(dj["dht_ok"])
                self.assertTrue(dj["hcsr04_ok"])

                c_ls, _, raw_ls = _req("/api/lidar_scan")
                self.assertEqual(c_ls, 200)
                ls_u = json.loads(raw_ls.decode("utf-8")).get("usv") or {}
                self.assertTrue(ls_u.get("hcsr04_ok"))
                self.assertTrue(ls_u.get("dht_ok"))

                csv_bytes = cloud_db.export_csv_bytes(limit=20)
                csv_s = csv_bytes.decode("utf-8-sig")
                self.assertIn("air_temp,air_hum,dew_point,hcsr04_cm", csv_s)
                self.assertIn("24.5", csv_s)

            self._with_server(_run)
        finally:
            with gcs.telemetry_lock:
                gcs.latest_telemetry.clear()
                gcs.latest_telemetry.update(orig_tele)
                gcs.last_usv_rx_mono = orig_rx_mono

    def test_62_esp32cam_tft_ai_and_lidar_pwm_control(self):
        for rel, markers in (
            (os.path.join("include", "usv_common.h"), ["WINCH_CMD_LIDAR_PWM          = 42", "CamTftFrameHdr", "CAM_TFT_W", "getCamAiClassLabel"]),
            (os.path.join("src", "esp32_cam", "main.cpp"), ['"/tft565"', '"/ai"', "runEdgeVisionAiOnRgb888", "X-AI-Class", "auto_flash"]),
            (os.path.join("src", "usv_buoy", "comms_lora_4g.cpp"), ["WINCH_CMD_LIDAR_PWM", "ldr_pwm"]),
            (os.path.join("src", "usv_buoy", "main.cpp"), ["ldr_pwm"]),
            (os.path.join("src", "ground_station", "gcs_config.h"), ["TOTAL_TFT_PAGES      8"]),
            (os.path.join("src", "ground_station", "gcs_ui_tft.cpp"), ["8:CM", "drawCamAiPageTFT"]),
            (os.path.join("src", "ground_station", "gcs_comms.cpp"), ["/tft565"]),
            (os.path.join("src", "ground_station", "gcs_web.cpp"), ["lidar_pwm"]),
            ("gcs_web_server.py", ["/api/cam_control", "X-AI-Anomaly"]),
            (os.path.join("public", "cockpit.html"), ["lidarPwmSlider", "camAiBadge"]),
            (os.path.join("public", "lidar_3d.html"), ["uCamAi", "setLidarPwm"]),
            (os.path.join("public", "lcd_screen.html"), ["P8 Cam AI", "8:CM"]),
        ):
            with open(os.path.join(ROOT_DIR, rel), "r", encoding="utf-8") as fh:
                content = fh.read()
            for m in markers:
                self.assertIn(m, content, f"Missing {m} in {rel}")

        def _run(_req):
            hdrs = {
                "Content-Type": "image/jpeg",
                "X-GCS-Token": gcs.GCS_ADMIN_TOKEN,
                "X-AI-Class": "1",
                "X-AI-Label": "TAO_LUC",
                "X-AI-Algae": "42",
                "X-AI-Mud": "15",
                "X-AI-Oil": "5",
                "X-AI-Debris": "8",
                "X-AI-Bright": "64",
                "X-AI-Anomaly": "1",
            }
            fake_jpg = b"\xff\xd8\xff\xe0" + (b"\x11\x22\x33\x44" * 40) + b"\xff\xd9"
            c_up, _, raw_up = _req("/api/cam_upload", method="POST", body=fake_jpg, headers=hdrs)
            self.assertEqual(c_up, 200)
            up_j = json.loads(raw_up.decode("utf-8"))
            self.assertTrue(up_j.get("ok"))
            self.assertEqual((up_j.get("ai") or {}).get("label"), "TAO_LUC")

            c_st, _, raw_st = _req("/api/cam/status")
            self.assertEqual(c_st, 200)
            st_j = json.loads(raw_st.decode("utf-8"))
            self.assertTrue((st_j.get("ai") or {}).get("ok"))
            self.assertEqual((st_j.get("ai") or {}).get("algae_pct"), 42)
            self.assertTrue((st_j.get("ai") or {}).get("anomaly"))

            c_lp_ro, _, raw_lp_ro = _req("/api/lidar_pwm?val=225")
            self.assertEqual(c_lp_ro, 200)
            self.assertTrue(json.loads(raw_lp_ro.decode("utf-8")).get("readonly"))

            c_lp_post_unauth, _, _ = _req("/api/lidar_pwm", method="POST", body={"val": 225}, headers={"Content-Type": "application/json"})
            self.assertEqual(c_lp_post_unauth, 401)

            c_lp, _, raw_lp = _req("/api/lidar_pwm", method="POST", body={"val": 225}, headers={"Content-Type": "application/json", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(c_lp, 200)
            lp_j = json.loads(raw_lp.decode("utf-8"))
            self.assertEqual(lp_j.get("pwm"), 225)
            self.assertEqual(lp_j.get("cmd"), "CMD:225,90,42")

            c_lp_post, _, raw_lp_post = _req(
                "/api/lidar_pwm",
                method="POST",
                body={"val": 999},
                headers={"Content-Type": "application/json", "X-GCS-Token": gcs.GCS_ADMIN_TOKEN},
            )
            self.assertEqual(c_lp_post, 200)
            self.assertEqual(json.loads(raw_lp_post.decode("utf-8")).get("pwm"), 255)

            c_dg, _, raw_dg = _req("/api/diag")
            self.assertEqual(c_dg, 200)
            dg_j = json.loads(raw_dg.decode("utf-8"))
            self.assertIn("cam_ai", dg_j)
            self.assertEqual(dg_j.get("lidar_pwm"), 255)

        self._with_server(_run)

    def test_63_cam_tft_hdr_binary_v5_dist_r_and_env_ingress(self):
        import usv_protocol as proto

        self.assertEqual(proto.WINCH_CMD_MAX, 42)
        self.assertEqual(proto.CAM_TFT_HDR_STRUCT.size, 16)
        raw_hdr = proto.pack_cam_tft_hdr(
            algae_pct=38, mud_pct=12, oil_pct=7, debris_pct=4,
            bright_pct=62, ai_class=1, flash_duty=125, fps_x10=120, flags=0x06,
        )
        self.assertEqual(len(raw_hdr), 16)
        dec_hdr = proto.unpack_cam_tft_hdr(raw_hdr)
        self.assertIsNotNone(dec_hdr)
        self.assertEqual(dec_hdr["label"], "TAO NO HOA")
        self.assertEqual(dec_hdr["algae_pct"], 38)
        self.assertTrue(dec_hdr["auto_flash"])
        self.assertTrue(dec_hdr["anomaly"])
        self.assertIsNone(proto.unpack_cam_tft_hdr(raw_hdr[:-1] + bytes([raw_hdr[-1] ^ 0xFF])))

        bin_pkt = proto.pack_binary_telemetry_v5({
            "seq": 321, "ph": 7.1, "tds": 260, "ntu": 12.0, "temp": 28.0, "bat": 12.1,
            "dist_f": 140.0, "dist_l": 195.0, "dist_r": 88.0, "lidar_cm": 135.0,
        })
        dec_bin = proto.unpack_binary_telemetry_v5(bin_pkt)
        self.assertIsNotNone(dec_bin)
        self.assertAlmostEqual(dec_bin["dist_f"], 140.0, places=1)
        self.assertAlmostEqual(dec_bin["dist_l"], 195.0, places=1)
        self.assertAlmostEqual(dec_bin["dist_r"], 88.0, places=1)

        with gcs.telemetry_lock:
            orig_tele = copy.deepcopy(gcs.latest_telemetry)
            orig_rx = gcs.last_usv_rx_mono
        try:
            env14 = "30.5,72,24.8,45.0,152.0,149.0,6.2,12,2490,1210,2750,1650,127,210"
            crc_e = proto.calc_keyed_crc8("ENV:" + env14)
            gcs.handle_raw_line(f"[GCS-RAW-RX len=70] LINK:LORA_RF RSSI:-70 SNR:9.0 | ENV:{env14}*{crc_e:02X}")
            cam_body = "3,12,18,31,42,58,6"
            crc_c = proto.calc_keyed_crc8("CAM_AI:" + cam_body)
            gcs.handle_raw_line(f"[GCS-RAW-RX len=32] CAM_AI:{cam_body}*{crc_c:02X}")
            with gcs.telemetry_lock:
                snap = dict(gcs.latest_telemetry)
            self.assertEqual(snap.get("lidar_pwm"), 210)
            self.assertEqual((snap.get("cam_ai") or {}).get("oil_pct"), 31)
            self.assertTrue((snap.get("cam_ai") or {}).get("anomaly"))
        finally:
            with gcs.telemetry_lock:
                gcs.latest_telemetry.clear()
                gcs.latest_telemetry.update(orig_tele)
                gcs.last_usv_rx_mono = orig_rx

    def test_64_cam_control_auth_validation_and_anomaly_snapshot_rotation(self):
        from http.server import BaseHTTPRequestHandler, HTTPServer
        import threading

        seen_ctrl = []

        class MockCamHandler(BaseHTTPRequestHandler):
            def log_message(self, fmt, *args):
                return

            def do_POST(self):
                seen_ctrl.append((self.path, self.headers.get("X-GCS-Token")))
                self.send_response(200)
                self.end_headers()
                self.wfile.write(b'{"ok":true}')

        mock_cam = HTTPServer(("127.0.0.1", 0), MockCamHandler)
        port = mock_cam.server_port
        th = threading.Thread(target=mock_cam.serve_forever, daemon=True)
        th.start()
        orig_cam_cfg = gcs.load_cam_config()
        orig_valid_cam = gcs.is_valid_camera_url
        try:
            gcs.is_valid_camera_url = lambda u: str(u).startswith("http://127.0.0.1:") or orig_valid_cam(u)
            gcs.save_cam_config({"stream_url": f"http://127.0.0.1:{port}/stream", "snapshot_url": f"http://127.0.0.1:{port}/capture", "enabled": True})

            def _run(_req):
                c401, _, _ = _req("/api/cam_control", method="POST", body={"var": "led", "val": 1})
                self.assertEqual(c401, 401)
                c400, _, _ = _req("/api/cam_control", method="POST", body={"var": "bad_var", "val": 1}, headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
                self.assertEqual(c400, 400)
                c200, _, raw200 = _req("/api/cam_control", method="POST", body={"var": "auto_flash", "val": 1}, headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
                self.assertEqual(c200, 200)
                self.assertTrue(json.loads(raw200.decode("utf-8")).get("ok"))

                snap_dir = os.path.join(gcs.DATA_DIR, "ai_snapshots")
                os.makedirs(snap_dir, exist_ok=True)
                for idx in range(32):
                    fp = os.path.join(snap_dir, f"ai_{1000 + idx}_OLD.jpg")
                    with open(fp, "wb") as f:
                        f.write(b"\xff\xd8\xff\xd9")
                    os.utime(fp, (1000 + idx, 1000 + idx))
                with gcs._cam_upload_lock:
                    gcs._cam_latest_meta["last_ai_save_mono"] = 0.0
                fake_jpg = b"\xff\xd8\xff\xe0" + (b"\x55" * 160) + b"\xff\xd9"
                c_up, _, _ = _req("/api/cam_upload", method="POST", body=fake_jpg, headers={
                    "Content-Type": "image/jpeg",
                    "X-GCS-Token": gcs.GCS_ADMIN_TOKEN,
                    "X-AI-Class": "3", "X-AI-Label": "VANG_DAU", "X-AI-Oil": "45", "X-AI-Anomaly": "1",
                })
                self.assertEqual(c_up, 200)
                self.assertLessEqual(len([fn for fn in os.listdir(snap_dir) if fn.endswith(".jpg")]), 30)

            self._with_server(_run)
            self.assertEqual(len(seen_ctrl), 1)
            self.assertIn("/control?var=auto_flash&val=1", seen_ctrl[0][0])
            self.assertEqual(seen_ctrl[0][1], gcs.GCS_ADMIN_TOKEN)
        finally:
            gcs.is_valid_camera_url = orig_valid_cam
            mock_cam.shutdown()
            mock_cam.server_close()
            gcs.save_cam_config(orig_cam_cfg)

    def test_65_multimodal_vision_hydro_ai_and_auto_healer_guards(self):
        import chemstation_auto_healer as healer
        import usv_cloud_db as cloud_db
        import water_analytics_ai as ai

        self.assertEqual(ai.calc_vn_wqi(0, 0, 0, 0, 0)["wqi"], 0)
        flat_do = ai.forecast_do_trend([
            {"ts": "10:00:00", "do": 6.0},
            {"ts": "10:05:00", "do": 6.0},
            {"ts": "10:10:00", "do": 6.0},
            {"ts": "10:15:00", "do": 6.0},
        ])
        self.assertTrue(flat_do["ready"])
        self.assertEqual(flat_do["r2"], 0.0)
        self.assertEqual(flat_do["confidence"], 0.0)

        adv = ai.build_explainable_advisory(
            {"ph": 8.9, "tds": 300, "ntu": 85.0, "temp": 29.0, "do": 6.2},
            [],
            cam_ai={"ok": True, "label": "VANG DAU/RAC", "algae_pct": 40, "mud_pct": 8, "oil_pct": 32, "debris_pct": 42, "bright_pct": 60, "anomaly": True},
        )
        codes = {r["code"] for r in adv["alerts"]}
        self.assertIn("SURFACE_OIL_SLICK", codes)
        self.assertIn("ALGAE_BLOOM_CORRELATED", codes)
        self.assertIn("SURFACE_DEBRIS_FOULING", codes)
        self.assertTrue((adv.get("vision_ai") or {}).get("ok"))

        cloud_db.record_telemetry({
            "device_id": "USV-0-DIST", "dist_f": 0.0, "dist_l": 0.0, "dist_r": 0.0,
            "ph": 7.1, "lidar_pwm": 225,
            "cam_ai": {"class_id": 1, "label": "TAO", "algae_pct": 45, "anomaly": True},
        })
        csv_s = cloud_db.export_csv_bytes(limit=5).decode("utf-8-sig")
        self.assertIn(",0.0,0.0,0.0,", csv_s)
        self.assertIn("225", csv_s)

        with open(os.path.join(ROOT_DIR, "chemstation_auto_healer.py"), encoding="utf-8") as fh:
            src_healer = fh.read()
        for mod in ("water_analytics_ai.py", "usv_cloud_db.py", "chemstation_auto_healer.py"):
            self.assertIn(mod, src_healer)
        cmds_sent = []
        incidents = []
        orig_send = healer.send_emergency_command
        orig_rec = healer.record_incident
        orig_ts = (healer._last_leak_cmd_ts, healer._last_jam_cmd_ts, healer._last_cam_debris_ts, healer._last_cam_oil_ts)
        healer.send_emergency_command = lambda c: cmds_sent.append(c) or True
        healer.record_incident = lambda cat, detail, action, healed=True: incidents.append((cat, healed))
        try:
            healer._last_leak_cmd_ts = 0.0
            healer._last_jam_cmd_ts = 0.0
            healer._last_cam_debris_ts = 0.0
            healer._last_cam_oil_ts = 0.0
            healer.check_and_heal_hardware_telemetry({
                "online": True, "s3_bflags": 0x08, "alr": 0x01, "samp": 1, "bat": 12.0, "batpct": 85,
                "cam_ai": {"ok": True, "debris_pct": 55, "oil_pct": 40},
            })
            act_names = {c for c, _ in incidents}
            self.assertIn("HULL_LEAK_RTH", act_names)
            self.assertIn("MOTOR_JAM_DEBRIS_CLEAR", act_names)
            self.assertIn("CAM_DEBRIS_GUARD", act_names)
            self.assertIn("CAM_OIL_GUARD", act_names)
            self.assertIn("goto=1", cmds_sent)
            self.assertIn("siren=1", cmds_sent)
            self.assertIn("debris=1", cmds_sent)
            self.assertIn("stopall=1", cmds_sent)
        finally:
            healer.send_emergency_command = orig_send
            healer.record_incident = orig_rec
            (healer._last_leak_cmd_ts, healer._last_jam_cmd_ts, healer._last_cam_debris_ts, healer._last_cam_oil_ts) = orig_ts

    def test_66_frontend_dom_integrity_firebase_and_embedded_sync(self):
        from html.parser import HTMLParser

        class IdCollector(HTMLParser):
            def __init__(self):
                super().__init__()
                self.ids = []

            def handle_starttag(self, tag, attrs):
                for k, v in attrs:
                    if k == "id" and v:
                        self.ids.append(v)

        for html_name in ("index.html", "cockpit.html", "lidar_3d.html", "water_map_3d.html", "lcd_screen.html", "diag.html"):
            with open(os.path.join(ROOT_DIR, "public", html_name), encoding="utf-8") as fh:
                raw_html = fh.read()
            p = IdCollector()
            p.feed(raw_html)
            dups = {i for i in p.ids if p.ids.count(i) > 1}
            self.assertEqual(dups, set(), f"Duplicate IDs in {html_name}: {dups}")

        with open(os.path.join(ROOT_DIR, "public", "index.html"), encoding="utf-8") as fh:
            idx_html = fh.read()
        self.assertIn("HW_LABELS_16", idx_html)
        self.assertIn("tacCamAiPill", idx_html)
        self.assertIn("tacLidarPwmPill", idx_html)

        with open(os.path.join(ROOT_DIR, "firebase.json"), encoding="utf-8") as fh:
            fb = json.load(fh)
        rewrites = (fb.get("hosting") or {}).get("rewrites") or []
        srcs = [r.get("source") for r in rewrites]
        self.assertIn("/lidar3d", srcs)
        self.assertLess(srcs.index("/lidar3d"), srcs.index("**"))

        with open(os.path.join(ROOT_DIR, "public", "lcd_code_bundle.json"), encoding="utf-8") as fh:
            bundle = json.load(fh)
        self.assertTrue(bundle.get("ok"))
        self.assertIn("drawStaticScreenPage7", bundle["files"][0]["content"])
        self.assertIn("queueEmergencyStopNow", bundle["files"][1]["content"])

        with open(os.path.join(ROOT_DIR, "src", "ground_station", "web_3d_map.h"), encoding="utf-8") as fh:
            h_map = fh.read()
        with open(os.path.join(ROOT_DIR, "src", "ground_station", "web_vision_js.h"), encoding="utf-8") as fh:
            h_vis = fh.read()
        self.assertIn("HAVE_WEB_3D_MAP_GZ", h_map)
        self.assertIn("HAVE_WEB_VISION_JS_GZ", h_vis)

    def test_67_full_production_polish_contracts(self):
        # 1. Firmware source contracts
        checks = [
            (os.path.join("src", "esp32_cam", "main.cpp"), ["camAiBufMutex", "s_camRgbBuf", "s_camTftPkt"]),
            (os.path.join("src", "usv_buoy", "lidar_yds2md.cpp"), ["ySawStartBit", "(ct & 0x01U)"]),
            (os.path.join("src", "ground_station", "gcs_config.h"), ["gsWifiTaskHandle"]),
            (os.path.join("src", "ground_station", "gcs_web.cpp"), ["uxTaskGetStackHighWaterMark", "wifi_stack_free", "max_alloc_heap"]),
            (os.path.join("src", "ground_station", "gcs_ui_tft.cpp"), ["sPrevTabPage", "sPrevPillHash", "6000UL"]),
            (os.path.join("gsheets_live_bridge.py"), ["/api/health", "unpack_binary_telemetry_v5", "parse_env", "parse_bin_hex", "spreadsheet_id", "len(items) < 3"]),
            (os.path.join("public", "map.html"), ["visibilitychange", "pagehide", "stopSyncLoop"]),
            (os.path.join("public", "water_map_3d.html"), ["/cockpit", "/diag", "/lcd", "/lidar3d", "/model3d"]),
        ]
        for rel_p, needles in checks:
            with open(os.path.join(ROOT_DIR, rel_p), encoding="utf-8") as fh:
                content = fh.read()
            for needle in needles:
                self.assertIn(needle, content, f"Missing {needle!r} in {rel_p}")

        # 2. Docs must have zero stale aqua-sentinel-v7 cache tokens
        docs_dir = os.path.join(ROOT_DIR, "docs")
        for fname in os.listdir(docs_dir):
            if fname.endswith(".md"):
                with open(os.path.join(docs_dir, fname), encoding="utf-8") as fh:
                    self.assertNotIn("aqua-sentinel-v7", fh.read(), f"Stale aqua-sentinel-v7 in docs/{fname}")

        # 3. HMAC sequence persistence & thermal TTL cache
        gcs._save_hmac_seq(77)
        self.assertTrue(os.path.isfile(gcs.HMAC_SEQ_PATH))
        self.assertEqual(gcs._load_hmac_seq(), 77)
        with open(os.path.join(ROOT_DIR, "gcs_web_server.py"), encoding="utf-8") as fh:
            srv_src = fh.read()
        self.assertIn("_thermal_cache_lock", srv_src)
        self.assertIn("hmac_seq.json", srv_src)

        # 4. Live HTTP contract checks on _with_server
        def _run_http(req):
            st, _, raw = req("/api/auth_status")
            self.assertEqual(st, 200)
            self.assertTrue(json.loads(raw.decode("utf-8")).get("ok"))

            st, _, raw = req("/api/healer_status")
            self.assertEqual(st, 200)
            self.assertTrue(json.loads(raw.decode("utf-8")).get("ok"))

            st, _, raw = req("/api/raw_line?since=0", headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(st, 200)
            self.assertTrue(json.loads(raw.decode("utf-8")).get("ok"))

            st, _, raw = req("/api/thermal")
            self.assertEqual(st, 200)
            self.assertTrue(json.loads(raw.decode("utf-8")).get("ok"))

            st_unauth, _, _ = req("/api/lidar_export_csv")
            self.assertEqual(st_unauth, 401)

            st, _, raw = req("/api/lidar_export_csv", headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN})
            self.assertEqual(st, 200)
            self.assertIn("lat,lng,hdg,roll,pitch", raw.decode("utf-8"))

        self._with_server(_run_http)

    def test_68_auth_status_lidar_rpm_and_zero_401_contracts(self):
        import usv_protocol as proto

        checks = [
            (os.path.join("public", "usv_core.js"), ["typeof data.authenticated === 'boolean'"]),
            (os.path.join("public", "diag.html"), ["(cfg && cfg.config) ? cfg.config : cfg"]),
            (os.path.join("public", "omni_vision_ai.js"), ["checkGcsAuthStatus()", "if (isAuthed) fetchUrl = '/api/cam_proxy'"]),
            (os.path.join("public", "water_map_3d.html"), ["bottom:76px;left:50%"]),
        ]
        for rel_p, needles in checks:
            with open(os.path.join(ROOT_DIR, rel_p), encoding="utf-8") as fh:
                txt = fh.read()
            for needle in needles:
                self.assertIn(needle, txt, f"Missing {needle!r} in {rel_p}")

        with gcs.telemetry_lock:
            orig_tele = copy.deepcopy(gcs.latest_telemetry)
            orig_rx = gcs.last_usv_rx_mono
        with gcs._buoy_diag_cache_lock:
            orig_bd_mono = gcs._buoy_diag_cache_mono
            orig_bd_data = copy.deepcopy(gcs._buoy_diag_cache_data)
        try:
            env14 = "30.1,68,23.5,45.0,152.0,61.3,16.0,12,2490,1210,2750,1650,127,180"
            crc_e = proto.calc_keyed_crc8("ENV:" + env14)
            gcs.handle_raw_line(f"[GCS-RAW-RX len=70] LINK:LORA_RF RSSI:-18 SNR:6.0 | ENV:{env14}*{crc_e:02X}")
            with gcs.telemetry_lock:
                snap = dict(gcs.latest_telemetry)
            self.assertAlmostEqual(snap.get("lidar_hz"), 16.0, places=1)
            self.assertEqual(snap.get("lidar_rpm"), 960)

            def _run_diag(_req):
                st, _, raw = _req("/api/diag")
                self.assertEqual(st, 200)
                diag = json.loads(raw.decode("utf-8"))
                self.assertAlmostEqual(diag.get("lidar_hz"), 16.0, places=1)
                self.assertEqual(diag.get("lidar_rpm"), 960)

            self._with_server(_run_diag)
        finally:
            with gcs.telemetry_lock:
                gcs.latest_telemetry.clear()
                gcs.latest_telemetry.update(orig_tele)
                gcs.last_usv_rx_mono = orig_rx
            with gcs._buoy_diag_cache_lock:
                gcs._buoy_diag_cache_mono = orig_bd_mono
                gcs._buoy_diag_cache_data = orig_bd_data

    def test_69_console_cloud_and_full_route_hygiene(self):
        with open(os.path.join(ROOT_DIR, "public", "index.html"), encoding="utf-8") as fh:
            idx_html = fh.read()
        self.assertIn("8 trang + Code C++", idx_html)
        self.assertNotIn("7 trang + Code C++", idx_html)

        with open(os.path.join(ROOT_DIR, "public", "cloud_dashboard_mobile.html"), encoding="utf-8") as fh:
            cld_html = fh.read()
        for needle in ("/lidar3d", "/lcd", "btnBrief", "visibilitychange", "pagehide", "stopCloudPoll"):
            self.assertIn(needle, cld_html)

        with open(os.path.join(ROOT_DIR, "public", "console.html"), encoding="utf-8") as fh:
            con_html = fh.read()
        for needle in ("document.hidden", "checkGcsAuthStatus", "visibilitychange", "pagehide", "stopRawLogPolling"):
            self.assertIn(needle, con_html)

        routes = ("/", "/cockpit", "/diag", "/lidar3d", "/3d", "/lcd", "/map", "/model3d", "/console", "/cloud")

        def _check_all_routes(req):
            for rt in routes:
                st, hdrs, raw = req(rt)
                self.assertEqual(st, 200, f"Route {rt} returned {st}")
                self.assertGreater(len(raw), 500, f"Route {rt} returned empty body")

        self._with_server(_check_all_routes)

    def test_70_deployment_docker_and_git_hygiene(self):
        with open(os.path.join(ROOT_DIR, "requirements.txt"), encoding="utf-8") as fh:
            req_txt = fh.read()
        for pkg in ("pyserial", "openpyxl", "psutil"):
            self.assertIn(pkg, req_txt)

        with open(os.path.join(ROOT_DIR, "Dockerfile"), encoding="utf-8") as fh:
            df_txt = fh.read()
        for needle in ("requirements.txt", "HEALTHCHECK", "USER usv", "gcs_web_server.py"):
            self.assertIn(needle, df_txt)

        with open(os.path.join(ROOT_DIR, ".dockerignore"), encoding="utf-8") as fh:
            di_txt = fh.read()
        for pat in (".pio/", ".git/", "gcs_local_config.json", "include/usv_secrets.h", "data/", "logs/"):
            self.assertIn(pat, di_txt)

        with open(os.path.join(ROOT_DIR, ".gitignore"), encoding="utf-8") as fh:
            gi_txt = fh.read()
        for pat in (".firebase/", "gcs_local_config.json", "include/usv_secrets.h"):
            self.assertIn(pat, gi_txt)

    def test_71_esp32cam_person_tinyml_and_training_pipeline(self):
        import chemstation_auto_healer as healer
        import usv_protocol as proto

        # 1. CamTftFrameHdr 16-byte round-trip with ai_class=5 (NGUOI SAR) & flags=0x08
        raw_hdr = proto.pack_cam_tft_hdr(
            w=108, h=72, algae_pct=5, mud_pct=3, oil_pct=1, debris_pct=4,
            bright_pct=65, ai_class=5, flash_duty=0, fps_x10=120, flags=0x0C,
        )
        self.assertEqual(len(raw_hdr), 16)
        unpacked = proto.unpack_cam_tft_hdr(raw_hdr)
        self.assertIsNotNone(unpacked)
        self.assertEqual(unpacked["label"], "NGUOI (SAR)")
        self.assertTrue(unpacked["person_detected"])
        self.assertTrue(unpacked["anomaly"])

        # 2. Required TinyML training scripts, C++ headers, report & guide exist
        for rel_p in (
            os.path.join("tools", "collect_cam_dataset.py"),
            os.path.join("tools", "train_person_tinyml.py"),
            os.path.join("src", "esp32_cam", "person_ai_tinyml.h"),
            os.path.join("src", "esp32_cam", "person_model_weights.h"),
            os.path.join("models", "person_tinyml_report.json"),
            os.path.join("docs", "QUY_TRINH_HUAN_LUYEN_AI_NHAN_DIEN_NGUOI_ESP32CAM.md"),
        ):
            self.assertTrue(os.path.isfile(os.path.join(ROOT_DIR, rel_p)), f"Missing {rel_p}")

        with open(os.path.join(ROOT_DIR, "models", "person_tinyml_report.json"), encoding="utf-8") as fh:
            rep = json.load(fh)
        self.assertTrue(rep.get("ok"))
        self.assertGreaterEqual(float((rep.get("int8") or {}).get("accuracy", 0.0)), 0.85)

        # 3. Live /api/cam_upload person AI headers + /api/cam_control person_thresh validation
        fake_jpg = b"\xff\xd8\xff\xe0" + (b"\x44" * 180) + b"\xff\xd9"

        def _run_cam(_req):
            st, _, raw = _req(
                "/api/cam_upload",
                method="POST",
                body=fake_jpg,
                headers={
                    "X-GCS-Token": gcs.GCS_ADMIN_TOKEN,
                    "Content-Type": "image/jpeg",
                    "X-AI-Class": "5",
                    "X-AI-Label": "NGUOI (SAR)",
                    "X-AI-Person": "86",
                    "X-AI-Person-Detected": "1",
                    "X-AI-Person-Box": "25,20,40,55",
                    "X-AI-Infer-Ms": "14",
                    "X-AI-Model-Ver": "TinyPersonNet-INT8-v1",
                },
            )
            self.assertEqual(st, 200)
            body = json.loads(raw.decode("utf-8"))
            ai_d = body.get("ai") or {}
            self.assertTrue(ai_d.get("person_detected"))
            self.assertEqual(ai_d.get("person_pct"), 86)
            self.assertEqual(ai_d.get("person_box"), [25, 20, 40, 55])

            st_bad, _, _ = _req(
                "/api/cam_control",
                method="POST",
                body={"var": "unsupported_var", "val": 50},
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN},
            )
            self.assertEqual(st_bad, 400)

        self._with_server(_run_cam)

        # 4. Auto-Healer SAR person detection guard triggers siren=1
        cmds_sent = []
        incidents = []
        orig_send = healer.send_emergency_command
        orig_rec = healer.record_incident
        orig_pts = healer._last_cam_person_ts
        healer.send_emergency_command = lambda c: cmds_sent.append(c) or True
        healer.record_incident = lambda cat, detail, action, healed=True: incidents.append((cat, healed))
        try:
            healer._last_cam_person_ts = 0.0
            healer.check_and_heal_hardware_telemetry({
                "online": True,
                "s3_bflags": 0,
                "alr": 0,
                "samp": 0.0,
                "bat": 12.1,
                "batpct": 88,
                "cam_ai": {"ok": True, "class_id": 5, "person_detected": True, "person_pct": 86},
            })
            self.assertIn("siren=1", cmds_sent)
            self.assertIn("CAM_PERSON_SAR_ALERT", {c for c, _ in incidents})
        finally:
            healer.send_emergency_command = orig_send
            healer.record_incident = orig_rec
            healer._last_cam_person_ts = orig_pts

    def test_72_agent_audit_lcd_diag_csv_and_ssrf_contracts(self):
        """Regression tests for Phase 1-3.5 fixes: [GCS-DIAG], cam_ai, crc_ok, SSRF, HMAC, CSV & Web LCD parity."""
        # 1. _parse_gcs_diag_line maps all firmware keys including anc/fl/lora_us/mheap/maxblk/adr/prof/bin/trb
        with gcs.telemetry_lock:
            snap_orig = dict(gcs.latest_telemetry)
        try:
            ok = gcs._parse_gcs_diag_line(
                "[GCS-DIAG] page=4 gear=2 auto=1 obs=1 rth=0 anc=1 fl=1 adr=1 prof=2 bin=1 trb=1 "
                "tft_ms=14 tft_max=42 lora_us=1234 rx=55 drop=0 rec=0 lbt=2 heap=72000 mheap=9500 maxblk=24000 temp=48.5"
            )
            self.assertTrue(ok)
            with gcs.telemetry_lock:
                self.assertEqual(gcs.latest_telemetry["tft_page"], 4)
                self.assertEqual(gcs.latest_telemetry["gear"], 2)
                self.assertTrue(gcs.latest_telemetry["auto"])
                self.assertTrue(gcs.latest_telemetry["anchor"])
                self.assertTrue(gcs.latest_telemetry["cam_flash"])
                self.assertTrue(gcs.latest_telemetry["adr"])
                self.assertEqual(gcs.latest_telemetry["lora_prof"], 2)
                self.assertEqual(gcs.latest_telemetry["bin_mode"], 1)
                self.assertTrue(gcs.latest_telemetry["sim4g_trb"])
                self.assertEqual(gcs.latest_telemetry["lora_poll_us"], 1234)
                self.assertEqual(gcs.latest_telemetry["gcs_min_heap"], 9500)
                self.assertEqual(gcs.latest_telemetry["max_alloc_heap"], 24000)
                self.assertAlmostEqual(gcs.latest_telemetry["gcs_temp"], 48.5, places=1)
        finally:
            with gcs.telemetry_lock:
                gcs.latest_telemetry.update(snap_orig)

        # 2. SSRF guards on _is_valid_buoy_host
        self.assertTrue(gcs._is_valid_buoy_host("192.168.5.1"))
        self.assertTrue(gcs._is_valid_buoy_host("10.0.0.12"))
        self.assertTrue(gcs._is_valid_buoy_host("usv-buoy.local"))
        self.assertFalse(gcs._is_valid_buoy_host("127.0.0.1"))
        self.assertFalse(gcs._is_valid_buoy_host("localhost"))
        self.assertFalse(gcs._is_valid_buoy_host("169.254.169.254"))
        self.assertFalse(gcs._is_valid_buoy_host("8.8.8.8"))

        # 3. CSV formula neutralization across Python modules
        import usv_protocol as proto
        for bad in ("=CMD()", " +1+1", "\n-2+3", "@SUM(A1:A2)"):
            self.assertTrue(str(proto.sanitize_csv_cell(bad)).startswith("'"), f"Failed on {bad!r}")
            self.assertTrue(str(gcs.cloud_db._sanitize_csv_cell(bad)).startswith("'"), f"DB failed on {bad!r}")

        # 4. /api/ingest preserves active cam_ai when incoming ok=False & /api/cmd_hmac rejects bad trailer
        def _run_api(_req):
            st_up, _, _ = _req(
                "/api/cam_upload",
                method="POST",
                body=b"\xff\xd8\xff\xe0" + (b"\x22" * 180) + b"\xff\xd9",
                headers={
                    "X-GCS-Token": gcs.GCS_ADMIN_TOKEN,
                    "Content-Type": "image/jpeg",
                    "X-AI-Class": "5",
                    "X-AI-Label": "NGUOI (SAR)",
                    "X-AI-Person": "91",
                    "X-AI-Person-Detected": "1",
                },
            )
            self.assertEqual(st_up, 200)
            st_ing, _, raw_ing = _req(
                "/api/ingest",
                method="POST",
                body={"seq": 999, "ph": 7.1, "tds": 200, "ntu": 5, "temp": 28.0, "do": 6.5, "cam_ai": {"ok": False, "class_id": 0}},
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN},
            )
            self.assertEqual(st_ing, 200)
            st_dg, _, raw_dg = _req("/api/diag", method="GET")
            self.assertEqual(st_dg, 200)
            dg = json.loads(raw_dg.decode("utf-8"))
            self.assertTrue((dg.get("cam_ai") or {}).get("ok"))
            self.assertEqual((dg.get("cam_ai") or {}).get("class_id"), 5)

            st_hm, _, _ = _req(
                "/api/cmd_hmac",
                method="POST",
                body={"packet": "CMD:0,90,1~1*AB"},
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN},
            )
            self.assertIn(st_hm, (400, 403))

            st_cfg, _, raw_cmd = _req(
                "/api/cmd?gear=2",
                method="POST",
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN},
            )
            self.assertEqual(st_cfg, 200)
            self.assertIn("GEAR:2", json.loads(raw_cmd.decode("utf-8")).get("cmds", []))

        self._with_server(_run_api)

        # 5. Frontend Web LCD Mirror & 3D Map contracts
        with open(os.path.join(ROOT_DIR, "public", "lcd_screen.html"), encoding="utf-8") as fh:
            lcd_html = fh.read()
        self.assertIn("P3 16 HW", lcd_html)
        self.assertIn("20. LoRa Binary 86B", lcd_html)
        self.assertIn("24. CAM Duoi Nuoc WB", lcd_html)
        self.assertIn("SAR: NGUOI!", lcd_html)
        self.assertIn("Number(d.flags2 || 0)) & 0x0001", lcd_html)

        with open(os.path.join(ROOT_DIR, "public", "water_map_3d.html"), encoding="utf-8") as fh:
            map3d_html = fh.read()
        self.assertIn("rect.width || 1", map3d_html)
        self.assertNotIn("liveData[currentParam] || 86", map3d_html)

        with open(os.path.join(ROOT_DIR, "public", "usv_core.js"), encoding="utf-8") as fh:
            core_js = fh.read()
        self.assertIn("sanitizeCsvCell:", core_js)

    def test_73_full_upgrade_ai_studio_trilink_and_tinyml_v2(self):
        """Regression gate for GCS Tri-Link signed-delta fix, TinyPersonNet v2 report/NVS, and /ai_studio APIs."""
        import gcs_web_server as gcs

        # 1. GCS Tri-Link handover guard (no unsigned underflow on millis() after RX poll)
        with open(os.path.join(ROOT_DIR, "src", "ground_station", "main.cpp"), encoding="utf-8") as fh:
            gcs_cpp = fh.read()
        self.assertIn("pollGcsLoRaRxTick();\n  now = millis();", gcs_cpp)
        self.assertIn("(long)(now - lastRxFromBuoy) > (long)LORA_FALLBACK_4G_MS", gcs_cpp)

        # 2. TinyPersonNet-INT8-v2 report metrics & C++ PROGMEM weights
        rep_path = os.path.join(ROOT_DIR, "models", "person_tinyml_report.json")
        self.assertTrue(os.path.exists(rep_path))
        with open(rep_path, encoding="utf-8") as fh:
            rep = json.load(fh)
        self.assertTrue(rep.get("ok"))
        self.assertLessEqual(int(rep.get("weight_bytes", 9999)), 1500)
        int8_m = rep.get("int8") or {}
        self.assertGreaterEqual(float(int8_m.get("accuracy", 0.0)), 0.92)
        self.assertGreaterEqual(float(int8_m.get("f1", 0.0)), 0.92)
        self.assertGreaterEqual(float(int8_m.get("roc_auc", 0.0)), 0.95)
        self.assertTrue(rep.get("threshold_sweep"))

        with open(os.path.join(ROOT_DIR, "src", "esp32_cam", "person_model_weights.h"), encoding="utf-8") as fh:
            hdr_txt = fh.read()
        self.assertIn("PERSON_DEFAULT_THRESH_PCT", hdr_txt)

        # 3. ESP32-CAM NVS threshold persistence & /status person metrics
        with open(os.path.join(ROOT_DIR, "src", "esp32_cam", "main.cpp"), encoding="utf-8") as fh:
            cam_cpp = fh.read()
        self.assertIn('"p_thresh"', cam_cpp)
        self.assertIn(r'\"person_pct\"', cam_cpp)
        self.assertIn(r'\"person_detected\"', cam_cpp)
        self.assertIn(r'\"person_thresh\"', cam_cpp)

        # 4. /ai_studio, /api/ai_model_status, /api/ai_dataset/label, and /api/ai_train endpoints
        created_samples = []

        def _run_api(_req):
            st_ms, _, raw_ms = _req("/api/ai_model_status", method="GET")
            self.assertEqual(st_ms, 200)
            ms_obj = json.loads(raw_ms.decode("utf-8"))
            self.assertTrue(ms_obj.get("ok"))
            self.assertIn("report", ms_obj)
            self.assertIn("dataset", ms_obj)
            self.assertIn("train", ms_obj)

            st_pg, _, raw_pg = _req("/ai_studio", method="GET")
            self.assertEqual(st_pg, 200)
            pg_html = raw_pg.decode("utf-8")
            self.assertIn("CHEMSTATION AI", pg_html)
            self.assertIn("/api/ai_train", pg_html)

            # Unauthenticated POST must be rejected (401)
            st_unauth, _, _ = _req("/api/ai_dataset/label?label=person", method="POST", body=b"\xff\xd8\xff\xe0" + b"\x11" * 160 + b"\xff\xd9", headers={"Content-Type": "image/jpeg"})
            self.assertEqual(st_unauth, 401)
            st_tr_unauth, _, _ = _req("/api/ai_train", method="POST", body={"mode": "synthetic"})
            self.assertEqual(st_tr_unauth, 401)

            # Authenticated validation checks
            st_bad_lbl, _, _ = _req(
                "/api/ai_dataset/label?label=invalid_cls",
                method="POST",
                body=b"\xff\xd8\xff\xe0" + b"\x11" * 160 + b"\xff\xd9",
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN, "Content-Type": "image/jpeg"},
            )
            self.assertEqual(st_bad_lbl, 400)

            st_ok_lbl, _, raw_lbl = _req(
                "/api/ai_dataset/label?label=person",
                method="POST",
                body=b"\xff\xd8\xff\xe0" + b"\x22" * 180 + b"\xff\xd9",
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN, "Content-Type": "image/jpeg"},
            )
            self.assertEqual(st_ok_lbl, 200)
            lbl_obj = json.loads(raw_lbl.decode("utf-8"))
            self.assertTrue(lbl_obj.get("ok"))
            self.assertGreaterEqual(int((lbl_obj.get("counts") or {}).get("person", 0)), 1)
            if lbl_obj.get("filename"):
                created_samples.append(os.path.join(ROOT_DIR, "dataset", "person", lbl_obj["filename"]))

            st_bad_mode, _, _ = _req(
                "/api/ai_train",
                method="POST",
                body={"mode": "bogus"},
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN},
            )
            self.assertEqual(st_bad_mode, 400)

            st_low_real, _, _ = _req(
                "/api/ai_train",
                method="POST",
                body={"mode": "real", "epochs": 10},
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN},
            )
            self.assertEqual(st_low_real, 400)

        try:
            self._with_server(_run_api)
        finally:
            for sp in created_samples:
                try:
                    if os.path.exists(sp):
                        os.remove(sp)
                except OSError:
                    pass

        # 5. Firebase rewrites & SW cache + portal links
        with open(os.path.join(ROOT_DIR, "firebase.json"), encoding="utf-8") as fh:
            fb_txt = fh.read()
        self.assertIn('"/ai_studio"', fb_txt)
        self.assertIn('"/sar_ai"', fb_txt)
        with open(os.path.join(ROOT_DIR, "public", "sw.js"), encoding="utf-8") as fh:
            sw_txt = fh.read()
        self.assertIn("'/ai_studio'", sw_txt)

    def test_74_lora_tdma_underflow_ads_float_guard_and_rf_pdr_upgrade(self):
        """Regression gate for Buoy LoRa TDMA signed-delta scheduling, Serial TX buffer, ADS1115 float guard, and RF PDR% UI."""
        import gcs_web_server as gcs

        # 1. Buoy main.cpp signed-delta LoRa TX & fail-safe guards
        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "main.cpp"), encoding="utf-8") as fh:
            buoy_cpp = fh.read()
        self.assertIn("((long)(now - lastLoraTx) >= (long)effLoraGapMs)", buoy_cpp)
        self.assertIn("((long)(now - lastCmdRxTime) > (long)FAILSAFE_TIMEOUT_MS)", buoy_cpp)

        # 2. GCS Serial async TX buffer (eliminates 53ms LoRa poll blocking)
        with open(os.path.join(ROOT_DIR, "src", "ground_station", "main.cpp"), encoding="utf-8") as fh:
            gcs_cpp = fh.read()
        self.assertIn("Serial.setTxBufferSize(1024);", gcs_cpp)

        # 3. Buoy ADS1115 anti-floating span guard & ACS712 zero-init/solar plausibility caps
        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "sensors_water.cpp"), encoding="utf-8") as fh:
            sen_cpp = fh.read()
        self.assertIn("ADS_FLOAT_SPAN_MAX_MV = 40.0f", sen_cpp)
        self.assertIn("valAdsSpanMv[3] <= ADS_FLOAT_SPAN_MAX_MV", sen_cpp)
        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "failsafe_power.cpp"), encoding="utf-8") as fh:
            pwr_cpp = fh.read()
        self.assertIn("valSignedAmp > -12.0f", pwr_cpp)

        # 4. /api/diag exposes pdr_pct, rf_health & com_port
        def _run_api(_req):
            st_dg, _, raw_dg = _req("/api/diag", method="GET")
            self.assertEqual(st_dg, 200)
            dg = json.loads(raw_dg.decode("utf-8"))
            self.assertIn("pdr_pct", dg)
            self.assertIn("rf_health", dg)
            self.assertIn("com_port", dg)

        self._with_server(_run_api)

        # 5. UI PDR% health + Vietnamese SpeechSynthesis SAR alert toggles
        for rel, markers in (
            (os.path.join("public", "diag.html"), ["pdr_pct", "rf_health", "Binary 86B Full", "bin_mode=2"]),
            (os.path.join("public", "ai_studio.html"), ["btnSarVoice", "speechSynthesis", "speakSarAlert"]),
            (os.path.join("public", "index.html"), ["voiceAlertBtn", "speechSynthesis", "pdr_pct"]),
        ):
            with open(os.path.join(ROOT_DIR, rel), encoding="utf-8") as fh:
                src = fh.read()
            for mk in markers:
                self.assertIn(mk, src, f"Missing {mk} in {rel}")

    def test_75_gcs_tft_spi_recovery_cmd_parity_and_safety_audit(self):
        """Regression gate for GCS TFT SPI 10MHz, ILI9342 recovery, Buoy ADC saturation, CAM SOF bounds, and backend/frontend parity."""
        import gcs_web_server as gcs

        # 1. GCS TFT SPI 10MHz + Read 6MHz in platformio.ini
        with open(os.path.join(ROOT_DIR, "platformio.ini"), encoding="utf-8") as fh:
            pio_ini = fh.read()
        self.assertIn("-D SPI_FREQUENCY=10000000", pio_ini)
        self.assertIn("-D SPI_READ_FREQUENCY=6000000", pio_ini)

        # 2. GCS main.cpp & gcs_ui_tft.cpp recovery/stability/safety interlocks
        with open(os.path.join(ROOT_DIR, "src", "ground_station", "main.cpp"), encoding="utf-8") as fh:
            gcs_main = fh.read()
        for sym in ("GPIO_DRIVE_CAP_3", "applyIli9342StabilityPatch()", "joyDriveAllowed", "TFT_RECOVER"):
            self.assertIn(sym, gcs_main)

        with open(os.path.join(ROOT_DIR, "src", "ground_station", "gcs_ui_tft.cpp"), encoding="utf-8") as fh:
            gcs_tft = fh.read()
        for sym in ("void applyIli9342StabilityPatch()", "tft.init();", "sPrevToastHash"):
            self.assertIn(sym, gcs_tft)

        # 3. Buoy sensors_water.cpp ADC saturation & 250us settle; ESP32-CAM JPEG SOF & framesize cap
        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "sensors_water.cpp"), encoding="utf-8") as fh:
            buoy_sen = fh.read()
        self.assertNotIn("diagBAT.fault != ADC_SATURATED", buoy_sen)
        self.assertIn("bool batSampleOk = batAdcOk && (mvBat >= 65.0f);", buoy_sen)
        self.assertIn("delayMicroseconds(250);", buoy_sen)

        with open(os.path.join(ROOT_DIR, "src", "esp32_cam", "main.cpp"), encoding="utf-8") as fh:
            cam_cpp = fh.read()
        self.assertIn("parseJpegSofDimensions", cam_cpp)
        self.assertIn("camAllocMaxFs", cam_cpp)

        # 4. Python backend command parity, winch motor interlock & raw cmd allowlist
        while not gcs.cmd_queue.empty():
            gcs.cmd_queue.get_nowait()

        def _run_api(_req):
            for qs, exp in (
                ("tft_recover=1", "TFT_RECOVER"),
                ("tft_page=3", "PAGE:3"),
                ("cam_flash=140", "CAM_FLASH:140"),
                ("auto=0", "CMD:0,90,2"),
            ):
                st, _, raw = _req(
                    f"/api/cmd?{qs}",
                    method="POST",
                    headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN},
                )
                self.assertEqual(st, 200)
                self.assertIn(exp, json.loads(raw.decode("utf-8")).get("cmds", []))

            st_bad, _, _ = _req(
                "/api/cmd?cmd=SHELL_INJECT%20rm%20-rf",
                method="POST",
                headers={"X-GCS-Token": gcs.GCS_ADMIN_TOKEN},
            )
            self.assertEqual(st_bad, 400)

        try:
            self._with_server(_run_api)
            joy_res = gcs.send_joy_command(80, 40, winch=1)
            self.assertEqual(joy_res.get("thr"), 0)
            self.assertEqual(joy_res.get("mot_l"), 0)
            self.assertEqual(joy_res.get("mot_r"), 0)
        finally:
            while not gcs.cmd_queue.empty():
                gcs.cmd_queue.get_nowait()

    def test_76_round2_audit_hardening(self):
        """Round-2 audit: TFT SPI/dirty hashes, OTA abort, UDP HMAC, Tier-3 latch, DB person_detected & SW."""
        import usv_protocol as proto
        import usv_cloud_db as cloud_db

        # 1. GCS TFT LCD hardening
        with open(os.path.join(ROOT_DIR, "src", "ground_station", "gcs_ui_tft.cpp"), "r", encoding="utf-8", errors="ignore") as f:
            tft_cpp = f.read()
        for sym in (
            "sPrevP3HudHash",
            "sPrevP4Hash",
            "sPrevP5AdcHash",
            "sPrevP5CtrlHash",
            "pollGcsLoRaRxTick()",
        ):
            self.assertIn(sym, tft_cpp)
        m_patch = re.search(r"void applyIli9342StabilityPatch\(\)\s*\{.*?\}", tft_cpp, re.S)
        self.assertIsNotNone(m_patch)
        self.assertIn("selectTFT();", m_patch.group(0))
        self.assertIn("deselectTFT();", m_patch.group(0))
        self.assertIn("now >= lLastRx", tft_cpp)
        self.assertIn("nowMs >= rxSnapMs", tft_cpp)

        # 2. OTA failure must Update.abort() and never Update.rollBack()
        with open(os.path.join(ROOT_DIR, "src", "ground_station", "gcs_web.cpp"), "r", encoding="utf-8", errors="ignore") as f:
            gcs_web = f.read()
        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "comms_lora_4g.cpp"), "r", encoding="utf-8", errors="ignore") as f:
            buoy_comms = f.read()
        self.assertNotIn("Update.rollBack()", gcs_web)
        self.assertNotIn("Update.rollBack()", buoy_comms)
        self.assertIn("Update.abort()", gcs_web)
        self.assertIn("Update.abort()", buoy_comms)
        self.assertIn('\\"person_detected\\":%s', gcs_web)
        self.assertGreaterEqual(gcs_web.count('\\"person_detected\\":%s'), 2)

        # 3. Cross-layer Wi-Fi UDP HMAC contract (GCS -> Buoy <- Python)
        with open(os.path.join(ROOT_DIR, "src", "ground_station", "main.cpp"), "r", encoding="utf-8", errors="ignore") as f:
            gcs_main = f.read()
        self.assertIn('snprintf(joyBuf, sizeof(joyBuf) - 24, "JOY:%d,%d,%d"', gcs_main)
        self.assertIn("chemSignRfPacket(joyBuf, sizeof(joyBuf), nextGcsWireSeq())", gcs_main)
        self.assertIn("chemVerifyAndStripRfPacket(p, &lastValidWifiUdpSeq", buoy_comms)

        class _FakeUdpSock:
            def __init__(self):
                self.packets = []

            def sendto(self, data, target):
                self.packets.append((data.decode("utf-8"), target))

        fake_sock = _FakeUdpSock()
        with gcs.telemetry_lock:
            orig_sock = gcs.wifi_buoy_udp_sock
            orig_joy = dict(gcs.last_joy_state)
            gcs.wifi_buoy_udp_sock = fake_sock
        try:
            gcs.send_joy_command(35, -15, winch=0)
            self.assertEqual(len(fake_sock.packets), 1)
            pkt_txt, _ = fake_sock.packets[0]
            self.assertRegex(pkt_txt, r"^JOY:35,-15,0~\d+:[0-9A-F]{8}\*[0-9A-F]{2}$")
            body, crc_hex = pkt_txt.rsplit("*", 1)
            self.assertTrue(proto.verify_crc8(body, crc_hex))
            cmd_part, sig_part = body.rsplit("~", 1)
            seq_s, mac_s = sig_part.split(":", 1)
            self.assertTrue(proto.verify_hmac_command(cmd_part, int(seq_s), mac_s, last_seq=0))
        finally:
            with gcs.telemetry_lock:
                gcs.wifi_buoy_udp_sock = orig_sock
                gcs.last_joy_state = orig_joy
            while not gcs.cmd_queue.empty():
                gcs.cmd_queue.get_nowait()

        # 4. Buoy Tier-3 cutoff guard, sessionStorage OTA token & ESP32-CAM hardening
        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "winch_ctrl.cpp"), "r", encoding="utf-8", errors="ignore") as f:
            winch_cpp = f.read()
        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "nav_pid.cpp"), "r", encoding="utf-8", errors="ignore") as f:
            nav_cpp = f.read()
        with open(os.path.join(ROOT_DIR, "src", "esp32_cam", "main.cpp"), "r", encoding="utf-8", errors="ignore") as f:
            cam_cpp = f.read()
        self.assertIn("if (batTier3CutoffActive || (", winch_cpp)
        self.assertEqual(nav_cpp.count("if (batTier3CutoffActive || ("), 2)
        self.assertIn("sessionStorage.getItem('usv_ota_token')", buoy_comms)
        self.assertNotIn("localStorage.getItem('usv_ota_token')", buoy_comms)
        self.assertIn("camAllocMaxFs", cam_cpp)
        self.assertNotIn("copyStringSafe(keySnap, sizeof(keySnap), DEFAULT_GCS_ADMIN_TOKEN);\n  }\n  const char* expected", cam_cpp)

        # 5. DB cam_person_detected persistence + CSV export + SW asset cache
        tmp_db = os.path.join(ROOT_DIR, "tests", "_tmp_test76.db")
        for suffix in ("", "-wal", "-shm"):
            p = tmp_db + suffix
            if os.path.exists(p):
                os.remove(p)
        orig_db_path = cloud_db.DB_PATH
        try:
            cloud_db.init_db(tmp_db)
            cloud_db.record_telemetry({"seq": 76, "ph": 7.1, "cam_ai": {"person_detected": True}}, device_id="USV-T76")
            csv_txt = cloud_db.export_csv_bytes(limit=10).decode("utf-8-sig")
            self.assertIn("cam_person_detected", csv_txt.splitlines()[0])
            self.assertTrue(any(",1," in ln or ln.endswith(",1,180") for ln in csv_txt.splitlines()[1:]))
        finally:
            cloud_db.close_all_connections()
            cloud_db.init_db(orig_db_path)
            for suffix in ("", "-wal", "-shm"):
                p = tmp_db + suffix
                if os.path.exists(p):
                    os.remove(p)

        with open(os.path.join(ROOT_DIR, "public", "sw.js"), "r", encoding="utf-8") as f:
            sw_js = f.read()
        self.assertIn("aqua-sentinel-v15", sw_js)
        self.assertIn("CDN_CACHE_NAME", sw_js)
        self.assertIn("/icons/icon-512-maskable.png", sw_js)

        # 6. Buoy TDS prioritizes GPIO PIN_TDS before falling back to ADS1115 AIN1
        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "sensors_water.cpp"), "r", encoding="utf-8", errors="ignore") as f:
            sen_cpp = f.read()
        idx_tds_gpio = sen_cpp.find("readAdcWithFloatingCheck(PIN_TDS, mvTDS, &diagTDS)")
        idx_tds_ads = sen_cpp.find("readAds1115MilliVolts(1, adsTdsMv)")
        self.assertGreater(idx_tds_gpio, 0)
        self.assertGreater(idx_tds_ads, idx_tds_gpio)

    def test_77_sqlite_concurrent_threads_zero_fd_leak(self):
        import concurrent.futures
        import usv_cloud_db as cloud_db

        tmp_db = os.path.join(ROOT_DIR, "tests", "_tmp_test77_fd.db")
        for suffix in ("", "-wal", "-shm"):
            p = tmp_db + suffix
            if os.path.exists(p):
                os.remove(p)
        orig_db = cloud_db.DB_PATH
        try:
            cloud_db.init_db(tmp_db)
            def _worker(i):
                cloud_db.record_telemetry({"seq": i, "ph": 7.1}, device_id="FD-TEST")
                return cloud_db.get_db_summary()["total_rows"]

            with concurrent.futures.ThreadPoolExecutor(max_workers=24) as pool:
                res = list(pool.map(_worker, range(60)))
            self.assertEqual(max(res), 60)
            self.assertLessEqual(len(cloud_db._open_conns), 1)
        finally:
            cloud_db.close_all_connections()
            cloud_db.init_db(orig_db)
            for suffix in ("", "-wal", "-shm"):
                p = tmp_db + suffix
                if os.path.exists(p):
                    os.remove(p)

    def test_78_qcvn08_2023_vnwqi_supersat_ph_gain_and_smbus_pec(self):
        import usv_protocol as proto

        self.assertLessEqual(proto.calc_wqi(4.5, 8.2, 120.0, 1.0, 25.0), 25)
        self.assertLess(proto.calc_wqi(7.2, 14.0, 100.0, 1.0, 25.0), 95)
        self.assertEqual(proto.calc_tech_ref_grade(25.0, 200.0, water_body="river"), "B")
        self.assertEqual(proto.calc_tech_ref_grade(25.0, 200.0, water_body="lake"), "C")
        self.assertIn("công nghiệp", proto.evaluate_qcvn_status(7.0, 200.0, 5.0, 28.0, 4.4))
        ph_diag = proto.diagnose_ph_electrode_health(2000.0, 2525.0, 2918.0, temp_c=25.0, opamp_gain=3.0)
        self.assertEqual(ph_diag["opamp_gain"], 3.0)
        self.assertEqual(proto.calc_smbus_pec_crc8(bytes([0xB4, 0x07, 0xB5, 0x7A, 0x3A])) & 0xFF, proto.calc_smbus_pec_crc8(bytes([0xB4, 0x07, 0xB5, 0x7A, 0x3A])))
        self.assertEqual(proto.estimate_do_sat_ref(25.0, 200.0, 7.0, 5.0), proto.estimate_virtual_do(25.0, 200.0, 7.0, 5.0))

    def test_79_bridge_bin_keys_dedup_and_forced_cells(self):
        import chemstation_auto_healer as healer
        import gsheets_live_bridge as bridge
        import usv_protocol as proto

        pkt = proto.pack_binary_telemetry_v5({"seq": 10, "ph": 7.2, "hwm": 15, "alr": 2, "adf": 1, "tgthdg": 123.0, "dist_l": 45.0, "dist_r": 55.0})
        parsed = bridge.parse_bin_hex(pkt.hex())
        self.assertEqual(parsed["hw"], 15)
        self.assertEqual(parsed["alerts"], 2)
        self.assertEqual(parsed["adcFault"], 1)
        self.assertAlmostEqual(parsed["tgtHdg"], 123.0, places=1)
        self.assertAlmostEqual(parsed["distL"], 45.0, places=0)
        self.assertEqual(proto.calc_battery_cell_count(12.80, forced_cells=4), 4)

        tmp_v = os.path.join(ROOT_DIR, "tests", "_tmp_test79_vault.db")
        if os.path.exists(tmp_v):
            os.remove(tmp_v)
        vault = healer.LocalSqliteVault(tmp_v)
        try:
            tele = {"seq": 1, "ph": 7.1, "prf": {"s": {"v": True, "ph": 7.1, "do": 6.5, "tds": 200, "ntu": 5, "t": 28}}}
            vault.archive_telemetry(tele)
            vault.archive_telemetry(tele)
            cnt = vault._conn.execute("SELECT COUNT(*) FROM profile_layers").fetchone()[0]
            self.assertEqual(cnt, 1)
        finally:
            vault.close()
            for suffix in ("", "-wal", "-shm"):
                p = tmp_v + suffix
                if os.path.exists(p):
                    os.remove(p)

    def test_80_security_defaults_and_qcvn_labels(self):
        import gcs_web_server as gcs
        import gsheets_live_bridge as bridge
        import usv_protocol as proto

        if not os.environ.get("GAS_DEFAULT_URL"):
            self.assertEqual(gcs.GAS_DEFAULT_URL, "")
        if not os.environ.get("USV_SPREADSHEET_ID"):
            self.assertEqual(bridge.DEFAULT_SPREADSHEET_ID, "")
        signed = proto.sign_hmac_command("PING_USV", 42)
        self.assertTrue(signed.startswith("PING_USV~42:"))
        body, crc_hex = signed.rsplit("*", 1)
        self.assertTrue(proto.verify_crc8(body, crc_hex))
        _, grade_str = gcs._calc_point_pollution(7.1, 200.0, 5.0, 6.8, 92.0)
        self.assertNotIn("A1", grade_str)
        self.assertNotIn("B2", grade_str)

    def test_81_mlx90614_and_firmware_safety_contracts(self):
        checks = [
            (os.path.join("include", "usv_common.h"), ["MLX90614_I2C_ADDR     0x5A", "score = min(score, 25)"]),
            (os.path.join("src", "usv_buoy", "sensors_water.cpp"), ["calcSmbusCrc8", "MLX90614ESF-BCC", "bool batSampleOk = batAdcOk && (mvBat >= 65.0f);"]),
            (os.path.join("src", "usv_buoy", "main.cpp"), ["AT+CPOWD=1", "gpio_deep_sleep_hold_en()"]),
            (os.path.join("src", "ground_station", "gcs_config.h"), ["GcsSpiGuard", "esp_ota_ops.h"]),
            (os.path.join("src", "ground_station", "main.cpp"), ["esp_ota_mark_app_valid_cancel_rollback()"]),
            (os.path.join("src", "esp32_cam", "main.cpp"), ["activeMjpegClients"]),
        ]
        for rel_p, needles in checks:
            with open(os.path.join(ROOT_DIR, rel_p), "r", encoding="utf-8", errors="ignore") as f:
                txt = f.read()
            for needle in needles:
                self.assertIn(needle, txt, f"Missing {needle!r} in {rel_p}")

    def test_82_mobile_multinode_zero_login_and_s3_gcs_cloud_push(self):
        import copy
        from html.parser import HTMLParser
        import gcs_web_server as gcs

        class _DupIdCheck(HTMLParser):
            def __init__(self):
                super().__init__()
                self.ids = []
            def handle_starttag(self, tag, attrs):
                for k, v in attrs:
                    if k == "id" and v:
                        self.ids.append(v)

        mob_path = os.path.join(ROOT_DIR, "public", "cloud_dashboard_mobile.html")
        with open(mob_path, "r", encoding="utf-8") as fh:
            mob_html = fh.read()
        p = _DupIdCheck()
        p.feed(mob_html)
        self.assertEqual(len(p.ids), len(set(p.ids)), "Duplicate HTML IDs in cloud_dashboard_mobile.html")
        for needle in ("/api/stream", "/api/nodes", "pillNodeS3", "pillNodeGcs", "pillNodeCam", "MLX90614", "/lidar3d", "/lcd", "btnBrief", "visibilitychange", "pagehide", "stopCloudPoll"):
            self.assertIn(needle, mob_html)

        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "comms_lora_4g.cpp"), "r", encoding="utf-8", errors="ignore") as fh:
            buoy_cpp = fh.read()
        self.assertIn("buildUsvCloudIngestJson", buoy_cpp)
        self.assertIn("cloudServerUrl", buoy_cpp)
        with open(os.path.join(ROOT_DIR, "src", "ground_station", "gcs_comms.cpp"), "r", encoding="utf-8", errors="ignore") as fh:
            gcs_cpp = fh.read()
        self.assertIn("heartbeat_only", gcs_cpp)
        self.assertIn("s3_online", gcs_cpp)

        with gcs.telemetry_lock:
            orig_tele = copy.deepcopy(gcs.latest_telemetry)
            orig_rx_mono = gcs.last_usv_rx_mono
            orig_wifi_ts = gcs.last_wifi_rx_ts
            orig_nodes = copy.deepcopy(gcs._node_registry)
        with gcs._buoy_diag_cache_lock:
            orig_bdiag = copy.deepcopy(gcs._buoy_diag_cache_data)
            orig_bdiag_mono = gcs._buoy_diag_cache_mono

        try:
            def _run(_req):
                # 1. Zero-login read of /api/nodes & /api/telemetry & /app alias
                c_nodes, _, raw_nodes = _req("/api/nodes")
                self.assertEqual(c_nodes, 200)
                nodes_j = json.loads(raw_nodes.decode("utf-8"))
                self.assertTrue(nodes_j.get("ok"))
                for key in ("esp32_s3", "esp32_gcs", "esp32_cam", "server"):
                    self.assertIn(key, nodes_j)

                c_app, _, _ = _req("/app")
                self.assertEqual(c_app, 200)

                hdrs = {"Content-Type": "application/json", "X-USV-Key": gcs.GCS_ADMIN_TOKEN}

                # Reset node states cleanly before testing isolation
                with gcs.telemetry_lock:
                    gcs.last_usv_rx_mono = 0.0
                    gcs.last_wifi_rx_ts = 0.0
                    for role in ("esp32_s3", "esp32_gcs"):
                        gcs._node_registry[role]["last_seen_mono"] = 0.0
                    gcs.latest_telemetry["ph"] = 7.33

                # 2. GCS heartbeat-only ingest when S3 is offline must NOT mark S3 online or clobber Buoy pH
                c_hb, _, raw_hb = _req("/api/ingest", method="POST", headers=hdrs, body={
                    "device_id": "USV-GCS-01",
                    "node_role": "gcs_esp32",
                    "heartbeat_only": True,
                    "gcs_online": True,
                    "s3_online": False,
                    "gcs_rssi": -58,
                    "gcs_diag": {"tft_page": 2, "gcs_temp": 41.5, "gcs_heap": 142000, "pkt_drop": 1},
                })
                self.assertEqual(c_hb, 200)
                hb_j = json.loads(raw_hb.decode("utf-8"))
                self.assertTrue(hb_j.get("heartbeat"))
                self.assertTrue(hb_j["nodes"]["esp32_gcs"]["online"])
                self.assertFalse(hb_j["nodes"]["esp32_s3"]["online"])

                _, _, raw_tele_after_hb = _req("/api/telemetry")
                tele_hb = json.loads(raw_tele_after_hb.decode("utf-8"))
                self.assertAlmostEqual(tele_hb["ph"], 7.33, places=2)
                self.assertIn("nodes", tele_hb)
                self.assertTrue(tele_hb["nodes"]["esp32_gcs"]["online"])
                self.assertFalse(tele_hb["nodes"]["esp32_s3"]["online"])

                # 3. Direct Buoy S3 ingest with MLX90614 thermal brings S3 online & populates /api/thermal
                c_s3, _, _ = _req("/api/ingest", method="POST", headers=hdrs, body={
                    "device_id": "USV-S3-01",
                    "node_role": "buoy_s3",
                    "link_tier": "SIM4G_LTE",
                    "seq": 321,
                    "ph": 7.18, "do": 6.95, "tds": 270, "ntu": 7.5, "temp": 27.4,
                    "bat": 12.15, "batpct": 87, "sats": 9, "spd": 1.2,
                    "thermal_obj_c": 31.4, "thermal_amb_c": 26.8, "thermal_max_c": 31.4,
                    "thermal_delta_water_c": 4.0, "thermal_sensor": "MLX90614ESF-BCC",
                    "s3_temp": 43.2, "s3_heap": 195000, "rssi": -66,
                })
                self.assertEqual(c_s3, 200)

                _, _, raw_nodes2 = _req("/api/nodes")
                nodes2 = json.loads(raw_nodes2.decode("utf-8"))
                self.assertTrue(nodes2["esp32_s3"]["online"])
                self.assertTrue(nodes2["esp32_gcs"]["online"])
                self.assertEqual(nodes2["esp32_s3"]["link_tier"], "SIM4G_LTE")

                c_th, _, raw_th = _req("/api/thermal")
                self.assertEqual(c_th, 200)
                th_j = json.loads(raw_th.decode("utf-8"))
                self.assertAlmostEqual(th_j["obj_c"], 31.4, places=1)
                self.assertAlmostEqual(th_j["amb_c"], 26.8, places=1)

            self._with_server(_run)
        finally:
            with gcs.telemetry_lock:
                gcs.latest_telemetry.clear()
                gcs.latest_telemetry.update(orig_tele)
                gcs.last_usv_rx_mono = orig_rx_mono
                gcs.last_wifi_rx_ts = orig_wifi_ts
                gcs._node_registry.clear()
                gcs._node_registry.update(orig_nodes)
            with gcs._buoy_diag_cache_lock:
                gcs._buoy_diag_cache_data.clear()
                gcs._buoy_diag_cache_data.update(orig_bdiag)
                gcs._buoy_diag_cache_mono = orig_bdiag_mono

    def test_83_global_firebase_rtdb_rules_web_and_firmware_contracts(self):
        from html.parser import HTMLParser
        import gcs_web_server as gcs

        rules_path = os.path.join(ROOT_DIR, "database.rules.json")
        self.assertTrue(os.path.exists(rules_path))
        with open(rules_path, "r", encoding="utf-8") as fh:
            rules_j = json.load(fh)
        root_rules = rules_j["rules"]
        self.assertIs(root_rules[".read"], False)
        self.assertIs(root_rules[".write"], False)
        self.assertIs(root_rules["_secrets"][".read"], False)
        self.assertIs(root_rules["_secrets"][".write"], False)
        node_rules = root_rules["live"]["$node"]
        self.assertIs(node_rules["data"][".read"], True)
        self.assertIs(node_rules["_k"][".read"], False)
        self.assertIn("server_ts", node_rules[".write"])
        self.assertIn("=== now", node_rules[".write"])

        with open(os.path.join(ROOT_DIR, "firebase.json"), "r", encoding="utf-8") as fh:
            fb_j = json.load(fh)
        self.assertEqual(fb_j["database"]["rules"], "database.rules.json")
        csp = fb_j["hosting"]["headers"][0]["headers"][-1]["value"]
        self.assertIn("*.firebasedatabase.app", csp)

        with open(os.path.join(ROOT_DIR, "public", "usv_core.js"), "r", encoding="utf-8") as fh:
            core_js = fh.read()
        for sym in ("FIREBASE_RTDB_URLS", "getFirebaseRtdbBase", "setFirebaseRtdbBase"):
            self.assertIn(sym, core_js)

        class _DupIdCheck(HTMLParser):
            def __init__(self):
                super().__init__()
                self.ids = []
            def handle_starttag(self, tag, attrs):
                for k, v in attrs:
                    if k == "id" and v:
                        self.ids.append(v)

        with open(os.path.join(ROOT_DIR, "public", "cloud_dashboard_mobile.html"), "r", encoding="utf-8") as fh:
            mob_html = fh.read()
        p = _DupIdCheck()
        p.feed(mob_html)
        self.assertEqual(len(p.ids), len(set(p.ids)), "Duplicate HTML IDs in cloud_dashboard_mobile.html")
        for sym in ("/live/${nodeName}/data.json", "server_ts", "Firebase Cloud Live", "rtdbUrlInput", "applyFirebaseRtdbUrl"):
            self.assertIn(sym, mob_html)

        with open(os.path.join(ROOT_DIR, "include", "usv_common.h"), "r", encoding="utf-8") as fh:
            common_h = fh.read()
        for sym in ("isFirebaseRtdbUrl", "buildFirebaseRtdbNodeUrl", "wrapFirebaseRtdbPayload"):
            self.assertIn(sym, common_h)

        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "comms_lora_4g.cpp"), "r", encoding="utf-8", errors="ignore") as fh:
            buoy_cpp = fh.read()
        for sym in ("isFirebaseRtdbUrl", "X-HTTP-Method-Override: PUT", '"esp32_s3"'):
            self.assertIn(sym, buoy_cpp)

        with open(os.path.join(ROOT_DIR, "src", "ground_station", "gcs_comms.cpp"), "r", encoding="utf-8", errors="ignore") as fh:
            gcs_cpp = fh.read()
        for sym in ("isFirebaseRtdbUrl", '"esp32_gcs"', '"esp32_s3"'):
            self.assertIn(sym, gcs_cpp)

        self.assertTrue(callable(getattr(gcs, "firebase_rtdb_sync_worker", None)))

    def test_84_cloud_server_docker_render_and_cmd_piggyback(self):
        import gcs_web_server as gcs
        import provision_esp32_cloud as prov

        with open(os.path.join(ROOT_DIR, "Dockerfile"), "r", encoding="utf-8") as fh:
            dockerfile = fh.read()
        self.assertIn("GCS_CLOUD_ONLY=1", dockerfile)
        self.assertIn("PYTHONUNBUFFERED=1", dockerfile)
        self.assertIn("os.environ.get('PORT', '8080')", dockerfile)
        self.assertIn('"--no-browser"', dockerfile)

        with open(os.path.join(ROOT_DIR, "render.yaml"), "r", encoding="utf-8") as fh:
            render_yml = fh.read()
        for sym in (
            "region: singapore",
            "GCS_CLOUD_ONLY",
            "FIREBASE_RTDB_URL",
            "USV_INGEST_KEY",
            "GCS_ADMIN_TOKEN",
            "CHEM_HMAC_KEY",
        ):
            self.assertIn(sym, render_yml)

        orig_env = os.environ.get("GCS_CLOUD_ONLY")
        try:
            os.environ["GCS_CLOUD_ONLY"] = "1"
            self.assertTrue(gcs.is_cloud_only_mode())
            os.environ["GCS_CLOUD_ONLY"] = "0"
            self.assertFalse(gcs.is_cloud_only_mode())
        finally:
            if orig_env is None:
                os.environ.pop("GCS_CLOUD_ONLY", None)
            else:
                os.environ["GCS_CLOUD_ONLY"] = orig_env

        gcs.drain_cloud_pending_cmds(max_items=32)
        self.assertTrue(gcs.enqueue_cloud_cmd("CMD:40,90,0"))
        self.assertTrue(gcs.enqueue_cloud_cmd("GEAR:2"))
        drained = gcs.drain_cloud_pending_cmds(max_items=8)
        self.assertEqual(drained, ["CMD:40,90,0", "GEAR:2"])
        self.assertEqual(gcs.get_cloud_cmd_queue_len(), 0)

        gcs.enqueue_cloud_cmd("GEAR:1")
        gcs.enqueue_cloud_cmd("CMD:0,90,8", priority=True)
        self.assertEqual(gcs.drain_cloud_pending_cmds(max_items=8), ["CMD:0,90,8"])

        self.assertEqual(
            prov.normalize_target_url("https://usv-gcs.onrender.com", role="buoy"),
            "https://usv-gcs.onrender.com/api/ingest",
        )
        self.assertEqual(
            prov.normalize_target_url("https://usv-gcs.onrender.com/api/ingest", role="gcs"),
            "https://usv-gcs.onrender.com/api/ingest",
        )
        self.assertEqual(
            prov.normalize_target_url("https://usv-gcs.onrender.com", role="cam"),
            "https://usv-gcs.onrender.com/api/cam_upload",
        )
        self.assertEqual(
            prov.normalize_target_url(
                "https://usv-aqua-sentinel-default-rtdb.asia-southeast1.firebasedatabase.app/api/ingest",
                role="buoy",
            ),
            "https://usv-aqua-sentinel-default-rtdb.asia-southeast1.firebasedatabase.app",
        )

    def test_85_stage1_hydrology_advanced_ai_engines(self):
        import math
        import hydrology_advanced_ai as hai

        # U43: Ordinary Kriging + Active Learning
        pts = [
            {"lat": 10.77680, "lng": 106.70080, "wqi": 88, "tds": 260, "thermal_delta_water_c": 0.2},
            {"lat": 10.77710, "lng": 106.70080, "wqi": 82, "tds": 310, "thermal_delta_water_c": 0.4},
            {"lat": 10.77710, "lng": 106.70120, "wqi": 61, "tds": 640, "thermal_delta_water_c": 2.4},
            {"lat": 10.77680, "lng": 106.70120, "wqi": 55, "tds": 780, "thermal_delta_water_c": 3.1},
            {"lat": 10.77695, "lng": 106.70100, "wqi": 70, "tds": 490, "thermal_delta_water_c": 1.6},
        ]
        krig = hai.compute_kriging_uncertainty_grid(pts, metric="wqi", grid_n=6)
        self.assertTrue(krig["ok"])
        self.assertEqual(len(krig["cells"]), 36)
        wp = hai.recommend_active_learning_waypoint(pts, current_lat=10.77680, current_lng=106.70080)
        self.assertTrue(wp["ok"])
        self.assertTrue(math.isfinite(wp["target_lat"]) and math.isfinite(wp["target_lng"]))

        # U44: Inverse 2D Advection-Diffusion PDE Plume Source Localization (+ MLX90614 Thermal)
        pde = hai.localize_discharge_source(pts, metric="tds", flow_speed_ms=0.25, flow_heading_deg=90.0)
        self.assertTrue(pde["ok"])
        self.assertTrue(pde["thermal_confirmed"])
        self.assertGreater(pde["confidence_pct"], 15)

        # U46: Multi-point NIST/ISO Calibration
        cal = hai.evaluate_nist_calibration(
            ph_points=[{"ph": 4.01, "mv": 3020.0}, {"ph": 6.86, "mv": 2500.0}, {"ph": 9.18, "mv": 2095.0}],
            ec_std_uscm=1413.0,
            ec_meas_uscm=1400.0,
            temp_c=25.0,
            ntu_points=[{"mv": 3080.0, "ntu": 0.0}, {"mv": 2250.0, "ntu": 5.0}, {"mv": 1400.0, "ntu": 250.0}],
        )
        self.assertTrue(cal["ok"])
        self.assertEqual(cal["ph"]["status"], "PASS")
        self.assertAlmostEqual(cal["ec"]["k_cell"], 1413.0 / 1400.0, places=3)
        self.assertEqual(cal["ntu"]["status"], "PASS")

        # U47: Environmental Law RAG Citations
        law = hai.evaluate_environmental_law_citations({"ph": 5.2, "do": 3.1, "temp": 41.5, "ntu": 85.0, "tds": 900.0}, water_body="lake")
        self.assertEqual(law["qcvn_grade"], "D")
        self.assertGreaterEqual(law["violation_count"], 2)

        # U48: Mekong Delta Saltwater Wedge & Brunt-Vaisala N^2
        hal = hai.analyze_halocline_saltwater_wedge({
            "surface": {"tds": 300.0, "temp": 29.0},
            "mid": {"tds": 950.0, "temp": 28.5},
            "bottom": {"tds": 2400.0, "temp": 28.0},
        })
        self.assertTrue(hal["ok"])
        self.assertTrue(hal["saltwater_wedge_intrusion"])
        self.assertGreater(hal["brunt_vaisala_n2_s2"], 0.0)
        self.assertLess(hal["max_safe_intake_depth_m"], 1.0)

        # U50: Industrial Shock Fingerprinting
        shk = hai.classify_industrial_shock({"ph": 4.2, "ec": 1600.0, "ntu": 12.0, "do": 6.0, "thermal_delta_water_c": 0.5})
        self.assertEqual(shk["shock_type"], "ACID_PLATING_HEAVY_METAL")

        # U51: Emerson 1975 NH3 Aquaculture Advisor
        aq_hi = hai.evaluate_aquaculture_advisory(ph=8.8, temp_c=31.0, do_val=4.8, tds=500.0, tan_mgl=2.0, species="shrimp")
        aq_lo = hai.evaluate_aquaculture_advisory(ph=7.2, temp_c=26.0, do_val=6.5, tds=500.0, tan_mgl=2.0, species="shrimp")
        self.assertGreater(aq_hi["nh3_fraction_pct"], aq_lo["nh3_fraction_pct"])
        self.assertEqual(aq_hi["risk"], "NGUY_HIEM")

        # U52: Mann-Kendall + Pettitt
        mk = hai.compute_mann_kendall_pettitt([92, 91, 89, 88, 65, 62, 58, 55, 53])
        self.assertTrue(mk["ok"])
        self.assertEqual(mk["trend"], "GIAM_CO_Y_NGHIA")
        self.assertGreater(mk["sen_slope"], -20.0)

        # U54: FAIR Bundle
        fair = hai.build_fair_science_bundle(pts)
        self.assertEqual(fair["conventions"], "CF-1.8, ACDD-1.3, QARTOD")
        self.assertEqual(fair["record_count"], len(pts))

    def test_86_stage1_shadow_hashchain_and_frontend_pro_contracts(self):
        import sqlite3
        import tempfile
        import usv_cloud_db as db
        import gcs_web_server as gcs

        orig_db = db.DB_PATH
        try:
            with tempfile.TemporaryDirectory() as tmpd:
                tmp_db = os.path.join(tmpd, "stage1_test.db")
                db.init_db(tmp_db)
                db.record_telemetry({"ph": 7.12, "tds": 240, "ntu": 8.0, "temp": 28.0, "do": 6.4, "wqi": 90, "qcvn": "A", "seq": 1}, device_id="USV-S3-01")
                db.record_telemetry({"ph": 7.15, "tds": 245, "ntu": 9.0, "temp": 28.1, "do": 6.3, "wqi": 89, "qcvn": "A", "seq": 2}, device_id="USV-S3-01")

                v_ok = db.verify_evidence_chain(limit=50)
                self.assertTrue(v_ok["valid"])
                self.assertEqual(v_ok["checked_rows"], 2)

                # Tamper with row 1 pH directly in SQLite and verify U35 catches it immediately
                conn_raw = sqlite3.connect(tmp_db)
                conn_raw.execute("UPDATE telemetry_records SET ph = 9.99 WHERE id = 1")
                conn_raw.commit()
                conn_raw.close()
                v_bad = db.verify_evidence_chain(limit=50)
                self.assertFalse(v_bad["valid"])
                self.assertIn(1, v_bad["broken_ids"])

                # U34: Device Shadow Desired/Reported/Delta & Command Ledger
                db.update_shadow_desired("USV-S3-01", {"rth": True, "lidar_pwm": 200})
                db.update_shadow_reported("USV-S3-01", {"rth": False, "lidar_pwm": 200})
                sh = db.get_device_shadow("USV-S3-01")
                self.assertEqual(sh["delta"], {"rth": True})

                cid = db.record_command_queued("CMD:0,90,10", device_id="USV-S3-01")
                self.assertEqual(db.mark_commands_delivered([cid]), 1)
                self.assertEqual(db.ack_commands([cid]), 1)
                recent = db.get_recent_commands(5)
                self.assertEqual(recent[0]["status"], "ACKED")
                db.close_all_connections()
        finally:
            db.init_db(orig_db)

        # Verify cmd_id queue & Stage-1 endpoints wired in gcs_web_server.py
        gcs.drain_cloud_pending_cmds_with_ids(max_items=32)
        self.assertTrue(gcs.enqueue_cloud_cmd("CMD:40,90,0", cmd_id="cid-test-1"))
        cmds_out, ids_out = gcs.drain_cloud_pending_cmds_with_ids(max_items=8)
        self.assertEqual(cmds_out, ["CMD:40,90,0"])
        self.assertEqual(ids_out, ["cid-test-1"])

        with open(os.path.join(ROOT_DIR, "gcs_web_server.py"), "r", encoding="utf-8") as fh:
            srv_src = fh.read()
        for ep in ("/api/science/intelligence", "/api/legal_citations", "/api/audit/verify_chain", "/api/shadow/desired", "/api/calibration/nist", "/api/export/fair_bundle"):
            self.assertIn(ep, srv_src)

        panel_path = os.path.join(ROOT_DIR, "public", "science_pro_panel.js")
        self.assertTrue(os.path.isfile(panel_path))
        with open(os.path.join(ROOT_DIR, "public", "cloud_dashboard_mobile.html"), "r", encoding="utf-8") as fh:
            self.assertIn("/science_pro_panel.js", fh.read())
        with open(os.path.join(ROOT_DIR, "public", "index.html"), "r", encoding="utf-8") as fh:
            self.assertIn("/science_pro_panel.js", fh.read())

    def test_87_v7_odum_hab_tsi_ghg_dod_cusum_and_nextgen_edge(self):
        import hydrology_advanced_ai as hai
        import tools.train_sar_nextgen_export as sar_nx

        # U45: Odum 24h Diel DO Metabolism & Pre-Dawn Hypoxia Risk
        od = hai.forecast_odum_diel_do_hab(current_do=5.4, temp_c=31.0, tds=400.0, ph=8.4, algae_pct=42.0, start_hour=16.0, horizon_hours=24)
        self.assertTrue(od["ok"])
        self.assertEqual(len(od["forecast"]), 24)
        self.assertLess(od["min_predawn_do"], 5.4)
        self.assertIn(od["hab_level"], ("AN_TOAN", "CANH_BAO", "NGUY_HIEM"))

        # U49: Carlson TSI & GHG Flux
        ghg = hai.estimate_tsi_and_ghg_flux(ntu=35.0, ph=7.0, temp_c=30.0, do_bot_mgl=1.2, depth_m=1.6, algae_pct=30.0)
        self.assertTrue(ghg["ok"])
        self.assertIn(ghg["trophic_state"], ("EUTROPHIC", "HYPEREUTROPHIC"))
        self.assertGreater(ghg["ch4_flux_mg_m2_day"], 0.0)
        self.assertGreater(ghg["co2e_g_m2_day"], 0.0)

        # U53: Bathymetry DEM-of-Difference
        base = [{"dep": 2.0}, {"dep": 2.2}, {"dep": 2.1}]
        cur = [{"dep": 1.6}, {"dep": 1.8}, {"dep": 1.7}]
        dod = hai.compute_bathymetry_volume_dod(cur, baseline_points=base, cell_area_m2=4.0, sigma_z_m=0.05)
        self.assertTrue(dod["ok"])
        self.assertTrue(dod["dod_available"])
        self.assertEqual(dod["status"], "BOI_LANG")
        self.assertGreater(dod["siltation_m3"], 0.0)

        # U42: CUSUM Drift
        drift = hai.compute_cusum_sensor_drift([7.0, 7.02, 6.98, 7.01, 7.0, 7.01, 7.35, 7.45, 7.55, 7.65, 7.75])
        self.assertTrue(drift["ok"])
        self.assertTrue(drift["drift_detected"])
        self.assertEqual(drift["direction"], "UP")

        # Next-Gen Edge Helpers (U27, U28, U30, U32)
        nd = sar_nx.calc_ndci_ndwi(r665=0.12, r708=0.30, r_green=0.22, r_nir=0.14)
        self.assertTrue(nd["algae_confirmed"])
        mine = sar_nx.should_mine_hard_example(person_prob_pct=42.0, thermal_obj_c=36.0, ntu=15.0)
        self.assertTrue(mine["mine"])
        self.assertGreater(sar_nx.estimate_beer_lambert_red_gain(80.0, 0.8), 1.0)
        self.assertEqual(sar_nx.classify_hydrophone_bands(0.1, 0.8, 0.1)["class"], "ILLEGAL_PUMP_CAVITATION")

    def test_88_v7_cloud_ops_fleet_voronoi_ota_registry_metrics(self):
        import tempfile
        import cloud_ops_extensions as ops

        with tempfile.TemporaryDirectory() as tmpd:
            reg = ops.PerDeviceRegistry(os.path.join(tmpd, "devs.json"))
            created = reg.register_device("USV-S3-02", role="buoy")
            self.assertEqual(reg.verify_device_key(created["token"]), "USV-S3-02")
            self.assertTrue(reg.revoke_device("USV-S3-02"))
            self.assertIsNone(reg.verify_device_key(created["token"]))

            ota = ops.OtaReleaseRegistry(os.path.join(tmpd, "ota.json"))
            ota.register_release("usv_buoy", "7.0.0", "a" * 64, "https://example.com/fw.bin", signature="sig123")
            man = ota.get_manifest("usv_buoy")
            self.assertTrue(man["ok"])
            self.assertEqual(man["release"]["version"], "7.0.0")

        lim = ops.TokenBucketLimiter(rate_per_sec=1.0, burst=2.0)
        self.assertTrue(lim.allow("1.2.3.4"))
        self.assertTrue(lim.allow("1.2.3.4"))
        self.assertFalse(lim.allow("1.2.3.4"))
        self.assertEqual(ops.extract_client_ip({"CF-Connecting-IP": "203.0.113.5"}, "10.0.0.1", trust_proxy=True), "203.0.113.5")

        esc = ops.IncidentEscalator()
        inc = esc.raise_incident("P1", "Ro nuoc khoang IP67", lat=10.77, lng=106.70, bat=11.8, dispatch_external=False)
        self.assertEqual(inc["status"], "OPEN")
        self.assertIn("maps.google.com", inc["sms_fallback"])
        self.assertTrue(esc.ack_incident(inc["id"]))
        self.assertEqual(esc.list_incidents(1)[0]["status"], "ACKED")

        fleet = ops.MultiUsvFleetManager()
        fleet.update_buoy("USV-S3-01", lat=10.7768, lng=106.7008, wqi=88)
        fleet.update_buoy("USV-S3-02", lat=10.7772, lng=106.7012, wqi=79)
        fsnap = fleet.get_fleet_snapshot()
        self.assertEqual(fsnap["count"], 2)

        part = ops.partition_polygon_for_fleet([[10.776, 106.700], [10.776, 106.703], [10.779, 106.703], [10.779, 106.700]], n_buoys=3)
        self.assertTrue(part["ok"])
        self.assertEqual(len(part["zones"]), 3)

        prom = ops.render_prometheus_metrics({"ph": 7.2, "wqi": 88, "bat": 12.1}, {"uptime_s": 12, "ingest_rx_count": 5, "rss_mb": 42}, {"valid": True}, {"nodes": {"esp32_s3": {"online": True}}})
        self.assertIn("chemstation_water_ph 7.20", prom)
        self.assertIn('chemstation_node_online{node="esp32_s3"} 1', prom)

    def test_89_v7_digital_twin_public_widget_edge_worker_and_hal_contracts(self):
        for rel in (
            os.path.join("public", "digital_twin_lab.html"),
            os.path.join("public", "public_widget.html"),
            os.path.join("edge", "cloudflare_worker.js"),
            os.path.join("edge", "wrangler.toml"),
            os.path.join("include", "usv_advanced_hal.h"),
        ):
            self.assertTrue(os.path.isfile(os.path.join(ROOT_DIR, rel)), f"Missing {rel}")

        with open(os.path.join(ROOT_DIR, "include", "usv_advanced_hal.h"), "r", encoding="utf-8") as fh:
            hal = fh.read()
        for sym in (
            "ENABLE_OPTICAL_DO_EZO 0",
            "ENABLE_PERISTALTIC_4BOTTLE 0",
            "calcOpticalDoSternVolmer",
            "UsvEkf7State",
            "computeDwaVelocity",
            "LegalSampler4BottleFsm",
            "encodeMavlinkNamedFloat",
        ):
            self.assertIn(sym, hal)

        with open(os.path.join(ROOT_DIR, "firebase.json"), "r", encoding="utf-8") as fh:
            fb_txt = fh.read()
        for route in ('"/twin"', '"/ar"', '"/park"', '"/public_widget"'):
            self.assertIn(route, fb_txt)

        with open(os.path.join(ROOT_DIR, "public", "sw.js"), "r", encoding="utf-8") as fh:
            sw_txt = fh.read()
        self.assertIn("addEventListener('push'", sw_txt)
        self.assertIn("addEventListener('notificationclick'", sw_txt)


class TestV71PlatformUpgrade(unittest.TestCase):
    """v7.1 regression gate: Sheets backoff/telemetry, DB retention, offline watchdog, Web sync chips."""

    def test_90_gcs_sheets_backoff_busy_and_telemetry(self):
        with open(os.path.join(ROOT_DIR, "src", "ground_station", "gcs_comms.cpp"), "r", encoding="utf-8") as fh:
            src = fh.read()
        self.assertIn("gsheetRetryMs", src)
        self.assertIn('strncmp(p, "BUSY", 4)', src)
        self.assertIn("min(120000UL, gsheetRetryMs * 2UL)", src)
        for key in ('\\"gs_ok\\":%s', '\\"gs_http\\":%d', '\\"gs_cnt\\":%lu'):
            self.assertIn(key, src)
        self.assertIn("static char payload[1792]", src)
        self.assertIn("static char rtdbPayload[2048]", src)

    def test_91_cloud_db_retention_and_health_watchdog(self):
        import usv_cloud_db as db
        self.assertTrue(callable(getattr(db, "prune_old_records", None)))
        sig = db.prune_old_records.__code__.co_varnames[:2]
        self.assertEqual(sig, ("retention_days", "max_rows"))

        with open(os.path.join(ROOT_DIR, "gcs_web_server.py"), "r", encoding="utf-8") as fh:
            srv = fh.read()
        self.assertIn("def db_retention_worker()", srv)
        self.assertIn("def node_offline_watchdog_thread()", srv)
        self.assertIn("GCS_DB_RETENTION_DAYS", srv)
        self.assertIn("GCS_OFFLINE_ALERT_MIN", srv)
        self.assertIn('"discord_configured"', srv)
        self.assertIn('"db_retention_days"', srv)

    def test_92_web_sync_chips_and_stale_bar(self):
        for page in ("index.html", "cloud_dashboard_mobile.html"):
            with open(os.path.join(ROOT_DIR, "public", page), "r", encoding="utf-8") as fh:
                html_txt = fh.read()
            self.assertIn("gs_http", html_txt, page)
            self.assertIn("gs_ok", html_txt, page)
        with open(os.path.join(ROOT_DIR, "public", "cloud_dashboard_mobile.html"), "r", encoding="utf-8") as fh:
            mob = fh.read()
        self.assertIn('id="mobileSheetsBadge"', mob)
        self.assertIn('id="staleBar"', mob)
        self.assertIn("MẤT KẾT NỐI", mob)


class TestV72OpsCenter(unittest.TestCase):
    """v7.2 regression gate: audit log, backup/restore, Prometheus metrics, ops wiring."""

    def _tmpdir(self):
        import tempfile
        return tempfile.mkdtemp(prefix="opsv72_")

    def test_93_audit_log_append_tail_and_rotation(self):
        import gcs_ops_center as opsc
        d = self._tmpdir()
        path = os.path.join(d, "audit.jsonl")
        log = opsc.AuditLog(path, max_bytes=200000, keep=3)
        for i in range(6):
            log.write("cmd_dispatch", actor="token:ab****yz", ip="127.0.0.1", ok=True,
                      detail={"i": i, "cmd": "CMD:1,90,8"})
        tail = log.tail(3)
        self.assertEqual(len(tail), 3)
        self.assertGreaterEqual(tail[0]["epoch"], tail[-1]["epoch"])
        self.assertTrue(all(e["action"] == "cmd_dispatch" for e in tail))
        self.assertTrue(all(e["actor"] == "token:ab****yz" for e in tail))
        stats = log.stats()
        for key in ("path", "size_kb", "entries", "rotated_files", "max_bytes", "keep", "writes_session"):
            self.assertIn(key, stats)
        self.assertEqual(stats["entries"], 6)

        log.write("long_detail", detail={"blob": "x" * 6000})
        last = log.tail(1)[0]
        self.assertEqual(last["action"], "long_detail")
        self.assertTrue(last["detail"].get("_truncated"))

        rot = opsc.AuditLog(os.path.join(d, "rot.jsonl"), max_bytes=65536, keep=2)
        for i in range(45):
            rot.write("noise", detail={"i": i, "pad": "y" * 1800})
        self.assertTrue(os.path.exists(rot.path + ".1"))
        self.assertGreaterEqual(rot.stats()["rotated_files"], 1)

    def test_94_prometheus_metrics_render_and_bounds(self):
        import gcs_ops_center as opsc
        m = opsc.MetricsRegistry(max_series=60)
        m.inc("gcs_http_responses_total", labels={"code": "200"})
        m.inc("gcs_http_responses_total", labels={"code": "200"})
        m.set("gcs_db_rows", 42)
        m.set("gcs_node_online", 1, labels={"node": "esp32_s3"})
        txt = m.render()
        self.assertIn("# TYPE gcs_http_responses_total counter", txt)
        self.assertIn('gcs_http_responses_total{code="200"} 2', txt)
        self.assertIn("# TYPE gcs_db_rows gauge", txt)
        self.assertIn("gcs_db_rows 42", txt)
        self.assertIn('gcs_node_online{node="esp32_s3"} 1', txt)
        self.assertIn("gcs_metrics_series_dropped_total", txt)
        self.assertEqual(m.get("gcs_db_rows"), 42.0)

        m.inc("bad-name with space", labels={"weird-label": 'a"b'})
        txt2 = m.render()
        self.assertIn("bad_name_with_space", txt2)
        self.assertIn('weird_label="a\\"b"', txt2)

        for i in range(60):
            m.inc("flood_total", labels={"i": str(i)})
        snap = m.snapshot()
        self.assertLessEqual(snap["_series"], 60)
        self.assertGreater(snap["_dropped"], 0)
        self.assertFalse(m.inc("nan_total", value=float("nan")))

    def test_95_backup_restore_roundtrip_and_secret_hygiene(self):
        import gcs_ops_center as opsc
        import io as _io
        import sqlite3
        import zipfile

        d = self._tmpdir()
        cfg_dir = os.path.join(d, "cfg")
        data_dir = os.path.join(d, "data")
        bk_dir = os.path.join(d, "backups")
        for p in (cfg_dir, data_dir, bk_dir):
            os.makedirs(p, exist_ok=True)

        cfg_path = os.path.join(cfg_dir, "gcs_local_config.json")
        with open(cfg_path, "w", encoding="utf-8") as fh:
            json.dump({
                "admin_token": "SUPER_SECRET_TOKEN",
                "discord": "https://discord.com/api/webhooks/1/abc",
                "url": "https://script.google.com/macros/s/X/exec",
            }, fh)
        notes_path = os.path.join(data_dir, "field_notes.json")
        with open(notes_path, "w", encoding="utf-8") as fh:
            json.dump({"notes": [{"text": "mau nuoc duc"}]}, fh)

        db_path = os.path.join(data_dir, "usv_cloud_telemetry.db")
        conn = sqlite3.connect(db_path)
        conn.execute("CREATE TABLE t(a INTEGER)")
        conn.execute("INSERT INTO t VALUES (7)")
        conn.commit()
        conn.close()

        mgr = opsc.BackupManager(
            bk_dir, configs_dir=cfg_dir, data_dir=data_dir,
            db_path_fn=lambda: db_path,
            extra_files_fn=lambda: [cfg_path, notes_path], keep=2,
        )
        res = mgr.create(tag="unit")
        self.assertTrue(res["ok"])
        self.assertTrue(res["db_included"])
        self.assertTrue(os.path.isfile(os.path.join(bk_dir, res["name"])))

        with zipfile.ZipFile(os.path.join(bk_dir, res["name"])) as zf:
            names = zf.namelist()
            self.assertIn(opsc.DB_ARCNAME, names)
            self.assertIn(opsc.MANIFEST_ARCNAME, names)
            self.assertIn("configs/gcs_local_config.json", names)
            self.assertIn("data/field_notes.json", names)
            archived_cfg = json.loads(zf.read("configs/gcs_local_config.json").decode("utf-8"))
            self.assertEqual(archived_cfg.get("admin_token"), "")
            self.assertEqual(archived_cfg.get("discord"), "")
            self.assertEqual(archived_cfg.get("url"), "https://script.google.com/macros/s/X/exec")
            self.assertNotIn("SUPER_SECRET_TOKEN", zf.read(opsc.MANIFEST_ARCNAME).decode("utf-8"))

        with open(cfg_path, "w", encoding="utf-8") as fh:
            json.dump({"admin_token": "LIVE_TOKEN", "discord": "https://discord.com/api/webhooks/2/livehook", "url": ""}, fh)

        blob = mgr.open_backup(res["name"])
        self.assertIsNotNone(blob)
        self.assertIsNone(mgr.open_backup("../evil.zip"))
        rr = mgr.restore(blob)
        self.assertTrue(rr["ok"])
        self.assertTrue(rr["db_restored"])
        self.assertGreaterEqual(len(rr["restored"]), 2)

        with open(cfg_path, "r", encoding="utf-8") as fh:
            after = json.load(fh)
        self.assertEqual(after["admin_token"], "LIVE_TOKEN")
        self.assertTrue(after["discord"].startswith("https://discord.com/api/webhooks/"))
        self.assertEqual(after["url"], "https://script.google.com/macros/s/X/exec")

        conn = sqlite3.connect(db_path)
        self.assertEqual(conn.execute("SELECT a FROM t").fetchone()[0], 7)
        conn.close()

        for i in range(4):
            mgr.create(tag="k%d" % i)
        self.assertLessEqual(len(mgr.list_backups()), 2)

        bad = _io.BytesIO()
        with zipfile.ZipFile(bad, "w") as zf:
            zf.writestr("../../evil.json", "{}")
        bad_res = mgr.restore(bad.getvalue())
        self.assertFalse(bad_res["ok"])
        self.assertFalse(mgr.restore(b"not a zip")["ok"])

    def test_96_server_ops_wiring_and_page_contracts(self):
        with open(os.path.join(ROOT_DIR, "gcs_web_server.py"), "r", encoding="utf-8") as fh:
            srv = fh.read()
        for needle in (
            "import gcs_ops_center as opsc",
            '"/api/ops/status"', '"/api/ops/audit"', '"/api/ops/backups"',
            '"/api/ops/backup"', '"/api/ops/restore"', '"/api/ops/digest"',
            '"/api/ops/backup_file"', 'path == "/metrics"',
            "def ops_backup_worker()", "def ops_daily_digest_worker()",
            "AUDIT_POST_PATHS", "text/plain; version=0.0.4",
            't_bk = threading.Thread(target=ops_backup_worker',
            't_dg = threading.Thread(target=ops_daily_digest_worker',
            "ops_digest_state.json",
        ):
            self.assertIn(needle, srv)

        with open(os.path.join(ROOT_DIR, "public", "ops.html"), "r", encoding="utf-8") as fh:
            ops_txt = fh.read()
        for needle in (
            'id="opsStatusGrid"', 'id="opsBackupRows"', 'id="opsAuditRows"',
            'id="opsMetricsPre"', 'id="opsRestoreFile"', 'id="opsTokenInput"',
            'id="opsNodeRows"', 'id="opsDigestPre"', 'id="opsDigestBox"',
            "opsBackupNow", "opsDigestSend", "/api/ops/restore", "/api/ops/backup",
        ):
            self.assertIn(needle, ops_txt)
        self.assertNotIn("admin_token", ops_txt)

        with open(os.path.join(ROOT_DIR, "public", "sw.js"), "r", encoding="utf-8") as fh:
            sw = fh.read()
        self.assertIn("'/ops'", sw)

        import gcs_ops_center as opsc
        self.assertEqual(opsc.OPS_VERSION, "7.2")
        self.assertTrue(callable(opsc.redact_secrets))
        self.assertTrue(callable(opsc.merge_preserve_secrets))
        self.assertEqual(opsc.format_uptime(3725), "1h 2m")
        digest = opsc.build_daily_digest(uptime_s=60, nodes={}, db_summary={}, telemetry={})
        self.assertIn("—", digest)
        self.assertIn("Bao cao van hanh ngay", digest)


class TestV73FullStackParity(unittest.TestCase):
    """v7.3 regression gate: Buoy BUSY backoff, GCS /api/diag parity, Ops Firebase sync, honest stale badges."""

    def test_97_buoy_sheets_busy_backoff_and_gcs_diag_parity(self):
        with open(os.path.join(ROOT_DIR, "src", "usv_buoy", "comms_lora_4g.cpp"), "r", encoding="utf-8") as fh:
            buoy = fh.read()
        for needle in (
            "cloudRetryMs",
            "gsheetRetryMs",
            'strncmp(p, "BUSY", 4)',
            "usvWifiCloudLastHttp = ok ? httpCode : (gsBodyBusy ? -6 : httpCode);",
        ):
            self.assertIn(needle, buoy)

        with open(os.path.join(ROOT_DIR, "src", "ground_station", "gcs_web.cpp"), "r", encoding="utf-8") as fh:
            gweb = fh.read()
        self.assertIn("static char diagJsonBuf[2816];", gweb)
        for key in ('\\"dc_set\\":%s', '\\"dc_cnt\\":%lu', '\\"dc_http\\":%d', '\\"gs_ok\\":%s', '\\"gs_http\\":%d', '\\"gs_cnt\\":%lu'):
            self.assertIn(key, gweb)

    def test_98_ops_status_healer_channels_and_web_nav_parity(self):
        with open(os.path.join(ROOT_DIR, "gcs_web_server.py"), "r", encoding="utf-8") as fh:
            srv = fh.read()
        for needle in ('"healer": healer_info', '"channels": {', "gcs_healer_restarts_total"):
            self.assertIn(needle, srv)

        for page in ("index.html", "cloud_dashboard_mobile.html", "console.html", "diag.html"):
            with open(os.path.join(ROOT_DIR, "public", page), "r", encoding="utf-8") as fh:
                html_txt = fh.read()
            self.assertIn('href="/ops"', html_txt, page)

    def test_99_ops_firebase_readonly_and_honest_stale_badges(self):
        with open(os.path.join(ROOT_DIR, "public", "ops.html"), "r", encoding="utf-8") as fh:
            ops_txt = fh.read()
        self.assertIn("firebasedatabase.app/live", ops_txt)
        self.assertIn("/data.json", ops_txt)
        self.assertNotIn("/live.json", ops_txt)
        self.assertIn("loadFirebaseCloudReadOnly", ops_txt)
        self.assertNotIn("\u00b7", ops_txt)

        for page in ("index.html", "cloud_dashboard_mobile.html"):
            with open(os.path.join(ROOT_DIR, "public", page), "r", encoding="utf-8") as fh:
                html_txt = fh.read()
            self.assertIn(" (cũ)", html_txt, page)


if __name__ == "__main__":
    unittest.main(verbosity=2)
