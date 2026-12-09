#!/usr/bin/env python3
"""Which effects draw differently between two git refs.

Builds the simulator's golden-frame bench (tools/sim/bench.cpp) from each ref's
own sources, renders the same frames with each (every effect both refs
register, 40 frames at 64x64 from the same seed), and lists the effects whose
canvas hash changed, the ones only one ref has, and how many stayed the same.
Both builds run on this machine with this compiler, so a difference is the
code, not the platform.

    python tools/compare_tags.py v0.6.2 HEAD
    python tools/compare_tags.py v0.6.1 v0.6.2 --size 128x64 --frames 100

A ref is anything `git archive` takes: a tag, a branch, a commit. Needs git,
cmake, ninja and a C++17 compiler on PATH. `--markdown` prints the result as
a table for a pull request.
"""

from __future__ import annotations

import argparse
import io
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parent.parent
BENCH = "wled_fx_bench.exe" if sys.platform == "win32" else "wled_fx_bench"


def run(command: list[str], cwd: Path | None = None) -> str:
    result = subprocess.run(command, cwd=cwd, capture_output=True, text=True)
    if result.returncode != 0:
        sys.stderr.write(result.stdout[-4000:] + result.stderr[-4000:])
        raise SystemExit(f"{' '.join(command[:3])} ... exited {result.returncode}")
    return result.stdout


def export(ref: str, dest: Path) -> str:
    """The ref's components/ and tools/sim/ into dest; returns its commit."""
    commit = run(["git", "rev-parse", "--short", f"{ref}^{{commit}}"], cwd=ROOT).strip()
    archive = subprocess.run(["git", "archive", "--format=tar", commit, "components", "tools/sim"],
                             cwd=ROOT, capture_output=True, check=True).stdout
    with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
        tar.extractall(dest, filter="data")
    return commit


def hashes(ref: str, work: Path, args: argparse.Namespace) -> tuple[str, dict[str, str]]:
    src = work / "src"
    build = work / "build"
    commit = export(ref, src)
    print(f"{ref} ({commit}): building the bench", file=sys.stderr, flush=True)
    run(["cmake", "-S", str(src / "tools" / "sim"), "-B", str(build), "-G", "Ninja",
         "-DCMAKE_BUILD_TYPE=RelWithDebInfo"])
    run(["cmake", "--build", str(build), "--target", "wled_fx_bench"])
    golden = work / "golden.txt"
    command = [str(build / BENCH), "--write", str(golden), "--size", args.size, "--frames", str(args.frames)]
    if args.effect:
        command += ["--effect", args.effect]
    print(f"{ref} ({commit}): rendering", file=sys.stderr, flush=True)
    run(command)
    out = {}
    for line in golden.read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#") and "\t" in line:
            name, digest = line.split("\t", 1)
            out[name] = digest.strip()
    return commit, out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("old", help="the earlier ref, e.g. v0.6.2")
    parser.add_argument("new", help="the later ref, e.g. HEAD")
    parser.add_argument("--size", default="64x64", help="canvas, WxH (default 64x64, the golden file's)")
    parser.add_argument("--frames", type=int, default=40, help="frames per effect (default 40, the golden file's)")
    parser.add_argument("--effect", help="one effect only")
    parser.add_argument("--markdown", action="store_true", help="print a table for a pull request")
    parser.add_argument("--keep", action="store_true", help="keep the two builds and print where they are")
    args = parser.parse_args()

    work = Path(tempfile.mkdtemp(prefix="wled-fx-tags-"))
    try:
        (work / "old").mkdir()
        (work / "new").mkdir()
        old_commit, old = hashes(args.old, work / "old", args)
        new_commit, new = hashes(args.new, work / "new", args)
    finally:
        if args.keep:
            print(f"builds kept in {work}", file=sys.stderr)
        else:
            shutil.rmtree(work, ignore_errors=True)

    changed = sorted(n for n in old.keys() & new.keys() if old[n] != new[n])
    added = sorted(new.keys() - old.keys())
    removed = sorted(old.keys() - new.keys())
    same = len(old.keys() & new.keys()) - len(changed)

    old_label = f"{args.old} ({old_commit})"
    new_label = f"{args.new} ({new_commit})"
    summary = (f"{old_label} to {new_label}, {args.frames} frames at {args.size}: "
               f"{len(changed)} changed, {len(added)} new, {len(removed)} gone, {same} the same")
    if args.markdown:
        print(summary + "\n")
        if changed or added or removed:
            print(f"| Effect | {args.old} | {args.new} |")
            print("|---|---|---|")
            for name in changed:
                print(f"| {name} | `{old[name]}` | `{new[name]}` |")
            for name in added:
                print(f"| {name} | not registered | `{new[name]}` |")
            for name in removed:
                print(f"| {name} | `{old[name]}` | not registered |")
    else:
        for name in changed:
            print(f"changed\t{name}\t{old[name]}\t{new[name]}")
        for name in added:
            print(f"new\t{name}\t\t{new[name]}")
        for name in removed:
            print(f"gone\t{name}\t{old[name]}\t")
        print(summary)
    return 0


if __name__ == "__main__":
    sys.exit(main())
