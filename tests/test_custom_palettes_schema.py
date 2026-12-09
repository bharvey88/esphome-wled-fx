"""What `custom_palettes:` and `wled_fx.set_custom_palette` accept and refuse.

Runs the real `esphome config` over a temporary file, because the option is
build wide and the check that only one entry carries it needs every entry in
view.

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


def run_config(tmp_path: Path, block: str) -> tuple[bool, str]:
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


def test_colours_in_every_spelling(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          - id: fx
            display_id: matrix
            palette: Team
            custom_palettes:
              - colors: ["#0C2340", "FA4616"]
              - colors: [0xC8102E, "0xFFB81C", "#FFFFFF"]
        """,
    )
    assert ok, output


def test_team_names_pass_as_a_palette_before_anything_sets_them(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          - id: fx
            display_id: matrix
            palette: team 4
        """,
    )
    assert ok, output


def test_one_colour_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          - id: fx
            display_id: matrix
            custom_palettes:
              - colors: ["#0C2340"]
        """,
    )
    assert not ok
    assert "2 to 18 colours" in output


def test_a_fifth_palette_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          - id: fx
            display_id: matrix
            custom_palettes:
              - colors: [0x000000, 0xFFFFFF]
              - colors: [0x000000, 0xFFFFFF]
              - colors: [0x000000, 0xFFFFFF]
              - colors: [0x000000, 0xFFFFFF]
              - colors: [0x000000, 0xFFFFFF]
        """,
    )
    assert not ok
    assert "4 custom palettes at most" in output


def test_a_colour_that_is_not_hex_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          - id: fx
            display_id: matrix
            custom_palettes:
              - colors: ["navy", "#FFFFFF"]
        """,
    )
    assert not ok
    assert "six hex digits" in output


def test_only_one_entry_carries_them(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          - id: fx
            display_id: matrix
            custom_palettes:
              - colors: [0x000000, 0xFFFFFF]
          - custom_palettes:
              - colors: [0x000000, 0xFFFFFF]
        """,
    )
    assert not ok
    assert "Only one wled_fx entry can carry 'custom_palettes'" in output


def test_the_action_with_a_list_and_with_a_lambda(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          - id: fx
            display_id: matrix

        interval:
          - interval: 1h
            then:
              - wled_fx.set_custom_palette:
                  id: fx
                  colors: ["#0C2340", "#FA4616"]
              - wled_fx.set_custom_palette:
                  id: fx
                  index: 3
                  colors: !lambda "return {0x0C2340, 0xFA4616};"
              - wled_fx.set_palette:
                  id: fx
                  palette: Team
        """,
    )
    assert ok, output


def test_the_action_refuses_index_4(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          - id: fx
            display_id: matrix

        interval:
          - interval: 1h
            then:
              - wled_fx.set_custom_palette:
                  id: fx
                  index: 4
                  colors: ["#0C2340", "#FA4616"]
        """,
    )
    assert not ok
