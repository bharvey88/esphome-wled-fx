"""Builds tools/snapshot/lvgl_layer.yaml, runs it, and checks what LVGL drew.

The binary runs on the host with the real LVGL and the real wled_fx layer
code, and writes one 64x64 .bmp of the screen. This script then checks:

  * every region against an RGB565 colour worked out by hand below, from the
    colours in the YAML and LVGL 9's own blend, within one step per channel;
  * the "Layer started" log lines, which read each canvas's place among its
    siblings back out of LVGL: the `under` layer first, the `over` one last;
  * the SHA-256 of the whole picture against tools/snapshot/lvgl_layer.sha256,
    so a change that moves any pixel anywhere is seen. --write-golden writes
    that file after the region checks have passed.

Usage, from the repository root, with an ESPHome that has the `snapshot`
component (2026.11.0 or later):

  python tools/snapshot/check_lvgl_layer.py --esphome "$(command -v esphome)" --out /tmp/lvglsnap
"""

from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
CONFIG = HERE / "lvgl_layer.yaml"
BINARY = HERE / ".esphome" / "build" / "wfx-lvgl-snap" / ".pioenvs" / "wfx-lvgl-snap" / "program"
GOLDEN = HERE / "lvgl_layer.sha256"

# The colours in the YAML, as RGB565 channel values (5, 6 and 5 bits):
#
#   0xFF8040 -> 0xFF >> 3 = 31, 0x80 >> 2 = 32, 0x40 >> 3 = 8
#   0x00FF00 -> 0, 63, 0         0xFF0000 -> 31, 0, 0
#   0x0000FF -> 0, 0, 31         0xFFFFFF -> 31, 63, 31
#
# The `over` layer is white at opacity 50%, which the schema turns into 128.
# LVGL 9 blends an RGB565 image into an RGB565 buffer with lv_color_16_16_mix()
# (src/misc/lv_color.h), which rounds the opacity to five bits, (128 + 4) >> 3
# = 16 of 32, and per channel takes bg + ((fg - bg) * 16 >> 5), rounding down:
#
#   white over blue: r 0 + (31 * 16 >> 5) = 15, g 0 + (63 * 16 >> 5) = 31, b 31
#   white over red:  r 31, g 31, b 0 + (31 * 16 >> 5) = 15
ORANGE = (31, 32, 8)
GREEN = (0, 63, 0)
WHITE_HALF_OVER_BLUE = (15, 31, 31)
WHITE_HALF_OVER_RED = (31, 31, 15)

# (name, x0, y0, x1, y1 exclusive, expected). Each box is kept two pixels in
# from any edge between two colours, so an antialiased edge is not judged.
REGIONS = [
    ("under layer, left of the green label", 0, 0, 6, 64, ORANGE),
    ("under layer, below the green label", 0, 26, 30, 64, ORANGE),
    ("green label over the under layer", 10, 10, 22, 22, GREEN),
    ("over layer on the blue background", 34, 26, 64, 64, WHITE_HALF_OVER_BLUE),
    ("over layer on the blue background, top strip", 34, 0, 64, 6, WHITE_HALF_OVER_BLUE),
    ("over layer over the red label", 42, 10, 54, 22, WHITE_HALF_OVER_RED),
]


def read_bmp(path: Path) -> tuple[int, int, list[list[tuple[int, int, int]]]]:
    """A 24 bit bottom-up BMP as rows of (r, g, b), top row first."""
    data = path.read_bytes()
    if data[:2] != b"BM":
        sys.exit(f"{path} is not a BMP")
    offset = int.from_bytes(data[10:14], "little")
    width = int.from_bytes(data[18:22], "little", signed=True)
    height = int.from_bytes(data[22:26], "little", signed=True)
    bpp = int.from_bytes(data[28:30], "little")
    if bpp != 24:
        sys.exit(f"{path}: expected 24 bits per pixel, got {bpp}")
    bottom_up = height > 0
    height = abs(height)
    stride = (width * 3 + 3) // 4 * 4
    rows = []
    for y in range(height):
        start = offset + y * stride
        rows.append([(data[start + 3 * x + 2], data[start + 3 * x + 1], data[start + 3 * x]) for x in range(width)])
    if bottom_up:
        rows.reverse()
    return width, height, rows


def to565(rgb: tuple[int, int, int]) -> tuple[int, int, int]:
    """Back to the display's own 5, 6 and 5 bits. Exact whichever way the
    snapshot widened them, by shifting or by repeating the top bits."""
    r, g, b = rgb
    return r >> 3, g >> 2, b >> 3


def check_regions(rows) -> list[str]:
    problems = []
    for name, x0, y0, x1, y1, want in REGIONS:
        worst = None
        for y in range(y0, y1):
            for x in range(x0, x1):
                got = to565(rows[y][x])
                if any(abs(a - b) > 1 for a, b in zip(got, want)):
                    worst = worst or (x, y, got)
        if worst:
            x, y, got = worst
            problems.append(f"{name}: at {x},{y} read {got}, expected {want} within 1")
        else:
            print(f"  ok   {name}: {want}")
    return problems


def check_order(log: str) -> list[str]:
    """The z-order the layers report from LVGL itself at start()."""
    lines = re.findall(r"Layer started: canvas is child (\d+) of (\d+) on its parent \(blend (\w+)\)", log)
    problems = []
    seen = {blend for _, _, blend in lines}
    if seen != {"under", "over"}:
        problems.append(f"expected one 'Layer started' line for each layer, got {lines}")
    for index, count, blend in lines:
        index, count = int(index), int(count)
        if blend == "under" and index != 0:
            problems.append(f"the under layer is child {index} of {count}, expected 0")
        elif blend == "over" and index != count - 1:
            problems.append(f"the over layer is child {index} of {count}, expected {count - 1}")
        else:
            print(f"  ok   {blend} layer is child {index} of {count}")
    return problems


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--esphome", default="esphome", help="the esphome executable")
    ap.add_argument("--out", required=True, help="directory for the .bmp and the log")
    ap.add_argument("--no-compile", action="store_true", help="use the binary already built")
    ap.add_argument("--write-golden", action="store_true", help=f"write {GOLDEN.name} once the regions pass")
    args = ap.parse_args()

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    if not args.no_compile:
        subprocess.run([args.esphome, "compile", str(CONFIG)], check=True, cwd=HERE)
    if not BINARY.is_file():
        sys.exit(f"there is no binary at {BINARY}")

    bmp = out / "lvgl_layer.bmp"
    if bmp.exists():
        bmp.unlink()
    env = dict(os.environ, ESPHOME_SNAPSHOT_DIR=str(out))
    run = subprocess.run([str(BINARY)], env=env, capture_output=True, text=True, timeout=60)
    log = run.stdout + run.stderr
    (out / "run.log").write_text(log, encoding="utf-8")
    if run.returncode != 0 or not bmp.is_file():
        print(log[-4000:])
        sys.exit(f"the harness exited with {run.returncode} and {'a' if bmp.is_file() else 'no'} picture")

    width, height, rows = read_bmp(bmp)
    if (width, height) != (64, 64):
        sys.exit(f"expected a 64x64 picture, got {width}x{height}")
    print("regions against hand-worked RGB565:")
    problems = check_regions(rows)
    print("z-order from the log:")
    problems += check_order(log)

    digest = hashlib.sha256(bmp.read_bytes()).hexdigest()
    if problems:
        print("\n".join(problems))
        return 1
    if args.write_golden:
        GOLDEN.write_text(digest + "\n", encoding="ascii")
        print(f"wrote {GOLDEN}: {digest}")
        return 0
    golden = GOLDEN.read_text(encoding="ascii").strip() if GOLDEN.is_file() else None
    if digest != golden:
        print(f"picture hash {digest}, {GOLDEN.name} says {golden}")
        return 1
    print(f"  ok   picture hash matches {GOLDEN.name}: {digest}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
