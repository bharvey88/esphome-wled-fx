"""The power estimate's sensor and the `max_power` cap, in the configuration.

`max_power` defaults to no cap and only a display front end or a layer takes
it; the power sensor only reads a display front end or a layer, the two that
convert a frame themselves. The refusals are checked with `esphome config`; the
calls codegen makes with `esphome compile --only-generate`, which writes
main.cpp without building it.

    pytest tests

needs pytest and the ESPHome this repository is built with.
"""

from __future__ import annotations

from pathlib import Path
import subprocess
import sys
import textwrap

ROOT = Path(__file__).resolve().parent.parent
COMPONENTS = str(ROOT / "components").replace("\\", "/")

HEAD = f"""
esphome:
  name: wled-fx-power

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

display:
  - platform: hub75
    id: matrix
    board: apollo-automation-m1-rev6
    panel_width: 64
    panel_height: 64
    update_interval: never
    auto_clear_enabled: false
    gamma_correct: LINEAR
"""

LVGL = """
lvgl:
  displays: matrix
  pages:
    - id: main_page
      widgets:
        - label:
            text: "Hi"
"""


def run(tmp_path: Path, block: str, *, lvgl: bool = False, generate: bool = False) -> tuple[bool, str]:
    path = tmp_path / "test.yaml"
    path.write_text(HEAD + (LVGL if lvgl else "") + textwrap.dedent(block), encoding="utf-8")
    command = ["compile", "--only-generate"] if generate else ["config"]
    result = subprocess.run(
        [sys.executable, "-m", "esphome", *command, str(path)],
        capture_output=True,
        text=True,
        cwd=tmp_path,
        check=False,
    )
    return result.returncode == 0, result.stdout + result.stderr


def main_cpp(tmp_path: Path) -> str:
    return (tmp_path / ".esphome" / "build" / "wled-fx-power" / "src" / "main.cpp").read_text(encoding="utf-8")


DISPLAY_ENTRY = """
wled_fx:
  id: fx
  display_id: matrix
  gamma_correct: 2.2
"""


def test_no_cap_by_default(tmp_path):
    ok, output = run(tmp_path, DISPLAY_ENTRY, generate=True)
    assert ok, output
    assert "set_max_power" not in main_cpp(tmp_path)


def test_max_power_sets_the_cap(tmp_path):
    ok, output = run(tmp_path, DISPLAY_ENTRY + "  max_power: 50%\n", generate=True)
    assert ok, output
    assert "fx->set_max_power(0.5f);" in main_cpp(tmp_path)


def test_max_power_100_percent_is_no_cap(tmp_path):
    ok, output = run(tmp_path, DISPLAY_ENTRY + "  max_power: 100%\n", generate=True)
    assert ok, output
    assert "set_max_power" not in main_cpp(tmp_path)


def test_max_power_over_100_percent_is_refused(tmp_path):
    ok, output = run(tmp_path, DISPLAY_ENTRY + "  max_power: 150%\n")
    assert not ok


def test_stub_refuses_max_power(tmp_path):
    ok, output = run(tmp_path, "wled_fx:\n  max_power: 50%\n")
    assert not ok
    assert "only applies to a wled_fx entry that drives a display" in output


def test_power_sensor_on_a_display(tmp_path):
    sensors = """
    sensor:
      - platform: wled_fx
        type: power
        name: Panel power
      - platform: wled_fx
        type: render_time
        name: Render time
    """
    ok, output = run(tmp_path, DISPLAY_ENTRY + textwrap.dedent(sensors), generate=True)
    assert ok, output
    cpp = main_cpp(tmp_path)
    assert "static wled_fx::WledFxPowerSensor *const" in cpp
    assert "wled_fx::WledFxSensorType::WLED_FX_SENSOR_TYPE_RENDER_TIME" in cpp


def test_power_sensor_on_a_layer(tmp_path):
    layer = """
    wled_fx:
      id: fx
      lvgl:
        page_id: main_page
        width: 64
        height: 32
        max_brightness: 60%
      max_power: 40%
    sensor:
      - platform: wled_fx
        type: power
        name: Layer power
    """
    ok, output = run(tmp_path, layer, lvgl=True, generate=True)
    assert ok, output
    cpp = main_cpp(tmp_path)
    assert "static wled_fx::WledFxPowerSensor *const" in cpp
    assert "fx->set_max_power(0.4f);" in cpp


def test_unknown_sensor_type_is_refused(tmp_path):
    sensors = """
    sensor:
      - platform: wled_fx
        type: wattage
        name: Panel power
    """
    ok, output = run(tmp_path, DISPLAY_ENTRY + textwrap.dedent(sensors))
    assert not ok
