#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Pack public/water_map_3d.html and public/omni_vision_ai.js into gzip PROGMEM C++ headers:
  - src/ground_station/web_3d_map.h (WEB_3D_MAP_HTML_GZ[])
  - src/ground_station/web_vision_js.h (OMNI_VISION_JS_GZ[])
"""

import gzip
import os
import sys

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def _format_c_array(data: bytes, per_line: int = 16) -> str:
    lines = []
    for i in range(0, len(data), per_line):
        chunk = data[i : i + per_line]
        lines.append("  " + ", ".join(f"0x{b:02X}" for b in chunk))
    return ",\n".join(lines)


def _write_gz_header(src_path: str, dst_path: str, guard: str, macro: str, symbol: str):
    if not os.path.isfile(src_path):
        raise FileNotFoundError(f"Missing source asset: {src_path}")
    with open(src_path, "rb") as fh:
        raw = fh.read()
    gz = gzip.compress(raw, compresslevel=9, mtime=0)
    header = (
        "#pragma once\n"
        f"#ifndef {guard}\n"
        f"#define {guard}\n"
        "#include <pgmspace.h>\n"
        f"#define {macro} 1\n"
        f"const uint8_t {symbol}[] PROGMEM = {{\n"
        f"{_format_c_array(gz)}\n"
        "};\n"
        "#endif\n"
    )
    out_dir = os.path.dirname(os.path.abspath(dst_path))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    tmp_path = dst_path + ".tmp"
    try:
        with open(tmp_path, "w", encoding="utf-8", newline="\n") as out:
            out.write(header)
        os.replace(tmp_path, dst_path)
    finally:
        if os.path.exists(tmp_path):
            try:
                os.remove(tmp_path)
            except OSError:
                pass
    print(f"[OK] {os.path.relpath(src_path, ROOT_DIR)} ({len(raw)} B) -> {os.path.relpath(dst_path, ROOT_DIR)} ({len(gz)} B gz)")


def main() -> int:
    _write_gz_header(
        src_path=os.path.join(ROOT_DIR, "public", "water_map_3d.html"),
        dst_path=os.path.join(ROOT_DIR, "src", "ground_station", "web_3d_map.h"),
        guard="WEB_3D_MAP_H",
        macro="HAVE_WEB_3D_MAP_GZ",
        symbol="WEB_3D_MAP_HTML_GZ",
    )
    _write_gz_header(
        src_path=os.path.join(ROOT_DIR, "public", "omni_vision_ai.js"),
        dst_path=os.path.join(ROOT_DIR, "src", "ground_station", "web_vision_js.h"),
        guard="WEB_VISION_JS_H",
        macro="HAVE_WEB_VISION_JS_GZ",
        symbol="OMNI_VISION_JS_GZ",
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
