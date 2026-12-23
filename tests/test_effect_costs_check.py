"""The effect cost table check: layout drift passes, a real change fails.

Each case takes the committed docs/effect-costs.json, turns it back into the
flash.json a CI build writes, changes one number by a hand-picked amount and
runs `effect_costs.py check` on it. The allowed amount is the larger of 32 B
and 3 percent of the committed number, so for Crazy Bees (1,020 B of flash,
968 B of it its own) the own column allows 32 B: 29.0 B is 3 percent.
"""

import copy
import json
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOL = ROOT / "tools" / "effect_costs.py"
TABLE = ROOT / "docs" / "effect-costs.json"
FIELDS = ("flash", "own", "meta", "shared", "with_shared", "ram")


def committed_as_flash() -> dict:
    data = json.loads(TABLE.read_text(encoding="utf-8"))
    build = data["flash_build"]
    return {
        "built_on": build["built_on"],
        "esphome": build["esphome"],
        "classes": dict(build["classes"]),
        "largest_shared": build["largest_shared"],
        "effects": [
            {"name": e["name"], "group": e["group"], "kind": e["kind"], "function": e["function"], **e["flash_bytes"]}
            for e in data["effects"]
        ],
    }


def run_check(flash: dict, tmp_path: pathlib.Path, *options: str) -> subprocess.CompletedProcess:
    path = tmp_path / "flash.json"
    path.write_text(json.dumps(flash), encoding="utf-8")
    return subprocess.run(
        [sys.executable, str(TOOL), "check", "--flash", str(path), *options],
        capture_output=True,
        text=True,
        cwd=ROOT,
    )


def effect(flash: dict, name: str) -> dict:
    return next(e for e in flash["effects"] if e["name"] == name)


def bump(flash: dict, name: str, amount: int) -> dict:
    out = copy.deepcopy(flash)
    row = effect(out, name)
    for field in ("flash", "own", "with_shared"):
        row[field] += amount
    out["classes"]["own"] += amount
    return out


def test_unchanged_build_passes(tmp_path):
    result = run_check(committed_as_flash(), tmp_path)
    assert result.returncode == 0, result.stdout


def test_engine_growth_is_reported_not_failed(tmp_path):
    flash = committed_as_flash()
    flash["classes"]["engine"] += 1180
    flash["classes"]["other"] += 29
    result = run_check(flash, tmp_path)
    assert result.returncode == 0, result.stdout
    assert "classes engine" in result.stdout


def test_four_bytes_of_layout_drift_passes(tmp_path):
    result = run_check(bump(committed_as_flash(), "Fireworks 1D", -4), tmp_path)
    assert result.returncode == 0, result.stdout
    assert "Fireworks 1D flash" in result.stdout


def test_drift_at_the_limit_passes(tmp_path):
    assert effect(committed_as_flash(), "Crazy Bees")["flash"] == 1020
    result = run_check(bump(committed_as_flash(), "Crazy Bees", 32), tmp_path)
    assert result.returncode == 0, result.stdout


def test_a_real_change_to_an_effect_fails(tmp_path):
    result = run_check(bump(committed_as_flash(), "Crazy Bees", 33), tmp_path)
    assert result.returncode == 1, result.stdout
    assert "Crazy Bees flash: committed 1020 now 1053" in result.stdout


def test_a_large_effect_fails_on_its_percentage(tmp_path):
    flash = committed_as_flash()
    biggest = max(flash["effects"], key=lambda e: e["flash"])
    # bump() moves flash, own and with_shared together; own is the smallest
    # of the three, so its 3 percent is the limit.
    allowed = int(biggest["own"] * 3 / 100)
    assert allowed > 32
    assert run_check(bump(flash, biggest["name"], allowed), tmp_path).returncode == 0
    assert run_check(bump(flash, biggest["name"], allowed + 1), tmp_path).returncode == 1


def test_a_missing_effect_fails(tmp_path):
    flash = committed_as_flash()
    flash["effects"] = [e for e in flash["effects"] if e["name"] != "Crazy Bees"]
    result = run_check(flash, tmp_path)
    assert result.returncode == 1, result.stdout
    assert "Crazy Bees: gone" in result.stdout


def test_shared_helpers_growing_fails(tmp_path):
    flash = committed_as_flash()
    flash["classes"]["shared"] += 2000
    result = run_check(flash, tmp_path)
    assert result.returncode == 1, result.stdout
    assert "classes shared" in result.stdout


def test_report_only_lists_a_real_change_and_passes(tmp_path):
    flash = bump(committed_as_flash(), "Crazy Bees", 33)
    flash["effects"] = [e for e in flash["effects"] if e["name"] != "Blurz"]
    result = run_check(flash, tmp_path, "--report-only")
    assert result.returncode == 0, result.stdout
    assert "Crazy Bees flash: committed 1020 now 1053" in result.stdout
    assert "Blurz: gone" in result.stdout
