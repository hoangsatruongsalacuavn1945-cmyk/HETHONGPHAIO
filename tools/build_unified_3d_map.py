#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
DEPRECATED: Do NOT use this script.
Single Source of Truth for the 3D WebGL Map is public/water_map_3d.html.
To regenerate PROGMEM firmware headers, edit public/water_map_3d.html and run:
    python tools/update_3d_map_h.py
"""

import sys

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")


def main() -> int:
    print(
        "[DEPRECATED] tools/build_unified_3d_map.py has been retired to protect Single Source of Truth.\n"
        "Please edit public/water_map_3d.html and run: python tools/update_3d_map_h.py",
        file=sys.stderr,
    )
    return 1


if __name__ == "__main__":
    sys.exit(main())
