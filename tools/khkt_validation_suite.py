#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
KHKT Quantitative Validation & Experiment Analysis Suite for ChemStation AI USV.
Pure Python stdlib-only core (optional matplotlib export when installed).
"""

import argparse
import collections
import csv
import json
import math
import os
import sys

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if ROOT_DIR not in sys.path:
    sys.path.insert(0, ROOT_DIR)

from usv_protocol import estimate_virtual_do  # noqa: E402


TEMPLATE_SCHEMAS = {
    "01_virtual_do_validation.csv": [
        "timestamp", "temp_c", "tds_ppm", "ph", "ntu", "ref_do_mgl", "virtual_do_mgl",
    ],
    "02_rtca_raw_labeled.csv": [
        "seq", "timestamp", "sensor", "raw_val", "label",
    ],
    "03_ground_loop_3modes.csv": [
        "seq", "timestamp", "mode", "ph_mv", "ph_val", "tds_raw", "temp_c",
    ],
    "04_lora_rf_distance.csv": [
        "distance_m", "profile", "tx_count", "rx_count", "mean_rssi_dbm",
        "mean_snr_db", "payload_bytes", "duration_s", "lora_to_4g_switch_delay_ms",
    ],
    "05_water_vision_eval.csv": [
        "frame_id", "clarity", "lighting", "gt_person", "pred_person",
        "conf", "threshold_used", "e2e_latency_ms",
    ],
    "06_ina219_energy_profile.csv": [
        "component", "state", "voltage_v", "current_ma", "power_w", "duty_cycle",
    ],
}


class RtcaSensorGuard:
    """Python mirror of RtcaSensorGuard in include/usv_common.h."""

    def __init__(self):
        self.ring = []
        self.base_init = False
        self.baseline_ema = 0.0
        self.cum_score = 0.0
        self.streak = 0
        self.confirmed = False

    def push_and_evaluate(
        self, raw_val: float, inst_delta: float, cum_thresh: float, min_streak: int = 3
    ) -> float:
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
            self.cum_score = 0.0
            self.streak = 0
            self.confirmed = False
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


def _to_float(val, default=None):
    if val is None or val == "":
        return default
    try:
        f = float(val)
        return f if math.isfinite(f) else default
    except (TypeError, ValueError):
        return default


def _to_int(val, default=None):
    f = _to_float(val, None)
    if f is None:
        return default
    return int(round(f))


def _percentile(values, pct: float) -> float:
    if not values:
        return 0.0
    s = sorted(values)
    if len(s) == 1:
        return float(s[0])
    idx = (pct / 100.0) * (len(s) - 1)
    lo = int(math.floor(idx))
    hi = int(math.ceil(idx))
    if lo == hi:
        return float(s[lo])
    frac = idx - lo
    return float(s[lo] * (1.0 - frac) + s[hi] * frac)


def _mean_std(values):
    if not values:
        return 0.0, 0.0
    n = len(values)
    mean_v = sum(values) / n
    if n < 2:
        return mean_v, 0.0
    var = sum((x - mean_v) ** 2 for x in values) / (n - 1)
    return mean_v, math.sqrt(max(0.0, var))


def generate_templates(out_dir: str) -> list:
    """Create 6 header-only CSV experiment templates without fake field data."""
    os.makedirs(out_dir, exist_ok=True)
    created = []
    for fname, headers in TEMPLATE_SCHEMAS.items():
        path = os.path.join(out_dir, fname)
        with open(path, "w", encoding="utf-8", newline="") as fh:
            writer = csv.writer(fh)
            writer.writerow(headers)
        created.append(path)
    return created


def read_csv_rows(csv_path: str) -> list:
    with open(csv_path, "r", encoding="utf-8-sig", newline="") as fh:
        return list(csv.DictReader(fh))


def analyze_virtual_do(rows: list) -> dict:
    """Evaluate Virtual DO (Henry's Law) against optical DO reference measurements."""
    xs = []
    ys = []
    temps = []
    tdss = []
    for r in rows:
        ref_do = _to_float(r.get("ref_do_mgl"))
        if ref_do is None:
            continue
        t = _to_float(r.get("temp_c"), 0.0)
        tds = _to_float(r.get("tds_ppm"), 0.0)
        ph = _to_float(r.get("ph"), 7.0)
        ntu = _to_float(r.get("ntu"), 0.0)
        v_do = _to_float(r.get("virtual_do_mgl"))
        if v_do is None:
            v_do = estimate_virtual_do(t, tds, ph, ntu)
        xs.append(ref_do)
        ys.append(v_do)
        if _to_float(r.get("temp_c")) is not None:
            temps.append(t)
        if _to_float(r.get("tds_ppm")) is not None:
            tdss.append(tds)

    n = len(xs)
    if n == 0:
        return {
            "n": 0, "slope": 0.0, "intercept": 0.0, "r2": 0.0,
            "mae": 0.0, "rmse": 0.0, "bias": 0.0, "max_abs_err": 0.0,
            "temp_range": (0.0, 0.0), "tds_range": (0.0, 0.0),
        }

    mean_x = sum(xs) / n
    mean_y = sum(ys) / n
    sxx = sum((x - mean_x) ** 2 for x in xs)
    sxy = sum((x - mean_x) * (y - mean_y) for x, y in zip(xs, ys))
    syy = sum((y - mean_y) ** 2 for y in ys)

    slope = (sxy / sxx) if sxx > 1e-12 else 0.0
    intercept = mean_y - slope * mean_x
    if sxx > 1e-12 and syy > 1e-12:
        r2 = (sxy ** 2) / (sxx * syy)
    else:
        r2 = 1.0 if all(abs(y - x) < 1e-9 for x, y in zip(xs, ys)) else 0.0

    errs = [y - x for x, y in zip(xs, ys)]
    abs_errs = [abs(e) for e in errs]
    mae = sum(abs_errs) / n
    rmse = math.sqrt(sum(e * e for e in errs) / n)
    bias = sum(errs) / n
    max_abs_err = max(abs_errs)

    return {
        "n": n,
        "slope": round(slope, 4),
        "intercept": round(intercept, 4),
        "r2": round(r2, 4),
        "mae": round(mae, 4),
        "rmse": round(rmse, 4),
        "bias": round(bias, 4),
        "max_abs_err": round(max_abs_err, 4),
        "temp_range": (round(min(temps), 2), round(max(temps), 2)) if temps else (0.0, 0.0),
        "tds_range": (round(min(tdss), 1), round(max(tdss), 1)) if tdss else (0.0, 0.0),
    }


def analyze_rtca_grid(
    rows: list,
    inst_deltas=None,
    cum_threshs=None,
    min_streaks=None,
) -> dict:
    """Grid-search (inst_delta, cum_thresh, min_streak) on labeled RTCA series."""
    series = []
    for r in rows:
        raw_v = _to_float(r.get("raw_val"))
        lbl = str(r.get("label") or "").strip().lower()
        if raw_v is None or lbl not in ("normal", "bubble", "anomaly"):
            continue
        series.append((raw_v, lbl))

    if not series:
        return {
            "n": 0,
            "best_params": {"inst_delta": 0.0, "cum_thresh": 0.0, "min_streak": 0},
            "fpr": 0.0, "fnr": 0.0, "precision": 0.0, "recall": 0.0, "f1": 0.0,
            "candidates_evaluated": 0,
        }

    inst_deltas = inst_deltas or [0.15, 0.25, 0.35, 0.50, 0.75, 1.00, 1.50]
    cum_threshs = cum_threshs or [0.50, 0.80, 1.20, 1.80, 2.50]
    min_streaks = min_streaks or [2, 3, 4, 5]

    best = None
    candidates_evaluated = 0

    for idelta in inst_deltas:
        for cthresh in cum_threshs:
            for mstreak in min_streaks:
                candidates_evaluated += 1
                guard = RtcaSensorGuard()
                tp = fp = fn = tn = 0
                for raw_v, lbl in series:
                    guard.push_and_evaluate(raw_v, float(idelta), float(cthresh), int(mstreak))
                    pred_pos = guard.confirmed
                    gt_pos = lbl == "anomaly"
                    if gt_pos and pred_pos:
                        tp += 1
                    elif (not gt_pos) and pred_pos:
                        fp += 1
                    elif gt_pos and (not pred_pos):
                        fn += 1
                    else:
                        tn += 1

                fpr = fp / (fp + tn) if (fp + tn) > 0 else 0.0
                fnr = fn / (fn + tp) if (fn + tp) > 0 else 0.0
                prec = tp / (tp + fp) if (tp + fp) > 0 else 0.0
                rec = tp / (tp + fn) if (tp + fn) > 0 else 0.0
                f1 = (2.0 * prec * rec / (prec + rec)) if (prec + rec) > 0 else 0.0

                score_key = (f1, -fpr, -fnr, -mstreak)
                if best is None or score_key > best["_key"]:
                    best = {
                        "_key": score_key,
                        "n": len(series),
                        "best_params": {
                            "inst_delta": round(float(idelta), 4),
                            "cum_thresh": round(float(cthresh), 4),
                            "min_streak": int(mstreak),
                        },
                        "tp": tp, "fp": fp, "fn": fn, "tn": tn,
                        "fpr": round(fpr, 4),
                        "fnr": round(fnr, 4),
                        "precision": round(prec, 4),
                        "recall": round(rec, 4),
                        "f1": round(f1, 4),
                    }

    best.pop("_key", None)
    best["candidates_evaluated"] = candidates_evaluated
    return best


def analyze_ground_loop(rows: list) -> dict:
    """Compare pH measurement drift across tds_off, tds_continuous, and tds_mux_ads1115."""
    grouped = collections.defaultdict(list)
    for r in rows:
        mode = str(r.get("mode") or "").strip().lower()
        ph_v = _to_float(r.get("ph_val"))
        if not mode or ph_v is None:
            continue
        grouped[mode].append(ph_v)

    base_vals = grouped.get("tds_off", [])
    baseline_mean, _ = _mean_std(base_vals)

    modes_out = {}
    for mode in ("tds_off", "tds_continuous", "tds_mux_ads1115"):
        vals = grouped.get(mode, [])
        if vals:
            m, s = _mean_std(vals)
            drift = abs(m - baseline_mean) if base_vals else 0.0
            modes_out[mode] = {
                "n": len(vals),
                "mean": round(m, 4),
                "std": round(s, 4),
                "drift": round(drift, 4),
            }
        else:
            modes_out[mode] = {"n": 0, "mean": 0.0, "std": 0.0, "drift": 0.0}

    for extra_mode, vals in grouped.items():
        if extra_mode not in modes_out and vals:
            m, s = _mean_std(vals)
            drift = abs(m - baseline_mean) if base_vals else 0.0
            modes_out[extra_mode] = {
                "n": len(vals),
                "mean": round(m, 4),
                "std": round(s, 4),
                "drift": round(drift, 4),
            }

    drift_cont = modes_out["tds_continuous"]["drift"]
    drift_mux = modes_out["tds_mux_ads1115"]["drift"]
    if drift_cont > 1e-9:
        reduction_pct = ((drift_cont - drift_mux) / drift_cont) * 100.0
    else:
        reduction_pct = 0.0

    return {
        "baseline_mode": "tds_off",
        "baseline_mean": round(baseline_mean, 4),
        "modes": modes_out,
        "drift_continuous": round(drift_cont, 4),
        "drift_mux_ads1115": round(drift_mux, 4),
        "drift_reduction_pct": round(reduction_pct, 2),
    }


def analyze_lora_rf(rows: list) -> dict:
    """Aggregate LoRa RF RSSI, SNR, packet loss, throughput, and 4G switch delay."""
    buckets = collections.defaultdict(list)
    all_switch_delays = []

    for r in rows:
        dist = _to_float(r.get("distance_m"))
        prof = _to_int(r.get("profile"))
        if dist is None or prof is None:
            continue
        buckets[(dist, prof)].append(r)
        sw = _to_float(r.get("lora_to_4g_switch_delay_ms"))
        if sw is not None and sw >= 0.0:
            all_switch_delays.append(sw)

    groups = {}
    records = []
    for (dist, prof) in sorted(buckets.keys()):
        items = buckets[(dist, prof)]
        rssis = []
        snrs = []
        tx_total = 0
        rx_total = 0
        rx_bytes_total = 0.0
        dur_total = 0.0
        sw_delays = []

        for r in items:
            rssi = _to_float(r.get("mean_rssi_dbm", r.get("rssi_dbm")))
            snr = _to_float(r.get("mean_snr_db", r.get("snr_db")))
            if rssi is not None:
                rssis.append(rssi)
            if snr is not None:
                snrs.append(snr)

            tx_c = _to_int(r.get("tx_count"))
            rx_c = _to_int(r.get("rx_count"))
            p_bytes = _to_float(r.get("payload_bytes"), 0.0)
            dur_s = _to_float(r.get("duration_s"), 0.0)
            if tx_c is not None and rx_c is not None:
                tx_total += max(0, tx_c)
                rx_total += max(0, min(tx_c, rx_c))
                rx_bytes_total += max(0, rx_c) * p_bytes
                dur_total += max(0.0, dur_s)
            else:
                rx_ok = _to_int(r.get("rx_ok"), 0)
                tx_total += 1
                rx_total += 1 if rx_ok else 0
                if rx_ok:
                    rx_bytes_total += p_bytes
                dur_total += max(0.0, _to_float(r.get("elapsed_s"), dur_s))

            sw = _to_float(r.get("lora_to_4g_switch_delay_ms"))
            if sw is not None and sw >= 0.0:
                sw_delays.append(sw)

        loss_pct = ((tx_total - rx_total) / tx_total) * 100.0 if tx_total > 0 else 0.0
        eff_bps = (rx_bytes_total * 8.0 / dur_total) if dur_total > 1e-9 else 0.0
        mean_rssi = (sum(rssis) / len(rssis)) if rssis else 0.0
        mean_snr = (sum(snrs) / len(snrs)) if snrs else 0.0
        sw_mean = (sum(sw_delays) / len(sw_delays)) if sw_delays else 0.0

        rec = {
            "distance_m": round(dist, 1),
            "profile": prof,
            "tx_count": tx_total,
            "rx_count": rx_total,
            "mean_rssi": round(mean_rssi, 2),
            "mean_snr": round(mean_snr, 2),
            "packet_loss_pct": round(loss_pct, 2),
            "effective_bps": round(eff_bps, 2),
            "switch_delay_mean_ms": round(sw_mean, 2),
        }
        groups[f"{dist:g}m_p{prof}"] = rec
        records.append(rec)

    sw_mean_all, _ = _mean_std(all_switch_delays)
    switch_stats = {
        "count": len(all_switch_delays),
        "mean_ms": round(sw_mean_all, 2),
        "min_ms": round(min(all_switch_delays), 2) if all_switch_delays else 0.0,
        "max_ms": round(max(all_switch_delays), 2) if all_switch_delays else 0.0,
        "p95_ms": round(_percentile(all_switch_delays, 95.0), 2) if all_switch_delays else 0.0,
    }
    return {"groups": groups, "records": records, "switch_delay_stats": switch_stats}


def _prf_metrics(tp: int, fp: int, fn: int) -> tuple:
    prec = tp / (tp + fp) if (tp + fp) > 0 else 0.0
    rec = tp / (tp + fn) if (tp + fn) > 0 else 0.0
    f1 = (2.0 * prec * rec / (prec + rec)) if (prec + rec) > 0 else 0.0
    return round(prec, 4), round(rec, 4), round(f1, 4)


def analyze_vision_eval(rows: list) -> dict:
    """Evaluate water-domain person detection accuracy and end-to-end latency."""
    tp = fp = fn = tn = 0
    latencies = []
    by_env = collections.defaultdict(lambda: {"tp": 0, "fp": 0, "fn": 0, "tn": 0, "threshs": [], "n": 0})

    for r in rows:
        gt = _to_int(r.get("gt_person"))
        pred = _to_int(r.get("pred_person"))
        if gt is None or pred is None:
            continue
        gt_b = gt > 0
        pred_b = pred > 0
        clarity = str(r.get("clarity") or "unknown").strip().lower()
        lighting = str(r.get("lighting") or "unknown").strip().lower()
        env_key = f"{clarity}/{lighting}"
        bucket = by_env[env_key]
        bucket["n"] += 1

        if gt_b and pred_b:
            tp += 1
            bucket["tp"] += 1
        elif (not gt_b) and pred_b:
            fp += 1
            bucket["fp"] += 1
        elif gt_b and (not pred_b):
            fn += 1
            bucket["fn"] += 1
        else:
            tn += 1
            bucket["tn"] += 1

        th = _to_float(r.get("threshold_used"))
        if th is not None:
            bucket["threshs"].append(th)
        lat = _to_float(r.get("e2e_latency_ms"))
        if lat is not None and lat >= 0.0:
            latencies.append(lat)

    prec, rec, f1 = _prf_metrics(tp, fp, fn)
    breakdown = {}
    for env_key, b in sorted(by_env.items()):
        ep, er, ef1 = _prf_metrics(b["tp"], b["fp"], b["fn"])
        mean_th = (sum(b["threshs"]) / len(b["threshs"])) if b["threshs"] else 0.0
        breakdown[env_key] = {
            "n": b["n"],
            "precision": ep,
            "recall": er,
            "f1": ef1,
            "mean_threshold": round(mean_th, 4),
        }

    e2e_avg = (sum(latencies) / len(latencies)) if latencies else 0.0
    return {
        "n": tp + fp + fn + tn,
        "tp": tp, "fp": fp, "fn": fn, "tn": tn,
        "precision": prec,
        "recall": rec,
        "f1": f1,
        "threshold_breakdown": breakdown,
        "e2e_avg_ms": round(e2e_avg, 2),
        "e2e_p95_ms": round(_percentile(latencies, 95.0), 2),
        "e2e_max_ms": round(max(latencies), 2) if latencies else 0.0,
    }


def analyze_energy_budget(
    rows: list,
    bat_capacity_wh: float = 57.72,
    solar_wh_per_day: float = 0.0,
) -> dict:
    """Compute per-component power profile, duty-weighted system wattage, and autonomy."""
    comp_states = collections.defaultdict(lambda: {"ws": [], "mas": [], "duties": []})

    for r in rows:
        comp = str(r.get("component") or "").strip()
        state = str(r.get("state") or "active").strip().lower()
        if not comp:
            continue
        v = _to_float(r.get("voltage_v"), 0.0)
        ma = _to_float(r.get("current_ma"))
        pw = _to_float(r.get("power_w"))
        duty = _to_float(r.get("duty_cycle"), 1.0)
        if pw is None and ma is not None:
            pw = (v * ma) / 1000.0
        if ma is None and pw is not None and v > 1e-6:
            ma = (pw * 1000.0) / v
        if pw is None or ma is None:
            continue
        bucket = comp_states[(comp, state)]
        bucket["ws"].append(pw)
        bucket["mas"].append(ma)
        bucket["duties"].append(max(0.0, min(1.0, duty)))

    components = {}
    comp_weighted = collections.defaultdict(float)
    for (comp, state), b in sorted(comp_states.items()):
        mean_w = sum(b["ws"]) / len(b["ws"])
        mean_ma = sum(b["mas"]) / len(b["mas"])
        mean_duty = sum(b["duties"]) / len(b["duties"])
        components.setdefault(comp, {})[state] = {
            "n": len(b["ws"]),
            "mean_w": round(mean_w, 4),
            "mean_ma": round(mean_ma, 2),
            "duty_cycle": round(mean_duty, 4),
        }
        comp_weighted[comp] += mean_w * mean_duty

    avg_system_w = sum(comp_weighted.values())
    autonomy_hours = (bat_capacity_wh / avg_system_w) if avg_system_w > 1e-9 else 0.0

    solar_avg_w = max(0.0, float(solar_wh_per_day)) / 24.0
    net_drain_w = avg_system_w - solar_avg_w
    if avg_system_w <= 1e-9:
        solar_assisted_hours = 0.0
        solar_sustainable = False
    elif net_drain_w <= 1e-9:
        solar_assisted_hours = float("inf")
        solar_sustainable = True
    else:
        solar_assisted_hours = round(bat_capacity_wh / net_drain_w, 2)
        solar_sustainable = False

    return {
        "bat_capacity_wh": round(float(bat_capacity_wh), 2),
        "solar_wh_per_day": round(float(solar_wh_per_day), 2),
        "components": components,
        "component_avg_w": {k: round(v, 4) for k, v in sorted(comp_weighted.items())},
        "avg_system_w": round(avg_system_w, 4),
        "autonomy_hours": round(autonomy_hours, 2),
        "net_drain_w": round(max(0.0, net_drain_w), 4),
        "solar_assisted_hours": solar_assisted_hours,
        "solar_sustainable": solar_sustainable,
    }


def export_plots(results: dict, plot_dir: str) -> list:
    """Optionally export PNG plots if matplotlib is installed."""
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        return []

    os.makedirs(plot_dir, exist_ok=True)
    exported = []

    if "ground_loop" in results and results["ground_loop"].get("modes"):
        modes = results["ground_loop"]["modes"]
        labels = list(modes.keys())
        drifts = [modes[k]["drift"] for k in labels]
        fig, ax = plt.subplots(figsize=(6, 4))
        ax.bar(labels, drifts)
        ax.set_ylabel("pH Drift vs tds_off")
        ax.set_title("Ground-Loop Isolation Comparison")
        out_p = os.path.join(plot_dir, "ground_loop_drift.png")
        fig.tight_layout()
        fig.savefig(out_p, dpi=150)
        plt.close(fig)
        exported.append(out_p)

    if "energy_budget" in results and results["energy_budget"].get("component_avg_w"):
        comp_w = results["energy_budget"]["component_avg_w"]
        fig, ax = plt.subplots(figsize=(7, 4))
        ax.bar(list(comp_w.keys()), list(comp_w.values()))
        ax.set_ylabel("Duty-Weighted Power (W)")
        ax.set_title("INA219 Subsystem Energy Budget")
        out_p = os.path.join(plot_dir, "energy_budget.png")
        fig.tight_layout()
        fig.savefig(out_p, dpi=150)
        plt.close(fig)
        exported.append(out_p)

    return exported


def calc_mean_median_sd(values: list) -> dict:
    """Compute sample count, mean, median, standard deviation, min, and max."""
    clean = [v for v in (_to_float(x) for x in (values or [])) if v is not None]
    if not clean:
        return {"count": 0, "mean": 0.0, "median": 0.0, "sd": 0.0, "min": 0.0, "max": 0.0}
    mean_v, sd_v = _mean_std(clean)
    return {
        "count": len(clean),
        "mean": round(mean_v, 4),
        "median": round(_percentile(clean, 50.0), 4),
        "sd": round(sd_v, 4),
        "min": round(min(clean), 4),
        "max": round(max(clean), 4),
    }


def calc_r2_and_rmse(y_true: list, y_pred: list) -> dict:
    """Compute coefficient of determination (R^2), RMSE, and MAE between paired arrays."""
    yt = []
    yp = []
    for a, b in zip(y_true or [], y_pred or []):
        fa = _to_float(a)
        fb = _to_float(b)
        if fa is not None and fb is not None:
            yt.append(fa)
            yp.append(fb)
    n = len(yt)
    if n == 0:
        return {"n": 0, "r2": 0.0, "rmse": 0.0, "mae": 0.0}
    errs = [a - b for a, b in zip(yt, yp)]
    ss_res = sum(e * e for e in errs)
    mean_y = sum(yt) / n
    ss_tot = sum((a - mean_y) ** 2 for a in yt)
    r2 = (1.0 - (ss_res / ss_tot)) if ss_tot > 1e-12 else (1.0 if ss_res <= 1e-12 else 0.0)
    rmse = math.sqrt(ss_res / n)
    mae = sum(abs(e) for e in errs) / n
    return {
        "n": n,
        "r2": round(r2, 4),
        "rmse": round(rmse, 4),
        "mae": round(mae, 4),
    }


def build_tn1_tn6_benchmark_plan() -> list:
    """Return structured TN1..TN6 field validation experiment plan aligned with CSV templates."""
    return [
        {
            "id": "TN1",
            "title": "Kiểm chứng Virtual DO (Định luật Henry bù độ mặn & độ đục)",
            "suite": "virtual_do",
            "template": "01_virtual_do_validation.csv",
            "metrics": ["r2", "rmse", "mae", "bias"],
            "acceptance_criteria": "R^2 >= 0.90, RMSE <= 0.60 mg/L so với máy đo DO quang học",
            "sample_size_target": 30,
        },
        {
            "id": "TN2",
            "title": "Đánh giá thuật toán RTCA loại xung bọt khí & nhiễu cảm biến",
            "suite": "rtca",
            "template": "02_rtca_raw_labeled.csv",
            "metrics": ["f1", "precision", "recall", "fpr"],
            "acceptance_criteria": "FPR <= 2.0%, F1 >= 0.90 trên tập bọt khí/bất thường",
            "sample_size_target": 120,
        },
        {
            "id": "TN3",
            "title": "Đo giảm nhiễu Ground-Loop khi cách ly TDS MUX & ADS1115",
            "suite": "ground_loop",
            "template": "03_ground_loop_3modes.csv",
            "metrics": ["drift_reduction_pct", "tds_off_mean", "tds_mux_ads1115_mean"],
            "acceptance_criteria": "Giảm trôi pH >= 85% so với kích thích TDS liên tục",
            "sample_size_target": 60,
        },
        {
            "id": "TN4",
            "title": "Khảo sát cự ly RF LoRa ADR & thời gian chuyển mạch Tri-Link sang 4G",
            "suite": "lora_rf",
            "template": "04_lora_rf_distance.csv",
            "metrics": ["pdr_pct", "mean_rssi_dbm", "mean_snr_db", "switch_delay_stats"],
            "acceptance_criteria": "PDR >= 90% tại 500m, độ trễ chuyển mạch LoRa->4G < 6000 ms",
            "sample_size_target": 10,
        },
        {
            "id": "TN5",
            "title": "Đánh giá nhận diện nạn nhân SAR Omni-Vision (Day/Glare/Turbid)",
            "suite": "vision",
            "template": "05_water_vision_eval.csv",
            "metrics": ["precision", "recall", "f1", "e2e_avg_ms", "e2e_max_ms"],
            "acceptance_criteria": "F1 >= 0.85, độ trễ suy luận E2E trung bình <= 180 ms",
            "sample_size_target": 50,
        },
        {
            "id": "TN6",
            "title": "Cân bằng năng lượng INA219 Pin 3S + Sạc Solar MPPT",
            "suite": "energy",
            "template": "06_ina219_energy_profile.csv",
            "metrics": ["avg_system_w", "autonomy_hours", "solar_assisted_hours"],
            "acceptance_criteria": "Thời gian tự hành >= 6.0 giờ, Solar kéo dài >= 25% thời lượng",
            "sample_size_target": 18,
        },
    ]


def run_self_test() -> bool:
    """Run deterministic synthetic sanity checks across all 6 analyzers."""
    print("[SYNTHETIC SELF-TEST — NOT FIELD DATA] Running KHKT validation suite checks...")

    # 1. Virtual DO
    do_rows = []
    for t, tds, ph, ntu in [(25.0, 200.0, 7.2, 10.0), (28.0, 450.0, 7.3, 25.0), (31.0, 800.0, 7.5, 40.0)]:
        v = estimate_virtual_do(t, tds, ph, ntu)
        do_rows.append({"temp_c": t, "tds_ppm": tds, "ph": ph, "ntu": ntu, "ref_do_mgl": v, "virtual_do_mgl": v})
    res_do = analyze_virtual_do(do_rows)
    assert res_do["n"] == 3 and res_do["r2"] > 0.99 and res_do["mae"] == 0.0, f"Virtual DO failed: {res_do}"

    # 2. RTCA Grid Search: normal (7.0) -> single bubble spike (9.2) -> normal (7.0) -> sustained anomaly (9.5 x4)
    rtca_rows = (
        [{"raw_val": 7.0, "label": "normal"} for _ in range(6)]
        + [{"raw_val": 9.2, "label": "bubble"}]
        + [{"raw_val": 7.0, "label": "normal"} for _ in range(4)]
        + [{"raw_val": 9.5, "label": "anomaly"} for _ in range(5)]
    )
    res_rtca = analyze_rtca_grid(rtca_rows, inst_deltas=[0.5, 1.0], cum_threshs=[1.5, 2.5], min_streaks=[2, 3])
    assert res_rtca["fpr"] == 0.0 and res_rtca["f1"] > 0.5, f"RTCA grid failed: {res_rtca}"

    # 3. Ground loop
    gl_rows = [
        {"mode": "tds_off", "ph_val": 7.00},
        {"mode": "tds_off", "ph_val": 7.02},
        {"mode": "tds_continuous", "ph_val": 7.41},
        {"mode": "tds_continuous", "ph_val": 7.41},
        {"mode": "tds_mux_ads1115", "ph_val": 7.03},
        {"mode": "tds_mux_ads1115", "ph_val": 7.03},
    ]
    res_gl = analyze_ground_loop(gl_rows)
    assert res_gl["drift_reduction_pct"] > 90.0, f"Ground loop failed: {res_gl}"

    # 4. LoRa RF
    rf_rows = [
        {"distance_m": 100, "profile": 0, "tx_count": 50, "rx_count": 49, "mean_rssi_dbm": -78, "mean_snr_db": 8.5, "payload_bytes": 160, "duration_s": 10.0, "lora_to_4g_switch_delay_ms": 5120},
        {"distance_m": 500, "profile": 3, "tx_count": 50, "rx_count": 45, "mean_rssi_dbm": -108, "mean_snr_db": 1.2, "payload_bytes": 160, "duration_s": 90.0, "lora_to_4g_switch_delay_ms": 5240},
    ]
    res_rf = analyze_lora_rf(rf_rows)
    assert len(res_rf["records"]) == 2 and res_rf["switch_delay_stats"]["count"] == 2, f"LoRa RF failed: {res_rf}"

    # 5. Vision eval
    vis_rows = [
        {"clarity": "clear", "lighting": "day", "gt_person": 1, "pred_person": 1, "threshold_used": 0.48, "e2e_latency_ms": 80.0},
        {"clarity": "turbid", "lighting": "glare", "gt_person": 1, "pred_person": 1, "threshold_used": 0.56, "e2e_latency_ms": 120.0},
        {"clarity": "clear", "lighting": "day", "gt_person": 0, "pred_person": 0, "threshold_used": 0.48, "e2e_latency_ms": 90.0},
    ]
    res_vis = analyze_vision_eval(vis_rows)
    assert res_vis["f1"] == 1.0 and res_vis["e2e_max_ms"] == 120.0, f"Vision eval failed: {res_vis}"

    # 6. Energy budget
    eng_rows = [
        {"component": "esp32_s3_core", "state": "idle", "voltage_v": 11.1, "current_ma": 120.0, "duty_cycle": 0.8},
        {"component": "esp32_s3_core", "state": "active", "voltage_v": 11.1, "current_ma": 240.0, "duty_cycle": 0.2},
        {"component": "motor_775", "state": "active", "voltage_v": 11.1, "current_ma": 1500.0, "duty_cycle": 0.2},
        {"component": "motor_775", "state": "stall", "voltage_v": 11.1, "current_ma": 2800.0, "duty_cycle": 0.0},
    ]
    res_eng = analyze_energy_budget(eng_rows, bat_capacity_wh=57.72, solar_wh_per_day=24.0)
    assert res_eng["avg_system_w"] > 4.0 and res_eng["solar_assisted_hours"] > res_eng["autonomy_hours"], f"Energy failed: {res_eng}"

    print("[SYNTHETIC SELF-TEST — NOT FIELD DATA] ALL 6 ANALYZERS PASSED.")
    return True


def main():
    parser = argparse.ArgumentParser(description="KHKT Quantitative Validation Suite")
    parser.add_argument("--generate-templates", metavar="DIR", help="Generate 6 empty CSV templates in DIR")
    parser.add_argument("--self-test", action="store_true", help="Run synthetic sanity checks")
    parser.add_argument("--suite", choices=["virtual_do", "rtca", "ground_loop", "lora_rf", "vision", "energy"])
    parser.add_argument("--csv", help="Input CSV path for --suite")
    parser.add_argument("--bat-wh", type=float, default=57.72, help="Battery capacity in Wh (default 57.72)")
    parser.add_argument("--solar-wh-day", type=float, default=0.0, help="Daily solar harvest in Wh (default 0.0)")
    parser.add_argument("--plot-dir", help="Optional directory to export matplotlib PNGs")
    args = parser.parse_args()

    if args.generate_templates:
        paths = generate_templates(args.generate_templates)
        print(json.dumps({"generated": paths}, indent=2, ensure_ascii=False))
        return 0

    if args.self_test:
        ok = run_self_test()
        return 0 if ok else 1

    if args.suite and args.csv:
        rows = read_csv_rows(args.csv)
        dispatch = {
            "virtual_do": lambda r: analyze_virtual_do(r),
            "rtca": lambda r: analyze_rtca_grid(r),
            "ground_loop": lambda r: analyze_ground_loop(r),
            "lora_rf": lambda r: analyze_lora_rf(r),
            "vision": lambda r: analyze_vision_eval(r),
            "energy": lambda r: analyze_energy_budget(r, bat_capacity_wh=args.bat_wh, solar_wh_per_day=args.solar_wh_day),
        }
        out = dispatch[args.suite](rows)
        if args.plot_dir:
            export_plots({args.suite if args.suite != "energy" else "energy_budget": out}, args.plot_dir)
        print(json.dumps(out, indent=2, ensure_ascii=False))
        return 0

    parser.print_help()
    return 0


if __name__ == "__main__":
    sys.exit(main())
