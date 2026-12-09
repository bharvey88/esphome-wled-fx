"""What `transition:` accepts and where it is refused.

Runs the real `esphome config` over a temporary file, as
test_play_once_schema.py does.

    pytest tests

needs pytest and the ESPHome this repository is built with.
"""

from __future__ import annotations

from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
COMPONENTS = str(ROOT / "components").replace("\\", "/")

HEAD = f"""
esphome:
  name: wled-fx-test

esp32:
  board: esp32-s3-devkitc-1
  framework:
    type: esp-idf

psram:
  mode: octal
  speed: 80MHz

external_components:
  - source:
      type: local
      path: {COMPONENTS}

logger:
"""

DISPLAY = """
display:
  - platform: hub75
    id: matrix
    board: apollo-automation-m1-rev6
    panel_width: 128
    panel_height: 64
    update_interval: never
    auto_clear_enabled: false
    gamma_correct: LINEAR
"""


def run_config(tmp_path: Path, body: str) -> tuple[bool, str]:
    """`esphome config` over one temporary file: did it pass, and what did it say."""
    path = tmp_path / "test.yaml"
    path.write_text(HEAD + body, encoding="utf-8")
    result = subprocess.run(
        [sys.executable, "-m", "esphome", "config", str(path)],
        capture_output=True,
        text=True,
        cwd=tmp_path,
    )
    output = result.stdout + result.stderr
    return "Configuration is valid" in output, output


def display_entry(transition: str) -> str:
    return (
        DISPLAY
        + f"""
wled_fx:
  id: fx
  display_id: matrix
  transition: {transition}
"""
    )


def test_display_entry_takes_a_time(tmp_path):
    ok, output = run_config(tmp_path, display_entry("1s"))
    assert ok, output


def test_zero_is_allowed(tmp_path):
    ok, output = run_config(tmp_path, display_entry("0ms"))
    assert ok, output


def test_a_number_without_a_unit_is_refused(tmp_path):
    ok, output = run_config(tmp_path, display_entry("fast"))
    assert not ok
    assert "transition" in output


def test_light_effect_takes_a_time(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
wled_fx:

light:
  - platform: esp32_rmt_led_strip
    rgb_order: GRB
    pin: GPIO4
    num_leds: 60
    chipset: ws2812
    name: Strip
    effects:
      - wled_fx:
          name: WLED FX
          transition: 500ms
""",
    )
    assert ok, output


def test_bare_entry_refuses_it(tmp_path):
    # An entry with no display never becomes a component, so the key would be
    # dropped without a word: it is refused instead, like the other controls.
    ok, output = run_config(
        tmp_path,
        """
wled_fx:
  transition: 1s
""",
    )
    assert not ok
    assert "only applies to a wled_fx entry that drives a display" in output
