"""What `render_scale:` and `mirror:` accept and where they are refused.

Runs the real `esphome config`, with the same base configuration as the LVGL
layer tests: a 128x64 hub75 display and an LVGL page with a canvas on it.

    pytest tests

needs pytest and the ESPHome this repository is built with.
"""

from __future__ import annotations

from test_lvgl_layer_schema import run_config


def test_a_display_takes_scale_and_mirror(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          display_id: matrix
          render_scale: 2
          mirror: x
        """,
    )
    assert ok, output
    assert "render_scale: 2" in output
    assert "mirror: x" in output


def test_a_layer_takes_scale_and_mirror(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          lvgl:
            canvas_id: fx_canvas
          render_scale: 4
          mirror: both
        """,
    )
    assert ok, output


def test_mirror_y_is_the_letter_not_a_yaml_boolean(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          display_id: matrix
          mirror: y
        """,
    )
    assert ok, output
    assert "mirror: y" in output


def test_a_scale_of_three_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          display_id: matrix
          render_scale: 3
        """,
    )
    assert not ok
    assert "render_scale" in output


def test_a_mirror_that_is_not_an_axis_is_refused(tmp_path):
    ok, output = run_config(
        tmp_path,
        """
        wled_fx:
          id: fx
          display_id: matrix
          mirror: diagonal
        """,
    )
    assert not ok
    assert "mirror" in output


def test_a_stub_entry_refuses_both(tmp_path):
    for key, value in (("render_scale", "2"), ("mirror", "x")):
        ok, output = run_config(
            tmp_path,
            f"""
            wled_fx:
              {key}: {value}
            """,
        )
        assert not ok, key
        assert "only applies to a wled_fx entry that drives a display" in output, key
