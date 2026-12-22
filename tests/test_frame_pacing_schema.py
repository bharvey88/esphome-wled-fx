"""What the frame pacing options accept and refuse.

skip_late_frames, render_limit and render_limit_frames on a display entry and
on a light effect, the wled_fx.set_throttle action and the skipped_frames
sensor, each run through the real `esphome config` over a temporary file.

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

DISPLAY = f"""
esphome:
  name: wled-fx-test

esp32:
  board: esp32-s3-devkitc-1
  framework:
    type: esp-idf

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

STRIP = f"""
esphome:
  name: wled-fx-test

esp32:
  board: esp32dev
  framework:
    type: esp-idf

external_components:
  - source:
      type: local
      path: {COMPONENTS}
"""


def run_config(tmp_path: Path, base: str, block: str) -> tuple[bool, str]:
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


def test_a_display_takes_all_three_and_the_action_and_sensor(tmp_path):
    ok, output = run_config(
        tmp_path,
        DISPLAY,
        """
        wled_fx:
          id: fx
          display_id: matrix
          effect: Plasma Ball
          skip_late_frames: true
          render_limit: 60ms
          render_limit_frames: 8

        sensor:
          - platform: wled_fx
            type: skipped_frames
            name: Skipped frames
          - platform: wled_fx
            type: render_time
            name: Render time

        button:
          - platform: template
            name: Slow down
            on_press:
              - wled_fx.set_throttle:
                  id: fx
                  divisor: 2
              - wled_fx.set_throttle:
                  id: fx
                  divisor: !lambda return 1;
        """,
    )
    assert ok, output
    assert "render_limit: 60ms" in output
    assert "render_limit_frames: 8" in output
    # The count is a running total; render_time keeps its microseconds.
    assert output.count("unit_of_measurement: frames") == 1
    assert output.count("state_class: total_increasing") == 1


def test_render_limit_never_is_the_same_as_leaving_it_out(tmp_path):
    ok, output = run_config(
        tmp_path,
        DISPLAY,
        """
        wled_fx:
          id: fx
          display_id: matrix
          render_limit: never
        """,
    )
    assert ok, output


def test_render_limit_frames_without_a_limit_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        DISPLAY,
        """
        wled_fx:
          id: fx
          display_id: matrix
          render_limit_frames: 3
        """,
    )
    assert not ok
    assert "render_limit_frames" in output and "runaway guard is off" in output


def test_a_divisor_of_zero_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        DISPLAY,
        """
        wled_fx:
          id: fx
          display_id: matrix

        button:
          - platform: template
            name: Stop
            on_press:
              - wled_fx.set_throttle:
                  id: fx
                  divisor: 0
        """,
    )
    assert not ok
    assert "divisor" in output


def test_a_bare_stub_refuses_pacing(tmp_path):
    # A stub only exists for the light front end; its effects carry their own.
    ok, output = run_config(
        tmp_path,
        STRIP,
        """
        wled_fx:
          skip_late_frames: true
        """,
    )
    assert not ok
    assert "skip_late_frames" in output


def test_a_light_effect_takes_them_too(tmp_path):
    ok, output = run_config(
        tmp_path,
        STRIP,
        """
        wled_fx:

        light:
          - platform: esp32_rmt_led_strip
            id: strip
            name: Strip
            pin: GPIO16
            num_leds: 60
            rgb_order: GRB
            chipset: WS2812
            effects:
              - wled_fx:
                  id: strip_fx
                  name: Rainbow
                  effect: Rainbow
                  skip_late_frames: true
                  render_limit: 40ms
        """,
    )
    assert ok, output
    assert "render_limit: 40ms" in output


def test_an_update_interval_of_zero_is_refused_on_a_display(tmp_path):
    # The pacing code divides by the interval.
    ok, output = run_config(
        tmp_path,
        DISPLAY,
        """
        wled_fx:
          id: fx
          display_id: matrix
          update_interval: 0ms
        """,
    )
    assert not ok
    assert "update_interval" in output


def test_an_update_interval_of_zero_is_refused_on_a_light_effect(tmp_path):
    ok, output = run_config(
        tmp_path,
        STRIP,
        """
        wled_fx:

        light:
          - platform: esp32_rmt_led_strip
            id: strip
            name: Strip
            pin: GPIO16
            num_leds: 60
            rgb_order: GRB
            chipset: WS2812
            effects:
              - wled_fx:
                  update_interval: 0ms
        """,
    )
    assert not ok
    assert "update_interval" in output
