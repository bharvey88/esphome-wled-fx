#!/usr/bin/env python3
"""The render library's frames against the simulator's, byte for byte.

Runs `wled_fx_sim --anim` (what the gallery is made from: seed 0xC0FFEE, clock
from 1000 ms, each effect's preview timing) and the render library's example
program (tools/sim/render/example) at the same size and options, and compares
every frame of every effect both of them rendered. An effect missing from
either side is a failure too.

    python tools/sim/check_render_lib.py --sim tools/sim/build/wled_fx_sim \\
        --example build-render/render_example --size 64x32 [--team RRGGBB,RRGGBB]
        [--effect NAME] [--rgb565]

With --rgb565 the library renders RGB565 and the simulator's RGB888 frames are
packed the way the firmware packs them (red in the top five bits) before the
comparison.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def manifest(command: list[str], tag: str) -> dict[str, tuple[Path, int, int, int]]:
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        sys.stderr.write(result.stderr)
        raise SystemExit(f"{command[0]} exited {result.returncode}")
    out = {}
    for line in result.stdout.splitlines():
        parts = line.split("\t")
        if len(parts) == 6 and parts[0] == tag:
            out[parts[5]] = (Path(parts[1]), int(parts[2]), int(parts[3]), int(parts[4]))
    return out


def to_rgb565(raw: bytes) -> bytes:
    words = []
    for i in range(0, len(raw), 3):
        r, g, b = raw[i], raw[i + 1], raw[i + 2]
        words.append(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3))
    return struct.pack(f"<{len(words)}H", *words)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--sim", required=True)
    parser.add_argument("--example", required=True)
    parser.add_argument("--size", default="64x32")
    parser.add_argument("--team")
    parser.add_argument("--effect")
    parser.add_argument("--rgb565", action="store_true")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="wled-fx-render-") as tmp:
        sim_dir = Path(tmp) / "sim"
        lib_dir = Path(tmp) / "lib"
        sim_dir.mkdir()
        lib_dir.mkdir()
        extra = (["--team", args.team] if args.team else []) + (["--effect", args.effect] if args.effect else [])
        sim = manifest([args.sim, "--size", args.size, "--anim", str(sim_dir), *extra], "anim")
        lib = manifest([args.example, "--size", args.size, "--out", str(lib_dir), *extra,
                        *(["--rgb565"] if args.rgb565 else [])], "frames")

        failures = []
        for name in sorted(set(sim) | set(lib)):
            if name not in sim or name not in lib:
                failures.append(f"{name}: only in the {'library' if name in lib else 'simulator'} run")
                continue
            sim_path, w, h, frames = sim[name]
            lib_path, lw, lh, lframes = lib[name]
            if (w, h, frames) != (lw, lh, lframes):
                failures.append(f"{name}: {w}x{h} x{frames} in the simulator, {lw}x{lh} x{lframes} in the library")
                continue
            expected = sim_path.read_bytes()
            if args.rgb565:
                expected = to_rgb565(expected)
            got = lib_path.read_bytes()
            if got != expected:
                frame = len(got) // max(1, frames)
                first = next((i for i in range(min(len(got), len(expected))) if got[i] != expected[i]),
                             min(len(got), len(expected)))
                failures.append(f"{name}: differs from byte {first}, frame {first // max(1, frame)}"
                                f" ({len(got)} bytes against {len(expected)})")

    for line in failures:
        print("FAIL " + line)
    fmt = "RGB565" if args.rgb565 else "RGB888"
    print(f"render library against wled_fx_sim --anim at {args.size}, {fmt}"
          f"{', team ' + args.team if args.team else ''}: {len(sim)} effect(s), {len(failures)} failure(s)")
    return 1 if failures or not sim else 0


if __name__ == "__main__":
    sys.exit(main())
