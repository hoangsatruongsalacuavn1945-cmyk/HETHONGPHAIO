#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Stage-1 Advanced Hydrology Science & Environmental Law AI Engines (U43-U54).

Zero external dependencies beyond Python standard library so all calculations
run deterministically on Render Docker, local Windows/Linux GCS, and CI tests.
"""

from __future__ import annotations

from datetime import datetime, timezone
import math
from typing import Any, Dict, List, Optional, Sequence, Tuple

import usv_protocol as proto


_EARTH_R_M = 6371000.0
_DEG2RAD = math.pi / 180.0


def _sf(val: Any, default: float = 0.0) -> float:
    try:
        v = float(val)
        return v if math.isfinite(v) else default
    except (TypeError, ValueError):
        return default


def _clamp(val: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, float(val)))


def _project_to_meters(points: Sequence[Dict[str, Any]]) -> Tuple[float, float, List[Tuple[float, float, Dict[str, Any]]]]:
    """Project valid GPS points around their centroid onto a local tangent plane (m)."""
    valid = []
    for p in points:
        lat = _sf(p.get("lat"), 0.0)
        lng = _sf(p.get("lng"), 0.0)
        if abs(lat) > 0.001 and abs(lng) > 0.001 and -90.0 <= lat <= 90.0 and -180.0 <= lng <= 180.0:
            valid.append((lat, lng, p))
    if not valid:
        return 0.0, 0.0, []
    lat0 = sum(x[0] for x in valid) / len(valid)
    lng0 = sum(x[1] for x in valid) / len(valid)
    cos_lat0 = max(0.1, math.cos(lat0 * _DEG2RAD))
    out = []
    for lat, lng, p in valid:
        x_m = (lng - lng0) * _DEG2RAD * _EARTH_R_M * cos_lat0
        y_m = (lat - lat0) * _DEG2RAD * _EARTH_R_M
        out.append((x_m, y_m, p))
    return lat0, lng0, out


def _meters_to_latlng(lat0: float, lng0: float, x_m: float, y_m: float) -> Tuple[float, float]:
    cos_lat0 = max(0.1, math.cos(lat0 * _DEG2RAD))
    lat = lat0 + (y_m / _EARTH_R_M) / _DEG2RAD
    lng = lng0 + (x_m / (_EARTH_R_M * cos_lat0)) / _DEG2RAD
    return round(lat, 6), round(lng, 6)


def _solve_linear_system(a_mat: List[List[float]], b_vec: List[float]) -> Optional[List[float]]:
    """Gaussian elimination with partial pivoting for small dense symmetric systems."""
    n = len(b_vec)
    if n == 0:
        return []
    aug = [list(map(float, a_mat[i])) + [float(b_vec[i])] for i in range(n)]
    for col in range(n):
        piv = max(range(col, n), key=lambda r: abs(aug[r][col]))
        if abs(aug[piv][col]) < 1e-12:
            return None
        if piv != col:
            aug[col], aug[piv] = aug[piv], aug[col]
        div = aug[col][col]
        for j in range(col, n + 1):
            aug[col][j] /= div
        for r in range(n):
            if r == col:
                continue
            factor = aug[r][col]
            if factor == 0.0:
                continue
            for j in range(col, n + 1):
                aug[r][j] -= factor * aug[col][j]
    return [aug[i][n] for i in range(n)]


def _matern32_kernel(dx: float, dy: float, length_scale_m: float = 35.0) -> float:
    r = math.hypot(dx, dy)
    s = math.sqrt(3.0) * r / max(1.0, length_scale_m)
    return (1.0 + s) * math.exp(-s)


# ============================================================================
# U43: 3D/2D Spatio-Temporal Ordinary Kriging (GPR) + Active Learning Waypoint
# ============================================================================

def compute_kriging_uncertainty_grid(
    points: Sequence[Dict[str, Any]],
    metric: str = "wqi",
    grid_n: int = 8,
    length_scale_m: float = 35.0,
    noise_var: float = 0.08,
) -> Dict[str, Any]:
    """Build a Gaussian Process posterior mean & uncertainty variance grid."""
    lat0, lng0, proj = _project_to_meters(points)
    obs: List[Tuple[float, float, float]] = []
    for x_m, y_m, p in proj:
        val = p.get(metric)
        if val is None and metric == "wqi":
            val = p.get("vn_wqi")
        v = _sf(val, float("nan"))
        if math.isfinite(v) and (v > 0.0 or metric in ("ph", "do", "ntu", "tds", "temp")):
            obs.append((x_m, y_m, v))
    if len(obs) > 36:
        step = max(1, len(obs) // 36)
        obs = obs[::step][:36]

    if len(obs) < 2:
        return {
            "ok": False,
            "reason": "Can toi thieu 2 diem co GPS va chi so hop le de noi suy Kriging.",
            "metric": metric,
            "grid_n": 0,
            "cells": [],
        }

    vals = [o[2] for o in obs]
    mean_y = sum(vals) / len(vals)
    var_y = sum((v - mean_y) ** 2 for v in vals) / max(1, len(vals) - 1)
    sigma_f2 = max(1.0, var_y)

    n = len(obs)
    k_mat = [[0.0] * n for _ in range(n)]
    y_centered = [o[2] - mean_y for o in obs]
    for i in range(n):
        for j in range(i, n):
            cov = sigma_f2 * _matern32_kernel(obs[i][0] - obs[j][0], obs[i][1] - obs[j][1], length_scale_m)
            if i == j:
                cov += sigma_f2 * max(1e-4, noise_var) + 1e-6
            k_mat[i][j] = cov
            k_mat[j][i] = cov

    alpha = _solve_linear_system(k_mat, y_centered)
    if alpha is None:
        return {
            "ok": False,
            "reason": "Ma tran Kriging suy bien (cac diem GPS qua trung nhau).",
            "metric": metric,
            "grid_n": 0,
            "cells": [],
        }

    xs = [o[0] for o in obs]
    ys = [o[1] for o in obs]
    pad = max(10.0, 0.25 * max(max(xs) - min(xs), max(ys) - min(ys), 20.0))
    xmin, xmax = min(xs) - pad, max(xs) + pad
    ymin, ymax = min(ys) - pad, max(ys) + pad

    g_n = max(3, min(14, int(grid_n)))
    cells: List[Dict[str, Any]] = []
    max_std = 0.0

    for r_i in range(g_n):
        gy = ymin + (ymax - ymin) * (r_i / max(1, g_n - 1))
        for c_i in range(g_n):
            gx = xmin + (xmax - xmin) * (c_i / max(1, g_n - 1))
            k_star = [
                sigma_f2 * _matern32_kernel(gx - obs[i][0], gy - obs[i][1], length_scale_m)
                for i in range(n)
            ]
            mu = mean_y + sum(k_star[i] * alpha[i] for i in range(n))
            v_sol = _solve_linear_system(k_mat, k_star)
            red = sum(k_star[i] * v_sol[i] for i in range(n)) if v_sol is not None else 0.0
            post_var = max(0.0, sigma_f2 - red)
            std = math.sqrt(post_var)
            max_std = max(max_std, std)
            c_lat, c_lng = _meters_to_latlng(lat0, lng0, gx, gy)
            cells.append({
                "lat": c_lat,
                "lng": c_lng,
                "x_m": round(gx, 2),
                "y_m": round(gy, 2),
                "mean": round(mu, 3),
                "std": round(std, 3),
            })

    denom_std = max(1e-6, max_std)
    for cell in cells:
        norm_std = cell["std"] / denom_std
        if metric == "wqi":
            hotspot = _clamp((85.0 - cell["mean"]) / 60.0, 0.0, 1.0)
        else:
            hotspot = _clamp((cell["mean"] - mean_y) / max(1.0, math.sqrt(sigma_f2) * 2.0), 0.0, 1.0)
        cell["ucb"] = round(0.65 * norm_std + 0.35 * hotspot, 4)

    return {
        "ok": True,
        "metric": metric,
        "grid_n": g_n,
        "samples_used": n,
        "mean_val": round(mean_y, 3),
        "max_std": round(max_std, 3),
        "bounds": {
            "lat_min": min(c["lat"] for c in cells),
            "lat_max": max(c["lat"] for c in cells),
            "lng_min": min(c["lng"] for c in cells),
            "lng_max": max(c["lng"] for c in cells),
        },
        "cells": cells,
    }


def recommend_active_learning_waypoint(
    points: Sequence[Dict[str, Any]],
    current_lat: Optional[float] = None,
    current_lng: Optional[float] = None,
    metric: str = "wqi",
) -> Dict[str, Any]:
    """Recommend next autonomous USV waypoint maximizing exploration + hotspot UCB."""
    grid = compute_kriging_uncertainty_grid(points, metric=metric, grid_n=8)
    if not grid.get("ok") or not grid.get("cells"):
        return {
            "ok": False,
            "reason": grid.get("reason", "Chua du du lieu Kriging"),
            "target_lat": None,
            "target_lng": None,
        }

    lat0, lng0, proj = _project_to_meters(points)
    cur_x, cur_y = 0.0, 0.0
    if current_lat is not None and current_lng is not None and abs(current_lat) > 0.001:
        cos_lat0 = max(0.1, math.cos(lat0 * _DEG2RAD))
        cur_x = (current_lng - lng0) * _DEG2RAD * _EARTH_R_M * cos_lat0
        cur_y = (current_lat - lat0) * _DEG2RAD * _EARTH_R_M
    elif proj:
        cur_x, cur_y = proj[-1][0], proj[-1][1]

    best_cell = None
    best_score = -1e9
    max_dist = max(15.0, max(math.hypot(c["x_m"] - cur_x, c["y_m"] - cur_y) for c in grid["cells"]))
    for c in grid["cells"]:
        dist_m = math.hypot(c["x_m"] - cur_x, c["y_m"] - cur_y)
        score = float(c["ucb"]) - 0.15 * (dist_m / max_dist)
        if score > best_score:
            best_score = score
            best_cell = (c, dist_m, score)

    cell_obj, dist_m, acq_score = best_cell
    return {
        "ok": True,
        "metric": metric,
        "target_lat": cell_obj["lat"],
        "target_lng": cell_obj["lng"],
        "predicted_mean": cell_obj["mean"],
        "uncertainty_std": cell_obj["std"],
        "distance_m": round(dist_m, 1),
        "acquisition_score": round(acq_score, 4),
        "reason": f"Vung co do bat dinh Kriging cao (std={cell_obj['std']:.2f}) cach phao {dist_m:.1f}m.",
    }


# ============================================================================
# U44: Inverse 2D Advection-Diffusion PDE Plume Source Localization (+ Thermal)
# ============================================================================

def _bessel_k0(x: float) -> float:
    """Modified Bessel function K0(x) for x > 0 (Abramowitz & Stegun 9.8)."""
    x = max(1e-6, float(x))
    if x <= 2.0:
        t = x / 2.0
        t2 = t * t
        i0 = (
            1.0
            + 3.5156229 * ((x / 3.75) ** 2)
            + 3.0899424 * ((x / 3.75) ** 4)
            + 1.2067492 * ((x / 3.75) ** 6)
            + 0.2659732 * ((x / 3.75) ** 8)
            + 0.0360768 * ((x / 3.75) ** 10)
            + 0.0045813 * ((x / 3.75) ** 12)
        )
        return (
            -math.log(t) * i0
            - 0.57721566
            + 0.42278420 * t2
            + 0.23069756 * (t2 ** 2)
            + 0.03488590 * (t2 ** 3)
            + 0.00262698 * (t2 ** 4)
            + 0.00010750 * (t2 ** 5)
            + 0.00000740 * (t2 ** 6)
        )
    y = 2.0 / x
    return (math.exp(-x) / math.sqrt(x)) * (
        1.25331414
        - 0.07832358 * y
        + 0.02189568 * (y ** 2)
        - 0.01062446 * (y ** 3)
        + 0.00587872 * (y ** 4)
        - 0.00251540 * (y ** 5)
        + 0.00053208 * (y ** 6)
    )


def _plume_kernel_val(
    x: float,
    y: float,
    xs: float,
    ys: float,
    u_ms: float,
    ux: float,
    uy: float,
    d_l: float = 2.5,
    d_t: float = 0.8,
    k_d: float = 0.002,
) -> float:
    dx = x - xs
    dy = y - ys
    dx_par = dx * ux + dy * uy
    dx_perp = -dx * uy + dy * ux
    r_eff = math.hypot(dx_par, math.sqrt(d_l / max(0.05, d_t)) * dx_perp)
    r_eff = max(0.75, r_eff)
    arg = math.sqrt((u_ms * u_ms) / (4.0 * d_l * d_l) + k_d / d_l) * r_eff
    exp_term = math.exp(_clamp((u_ms * dx_par) / (2.0 * d_l), -15.0, 12.0))
    return exp_term * _bessel_k0(arg)


def localize_discharge_source(
    points: Sequence[Dict[str, Any]],
    metric: str = "tds",
    flow_speed_ms: float = 0.25,
    flow_heading_deg: float = 90.0,
) -> Dict[str, Any]:
    """Invert 2D advection-diffusion PDE (+ thermal delta) to pinpoint illegal pipe coordinates."""
    lat0, lng0, proj = _project_to_meters(points)
    samples: List[Tuple[float, float, float, float]] = []
    for x_m, y_m, p in proj:
        c_val = _sf(p.get(metric), float("nan"))
        if math.isfinite(c_val) and c_val > 0.0:
            dt_th = _sf(p.get("thermal_delta_water_c", p.get("thermal_dt_c", 0.0)), 0.0)
            samples.append((x_m, y_m, c_val, max(0.0, dt_th)))

    if len(samples) < 4:
        return {
            "ok": False,
            "reason": "Can toi thieu 4 diem GPS co chi so nong do de giai bai toan nguoc PDE.",
            "samples_used": len(samples),
        }

    u_ms = _clamp(flow_speed_ms, 0.05, 3.0)
    theta = math.radians(90.0 - float(flow_heading_deg))
    ux, uy = math.cos(theta), math.sin(theta)

    xs_pts = [s[0] for s in samples]
    ys_pts = [s[1] for s in samples]
    cs_pts = [s[2] for s in samples]
    dts_pts = [s[3] for s in samples]

    c_bg = sorted(cs_pts)[max(0, len(cs_pts) // 6)]
    max_dt = max(dts_pts) if dts_pts else 0.0
    thermal_confirmed = max_dt >= 1.5

    pad = 15.0
    xmin, xmax = min(xs_pts) - pad, max(xs_pts) + pad
    ymin, ymax = min(ys_pts) - pad, max(ys_pts) + pad

    def eval_candidate(cx: float, cy: float) -> Tuple[float, float, float]:
        kernels = [_plume_kernel_val(sx, sy, cx, cy, u_ms, ux, uy) for sx, sy, _, _ in samples]
        k2 = sum(k * k for k in kernels)
        if k2 < 1e-12:
            return 1e18, 0.0, 1e9
        excess = [max(0.0, c - c_bg) for c in cs_pts]
        amp = max(0.0, sum(kernels[i] * excess[i] for i in range(len(samples))) / k2)
        sse = sum((excess[i] - amp * kernels[i]) ** 2 for i in range(len(samples)))
        if thermal_confirmed:
            k_max = max(1e-9, max(kernels))
            sse_th = sum((dts_pts[i] - max_dt * (kernels[i] / k_max)) ** 2 for i in range(len(samples)))
            scale_c = max(1.0, (max(cs_pts) - c_bg) ** 2)
            sse += 0.25 * scale_c * sse_th / max(1.0, max_dt ** 2)
        rmse = math.sqrt(sse / len(samples))
        return sse, amp, rmse

    best_xy = (xs_pts[0], ys_pts[0])
    best_eval = (1e18, 0.0, 1e9)
    steps = 11
    for ix in range(steps):
        cx = xmin + (xmax - xmin) * (ix / (steps - 1))
        for iy in range(steps):
            cy = ymin + (ymax - ymin) * (iy / (steps - 1))
            ev = eval_candidate(cx, cy)
            if ev[0] < best_eval[0]:
                best_eval = ev
                best_xy = (cx, cy)

    step_m = max(1.5, max(xmax - xmin, ymax - ymin) / 14.0)
    cx, cy = best_xy
    for _ in range(5):
        improved = False
        for dx_m in (-step_m, 0.0, step_m):
            for dy_m in (-step_m, 0.0, step_m):
                if dx_m == 0.0 and dy_m == 0.0:
                    continue
                ev = eval_candidate(cx + dx_m, cy + dy_m)
                if ev[0] < best_eval[0]:
                    best_eval = ev
                    cx, cy = cx + dx_m, cy + dy_m
                    improved = True
        if not improved:
            step_m *= 0.5

    src_lat, src_lng = _meters_to_latlng(lat0, lng0, cx, cy)
    span_c = max(1e-3, max(cs_pts) - c_bg)
    rel_err = best_eval[2] / span_c
    conf = int(round(_clamp((1.0 - rel_err) * 100.0, 15.0, 99.0)))
    radius_95 = round(_clamp(3.0 + rel_err * 28.0, 2.5, 45.0), 1)

    return {
        "ok": True,
        "metric": metric,
        "source_lat": src_lat,
        "source_lng": src_lng,
        "background_val": round(c_bg, 3),
        "relative_flux": round(best_eval[1], 3),
        "radius_95_m": radius_95,
        "confidence_pct": conf,
        "thermal_confirmed": thermal_confirmed,
        "max_thermal_delta_c": round(max_dt, 2),
        "fit_rmse": round(best_eval[2], 3),
        "samples_used": len(samples),
    }


# ============================================================================
# U46: Multi-Point NIST/ISO Calibration Wizard Engine (pH, EC, NTU)
# ============================================================================

def _iupac_buffer_ph(nominal_ph: float, temp_c: float) -> float:
    t = _clamp(temp_c, 0.0, 60.0)
    if abs(nominal_ph - 4.01) < 0.25:
        return 4.005 + 0.0012 * (t - 25.0)
    if abs(nominal_ph - 6.86) < 0.25:
        return 6.865 - 0.0028 * (t - 25.0)
    if abs(nominal_ph - 9.18) < 0.25:
        return 9.180 - 0.0085 * (t - 25.0)
    return nominal_ph


def evaluate_nist_calibration(
    ph_points: Optional[Sequence[Dict[str, float]]] = None,
    ec_std_uscm: float = 1413.0,
    ec_meas_uscm: Optional[float] = None,
    temp_c: float = 25.0,
    ntu_points: Optional[Sequence[Dict[str, float]]] = None,
    ph_opamp_gain: float = 3.0426,
) -> Dict[str, Any]:
    """Perform NIST/IUPAC pH slope & asymmetry, ISO 7888 EC K-cell, and ISO 7027 NTU audit."""
    t_c = _clamp(_sf(temp_c, 25.0), 0.0, 60.0)
    ideal_slope_mv = 59.16 * ((t_c + 273.15) / 298.15)

    ph_res: Dict[str, Any] = {"calibrated": False}
    if ph_points and len(ph_points) >= 2:
        pts = sorted(
            [(float(p["ph"]), float(p["mv"])) for p in ph_points if "ph" in p and "mv" in p],
            key=lambda x: x[0],
        )
        if len(pts) >= 2:
            ph_lo = _iupac_buffer_ph(pts[0][0], t_c)
            ph_hi = _iupac_buffer_ph(pts[-1][0], t_c)
            mv_lo, mv_hi = pts[0][1], pts[-1][1]
            obs_slope = abs(mv_lo - mv_hi) / max(0.5, ph_hi - ph_lo)
            eff_ideal = ideal_slope_mv * max(1.0, float(ph_opamp_gain))
            slope_pct = _clamp((obs_slope / eff_ideal) * 100.0, 0.0, 130.0)
            mid_pt = min(pts, key=lambda x: abs(x[0] - 6.86))
            asym_mv = mid_pt[1] - 2500.0
            st = "PASS" if (slope_pct >= 85.0 and abs(asym_mv) <= 55.0 * ph_opamp_gain) else ("AGING_WARN" if slope_pct >= 72.0 else "REPLACE")
            ph_res = {
                "calibrated": True,
                "points_count": len(pts),
                "ideal_slope_mv_per_ph": round(eff_ideal, 2),
                "observed_slope_mv_per_ph": round(obs_slope, 2),
                "slope_pct": round(slope_pct, 1),
                "asymmetry_mv": round(asym_mv, 1),
                "status": st,
            }

    ec_res: Dict[str, Any] = {"calibrated": False}
    if ec_meas_uscm is not None and _sf(ec_meas_uscm, 0.0) > 10.0:
        alpha = 0.0191
        ec_25 = _sf(ec_meas_uscm) / (1.0 + alpha * (t_c - 25.0))
        k_cell = _sf(ec_std_uscm, 1413.0) / max(1.0, ec_25)
        ec_st = "PASS" if 0.80 <= k_cell <= 1.25 else "AGING_WARN"
        ec_res = {
            "calibrated": True,
            "ec_std_uscm": round(_sf(ec_std_uscm, 1413.0), 1),
            "ec_meas_25c_uscm": round(ec_25, 1),
            "k_cell": round(k_cell, 4),
            "alpha_per_c": alpha,
            "status": ec_st,
        }

    ntu_res: Dict[str, Any] = {"calibrated": False}
    if ntu_points and len(ntu_points) >= 3:
        pts_n = [(float(p["mv"]), float(p["ntu"])) for p in ntu_points if "mv" in p and "ntu" in p]
        xs = [p[0] / 1000.0 for p in pts_n]  # V
        ys = [p[1] for p in pts_n]
        n = len(pts_n)
        s_x = [sum(x ** k for x in xs) for k in range(5)]
        a_mat = [
            [s_x[4], s_x[3], s_x[2]],
            [s_x[3], s_x[2], s_x[1]],
            [s_x[2], s_x[1], float(n)],
        ]
        b_vec = [
            sum((xs[i] ** 2) * ys[i] for i in range(n)),
            sum(xs[i] * ys[i] for i in range(n)),
            sum(ys),
        ]
        coef = _solve_linear_system(a_mat, b_vec)
        if coef is not None:
            a_c, b_c, c_c = coef
            preds = [a_c * (x ** 2) + b_c * x + c_c for x in xs]
            y_mean = sum(ys) / n
            ss_tot = sum((y - y_mean) ** 2 for y in ys)
            ss_res = sum((ys[i] - preds[i]) ** 2 for i in range(n))
            r2 = 1.0 - (ss_res / ss_tot) if ss_tot > 1e-9 else 1.0
            ntu_res = {
                "calibrated": True,
                "points_count": n,
                "poly_v_to_ntu": [round(a_c, 3), round(b_c, 3), round(c_c, 3)],
                "r2": round(_clamp(r2, 0.0, 1.0), 4),
                "status": "PASS" if r2 >= 0.96 else "AGING_WARN",
            }

    statuses = [x.get("status") for x in (ph_res, ec_res, ntu_res) if x.get("calibrated")]
    if "REPLACE" in statuses:
        overall = "REPLACE"
    elif "AGING_WARN" in statuses:
        overall = "AGING_WARN"
    elif statuses:
        overall = "PASS"
    else:
        overall = "UNAVAILABLE"

    return {
        "ok": True,
        "ts_utc": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "temp_c": round(t_c, 2),
        "overall_status": overall,
        "ph": ph_res,
        "ec": ec_res,
        "ntu": ntu_res,
    }


# ============================================================================
# U47: Citation-Grounded Vietnamese Environmental Law Offline RAG Copilot
# ============================================================================

def evaluate_environmental_law_citations(sample: Dict[str, Any], water_body: str = "lake") -> Dict[str, Any]:
    """Deterministic legal lookup against QCVN 08:2023/BTNMT, QCVN 40:2021, ND 45/2022."""
    ph = _sf(sample.get("ph"), 0.0)
    do_v = _sf(sample.get("do"), 0.0)
    ntu = _sf(sample.get("ntu"), 0.0)
    tds = _sf(sample.get("tds"), 0.0)
    temp = _sf(sample.get("temp"), 0.0)
    wb = "lake" if str(water_body).strip().lower() in ("lake", "reservoir", "pond", "ho", "ao") else "river"
    table_ref = "QCVN 08:2023/BTNMT - Bang 3 (Ho/Ao)" if wb == "lake" else "QCVN 08:2023/BTNMT - Bang 2 (Song/Suoi)"

    grade = proto.calc_qcvn08_grade(ph, do_v, ntu, tds)
    citations: List[Dict[str, Any]] = []

    if ph > 0.1:
        if ph < 6.0 or ph > 8.5:
            citations.append({
                "param": "pH",
                "measured": round(ph, 2),
                "limit": "6.0 - 8.5 (Muc A/B/C); <6.0 hoac >8.5 -> Muc D",
                "source_doc": table_ref,
                "legal_status": "VIOLATION_QCVN08_D",
                "penalty_ref": "Nghi dinh 45/2022/ND-CP Dieu 18 (Vuot nguong quy chuan ky thuat moi truong)",
            })
        elif ph < 6.5:
            citations.append({
                "param": "pH",
                "measured": round(ph, 2),
                "limit": "6.5 - 8.5 (Muc A); 6.0 - 8.5 (Muc B)",
                "source_doc": table_ref,
                "legal_status": "GRADE_B",
                "penalty_ref": "Khong vuot nguong xa thai cong nghiep QCVN 40:2021 (6.0-9.0)",
            })

    if do_v > 0.1 and do_v < 6.0:
        st = "VIOLATION_QCVN08_D" if do_v < 4.0 else ("GRADE_C" if do_v < 5.0 else "GRADE_B")
        citations.append({
            "param": "DO",
            "measured": round(do_v, 2),
            "limit": ">= 6.0 mg/L (A), >= 5.0 (B), >= 4.0 (C), < 4.0 (D)",
            "source_doc": table_ref,
            "legal_status": st,
            "penalty_ref": "Luat BVMT 2020 (72/2020/QH14) Dieu 97 - Quan trac chat luong nuoc mat",
        })

    if temp > 40.0:
        citations.append({
            "param": "Nhiet do nuoc",
            "measured": round(temp, 2),
            "limit": "<= 40.0 C (Cot A/B nuoc thai cong nghiep)",
            "source_doc": "QCVN 40:2021/BTNMT - Bang 1",
            "legal_status": "THERMAL_VIOLATION",
            "penalty_ref": "Nghi dinh 45/2022/ND-CP Dieu 18 - Phat tang nang khi vuot quy chuan nhiet",
        })

    tech_ntu = proto.calc_tech_ref_grade(ntu, 0.0, water_body=wb)
    tech_tds = proto.calc_tech_ref_grade(0.0, tds, water_body=wb)
    if tech_ntu in ("C", "D") or tech_tds in ("C", "D"):
        citations.append({
            "param": "NTU / TDS (Tham chieu van hanh)",
            "measured": f"NTU={round(ntu, 1)}, TDS={round(tds, 0)} ppm",
            "limit": f"NTU cap ky thuat={tech_ntu}, TDS cap ky thuat={tech_tds} (khong thuoc bang phap ly QCVN 08:2023)",
            "source_doc": "Huong dan van hanh noi bo ChemStation AI",
            "legal_status": "OPERATIONAL_ALERT",
            "penalty_ref": "Can lay mau TSS/COD trong phong thi nghiem theo QCVN 08:2023 de ket luan phap ly",
        })

    violations = [c for c in citations if "VIOLATION" in c["legal_status"]]
    return {
        "ok": True,
        "water_body": wb,
        "qcvn_grade": grade,
        "violation_count": len(violations),
        "citations": citations,
        "legal_summary": (
            f"Phat hien {len(violations)} chi tieu vi pham muc D theo {table_ref}."
            if violations
            else f"Nuoc mat dat phan hang {grade} theo {table_ref}."
        ),
    }


# ============================================================================
# U48: Mekong Delta 3D Saltwater Wedge Intrusion & Halocline Stability
# ============================================================================

def calc_unesco_water_density(salinity_ppt: float, temp_c: float) -> float:
    """Simplified UNESCO (1981) IES-80 seawater density rho(S, T) at 1 atm in kg/m3."""
    t = _clamp(temp_c, 0.0, 40.0)
    s = _clamp(salinity_ppt, 0.0, 45.0)
    rho_w = 999.842594 + 6.793952e-2 * t - 9.095290e-3 * (t ** 2) + 1.001685e-4 * (t ** 3) - 1.120083e-6 * (t ** 4)
    a_t = 8.24493e-1 - 4.0899e-3 * t + 7.6438e-5 * (t ** 2) - 8.2467e-7 * (t ** 3)
    b_t = -5.72466e-3 + 1.0227e-4 * t - 1.6546e-6 * (t ** 2)
    c_0 = 4.8314e-4
    return rho_w + a_t * s + b_t * (s ** 1.5) + c_0 * (s ** 2)


def analyze_halocline_saltwater_wedge(
    profile: Optional[Dict[str, Any]],
    depth_surf_m: float = 0.3,
    depth_bot_m: float = 1.8,
) -> Dict[str, Any]:
    """Detect bottom saltwater wedge intrusion & compute Brunt-Vaisala N^2 stratification."""
    if not isinstance(profile, dict):
        return {"ok": False, "reason": "Chua co du lieu ho so 3 tang PRF."}
    s_l = profile.get("surface") or {}
    m_l = profile.get("mid") or {}
    b_l = profile.get("bottom") or {}

    tds_s = _sf(s_l.get("tds"), 0.0)
    tds_m = _sf(m_l.get("tds"), tds_s)
    tds_b = _sf(b_l.get("tds"), 0.0)
    t_s = _sf(s_l.get("temp"), 28.0) or 28.0
    t_b = _sf(b_l.get("temp"), t_s) or t_s
    if tds_s <= 0.1 and tds_b <= 0.1:
        return {"ok": False, "reason": "Du lieu TDS/EC 3 tang bang 0."}

    sal_s = round(tds_s * 0.001, 3)
    sal_m = round(tds_m * 0.001, 3)
    sal_b = round(tds_b * 0.001, 3)
    rho_s = calc_unesco_water_density(sal_s, t_s)
    rho_b = calc_unesco_water_density(sal_b, t_b)
    dz = max(0.2, abs(depth_bot_m - depth_surf_m))
    rho_avg = 0.5 * (rho_s + rho_b)
    n2 = (9.80665 / rho_avg) * ((rho_b - rho_s) / dz)
    d_sal = sal_b - sal_s

    wedge = (sal_b >= 1.0 and d_sal >= 0.5) or (d_sal >= 1.5)
    if sal_s >= 1.0:
        safe_depth = 0.0
        advisory = "Toan bo cot nuoc nhiem man (>= 1.0 ppt). Ngung bom tuoi cay an trai/lua."
    elif wedge:
        safe_depth = 0.5 if sal_m < 0.8 else 0.3
        advisory = f"CANH BAO NEM MAN TANG DAY ({sal_b:.2f} ppt o day vs {sal_s:.2f} ppt o mat). Chi hut bom tang mat <= {safe_depth:.1f}m."
    else:
        safe_depth = depth_bot_m
        advisory = "Chua phat hien nem man phan tang nguy hiem."

    return {
        "ok": True,
        "salinity_surf_ppt": sal_s,
        "salinity_mid_ppt": sal_m,
        "salinity_bot_ppt": sal_b,
        "delta_salinity_ppt": round(d_sal, 3),
        "rho_surf_kgm3": round(rho_s, 3),
        "rho_bot_kgm3": round(rho_b, 3),
        "brunt_vaisala_n2_s2": round(n2, 6),
        "saltwater_wedge_intrusion": wedge,
        "max_safe_intake_depth_m": safe_depth,
        "advisory_vi": advisory,
    }


# ============================================================================
# U50: Multivariate Industrial Shock Fingerprinting
# ============================================================================

def classify_industrial_shock(sample: Dict[str, Any], baseline: Optional[Dict[str, float]] = None) -> Dict[str, Any]:
    """Identify likely pollution source signature from multi-sensor anomaly vector."""
    base = baseline or {"ph": 7.2, "ec": 350.0, "ntu": 15.0, "dt": 0.0, "do": 6.5}
    ph = _sf(sample.get("ph"), 0.0)
    tds = _sf(sample.get("tds"), 0.0)
    ec = _sf(sample.get("ec"), tds * 2.0)
    ntu = _sf(sample.get("ntu"), 0.0)
    do_v = _sf(sample.get("do"), 0.0)
    dt_th = _sf(sample.get("thermal_delta_water_c", sample.get("thermal_dt_c", 0.0)), 0.0)

    if ph <= 0.1 and ec <= 0.1 and ntu <= 0.1:
        return {"ok": False, "shock_type": "NO_DATA", "label_vi": "Chua du cam bien", "confidence_pct": 0}

    d_ph = (ph - base["ph"]) if ph > 0.1 else 0.0
    d_ec = (ec - base["ec"]) if ec > 0.1 else 0.0
    d_ntu = (ntu - base["ntu"]) if ntu > 0.1 else 0.0
    d_do = (base["do"] - do_v) if do_v > 0.1 else 0.0

    scores = {
        "ACID_PLATING_HEAVY_METAL": max(0.0, -d_ph - 1.0) * 35.0 + _clamp(d_ec / 600.0, 0.0, 1.5) * 30.0 + (10.0 if ntu < 35.0 else 0.0),
        "ALKALINE_TEXTILE_DYE": max(0.0, d_ph - 1.2) * 35.0 + _clamp(d_ec / 600.0, 0.0, 1.5) * 25.0 + max(0.0, dt_th - 1.0) * 15.0,
        "ORGANIC_LIVESTOCK_SEWAGE": max(0.0, d_do - 1.5) * 25.0 + _clamp(d_ntu / 45.0, 0.0, 1.5) * 25.0 + _clamp(d_ec / 400.0, 0.0, 1.5) * 20.0,
        "CONSTRUCTION_SILT_RUNOFF": _clamp(d_ntu / 50.0, 0.0, 2.0) * 40.0 + (20.0 if abs(d_ph) < 0.8 and d_ec < 450.0 else 0.0),
        "THERMAL_COOLING_DISCHARGE": max(0.0, dt_th - 1.8) * 30.0,
    }
    best_k = max(scores, key=lambda k: scores[k])
    top_score = scores[best_k]
    labels = {
        "ACID_PLATING_HEAVY_METAL": "Nghi ngo xa thai Axit / Xi ma kim loai nang",
        "ALKALINE_TEXTILE_DYE": "Nghi ngo nuoc thai Kiem / Det nhuom",
        "ORGANIC_LIVESTOCK_SEWAGE": "Nghi ngo nuoc thai Huu co / Chan nuoi",
        "CONSTRUCTION_SILT_RUNOFF": "Rui ro rua troi bun dat / Cat xay dung",
        "THERMAL_COOLING_DISCHARGE": "Nghi ngo xa nuoc nong / Lam mat cong nghiep",
    }
    actions = {
        "ACID_PLATING_HEAVY_METAL": "Kich hoat lay mau phap ly ngay & doi chieu QCVN 40:2021.",
        "ALKALINE_TEXTILE_DYE": "Chup anh be mat ESP32-CAM & do nhiet MLX90614 tim hong xa.",
        "ORGANIC_LIVESTOCK_SEWAGE": "Kiem tra DO tang day & canh bao thieu oxy ca nuoi.",
        "CONSTRUCTION_SILT_RUNOFF": "Suc rua dau do sau khao sat tranh bam bun cam bien quang.",
        "THERMAL_COOLING_DISCHARGE": "Quet luoi quanh diem nong nhiet de khoa toa do mieng cong.",
    }
    if top_score < 28.0:
        return {
            "ok": True,
            "shock_type": "NORMAL_BACKGROUND",
            "label_vi": "Nen nuoc tu nhien binh thuong",
            "confidence_pct": int(round(100.0 - top_score)),
            "scores": {k: round(v, 1) for k, v in scores.items()},
            "recommended_action": "Tiep tuc giam sat dinh ky.",
        }

    return {
        "ok": True,
        "shock_type": best_k,
        "label_vi": labels[best_k],
        "confidence_pct": int(round(_clamp(top_score, 35.0, 98.0))),
        "scores": {k: round(v, 1) for k, v in scores.items()},
        "recommended_action": actions[best_k],
    }


# ============================================================================
# U51: Aquaculture Smart Cage Advisor (Emerson 1975 NH3 Toxicity + SSI)
# ============================================================================

def evaluate_aquaculture_advisory(
    ph: float,
    temp_c: float,
    do_val: float,
    tds: float,
    tan_mgl: float = 1.0,
    species: str = "shrimp",
) -> Dict[str, Any]:
    """Calculate unionized NH3 toxicity (Emerson et al., 1975) & Species Survival Index."""
    t_c = _clamp(_sf(temp_c, 28.0), 5.0, 42.0)
    ph_v = _clamp(_sf(ph, 7.2), 3.0, 11.5)
    do_v = max(0.0, _sf(do_val, 0.0))
    tds_v = max(0.0, _sf(tds, 0.0))
    tan_v = max(0.0, _sf(tan_mgl, 1.0))

    t_k = t_c + 273.15
    ionic_strength = 0.0000199 * tds_v
    pka = 0.09018 + (2729.92 / t_k) + 0.1552 * ionic_strength
    f_nh3 = 1.0 / (1.0 + (10.0 ** (pka - ph_v)))
    nh3_mgl = tan_v * f_nh3

    sp = "pangasius" if str(species).strip().lower() in ("pangasius", "catra", "fish", "ca") else "shrimp"
    nh3_limit = 0.10 if sp == "pangasius" else 0.05
    max_safe_tan = nh3_limit / max(1e-6, f_nh3)

    do_target = 3.5 if sp == "pangasius" else 4.5
    ph_opt = (6.5, 8.0) if sp == "pangasius" else (7.5, 8.3)
    s_do = _clamp((do_v / do_target) * 100.0, 0.0, 100.0) if do_v > 0.1 else 70.0
    if ph_opt[0] <= ph_v <= ph_opt[1]:
        s_ph = 100.0
    else:
        dist_ph = min(abs(ph_v - ph_opt[0]), abs(ph_v - ph_opt[1]))
        s_ph = _clamp(100.0 - dist_ph * 45.0, 0.0, 100.0)
    s_nh3 = _clamp((1.0 - (nh3_mgl / (nh3_limit * 2.0))) * 100.0, 0.0, 100.0)
    ssi = round(0.45 * s_do + 0.30 * s_ph + 0.25 * s_nh3, 1)

    if nh3_mgl > nh3_limit or (0.1 < do_v < 3.0) or ssi < 50.0:
        risk = "NGUY_HIEM"
        advice = "Bat quat nuoc toi da, giam/cat cu an va kiem tra thay nuoc giam NH3 doc!"
    elif nh3_mgl > 0.7 * nh3_limit or ssi < 75.0:
        risk = "CANH_BAO"
        advice = "Theo doi sat DO ve dem va kiem soat pH chieu tranh tang doc to NH3."
    else:
        risk = "AN_TOAN"
        advice = "Thong so ao nuoi on dinh trong nguong an toan."

    return {
        "ok": True,
        "species": sp,
        "pka": round(pka, 3),
        "nh3_fraction_pct": round(f_nh3 * 100.0, 2),
        "tan_assumed_mgl": round(tan_v, 2),
        "unionized_nh3_mgl": round(nh3_mgl, 4),
        "nh3_safe_limit_mgl": nh3_limit,
        "max_safe_tan_mgl": round(min(50.0, max_safe_tan), 2),
        "ssi": ssi,
        "risk": risk,
        "advice_vi": advice,
    }


# ============================================================================
# U52: Mann-Kendall Trend + Sen's Slope + Pettitt Change-Point Detection
# ============================================================================

def compute_mann_kendall_pettitt(values: Sequence[float]) -> Dict[str, Any]:
    """Non-parametric WMO/EPA trend and sudden change-point statistical test."""
    xs = [_sf(v, float("nan")) for v in values]
    xs = [v for v in xs if math.isfinite(v)]
    n = len(xs)
    if n < 5:
        return {"ok": False, "reason": "Can toi thieu 5 diem chuoi thoi gian cho Mann-Kendall.", "n": n}

    s_stat = 0
    slopes: List[float] = []
    for i in range(n - 1):
        for j in range(i + 1, n):
            diff = xs[j] - xs[i]
            if diff > 0.0:
                s_stat += 1
            elif diff < 0.0:
                s_stat -= 1
            slopes.append(diff / (j - i))

    counts: Dict[float, int] = {}
    for v in xs:
        counts[v] = counts.get(v, 0) + 1
    tie_corr = sum(c * (c - 1) * (2 * c + 5) for c in counts.values() if c > 1)
    var_s = max(1e-9, (n * (n - 1) * (2 * n + 5) - tie_corr) / 18.0)

    if s_stat > 0:
        z_mk = (s_stat - 1.0) / math.sqrt(var_s)
    elif s_stat < 0:
        z_mk = (s_stat + 1.0) / math.sqrt(var_s)
    else:
        z_mk = 0.0
    p_mk = math.erfc(abs(z_mk) / math.sqrt(2.0))

    slopes.sort()
    mid = len(slopes) // 2
    sen_slope = slopes[mid] if (len(slopes) % 2 == 1) else 0.5 * (slopes[mid - 1] + slopes[mid])

    k_n = 0
    cp_idx = 0
    for t_idx in range(n - 1):
        u_val = 0
        for i in range(t_idx + 1):
            for j in range(t_idx + 1, n):
                if xs[i] < xs[j]:
                    u_val -= 1
                elif xs[i] > xs[j]:
                    u_val += 1
        if abs(u_val) > k_n:
            k_n = abs(u_val)
            cp_idx = t_idx
    p_pettitt = min(1.0, 2.0 * math.exp((-6.0 * (k_n ** 2)) / ((n ** 3) + (n ** 2))))

    if p_mk < 0.05 and z_mk > 0:
        trend_lbl = "TANG_CO_Y_NGHIA"
    elif p_mk < 0.05 and z_mk < 0:
        trend_lbl = "GIAM_CO_Y_NGHIA"
    else:
        trend_lbl = "ON_DINH"

    return {
        "ok": True,
        "n": n,
        "s_stat": s_stat,
        "z_mk": round(z_mk, 3),
        "p_mk": round(p_mk, 4),
        "sen_slope": round(sen_slope, 4),
        "trend": trend_lbl,
        "pettitt_k": k_n,
        "change_point_idx": cp_idx,
        "p_pettitt": round(p_pettitt, 4),
    }


# ============================================================================
# U54: Standardized Scientific FAIR / CF-1.8 Bundle Exporter
# ============================================================================

def build_fair_science_bundle(
    records: Sequence[Dict[str, Any]],
    cal_audit: Optional[Dict[str, Any]] = None,
    chain_status: Optional[Dict[str, Any]] = None,
) -> Dict[str, Any]:
    """Export SeaDataNet/QARTOD + CF-1.8 trajectoryProfile + Schema.org Dataset JSON-LD."""
    coords = []
    vars_data: Dict[str, List[Any]] = {
        "ph": [], "ph_qc": [],
        "tds_ppm": [], "turbidity_ntu": [],
        "sea_water_temperature": [],
        "dissolved_oxygen_sat_ref": [],
        "dissolved_oxygen_measured": [],
        "vn_wqi": [], "qcvn_08_2023_grade": [],
    }
    for rec in records:
        coords.append({
            "time": rec.get("timestamp") or rec.get("ts_iso") or "",
            "lat": round(_sf(rec.get("lat"), 0.0), 6),
            "lon": round(_sf(rec.get("lng"), 0.0), 6),
            "depth": round(_sf(rec.get("dep"), 0.0), 2),
        })
        ph = _sf(rec.get("ph"), 0.0)
        has_do_hw = bool(rec.get("has_do_hw"))
        do_v = round(_sf(rec.get("do"), 0.0), 2)
        qc_flag = 1 if (1.0 <= ph <= 13.5 and _sf(rec.get("adf"), 0.0) == 0.0) else (4 if _sf(rec.get("adf"), 0.0) > 0 else 2)
        vars_data["ph"].append(round(ph, 2))
        vars_data["ph_qc"].append(qc_flag)
        vars_data["tds_ppm"].append(round(_sf(rec.get("tds"), 0.0), 1))
        vars_data["turbidity_ntu"].append(round(_sf(rec.get("ntu"), 0.0), 1))
        vars_data["sea_water_temperature"].append(round(_sf(rec.get("temp"), 0.0), 2))
        vars_data["dissolved_oxygen_sat_ref"].append(None if has_do_hw else do_v)
        vars_data["dissolved_oxygen_measured"].append(do_v if has_do_hw else None)
        vars_data["vn_wqi"].append(int(round(_sf(rec.get("wqi", rec.get("vn_wqi")), 0.0))))
        vars_data["qcvn_08_2023_grade"].append(str(rec.get("qcvn") or "--"))

    return {
        "conventions": "CF-1.8, ACDD-1.3, QARTOD",
        "featureType": "trajectoryProfile",
        "generated_utc": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "json_ld_dataset": {
            "@context": "https://schema.org/",
            "@type": "Dataset",
            "name": "ChemStation AI USV Surface & Stratified Water Quality Dataset",
            "license": "https://creativecommons.org/licenses/by/4.0/",
            "measurementTechnique": "Autonomous USV 3-layer winch + LoRa/4G telemetry + SHA-256 chain",
            "variableMeasured": ["pH", "TDS", "Turbidity NTU", "Water Temperature", "DO_sat_ref", "VN-WQI"],
        },
        "calibration_audit": cal_audit or {"calibrated": False},
        "evidence_chain": chain_status or {"valid": True, "checked_rows": 0},
        "record_count": len(coords),
        "coordinates": coords,
        "variables": vars_data,
    }


# ============================================================================
# U45: Odum Diel Metabolism ODE Forecast (24h Pre-Dawn Hypoxia & HAB Risk)
# ============================================================================

def forecast_odum_diel_do_hab(
    current_do: float,
    temp_c: float,
    tds: float,
    ph: float,
    algae_pct: float = 0.0,
    start_hour: float = 14.0,
    horizon_hours: int = 24,
) -> Dict[str, Any]:
    """Integrate Odum diurnal DO metabolism ODE to predict pre-dawn hypoxia & HAB risk."""
    t_c = _clamp(_sf(temp_c, 28.0), 5.0, 42.0)
    do_now = _clamp(_sf(current_do, 0.0), 0.0, 18.0)
    tds_v = max(0.0, _sf(tds, 0.0))
    ph_v = _clamp(_sf(ph, 7.2), 3.0, 11.5)
    alg = _clamp(_sf(algae_pct, 0.0), 0.0, 100.0)
    if do_now <= 0.05:
        return {"ok": False, "reason": "Chua co du lieu DO hop le de mo phong Odum 24h."}

    do_sat = proto.do_saturation_mgl(t_c, tds_v)
    hrs = max(6, min(48, int(horizon_hours or 24)))
    h0 = float(start_hour) % 24.0

    # Photosynthetic boost scaled by observed surface algae / elevated daytime pH
    p_max = 0.28 + 0.008 * alg + max(0.0, ph_v - 7.8) * 0.14
    r_20 = 0.22 + 0.006 * alg
    r_t = r_20 * (1.06 ** (t_c - 20.0))
    k_a = 0.12

    do_cur = do_now
    series: List[Dict[str, Any]] = []
    min_do = do_cur
    min_hr = h0
    hours_to_hypoxia: Optional[int] = None

    for step in range(1, hrs + 1):
        h = (h0 + step) % 24.0
        light = max(0.0, math.sin(math.pi * (h - 6.0) / 12.0)) if 6.0 <= h <= 18.0 else 0.0
        photo = p_max * math.tanh(2.5 * light)
        re_aer = k_a * (do_sat - do_cur)
        do_cur = _clamp(do_cur + (photo - r_t + re_aer), 0.2, 16.0)
        series.append({"offset_h": step, "hour": round(h, 1), "do_pred": round(do_cur, 2)})
        if do_cur < min_do:
            min_do = do_cur
            min_hr = h
        if hours_to_hypoxia is None and do_cur < 3.5:
            hours_to_hypoxia = step

    hab_risk = _clamp(alg * 0.85 + max(0.0, ph_v - 8.2) * 28.0 + max(0.0, 4.0 - min_do) * 18.0, 0.0, 100.0)
    hab_lvl = "NGUY_HIEM" if (hab_risk >= 65.0 or min_do < 3.0) else ("CANH_BAO" if hab_risk >= 35.0 or min_do < 4.2 else "AN_TOAN")

    return {
        "ok": True,
        "start_hour": round(h0, 1),
        "horizon_hours": hrs,
        "do_sat_mgl": round(do_sat, 2),
        "min_predawn_do": round(min_do, 2),
        "min_do_hour": round(min_hr, 1),
        "hours_to_hypoxia": hours_to_hypoxia,
        "hab_risk_pct": int(round(hab_risk)),
        "hab_level": hab_lvl,
        "forecast": series,
    }


# ============================================================================
# U49: Carlson Trophic State Index (TSI) & Eutrophic CO2 / CH4 Emission Flux
# ============================================================================

def estimate_tsi_and_ghg_flux(
    ntu: float,
    ph: float,
    temp_c: float,
    do_bot_mgl: float = 6.0,
    depth_m: float = 1.8,
    algae_pct: float = 0.0,
) -> Dict[str, Any]:
    """Estimate Carlson TSI trophic state and water-air CO2 / benthic CH4 fluxes."""
    ntu_v = max(0.0, _sf(ntu, 0.0))
    ph_v = _clamp(_sf(ph, 7.2), 3.0, 11.5)
    t_c = _clamp(_sf(temp_c, 28.0), 5.0, 45.0)
    do_b = max(0.0, _sf(do_bot_mgl, 6.0))
    z_m = _clamp(_sf(depth_m, 1.8), 0.2, 50.0)
    alg = _clamp(_sf(algae_pct, 0.0), 0.0, 100.0)

    if ntu_v <= 0.05 and alg <= 0.0:
        return {"ok": False, "reason": "Chua co du lieu NTU/tao de uoc luong TSI & KNK."}

    sd_m = _clamp(24.5 * (max(0.5, ntu_v) ** -0.72), 0.1, 12.0)
    tsi = _clamp(60.0 - 14.41 * math.log(sd_m) + 0.18 * alg, 0.0, 100.0)
    if tsi >= 70.0:
        trophic = "HYPEREUTROPHIC"
    elif tsi >= 50.0:
        trophic = "EUTROPHIC"
    elif tsi >= 40.0:
        trophic = "MESOTROPHIC"
    else:
        trophic = "OLIGOTROPHIC"

    # Surface CO2 diffusive flux driven by pH departure from atmospheric pCO2 (~420 uatm, eq pH ~8.1)
    pco2_water_uatm = 420.0 * (10.0 ** (8.1 - ph_v))
    co2_flux_mmol_m2_day = round(_clamp(0.018 * (pco2_water_uatm - 420.0), -60.0, 350.0), 2)

    # Benthic methane ebullition/diffusion triggered under anoxic bottom conditions (< 2.5 mg/L)
    anoxic_factor = _clamp((2.5 - do_b) / 2.5, 0.0, 1.0) if do_b > 0.05 else 0.0
    ch4_flux_mg_m2_day = round(anoxic_factor * 85.0 * (2.4 ** ((t_c - 20.0) / 10.0)) * math.exp(-0.22 * z_m), 2)
    co2e_g_m2_day = round((co2_flux_mmol_m2_day * 0.044) + (ch4_flux_mg_m2_day * 0.028), 3)

    return {
        "ok": True,
        "secchi_est_m": round(sd_m, 2),
        "carlson_tsi": round(tsi, 1),
        "trophic_state": trophic,
        "co2_flux_mmol_m2_day": co2_flux_mmol_m2_day,
        "ch4_flux_mg_m2_day": ch4_flux_mg_m2_day,
        "co2e_g_m2_day": co2e_g_m2_day,
    }


# ============================================================================
# U53: Hydraulic Bathymetry Volume & DEM-of-Difference (DoD) Siltation Solver
# ============================================================================

def compute_bathymetry_volume_dod(
    current_points: Sequence[Dict[str, Any]],
    baseline_points: Optional[Sequence[Dict[str, Any]]] = None,
    cell_area_m2: float = 4.0,
    sigma_z_m: float = 0.05,
) -> Dict[str, Any]:
    """Compute reservoir water volume and DEM-of-Difference siltation/erosion volume."""
    cur_depths = [max(0.0, _sf(p.get("dep", p.get("depth")), -1.0)) for p in (current_points or [])]
    cur_depths = [d for d in cur_depths if d > 0.0]
    if not cur_depths:
        return {"ok": False, "reason": "Chua co du lieu do sau thuy am/toi > 0m."}

    area_cell = _clamp(_sf(cell_area_m2, 4.0), 0.25, 1000.0)
    vol_cur = sum(cur_depths) * area_cell
    mean_d = sum(cur_depths) / len(cur_depths)
    max_d = max(cur_depths)

    out: Dict[str, Any] = {
        "ok": True,
        "samples": len(cur_depths),
        "cell_area_m2": area_cell,
        "volume_m3": round(vol_cur, 2),
        "mean_depth_m": round(mean_d, 3),
        "max_depth_m": round(max_d, 3),
        "dod_available": False,
    }

    if baseline_points:
        base_depths = [max(0.0, _sf(p.get("dep", p.get("depth")), -1.0)) for p in baseline_points]
        base_depths = [d for d in base_depths if d > 0.0]
        if base_depths:
            n_cmp = min(len(cur_depths), len(base_depths))
            lod_m = 1.96 * math.sqrt(2.0) * max(0.01, _sf(sigma_z_m, 0.05))
            silt_m3 = 0.0
            erosion_m3 = 0.0
            for i in range(n_cmp):
                dz = base_depths[i] - cur_depths[i]  # positive means shallower -> siltation
                if abs(dz) >= lod_m:
                    if dz > 0:
                        silt_m3 += dz * area_cell
                    else:
                        erosion_m3 += abs(dz) * area_cell
            net_silt = silt_m3 - erosion_m3
            st = "BOI_LANG" if net_silt > 0.5 else ("XOI_LO" if net_silt < -0.5 else "ON_DINH")
            out.update({
                "dod_available": True,
                "lod_95_m": round(lod_m, 3),
                "siltation_m3": round(silt_m3, 2),
                "erosion_m3": round(erosion_m3, 2),
                "delta_volume_m3": round(net_silt, 2),
                "status": st,
            })
    return out


# ============================================================================
# U42: Tabular CUSUM Predictive Sensor Zero-Drift & Biofouling Detector
# ============================================================================

def compute_cusum_sensor_drift(
    values: Sequence[float],
    target_mean: Optional[float] = None,
    k_sigma: float = 0.5,
    h_sigma: float = 4.0,
) -> Dict[str, Any]:
    """Detect gradual electrode drift or biofouling before saturation occurs."""
    xs = [_sf(v, float("nan")) for v in values]
    xs = [v for v in xs if math.isfinite(v)]
    if len(xs) < 8:
        return {"ok": False, "drift_detected": False, "reason": "Can >= 8 mau de kiem dinh CUSUM."}

    ref_n = max(4, len(xs) // 3)
    ref = xs[:ref_n]
    mu = float(target_mean) if target_mean is not None else (sum(ref) / len(ref))
    var = sum((v - mu) ** 2 for v in ref) / max(1, len(ref) - 1)
    sigma = max(0.08, math.sqrt(var))

    k_val = float(k_sigma) * sigma
    h_val = float(h_sigma) * sigma
    c_pos = 0.0
    c_neg = 0.0
    max_pos = 0.0
    max_neg = 0.0
    for v in xs[ref_n:]:
        c_pos = max(0.0, c_pos + (v - mu) - k_val)
        c_neg = max(0.0, c_neg + (mu - v) - k_val)
        max_pos = max(max_pos, c_pos)
        max_neg = max(max_neg, c_neg)

    drift = (max_pos > h_val) or (max_neg > h_val)
    direction = "UP" if max_pos >= max_neg else "DOWN"
    return {
        "ok": True,
        "baseline_mean": round(mu, 3),
        "sigma": round(sigma, 3),
        "cusum_pos": round(max_pos, 3),
        "cusum_neg": round(max_neg, 3),
        "threshold": round(h_val, 3),
        "drift_detected": drift,
        "direction": direction if drift else "NONE",
        "recommend_clean": drift,
    }


def build_full_science_intelligence(
    sample: Dict[str, Any],
    history_rows: Sequence[Dict[str, Any]],
    profile: Optional[Dict[str, Any]] = None,
    tan_mgl: float = 1.0,
    species: str = "shrimp",
    water_body: str = "lake",
) -> Dict[str, Any]:
    """Unified Stage-1+Full science payload combining U42-U53."""
    pts = list(history_rows or [])
    if sample and abs(_sf(sample.get("lat"), 0.0)) > 0.001:
        pts.append(sample)
    wqi_series = [_sf(r.get("wqi", r.get("vn_wqi")), float("nan")) for r in pts]
    wqi_series = [v for v in wqi_series if math.isfinite(v) and v > 0.0]
    ph_series = [_sf(r.get("ph"), float("nan")) for r in pts]
    ph_series = [v for v in ph_series if math.isfinite(v) and v > 0.1]
    bot_do = _sf(((profile or {}).get("bottom") or {}).get("do"), _sf((sample or {}).get("do"), 6.0))
    alg_pct = _sf(((sample or {}).get("cam_ai") or {}).get("algae_pct"), 0.0)

    return {
        "ok": True,
        "kriging_active_learning": recommend_active_learning_waypoint(
            pts,
            current_lat=_sf(sample.get("lat"), 0.0) if sample else None,
            current_lng=_sf(sample.get("lng"), 0.0) if sample else None,
            metric="wqi",
        ),
        "plume_source_pde": localize_discharge_source(pts, metric="tds"),
        "legal_citations": evaluate_environmental_law_citations(sample or {}, water_body=water_body),
        "halocline_wedge": analyze_halocline_saltwater_wedge(profile),
        "industrial_shock": classify_industrial_shock(sample or {}),
        "aquaculture_nh3": evaluate_aquaculture_advisory(
            ph=_sf(sample.get("ph"), 7.2),
            temp_c=_sf(sample.get("temp"), 28.0),
            do_val=_sf(sample.get("do"), 6.0),
            tds=_sf(sample.get("tds"), 250.0),
            tan_mgl=tan_mgl,
            species=species,
        ),
        "mann_kendall_wqi": compute_mann_kendall_pettitt(wqi_series[-40:]),
        "odum_hab_24h": forecast_odum_diel_do_hab(
            current_do=_sf(sample.get("do"), 0.0),
            temp_c=_sf(sample.get("temp"), 28.0),
            tds=_sf(sample.get("tds"), 240.0),
            ph=_sf(sample.get("ph"), 7.2),
            algae_pct=alg_pct,
        ),
        "tsi_ghg": estimate_tsi_and_ghg_flux(
            ntu=_sf(sample.get("ntu"), 0.0),
            ph=_sf(sample.get("ph"), 7.2),
            temp_c=_sf(sample.get("temp"), 28.0),
            do_bot_mgl=bot_do,
            depth_m=max(0.5, _sf(sample.get("dep"), 1.8)),
            algae_pct=alg_pct,
        ),
        "cusum_ph_drift": compute_cusum_sensor_drift(ph_series[-40:]),
    }
