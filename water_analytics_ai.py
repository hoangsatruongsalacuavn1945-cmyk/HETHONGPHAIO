#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Hydrological Analytics, Explainable AI, Showcase Simulation & 1-Click Reporting
for ChemStation AI (Goi 1 — Software, AI & Field Safety Upgrade).

Pure Python + usv_protocol (plus optional openpyxl for Excel .xlsx reports).
"""

import datetime as dt
import html
import io
import json
import math
import re
import threading
import time
import xml.sax.saxutils as saxutils

from usv_protocol import (
    evaluate_qcvn_status,
    evaluate_stratification_anomaly,
    safe_float,
    safe_int,
)

DEMO_BANNER_VI = "CHẾ ĐỘ MÔ PHỎNG KHKT — KHÔNG PHẢI DỮ LIỆU THẬT"
VALID_SHOWCASE_SCENARIOS = (
    "off",
    "song_may_turnover",
    "urban_canal_flood",
    "healthy_pond",
)


def _finite(val, default=0.0):
    """Return a finite float or default if None/NaN/Inf."""
    return safe_float(val, default)


def _sanitize_cell_text(val, max_len: int = 240) -> str:
    """Strip unsafe HTML/control chars and neutralize spreadsheet formula prefixes."""
    s = str(val if val is not None else "")
    s = re.sub(r"<[^>]+>", "", s)
    s = re.sub(r"[\r\n\t]+", " ", s).strip()
    if len(s) > max_len:
        s = s[:max_len]
    if s and s[0] in ("=", "+", "-", "@"):
        s = "'" + s
    return s


def sanitize_field_note(note_dict: dict) -> dict:
    """Sanitize a field-observation note submitted from the web dashboard."""
    if not isinstance(note_dict, dict):
        note_dict = {}
    ts_str = _sanitize_cell_text(note_dict.get("time") or dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S"), 40)
    return {
        "time": ts_str.lstrip("'"),
        "site": _sanitize_cell_text(note_dict.get("site") or "Hồ Sông Mây / Trảng Bom", 80),
        "weather": _sanitize_cell_text(note_dict.get("weather") or "Nắng nhẹ", 60),
        "water_color": _sanitize_cell_text(note_dict.get("water_color") or "Xanh nhạt", 60),
        "fish_status": _sanitize_cell_text(note_dict.get("fish_status") or "Bình thường", 80),
        "note": _sanitize_cell_text(note_dict.get("note") or "", 300),
        "lat": round(_finite(note_dict.get("lat"), 0.0), 6),
        "lng": round(_finite(note_dict.get("lng"), 0.0), 6),
    }


def classify_sample_quality(sample: dict) -> dict:
    """Classify sensor sample quality into GOOD, NOISY, SUSPECT, or FAULT."""
    if not isinstance(sample, dict):
        return {"flag": "FAULT", "reasons": ["Dữ liệu mẫu không hợp lệ"], "score": 0}

    ph = _finite(sample.get("ph"), 0.0)
    temp = _finite(sample.get("temp", sample.get("t")), 0.0)
    ntu = _finite(sample.get("ntu"), 0.0)
    tds = _finite(sample.get("tds"), 0.0)
    do_val = _finite(sample.get("do", sample.get("do_mgl")), 0.0)
    adf = safe_int(sample.get("adf"), 0)
    hw_mask = safe_int(sample.get("hwm", sample.get("hw_mask")), -1)
    ct1 = safe_int(sample.get("ct1"), 0)

    fault_reasons = []
    suspect_reasons = []
    noisy_reasons = []

    if adf > 0:
        fault_reasons.append(f"Cờ hở mạch / bão hòa ADC (adf={adf})")
    if temp != 0.0 and (temp <= -50.0 or abs(temp - 85.0) < 0.05 or temp < 0.0 or temp > 50.0):
        fault_reasons.append(f"Nhiệt độ ngoài dải hoặc lỗi DS18B20 ({temp:.1f}°C)")
    if ph < 0.0 or ph > 14.0 or (ph > 0.1 and (ph < 1.0 or ph > 13.5)):
        fault_reasons.append(f"Đầu dò pH vượt dải vật lý ({ph:.2f})")
    elif abs(ph - 3.76) <= 0.03 and tds < 15.0:
        fault_reasons.append("Nghi hở mạch đầu dò pH (kẹt ~3.76 trong nước ~0 ppm)")
    if tds < 0.0 or tds > 10000.0:
        fault_reasons.append(f"Cảm biến TDS vượt dải ({tds:.0f} ppm)")
    if ntu < 0.0 or ntu > 3000.0:
        fault_reasons.append(f"Cảm biến độ đục NTU vượt dải ({ntu:.1f})")
    if do_val < 0.0 or do_val > 20.0:
        fault_reasons.append(f"Chỉ số DO ngoài dải sinh lý ({do_val:.2f} mg/L)")

    if hw_mask >= 0 and hw_mask == 0 and adf == 0:
        suspect_reasons.append("Chưa nhận mặt nạ phần cứng (hwm=0)")
    if ph == 0.0 and tds == 0.0 and ntu == 0.0 and temp == 0.0:
        suspect_reasons.append("Chưa có số liệu cảm biến thực (toàn 0)")
    if ct1 == 1:
        noisy_reasons.append("Lồng tời vừa chạm nền bùn CT1, dễ khuấy đục cục bộ")

    mot_l = abs(safe_int(sample.get("mot_l"), 0))
    mot_r = abs(safe_int(sample.get("mot_r"), 0))
    if mot_l > 60 or mot_r > 60:
        noisy_reasons.append("Phao đang chạy chân vịt mạnh (có thể lẫn bọt khí)")

    if fault_reasons:
        return {"flag": "FAULT", "reasons": fault_reasons + suspect_reasons, "score": 10}
    if suspect_reasons:
        return {"flag": "SUSPECT", "reasons": suspect_reasons + noisy_reasons, "score": 55}
    if noisy_reasons:
        return {"flag": "NOISY", "reasons": noisy_reasons, "score": 78}
    return {"flag": "GOOD", "reasons": ["Tất cả 5 chỉ tiêu trong dải ổn định"], "score": 100}


def _interp_piecewise(val: float, bps: list, vals: list) -> float:
    """Linear piecewise interpolation clamping to endpoint scores."""
    if val <= bps[0]:
        return float(vals[0])
    if val >= bps[-1]:
        return float(vals[-1])
    for i in range(len(bps) - 1):
        x0, x1 = bps[i], bps[i + 1]
        if x0 <= val <= x1:
            if x1 == x0:
                return float(vals[i])
            ratio = (val - x0) / (x1 - x0)
            return float(vals[i] + ratio * (vals[i + 1] - vals[i]))
    return float(vals[-1])


def calc_vn_wqi(ph, do_mgl, ntu, tds, temp_c=25.0) -> dict:
    """Compute VN_WQI (QD 1460/QD-TCMT adapted to buoy parameters) with grade & color."""
    ph_raw = _finite(ph, 0.0)
    do_raw = _finite(do_mgl, 0.0)
    ntu_raw = _finite(ntu, 0.0)
    tds_raw = _finite(tds, 0.0)
    t_raw = _finite(temp_c, 0.0)
    if ph_raw <= 0.0 and do_raw <= 0.0 and ntu_raw <= 0.0 and tds_raw <= 0.0 and t_raw <= 0.0:
        return {
            "wqi": 0,
            "grade": "Chưa có dữ liệu",
            "color": "#64748B",
            "use_note": "Chưa có tín hiệu cảm biến nước hợp lệ",
            "sub_indices": {
                "q_ph": 0.0,
                "q_do": 0.0,
                "q_ntu": 0.0,
                "q_tds": 0.0,
                "q_temp": 0.0,
            },
        }

    ph_v = _finite(ph, 7.0)
    do_v = _finite(do_mgl, 6.0)
    ntu_v = max(0.0, _finite(ntu, 5.0))
    tds_v = max(0.0, _finite(tds, 200.0))
    t_v = _finite(temp_c, 25.0)

    # Sub-index q_pH (TCMT optimal 6.0 - 8.5 -> 100)
    if 6.0 <= ph_v <= 8.5:
        q_ph = 100.0
    elif ph_v < 6.0:
        q_ph = _interp_piecewise(ph_v, [4.5, 5.5, 6.0], [10.0, 50.0, 100.0])
    else:
        q_ph = _interp_piecewise(ph_v, [8.5, 9.0, 10.5], [100.0, 50.0, 10.0])

    # Sub-index q_DO based on % saturation via Weiss salinity-adjusted formula
    sal_g_l = tds_v / 1000.0
    tk = t_v + 273.15
    do_sat = max(
        4.0,
        14.652 - 0.41022 * t_v + 0.007991 * t_v * t_v - 0.000077774 * (t_v ** 3)
        - sal_g_l * (0.092 - 0.002 * max(0.0, min(t_v, 40.0))),
    ) if tk > 250 else 8.2
    do_pct = max(0.0, min(200.0, (do_v / do_sat) * 100.0))
    if 88.0 <= do_pct <= 112.0:
        q_do = 100.0
    elif do_pct < 88.0:
        q_do = _interp_piecewise(do_pct, [20.0, 50.0, 75.0, 88.0], [10.0, 45.0, 80.0, 100.0])
    else:
        q_do = _interp_piecewise(do_pct, [112.0, 125.0, 150.0, 175.0], [100.0, 75.0, 50.0, 10.0])

    # Sub-index q_NTU (turbidity)
    q_ntu = _interp_piecewise(ntu_v, [5.0, 20.0, 50.0, 100.0, 300.0], [100.0, 80.0, 55.0, 30.0, 10.0])

    # Sub-index q_TDS (freshwater / irrigation salinity stress)
    q_tds = _interp_piecewise(tds_v, [300.0, 500.0, 1000.0, 2000.0, 4000.0], [100.0, 88.0, 65.0, 35.0, 10.0])

    # Thermal comfort bonus/penalty factor (tropical aquatic balance 18-33 C)
    if 18.0 <= t_v <= 33.0:
        q_temp = 100.0
    elif t_v < 18.0:
        q_temp = _interp_piecewise(t_v, [8.0, 18.0], [50.0, 100.0])
    else:
        q_temp = _interp_piecewise(t_v, [33.0, 40.0], [100.0, 55.0])

    # Weighted blend penalized by acute pH toxicity (prevent linear average masking pH < 5.5 or > 9.0)
    weighted = 0.34 * q_do + 0.24 * q_ntu + 0.20 * q_tds + 0.14 * q_ph + 0.08 * q_temp
    if ph_v > 0.1 and (ph_v < 5.5 or ph_v > 9.0):
        weighted = min(weighted, 25.0)
    elif q_ph < 50.0:
        weighted = min(weighted, q_ph * 1.15)
    wqi = int(max(0, min(100, round(weighted))))

    if wqi >= 91:
        grade, color, use_note = "Rất tốt", "#3333FF", "Sử dụng tốt cho cấp nước sinh hoạt và thủy sản"
    elif wqi >= 76:
        grade, color, use_note = "Tốt", "#00CC00", "Đạt chuẩn nuôi trồng thủy sản và tưới tiêu"
    elif wqi >= 51:
        grade, color, use_note = "Trung bình", "#FFFF00", "Cần theo dõi DO đáy; tưới tiêu hoặc xử lý trước khi dùng"
    elif wqi >= 26:
        grade, color, use_note = "Kém", "#FF9900", "Cảnh báo ô nhiễm hữu cơ/đục; hạn chế cấp trực tiếp vào ao"
    elif wqi >= 10:
        grade, color, use_note = "Ô nhiễm nặng", "#FF0000", "Đóng cống lấy nước, bật quạt sục khí khẩn cấp"
    else:
        grade, color, use_note = "Ô nhiễm rất nặng", "#800000", "Nguồn nước nguy hiểm, tuyệt đối không bơm tưới hay thả cá"

    return {
        "wqi": wqi,
        "grade": grade,
        "color": color,
        "use_note": use_note,
        "sub_indices": {
            "q_ph": round(q_ph, 1),
            "q_do": round(q_do, 1),
            "q_ntu": round(q_ntu, 1),
            "q_tds": round(q_tds, 1),
            "q_temp": round(q_temp, 1),
        },
    }


def analyze_stratification_risk(surf: dict, mid: dict, bot: dict) -> dict:
    """Evaluate 3-depth thermal stratification, bottom hypoxia, and rain turnover risk."""
    base = evaluate_stratification_anomaly(surf, mid, bot)
    if not base.get("valid"):
        return {
            "valid": False,
            "risk_level": "CHUA_DO",
            "flags": [],
            "delta_t_surf_bot": 0.0,
            "delta_do_surf_bot": 0.0,
            "delta_ph_surf_bot": 0.0,
            "explanation": "Chưa đủ dữ liệu đo 3 tầng (0.3 m - 1.8 m) để phân tích phân tầng.",
        }

    s_t = _finite(surf.get("t", surf.get("temp")), 0.0)
    b_t = _finite(bot.get("t", bot.get("temp")), 0.0)
    s_do = _finite(surf.get("do", surf.get("do_mgl")), 0.0)
    b_do = _finite(bot.get("do", bot.get("do_mgl")), 0.0)
    s_ph = _finite(surf.get("ph"), 0.0)
    b_ph = _finite(bot.get("ph"), 0.0)

    dt_surf_bot = round(s_t - b_t, 2)
    ddo_surf_bot = round(s_do - b_do, 2)
    dph_surf_bot = round(s_ph - b_ph, 2)

    flags = []
    notes = []
    if abs(dt_surf_bot) >= 2.0 or base.get("thermal_inversion"):
        flags.append("PHAN_TANG_NHIET")
        notes.append(f"Chênh lệch nhiệt độ mặt–đáy {dt_surf_bot:+.1f}°C")
    if base.get("benthic_hypoxia") or (0.05 < b_do < 4.0):
        flags.append("THIEU_OXY_DAY")
        notes.append(f"DO tầng đáy thấp ({b_do:.2f} mg/L < 4.0 mg/L)")
    if ddo_surf_bot >= 2.5 and abs(dt_surf_bot) >= 2.0:
        flags.append("NGUY_CO_DAO_NUOC")
        notes.append("Cảnh báo nguy cơ đảo nước đột ngột khi có mưa đầu mùa")

    if "NGUY_CO_DAO_NUOC" in flags or (0.05 < b_do < 3.0):
        level = "NGUY_HIEM"
    elif flags:
        level = "CANH_BAO"
    else:
        level = "BINH_THUONG"

    return {
        "valid": True,
        "risk_level": level,
        "flags": flags,
        "delta_t_surf_bot": dt_surf_bot,
        "delta_do_surf_bot": ddo_surf_bot,
        "delta_ph_surf_bot": dph_surf_bot,
        "surface_do": round(s_do, 2),
        "bottom_do": round(b_do, 2),
        "explanation": "; ".join(notes) if notes else "Cột nước đối lưu đều giữa tầng mặt và tầng đáy.",
    }


def _extract_ts_sec(row: dict, idx: int, default_step_s: float = 60.0) -> float:
    """Extract numeric timestamp in seconds from row or assign monotonic step."""
    for k in ("ts", "timestamp", "epoch"):
        if k in row and row[k] is not None:
            v = safe_float(row[k], -1.0)
            if v > 0:
                return v
    t_str = str(row.get("time") or "").strip()
    if t_str:
        for fmt in ("%Y-%m-%d %H:%M:%S", "%Y/%m/%d %H:%M:%S", "%H:%M:%S"):
            try:
                parsed = dt.datetime.strptime(t_str, fmt)
                if fmt == "%H:%M:%S":
                    today = dt.date.today()
                    parsed = dt.datetime.combine(today, parsed.time())
                return parsed.timestamp()
            except ValueError:
                continue
    return float(idx) * default_step_s


def _normalize_ts_series(rows: list, default_step_s: float = 60.0) -> list:
    """Extract timestamps and adjust midnight rollover for %H:%M:%S series."""
    ts_list = [_extract_ts_sec(r, i, default_step_s=default_step_s) for i, r in enumerate(rows)]
    if len(ts_list) <= 1:
        return ts_list
    rollover_offset = 0.0
    normalized = [ts_list[0]]
    for i in range(1, len(ts_list)):
        cur = ts_list[i] + rollover_offset
        if cur < normalized[-1] and (normalized[-1] - cur) >= 43200.0:
            # Handle 23:59 -> 00:00 midnight rollover when date is omitted.
            rollover_offset += 86400.0
            cur = ts_list[i] + rollover_offset
        normalized.append(cur)
    return normalized


def evaluate_flood_risk(history: list, rain_mm_h: float = 0.0) -> dict:
    """Estimate localized urban canal flood / runoff risk from turbidity, level shift & rain."""
    rain = max(0.0, _finite(rain_mm_h, 0.0))
    rows = [r for r in (history or []) if isinstance(r, dict)]
    if len(rows) < 2 and rain <= 0.0:
        return {
            "level": "BINH_THUONG",
            "score": 0,
            "d_ntu_per_min": 0.0,
            "d_level_cm_per_min": 0.0,
            "rain_mm_h": rain,
            "reason": "Chưa ghi nhận dấu hiệu nước dâng hay đục đột biến.",
        }

    d_ntu_min = 0.0
    d_lvl_min = 0.0
    if len(rows) >= 2:
        window = rows[-min(len(rows), 10):]
        ts_norm = _normalize_ts_series(window, default_step_s=60.0)
        t0 = ts_norm[0]
        t1 = ts_norm[-1]
        if t1 > t0:
            dt_min = max(0.25, (t1 - t0) / 60.0)
            ntu0 = _finite(window[0].get("ntu"), 0.0)
            ntu1 = _finite(window[-1].get("ntu"), 0.0)
            d_ntu_min = (ntu1 - ntu0) / dt_min

            def _level_cm(r):
                if r.get("level_cm") is not None:
                    return _finite(r.get("level_cm"), 0.0)
                if r.get("alt") is not None:
                    return _finite(r.get("alt"), 0.0) * 100.0
                return _finite(r.get("depth", r.get("dep")), 0.0) * 100.0

            lvl0 = _level_cm(window[0])
            lvl1 = _level_cm(window[-1])
            d_lvl_min = (lvl1 - lvl0) / dt_min

    score = 0
    reasons = []
    if d_ntu_min >= 12.0:
        score += 35
        reasons.append(f"Độ đục tăng nhanh (+{d_ntu_min:.1f} NTU/phút do nước chảy tràn cuốn bùn rác)")
    elif d_ntu_min >= 5.0:
        score += 18
        reasons.append(f"Độ đục tăng (+{d_ntu_min:.1f} NTU/phút)")

    if d_lvl_min >= 3.0:
        score += 45
        reasons.append(f"Mực nước dâng nhanh (+{d_lvl_min:.1f} cm/phút)")
    elif d_lvl_min >= 1.0:
        score += 22
        reasons.append(f"Mực nước tăng (+{d_lvl_min:.1f} cm/phút)")

    if rain >= 30.0:
        score += 30
        reasons.append(f"Mưa lớn khu vực ({rain:.0f} mm/h)")
    elif rain >= 10.0:
        score += 15
        reasons.append(f"Mưa vừa ({rain:.0f} mm/h)")

    score = min(100, score)
    if score >= 65:
        level = "NGUY_HIEM_NGAP"
    elif score >= 30:
        level = "CANH_BAO_CAP_1"
    else:
        level = "BINH_THUONG"

    return {
        "level": level,
        "score": int(score),
        "d_ntu_per_min": round(d_ntu_min, 2),
        "d_level_cm_per_min": round(d_lvl_min, 2),
        "rain_mm_h": round(rain, 1),
        "reason": "; ".join(reasons) if reasons else "Mực nước và độ đục kênh ổn định.",
    }


def _median(vals: list) -> float:
    s = sorted(vals)
    n = len(s)
    mid = n // 2
    return float(s[mid]) if (n % 2 == 1) else 0.5 * (s[mid - 1] + s[mid])


def detect_multivariate_anomaly(current: dict, history: list) -> dict:
    """Robust Median + MAD multivariate anomaly detector across 5 core water metrics."""
    rows = [r for r in (history or []) if isinstance(r, dict)]
    if not isinstance(current, dict) or len(rows) < 6:
        return {
            "ready": False,
            "is_anomaly": False,
            "composite_score": 0.0,
            "per_feature_z": {},
            "top_drivers": [],
            "explanation": "Cần tối thiểu 6 mẫu lịch sử để dựng nền tảng phát hiện bất thường đa biến.",
        }

    features = [
        ("ph", "pH", 0.15),
        ("temp", "Nhiệt độ (°C)", 0.4),
        ("ntu", "Độ đục (NTU)", 3.0),
        ("tds", "TDS (ppm)", 20.0),
        ("do", "DO (mg/L)", 0.25),
    ]
    z_map = {}
    drivers = []
    sq_sum = 0.0
    used = 0

    for key, label, min_scale in features:
        series = [_finite(r.get(key, r.get("t") if key == "temp" else None), None) for r in rows[-60:]]
        series = [v for v in series if v is not None]
        cur_val = _finite(current.get(key, current.get("t") if key == "temp" else None), None)
        if len(series) < 6 or cur_val is None:
            continue
        med = _median(series)
        mad = _median([abs(v - med) for v in series])
        scale = max(min_scale, 1.4826 * mad)
        z = round(abs(cur_val - med) / scale, 2)
        z_map[key] = z
        sq_sum += z * z
        used += 1
        if z >= 3.0:
            direction = "tăng đột biến" if cur_val > med else "giảm đột biến"
            drivers.append(f"{label} {direction} (hiện {cur_val:.2f} so với nền {med:.2f}, Z={z:.1f})")

    composite = round(math.sqrt(sq_sum / max(1, used)), 2)
    is_anom = (len(drivers) > 0) or (composite >= 2.8)
    return {
        "ready": True,
        "is_anomaly": is_anom,
        "composite_score": composite,
        "per_feature_z": z_map,
        "top_drivers": drivers,
        "explanation": "; ".join(drivers) if drivers else "Chuỗi 5 chỉ tiêu biến thiên trong vùng nền bình thường.",
    }


def forecast_do_trend(history: list, critical_mgl: float = 3.5) -> dict:
    """Linear trend projection (+2h/+4h/+6h) for dissolved oxygen from recent history."""
    rows = [r for r in (history or []) if isinstance(r, dict) and r.get("do", r.get("do_mgl")) is not None]
    if len(rows) < 4:
        cur = _finite(rows[-1].get("do", rows[-1].get("do_mgl")), 0.0) if rows else 0.0
        return {
            "ready": False,
            "current_do": round(cur, 2),
            "slope_mgl_per_h": 0.0,
            "do_2h": round(cur, 2),
            "do_4h": round(cur, 2),
            "do_6h": round(cur, 2),
            "hours_to_critical": None,
            "trend": "CHUA_DU_MAU",
            "confidence": 0.0,
        }

    win = rows[-min(len(rows), 24):]
    ts_list = _normalize_ts_series(win, default_step_s=900.0)
    t0 = ts_list[0]
    xs = [(t - t0) / 3600.0 for t in ts_list]
    if xs[-1] <= 1e-4 or any(xs[i] <= xs[i - 1] for i in range(1, len(xs))):
        xs = [i * 0.25 for i in range(len(win))]
    ys = [_finite(r.get("do", r.get("do_mgl")), 0.0) for r in win]

    n = len(xs)
    mx = sum(xs) / n
    my = sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    syy = sum((y - my) ** 2 for y in ys)
    sxy = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    slope = (sxy / sxx) if sxx > 1e-9 else 0.0
    slope = max(-5.0, min(5.0, slope))
    cur_do = ys[-1]

    r2 = ((sxy ** 2) / (sxx * syy)) if (sxx > 1e-9 and syy > 1e-9) else 0.0
    confidence = 0.0 if (sxx <= 1e-9 or syy <= 1e-9) else round(max(0.15, min(0.98, r2 * (min(n, 16) / 16.0))), 2)

    do_2h = round(max(0.0, min(18.0, cur_do + slope * 2.0)), 2)
    do_4h = round(max(0.0, min(18.0, cur_do + slope * 4.0)), 2)
    do_6h = round(max(0.0, min(18.0, cur_do + slope * 6.0)), 2)

    hours_crit = None
    if slope < -0.05 and cur_do > critical_mgl:
        hours_crit = round((cur_do - critical_mgl) / abs(slope), 1)
    elif cur_do <= critical_mgl:
        hours_crit = 0.0

    if slope <= -0.25:
        trend = "GIAM_NHANH"
    elif slope <= -0.08:
        trend = "GIAM_NHE"
    elif slope >= 0.08:
        trend = "TANG"
    else:
        trend = "ON_DINH"

    return {
        "ready": True,
        "current_do": round(cur_do, 2),
        "slope_mgl_per_h": round(slope, 3),
        "do_2h": do_2h,
        "do_4h": do_4h,
        "do_6h": do_6h,
        "hours_to_critical": hours_crit,
        "trend": trend,
        "r2": round(r2, 4),
        "confidence": confidence,
    }


def build_explainable_advisory(
    sample: dict,
    history: list,
    profile: dict = None,
    rain_mm_h: float = 0.0,
    cam_ai: dict = None,
) -> dict:
    """Combine VN_WQI, QCVN 08 rule fallback, stratification, flood, AI anomaly & ESP32-CAM Vision AI."""
    sample = sample if isinstance(sample, dict) else {}
    ph = _finite(sample.get("ph"), 0.0)
    tds = _finite(sample.get("tds"), 0.0)
    ntu = _finite(sample.get("ntu"), 0.0)
    temp = _finite(sample.get("temp"), 0.0)
    do_v = _finite(sample.get("do"), 0.0)
    adf = safe_int(sample.get("adf"), 0)

    quality = classify_sample_quality(sample)
    has_do_hw = bool(sample.get("has_do_hw")) or bool(sample.get("is_demo"))
    do_for_qcvn = do_v if has_do_hw else 0.0
    do_source_note = "DO cảm biến phần cứng" if has_do_hw else "DO_sat_ref (tham chiếu bão hòa Henry)"
    qcvn_label = evaluate_qcvn_status(ph, tds, ntu, temp, do_for_qcvn, adf=adf)
    vn_wqi = calc_vn_wqi(ph, do_v, ntu, tds, temp)

    prf = profile if isinstance(profile, dict) else sample.get("prf", {})
    strat = analyze_stratification_risk(
        prf.get("s", {}) if isinstance(prf, dict) else {},
        prf.get("m", {}) if isinstance(prf, dict) else {},
        prf.get("b", {}) if isinstance(prf, dict) else {},
    )
    flood = evaluate_flood_risk(history, rain_mm_h=rain_mm_h)
    anomaly = detect_multivariate_anomaly(sample, history)
    do_forecast = forecast_do_trend(history) if has_do_hw else {"ready": False, "hours_to_critical": None, "note": do_source_note}

    alerts = []
    actions = []
    fallback_active = False

    if quality["flag"] == "FAULT":
        fallback_active = True
        alerts.append({
            "code": "SENSOR_FAULT",
            "level": "CRITICAL",
            "title": "Lỗi cảm biến hoặc hở mạch dây đầu dò",
            "detail": "; ".join(quality["reasons"]),
        })
        actions.append("Kiểm tra giắc cắm trong giếng tời, rửa sạch đầu dò pH/TDS bằng nước cất trước khi đo lại.")

    if "MỨC D" in qcvn_label or "MỨC C" in qcvn_label:
        alerts.append({
            "code": "QCVN08_VIOLATION",
            "level": "CRITICAL" if "MỨC D" in qcvn_label else "WARN",
            "title": qcvn_label,
            "detail": f"pH={ph:.2f}, DO={do_v:.2f} mg/L, NTU={ntu:.1f}, TDS={tds:.0f} ppm",
        })
        if tds >= 800.0 or (ph > 0.1 and (ph < 5.5 or ph > 9.0)):
            actions.append("Tạm ngưng bơm nước tưới cây ăn trái; xử lý trung hòa pH hoặc chọn nguồn nước sạch hơn.")

    if strat["valid"] and strat["risk_level"] in ("CANH_BAO", "NGUY_HIEM"):
        alerts.append({
            "code": "STRATIFICATION_RISK",
            "level": "CRITICAL" if strat["risk_level"] == "NGUY_HIEM" else "WARN",
            "title": f"Phân tầng nước 3 tầng ({strat['risk_level']})",
            "detail": strat["explanation"],
        })
        actions.append("Bật ngay quạt nước / máy sục khí đáy để phá phân tầng nhiệt và tăng oxy tầng 1.8 m.")

    if do_forecast["ready"] and do_forecast["hours_to_critical"] is not None and do_forecast["hours_to_critical"] <= 4.0:
        alerts.append({
            "code": "DO_FORECAST_LOW",
            "level": "CRITICAL" if do_forecast["hours_to_critical"] <= 1.5 else "WARN",
            "title": f"Dự báo DO chạm ngưỡng nguy hiểm sau {do_forecast['hours_to_critical']:.1f} giờ",
            "detail": f"Tốc độ tụt DO {do_forecast['slope_mgl_per_h']:.2f} mg/L/h (dự báo +4h còn {do_forecast['do_4h']:.2f} mg/L).",
        })
        actions.append("Chuẩn bị máy phát/quạt sục khí ban đêm trước khi DO xuống dưới 3.5 mg/L.")

    if flood["level"] != "BINH_THUONG":
        alerts.append({
            "code": "FLOOD_RISK",
            "level": "CRITICAL" if flood["level"] == "NGUY_HIEM_NGAP" else "WARN",
            "title": f"Cảnh báo ngập cục bộ / nước chảy tràn ({flood['level']})",
            "detail": flood["reason"],
        })
        actions.append("Thu lồng cảm biến về gốc CT2, dừng thử nghiệm ở vùng dòng chảy mạnh và kích hoạt RTH về bờ.")

    if anomaly["ready"] and anomaly["is_anomaly"]:
        alerts.append({
            "code": "MULTIVARIATE_ANOMALY",
            "level": "WARN",
            "title": f"Phát hiện biến động đa biến bất thường (Z={anomaly['composite_score']:.2f})",
            "detail": anomaly["explanation"],
        })
        actions.append("Đối chiếu thêm camera trực tiếp trên mặt nước để loại trừ bọt khí, rác mắc hoặc xả thải đột ngột.")

    raw_cam = cam_ai if isinstance(cam_ai, dict) else sample.get("cam_ai")
    vis = raw_cam if isinstance(raw_cam, dict) else {}
    vis_ok = bool(vis.get("ok"))
    oil_pct = safe_int(vis.get("oil_pct"), 0, 0, 100)
    algae_pct = safe_int(vis.get("algae_pct"), 0, 0, 100)
    mud_pct = safe_int(vis.get("mud_pct"), 0, 0, 100)
    debris_pct = safe_int(vis.get("debris_pct"), 0, 0, 100)
    bright_pct = safe_int(vis.get("bright_pct"), 0, 0, 100)
    vis_correlations = []

    if vis_ok:
        if oil_pct >= 25:
            vis_correlations.append("SURFACE_OIL_SLICK")
            alerts.append({
                "code": "SURFACE_OIL_SLICK",
                "level": "CRITICAL",
                "title": "Phát hiện váng dầu bề mặt qua ESP32-CAM AI — tạm dừng bơm lấy mẫu",
                "detail": f"CAM AI phát hiện váng dầu {oil_pct}% (lớp {vis.get('label', 'VANG DAU/RAC')}).",
            })
            actions.append("Tạm dừng bơm lấy mẫu nước ngay lập tức để tránh váng dầu làm bẩn điện cực pH/DO.")

        if algae_pct >= 35 or (algae_pct >= 20 and ph > 8.5):
            vis_correlations.append("ALGAE_BLOOM_CORRELATED")
            alerts.append({
                "code": "ALGAE_BLOOM_CORRELATED",
                "level": "CRITICAL" if (algae_pct >= 35 and ph > 8.5) else "WARN",
                "title": "Nguy cơ tảo nở hoa liên hợp (ESP32-CAM AI + Thủy văn)",
                "detail": f"Tảo bề mặt {algae_pct}% kết hợp pH={ph:.2f}, DO={do_v:.2f} mg/L.",
            })
            actions.append("Bật sục khí tăng cường ban đêm và kiểm tra mật độ tảo lam tại tầng mặt.")

        if debris_pct >= 35:
            vis_correlations.append("SURFACE_DEBRIS_FOULING")
            alerts.append({
                "code": "SURFACE_DEBRIS_FOULING",
                "level": "WARN",
                "title": "Rác/bèo nổi mật độ cao quanh phao (ESP32-CAM AI)",
                "detail": f"Rác bề mặt {debris_pct}% có nguy cơ quấn chân vịt — khuyến nghị gửi CMD:0,90,40 đảo chiều gỡ rác.",
            })
            actions.append("Kích hoạt lệnh gỡ rác chân vịt CMD:0,90,40 hoặc điều hướng né vùng bèo rác.")

        if ntu > 50.0 and mud_pct >= 40:
            vis_correlations.append("SILT_RUNOFF_CONFIRMED")
            alerts.append({
                "code": "SILT_RUNOFF_CONFIRMED",
                "level": "WARN",
                "title": "Xác nhận dòng phù sa / bùn đục chảy tràn (NTU + CAM AI)",
                "detail": f"Độ đục {ntu:.1f} NTU trùng khớp màu bùn {mud_pct}% trên mặt nước.",
            })
        elif ntu > 50.0 and algae_pct < 10 and mud_pct < 10 and debris_pct < 10:
            vis_correlations.append("POSSIBLE_PROBE_FOULING_OR_BUBBLES")
            alerts.append({
                "code": "POSSIBLE_PROBE_FOULING_OR_BUBBLES",
                "level": "WARN",
                "title": "Nghi ngờ bọt khí hoặc bám bẩn đầu dò NTU",
                "detail": f"NTU đo {ntu:.1f} cao nhưng mặt nước qua CAM AI sạch (tảo {algae_pct}%, bùn {mud_pct}%, rác {debris_pct}%).",
            })
            actions.append("Thực hiện sục rửa đầu dò (clean=1) để loại trừ bọt khí hoặc cặn bám quang học.")

    vision_summary = {
        "ok": vis_ok,
        "class_id": safe_int(vis.get("class_id"), 0),
        "label": str(vis.get("label") or ("NUOC SACH" if vis_ok else "CHUA_CO")),
        "algae_pct": algae_pct,
        "mud_pct": mud_pct,
        "oil_pct": oil_pct,
        "debris_pct": debris_pct,
        "bright_pct": bright_pct,
        "anomaly": bool(vis.get("anomaly", False)),
        "correlations": vis_correlations,
    }

    if not actions:
        actions.append("Nguồn nước đang ở trạng thái ổn định; duy trì lịch đo định kỳ sáng sớm và đầu chiều.")

    levels = [a["level"] for a in alerts]
    if "CRITICAL" in levels:
        severity = "CRITICAL"
    elif "WARN" in levels:
        severity = "WARN"
    else:
        severity = "OK"

    return {
        "severity": severity,
        "fallback_active": fallback_active,
        "has_do_hw": has_do_hw,
        "do_source": do_source_note,
        "quality": quality,
        "qcvn_label": qcvn_label,
        "vn_wqi": vn_wqi,
        "stratification": strat,
        "flood": flood,
        "anomaly": anomaly,
        "do_forecast": do_forecast,
        "vision_ai": vision_summary,
        "alerts": alerts,
        "actions": actions,
    }


class ShowcaseSimulator:
    """Isolated KHKT showcase simulator generating tagged demo telemetry & replay tracks."""

    def __init__(self):
        self._lock = threading.RLock()
        self.scenario = "off"
        self.step = 0
        self.rain_mm_h = 0.0

    def set_scenario(self, scenario: str, rain_mm_h: float = None) -> dict:
        sc = (scenario or "off").strip().lower()
        if sc not in VALID_SHOWCASE_SCENARIOS:
            raise ValueError(f"Kịch bản mô phỏng không hợp lệ: {scenario}")
        with self._lock:
            self.scenario = sc
            self.step = 0
            if rain_mm_h is not None:
                self.rain_mm_h = max(0.0, _finite(rain_mm_h, 0.0))
            elif sc == "urban_canal_flood":
                self.rain_mm_h = 42.0
            else:
                self.rain_mm_h = 0.0
            return self.get_state()

    def is_active(self) -> bool:
        with self._lock:
            return self.scenario != "off"

    def get_state(self) -> dict:
        with self._lock:
            active = self.scenario != "off"
            return {
                "active": active,
                "scenario": self.scenario,
                "rain_mm_h": self.rain_mm_h,
                "is_demo": active,
                "demo_banner": DEMO_BANNER_VI if active else "",
                "available_scenarios": list(VALID_SHOWCASE_SCENARIOS),
            }

    def generate_replay_track(self, n_points: int = 30) -> list:
        """Generate a clean synthetic track clearly tagged is_demo=True for showcase/replay."""
        n = max(8, min(120, safe_int(n_points, 30)))
        with self._lock:
            sc = self.scenario if self.scenario != "off" else "song_may_turnover"
        step_sec = 35 if sc == "urban_canal_flood" else 120
        base_dt = dt.datetime.now() - dt.timedelta(seconds=n * step_sec)
        base_lat, base_lng = 10.97420, 106.99240
        points = []
        for i in range(n):
            frac = i / max(1, n - 1)
            lat = round(base_lat + 0.00075 * math.sin(frac * math.pi * 1.5), 6)
            lng = round(base_lng + 0.00095 * frac, 6)
            ts_dt = base_dt + dt.timedelta(seconds=i * step_sec)
            if sc == "urban_canal_flood":
                ph = round(6.55 - 0.35 * frac, 2)
                ntu = round(22.0 + 115.0 * frac, 1)
                tds = round(410.0 + 290.0 * frac, 1)
                temp = round(27.8 - 1.1 * frac, 1)
                do_surf = round(5.6 - 1.3 * frac, 2)
                do_mid = round(4.9 - 1.2 * frac, 2)
                do_bot = round(4.1 - 1.1 * frac, 2)
                lvl_cm = round(85.0 + 58.0 * frac, 1)
            elif sc == "healthy_pond":
                ph = round(7.25 + 0.08 * math.sin(i * 0.4), 2)
                ntu = round(6.5 + 1.5 * math.sin(i * 0.3), 1)
                tds = round(235.0 + 10.0 * math.cos(i * 0.2), 1)
                temp = round(28.4 + 0.2 * math.sin(i * 0.2), 1)
                do_surf = round(6.95 + 0.15 * math.sin(i * 0.3), 2)
                do_mid = round(6.35 + 0.12 * math.sin(i * 0.3), 2)
                do_bot = round(5.65 + 0.12 * math.sin(i * 0.3), 2)
                lvl_cm = 180.0
            else:  # song_may_turnover
                ph = round(7.35 - 0.55 * frac, 2)
                ntu = round(14.0 + 24.0 * frac, 1)
                tds = round(310.0 + 95.0 * frac, 1)
                temp = round(31.2 - 3.4 * frac, 1)
                do_surf = round(6.6 - 0.7 * frac, 2)
                do_mid = round(4.8 - 1.0 * frac, 2)
                do_bot = round(3.9 - 1.75 * frac, 2)
                lvl_cm = 195.0

            wqi_info = calc_vn_wqi(ph, do_bot if sc == "song_may_turnover" else do_surf, ntu, tds, temp)
            points.append({
                "seq": i + 1,
                "time": ts_dt.strftime("%Y-%m-%d %H:%M:%S"),
                "ts": round(ts_dt.timestamp(), 2),
                "lat": lat,
                "lng": lng,
                "ph": ph,
                "temp": temp,
                "ntu": ntu,
                "tds": tds,
                "ec": round(tds * 2.0, 1),
                "do": do_bot if sc == "song_may_turnover" else do_surf,
                "depth": round([0.3, 1.0, 1.8][i % 3], 2),
                "level_cm": lvl_cm,
                "bat": round(12.25 - 0.25 * frac, 2),
                "amp": round(1.8 + 0.4 * (i % 3), 2),
                "wqi": wqi_info["wqi"],
                "is_demo": True,
                "prf": {
                    "s": {"v": True, "ph": round(ph + 0.15, 2), "t": round(temp + 1.4, 1), "do": do_surf},
                    "m": {"v": True, "ph": ph, "t": round(temp + 0.2, 1), "do": do_mid},
                    "b": {"v": True, "ph": round(ph - 0.25, 2), "t": round(temp - 1.3, 1), "do": do_bot},
                },
            })
        return points

    def generate_snapshot(self) -> dict:
        """Return latest simulated snapshot + full history for showcase mode."""
        with self._lock:
            pts = self.generate_replay_track(30)
            self.step = (self.step + 1) % len(pts)
            cur = dict(pts[-1])
            cur["online"] = True
            cur["is_demo"] = True
            cur["demo_banner"] = DEMO_BANNER_VI
            cur["scenario"] = self.scenario
            cur["adf"] = 0
            cur["hwm"] = 0x3FFF
            return {"sample": cur, "history": pts, "rain_mm_h": self.rain_mm_h}


def build_geojson_export(rows: list, is_demo: bool = False) -> dict:
    """Build valid GeoJSON FeatureCollection containing survey track LineString & Point samples."""
    features = []
    coords = []
    for idx, row in enumerate(rows or []):
        if not isinstance(row, dict):
            continue
        lat = _finite(row.get("lat"), 0.0)
        lng = _finite(row.get("lng"), 0.0)
        if abs(lat) < 0.001 and abs(lng) < 0.001:
            continue
        coords.append([lng, lat])
        features.append({
            "type": "Feature",
            "geometry": {"type": "Point", "coordinates": [lng, lat]},
            "properties": {
                "seq": safe_int(row.get("seq"), idx + 1),
                "time": str(row.get("time") or ""),
                "ph": _finite(row.get("ph"), 0.0),
                "do": _finite(row.get("do"), 0.0),
                "tds": _finite(row.get("tds"), 0.0),
                "ntu": _finite(row.get("ntu"), 0.0),
                "temp": _finite(row.get("temp"), 0.0),
                "depth": _finite(row.get("depth", row.get("dep")), 0.0),
                "wqi": safe_int(row.get("wqi"), 0),
                "is_demo": bool(is_demo or row.get("is_demo")),
            },
        })
    if len(coords) >= 2:
        features.insert(0, {
            "type": "Feature",
            "geometry": {"type": "LineString", "coordinates": coords},
            "properties": {
                "name": "Hành trình khảo sát ChemStation AI",
                "point_count": len(coords),
                "is_demo": bool(is_demo),
            },
        })
    return {"type": "FeatureCollection", "features": features}


def build_kml_export(rows: list, title: str = "ChemStation AI Track") -> bytes:
    """Build Google Earth compatible KML document from GPS telemetry rows."""
    safe_title = saxutils.escape(_sanitize_cell_text(title, 80))
    coords_xml = []
    placemarks = []
    for idx, row in enumerate(rows or []):
        if not isinstance(row, dict):
            continue
        lat = _finite(row.get("lat"), 0.0)
        lng = _finite(row.get("lng"), 0.0)
        if abs(lat) < 0.001 and abs(lng) < 0.001:
            continue
        coords_xml.append(f"{lng:.6f},{lat:.6f},0")
        if idx == 0 or idx == len(rows) - 1 or (idx % 5 == 0):
            desc = (
                f"Time: {row.get('time', '')} | pH={_finite(row.get('ph')):.2f} | "
                f"DO={_finite(row.get('do')):.2f} mg/L | NTU={_finite(row.get('ntu')):.1f}"
            )
            placemarks.append(
                f"    <Placemark><name>#{safe_int(row.get('seq'), idx + 1)}</name>"
                f"<description>{saxutils.escape(desc)}</description>"
                f"<Point><coordinates>{lng:.6f},{lat:.6f},0</coordinates></Point></Placemark>"
            )

    line_xml = ""
    if len(coords_xml) >= 2:
        line_xml = (
            "    <Placemark><name>Hành trình phao</name>"
            "<LineString><tessellate>1</tessellate><coordinates>"
            + " ".join(coords_xml)
            + "</coordinates></LineString></Placemark>\n"
        )

    kml = (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<kml xmlns="http://www.opengis.net/kml/2.2">\n'
        "  <Document>\n"
        f"    <name>{safe_title}</name>\n"
        f"{line_xml}"
        + "\n".join(placemarks)
        + "\n  </Document>\n</kml>\n"
    )
    return kml.encode("utf-8")


def build_xlsx_report_bytes(rows: list, advisory: dict, notes: list, is_demo: bool = False) -> bytes:
    """Build multi-sheet Excel .xlsx survey report using openpyxl with formula safety."""
    import openpyxl

    wb = openpyxl.Workbook()
    ws_sum = wb.active
    ws_sum.title = "Tong_Quan_VN_WQI"

    adv = advisory if isinstance(advisory, dict) else {}
    vn_wqi = adv.get("vn_wqi", {})
    strat = adv.get("stratification", {})
    flood = adv.get("flood", {})
    do_fc = adv.get("do_forecast", {})

    summary_rows = [
        ["Hệ thống", "ChemStation AI — Báo cáo khảo sát chất lượng nước 3 tầng"],
        ["Thời gian xuất", dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")],
        ["Chế độ dữ liệu", DEMO_BANNER_VI if is_demo else "Dữ liệu đo trực tiếp / Lưu đệm"],
        ["Chỉ số VN_WQI", f"{vn_wqi.get('wqi', 0)} ({vn_wqi.get('grade', '--')})"],
        ["Phân loại QCVN 08:2023", _sanitize_cell_text(adv.get("qcvn_label", "--"), 120)],
        ["Chất lượng mẫu", _sanitize_cell_text(adv.get("quality", {}).get("flag", "--"), 32)],
        ["Nguy cơ phân tầng", _sanitize_cell_text(strat.get("risk_level", "--"), 40)],
        ["Cảnh báo ngập cục bộ", _sanitize_cell_text(flood.get("level", "--"), 40)],
        ["Dự báo DO (+4h)", f"{do_fc.get('do_4h', 0)} mg/L ({do_fc.get('trend', '--')})"],
        ["Khuyến nghị thực tế", _sanitize_cell_text(" | ".join(adv.get("actions", [])), 300)],
    ]
    for r in summary_rows:
        ws_sum.append([_sanitize_cell_text(c, 300) for c in r])

    ws_data = wb.create_sheet("Du_Lieu_Do")
    ws_data.append(["STT", "Thời gian", "pH", "DO (mg/L)", "TDS (ppm)", "NTU", "Nhiệt (°C)", "Độ sâu (m)", "WQI", "Lat", "Lng", "Demo"])
    for idx, row in enumerate(rows or []):
        if not isinstance(row, dict):
            continue
        ws_data.append([
            safe_int(row.get("seq"), idx + 1),
            _sanitize_cell_text(row.get("time", ""), 32),
            round(_finite(row.get("ph"), 0.0), 2),
            round(_finite(row.get("do"), 0.0), 2),
            round(_finite(row.get("tds"), 0.0), 1),
            round(_finite(row.get("ntu"), 0.0), 1),
            round(_finite(row.get("temp"), 0.0), 1),
            round(_finite(row.get("depth", row.get("dep")), 0.0), 2),
            safe_int(row.get("wqi"), 0),
            round(_finite(row.get("lat"), 0.0), 6),
            round(_finite(row.get("lng"), 0.0), 6),
            "DEMO" if (is_demo or row.get("is_demo")) else "LIVE",
        ])

    ws_strat = wb.create_sheet("Phan_Tang_3_Tang")
    ws_strat.append(["Thời gian", "Tầng mặt DO", "Tầng giữa DO", "Tầng đáy DO", "Tầng mặt (°C)", "Tầng đáy (°C)"])
    for row in rows or []:
        prf = row.get("prf") if isinstance(row, dict) else None
        if isinstance(prf, dict) and (prf.get("s", {}).get("v") or prf.get("b", {}).get("v")):
            ws_strat.append([
                _sanitize_cell_text(row.get("time", ""), 32),
                round(_finite(prf.get("s", {}).get("do"), 0.0), 2),
                round(_finite(prf.get("m", {}).get("do"), 0.0), 2),
                round(_finite(prf.get("b", {}).get("do"), 0.0), 2),
                round(_finite(prf.get("s", {}).get("t"), 0.0), 1),
                round(_finite(prf.get("b", {}).get("t"), 0.0), 1),
            ])

    ws_notes = wb.create_sheet("Ghi_Chu_Hien_Truong")
    ws_notes.append(["Thời gian", "Địa điểm", "Thời tiết", "Màu nước", "Tình trạng cá/môi trường", "Ghi chú", "Lat", "Lng"])
    for n in notes or []:
        sn = sanitize_field_note(n)
        ws_notes.append([
            sn["time"], sn["site"], sn["weather"], sn["water_color"],
            sn["fish_status"], sn["note"], sn["lat"], sn["lng"],
        ])

    bio = io.BytesIO()
    wb.save(bio)
    return bio.getvalue()


def build_printable_html_report(rows: list, advisory: dict, notes: list, is_demo: bool = False) -> str:
    """Build printable HTML report (Save as PDF) with strict HTML escaping."""
    adv = advisory if isinstance(advisory, dict) else {}
    vn = adv.get("vn_wqi", {})
    strat = adv.get("stratification", {})
    flood = adv.get("flood", {})
    do_fc = adv.get("do_forecast", {})
    e = html.escape

    banner_html = (
        f'<div class="demo-banner">{e(DEMO_BANNER_VI)}</div>'
        if is_demo else ""
    )

    alerts_html = "".join(
        f'<li><strong>[{e(str(a.get("level", "INFO")))}] {e(str(a.get("title", "")))}:</strong> '
        f'{e(str(a.get("detail", "")))}</li>'
        for a in adv.get("alerts", [])
    ) or "<li>Không có cảnh báo bất thường.</li>"

    actions_html = "".join(
        f"<li>{e(str(act))}</li>" for act in adv.get("actions", [])
    ) or "<li>Tiếp tục theo dõi định kỳ.</li>"

    rows_html = "".join(
        "<tr>"
        f"<td>{safe_int(r.get('seq'), idx + 1)}</td>"
        f"<td>{e(str(r.get('time', '')))}</td>"
        f"<td>{_finite(r.get('ph')):.2f}</td>"
        f"<td>{_finite(r.get('do')):.2f}</td>"
        f"<td>{_finite(r.get('tds')):.0f}</td>"
        f"<td>{_finite(r.get('ntu')):.1f}</td>"
        f"<td>{_finite(r.get('temp')):.1f}</td>"
        f"<td>{_finite(r.get('depth', r.get('dep'))):.2f}</td>"
        f"<td>{safe_int(r.get('wqi'), 0)}</td>"
        "</tr>"
        for idx, r in enumerate((rows or [])[-25:])
        if isinstance(r, dict)
    ) or '<tr><td colspan="9">Chưa có mẫu dữ liệu đo.</td></tr>'

    notes_html = "".join(
        "<tr>"
        f"<td>{e(sn['time'])}</td><td>{e(sn['site'])}</td><td>{e(sn['weather'])}</td>"
        f"<td>{e(sn['water_color'])}</td><td>{e(sn['fish_status'])}</td><td>{e(sn['note'])}</td>"
        "</tr>"
        for sn in (sanitize_field_note(n) for n in (notes or [])[-15:])
    ) or '<tr><td colspan="6">Chưa có ghi chú hiện trường.</td></tr>'

    return f"""<!DOCTYPE html>
<html lang="vi">
<head>
  <meta charset="utf-8">
  <title>Báo Cáo Thực Địa ChemStation AI</title>
  <style>
    body {{ font-family: "Times New Roman", serif; color: #111; margin: 24px; line-height: 1.4; }}
    h1, h2 {{ color: #1b365d; margin-bottom: 6px; }}
    .demo-banner {{ background: #fef3c7; border: 2px solid #d97706; color: #92400e; padding: 10px; font-weight: bold; text-align: center; margin-bottom: 14px; }}
    .grid {{ display: grid; grid-template-columns: repeat(3, 1fr); gap: 10px; margin: 12px 0; }}
    .card {{ border: 1px solid #888; padding: 8px 10px; border-radius: 4px; }}
    table {{ width: 100%; border-collapse: collapse; margin: 10px 0 18px; font-size: 13px; }}
    th, td {{ border: 1px solid #666; padding: 5px 6px; text-align: center; }}
    th {{ background: #ededed; }}
    @media print {{ .no-print {{ display: none; }} body {{ margin: 12mm; }} }}
  </style>
</head>
<body>
  <div class="no-print" style="text-align:right;margin-bottom:10px;">
    <button onclick="window.print()" style="padding:8px 14px;font-weight:bold;cursor:pointer;">In / Lưu PDF</button>
  </div>
  {banner_html}
  <h1>BÁO CÁO GIÁM SÁT CHẤT LƯỢNG NƯỚC ĐA TẦNG — CHEMSTATION AI</h1>
  <div>Thời điểm xuất: {e(dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S"))}</div>
  <div class="grid">
    <div class="card"><strong>VN_WQI:</strong> {safe_int(vn.get("wqi"), 0)} ({e(str(vn.get("grade", "--")))})</div>
    <div class="card"><strong>QCVN 08:2023:</strong> {e(str(adv.get("qcvn_label", "--")))}</div>
    <div class="card"><strong>Chất lượng mẫu:</strong> {e(str(adv.get("quality", {}).get("flag", "--")))}</div>
    <div class="card"><strong>Phân tầng 3 tầng:</strong> {e(str(strat.get("risk_level", "--")))}</div>
    <div class="card"><strong>Ngập cục bộ:</strong> {e(str(flood.get("level", "--")))}</div>
    <div class="card"><strong>Dự báo DO (+4h):</strong> {_finite(do_fc.get("do_4h")):.2f} mg/L</div>
  </div>
  <h2>1. Cảnh báo giải thích & Khuyến nghị thực tế</h2>
  <ul>{alerts_html}</ul>
  <ul>{actions_html}</ul>
  <h2>2. Bảng số liệu đo gần nhất (25 mẫu cuối)</h2>
  <table>
    <thead><tr><th>STT</th><th>Thời gian</th><th>pH</th><th>DO</th><th>TDS</th><th>NTU</th><th>Nhiệt</th><th>Độ sâu</th><th>WQI</th></tr></thead>
    <tbody>{rows_html}</tbody>
  </table>
  <h2>3. Ghi chú hiện trường</h2>
  <table>
    <thead><tr><th>Thời gian</th><th>Địa điểm</th><th>Thời tiết</th><th>Màu nước</th><th>Hiện trạng</th><th>Ghi chú</th></tr></thead>
    <tbody>{notes_html}</tbody>
  </table>
</body>
</html>
"""
