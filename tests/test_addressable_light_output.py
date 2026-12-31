"""Which displays get the frame written straight into a light.

A display front end on ESPHome's addressable_light display writes its frame
into that display's light directly instead of through draw_pixels_at() and
display(); every other display keeps the path it had. Checked with
`esphome compile --only-generate`, which writes main.cpp without building it,
so the test reads the calls codegen made.

addressable_light only takes `update_interval: never` from ESPHome 2027.1.0
(esphome/esphome#24327), so its cases skip on an older ESPHome; the hub75 case
runs everywhere.

    pytest tests

needs pytest and the ESPHome this repository is built with.
"""

from __future__ import annotations

from pathlib import Path
import subprocess
import sys
import textwrap

from esphome.const import __version__ as ESPHOME_VERSION
import pytest

ROOT = Path(__file__).resolve().parent.parent
COMPONENTS = str(ROOT / "components").replace("\\", "/")
NAME = "wled-fx-light-output"


def _version() -> tuple[int, int, int]:
    parts = []
    for piece in ESPHOME_VERSION.split(".")[:3]:
        digits = "".join(ch for ch in piece if ch.isdigit())
        parts.append(int(digits or 0))
    return tuple(parts)  # type: ignore[return-value]


needs_never = pytest.mark.skipif(
    _version() < (2027, 1, 0),
    reason="addressable_light takes update_interval: never from ESPHome 2027.1.0",
)

HEAD = f"""
esphome:
  name: {NAME}

esp32:
  board: {{board}}
  framework:
    type: esp-idf

external_components:
  - source:
      type: local
      path: {COMPONENTS}
"""

STRIP = """
light:
  - platform: esp32_rmt_led_strip
    id: matrix_leds
    pin: GPIO16
    num_leds: 64
    chipset: WS2812
    channel_colors: GRB
    gamma_correct: 1.0
    default_transition_length: 0s
    restore_mode: ALWAYS_ON
"""


def generate(tmp_path: Path, block: str, board: str = "esp32dev") -> str:
    path = tmp_path / "test.yaml"
    path.write_text(HEAD.format(board=board) + textwrap.dedent(block), encoding="utf-8")
    result = subprocess.run(
        [sys.executable, "-m", "esphome", "compile", "--only-generate", str(path)],
        capture_output=True,
        text=True,
        cwd=tmp_path,
        check=False,
    )
    assert result.returncode == 0, result.stdout + result.stderr
    build = tmp_path / ".esphome" / "build" / NAME / "src"
    return (build / "main.cpp").read_text(encoding="utf-8") + (
        build / "esphome" / "core" / "defines.h"
    ).read_text(encoding="utf-8")


def light_display(extra: str = "", entry: str = "") -> str:
    return (
        STRIP
        + f"""
display:
  - platform: addressable_light
    id: matrix
    addressable_light_id: matrix_leds
    width: 8
    height: 8
    update_interval: never
    auto_clear_enabled: false
{textwrap.indent(textwrap.dedent(extra), "    ")}
wled_fx:
  id: fx
  display_id: matrix
  effect: Metaballs
{textwrap.indent(textwrap.dedent(entry), "  ")}
"""
    )


def test_hub75_keeps_the_display_path(tmp_path):
    generated = generate(
        tmp_path,
        """
        display:
          - platform: hub75
            id: matrix
            board: apollo-automation-m1-rev6
            panel_width: 64
            panel_height: 64
            update_interval: never
            auto_clear_enabled: false
            gamma_correct: LINEAR

        wled_fx:
          id: fx
          display_id: matrix
          effect: Metaballs
        """,
        board="esp32-s3-devkitc-1",
    )
    assert "set_light_display" not in generated
    assert "WLED_FX_ADDRESSABLE_LIGHT" not in generated


@needs_never
def test_addressable_light_with_a_mapper(tmp_path):
    generated = generate(
        tmp_path,
        light_display(
            """
            rotation: 180
            pixel_mapper: |-
              return y % 2 == 0 ? y * 8 + x : y * 8 + (7 - x);
            """
        ),
    )
    assert "#define WLED_FX_ADDRESSABLE_LIGHT" in generated
    call = next(line for line in generated.splitlines() if "set_light_display" in line)
    assert "fx->set_light_display(matrix, [" in call


@needs_never
def test_addressable_light_without_a_mapper(tmp_path):
    generated = generate(tmp_path, light_display())
    assert "fx->set_light_display(matrix, nullptr);" in generated


@needs_never
@pytest.mark.parametrize(
    "extra",
    [
        "lambda: it.line(0, 0, 7, 7);",
        "pages:\n  - lambda: it.fill(Color::BLACK);",
        "show_test_card: true",
    ],
    ids=["lambda", "pages", "test card"],
)
def test_a_display_that_draws_keeps_the_display_path(tmp_path, extra):
    generated = generate(tmp_path, light_display(extra))
    assert "set_light_display" not in generated
    assert "WLED_FX_ADDRESSABLE_LIGHT" not in generated


@needs_never
def test_a_test_card_left_off_changes_nothing(tmp_path):
    generated = generate(tmp_path, light_display("show_test_card: false"))
    assert "fx->set_light_display(matrix, nullptr);" in generated


@needs_never
def test_addressable_light_in_rgb565_keeps_the_display_path(tmp_path):
    generated = generate(tmp_path, light_display(entry="output_format: rgb565"))
    assert "set_light_display" not in generated
    assert "WLED_FX_ADDRESSABLE_LIGHT" not in generated
