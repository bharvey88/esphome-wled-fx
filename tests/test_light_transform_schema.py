"""What `transform:` on the light effect accepts and where it is refused.

Runs the real `esphome config`, with the same strip base as the frame pacing
tests: a 60 LED WS2812 strip on an ESP32.

    pytest tests

needs pytest and the ESPHome this repository is built with.
"""

from __future__ import annotations

import textwrap

from test_frame_pacing_schema import STRIP, run_config

LIGHT = """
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
          name: Matrix
"""


def effect(block: str) -> str:
    """The light above with `block` added to its wled_fx effect."""
    lines = "".join(f"          {line}\n" for line in textwrap.dedent(block).strip().splitlines())
    return LIGHT + lines


def test_a_matrix_takes_a_transform(tmp_path):
    ok, output = run_config(
        tmp_path,
        STRIP,
        effect(
            """
            width: 10
            height: 6
            serpentine: true
            transform:
              swap_xy: true
              mirror_x: true
            """
        ),
    )
    assert ok, output
    assert "swap_xy: true" in output
    assert "mirror_x: true" in output
    # The axis left out defaults to false.
    assert "mirror_y: false" in output


def test_the_transform_is_optional(tmp_path):
    ok, output = run_config(
        tmp_path,
        STRIP,
        effect(
            """
            width: 10
            height: 6
            serpentine: true
            """
        ),
    )
    assert ok, output
    assert "swap_xy" not in output


def test_a_strip_refuses_a_transform(tmp_path):
    ok, output = run_config(
        tmp_path,
        STRIP,
        effect(
            """
            transform:
              mirror_x: true
            """
        ),
    )
    assert not ok
    assert "transform" in output
    assert "width" in output


def test_an_unknown_axis_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        STRIP,
        effect(
            """
            width: 10
            height: 6
            transform:
              rotate: 90
            """
        ),
    )
    assert not ok
    assert "rotate" in output
