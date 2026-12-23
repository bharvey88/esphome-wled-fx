"""What `time_id:` accepts, and what a build without it leaves out.

Runs the real `esphome config` over a temporary file, because whether there is
a clock is known only with every entry in view, and the real code generation,
because leaving an effect out happens there.

    pytest tests

needs pytest and the ESPHome this repository is built with.
"""

from __future__ import annotations

from pathlib import Path
import subprocess
import sys
import textwrap

import pytest

ROOT = Path(__file__).resolve().parent.parent
COMPONENTS = str(ROOT / "components").replace("\\", "/")

BASE = f"""
esphome:
  name: wled-fx-test

esp32:
  board: esp32-s3-devkitc-1
  framework:
    type: esp-idf

i2c:
  sda: GPIO11
  scl: GPIO12

time:
  - platform: ds1307
    id: rtc_time

external_components:
  - source:
      type: local
      path: {COMPONENTS}

display:
  - platform: hub75
    id: matrix
    board: apollo-automation-m1-rev6
    panel_width: 64
    panel_height: 64
    update_interval: never
    auto_clear_enabled: false
"""

STRIP = """
light:
  - platform: esp32_rmt_led_strip
    id: strip
    pin: GPIO14
    num_leds: 256
    chipset: ws2812
    rgb_order: GRB
    effects:
      - wled_fx:
          name: Clock
          width: 16
          height: 16
          effect: Analog Clock 2D
"""


def run(tmp_path: Path, block: str, *command: str) -> tuple[int, str]:
    path = tmp_path / "test.yaml"
    path.write_text(BASE + textwrap.dedent(block), encoding="utf-8")
    result = subprocess.run(
        [sys.executable, "-m", "esphome", *command, str(path)],
        capture_output=True,
        text=True,
        cwd=tmp_path,
    )
    return result.returncode, result.stdout + result.stderr


def generated(tmp_path: Path, block: str) -> str:
    code, output = run(tmp_path, block, "compile", "--only-generate")
    assert code == 0, output
    return next(tmp_path.glob(".esphome/build/*/src/main.cpp")).read_text(
        encoding="utf-8"
    )


def test_the_effect_with_a_clock(tmp_path):
    code, output = run(
        tmp_path,
        """
        wled_fx:
          - id: fx
            display_id: matrix
            time_id: rtc_time
            effect: Analog Clock 2D
        """,
        "config",
    )
    assert code == 0, output


def test_a_bare_entry_gives_a_light_effect_its_clock(tmp_path):
    code, output = run(tmp_path, STRIP + "\nwled_fx:\n  - time_id: rtc_time\n", "config")
    assert code == 0, output


@pytest.mark.parametrize(
    "block",
    [
        "\nwled_fx:\n  - display_id: matrix\n    effect: analog clock 2d\n",
        "\nwled_fx:\n  - display_id: matrix\n    effects: [Matrix, Analog Clock 2D]\n",
        STRIP + "\nwled_fx:\n",
    ],
    ids=["effect", "allow-list", "light effect"],
)
def test_naming_the_effect_without_a_clock_is_refused(tmp_path, block):
    code, output = run(tmp_path, block, "config")
    assert code != 0
    assert "gives wled_fx no clock" in " ".join(output.split())


ACTIONS = {
    "set_effect": "wled_fx.set_effect: {id: fx, effect: Analog Clock 2D}",
    "play_once": "wled_fx.play_once: {id: fx, effect: analog clock 2d, duration: 5s}",
    "lambda": "wled_fx.set_effect: {id: fx, effect: !lambda 'return \"Analog Clock 2D\";'}",
}


def with_action(action: str, clock: bool) -> str:
    """A nested action, so the check has to look below the top of a script."""
    return (
        "\nwled_fx:\n  - id: fx\n    display_id: matrix\n"
        + ("    time_id: rtc_time\n" if clock else "")
        + "\nscript:\n  - id: show_clock\n    then:\n      - if:\n"
        + "          condition:\n            lambda: return true;\n"
        + f"          then:\n            - {ACTIONS[action]}\n"
    )


@pytest.mark.parametrize("action", ["set_effect", "play_once"])
def test_an_action_naming_the_effect_without_a_clock_is_refused(tmp_path, action):
    code, output = run(tmp_path, with_action(action, clock=False), "config")
    assert code != 0
    assert "gives wled_fx no clock" in " ".join(output.split())


@pytest.mark.parametrize(
    ("action", "clock"),
    [("set_effect", True), ("play_once", True), ("lambda", False)],
)
def test_an_action_is_accepted_otherwise(tmp_path, action, clock):
    code, output = run(tmp_path, with_action(action, clock), "config")
    assert code == 0, output


def test_two_clocks_are_refused(tmp_path):
    code, output = run(
        tmp_path,
        """
        wled_fx:
          - id: fx
            display_id: matrix
            time_id: rtc_time
          - time_id: rtc_time
        """,
        "config",
    )
    assert code != 0
    assert "Only one wled_fx entry can carry 'time_id'" in " ".join(output.split())


def test_the_group_is_linked_only_with_a_clock(tmp_path):
    entry = "\nwled_fx:\n  - id: fx\n    display_id: matrix\n    include_1d_effects: true\n"
    (tmp_path / "with").mkdir()
    (tmp_path / "without").mkdir()
    with_clock = generated(tmp_path / "with", entry + "    time_id: rtc_time\n")
    without = generated(tmp_path / "without", entry)
    assert "EFFECT_GROUP_CLOCK" in with_clock
    assert "set_time_source(rtc_time)" in with_clock
    assert "EFFECT_GROUP_CLOCK" not in without
    assert "EFFECT_GROUP_2D_C" in without
