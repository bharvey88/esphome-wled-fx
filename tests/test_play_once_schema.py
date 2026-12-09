"""What the `wled_fx.play_once` action accepts and what it refuses.

Runs the real `esphome config` over a temporary file, as
test_lvgl_layer_schema.py does.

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

logger:

wled_fx:
  id: fx
  display_id: matrix
"""


def run_config(tmp_path: Path, block: str) -> tuple[bool, str]:
    """`esphome config` over one temporary file: did it pass, and what did it say."""
    path = tmp_path / "test.yaml"
    path.write_text(BASE + textwrap.dedent(block), encoding="utf-8")
    result = subprocess.run(
        [sys.executable, "-m", "esphome", "config", str(path)],
        capture_output=True,
        text=True,
        cwd=tmp_path,
    )
    output = result.stdout + result.stderr
    return "Configuration is valid" in output, output


def button(action: str) -> str:
    """A template button whose on_press is `action`, indented to fit."""
    body = textwrap.indent(textwrap.dedent(action).strip(), " " * 6)
    return f"""
button:
  - platform: template
    name: Go
    on_press:
{body}
"""


def test_everything_given(tmp_path):
    ok, output = run_config(
        tmp_path,
        button(
            """
            - wled_fx.play_once:
                id: fx
                effect: PS Fireworks
                duration: 3s
                fade_in: 200ms
                fade_out: 1s
                until_dark: true
                palette: Party
                speed: 10
                intensity: 20
                custom1: 30
                custom2: 40
                custom3: 31
                check1: true
                check2: false
                check3: true
                on_done:
                  - logger.log: done
            """
        ),
    )
    assert ok, output


def test_effect_and_duration_alone(tmp_path):
    ok, output = run_config(
        tmp_path,
        button(
            """
            - wled_fx.play_once:
                id: fx
                effect: DNA
                duration: 500ms
            """
        ),
    )
    assert ok, output


def test_templated_values(tmp_path):
    ok, output = run_config(
        tmp_path,
        button(
            """
            - wled_fx.play_once:
                id: fx
                effect: !lambda 'return std::string("DNA");'
                duration: !lambda 'return 1000;'
                palette: !lambda 'return std::string("Party");'
                speed: !lambda 'return 12;'
                until_dark: !lambda 'return false;'
            """
        ),
    )
    assert ok, output


def test_duration_is_required(tmp_path):
    ok, output = run_config(
        tmp_path,
        button(
            """
            - wled_fx.play_once:
                id: fx
                effect: DNA
            """
        ),
    )
    assert not ok
    assert "duration" in output


def test_an_unknown_effect_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        button(
            """
            - wled_fx.play_once:
                id: fx
                effect: No Such Effect
                duration: 1s
            """
        ),
    )
    assert not ok
    assert "No Such Effect" in output


def test_custom3_stops_at_31(tmp_path):
    ok, output = run_config(
        tmp_path,
        button(
            """
            - wled_fx.play_once:
                id: fx
                effect: DNA
                duration: 1s
                custom3: 32
            """
        ),
    )
    assert not ok
    assert "custom3" in output
