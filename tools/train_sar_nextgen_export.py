#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Next-Gen Edge AI Helpers (U27 Multispectral NDCI/NDWI, U28 Hard-Example Mining, U30 UDCP, U32 Hydrophone)."""

from __future__ import annotations

import math
from typing import Any, Dict


def calc_ndci_ndwi(r665: float, r708: float, r_green: float, r_nir: float) -> Dict[str, Any]:
    """U27: Disambiguate Chlorophyll-a algae blooms from inorganic suspended silt using Red-Edge & NIR."""
    denom_ndci = r708 + r665
    ndci = ((r708 - r665) / denom_ndci) if abs(denom_ndci) > 1e-6 else 0.0
    denom_ndwi = r_green + r_nir
    ndwi = ((r_green - r_nir) / denom_ndwi) if abs(denom_ndwi) > 1e-6 else 0.0
    is_algae = ndci > 0.12 and ndwi > -0.1
    return {
        "ndci": round(ndci, 4),
        "ndwi": round(ndwi, 4),
        "algae_confirmed": is_algae,
        "surface_water_confirmed": ndwi > 0.0,
    }


def should_mine_hard_example(
    person_prob_pct: float,
    thermal_obj_c: float,
    ntu: float,
    ai_label: str = "NUOC SACH",
) -> Dict[str, Any]:
    """U28: Decide whether an edge frame is uncertain or disagrees with thermal/turbidity sensors."""
    p = float(person_prob_pct or 0.0)
    t_obj = float(thermal_obj_c or 0.0)
    ntu_v = float(ntu or 0.0)
    lbl = str(ai_label or "").upper()

    uncertain_sar = 30.0 <= p <= 65.0
    thermal_disagreement = (32.5 <= t_obj <= 42.5) and p < 35.0
    turbidity_disagreement = (ntu_v >= 80.0) and ("SACH" in lbl or "CLEAR" in lbl)
    mine = uncertain_sar or thermal_disagreement or turbidity_disagreement
    reasons = []
    if uncertain_sar:
        reasons.append("UNCERTAIN_SAR_PROB")
    if thermal_disagreement:
        reasons.append("THERMAL_VISION_MISMATCH")
    if turbidity_disagreement:
        reasons.append("NTU_VISION_MISMATCH")
    return {"mine": mine, "reasons": reasons}


def estimate_beer_lambert_red_gain(ntu: float, depth_m: float = 0.5) -> float:
    """U30: Estimate underwater red-channel restoration gain using measured NTU turbidity prior."""
    ntu_c = max(0.0, min(500.0, float(ntu or 0.0)))
    d_c = max(0.1, min(5.0, float(depth_m or 0.5)))
    beta_red = 0.35 + 0.012 * ntu_c
    gain = math.exp(min(2.2, beta_red * d_c * 0.55))
    return round(min(4.5, max(1.0, gain)), 3)


def classify_hydrophone_bands(low_50_400hz: float, mid_1_8khz: float, splash_impulse: float) -> Dict[str, Any]:
    """U32: Classify underwater/surface acoustic energy into boat, illegal pump, SAR splash, or ambient."""
    l_e = max(0.0, float(low_50_400hz or 0.0))
    m_e = max(0.0, float(mid_1_8khz or 0.0))
    s_e = max(0.0, float(splash_impulse or 0.0))

    if s_e >= 0.72:
        cls = "SAR_SPLASH_DISTRESS"
    elif m_e >= 0.65:
        cls = "ILLEGAL_PUMP_CAVITATION"
    elif l_e >= 0.68:
        cls = "MOTORBOAT_PROPELLER"
    else:
        cls = "AMBIENT_WATER"
    return {"class": cls, "low_band": round(l_e, 3), "mid_band": round(m_e, 3), "splash": round(s_e, 3)}
