"""What the `lvgl:` block of a wled_fx entry accepts and what it refuses.

Runs the real `esphome config` over a temporary file, because the canvas and
page ids are looked up in the lvgl configuration around the entry, and the
transparent-canvas check needs the whole configuration in view.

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

BASE = f"""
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

display:
  - platform: hub75
    id: matrix
    board: apollo-automation-m1-rev6
    panel_width: 128
    panel_height: 64
    update_interval: never
    auto_clear_enabled: false
    gamma_correct: LINEAR

lvgl:
  displays: matrix
  pages:
    - id: main_page
      widgets:
        - canvas:
            id: fx_canvas
            x: 0
            y: 0
            width: 128
            height: 64
        - canvas:
            id: clear_canvas
            width: 16
            height: 16
            transparent: true
        - label:
            id: title
            text: "Hi"
"""


def run_config(tmp_path: Path, block: str, base: str = BASE) -> tuple[bool, str]:
    """`esphome config` over one temporary file: did it pass, and what did it say."""
    path = tmp_path / "test.yaml"
    path.write_text(base + textwrap.dedent(block), encoding="utf-8")
    result = subprocess.run(
        [sys.executable, "-m", "esphome", "config", str(path)],
        capture_output=True,
        text=True,
        cwd=tmp_path,
    )
    output = result.stdout + result.stderr
    return "Configuration is valid" in output, output


def test_a_layer_on_a_page_with_defaults(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          lvgl:
            page_id: main_page
            width: 64
            height: 32
          effect: Plasma Ball
        """,
    )
    assert ok, output
    assert "blend: UNDER" in output or "blend: under" in output
    # 100% opacity and max brightness come out as their byte values.
    assert "opacity: 255" in output
    assert "max_brightness: 255" in output


def test_a_layer_in_an_existing_canvas_with_start_and_stop(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          lvgl:
            canvas_id: fx_canvas
            blend: over
            opacity: 50%
            max_brightness: 40%
          autostart: false

        button:
          - platform: template
            name: Go
            on_press:
              - wled_fx.start: fx
              - wled_fx.stop: fx
        """,
    )
    assert ok, output
    assert "opacity: 128" in output
    assert "max_brightness: 102" in output


def test_canvas_and_page_together_are_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          lvgl:
            canvas_id: fx_canvas
            page_id: main_page
        """,
    )
    assert not ok
    assert "exactly one of 'canvas_id'" in output


def test_a_page_layer_needs_a_size(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          lvgl:
            page_id: main_page
            width: 64
        """,
    )
    assert not ok
    assert "needs 'height'" in output


def test_a_canvas_layer_takes_no_position(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          lvgl:
            canvas_id: fx_canvas
            x: 4
        """,
    )
    assert not ok
    assert "set them on the canvas widget" in output


def test_display_id_and_lvgl_are_refused_together(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          display_id: matrix
          lvgl:
            page_id: main_page
            width: 64
            height: 32
        """,
    )
    assert not ok
    assert "not both" in output


def test_a_transparent_canvas_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          lvgl:
            canvas_id: clear_canvas
        """,
    )
    assert not ok
    assert "ARGB8888" in output


def test_zero_opacity_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          lvgl:
            page_id: main_page
            width: 64
            height: 32
            opacity: 0%
        """,
    )
    assert not ok
    assert "wled_fx.stop" in output


def test_output_format_does_not_apply_to_a_layer(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          output_format: rgb565
          lvgl:
            page_id: main_page
            width: 64
            height: 32
        """,
    )
    assert not ok
    assert "does not apply to an LVGL layer" in output
