"""Where the `dither` option applies, and what it defaults to.

RGB565 output dithers by default and RGB888 has nothing to dither, so the
default depends on the output format, which is only settled once the display
and the rest of the configuration are in view. The refusals are checked with
`esphome config`; the defaults with `esphome compile --only-generate`, which
writes main.cpp without building it, so the test reads the call codegen made.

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
  name: wled-fx-dither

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
    return (tmp_path / ".esphome" / "build" / "wled-fx-dither" / "src" / "main.cpp").read_text(encoding="utf-8")


DISPLAY_ENTRY = """
wled_fx:
  id: fx
  display_id: matrix
  gamma_correct: 2.2
"""


def test_rgb888_refuses_dither(tmp_path):
    ok, output = run(tmp_path, DISPLAY_ENTRY + "  dither: true\n")
    assert not ok
    assert "only applies to RGB565 output" in output


def test_rgb888_takes_dither_false(tmp_path):
    ok, output = run(tmp_path, DISPLAY_ENTRY + "  dither: false\n")
    assert ok, output


def test_stub_refuses_dither(tmp_path):
    ok, output = run(tmp_path, "wled_fx:\n  dither: true\n")
    assert not ok
    assert "only applies to a wled_fx entry that drives a display" in output


def test_rgb565_dithers_by_default(tmp_path):
    ok, output = run(tmp_path, DISPLAY_ENTRY + "  output_format: rgb565\n", generate=True)
    assert ok, output
    assert "fx->set_dither(true);" in main_cpp(tmp_path)


def test_rgb565_dither_false_turns_it_off(tmp_path):
    ok, output = run(tmp_path, DISPLAY_ENTRY + "  output_format: rgb565\n  dither: false\n", generate=True)
    assert ok, output
    assert "set_dither" not in main_cpp(tmp_path)


def test_rgb888_does_not_dither(tmp_path):
    ok, output = run(tmp_path, DISPLAY_ENTRY, generate=True)
    assert ok, output
    assert "set_dither" not in main_cpp(tmp_path)


def test_hub75_in_an_lvgl_build_dithers_by_default(tmp_path):
    ok, output = run(
        tmp_path,
        DISPLAY_ENTRY + "  autostart: false\n",
        lvgl=True,
        generate=True,
    )
    assert ok, output
    cpp = main_cpp(tmp_path)
    assert "fx->set_output_format(wled_fx::OutputFormat::RGB565);" in cpp
    assert "fx->set_dither(true);" in cpp


def test_layer_dithers_by_default_and_can_opt_out(tmp_path):
    layer = """
    wled_fx:
      id: fx
      lvgl:
        page_id: main_page
        width: 64
        height: 32
    """
    ok, output = run(tmp_path, layer, lvgl=True, generate=True)
    assert ok, output
    assert "fx->set_dither(true);" in main_cpp(tmp_path)

    ok, output = run(tmp_path, layer + "  dither: false\n", lvgl=True, generate=True)
    assert ok, output
    assert "set_dither" not in main_cpp(tmp_path)
