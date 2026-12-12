#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Thu thap & kiem dinh bo anh huan luyen AI nhan dien nguoi (SAR) cho ESP32-CAM."""

import argparse
import os
import sys
import time
import urllib.error
import urllib.request

import cv2
import numpy as np


CLASSES = ("person", "background")


def ensure_dataset_dirs(data_dir: str) -> None:
    for cls_name in CLASSES:
        os.makedirs(os.path.join(data_dir, cls_name), exist_ok=True)


def check_frame_quality(bgr: np.ndarray, min_luma: float = 15.0, min_blur: float = 25.0) -> tuple[bool, float, float]:
    """Reject corrupt, overly dark (<15 luma), or blurry (Laplacian var <25) frames."""
    if bgr is None or bgr.size == 0:
        return False, 0.0, 0.0
    gray = cv2.cvtColor(bgr, cv2.COLOR_BGR2GRAY)
    luma = float(np.mean(gray))
    blur_var = float(cv2.Laplacian(gray, cv2.CV_64F).var())
    ok = (luma >= min_luma) and (blur_var >= min_blur)
    return ok, round(luma, 1), round(blur_var, 1)


def print_dataset_stats(data_dir: str) -> int:
    ensure_dataset_dirs(data_dir)
    counts = {}
    for cls_name in CLASSES:
        cls_dir = os.path.join(data_dir, cls_name)
        imgs = [f for f in os.listdir(cls_dir) if f.lower().endswith((".jpg", ".jpeg", ".png"))]
        counts[cls_name] = len(imgs)
    total = sum(counts.values())
    print(f"[DATASET] Thu muc: {os.path.abspath(data_dir)}")
    print(f"  - person     : {counts['person']} anh")
    print(f"  - background : {counts['background']} anh")
    print(f"  - Tong cong  : {total} anh")
    if total > 0 and min(counts.values()) > 0:
        ratio = max(counts.values()) / max(1, min(counts.values()))
        if ratio > 2.0:
            print(f"  [WARN] Mat can bang lop ({ratio:.2f}x) - nen thu thap them lop it anh hon.")
        else:
            print(f"  [OK] Ty le can bang tot ({ratio:.2f}x).")
    else:
        print("  [INFO] Chua du 2 lop de huan luyen du lieu thuc te.")
    return 0


def fetch_http_jpeg_bgr(url: str, timeout: float = 2.5) -> np.ndarray | None:
    req = urllib.request.Request(url, headers={"User-Agent": "USV-DatasetCollector/1.0"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            if resp.status != 200:
                return None
            raw = resp.read(512 * 1024)
        arr = np.frombuffer(raw, dtype=np.uint8)
        return cv2.imdecode(arr, cv2.IMREAD_COLOR)
    except (urllib.error.URLError, urllib.error.HTTPError, OSError, ValueError):
        return None


def collect_images(args) -> int:
    ensure_dataset_dirs(args.data_dir)
    out_dir = os.path.join(args.data_dir, args.label)
    saved = 0
    rejected = 0

    cap = None
    if args.source == "webcam":
        cap = cv2.VideoCapture(args.cam_index)
        if not cap.isOpened():
            print(f"[ERR] Khong mo duoc webcam index {args.cam_index}", file=sys.stderr)
            return 2

    target_url = (
        args.url
        if args.url
        else ("http://127.0.0.1:8080/api/cam/latest.jpg" if args.source == "gcs" else "http://192.168.4.20/capture")
    )
    print(f"[COLLECT] Nguon={args.source} | Nhan={args.label} | So luong={args.count} | Luu tai={out_dir}")

    try:
        attempts = 0
        max_attempts = max(args.count * 4, args.count + 10)
        while saved < args.count and attempts < max_attempts:
            attempts += 1
            if args.source == "webcam":
                ok_read, frame = cap.read()
                bgr = frame if ok_read else None
            else:
                bgr = fetch_http_jpeg_bgr(target_url)

            if bgr is None:
                rejected += 1
                print(f"[SKIP] Khung loi/mat ket noi ({attempts}/{max_attempts})")
                time.sleep(max(0.2, args.interval))
                continue

            ok_q, luma, blur_v = check_frame_quality(bgr, min_luma=args.min_luma, min_blur=args.min_blur)
            if not ok_q:
                rejected += 1
                print(f"[REJECT] Chat luong kem (luma={luma}, blur={blur_v})")
                time.sleep(max(0.15, args.interval * 0.5))
                continue

            fname = f"{args.label}_{int(time.time() * 1000)}_{saved:04d}.jpg"
            fpath = os.path.join(out_dir, fname)
            cv2.imwrite(fpath, bgr, [int(cv2.IMWRITE_JPEG_QUALITY), 92])
            saved += 1
            print(f"[OK {saved}/{args.count}] {fname} (luma={luma}, blur={blur_v})")
            if saved < args.count:
                time.sleep(max(0.05, args.interval))
    finally:
        if cap is not None:
            cap.release()

    print(f"[DONE] Da luu {saved} anh vao {out_dir} (bo qua {rejected} khung kem chat luong).")
    print_dataset_stats(args.data_dir)
    return 0 if saved > 0 else 1


def build_arg_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description="Thu thap dataset huan luyen AI nhan dien nguoi cho ESP32-CAM")
    ap.add_argument("--data-dir", default="dataset", help="Thu muc goc chua person/ va background/")
    ap.add_argument("--source", choices=("esp32cam", "gcs", "webcam"), default="esp32cam", help="Nguon anh")
    ap.add_argument("--url", default="", help="URL tuy chon neu dung esp32cam/gcs IP khac")
    ap.add_argument("--cam-index", type=int, default=0, help="Chi so webcam PC neu source=webcam")
    ap.add_argument("--label", choices=CLASSES, default="person", help="Nhan lop du lieu")
    ap.add_argument("--count", type=int, default=50, help="So anh can chup")
    ap.add_argument("--interval", type=float, default=0.35, help="Chu ky giua cac lan chup (giay)")
    ap.add_argument("--min-luma", type=float, default=15.0, help="Do sang toi thieu (0..255)")
    ap.add_argument("--min-blur", type=float, default=25.0, help="Nguong sac net Laplacian toi thieu")
    ap.add_argument("--stats", action="store_true", help="Chi thong ke so anh hien co trong dataset")
    return ap


def main(argv=None) -> int:
    args = build_arg_parser().parse_args(argv)
    if args.stats:
        return print_dataset_stats(args.data_dir)
    return collect_images(args)


if __name__ == "__main__":
    sys.exit(main())
