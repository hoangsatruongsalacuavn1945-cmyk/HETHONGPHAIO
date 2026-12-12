#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
PyTorch -> Symmetric INT8 TinyML Training Pipeline for ESP32-CAM Person Detection (SAR).
Produces PROGMEM C++ weights (`src/esp32_cam/person_model_weights.h`) and quantitative
evaluation report (`models/person_tinyml_report.json`).
"""

import argparse
import datetime as dt
import json
import os
import random
import sys

import cv2
import numpy as np
from sklearn.metrics import accuracy_score, confusion_matrix, f1_score, precision_score, recall_score, roc_auc_score
import torch
import torch.nn as nn
import torch.nn.functional as F
from torch.utils.data import DataLoader, TensorDataset


INPUT_SIZE = 24
NUM_CLASSES = 2


class TinyPersonNet(nn.Module):
    """Lightweight depthwise-separable CNN aligned 1:1 with ESP32-CAM C++ INT8 inference."""

    def __init__(self):
        super().__init__()
        self.conv1 = nn.Conv2d(3, 8, kernel_size=3, stride=2, padding=1, bias=True)
        self.bn1 = nn.BatchNorm2d(8)

        self.dw2 = nn.Conv2d(8, 8, kernel_size=3, stride=2, padding=1, groups=8, bias=True)
        self.bn_dw2 = nn.BatchNorm2d(8)
        self.pw2 = nn.Conv2d(8, 16, kernel_size=1, stride=1, padding=0, bias=True)
        self.bn_pw2 = nn.BatchNorm2d(16)

        self.dw3 = nn.Conv2d(16, 16, kernel_size=3, stride=2, padding=1, groups=16, bias=True)
        self.bn_dw3 = nn.BatchNorm2d(16)
        self.pw3 = nn.Conv2d(16, 24, kernel_size=1, stride=1, padding=0, bias=True)
        self.bn_pw3 = nn.BatchNorm2d(24)

        self.head = nn.Linear(24, NUM_CLASSES, bias=True)

    def forward(self, x: torch.Tensor, capture_acts: dict | None = None) -> torch.Tensor:
        x1 = F.relu(self.bn1(self.conv1(x)))
        x2_dw = F.relu(self.bn_dw2(self.dw2(x1)))
        x2_pw = F.relu(self.bn_pw2(self.pw2(x2_dw)))
        x3_dw = F.relu(self.bn_dw3(self.dw3(x2_pw)))
        x3_pw = F.relu(self.bn_pw3(self.pw3(x3_dw)))
        if capture_acts is not None:
            capture_acts["x1"] = x1.detach()
            capture_acts["x2_dw"] = x2_dw.detach()
            capture_acts["x2_pw"] = x2_pw.detach()
            capture_acts["x3_dw"] = x3_dw.detach()
            capture_acts["x3_pw"] = x3_pw.detach()
        pooled = x3_pw.mean(dim=(2, 3))
        return self.head(pooled)


def _synth_water_backdrop(rng: np.random.Generator, size: int = 96) -> np.ndarray:
    base_palette = rng.choice(["pond_green", "lake_blue", "mud_brown", "dusk_dark"], p=[0.35, 0.35, 0.2, 0.1])
    if base_palette == "pond_green":
        bg_col = np.array([rng.uniform(35, 90), rng.uniform(75, 135), rng.uniform(30, 85)])
    elif base_palette == "lake_blue":
        bg_col = np.array([rng.uniform(45, 95), rng.uniform(70, 125), rng.uniform(75, 145)])
    elif base_palette == "mud_brown":
        bg_col = np.array([rng.uniform(75, 130), rng.uniform(60, 100), rng.uniform(40, 75)])
    else:
        bg_col = np.array([rng.uniform(18, 45), rng.uniform(22, 52), rng.uniform(25, 58)])

    img = np.zeros((size, size, 3), dtype=np.float32)
    yy, xx = np.mgrid[0:size, 0:size]
    grad = np.linspace(0.85, 1.15, size)[:, None, None]
    img += bg_col[None, None, :] * grad

    # Water ripples & horizon
    if rng.random() < 0.7:
        freq = rng.uniform(0.25, 0.7)
        phase = rng.uniform(0, 6.28)
        wave = np.sin(yy * freq + phase) * rng.uniform(4.0, 14.0)
        img += wave[:, :, None]
    if rng.random() < 0.4:
        hy = int(rng.integers(10, size // 3))
        sky = np.array([rng.uniform(140, 220), rng.uniform(155, 225), rng.uniform(170, 235)])
        img[:hy, :, :] = sky

    # Sun glare streaks / floating algae patches
    for _ in range(int(rng.integers(0, 4))):
        gx, gy = int(rng.integers(8, size - 8)), int(rng.integers(8, size - 8))
        rad = int(rng.integers(3, 11))
        if rng.random() < 0.55:
            cv2.ellipse(img, (gx, gy), (rad * 2, max(2, rad // 2)), float(rng.uniform(-25, 25)), 0, 360, (235, 235, 220), -1)
        else:
            cv2.circle(img, (gx, gy), rad, (30, rng.uniform(140, 195), 35), -1)

    noise = rng.normal(0.0, rng.uniform(2.0, 9.0), size=img.shape)
    return np.clip(img + noise, 0, 255).astype(np.uint8)


def _draw_synthetic_person_legacy_placeholder():
    pass


def _draw_synthetic_person(img: np.ndarray, rng: np.random.Generator) -> np.ndarray:
    h, w, _ = img.shape
    cx = int(rng.integers(w // 4, (3 * w) // 4))
    cy = int(rng.integers(h // 3, (3 * h) // 4))
    scale = rng.uniform(0.75, 1.55)
    half_submerged = rng.random() < 0.40

    # Skin/head + hair + high-contrast shirt or SAR orange/yellow lifejacket
    skin = tuple(int(c) for c in (rng.integers(145, 235), rng.integers(100, 185), rng.integers(75, 150)))
    hair = (int(rng.integers(18, 42)), int(rng.integers(16, 36)), int(rng.integers(14, 34)))
    if rng.random() < 0.50:
        # High-visibility orange/yellow lifejacket
        torso = (int(rng.integers(210, 255)), int(rng.integers(75, 215)), int(rng.integers(10, 55)))
    elif rng.random() < 0.55:
        torso = (int(rng.integers(180, 248)), int(rng.integers(180, 248)), int(rng.integers(185, 252)))
    else:
        torso = (int(rng.integers(25, 115)), int(rng.integers(45, 150)), int(rng.integers(130, 235)))

    head_r = max(3, int(round(7 * scale)))
    head_y = max(head_r + 2, int(cy - 10 * scale))
    torso_w = max(5, int(round(12 * scale)))
    torso_h = max(4 if half_submerged else 8, int(round((9 if half_submerged else 16) * scale)))

    # Shoulders & torso (clipped at waterline if half-submerged swimmer)
    y_bot = min(h - 1, head_y + head_r + torso_h)
    cv2.rectangle(
        img,
        (max(0, cx - torso_w), max(0, head_y + head_r - 2)),
        (min(w - 1, cx + torso_w), y_bot),
        torso,
        -1,
    )
    # Raised/extended arms (SAR swimmer / person waving)
    arm_span = int(round(17 * scale))
    arm_y = min(h - 2, max(2, head_y + head_r + int(rng.integers(-7, 5))))
    cv2.line(img, (max(0, cx - torso_w), head_y + head_r + 1), (max(0, cx - arm_span), arm_y), skin, max(2, int(3 * scale)))
    cv2.line(img, (min(w - 1, cx + torso_w), head_y + head_r + 1), (min(w - 1, cx + arm_span), arm_y), skin, max(2, int(3 * scale)))
    # Head + hair cap
    cv2.circle(img, (cx, head_y), head_r, skin, -1)
    cv2.ellipse(img, (cx, max(0, head_y - head_r // 3)), (head_r, max(2, head_r // 2)), 0, 180, 360, hair, -1)
    # Subtle water ring around swimmer
    if half_submerged:
        cv2.ellipse(img, (cx, min(h - 2, y_bot)), (torso_w + 6, max(2, head_r // 2)), 0, 0, 180, (215, 230, 235), 1)
    return img


def _draw_synthetic_confounder(img: np.ndarray, rng: np.random.Generator) -> np.ndarray:
    """Hard negative objects on water (buoys, bottles, driftwood, foam streaks, algae mats, glare) without human silhouette."""
    h, w, _ = img.shape
    kind = rng.choice(
        ["driftwood", "buoy_ball", "plastic_bottle", "foam_streak", "algae_mat", "sun_glare", "none"],
        p=[0.20, 0.18, 0.16, 0.14, 0.12, 0.10, 0.10],
    )
    cx, cy = int(rng.integers(14, w - 14)), int(rng.integers(18, h - 14))
    if kind == "driftwood":
        cv2.line(img, (max(2, cx - 20), cy), (min(w - 3, cx + 20), cy + int(rng.integers(-5, 6))), (85, 62, 42), int(rng.integers(4, 7)))
    elif kind == "buoy_ball":
        col = (240, 115, 18) if rng.random() < 0.6 else (235, 235, 240)
        cv2.circle(img, (cx, cy), int(rng.integers(5, 10)), col, -1)
    elif kind == "plastic_bottle":
        bw, bh = int(rng.integers(8, 15)), int(rng.integers(4, 7))
        cv2.rectangle(img, (max(1, cx - bw), max(1, cy - bh)), (min(w - 2, cx + bw), min(h - 2, cy + bh)), (185, 220, 235), -1)
    elif kind == "foam_streak":
        for _ in range(7):
            ox = cx + int(rng.integers(-16, 17))
            oy = cy + int(rng.integers(-4, 5))
            cv2.circle(img, (np.clip(ox, 1, w - 2), np.clip(oy, 1, h - 2)), int(rng.integers(2, 4)), (235, 242, 248), -1)
    elif kind == "algae_mat":
        cv2.ellipse(img, (cx, cy), (int(rng.integers(10, 22)), int(rng.integers(5, 12))), float(rng.uniform(-30, 30)), 0, 360, (36, 150, 42), -1)
    elif kind == "sun_glare":
        cv2.ellipse(img, (cx, cy), (int(rng.integers(12, 24)), int(rng.integers(3, 7))), 0, 0, 360, (250, 248, 220), -1)
    return img


def generate_synthetic_dataset(n_samples: int = 1200, seed: int = 2026) -> tuple[np.ndarray, np.ndarray]:
    rng = np.random.default_rng(seed)
    n_pos = n_samples // 2
    xs, ys = [], []
    for i in range(n_samples):
        is_pos = i < n_pos
        img = _synth_water_backdrop(rng, size=96)
        if is_pos:
            img = _draw_synthetic_person(img, rng)
        else:
            img = _draw_synthetic_confounder(img, rng)
        if rng.random() < 0.35:
            img = cv2.GaussianBlur(img, (3, 3), sigmaX=float(rng.uniform(0.4, 0.9)))
        if rng.random() < 0.35:
            ok_enc, enc = cv2.imencode(".jpg", cv2.cvtColor(img, cv2.COLOR_RGB2BGR), [int(cv2.IMWRITE_JPEG_QUALITY), int(rng.integers(45, 82))])
            if ok_enc:
                dec = cv2.imdecode(enc, cv2.IMREAD_COLOR)
                if dec is not None:
                    img = cv2.cvtColor(dec, cv2.COLOR_BGR2RGB)
        small = cv2.resize(img, (INPUT_SIZE, INPUT_SIZE), interpolation=cv2.INTER_AREA)
        xs.append(small)
        ys.append(1 if is_pos else 0)
    idx = rng.permutation(len(xs))
    return np.asarray(xs, dtype=np.uint8)[idx], np.asarray(ys, dtype=np.int64)[idx]


def load_real_dataset(data_dir: str) -> tuple[np.ndarray, np.ndarray]:
    xs, ys = [], []
    for label_idx, cls_name in ((0, "background"), (1, "person")):
        cls_dir = os.path.join(data_dir, cls_name)
        if not os.path.isdir(cls_dir):
            continue
        for fname in sorted(os.listdir(cls_dir)):
            if not fname.lower().endswith((".jpg", ".jpeg", ".png")):
                continue
            bgr = cv2.imread(os.path.join(cls_dir, fname))
            if bgr is None:
                continue
            rgb = cv2.cvtColor(bgr, cv2.COLOR_BGR2RGB)
            small = cv2.resize(rgb, (INPUT_SIZE, INPUT_SIZE), interpolation=cv2.INTER_AREA)
            xs.append(small)
            ys.append(label_idx)
    if not xs:
        raise RuntimeError(f"Khong tim thay anh trong {data_dir}/person va {data_dir}/background")
    return np.asarray(xs, dtype=np.uint8), np.asarray(ys, dtype=np.int64)


def augment_training_batch(x_rgb_u8: np.ndarray, rng: np.random.Generator) -> np.ndarray:
    out = x_rgb_u8.astype(np.float32).copy()
    for i in range(out.shape[0]):
        img = out[i]
        if rng.random() < 0.5:
            img = img[:, ::-1, :]
        # OV2640-like brightness, contrast & channel gain jitter + edge-clamped 1px shift
        alpha = rng.uniform(0.80, 1.20)
        beta = rng.uniform(-18.0, 18.0)
        ch_gain = rng.uniform(0.93, 1.07, size=(1, 1, 3)).astype(np.float32)
        img = np.clip(img * alpha * ch_gain + beta, 0, 255)
        if rng.random() < 0.4:
            dx = int(rng.integers(-1, 2))
            dy = int(rng.integers(-1, 2))
            if dx != 0 or dy != 0:
                padded = np.pad(img, ((1, 1), (1, 1), (0, 0)), mode="edge")
                img = padded[1 - dy:1 - dy + img.shape[0], 1 - dx:1 - dx + img.shape[1], :]
        out[i] = img
    return (out - 128.0) / 127.0


def images_u8_to_norm(x_rgb_u8: np.ndarray) -> np.ndarray:
    return (x_rgb_u8.astype(np.float32) - 128.0) / 127.0


def fold_conv_bn(conv: nn.Conv2d, bn: nn.BatchNorm2d) -> tuple[np.ndarray, np.ndarray]:
    w = conv.weight.detach().cpu().numpy().copy()
    b = conv.bias.detach().cpu().numpy().copy() if conv.bias is not None else np.zeros(conv.out_channels, dtype=np.float32)
    gamma = bn.weight.detach().cpu().numpy()
    beta = bn.bias.detach().cpu().numpy()
    mean = bn.running_mean.detach().cpu().numpy()
    var = bn.running_var.detach().cpu().numpy()
    std = np.sqrt(var + bn.eps)
    scale = gamma / std
    w_fused = w * scale.reshape((-1, 1, 1, 1))
    b_fused = beta + (b - mean) * scale
    return w_fused.astype(np.float32), b_fused.astype(np.float32)


def _quant_sym_int8(arr: np.ndarray) -> tuple[np.ndarray, float]:
    max_abs = float(np.max(np.abs(arr)))
    scale = max(max_abs / 127.0, 1e-6)
    q = np.clip(np.round(arr / scale), -127, 127).astype(np.int8)
    return q, scale


def quantize_model_to_int8(model: TinyPersonNet, x_cal: torch.Tensor) -> dict:
    model.eval()
    acts = {}
    with torch.no_grad():
        logits = model(x_cal, capture_acts=acts)

    in_scale = 1.0 / 127.0
    layer_specs = [
        ("c1", *fold_conv_bn(model.conv1, model.bn1), float(acts["x1"].abs().max())),
        ("dw2", *fold_conv_bn(model.dw2, model.bn_dw2), float(acts["x2_dw"].abs().max())),
        ("pw2", *fold_conv_bn(model.pw2, model.bn_pw2), float(acts["x2_pw"].abs().max())),
        ("dw3", *fold_conv_bn(model.dw3, model.bn_dw3), float(acts["x3_dw"].abs().max())),
        ("pw3", *fold_conv_bn(model.pw3, model.bn_pw3), float(acts["x3_pw"].abs().max())),
    ]

    q_layers = {}
    prev_scale = in_scale
    for name, wf, bf, act_max in layer_specs:
        wq, w_scale = _quant_sym_int8(wf)
        out_scale = max(act_max / 127.0, 1e-6)
        b_int32 = np.round(bf / (prev_scale * w_scale)).astype(np.int32)
        requant = float((prev_scale * w_scale) / out_scale)
        q_layers[name] = {
            "w": wq,
            "b": b_int32,
            "w_scale": float(w_scale),
            "in_scale": float(prev_scale),
            "out_scale": float(out_scale),
            "requant": requant,
        }
        prev_scale = out_scale

    hw_f = model.head.weight.detach().cpu().numpy().astype(np.float32)
    hb_f = model.head.bias.detach().cpu().numpy().astype(np.float32)
    hw_q, hw_scale = _quant_sym_int8(hw_f)
    hb_i32 = np.round(hb_f / (prev_scale * hw_scale)).astype(np.int32)
    head_out_scale = float(prev_scale * hw_scale)

    q_layers["head"] = {
        "w": hw_q,
        "b": hb_i32,
        "w_scale": float(hw_scale),
        "in_scale": float(prev_scale),
        "out_scale": head_out_scale,
    }
    return q_layers


def int8_conv2d_relu(x_q: np.ndarray, w_q: np.ndarray, b_i32: np.ndarray, requant: float, stride: int, pad: int, groups: int = 1) -> np.ndarray:
    """Reference INT8 Conv2d matching C++ TinyML ESP32-CAM integer kernel."""
    c_in, h_in, w_in = x_q.shape
    c_out, k_c, k_h, k_w = w_q.shape
    h_out = (h_in + 2 * pad - k_h) // stride + 1
    w_out = (w_in + 2 * pad - k_w) // stride + 1
    out = np.zeros((c_out, h_out, w_out), dtype=np.int8)

    for oc in range(c_out):
        for oy in range(h_out):
            iy0 = oy * stride - pad
            for ox in range(w_out):
                ix0 = ox * stride - pad
                acc = int(b_i32[oc])
                if groups == c_out and k_c == 1:
                    ic = oc
                    for ky in range(k_h):
                        iy = iy0 + ky
                        if 0 <= iy < h_in:
                            for kx in range(k_w):
                                ix = ix0 + kx
                                if 0 <= ix < w_in:
                                    acc += int(x_q[ic, iy, ix]) * int(w_q[oc, 0, ky, kx])
                else:
                    for ic in range(c_in):
                        for ky in range(k_h):
                            iy = iy0 + ky
                            if 0 <= iy < h_in:
                                for kx in range(k_w):
                                    ix = ix0 + kx
                                    if 0 <= ix < w_in:
                                        acc += int(x_q[ic, iy, ix]) * int(w_q[oc, ic, ky, kx])
                if acc <= 0:
                    out[oc, oy, ox] = 0
                else:
                    q_val = int(round(acc * requant))
                    out[oc, oy, ox] = 127 if q_val > 127 else q_val
    return out


def infer_int8_dataset(q_layers: dict, x_rgb_u8: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    preds = []
    probs = []
    for i in range(x_rgb_u8.shape[0]):
        x_hwc = x_rgb_u8[i].astype(np.int16) - 128
        x_q = np.clip(np.transpose(x_hwc, (2, 0, 1)), -127, 127).astype(np.int8)
        x1 = int8_conv2d_relu(x_q, q_layers["c1"]["w"], q_layers["c1"]["b"], q_layers["c1"]["requant"], stride=2, pad=1)
        x2d = int8_conv2d_relu(x1, q_layers["dw2"]["w"], q_layers["dw2"]["b"], q_layers["dw2"]["requant"], stride=2, pad=1, groups=8)
        x2p = int8_conv2d_relu(x2d, q_layers["pw2"]["w"], q_layers["pw2"]["b"], q_layers["pw2"]["requant"], stride=1, pad=0)
        x3d = int8_conv2d_relu(x2p, q_layers["dw3"]["w"], q_layers["dw3"]["b"], q_layers["dw3"]["requant"], stride=2, pad=1, groups=16)
        x3p = int8_conv2d_relu(x3d, q_layers["pw3"]["w"], q_layers["pw3"]["b"], q_layers["pw3"]["requant"], stride=1, pad=0)

        gap = np.round(x3p.astype(np.float32).mean(axis=(1, 2))).astype(np.int32)
        hw = q_layers["head"]["w"].astype(np.int32)
        hb = q_layers["head"]["b"].astype(np.int32)
        out_scale = q_layers["head"]["out_scale"]
        logits = (hw @ gap + hb) * out_scale
        exp_l = np.exp(logits - np.max(logits))
        sm = exp_l / np.sum(exp_l)
        preds.append(int(np.argmax(logits)))
        probs.append(float(sm[1]))
    return np.asarray(preds, dtype=np.int64), np.asarray(probs, dtype=np.float32)


def _fmt_c_array(name: str, ctype: str, arr: np.ndarray, per_line: int = 16) -> str:
    flat = arr.flatten().tolist()
    lines = [f"static const {ctype} {name}[{len(flat)}] PROGMEM = {{"]
    for i in range(0, len(flat), per_line):
        chunk = ", ".join(str(int(v)) for v in flat[i:i + per_line])
        comma = "," if (i + per_line < len(flat)) else ""
        lines.append(f"  {chunk}{comma}")
    lines.append("};")
    return "\n".join(lines)


def export_c_header(path: str, q_layers: dict, meta: dict) -> None:
    abs_path = os.path.abspath(path)
    os.makedirs(os.path.dirname(abs_path), exist_ok=True)
    parts = [
        "#pragma once",
        "#include <stdint.h>",
        "#include <pgmspace.h>",
        "",
        "// Auto-generated by tools/train_person_tinyml.py (TinyPersonNet-INT8)",
        f'#define PERSON_MODEL_VERSION      "{meta["model_version"]}"',
        f'#define PERSON_MODEL_DATASET_MODE "{meta["dataset_mode"]}"',
        f'#define PERSON_MODEL_INT8_ACC     {meta["int8_acc"]:.4f}f',
        f'#define PERSON_MODEL_INT8_F1      {meta["int8_f1"]:.4f}f',
        f'#define PERSON_DEFAULT_THRESH_PCT {int(meta.get("recommended_threshold_pct", 58))}',
        f"#define PERSON_INPUT_W            {INPUT_SIZE}",
        f"#define PERSON_INPUT_H            {INPUT_SIZE}",
        "",
        f'static const float TINY_C1_REQUANT   = {q_layers["c1"]["requant"]:.8f}f;',
        f'static const float TINY_DW2_REQUANT  = {q_layers["dw2"]["requant"]:.8f}f;',
        f'static const float TINY_PW2_REQUANT  = {q_layers["pw2"]["requant"]:.8f}f;',
        f'static const float TINY_DW3_REQUANT  = {q_layers["dw3"]["requant"]:.8f}f;',
        f'static const float TINY_PW3_REQUANT  = {q_layers["pw3"]["requant"]:.8f}f;',
        f'static const float TINY_HEAD_SCALE   = {q_layers["head"]["out_scale"]:.8f}f;',
        "",
        _fmt_c_array("TINY_C1_W", "int8_t", q_layers["c1"]["w"]),
        _fmt_c_array("TINY_C1_B", "int32_t", q_layers["c1"]["b"]),
        "",
        _fmt_c_array("TINY_DW2_W", "int8_t", q_layers["dw2"]["w"]),
        _fmt_c_array("TINY_DW2_B", "int32_t", q_layers["dw2"]["b"]),
        "",
        _fmt_c_array("TINY_PW2_W", "int8_t", q_layers["pw2"]["w"]),
        _fmt_c_array("TINY_PW2_B", "int32_t", q_layers["pw2"]["b"]),
        "",
        _fmt_c_array("TINY_DW3_W", "int8_t", q_layers["dw3"]["w"]),
        _fmt_c_array("TINY_DW3_B", "int32_t", q_layers["dw3"]["b"]),
        "",
        _fmt_c_array("TINY_PW3_W", "int8_t", q_layers["pw3"]["w"]),
        _fmt_c_array("TINY_PW3_B", "int32_t", q_layers["pw3"]["b"]),
        "",
        _fmt_c_array("TINY_HEAD_W", "int8_t", q_layers["head"]["w"]),
        _fmt_c_array("TINY_HEAD_B", "int32_t", q_layers["head"]["b"]),
        "",
    ]
    tmp_path = f"{abs_path}.tmp.{os.getpid()}"
    with open(tmp_path, "w", encoding="utf-8") as fh:
        fh.write("\n".join(parts))
    os.replace(tmp_path, abs_path)


def eval_metrics(y_true: np.ndarray, y_pred: np.ndarray, y_prob: np.ndarray | None = None) -> dict:
    roc_val = None
    if y_prob is not None and len(np.unique(y_true)) == 2:
        try:
            roc_val = round(float(roc_auc_score(y_true, y_prob)), 4)
        except Exception:
            roc_val = None
    return {
        "accuracy": round(float(accuracy_score(y_true, y_pred)), 4),
        "precision": round(float(precision_score(y_true, y_pred, zero_division=0)), 4),
        "recall": round(float(recall_score(y_true, y_pred, zero_division=0)), 4),
        "f1": round(float(f1_score(y_true, y_pred, zero_division=0)), 4),
        "roc_auc": roc_val,
        "confusion_matrix": confusion_matrix(y_true, y_pred, labels=[0, 1]).tolist(),
    }


def compute_threshold_analysis(y_true: np.ndarray, probs: np.ndarray) -> tuple[int, list[dict]]:
    sweep = []
    for th_pct in (40, 50, 58, 65, 75):
        preds = (probs >= (th_pct / 100.0)).astype(np.int64)
        sweep.append({
            "thresh_pct": int(th_pct),
            "precision": round(float(precision_score(y_true, preds, zero_division=0)), 4),
            "recall": round(float(recall_score(y_true, preds, zero_division=0)), 4),
            "f1": round(float(f1_score(y_true, preds, zero_division=0)), 4),
        })
    best_hi_prec = (-1.0, 58)
    best_any = (-1.0, 58)
    for th_pct in range(35, 86, 2):
        preds = (probs >= (th_pct / 100.0)).astype(np.int64)
        prec = float(precision_score(y_true, preds, zero_division=0))
        f1v = float(f1_score(y_true, preds, zero_division=0))
        if f1v > best_any[0]:
            best_any = (f1v, th_pct)
        if prec >= 0.90 and f1v > best_hi_prec[0]:
            best_hi_prec = (f1v, th_pct)
    rec_thresh = best_hi_prec[1] if best_hi_prec[0] >= 0 else best_any[1]
    return int(rec_thresh), sweep


def train_and_export(args) -> int:
    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    random.seed(args.seed)
    rng = np.random.default_rng(args.seed)

    if args.bootstrap_synthetic:
        x_u8, y_all = generate_synthetic_dataset(n_samples=args.synth_count, seed=args.seed)
        dataset_mode = "SYNTHETIC_BOOTSTRAP"
    else:
        x_u8, y_all = load_real_dataset(args.data_dir)
        dataset_mode = "REAL_FIELD_DATASET"
        if getattr(args, "mix_synth", 0) and int(args.mix_synth) > 0:
            sx, sy = generate_synthetic_dataset(n_samples=int(args.mix_synth), seed=args.seed + 7)
            x_u8 = np.concatenate([x_u8, sx], axis=0)
            y_all = np.concatenate([y_all, sy], axis=0)
            dataset_mode = "REAL_MIXED_SYNTH"

    # Stratified split 70% train / 15% val / 15% test
    pos_idx = np.where(y_all == 1)[0]
    neg_idx = np.where(y_all == 0)[0]
    rng.shuffle(pos_idx)
    rng.shuffle(neg_idx)

    def _split(indices):
        n = len(indices)
        n_tr = max(1, int(0.70 * n))
        n_va = max(1, int(0.15 * n))
        return indices[:n_tr], indices[n_tr:n_tr + n_va], indices[n_tr + n_va:]

    p_tr, p_va, p_te = _split(pos_idx)
    n_tr, n_va, n_te = _split(neg_idx)
    tr_idx = np.concatenate([p_tr, n_tr])
    va_idx = np.concatenate([p_va, n_va])
    te_idx = np.concatenate([p_te, n_te])
    if len(te_idx) == 0:
        te_idx = va_idx
    rng.shuffle(tr_idx)

    x_tr_u8, y_tr = x_u8[tr_idx], y_all[tr_idx]
    x_va_u8, y_va = x_u8[va_idx], y_all[va_idx]
    x_te_u8, y_te = x_u8[te_idx], y_all[te_idx]

    x_va_t = torch.from_numpy(np.transpose(images_u8_to_norm(x_va_u8), (0, 3, 1, 2)))
    y_va_t = torch.from_numpy(y_va)
    x_te_t = torch.from_numpy(np.transpose(images_u8_to_norm(x_te_u8), (0, 3, 1, 2)))

    model = TinyPersonNet()
    opt = torch.optim.AdamW(model.parameters(), lr=args.lr, weight_decay=1e-4)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=max(1, args.epochs))

    best_state = None
    best_val_acc = -1.0
    train_ds = TensorDataset(torch.arange(len(x_tr_u8)), torch.from_numpy(y_tr))
    loader = DataLoader(train_ds, batch_size=args.batch_size, shuffle=True)

    for epoch in range(1, args.epochs + 1):
        model.train()
        total_loss = 0.0
        for b_ids, b_y in loader:
            bx_norm = augment_training_batch(x_tr_u8[b_ids.numpy()], rng)
            bx_t = torch.from_numpy(np.transpose(bx_norm, (0, 3, 1, 2)))
            opt.zero_grad()
            logits = model(bx_t)
            loss = F.cross_entropy(logits, b_y)
            loss.backward()
            opt.step()
            total_loss += float(loss.item()) * len(b_y)
        sched.step()

        model.eval()
        with torch.no_grad():
            val_preds = model(x_va_t).argmax(dim=1).numpy()
            val_acc = float(accuracy_score(y_va, val_preds))
        if val_acc >= best_val_acc:
            best_val_acc = val_acc
            best_state = {k: v.clone() for k, v in model.state_dict().items()}
        if epoch == 1 or epoch == args.epochs or epoch % 5 == 0:
            print(f"[EPOCH {epoch:02d}/{args.epochs:02d}] loss={total_loss / len(y_tr):.4f} val_acc={val_acc:.4f}")

    if best_state is not None:
        model.load_state_dict(best_state)
    model.eval()

    with torch.no_grad():
        fp32_logits = model(x_te_t)
        fp32_probs = torch.softmax(fp32_logits, dim=1)[:, 1].numpy()
        fp32_preds = fp32_logits.argmax(dim=1).numpy()
    fp32_metrics = eval_metrics(y_te, fp32_preds, fp32_probs)

    # Calibrate INT8 quantization on stratified training+val subset
    cal_u8 = np.concatenate([x_tr_u8[:160], x_va_u8[:80]], axis=0)
    cal_t = torch.from_numpy(np.transpose(images_u8_to_norm(cal_u8), (0, 3, 1, 2)))
    q_layers = quantize_model_to_int8(model, cal_t)

    _, val_int8_probs = infer_int8_dataset(q_layers, x_va_u8)
    rec_thresh_pct, thresh_sweep = compute_threshold_analysis(y_va, val_int8_probs)

    int8_preds, int8_probs = infer_int8_dataset(q_layers, x_te_u8)
    int8_metrics = eval_metrics(y_te, int8_preds, int8_probs)
    quant_drop_pct = round((fp32_metrics["accuracy"] - int8_metrics["accuracy"]) * 100.0, 2)

    model_ver = f"TinyPersonNet-INT8-v2-{dt.datetime.now().strftime('%Y%m%d')}"
    export_c_header(
        args.out_header,
        q_layers,
        {
            "model_version": model_ver,
            "dataset_mode": dataset_mode,
            "int8_acc": int8_metrics["accuracy"],
            "int8_f1": int8_metrics["f1"],
            "recommended_threshold_pct": rec_thresh_pct,
        },
    )

    param_count = sum(p.numel() for p in model.parameters())
    weight_bytes = sum(int(q_layers[k]["w"].size) + int(q_layers[k]["b"].size * 4) for k in ("c1", "dw2", "pw2", "dw3", "pw3", "head"))
    report = {
        "ok": True,
        "model_version": model_ver,
        "dataset_mode": dataset_mode,
        "input_shape": [INPUT_SIZE, INPUT_SIZE, 3],
        "param_count": int(param_count),
        "weight_bytes": int(weight_bytes),
        "epochs": int(args.epochs),
        "recommended_threshold_pct": int(rec_thresh_pct),
        "quantization_drop_pct": quant_drop_pct,
        "threshold_sweep": thresh_sweep,
        "samples": {"total": int(len(y_all)), "train": int(len(y_tr)), "val": int(len(y_va)), "test": int(len(y_te))},
        "fp32": fp32_metrics,
        "int8": int8_metrics,
        "generated_at": dt.datetime.now(dt.timezone.utc).isoformat(),
    }
    rep_abs = os.path.abspath(args.out_report)
    os.makedirs(os.path.dirname(rep_abs), exist_ok=True)
    rep_tmp = f"{rep_abs}.tmp.{os.getpid()}"
    with open(rep_tmp, "w", encoding="utf-8") as fh:
        json.dump(report, fh, indent=2, ensure_ascii=False)
    os.replace(rep_tmp, rep_abs)

    print(f"[RESULT] FP32 test: acc={fp32_metrics['accuracy']:.4f} f1={fp32_metrics['f1']:.4f} auc={fp32_metrics['roc_auc']}")
    print(f"[RESULT] INT8 test: acc={int8_metrics['accuracy']:.4f} f1={int8_metrics['f1']:.4f} auc={int8_metrics['roc_auc']} | drop={quant_drop_pct:+.2f}% | thresh={rec_thresh_pct}% | weights={weight_bytes} B")
    print(f"[EXPORT] Header -> {args.out_header}")
    print(f"[EXPORT] Report -> {args.out_report}")
    return 0


def build_arg_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description="Huan luyen & luong tu hoa INT8 mo hinh AI nhan dien nguoi ESP32-CAM")
    ap.add_argument("--data-dir", default="dataset", help="Thu muc dataset/person & dataset/background")
    ap.add_argument("--mix-synth", type=int, default=0, help="So mau tong hop tron them vao du lieu that")
    ap.add_argument("--bootstrap-synthetic", action="store_true", help="Tao du lieu tong hop de huan luyen thu & kiem chung")
    ap.add_argument("--synth-count", type=int, default=1200, help="So mau tong hop khi dung --bootstrap-synthetic")
    ap.add_argument("--epochs", type=int, default=32, help="So epoch huan luyen")
    ap.add_argument("--batch-size", type=int, default=32, help="Batch size")
    ap.add_argument("--lr", type=float, default=4e-3, help="Learning rate")
    ap.add_argument("--seed", type=int, default=2026, help="Random seed")
    ap.add_argument("--out-header", default=os.path.join("src", "esp32_cam", "person_model_weights.h"))
    ap.add_argument("--out-report", default=os.path.join("models", "person_tinyml_report.json"))
    return ap


if __name__ == "__main__":
    sys.exit(train_and_export(build_arg_parser().parse_args()))
