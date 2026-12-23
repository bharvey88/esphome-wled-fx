"""WLED effect engine for ESPHome.

This file is independent work. It holds no effect list, palette data or parameter
tables copied from WLED: the names it validates against are read out of the C++
sources at config time, and everything derived from WLED lives there, under
GPLv3. See PORTING.md.
"""

import logging
from pathlib import Path
import re

from esphome.const import __version__ as ESPHOME_VERSION


def _version_tuple(text):
    """2026.3.0, 2026.3.0b1 and 2026.3.0-dev all read as (2026, 3, 0)."""
    match = re.match(r"(\d+)\.(\d+)\.(\d+)", text)
    return tuple(int(part) for part in match.groups()) if match else (0, 0, 0)


# The oldest ESPHome each part builds on, found by compiling the examples on
# each release; .github/workflows/esphome-versions.yml keeps them true and
# README "ESPHome versions" says what moves them. Older releases are refused
# here, before the imports and decorators below reach a keyword or a module
# they do not have and fail with an error that does not say why.
MIN_ESPHOME = (2026, 3, 0)
MIN_ESPHOME_AUDIO = (2026, 5, 0)
MIN_ESPHOME_LVGL = (2026, 5, 0)


def _version_text(version):
    return ".".join(str(part) for part in version)


if _version_tuple(ESPHOME_VERSION) < MIN_ESPHOME:
    raise ImportError(
        f"wled_fx needs ESPHome {_version_text(MIN_ESPHOME)} or newer, and this "
        f"is ESPHome {ESPHOME_VERSION}. Update ESPHome, or pin an older "
        "wled_fx; README \"ESPHome versions\" has the window."
    )

from esphome import automation
import esphome.codegen as cg
# Aliased, every one of them: this package has subpackages called number,
# switch, select and light, and importing one binds its name on this module
# and would shadow the ESPHome component of the same name.
from esphome.components import display, microphone
from esphome.components import light as light_component
from esphome.components import number as number_component
from esphome.components import select as select_component
from esphome.components import switch as switch_component
from esphome.components import time as time_component
from esphome.components.light.effects import register_addressable_effect
from esphome.components.light.types import AddressableLightEffect
import esphome.config_validation as cv
from esphome.core import CORE
from esphome.const import (
    CONF_BLUE,
    CONF_BRIGHTNESS,
    CONF_DEFAULT_TRANSITION_LENGTH,
    CONF_DISPLAY_ID,
    CONF_ENTITY_CATEGORY,
    CONF_GAMMA_CORRECT,
    CONF_GREEN,
    CONF_HEIGHT,
    CONF_ICON,
    CONF_ID,
    CONF_INITIAL_STATE,
    CONF_LAMBDA,
    CONF_MICROPHONE,
    CONF_MIRROR_X,
    CONF_MIRROR_Y,
    CONF_MODE,
    CONF_NAME,
    CONF_OUTPUT_ID,
    CONF_PAGES,
    CONF_PIXEL_MAPPER,
    CONF_PLATFORM,
    CONF_RED,
    CONF_STATE,
    CONF_SWAP_XY,
    CONF_TEXT,
    CONF_TIME_ID,
    CONF_TRANSFORM,
    CONF_TYPE,
    CONF_UPDATE_INTERVAL,
    CONF_WEB_SERVER,
    CONF_WIDTH,
    PLATFORM_ESP32,
)
import esphome.final_validate as fv

from .effect_index import (
    CHECK_KEYS,
    COLOR_KEYS,
    CONTROL_KEYS,
    PALETTE_KEY,
    SLIDER_KEYS,
    SLIDER_MAXIMUM,
    Control,
    available_effects,
    clock_effects,
    controls_by_key,
    effect_macro,
    effect_names,
    metadata_for,
    one_dimensional_only,
    palette_names,
    suggestion,
    two_dimensional_only,
)

_LOGGER = logging.getLogger(__name__)


def _needs_esphome(minimum, what):
    """A validator that refuses a block this ESPHome is too old to build.

    It goes first in the block's schema, so an older release gets this rather
    than a compile error about a header it does not have, or an ImportError
    from the lvgl package.
    """

    def validator(value):
        if _version_tuple(ESPHOME_VERSION) < minimum:
            raise cv.Invalid(
                f"{what} needs ESPHome {_version_text(minimum)} or newer, and "
                f"this is ESPHome {ESPHOME_VERSION}. The display and light "
                f"front ends build from {_version_text(MIN_ESPHOME)}."
            )
        return value

    return validator


CODEOWNERS = ["@bharvey88"]
DOMAIN = "wled_fx"
MULTI_CONF = True

CONF_WLED_FX_ID = "wled_fx_id"
CONF_EFFECTS = "effects"
CONF_EFFECT = "effect"
CONF_PALETTE = "palette"
CONF_SPEED = "speed"
CONF_INTENSITY = "intensity"
CONF_CUSTOM1 = "custom1"
CONF_CUSTOM2 = "custom2"
CONF_CUSTOM3 = "custom3"
CONF_CHECK1 = "check1"
CONF_CHECK2 = "check2"
CONF_CHECK3 = "check3"
CONF_SERPENTINE = "serpentine"
CONF_USE_LIGHT_COLOR = "use_light_color"
CONF_INCLUDE_1D_EFFECTS = "include_1d_effects"
CONF_AUTO_CLEAR_ENABLED = "auto_clear_enabled"
CONF_AUDIO = "audio"
CONF_AUDIO_ID = "audio_id"
CONF_GAIN = "gain"
CONF_SQUELCH = "squelch"
CONF_INPUT_LEVEL = "input_level"
CONF_AGC = "agc"
CONF_SCALING = "scaling"
CONF_LIMITER = "limiter"
CONF_ATTACK = "attack"
CONF_DECAY = "decay"
CONF_MIC_FILTER = "mic_filter"
CONF_BANDPASS = "bandpass"
CONF_PASSIVE = "passive"
CONF_TASK_IN_PSRAM = "task_in_psram"
CONF_OPTIMIZE = "optimize"
CONF_CANVAS_MEMORY = "canvas_memory"
CONF_LOOP_INTERVAL = "loop_interval"
CONF_OUTPUT_FORMAT = "output_format"
CONF_DITHER = "dither"
CONF_MAX_POWER = "max_power"
CONF_AUTOSTART = "autostart"
CONF_ON_START = "on_start"
CONF_ON_STOP = "on_stop"
CONF_LVGL = "lvgl"
CONF_CANVAS_ID = "canvas_id"
CONF_PAGE_ID = "page_id"
CONF_X = "x"
CONF_Y = "y"
CONF_BLEND = "blend"
CONF_OPACITY = "opacity"
CONF_MAX_BRIGHTNESS = "max_brightness"
CONF_RENDER_SCALE = "render_scale"
CONF_MIRROR = "mirror"

# The scales render_scale takes. Each divides a power-of-two panel side
# exactly; anything else leaves a short block at the edge, which works but has
# no use on the panels this is for.
RENDER_SCALES = (1, 2, 4)
# What `mirror:` reflects, as (x, y).
MIRRORS = {
    "none": (False, False),
    "x": (True, False),
    "y": (False, True),
    "both": (True, True),
}
CONF_CUSTOM_PALETTES = "custom_palettes"
CONF_COLORS = "colors"
CONF_INDEX = "index"

# The custom palettes' names, slot 0 to 3. Not WLED data: WLED leaves a custom
# palette unnamed. The same four strings are CUSTOM_PALETTE_NAMES in
# wf_palette_util.cpp, and slot k takes WLED's ID for custom palette k.
CUSTOM_PALETTE_NAMES = ["Team", "Team 2", "Team 3", "Team 4"]
CUSTOM_PALETTE_ID_BASE = 200
# WLED reads at most 18 stops from a palette file.
CUSTOM_PALETTE_MAX_COLORS = 18
CONF_SKIP_LATE_FRAMES = "skip_late_frames"
CONF_RENDER_LIMIT = "render_limit"
CONF_RENDER_LIMIT_FRAMES = "render_limit_frames"
CONF_DIVISOR = "divisor"
CONF_DURATION = "duration"
CONF_FADE_IN = "fade_in"
CONF_FADE_OUT = "fade_out"
CONF_UNTIL_DARK = "until_dark"
CONF_ON_DONE = "on_done"
CONF_TRANSITION = "transition"

# update_interval: never is stored as uint32_t max.
UPDATE_INTERVAL_NEVER = 4294967295

# WLED's FRAMETIME at its default WLED_FPS of 42, which is the frame period the
# effect bodies were written against. Kept in step with FRAMETIME in
# wf_segment.h and with frame_interval_ in wled_fx_light.h.
FRAMETIME = "23ms"
DEFAULT_FRAME_INTERVAL = cv.positive_time_period_milliseconds(FRAMETIME)
# A frame interval of 0 would divide by zero in the pacing code, so 1 ms is
# the floor. That is already far faster than any panel can be pushed.
_FRAME_INTERVAL = cv.All(
    cv.positive_time_period_milliseconds,
    cv.Range(min=cv.TimePeriod(milliseconds=1)),
)

# WLED's own output gamma, applied to the finished frame in show()
# (wled00/FX_fcn.cpp:1723) and on by default there (wled00/wled.h:412 and :414).
# The display front end is the stage that stands in for show(), so it carries
# the same default. 1.0 turns the stage off, for an output that already applies
# a curve of its own.
DEFAULT_OUTPUT_GAMMA = 2.2

# --- the main loop -----------------------------------------------------------
#
# ESPHome runs its component phase at most every 16 ms. A 23 ms frame deadline
# against a 16 ms tick lands late as soon as a rendered tick runs long, which is
# what turns effects whose own work is 13 ms into 29 ms frames. See
# WledFxDisplay::lower_loop_interval_() for the mechanism. It applies while the
# effect runs, between start() and stop().
#
# `auto` asks for a third of the frame period, floored here so a very fast frame
# interval cannot ask for a 1 ms loop. It only ever lowers the interval, never
# raises it. `never` leaves ESPHome's own setting alone.
LOOP_INTERVAL_AUTO_DIVISOR = 3
LOOP_INTERVAL_FLOOR_MS = 4

# --- frame pacing ------------------------------------------------------------
#
# The runaway guard is off unless a configuration sets `render_limit`. A device
# frame at 128x64 is up to 53 ms for the effects Game Day carries (Distortion
# Waves, docs/effect-costs.json), and the 1D effects a matrix can opt into are
# slower still, so any limit that catches a runaway also swaps out effects that
# are merely heavy on a big canvas. Five frames in a row by default, so one slow
# first frame (a particle system being allocated) never trips it.
RENDER_LIMIT_FRAMES_DEFAULT = 5

# Where somebody who installed this with external_components can actually read
# the effect and palette lists. A bare "see README.md" means nothing to them.
EFFECT_LIST_URL = "https://github.com/bharvey88/esphome-wled-fx#effects"

# --- optimisation ------------------------------------------------------------
#
# ESPHome compiles a firmware with -Os. That is right for a firmware and wrong
# for a per-pixel loop that runs 43 times a second, which is why WLED builds its
# effects for speed. `speed` puts the component's own translation units, and
# nothing else in the build, on -O2 through the pragma in wf_optimize.h.
#
# The default is speed, because the reason to install this component is to watch
# it run. `size` is for a board that is short of flash; README.md has the cost
# per configuration.
OPTIMIZE_MODES = ("speed", "size")

wled_fx_ns = cg.esphome_ns.namespace("wled_fx")
WledFxController = wled_fx_ns.class_("WledFxController")
WledFxDisplay = wled_fx_ns.class_("WledFxDisplay", cg.Component, WledFxController)
WledFxLvgl = wled_fx_ns.class_("WledFxLvgl", WledFxDisplay)
LayerBlend = WledFxLvgl.enum("Blend", is_class=True)
LAYER_BLENDS = {"under": LayerBlend.UNDER, "over": LayerBlend.OVER}
WledFxLightEffect = wled_fx_ns.class_(
    "WledFxLightEffect", AddressableLightEffect, WledFxController
)
WledFxAudioSource = wled_fx_ns.class_("WledFxAudioSource", cg.Component)

SetEffectAction = wled_fx_ns.class_("SetEffectAction", automation.Action)
NextEffectAction = wled_fx_ns.class_("NextEffectAction", automation.Action)
SetPaletteAction = wled_fx_ns.class_("SetPaletteAction", automation.Action)
SetTextAction = wled_fx_ns.class_("SetTextAction", automation.Action)
SetSliderAction = wled_fx_ns.class_("SetSliderAction", automation.Action)
SetCheckAction = wled_fx_ns.class_("SetCheckAction", automation.Action)
SetColorAction = wled_fx_ns.class_("SetColorAction", automation.Action)
SetCustomPaletteAction = wled_fx_ns.class_("SetCustomPaletteAction", automation.Action)
StartAction = wled_fx_ns.class_("StartAction", automation.Action)
StopAction = wled_fx_ns.class_("StopAction", automation.Action)
SetThrottleAction = wled_fx_ns.class_("SetThrottleAction", automation.Action)
PlayOnceAction = wled_fx_ns.class_("PlayOnceAction", automation.Action)
OneShotDoneTrigger = wled_fx_ns.class_(
    "OneShotDoneTrigger", automation.Trigger.template()
)
StartTrigger = wled_fx_ns.class_("StartTrigger", automation.Trigger.template())
StopTrigger = wled_fx_ns.class_("StopTrigger", automation.Trigger.template())
ControlSlider = wled_fx_ns.enum("ControlSlider", is_class=True)
ControlCheck = wled_fx_ns.enum("ControlCheck", is_class=True)

# Where the canvas and the small per-frame buffers go. MemoryPolicy in
# wf_platform.h is the same three values and explains the trade.
MemoryPolicy = wled_fx_ns.enum("MemoryPolicy", is_class=True)
MEMORY_POLICIES = {
    "auto": MemoryPolicy.AUTO,
    "internal": MemoryPolicy.INTERNAL,
    "psram": MemoryPolicy.PSRAM,
}

# The pixel format the display front end hands draw_pixels_at(). See
# _output_format_for() for when the default is not rgb888.
OutputFormat = wled_fx_ns.enum("OutputFormat", is_class=True)
OUTPUT_FORMATS = {
    "rgb888": OutputFormat.RGB888,
    "rgb565": OutputFormat.RGB565,
}

SLIDERS = {
    CONF_SPEED: ControlSlider.CONTROL_SLIDER_SPEED,
    CONF_INTENSITY: ControlSlider.CONTROL_SLIDER_INTENSITY,
    CONF_CUSTOM1: ControlSlider.CONTROL_SLIDER_CUSTOM1,
    CONF_CUSTOM2: ControlSlider.CONTROL_SLIDER_CUSTOM2,
    CONF_CUSTOM3: ControlSlider.CONTROL_SLIDER_CUSTOM3,
}
CHECKS = {
    CONF_CHECK1: ControlCheck.CONTROL_CHECK_CHECK1,
    CONF_CHECK2: ControlCheck.CONTROL_CHECK_CHECK2,
    CONF_CHECK3: ControlCheck.CONTROL_CHECK_CHECK3,
}


# --- the entity classes -------------------------------------------------------
#
# Declared here rather than in each platform package, because `controls:` builds
# the same entities out of this file. One declaration each, so a generic
# "Custom 1" written under `number:` and a named "Spawning rate" built by
# `controls:` are the same C++ class with the same runtime behaviour.

WledFxNumber = wled_fx_ns.class_("WledFxNumber", number_component.Number, cg.Component)
WledFxNumberType = wled_fx_ns.enum("WledFxNumberType", is_class=True)
NUMBER_TYPES = {
    CONF_SPEED: WledFxNumberType.WLED_FX_NUMBER_TYPE_SPEED,
    CONF_INTENSITY: WledFxNumberType.WLED_FX_NUMBER_TYPE_INTENSITY,
    CONF_CUSTOM1: WledFxNumberType.WLED_FX_NUMBER_TYPE_CUSTOM1,
    CONF_CUSTOM2: WledFxNumberType.WLED_FX_NUMBER_TYPE_CUSTOM2,
    CONF_CUSTOM3: WledFxNumberType.WLED_FX_NUMBER_TYPE_CUSTOM3,
}

WledFxSwitch = wled_fx_ns.class_("WledFxSwitch", switch_component.Switch, cg.Component)
WledFxSwitchType = wled_fx_ns.enum("WledFxSwitchType", is_class=True)
SWITCH_TYPES = {
    CONF_CHECK1: WledFxSwitchType.WLED_FX_SWITCH_TYPE_CHECK1,
    CONF_CHECK2: WledFxSwitchType.WLED_FX_SWITCH_TYPE_CHECK2,
    CONF_CHECK3: WledFxSwitchType.WLED_FX_SWITCH_TYPE_CHECK3,
}

WledFxSelect = wled_fx_ns.class_("WledFxSelect", select_component.Select, cg.Component)
WledFxSelectType = wled_fx_ns.enum("WledFxSelectType", is_class=True)
SELECT_TYPES = {
    CONF_EFFECT: WledFxSelectType.WLED_FX_SELECT_TYPE_EFFECT,
    CONF_PALETTE: WledFxSelectType.WLED_FX_SELECT_TYPE_PALETTE,
}

WledFxColorLight = wled_fx_ns.class_(
    "WledFxColorLight", light_component.LightOutput, cg.Component
)
WledFxColorLightType = wled_fx_ns.enum("WledFxColorLightType", is_class=True)
COLOR_LIGHT_TYPES = {
    "color1": WledFxColorLightType.WLED_FX_COLOR_LIGHT_TYPE_COLOR1,
    "color2": WledFxColorLightType.WLED_FX_COLOR_LIGHT_TYPE_COLOR2,
    "color3": WledFxColorLightType.WLED_FX_COLOR_LIGHT_TYPE_COLOR3,
}

# Segment::colors[0] in wf_segment.h, which is WLED's own DEFAULT_COLOR
# (wled00/FX.h:45): 0xFFA000, an amber with 160 of green. It has to be this
# value and not a rounder one, because the light writes it into the engine at
# boot and it is what every effect draws on palette "Default", and what the four
# dynamic palettes are built from.
DEFAULT_COLOR1 = (0xFF, 0xA0, 0x00)


def color_light_schema(slot: str, *, with_parent_id: bool = True) -> cv.Schema:
    """The schema for one colour slot's light.

    A fresh device comes up with exactly the colours the engine already had, so
    adding these entities does not change what any effect looks like: colour 1
    on at WLED's own primary, colour 2 and colour 3 black.

    `with_parent_id` is off for a light that `controls:` builds, which already
    knows its controller and must not make the user name one.
    """
    if slot == "color1":
        restore_mode = "RESTORE_DEFAULT_ON"
        initial_state = {
            CONF_STATE: True,
            CONF_BRIGHTNESS: 1.0,
            CONF_RED: DEFAULT_COLOR1[0] / 255,
            CONF_GREEN: DEFAULT_COLOR1[1] / 255,
            CONF_BLUE: DEFAULT_COLOR1[2] / 255,
        }
    else:
        restore_mode = "RESTORE_DEFAULT_OFF"
        initial_state = {CONF_STATE: False}
    parent = (
        {cv.GenerateID(CONF_WLED_FX_ID): cv.use_id(WledFxController)}
        if with_parent_id
        else {}
    )
    return (
        light_component.light_schema(
            WledFxColorLight, light_component.LightType.RGB, default_restore_mode=restore_mode
        )
        .extend(
            {
                **parent,
                # A colour slot is a value, not a lamp: the picker should hand
                # the engine the colour it shows, without a display gamma bent
                # into it and without a second of fading on the way.
                cv.Optional(CONF_GAMMA_CORRECT, default=1.0): cv.positive_float,
                cv.Optional(
                    CONF_DEFAULT_TRANSITION_LENGTH, default="0s"
                ): cv.positive_time_period_milliseconds,
                cv.Optional(CONF_INITIAL_STATE, default=initial_state): (
                    light_component.LIGHT_STATE_SCHEMA
                ),
            }
        )
        .extend(cv.COMPONENT_SCHEMA)
    )


async def color_light_to_code(config, slot: str, parent):
    """Builds one colour slot's light and points it at its controller."""
    var = cg.new_Pvariable(config[CONF_OUTPUT_ID], COLOR_LIGHT_TYPES[slot])
    await light_component.register_light(var, config)
    await cg.register_component(var, config)
    await cg.register_parented(var, parent)
    return var


def _known_effect(value):
    """An effect name that the C++ sources actually register.

    Without this a typo is accepted, `set_effect_by_name()` returns false at
    boot and the device quietly runs whatever effect it started with.
    """
    value = cv.string(value)
    names = effect_names()
    if any(value.casefold() == name.casefold() for name in names):
        return value
    raise cv.Invalid(
        f'"{value}" is not a WLED FX effect.{suggestion(value, names)} '
        "Names are the WLED display names; the full list is at "
        f"{EFFECT_LIST_URL}"
    )


def _known_palette(value):
    """A palette name that the C++ sources actually register.

    The custom palettes' names pass too: code can set one at runtime, so
    whether it is set by the time the name is used is not known here.
    """
    value = cv.string(value)
    names = palette_names() + CUSTOM_PALETTE_NAMES
    if any(value.casefold() == name.casefold() for name in names):
        return value
    raise cv.Invalid(
        f'"{value}" is not a WLED FX palette.{suggestion(value, names)} '
        f"The full list is at {EFFECT_LIST_URL}"
    )


# --- what an output offers ---------------------------------------------------
#
# Which effects a front end offers depends on the shape of what it drives. The
# rule, and the reason for it, is on effect_available() in wf_registry.h; this
# is the same rule at config time, reading the same flags out of the same C++
# sources, so an effect the device would refuse is refused here with an
# explanation instead. tools/check_effect_names.py fails if the two ever drift.
#
#   1D output: an addressable light with no width and height. Offers the 1D
#              effects and the ones written for both. A 2D-only effect there is
#              a solid fill, and no option changes that.
#   2D output: any display, or a light given a width and a height. Offers the
#              2D-capable effects. The 1D-only ones are hidden until the
#              configuration asks for them with include_1d_effects.

# The lines that tell somebody what to do about it, rather than only what is
# wrong. Kept here so the light effect and the display front end say the same
# thing.
_OPT_IN_LINE = (
    f"Add '{CONF_INCLUDE_1D_EFFECTS}: true' to this entry to offer the 1D "
    "effects here as well; they run through WLED's own 1D to 2D mapping, "
    "which is what they have always done on a matrix."
)
_GIVE_GEOMETRY_LINE = (
    "Give this effect a 'width' and a 'height' to describe a matrix wired as "
    "one strip, or pick an effect that runs on a strip."
)


def _layout_name(two_dimensional: bool) -> str:
    return "a matrix" if two_dimensional else "a one dimensional strip"


def _unavailable_reason(name: str, two_dimensional: bool, include_1d: bool) -> str | None:
    """Why this output cannot offer the effect, or None when it can."""
    if name.casefold() in {n.casefold() for n in available_effects(two_dimensional, include_1d)}:
        return None
    if not two_dimensional:
        return (
            f'"{name}" only runs on a matrix, and this output is a one '
            "dimensional strip, where it renders a solid colour and nothing "
            f"else. {_GIVE_GEOMETRY_LINE}"
        )
    return (
        f'"{name}" is a 1D effect and this output is a matrix. WLED FX offers '
        "the 2D effects on a matrix, because a 1D effect stretched over a panel "
        f"is rarely what somebody meant. {_OPT_IN_LINE}"
    )


def _check_effect_fits(config, two_dimensional: bool, include_1d: bool):
    """Rejects an 'effect:' the configured layout cannot run."""
    effect = config.get(CONF_EFFECT)
    if effect is None:
        return
    if (reason := _unavailable_reason(effect, two_dimensional, include_1d)) is not None:
        raise cv.Invalid(reason, path=[CONF_EFFECT])


CONTROL_SCHEMA = {
    cv.Optional(CONF_EFFECT): _known_effect,
    cv.Optional(CONF_PALETTE): _known_palette,
    cv.Optional(CONF_SPEED): cv.int_range(min=0, max=255),
    cv.Optional(CONF_INTENSITY): cv.int_range(min=0, max=255),
    cv.Optional(CONF_CUSTOM1): cv.int_range(min=0, max=255),
    cv.Optional(CONF_CUSTOM2): cv.int_range(min=0, max=255),
    cv.Optional(CONF_CUSTOM3): cv.int_range(min=0, max=31),
    cv.Optional(CONF_CHECK1): cv.boolean,
    cv.Optional(CONF_CHECK2): cv.boolean,
    cv.Optional(CONF_CHECK3): cv.boolean,
    cv.Optional(CONF_TEXT): cv.string,
    # A crossfade between effects, in milliseconds. 0, the default, cuts, and
    # allocates nothing; above 0 a second canvas is allocated once at setup.
    cv.Optional(CONF_TRANSITION): cv.positive_time_period_milliseconds,
}

# The same keys as plain strings, for the checks that look inside a validated
# config rather than build a schema out of them.
_CONTROL_KEYS = (
    CONF_EFFECT,
    CONF_PALETTE,
    CONF_SPEED,
    CONF_INTENSITY,
    CONF_CUSTOM1,
    CONF_CUSTOM2,
    CONF_CUSTOM3,
    CONF_CHECK1,
    CONF_CHECK2,
    CONF_CHECK3,
    CONF_TEXT,
    CONF_TRANSITION,
)

# --- frame pacing ------------------------------------------------------------
#
# The same three keys on a display entry, an LVGL layer and the light effect.
# No defaults, so a bare `wled_fx:` stub never carries one it would have to
# reject, and so leaving them all out is exactly the old frame gate.
PACING_SCHEMA = {
    cv.Optional(CONF_SKIP_LATE_FRAMES): cv.boolean,
    cv.Optional(CONF_RENDER_LIMIT): cv.Any(
        cv.one_of("never", lower=True),
        cv.All(
            cv.positive_time_period_milliseconds,
            cv.Range(
                min=cv.TimePeriod(milliseconds=1), max=cv.TimePeriod(seconds=10)
            ),
        ),
    ),
    cv.Optional(CONF_RENDER_LIMIT_FRAMES): cv.int_range(min=1, max=100),
}
_PACING_KEYS = (CONF_SKIP_LATE_FRAMES, CONF_RENDER_LIMIT, CONF_RENDER_LIMIT_FRAMES)


def _render_limit_ms(config) -> int:
    """The runaway guard's limit in milliseconds, or 0 when it is off."""
    value = config.get(CONF_RENDER_LIMIT, "never")
    return 0 if value == "never" else int(value.total_milliseconds)


def _validate_pacing(config):
    if CONF_RENDER_LIMIT_FRAMES in config and _render_limit_ms(config) == 0:
        raise cv.Invalid(
            f"'{CONF_RENDER_LIMIT_FRAMES}' only counts frames over "
            f"'{CONF_RENDER_LIMIT}', which is not set, so the runaway guard is "
            f"off. Set '{CONF_RENDER_LIMIT}' (60ms is a starting point) or "
            "remove this.",
            path=[CONF_RENDER_LIMIT_FRAMES],
        )
    return config


async def pacing_to_code(var, config):
    if config.get(CONF_SKIP_LATE_FRAMES, False):
        cg.add(var.set_skip_late_frames(True))
    if (limit := _render_limit_ms(config)) > 0:
        cg.add(
            var.set_render_limit(
                limit,
                config.get(CONF_RENDER_LIMIT_FRAMES, RENDER_LIMIT_FRAMES_DEFAULT),
            )
        )


# --- named controls ----------------------------------------------------------
#
# The eight generic controls are called what WLED calls them for whichever
# effect is running, and an ESPHome entity's name is fixed when the firmware is
# built. Those two facts cannot both be served, so a configuration that pins one
# effect can ask for the other trade instead: `controls: true` builds, at
# compile time, one entity per control that effect actually uses, named what
# WLED names it, and nothing called Custom 1 or Check 1.
#
# It is for one pinned effect and nothing else. A build that switches between
# effects keeps the generic entities and the `controls` text sensor that says
# what they mean, and the errors below say so rather than half working.

CONF_CONTROLS = "controls"
CONF_NAME_PREFIX = "name_prefix"
CONF_RESTORE_VALUE = "restore_value"

# What the colour 1 light is called on a display when the effect does not use a
# colour slot of its own. That entity still has to exist there: on the display
# front end colour 1 carries the master brightness and the on/off for the whole
# panel, which is WLED's own arrangement, so a panel without it cannot be dimmed
# or blanked.
MASTER_COLOR_NAME = "Panel"

# Which platform each kind of control needs in the build. `controls:` is the
# only thing in the component that creates entities out of nowhere, so it is the
# only thing that has to ask for the platforms; AUTO_LOAD below returns exactly
# these and only when a configuration used them.
_CONTROL_PLATFORMS = {
    **{key: f"number.{DOMAIN}" for key in SLIDER_KEYS},
    **{key: f"switch.{DOMAIN}" for key in CHECK_KEYS},
    PALETTE_KEY: f"select.{DOMAIN}",
    **{key: f"light.{DOMAIN}" for key in COLOR_KEYS},
}

# The keys of `controls:` that adjust one entity. Everything here is forwarded
# to the entity's own schema, which is what validates it, so `web_server:` takes
# whatever sorting fields the installed ESPHome supports and says so itself when
# it does not.
_CONTROL_OVERRIDE_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_NAME): cv.string,
        cv.Optional(CONF_ICON): cv.icon,
        cv.Optional(CONF_ENTITY_CATEGORY): cv.entity_category,
        cv.Optional(CONF_RESTORE_VALUE): cv.boolean,
        cv.Optional(CONF_WEB_SERVER): dict,
    }
)


def _control_option(value):
    """One control: `false` leaves it out, `true` takes it as it comes."""
    if isinstance(value, bool):
        return {} if value else False
    return _CONTROL_OVERRIDE_SCHEMA(value)


_CONTROLS_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_NAME_PREFIX): cv.string,
        cv.Optional(CONF_ICON): cv.icon,
        cv.Optional(CONF_ENTITY_CATEGORY): cv.entity_category,
        cv.Optional(CONF_RESTORE_VALUE, default=False): cv.boolean,
        cv.Optional(CONF_WEB_SERVER): dict,
        **{cv.Optional(key): _control_option for key in CONTROL_KEYS},
    }
)


def _controls_option(value):
    """`controls:` is a flag or a mapping; which control keys are legal in the
    mapping depends on the pinned effect, so that part waits for _expand()."""
    if isinstance(value, bool):
        return _CONTROLS_SCHEMA({}) if value else None
    return _CONTROLS_SCHEMA(value)


_NO_EFFECT_LINE = (
    f"'{CONF_CONTROLS}' builds one entity per control of one effect, so the "
    f"entry it is on needs exactly one '{CONF_EFFECT}:'. Name the effect, or "
    f"drop '{CONF_CONTROLS}' and use the generic 'number', 'switch' and "
    "'select' platforms, which work whatever effect is running."
)


def _control_entities(
    controls, effect: str, *, display: bool, use_light_color: bool, base: str | None
):
    """The validated entity configuration for every control the effect uses.

    One entry per entity, keyed by the control it drives, in WLED's own order.
    Everything about what exists and what it is called comes from the effect's
    metadata string, which is read out of the C++ registration tables; nothing
    here holds a table of effect parameters of its own.
    """
    available = controls_by_key(metadata_for(effect))

    if display and "color1" not in available:
        # Colour 1 is the panel's master brightness and its on/off switch, so a
        # display gets one whatever the effect does with the colour slot.
        available["color1"] = Control(
            "color1", "color", MASTER_COLOR_NAME, False, None
        )
    if not display and use_light_color:
        # The light's own colour is segment colour 1 here, so a second entity
        # for it would be two controls fighting over one value.
        available.pop("color1", None)

    named = [key for key in controls if key in CONTROL_KEYS]
    unknown = [key for key in named if key not in available]
    if unknown:
        # A control is addressed by its slot rather than by the name WLED gives
        # it, because two controls of one effect can share a name: Matrix has a
        # slider and a colour slot both called Trail. So the slot names have to
        # be discoverable, and this is where somebody finds them.
        has = ", ".join(
            f"{key} ({control.label})" for key, control in available.items()
        )
        raise cv.Invalid(
            f'"{effect}" does not use {_and_list(unknown)}, so there is no '
            f"entity to configure. What it does use: {has}.",
            path=[CONF_CONTROLS, unknown[0]],
        )

    out = {}
    for key, control in available.items():
        override = controls.get(key, {})
        if override is False:
            continue
        out[key] = _entity_config(key, control, controls, override, base)
    return out


def _and_list(items) -> str:
    items = [f"'{item}'" for item in items]
    if len(items) < 2:
        return items[0] if items else "nothing"
    return f"{', '.join(items[:-1])} and {items[-1]}"


def _entity_name(control, controls, override) -> str:
    name = override.get(CONF_NAME, control.label)
    prefix = controls.get(CONF_NAME_PREFIX)
    return f"{prefix} {name}" if prefix else name


def _shared(controls, override) -> dict:
    """The keys `controls:` passes straight through to the entity's schema."""
    out = {}
    for key in (CONF_ICON, CONF_ENTITY_CATEGORY, CONF_WEB_SERVER):
        if key in override:
            out[key] = override[key]
        elif key in controls:
            out[key] = controls[key]
    return out


def _entity_config(key, control, controls, override, base: str | None):
    raw = {CONF_NAME: _entity_name(control, controls, override), **_shared(controls, override)}
    restore = override.get(CONF_RESTORE_VALUE, controls[CONF_RESTORE_VALUE])

    if control.kind == "color":
        if CONF_RESTORE_VALUE in override:
            raise cv.Invalid(
                f"'{CONF_RESTORE_VALUE}' does not apply to a colour slot. An "
                "ESPHome light restores its own state, so a colour comes back "
                "as it was left whatever this says.",
                path=[CONF_CONTROLS, key, CONF_RESTORE_VALUE],
            )
        if base is not None:
            raw[CONF_ID] = f"{base}_{key}"
            raw[CONF_OUTPUT_ID] = f"{base}_{key}_output"
        return color_light_schema(key, with_parent_id=False)(raw)

    if base is not None:
        raw[CONF_ID] = f"{base}_{key}"

    if control.kind == "slider":
        # A slider, because that is what it is in WLED, and 0 to 255 in a box is
        # not something anybody wants to type.
        raw.setdefault(CONF_MODE, "SLIDER")
        raw[CONF_RESTORE_VALUE] = restore
        return _NAMED_NUMBER_SCHEMA(raw)

    if control.kind == "check":
        # The engine owns this checkmark unless the configuration asked for it
        # to be remembered, and then the remembered value has to be the one
        # that wins at boot. Which of the two restore modes depends on what the
        # effect's own metadata says the checkmark starts at.
        mode = "DISABLED"
        if restore:
            mode = "RESTORE_DEFAULT_ON" if control.default else "RESTORE_DEFAULT_OFF"
        return switch_component.switch_schema(WledFxSwitch, default_restore_mode=mode).extend(
            cv.COMPONENT_SCHEMA
        )(raw)

    raw[CONF_RESTORE_VALUE] = restore
    return _NAMED_SELECT_SCHEMA(raw)


_NAMED_NUMBER_SCHEMA = (
    number_component.number_schema(WledFxNumber)
    .extend(cv.COMPONENT_SCHEMA)
    .extend({cv.Optional(CONF_RESTORE_VALUE, default=False): cv.boolean})
)
_NAMED_SELECT_SCHEMA = (
    select_component.select_schema(WledFxSelect)
    .extend(cv.COMPONENT_SCHEMA)
    .extend({cv.Optional(CONF_RESTORE_VALUE, default=False): cv.boolean})
)


def _expand_controls(config, *, display: bool, use_light_color: bool):
    """Turns `controls:` into the entity configurations it stands for."""
    controls = config.get(CONF_CONTROLS)
    if controls is None:
        return config
    effect = config.get(CONF_EFFECT)
    if effect is None:
        raise cv.Invalid(_NO_EFFECT_LINE, path=[CONF_CONTROLS])
    declared = config.get(CONF_ID)
    # Entity ids are only C++ variable names, and what Home Assistant shows is
    # built from the entity's name, so an entry with no id of its own can let
    # ESPHome generate them. An entry that has one gets readable ones.
    base = declared.id if declared is not None and declared.id else None
    config[CONF_CONTROLS] = _control_entities(
        controls,
        effect,
        display=display,
        use_light_color=use_light_color,
        base=base,
    )
    return config


def _controls_platforms(entities) -> set[str]:
    """The entity platforms these controls need compiled into the build."""
    return {_CONTROL_PLATFORMS[key] for key in entities}


def autoload_stub(schema, platform: str):
    """Lets one of the four platform packages recognise an auto-load stub.

    `controls:` asks ESPHome for the platforms its entities need, and ESPHome
    loads a platform by adding an entry to that domain carrying nothing but
    `platform: wled_fx`. The entry creates no entity: it is there so this
    package's sources reach the build. An entry somebody wrote always has a
    `type:`, so an empty one can only be the stub, and it is only accepted when
    AUTO_LOAD says it asked for that platform.
    """

    def validate(config):
        if not config and f"{platform}.{DOMAIN}" in CORE.data.get(_AUTOLOADED_KEY, ()):
            return config
        return schema(config)

    return validate


def is_autoload_stub(config) -> bool:
    """True for the entry AUTO_LOAD added to pull a platform's sources in.

    The schema sees it with `platform:` taken off, so it is empty there and it
    is not here. Every real entry of all four platforms names a `type:`.
    """
    return CONF_TYPE not in config


async def controls_to_code(parent, entities):
    """Builds the named entities and points every one of them at the engine.

    They are the same classes the generic platforms build, so the runtime is
    the one that already exists: each entity publishes what the engine holds at
    setup and subscribes to the controller's state change callback. Nothing here
    adds anything to a frame.
    """
    for key, conf in entities.items():
        if key in SLIDER_KEYS:
            var = cg.new_Pvariable(conf[CONF_ID], NUMBER_TYPES[key])
            await number_component.register_number(
                var, conf, min_value=0, max_value=SLIDER_MAXIMUM[key], step=1
            )
            await cg.register_component(var, conf)
            await cg.register_parented(var, parent)
            if conf[CONF_RESTORE_VALUE]:
                cg.add(var.set_restore_value(True))
        elif key in CHECK_KEYS:
            var = cg.new_Pvariable(conf[CONF_ID], SWITCH_TYPES[key])
            await switch_component.register_switch(var, conf)
            await cg.register_component(var, conf)
            await cg.register_parented(var, parent)
        elif key == PALETTE_KEY:
            var = cg.new_Pvariable(conf[CONF_ID], SELECT_TYPES[CONF_PALETTE])
            await select_component.register_select(var, conf, options=[])
            await cg.register_component(var, conf)
            await cg.register_parented(var, parent)
            if conf[CONF_RESTORE_VALUE]:
                cg.add(var.set_restore_value(True))
        else:
            await color_light_to_code(conf, key, parent)


# --- audio -----------------------------------------------------------------
#
# The analysis source is process wide: the engine has one canvas and one
# segment, so one microphone is enough, and both front ends read it through
# Segment::audio() with no wiring of their own. That is why `audio:` sits on a
# wled_fx entry rather than on each front end, and why an entry that carries
# nothing but `audio:` is a perfectly good way to give the light effect a
# microphone.

# Matches the AgcPreset and FftScaling enums in wf_audio_core.h.
AGC_MODES = {"off": 0, "normal": 1, "vivid": 2, "lazy": 3}
FFT_SCALING_MODES = {"none": 0, "log": 1, "linear": 2, "sqrt": 3}

AUDIO_SCHEMA = cv.All(
    _needs_esphome(MIN_ESPHOME_AUDIO, "The audio source"),
    cv.Schema(
        {
            cv.GenerateID(CONF_AUDIO_ID): cv.declare_id(WledFxAudioSource),
            cv.Required(CONF_MICROPHONE): microphone.microphone_source_schema(
                min_bits_per_sample=16,
                max_bits_per_sample=16,
                min_channels=1,
                max_channels=1,
            ),
            cv.Optional(CONF_PASSIVE, default=False): cv.boolean,
            cv.Optional(CONF_GAIN, default=60): cv.int_range(min=0, max=255),
            cv.Optional(CONF_SQUELCH, default=10): cv.int_range(min=0, max=255),
            cv.Optional(CONF_INPUT_LEVEL, default=128): cv.int_range(min=0, max=255),
            cv.Optional(CONF_AGC, default="normal"): cv.enum(AGC_MODES, lower=True),
            cv.Optional(CONF_SCALING, default="sqrt"): cv.enum(
                FFT_SCALING_MODES, lower=True
            ),
            cv.Optional(CONF_LIMITER, default=True): cv.boolean,
            cv.Optional(CONF_ATTACK, default="80ms"): cv.All(
                cv.positive_time_period_milliseconds,
                cv.Range(max=cv.TimePeriod(milliseconds=10000)),
            ),
            cv.Optional(CONF_DECAY, default="1400ms"): cv.All(
                cv.positive_time_period_milliseconds,
                cv.Range(max=cv.TimePeriod(milliseconds=10000)),
            ),
            cv.Optional(CONF_MIC_FILTER, default=False): cv.boolean,
            cv.Optional(CONF_BANDPASS, default=False): cv.boolean,
            cv.Optional(CONF_TASK_IN_PSRAM, default=False): cv.boolean,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    # The microphone component, and therefore this block, is ESP32 only.
    cv.only_on([PLATFORM_ESP32]),
)


# --- the LVGL layer ----------------------------------------------------------
#
# A `wled_fx` entry with an `lvgl:` block instead of a `display_id` draws into
# an LVGL canvas, under or over the widgets around it, while LVGL keeps the
# panel. WledFxLvgl in wled_fx_lvgl.h says how.
#
# The LVGL types are imported where they are used, not at the top of this
# file: importing the lvgl package registers its actions and schemas, which a
# configuration without LVGL has no business paying for.

# 30 fps: the rate Game Day's own celebration player runs an LVGL canvas at,
# and what a full 128x64 LVGL flush through hub75 leaves room for.
DEFAULT_LAYER_FRAME_INTERVAL = cv.positive_time_period_milliseconds("33ms")


def _lvgl_canvas_id(value):
    from esphome.components.lvgl.widgets.canvas import lv_canvas_t

    return cv.use_id(lv_canvas_t)(value)


def _lvgl_page_id(value):
    from esphome.components.lvgl.types import lv_page_t

    return cv.use_id(lv_page_t)(value)


def _byte_from_percentage(value):
    return int(round(cv.percentage(value) * 255))


def _validate_layer(config):
    has_canvas = CONF_CANVAS_ID in config
    has_page = CONF_PAGE_ID in config
    if has_canvas == has_page:
        raise cv.Invalid(
            f"The '{CONF_LVGL}' block needs exactly one of '{CONF_CANVAS_ID}' "
            f"(an lvgl canvas widget to draw into) or '{CONF_PAGE_ID}' (a page "
            "to create one on, with x, y, width and height)."
        )
    if has_canvas:
        for key in (CONF_X, CONF_Y, CONF_WIDTH, CONF_HEIGHT):
            if key in config:
                raise cv.Invalid(
                    f"'{key}' places a canvas this layer creates. With "
                    f"'{CONF_CANVAS_ID}' the widget's own x, y, width and "
                    "height are used; set them on the canvas widget.",
                    path=[key],
                )
    else:
        for key in (CONF_WIDTH, CONF_HEIGHT):
            if key not in config:
                raise cv.Invalid(
                    f"A layer created on a page needs '{key}'.", path=[key]
                )
    if config[CONF_OPACITY] == 0:
        raise cv.Invalid(
            "An opacity of 0% draws nothing while still rendering every frame. "
            "Stop the layer instead (wled_fx.stop), which costs nothing.",
            path=[CONF_OPACITY],
        )
    return config


LVGL_LAYER_SCHEMA = cv.All(
    _needs_esphome(MIN_ESPHOME_LVGL, "The LVGL layer"),
    cv.Schema(
        {
            cv.Optional(CONF_CANVAS_ID): _lvgl_canvas_id,
            cv.Optional(CONF_PAGE_ID): _lvgl_page_id,
            cv.Optional(CONF_X): cv.int_,
            cv.Optional(CONF_Y): cv.int_,
            cv.Optional(CONF_WIDTH): cv.positive_not_null_int,
            cv.Optional(CONF_HEIGHT): cv.positive_not_null_int,
            cv.Optional(CONF_BLEND, default="under"): cv.enum(LAYER_BLENDS, lower=True),
            cv.Optional(CONF_OPACITY, default="100%"): _byte_from_percentage,
            cv.Optional(CONF_MAX_BRIGHTNESS, default="100%"): _byte_from_percentage,
        }
    ),
    _validate_layer,
)


def _rgb_color(value):
    """One colour as 0xRRGGBB: an integer, or a string "#RRGGBB" or "RRGGBB"."""
    if isinstance(value, int) and not isinstance(value, bool):
        if 0 <= value <= 0xFFFFFF:
            return value
        raise cv.Invalid(f"{value:#x} is not a colour: give 0x000000 to 0xFFFFFF.")
    text = cv.string_strict(value).strip()
    digits = text[1:] if text.startswith("#") else text
    if digits[:2].lower() == "0x":
        digits = digits[2:]
    if len(digits) != 6 or any(c not in "0123456789abcdefABCDEF" for c in digits):
        raise cv.Invalid(
            f'"{text}" is not a colour. Give six hex digits, for example "#0A2342".'
        )
    return int(digits, 16)


_COLOR_LIST = cv.All(
    cv.ensure_list(_rgb_color),
    cv.Length(
        min=2,
        max=CUSTOM_PALETTE_MAX_COLORS,
        msg=f"A gradient takes 2 to {CUSTOM_PALETTE_MAX_COLORS} colours.",
    ),
)

# Up to four, listed as "Team" to "Team 4" in this order.
CUSTOM_PALETTES_SCHEMA = cv.All(
    cv.ensure_list(cv.Schema({cv.Required(CONF_COLORS): _COLOR_LIST})),
    cv.Length(
        max=len(CUSTOM_PALETTE_NAMES),
        msg=f"There are {len(CUSTOM_PALETTE_NAMES)} custom palettes at most.",
    ),
)


def _is_front_end(entry) -> bool:
    """True for an entry that becomes a component: a display or an LVGL layer."""
    return CONF_DISPLAY_ID in entry or CONF_LVGL in entry


_ENTRY_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(WledFxDisplay),
        cv.Optional(CONF_DISPLAY_ID): cv.use_id(display.Display),
        cv.Optional(CONF_LVGL): LVGL_LAYER_SCHEMA,
        cv.Optional(CONF_EFFECTS): cv.ensure_list(_known_effect),
        cv.Optional(CONF_WIDTH): cv.positive_not_null_int,
        cv.Optional(CONF_HEIGHT): cv.positive_not_null_int,
        # No defaults on these two: _validate_entry() has to be able to tell
        # "not given" from "given", because an entry with no display_id never
        # becomes a component and would drop them silently. The defaults are
        # applied in to_code() instead.
        #
        # gamma_correct is an exponent, and 0.0 makes pow(i / 255, 0) == 1 for
        # every input, so the whole panel goes to full white and stays there.
        # The default, applied in to_code(), is WLED's 2.2.
        cv.Optional(CONF_GAMMA_CORRECT): cv.float_range(min=0.1, max=10.0),
        # A display is a 2D output, so this is the opt-in that puts the 1D-only
        # effects back on the list. No default, for the same reason as the two
        # above: an entry with no display never becomes a component.
        cv.Optional(CONF_INCLUDE_1D_EFFECTS): cv.boolean,
        cv.Optional(CONF_AUDIO): AUDIO_SCHEMA,
        cv.Optional(CONF_UPDATE_INTERVAL): _FRAME_INTERVAL,
        cv.Optional(CONF_CONTROLS): _controls_option,
        # Build-wide, so it is allowed on an entry with no display and every
        # entry has to agree. _final_validate() checks that and emits the flag.
        cv.Optional(CONF_OPTIMIZE, default="speed"): cv.one_of(
            *OPTIMIZE_MODES, lower=True
        ),
        # Also build-wide: the policy is a process-wide static read at
        # allocation time, so there is one of it however many front ends there
        # are, and _final_validate() checks that they agree.
        cv.Optional(CONF_CANVAS_MEMORY, default="auto"): cv.enum(
            MEMORY_POLICIES, lower=True
        ),
        # Build-wide as well: one set of custom palettes, shared by every
        # output, as on WLED. Allowed on a bare entry beside a light effect.
        cv.Optional(CONF_CUSTOM_PALETTES): CUSTOM_PALETTES_SCHEMA,
        # Build-wide for the same reason: one clock for every output. No effect
        # that shows the time is offered without it.
        cv.Optional(CONF_TIME_ID): cv.use_id(time_component.RealTimeClock),
        # A time period pins it, `never` leaves ESPHome's own value alone, and
        # `auto`, which is what leaving it out means, derives it from
        # update_interval.
        #
        # No `default=`, deliberately. A key with a default is present in every
        # validated entry, including the bare `wled_fx:` stub a light-only
        # configuration writes, and _validate_entry() rejects display-only keys
        # on a stub. With a default here, that rejection fires on a key the user
        # never wrote and takes `optimize:` down with it, because the message
        # names whichever display-only key it reached first.
        cv.Optional(CONF_LOOP_INTERVAL): cv.Any(
            cv.one_of("auto", "never", lower=True),
            cv.positive_time_period_milliseconds,
        ),
        # No default, for the same reason as loop_interval, and because the
        # default depends on the rest of the configuration: see
        # _output_format_for().
        cv.Optional(CONF_OUTPUT_FORMAT): cv.enum(OUTPUT_FORMATS, lower=True),
        # No default: it depends on the output format, which is only known in
        # _final_validate(). See _dither_for().
        cv.Optional(CONF_DITHER): cv.boolean,
        # A cap on the frame's drive as a share of full white, which a frame
        # over it is scaled down to the way WLED's automatic brightness limiter
        # does. No default, for the same reason as loop_interval; leaving it out
        # is no cap.
        cv.Optional(CONF_MAX_POWER): cv.percentage,
        # No default, for the same reason as loop_interval; to_code() treats
        # leaving it out as true, which is how the component always behaved.
        cv.Optional(CONF_AUTOSTART): cv.boolean,
        # Render a smaller canvas and enlarge it on the way out, and reflect
        # one half of the output into the other. No defaults, for the same
        # reason as loop_interval; to_code() treats leaving them out as 1 and
        # none, which is the output's own size.
        cv.Optional(CONF_RENDER_SCALE): cv.one_of(*RENDER_SCALES, int=True),
        cv.Optional(CONF_MIRROR): cv.one_of(*MIRRORS, lower=True),
        cv.Optional(CONF_ON_START): automation.validate_automation(
            {cv.GenerateID(automation.CONF_TRIGGER_ID): cv.declare_id(StartTrigger)}
        ),
        cv.Optional(CONF_ON_STOP): automation.validate_automation(
            {cv.GenerateID(automation.CONF_TRIGGER_ID): cv.declare_id(StopTrigger)}
        ),
        **PACING_SCHEMA,
        **CONTROL_SCHEMA,
    }
).extend(cv.COMPONENT_SCHEMA)


def _reject_esp8266(config):
    """ESP8266 is not a supported target, so say so rather than half support it.

    Nothing here has been built or run on one. WLED's own ESP8266 build gives an
    effect a scratch budget of 384 bytes against the 4096 an ESP32-S3 gets, the
    engine keeps a full RGB canvas of its own on top of whatever the output
    needs, and 236 effect bodies is a lot of flash for a 1 MB part. A branch
    nobody can test is worse than an honest refusal.
    """
    if CORE.is_esp8266:
        raise cv.Invalid(
            "wled_fx does not support the ESP8266. The engine has only ever been "
            "built and measured on ESP32 family boards and on the host platform, "
            "and an ESP8266 has neither the RAM the effect scratch budget assumes "
            "nor the flash for the effect list."
        )
    return config


def _validate_entry(config):
    _reject_esp8266(config)
    _validate_pacing(config)
    if CONF_LVGL in config:
        if CONF_DISPLAY_ID in config:
            raise cv.Invalid(
                f"An entry draws either to a display ('{CONF_DISPLAY_ID}') or "
                f"into an LVGL canvas ('{CONF_LVGL}'), not both. The layer's "
                "frames reach the display through LVGL.",
                path=[CONF_LVGL],
            )
        for key, why in (
            (CONF_WIDTH, f"the size goes in the '{CONF_LVGL}' block, or comes from the canvas widget"),
            (CONF_HEIGHT, f"the size goes in the '{CONF_LVGL}' block, or comes from the canvas widget"),
            (CONF_OUTPUT_FORMAT, "an LVGL canvas buffer is always RGB565"),
        ):
            if key in config:
                raise cv.Invalid(
                    f"'{key}' does not apply to an LVGL layer: {why}.", path=[key]
                )
        # The id names the layer class, so a lambda's id() gets a WledFxLvgl
        # and the actions and entities, which take its base classes, still
        # accept it.
        config[CONF_ID].type = WledFxLvgl
        _check_effect_fits(config, True, config.get(CONF_INCLUDE_1D_EFFECTS, False))
        return _expand_controls(config, display=True, use_light_color=False)
    if CONF_DISPLAY_ID in config:
        # A display is always a 2D output: that is what makes it a display.
        _check_effect_fits(config, True, config.get(CONF_INCLUDE_1D_EFFECTS, False))
        # Colour 1 on a display is also the master brightness and the panel's
        # on/off, and the display front end owns its colours outright.
        return _expand_controls(config, display=True, use_light_color=False)
    # An entry with no display never becomes a component, so anything that would
    # be applied to one would be silently dropped. Say so instead.
    for key in (
        CONF_WIDTH,
        CONF_HEIGHT,
        CONF_GAMMA_CORRECT,
        CONF_INCLUDE_1D_EFFECTS,
        CONF_UPDATE_INTERVAL,
        CONF_CONTROLS,
        CONF_LOOP_INTERVAL,
        CONF_OUTPUT_FORMAT,
        CONF_DITHER,
        CONF_MAX_POWER,
        CONF_AUTOSTART,
        CONF_RENDER_SCALE,
        CONF_MIRROR,
        CONF_ON_START,
        CONF_ON_STOP,
        *_PACING_KEYS,
        # Not CONF_OPTIMIZE, CONF_CANVAS_MEMORY, CONF_CUSTOM_PALETTES or
        # CONF_TIME_ID: each is one setting for the whole build, and a bare
        # `wled_fx:` entry beside a light effect is exactly where somebody would
        # put them.
        *_CONTROL_KEYS,
    ):
        if key in config:
            raise cv.Invalid(
                f"'{key}' only applies to a wled_fx entry that drives a display. "
                "The light front end takes the same keys under the 'wled_fx' "
                "effect in the light's 'effects:' list.",
                path=[key],
            )
    return config


CONFIG_SCHEMA = cv.ensure_list(cv.All(_ENTRY_SCHEMA, _validate_entry))


# Where _final_validate() leaves what it worked out for to_code().
_LAYOUT_DATA_KEY = "wled_fx_layouts"
_ALLOW_LIST_KEY = "wled_fx_allow_list"
_SELECTION_DONE_KEY = "wled_fx_selection_emitted"
_OPTIMIZE_KEY = "wled_fx_optimize"
_MEMORY_KEY = "wled_fx_canvas_memory"
_HAS_CLOCK_KEY = "wled_fx_has_clock"
# The actions that name an effect, for _effects_named_in_actions().
_EFFECT_ACTIONS = ("wled_fx.set_effect", "wled_fx.play_once")
# Entry id -> "rgb888" or "rgb565", decided in _final_validate() where the
# display's platform and the rest of the configuration are in view.
_OUTPUT_FORMAT_KEY = "wled_fx_output_format"
# Entry id -> the addressable_light display's pixel_mapper (None for none), for
# a display front end that writes its frame straight into that display's light.
_LIGHT_DISPLAY_KEY = "wled_fx_light_display"
# Which entity platforms a light effect's `controls:` needs. The light effect
# is validated before AUTO_LOAD runs, and AUTO_LOAD is only handed the
# `wled_fx:` config, so the light side leaves the answer here.
_LIGHT_PLATFORMS_KEY = "wled_fx_light_control_platforms"
# What AUTO_LOAD asked for, so autoload_stub() can tell a stub from an entry
# somebody wrote and left unfinished.
_AUTOLOADED_KEY = "wled_fx_autoloaded_platforms"


def AUTO_LOAD(config):
    """The entity platforms `controls:` needs, and only when it needs them.

    ESPHome copies a component's sources only for the components a
    configuration actually loads, and only defines USE_NUMBER and its
    neighbours once an entity of that kind exists. So a build with no
    `controls:` pays nothing for this, and a build with it gets exactly the
    platforms its pinned effect turned out to need. ESPHome loads a platform by
    adding an entry carrying nothing but `platform:`, which each of the four
    platform packages recognises and skips.

    Dynamic AUTO_LOAD runs after every component's schema validation, which is
    why the light effect can leave its answer in CORE.data first.
    """
    needed: set[str] = set(CORE.data.get(_LIGHT_PLATFORMS_KEY, set()))
    for item in config or []:
        for entry in item if isinstance(item, list) else [item]:
            if entities := entry.get(CONF_CONTROLS):
                needed |= _controls_platforms(entities)
    CORE.data[_AUTOLOADED_KEY] = needed
    return sorted(needed)


def _all_entries(full_config):
    """Every wled_fx entry in the configuration, whichever way it arrives.

    MULTI_CONF makes ESPHome split `wled_fx:` and hand each entry to to_code()
    and to final validation on its own, and because CONFIG_SCHEMA is an
    ensure_list each of those arrives wrapped in a list of one. Anything that
    has to see all of them, which is everything about the allow-list and the
    layouts, has to come back here for them rather than trust what it was
    passed.
    """
    entries = []
    for item in full_config.get(DOMAIN, []) or []:
        if isinstance(item, list):
            entries.extend(item)
        elif isinstance(item, dict):
            entries.append(item)
    return entries


def _configured_light_effects(full_config):
    """Every wled_fx entry in a light's 'effects:' list, wherever it is."""
    for light_config in full_config.get("light", []) or []:
        for effect in light_config.get(CONF_EFFECTS, []) or []:
            if isinstance(effect, dict) and DOMAIN in effect:
                yield effect[DOMAIN]


def _configured_layouts(entries, full_config):
    """(two_dimensional, include_1d) for every front end in the configuration."""
    layouts = [
        (True, entry.get(CONF_INCLUDE_1D_EFFECTS, False))
        for entry in entries
        if _is_front_end(entry)
    ]
    layouts.extend(
        (_light_effect_is_2d(effect), effect.get(CONF_INCLUDE_1D_EFFECTS, False))
        for effect in _configured_light_effects(full_config)
    )
    return layouts


def _validate_allow_list(entries, offered: set[str] | None, layouts):
    """An 'effects:' name no configured output could ever show is an error.

    Compiling it in would cost flash for something nothing can select. The
    message has to say which way out applies, and that depends on what the
    configuration actually has.
    """
    if offered is None:
        return
    folded = {name.casefold() for name in offered}
    only_2d_outputs = layouts and all(two_d for two_d, _ in layouts)
    for entry in entries:
        for index, name in enumerate(entry.get(CONF_EFFECTS, [])):
            if name.casefold() in folded:
                continue
            if only_2d_outputs:
                reason = (
                    f'"{name}" is a 1D effect and every output in this '
                    f"configuration is a matrix, so nothing could select it. "
                    f"{_OPT_IN_LINE}"
                )
            else:
                reason = (
                    f'"{name}" only runs on a matrix and no output in this '
                    "configuration is one, so nothing could select it. "
                    f"{_GIVE_GEOMETRY_LINE}"
                )
            raise cv.Invalid(reason, path=[CONF_EFFECTS, index])


def _front_end_configs(entries, full_config):
    """Every configuration in the file that owns a canvas and an engine."""
    out = [entry for entry in entries if _is_front_end(entry)]
    out.extend(_configured_light_effects(full_config))
    return out


def _effects_named_in_actions(node):
    """Every literal effect name an action carries, wherever the action is.

    Actions sit in any component's automations, so this walks the whole
    configuration. A lambda's name is only known on the device.
    """
    if isinstance(node, dict):
        for key, value in node.items():
            if key in _EFFECT_ACTIONS and isinstance(value, dict):
                name = value.get(CONF_EFFECT)
                if isinstance(name, str):
                    yield name
            yield from _effects_named_in_actions(value)
    elif isinstance(node, (list, tuple)):
        for value in node:
            yield from _effects_named_in_actions(value)


def _check_clock(entries, full_config) -> bool:
    """Whether the build has a clock, refusing an effect that needs a missing one.

    Without one those effects are not linked, so naming one would quietly leave
    the device on another effect.
    """
    clocks = sum(1 for entry in entries if CONF_TIME_ID in entry)
    if clocks > 1:
        raise cv.Invalid(
            f"Only one wled_fx entry can carry '{CONF_TIME_ID}'. There is one "
            "clock for the whole build, shared by every output."
        )
    if clocks:
        return True
    needs_clock = {name.casefold() for name in clock_effects()}
    named = [name for entry in entries for name in entry.get(CONF_EFFECTS, [])]
    named.extend(
        config[CONF_EFFECT]
        for config in _front_end_configs(entries, full_config)
        if CONF_EFFECT in config
    )
    named.extend(_effects_named_in_actions(full_config))
    for name in named:
        if name.casefold() in needs_clock:
            raise cv.Invalid(
                f'"{name}" shows the time of day and this configuration gives '
                f"wled_fx no clock. Add '{CONF_TIME_ID}:' to a wled_fx entry, with "
                "the id of one of ESPHome's 'time:' platforms."
            )
    return False


# The two ways out, written once so every message about the choice says the
# same thing.
_GENERIC_CONTROLS_LINE = (
    "the generic 'number', 'switch' and 'select' platforms with the 'controls' "
    "text sensor, which names them for whichever effect is running"
)


def _check_named_controls(full_config, entries, allow_list):
    """Everything about `controls:` that needs the whole configuration in view.

    Returns the allow-list to build with, which for a pinned single effect is
    that one effect: nothing else could ever be selected, so nothing else is
    worth the flash.
    """
    front_ends = _front_end_configs(entries, full_config)
    pinned = [config for config in front_ends if config.get(CONF_CONTROLS)]
    if not pinned:
        return allow_list

    # A generic entity for a controller that already has named ones is two
    # entities for one control, one of them called Custom 1.
    targets = {
        config[CONF_ID].id: config[CONF_EFFECT]
        for config in pinned
        if config.get(CONF_ID) is not None and config[CONF_ID].id
    }
    for domain in ("number", "switch", "select", "light"):
        for item in full_config.get(domain, []) or []:
            if not isinstance(item, dict) or item.get(CONF_PLATFORM) != DOMAIN:
                continue
            target = item.get(CONF_WLED_FX_ID)
            if target is None or target.id not in targets:
                continue
            raise cv.Invalid(
                f"'{CONF_CONTROLS}' on the wled_fx entry '{target.id}' already "
                f"builds a named entity for every control "
                f'"{targets[target.id]}" uses, and this \'{domain}\' entry adds '
                "a generic one for the same controller. Pick one: named "
                "controls for a single pinned effect, or "
                f"{_GENERIC_CONTROLS_LINE}. Remove this '{domain}' entry, or "
                f"remove '{CONF_CONTROLS}'.",
            )

    names = sorted({config[CONF_EFFECT] for config in pinned})
    if allow_list:
        if {name.casefold() for name in allow_list} != {
            name.casefold() for name in names
        }:
            raise cv.Invalid(
                f"'{CONF_CONTROLS}' names the entities after "
                f"{_and_list(names)}, and this '{CONF_EFFECTS}' allow-list "
                f"names {_and_list(sorted(allow_list))}. The named entities "
                "would be the wrong ones for anything else that got selected. "
                f"Either cut the allow-list down to {_and_list(names)}, which "
                "is what leaving it out does on its own, or drop "
                f"'{CONF_CONTROLS}' and use {_GENERIC_CONTROLS_LINE}.",
            )
    elif len(pinned) == len(front_ends):
        # Every output in the build is pinned, so nothing can ever select
        # anything else and the other 235 effects are flash spent on nothing.
        allow_list = names
    return allow_list


def _display_draws(display_config) -> bool:
    """Whether the display's own configuration draws something in update()."""
    return bool(
        display_config.get(CONF_LAMBDA)
        or display_config.get(CONF_PAGES)
        or display_config.get(display.CONF_SHOW_TEST_CARD)
    )


def _final_validate(config):
    """A display handed to wled_fx must not also be driven by its own poller."""
    full_config = fv.full_config.get()

    # Every entry, not only the one this call was handed: the allow-list is
    # merged across all of them and the layouts are the union of all of them.
    entries = _all_entries(full_config)

    # One canvas, one segment, one analysis source. This cannot live in
    # CONFIG_SCHEMA, because MULTI_CONF hands that one entry at a time and it
    # would never see the second block.
    if sum(1 for entry in entries if CONF_AUDIO in entry) > 1:
        raise cv.Invalid(
            "Only one wled_fx entry can carry an 'audio' block. "
            "Every effect reads the same analysis source."
        )

    has_clock = _check_clock(entries, full_config)
    CORE.data[_HAS_CLOCK_KEY] = has_clock

    layouts = _configured_layouts(entries, full_config)
    if layouts:
        offered: set[str] | None = set()
        for two_dimensional, include_1d in layouts:
            offered |= available_effects(two_dimensional, include_1d)
        if not has_clock:
            offered -= clock_effects()
    else:
        # No front end at all, which is what examples/host.yaml is: a build that
        # only proves the engine compiles. Nothing can be ruled out, so nothing
        # is, and every effect stays available.
        offered = None
    _validate_allow_list(entries, offered, layouts)
    CORE.data[_LAYOUT_DATA_KEY] = offered
    allow_list: list[str] = []
    for entry in entries:
        allow_list.extend(entry.get(CONF_EFFECTS, []))
    CORE.data[_ALLOW_LIST_KEY] = _check_named_controls(
        full_config, entries, allow_list
    )

    # One compiler flag and one allocation policy for the whole build, so two
    # entries cannot ask for different things. Saying so is better than quietly
    # taking whichever one codegen happened to reach last.
    modes = {str(entry.get(CONF_OPTIMIZE, "speed")) for entry in entries}
    if len(modes) > 1:
        raise cv.Invalid(
            f"Every wled_fx entry has to agree on '{CONF_OPTIMIZE}': this "
            f"configuration asks for {' and '.join(sorted(modes))}. It sets the "
            "optimisation level the component's own sources are compiled at, "
            "which is one setting for the whole firmware."
        )
    CORE.data[_OPTIMIZE_KEY] = modes.pop() if modes else "speed"

    # cv.enum validates to the spelling from the YAML, carrying the C++ symbol
    # alongside it, so this compares words and codegen emits the symbol.
    policies = {str(entry.get(CONF_CANVAS_MEMORY, "auto")) for entry in entries}
    if len(policies) > 1:
        raise cv.Invalid(
            f"Every wled_fx entry has to agree on '{CONF_CANVAS_MEMORY}': this "
            f"configuration asks for {' and '.join(sorted(policies))}. There is "
            "one allocation policy in the component, whatever the number of "
            "front ends."
        )
    for entry in entries:
        if CONF_CANVAS_MEMORY in entry:
            CORE.data[_MEMORY_KEY] = entry[CONF_CANVAS_MEMORY]
            break

    if sum(1 for entry in entries if CONF_CUSTOM_PALETTES in entry) > 1:
        raise cv.Invalid(
            f"Only one wled_fx entry can carry '{CONF_CUSTOM_PALETTES}'. There "
            "is one set of four for the whole build, shared by every output."
        )

    for index, entry in enumerate(config):
        if (audio_config := entry.get(CONF_AUDIO)) is not None:
            # Checks the microphone really offers the channel that was asked for.
            microphone.final_validate_microphone_source_schema("wled_fx")(
                audio_config[CONF_MICROPHONE]
            )
        if CONF_LVGL in entry:
            _final_validate_layer(index, entry, full_config)
            continue
        if CONF_DISPLAY_ID not in entry:
            continue
        path = full_config.get_path_for_id(entry[CONF_DISPLAY_ID])[:-1]
        display_config = full_config.get_config_for_path(path)
        interval = display_config.get(CONF_UPDATE_INTERVAL)
        interval_ms = (
            interval
            if isinstance(interval, int)
            else (interval.total_milliseconds if interval is not None else None)
        )
        if interval_ms != UPDATE_INTERVAL_NEVER:
            raise cv.Invalid(
                "A display driven by wled_fx must have 'update_interval: never'. "
                "wled_fx owns the frame clock and calls the display itself.",
                path=[index, CONF_DISPLAY_ID],
            )
        if display_config.get(CONF_AUTO_CLEAR_ENABLED):
            raise cv.Invalid(
                "A display driven by wled_fx must have 'auto_clear_enabled: false'. "
                "The engine paints every pixel every frame.",
                path=[index, CONF_DISPLAY_ID],
            )
        _warn_on_double_gamma(entry, display_config)
        output_format = _output_format_for(index, entry, display_config, full_config)
        CORE.data.setdefault(_OUTPUT_FORMAT_KEY, {})[str(entry[CONF_ID])] = (
            output_format
        )
        _dither_for(index, entry, output_format)
        if (
            display_config.get(CONF_PLATFORM) == "addressable_light"
            and output_format == "rgb888"
            and not _display_draws(display_config)
        ):
            # Going through the display costs a copy into its buffer and a
            # second one from there into the light every frame, so the frame
            # is written into the light directly, through the same rotation
            # and pixel_mapper. See WledFxDisplay::set_light_display(). A
            # display that draws something of its own over the effect does it
            # in update(), which that path never calls, so it keeps the other.
            CORE.data.setdefault(_LIGHT_DISPLAY_KEY, {})[str(entry[CONF_ID])] = (
                display_config.get(CONF_PIXEL_MAPPER)
            )
    return config


def _final_validate_layer(index, entry, full_config):
    """What an LVGL layer needs from the rest of the configuration."""
    if "lvgl" not in full_config:
        raise cv.Invalid(
            f"'{CONF_LVGL}' draws into an LVGL canvas, and this configuration "
            "has no 'lvgl:' block.",
            path=[index, CONF_LVGL],
        )
    # LVGL compiles only the widgets a configuration names. A layer on a page
    # creates its canvas in C++, so nothing in the lvgl: block asks for the
    # canvas widget (or the image widget it is built on): ask for both here,
    # before LVGL's code generation turns the list into LV_USE_ defines.
    from esphome.components.lvgl.defines import add_lv_use

    add_lv_use("canvas", "image")
    layer = entry[CONF_LVGL]
    if (canvas_id := layer.get(CONF_CANVAS_ID)) is not None:
        path = full_config.get_path_for_id(canvas_id)[:-1]
        canvas_config = full_config.get_config_for_path(path)
        if canvas_config.get("transparent"):
            raise cv.Invalid(
                f"The canvas '{canvas_id}' is 'transparent: true', which makes "
                "its buffer ARGB8888. The layer writes RGB565 frames: remove "
                f"'transparent', and use '{CONF_OPACITY}' to let what is under "
                "the canvas show through.",
                path=[index, CONF_LVGL, CONF_CANVAS_ID],
            )
    # The same double curve as a display front end, against the display LVGL
    # draws to.
    for lvgl_config in full_config.get("lvgl", []) or []:
        for display_id in lvgl_config.get("displays", []) or []:
            try:
                path = full_config.get_path_for_id(display_id)[:-1]
            except Exception:  # noqa: BLE001  a display id LVGL validated itself
                continue
            _warn_on_double_gamma(entry, full_config.get_config_for_path(path))


def _output_format_for(index, entry, display_config, full_config) -> str:
    """The pixel format push_frame_() hands this display.

    Packed 24 bit RGB everywhere, with one exception: ESPHome's hub75 driver in
    a build that also has LVGL. Its draw_pixels_at() is compiled for LVGL's
    colour depth, which ESPHome pins at 16 bits, and a 24 bit frame is refused
    with "Unsupported LV_COLOR_DEPTH: 16" on every frame
    (esphome/components/hub75/hub75.cpp). RGB565 is the one format that driver
    takes in such a build, so it is the default there, and asking for rgb888
    is an error rather than a dark panel and a flooded log.
    """
    lvgl_hub75 = display_config.get(CONF_PLATFORM) == "hub75" and "lvgl" in full_config
    wanted = entry.get(CONF_OUTPUT_FORMAT)
    if wanted is None:
        return "rgb565" if lvgl_hub75 else "rgb888"
    if lvgl_hub75 and str(wanted) == "rgb888":
        raise cv.Invalid(
            "ESPHome's hub75 driver only takes RGB565 frames in a build that has "
            "LVGL: it is compiled for LVGL's 16 bit colour and rejects a 24 bit "
            "frame with 'Unsupported LV_COLOR_DEPTH' on every frame. Remove "
            f"'{CONF_OUTPUT_FORMAT}' or set it to rgb565.",
            path=[index, CONF_OUTPUT_FORMAT],
        )
    return str(wanted)


def _dither_for(index, entry, output_format: str) -> bool:
    """Whether this front end dithers its RGB565 output.

    On by default wherever the output is RGB565 (an LVGL layer, or a hub75
    display in an LVGL build), because truncating to five bits turns every
    value under one step into black and slow fades lose their tails. Off, and
    not allowed on, for RGB888, which drops no bits and has nothing to dither.
    """
    wanted = entry.get(CONF_DITHER)
    if output_format != "rgb565":
        if wanted:
            raise cv.Invalid(
                f"'{CONF_DITHER}' only applies to RGB565 output, and this display "
                "gets RGB888, which keeps all eight bits of every channel. Remove "
                f"'{CONF_DITHER}', or set '{CONF_OUTPUT_FORMAT}: rgb565'.",
                path=[index, CONF_DITHER],
            )
        return False
    return True if wanted is None else bool(wanted)


def _warn_on_double_gamma(entry, display_config):
    """Two curves in a row is a panel much darker than WLED, so say so.

    WLED's HUB75 builds compile the panel library with -D NO_CIE1931
    (WLED platformio.ini, the shared [hub75] flags), so the only curve on a
    WLED panel is the gamma 2.2 that show() applies. ESPHome's hub75 driver
    applies CIE1931 unless it is told otherwise
    (esp-hub75 include/hub75_config.h, HUB75_GAMMA_MODE 1), and that lands on
    top of this component's output gamma. A warning rather than an error: the
    combination is a look, not a mistake, and only the user knows which they
    want.
    """
    if display_config.get(CONF_PLATFORM) != "hub75":
        return
    gamma = entry.get(CONF_GAMMA_CORRECT, DEFAULT_OUTPUT_GAMMA)
    driver_curve = str(display_config.get(CONF_GAMMA_CORRECT, "CIE1931"))
    if gamma == 1.0 or driver_curve == "LINEAR":
        return
    _LOGGER.warning(
        "wled_fx applies gamma %.2f and the hub75 display applies %s on top of it, "
        "so this panel will be darker than a WLED device. A WLED HUB75 build "
        "disables the driver curve: set 'gamma_correct: LINEAR' on the hub75 "
        "display to match it, or 'gamma_correct: 1.0' on wled_fx to leave the "
        "curve to the driver.",
        gamma,
        driver_curve,
    )


FINAL_VALIDATE_SCHEMA = _final_validate


# Each effect translation unit declares the group it belongs to with exactly two
# lines, which is all this scan needs. See PORTING.md.
#   #define WLED_FX_GROUP_<ID> (WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_A || ...)
#   const EffectGroup EFFECT_GROUP_<ID>{"<id>", ENTRIES, ...};
_GROUP_GUARD_RE = re.compile(
    r"#define\s+WLED_FX_GROUP_(\w+)\s*((?:[^\n\\]*\\\s*\n)*[^\n]*)"
)
_FX_MACRO_RE = re.compile(r"WLED_FX_FX_\w+")


def _discover_effect_groups() -> dict[str, set[str]]:
    """Maps each EFFECT_GROUP_* symbol to the effect macros it can provide."""
    groups: dict[str, set[str]] = {}
    for path in sorted(Path(__file__).parent.glob("wf_effects_*.cpp")):
        text = path.read_text(encoding="utf-8")
        for name, guard in _GROUP_GUARD_RE.findall(text):
            if f"EFFECT_GROUP_{name}" not in text:
                continue
            groups[f"EFFECT_GROUP_{name}"] = set(_FX_MACRO_RE.findall(guard))
    return groups


def _add_effect_selection():
    """Emits the compile-time allow-list and forces the effect groups to link.

    ESPHome builds the generated sources into a static library, so a translation
    unit nothing refers to is never pulled out of the archive and its registration
    object never runs. Naming the group symbols from the generated main.cpp is what
    keeps them in.

    Exactly once, however many wled_fx entries there are. MULTI_CONF calls
    to_code() once per entry, and emitting the group table twice is a
    redefinition the compiler rejects, which is what made two entries
    unbuildable however they were written.
    """
    if CORE.data.get(_SELECTION_DONE_KEY):
        return
    CORE.data[_SELECTION_DONE_KEY] = True

    # A plain -D, not a change to anybody's optimisation flags: it only turns on
    # the `#pragma GCC optimize` in wf_optimize.h, which every wled_fx source
    # file includes first and nothing else in the firmware includes at all.
    if CORE.data.get(_OPTIMIZE_KEY, "speed") == "speed":
        cg.add_build_flag("-DWLED_FX_OPTIMIZE_SPEED")

    # Emitted into the generated setup(), which runs before any component's
    # setup(), so every canvas and frame buffer is allocated under it. The
    # default is left out: it is the C++ default too, and a line that says
    # nothing is a line to read.
    policy = CORE.data.get(_MEMORY_KEY)
    if policy is not None and str(policy) != "auto":
        cg.add(wled_fx_ns.platform_set_memory_policy(policy))

    # The lists of every entry merged into one, worked out in final validation
    # because that is the only place all the entries are in view at once.
    selected: list[str] = list(CORE.data.get(_ALLOW_LIST_KEY, []))

    # With no allow-list the build carries every effect the configured outputs
    # could offer, which on a matrix-only configuration is not every effect: a
    # 1D-only effect nothing can select is flash spent on nothing. Final
    # validation worked the set out, because it is the only place the light
    # effects and the display front ends are both in view.
    offered = CORE.data.get(_LAYOUT_DATA_KEY)
    compiled_in = selected
    if not compiled_in and offered is not None:
        compiled_in = sorted(offered)

    # What this build leaves out whatever the list says: see _check_clock().
    left_out = (
        set()
        if CORE.data.get(_HAS_CLOCK_KEY)
        else {effect_macro(name) for name in clock_effects()}
    )

    macros = {effect_macro(name) for name in compiled_in}
    # Nothing narrowed it down, so let the sources take their own default rather
    # than list 236 macros on the compiler command line.
    all_effects = not macros or len(macros) == len(effect_names()) - len(left_out)

    if all_effects:
        cg.add_build_flag("-DWLED_FX_ALL_EFFECTS")
        macros = set()
    else:
        for macro in sorted(macros):
            cg.add_build_flag(f"-D{macro}=1")

    groups = _discover_effect_groups()
    provided = set().union(*groups.values()) if groups else set()
    # The name was checked against the registry, so a macro with no group behind
    # it means a group guard line in a wf_effects_*.cpp forgot to list it, and
    # that effect would silently not be compiled in.
    missing = sorted(macros - provided)
    if missing:
        raise cv.Invalid(
            "These effects are registered but no effect group's "
            f"WLED_FX_GROUP_* guard names them, so an allow-list cannot pull "
            f"them in: {', '.join(missing)}. This is a bug in the component."
        )

    linked = [
        symbol
        for symbol, provides in sorted(groups.items())
        if (all_effects and not provides <= left_out) or (provides & macros)
    ]
    if not linked:
        raise cv.Invalid(
            "No effect group was selected, so no effect would be compiled in."
        )
    declarations = "".join(f"extern const EffectGroup {s};" for s in linked)
    references = ", ".join(f"&{s}" for s in linked)
    cg.add_global(
        cg.RawStatement(
            "namespace esphome { namespace wled_fx { struct EffectGroup; "
            f"{declarations} "
            f"const EffectGroup *const LINKED_EFFECT_GROUPS[] = {{{references}}}; "
            f"const unsigned LINKED_EFFECT_GROUP_COUNT = {len(linked)};"
            " } }"
        )
    )


async def apply_controls(var, config):
    """Applies the shared control keys to a controller instance."""
    if CONF_EFFECT in config:
        cg.add(var.set_effect_by_name(config[CONF_EFFECT]))
    if CONF_PALETTE in config:
        name = config[CONF_PALETTE]
        custom = [n.casefold() for n in CUSTOM_PALETTE_NAMES]
        if name.casefold() in custom:
            # By ID, which needs nothing set yet: the palettes may be set later
            # in setup, or by code at boot. Until one is, the ID renders as
            # Party, as WLED does with a missing palette file.
            cg.add(
                var.engine().set_palette(
                    CUSTOM_PALETTE_ID_BASE - custom.index(name.casefold())
                )
            )
        else:
            cg.add(var.set_palette_by_name(name))
    if CONF_TEXT in config:
        cg.add(var.set_text_value(config[CONF_TEXT]))
    engine = var.engine()
    # Only above 0: the default writes nothing, so a build without it is the
    # build it always was.
    if (transition := config.get(CONF_TRANSITION)) is not None and transition.total_milliseconds > 0:
        cg.add(engine.set_transition_ms(transition.total_milliseconds))
    if CONF_SPEED in config:
        cg.add(engine.set_speed(config[CONF_SPEED]))
    if CONF_INTENSITY in config:
        cg.add(engine.set_intensity(config[CONF_INTENSITY]))
    if CONF_CUSTOM1 in config:
        cg.add(engine.set_custom1(config[CONF_CUSTOM1]))
    if CONF_CUSTOM2 in config:
        cg.add(engine.set_custom2(config[CONF_CUSTOM2]))
    if CONF_CUSTOM3 in config:
        cg.add(engine.set_custom3(config[CONF_CUSTOM3]))
    if CONF_CHECK1 in config:
        cg.add(engine.set_check1(config[CONF_CHECK1]))
    if CONF_CHECK2 in config:
        cg.add(engine.set_check2(config[CONF_CHECK2]))
    if CONF_CHECK3 in config:
        cg.add(engine.set_check3(config[CONF_CHECK3]))


async def audio_to_code(config):
    """Builds the real analysis source and pulls in the FFT dependency.

    esp-dsp is already pinned by ESPHome itself, so asking for it here costs no
    new third party dependency. On Arduino this replaces the empty stub ESPHome
    substitutes for the component; on esp-idf it adds it.

    WLED_FX_AUDIO is what compiles the microphone plumbing in at all, and
    WLED_FX_USE_ESP_DSP picks the esp-dsp FFT. Neither is defined in a build
    without an audio block, so those sources come out empty and wf_fft.cpp keeps
    its own radix-2 transform, which is also the one the host simulator runs.
    """
    from esphome.components import esp32

    esp32.add_idf_component(name="espressif/esp-dsp", ref="1.8.2")
    cg.add_build_flag("-DWLED_FX_AUDIO")
    cg.add_build_flag("-DWLED_FX_USE_ESP_DSP")

    var = cg.new_Pvariable(config[CONF_AUDIO_ID])
    await cg.register_component(var, config)

    mic_source = await microphone.microphone_source_to_code(
        config[CONF_MICROPHONE], passive=config[CONF_PASSIVE]
    )
    cg.add(var.set_microphone_source(mic_source))

    cg.add(var.set_gain(config[CONF_GAIN]))
    cg.add(var.set_squelch(config[CONF_SQUELCH]))
    cg.add(var.set_input_level(config[CONF_INPUT_LEVEL]))
    cg.add(var.set_agc(config[CONF_AGC]))
    cg.add(var.set_scaling(config[CONF_SCALING]))
    cg.add(var.set_limiter(config[CONF_LIMITER]))
    cg.add(var.set_attack(config[CONF_ATTACK].total_milliseconds))
    cg.add(var.set_decay(config[CONF_DECAY].total_milliseconds))
    cg.add(var.set_mic_filter(config[CONF_MIC_FILTER]))
    cg.add(var.set_bandpass(config[CONF_BANDPASS]))
    cg.add(var.set_task_in_psram(config[CONF_TASK_IN_PSRAM]))
    return var


def _loop_interval_ms(entry, frame_interval) -> int:
    """The main loop interval this front end will ask ESPHome for, or 0."""
    value = entry.get(CONF_LOOP_INTERVAL, "auto")
    if value == "never":
        return 0
    if value != "auto":
        return int(value.total_milliseconds)
    period = int(frame_interval.total_milliseconds)
    return max(LOOP_INTERVAL_FLOOR_MS, period // LOOP_INTERVAL_AUTO_DIVISOR)


def _custom_palettes_to_code(palettes):
    for slot, palette in enumerate(palettes):
        colors = ", ".join(f"0x{c:06X}u" for c in palette[CONF_COLORS])
        cg.add(
            cg.RawStatement(
                f"{{ static const uint32_t colors[] = {{{colors}}}; "
                f"esphome::wled_fx::set_custom_palette_colors({slot}, colors, "
                f"{len(palette[CONF_COLORS])}); }}"
            )
        )


async def to_code(config):
    _add_effect_selection()
    for entry in config:
        if (palettes := entry.get(CONF_CUSTOM_PALETTES)) is not None:
            _custom_palettes_to_code(palettes)
        if (time_id := entry.get(CONF_TIME_ID)) is not None:
            cg.add(wled_fx_ns.set_time_source(await cg.get_variable(time_id)))
        if (audio_config := entry.get(CONF_AUDIO)) is not None:
            await audio_to_code(audio_config)
        if not _is_front_end(entry):
            continue
        var = cg.new_Pvariable(entry[CONF_ID])
        # register_component() emits set_update_interval() for any config that
        # carries the key, and this is a plain Component with its own frame
        # clock, not a PollingComponent. The key keeps the name a reader of the
        # light effect would expect; it just does not go through there.
        await cg.register_component(
            var, {k: v for k, v in entry.items() if k != CONF_UPDATE_INTERVAL}
        )
        if (layer := entry.get(CONF_LVGL)) is not None:
            await _layer_to_code(var, layer)
        else:
            target = await cg.get_variable(entry[CONF_DISPLAY_ID])
            cg.add(var.set_display(target))
            light_display = CORE.data.get(_LIGHT_DISPLAY_KEY, {})
            if str(entry[CONF_ID]) in light_display:
                cg.add_define("WLED_FX_ADDRESSABLE_LIGHT")
                mapper = light_display[str(entry[CONF_ID])]
                mapper_code = (
                    await cg.process_lambda(
                        mapper, [(int, "x"), (int, "y")], return_type=cg.int_
                    )
                    if mapper is not None
                    else cg.RawExpression("nullptr")
                )
                cg.add(var.set_light_display(target, mapper_code))
        if not entry.get(CONF_AUTOSTART, True):
            cg.add(var.set_autostart(False))
        if (scale := entry.get(CONF_RENDER_SCALE, 1)) != 1:
            cg.add(var.set_render_scale(scale))
        if (mirror := entry.get(CONF_MIRROR, "none")) != "none":
            cg.add(var.set_mirror(*MIRRORS[mirror]))
        for conf in entry.get(CONF_ON_START, []):
            trigger = cg.new_Pvariable(conf[automation.CONF_TRIGGER_ID], var)
            await automation.build_automation(trigger, [], conf)
        for conf in entry.get(CONF_ON_STOP, []):
            trigger = cg.new_Pvariable(conf[automation.CONF_TRIGGER_ID], var)
            await automation.build_automation(trigger, [], conf)
        if layer is None:
            cg.add(
                var.set_dimensions(
                    entry.get(CONF_WIDTH, 0), entry.get(CONF_HEIGHT, 0)
                )
            )
        cg.add(var.set_gamma(entry.get(CONF_GAMMA_CORRECT, DEFAULT_OUTPUT_GAMMA)))
        # An LVGL layer always writes RGB565.
        output_format = "rgb565"
        if layer is None:
            output_format = CORE.data.get(_OUTPUT_FORMAT_KEY, {}).get(
                str(entry[CONF_ID]), "rgb888"
            )
            cg.add(var.set_output_format(OUTPUT_FORMATS[output_format]))
        if _dither_for(None, entry, output_format):
            cg.add(var.set_dither(True))
        if entry.get(CONF_MAX_POWER, 1.0) < 1.0:
            cg.add(var.set_max_power(entry[CONF_MAX_POWER]))
        # A display is a matrix, so this front end is always a 2D output.
        cg.add(var.set_layout_2d(True))
        cg.add(
            var.set_include_1d_effects(entry.get(CONF_INCLUDE_1D_EFFECTS, False))
        )
        frame_interval = entry.get(
            CONF_UPDATE_INTERVAL,
            DEFAULT_FRAME_INTERVAL if layer is None else DEFAULT_LAYER_FRAME_INTERVAL,
        )
        cg.add(var.set_frame_interval(frame_interval))
        cg.add(var.set_loop_interval(_loop_interval_ms(entry, frame_interval)))
        await pacing_to_code(var, entry)
        await apply_controls(var, entry)
        await controls_to_code(var, entry.get(CONF_CONTROLS) or {})


async def _layer_to_code(var, layer):
    """Points a WledFxLvgl at its canvas, or at the page to create one on."""
    if (canvas_id := layer.get(CONF_CANVAS_ID)) is not None:
        canvas = await cg.get_variable(canvas_id)
        # The address of the variable, read at setup(): the LVGL code that
        # assigns the widget to it is in the same generated setup as this, in
        # an order neither side controls.
        cg.add(var.set_canvas_slot(cg.RawExpression(f"&{canvas}")))
    else:
        page = await cg.get_variable(layer[CONF_PAGE_ID])
        cg.add(var.set_page(page))
        cg.add(var.set_position(layer.get(CONF_X, 0), layer.get(CONF_Y, 0)))
        cg.add(var.set_dimensions(layer[CONF_WIDTH], layer[CONF_HEIGHT]))
    cg.add(var.set_blend(layer[CONF_BLEND]))
    cg.add(var.set_opacity(layer[CONF_OPACITY]))
    if layer[CONF_MAX_BRIGHTNESS] != 255:
        cg.add(var.set_max_brightness(layer[CONF_MAX_BRIGHTNESS]))


LIGHT_EFFECT_SCHEMA = cv.Schema(
    {
        cv.Optional(CONF_ID): cv.declare_id(WledFxLightEffect),
        cv.Optional(CONF_WIDTH): cv.positive_not_null_int,
        cv.Optional(CONF_HEIGHT): cv.positive_not_null_int,
        cv.Optional(CONF_SERPENTINE, default=False): cv.boolean,
        cv.Optional(CONF_TRANSFORM): cv.Schema(
            {
                cv.Optional(CONF_SWAP_XY, default=False): cv.boolean,
                cv.Optional(CONF_MIRROR_X, default=False): cv.boolean,
                cv.Optional(CONF_MIRROR_Y, default=False): cv.boolean,
            }
        ),
        cv.Optional(CONF_USE_LIGHT_COLOR, default=True): cv.boolean,
        cv.Optional(CONF_INCLUDE_1D_EFFECTS, default=False): cv.boolean,
        cv.Optional(
            CONF_UPDATE_INTERVAL, default=FRAMETIME
        ): _FRAME_INTERVAL,
        cv.Optional(CONF_CONTROLS): _controls_option,
        **PACING_SCHEMA,
        **CONTROL_SCHEMA,
    }
)


def _light_effect_is_2d(config) -> bool:
    """True when this light effect describes a matrix wired as one strip.

    Width on its own leaves start() to compute height = led_count / width, which
    for the usual "width is the whole strip" case is exactly 1, so it takes both
    keys to make a matrix.
    """
    height = config.get(CONF_HEIGHT)
    return height is not None and height > 1


def _validate_light_effect(config):
    """Rejects an effect the light's own geometry cannot run."""
    _reject_esp8266(config)
    _validate_pacing(config)
    two_dimensional = _light_effect_is_2d(config)
    include_1d = config.get(CONF_INCLUDE_1D_EFFECTS, False)
    if include_1d and not two_dimensional:
        raise cv.Invalid(
            f"'{CONF_INCLUDE_1D_EFFECTS}' only means something on a matrix, "
            "where the 1D effects are hidden by default. This light effect is "
            "already a one dimensional strip, so it offers them all. Remove "
            "the option, or give the effect a 'width' and a 'height'.",
            path=[CONF_INCLUDE_1D_EFFECTS],
        )
    if CONF_TRANSFORM in config and not two_dimensional:
        raise cv.Invalid(
            f"'{CONF_TRANSFORM}' says how a matrix is wired. This light effect "
            "is a one dimensional strip; give it a 'width' and a 'height' to "
            "make it a matrix.",
            path=[CONF_TRANSFORM],
        )
    _check_effect_fits(config, two_dimensional, include_1d)
    _expand_controls(
        config, display=False, use_light_color=config[CONF_USE_LIGHT_COLOR]
    )
    if entities := config.get(CONF_CONTROLS):
        # AUTO_LOAD only sees the `wled_fx:` config, and this is a light effect,
        # so the platforms this needs are left where AUTO_LOAD will find them.
        platforms = CORE.data.setdefault(_LIGHT_PLATFORMS_KEY, set())
        platforms |= _controls_platforms(entities)
    return config


# --- actions -----------------------------------------------------------------

_PARENT_SCHEMA = cv.Schema({cv.GenerateID(): cv.use_id(WledFxController)})


@automation.register_action(
    "wled_fx.set_effect",
    SetEffectAction,
    _PARENT_SCHEMA.extend({cv.Required(CONF_EFFECT): cv.templatable(_known_effect)}),
    synchronous=True,
)
async def set_effect_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_effect(await cg.templatable(config[CONF_EFFECT], args, cg.std_string)))
    return var


@automation.register_action(
    "wled_fx.next_effect",
    NextEffectAction,
    automation.maybe_simple_id(_PARENT_SCHEMA),
    synchronous=True,
)
async def next_effect_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


@automation.register_action(
    "wled_fx.set_palette",
    SetPaletteAction,
    _PARENT_SCHEMA.extend({cv.Required(CONF_PALETTE): cv.templatable(_known_palette)}),
    synchronous=True,
)
async def set_palette_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(
        var.set_palette(await cg.templatable(config[CONF_PALETTE], args, cg.std_string))
    )
    return var


@automation.register_action(
    "wled_fx.set_text",
    SetTextAction,
    _PARENT_SCHEMA.extend({cv.Required(CONF_TEXT): cv.templatable(cv.string)}),
    synchronous=True,
)
async def set_text_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_text(await cg.templatable(config[CONF_TEXT], args, cg.std_string)))
    return var


def _register_slider_action(key, enum_value, maximum):
    @automation.register_action(
        f"wled_fx.set_{key}",
        SetSliderAction,
        _PARENT_SCHEMA.extend(
            {cv.Required(key): cv.templatable(cv.int_range(min=0, max=maximum))}
        ),
        synchronous=True,
    )
    async def _to_code(config, action_id, template_arg, args, key=key, enum_value=enum_value):
        var = cg.new_Pvariable(action_id, template_arg, enum_value)
        await cg.register_parented(var, config[CONF_ID])
        cg.add(var.set_value(await cg.templatable(config[key], args, cg.int_)))
        return var

    return _to_code


def _register_check_action(key, enum_value):
    @automation.register_action(
        f"wled_fx.set_{key}",
        SetCheckAction,
        _PARENT_SCHEMA.extend({cv.Required(key): cv.templatable(cv.boolean)}),
        synchronous=True,
    )
    async def _to_code(config, action_id, template_arg, args, key=key, enum_value=enum_value):
        var = cg.new_Pvariable(action_id, template_arg, enum_value)
        await cg.register_parented(var, config[CONF_ID])
        cg.add(var.set_value(await cg.templatable(config[key], args, cg.bool_)))
        return var

    return _to_code


for _key, _enum in SLIDERS.items():
    _register_slider_action(_key, _enum, 31 if _key == CONF_CUSTOM3 else 255)
for _key, _enum in CHECKS.items():
    _register_check_action(_key, _enum)


CONF_COLOR = "color"
_CHANNEL = cv.templatable(cv.int_range(min=0, max=255))


@automation.register_action(
    "wled_fx.set_color",
    SetColorAction,
    _PARENT_SCHEMA.extend(
        {
            cv.Required(CONF_COLOR): cv.int_range(min=1, max=3),
            cv.Optional(CONF_RED, default=0): _CHANNEL,
            cv.Optional(CONF_GREEN, default=0): _CHANNEL,
            cv.Optional(CONF_BLUE, default=0): _CHANNEL,
        }
    ),
    synchronous=True,
)
async def set_color_action_to_code(config, action_id, template_arg, args):
    # Colour 1 to 3 in the YAML, slot 0 to 2 in the segment.
    var = cg.new_Pvariable(action_id, template_arg, config[CONF_COLOR] - 1)
    await cg.register_parented(var, config[CONF_ID])
    for key, setter in (
        (CONF_RED, var.set_red),
        (CONF_GREEN, var.set_green),
        (CONF_BLUE, var.set_blue),
    ):
        cg.add(setter(await cg.templatable(config[key], args, cg.int_)))
    return var


@automation.register_action(
    "wled_fx.set_custom_palette",
    SetCustomPaletteAction,
    _PARENT_SCHEMA.extend(
        {
            cv.Optional(CONF_INDEX, default=0): cv.int_range(
                min=0, max=len(CUSTOM_PALETTE_NAMES) - 1
            ),
            cv.Required(CONF_COLORS): cv.templatable(_COLOR_LIST),
        }
    ),
    synchronous=True,
)
async def set_custom_palette_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg, config[CONF_INDEX])
    await cg.register_parented(var, config[CONF_ID])
    colors = config[CONF_COLORS]
    if cg.is_template(colors):
        value = await cg.templatable(
            colors, args, cg.std_vector.template(cg.uint32)
        )
    else:
        value = cg.RawExpression(
            "std::vector<uint32_t>{"
            + ", ".join(f"0x{c:06X}u" for c in colors)
            + "}"
        )
    cg.add(var.set_colors(value))
    return var


@automation.register_action(
    "wled_fx.set_throttle",
    SetThrottleAction,
    _PARENT_SCHEMA.extend(
        {cv.Required(CONF_DIVISOR): cv.templatable(cv.int_range(min=1, max=255))}
    ),
    synchronous=True,
)
async def set_throttle_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_divisor(await cg.templatable(config[CONF_DIVISOR], args, cg.int_)))
    return var


# --- one-shot playback -------------------------------------------------------
#
# A few seconds of one effect, then back to what ran before. The rules are on
# Engine::play_once() and WledFxController::play_once(); this is the YAML for
# them. Every control is optional and left at the effect's own default when it
# is not given, which is the point: a one-shot does not inherit the controls
# pinned for the effect it interrupts.

_TIME = cv.templatable(cv.positive_time_period_milliseconds)

PLAY_ONCE_SCHEMA = _PARENT_SCHEMA.extend(
    {
        cv.Required(CONF_EFFECT): cv.templatable(_known_effect),
        cv.Required(CONF_DURATION): _TIME,
        cv.Optional(CONF_FADE_IN): _TIME,
        cv.Optional(CONF_FADE_OUT): _TIME,
        cv.Optional(CONF_UNTIL_DARK): cv.templatable(cv.boolean),
        cv.Optional(CONF_PALETTE): cv.templatable(_known_palette),
        **{
            cv.Optional(key): cv.templatable(
                cv.int_range(min=0, max=31 if key == CONF_CUSTOM3 else 255)
            )
            for key in SLIDERS
        },
        **{cv.Optional(key): cv.templatable(cv.boolean) for key in CHECKS},
        cv.Optional(CONF_ON_DONE): automation.validate_automation(
            {
                cv.GenerateID(automation.CONF_TRIGGER_ID): cv.declare_id(
                    OneShotDoneTrigger
                )
            }
        ),
    }
)


@automation.register_action(
    "wled_fx.play_once", PlayOnceAction, PLAY_ONCE_SCHEMA, synchronous=True
)
async def play_once_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    # A literal name goes in as the literal, so the action builds no string.
    if cg.is_template(config[CONF_EFFECT]):
        cg.add(var.set_effect(await cg.templatable(config[CONF_EFFECT], args, cg.std_string)))
    else:
        cg.add(var.set_effect_name(config[CONF_EFFECT]))
    if (palette := config.get(CONF_PALETTE)) is not None:
        if cg.is_template(palette):
            cg.add(var.set_palette(await cg.templatable(palette, args, cg.std_string)))
        else:
            cg.add(var.set_palette_name(palette))
    cg.add(var.set_duration(await cg.templatable(config[CONF_DURATION], args, cg.uint32)))
    for key, setter in ((CONF_FADE_IN, var.set_fade_in), (CONF_FADE_OUT, var.set_fade_out)):
        if key in config:
            cg.add(setter(await cg.templatable(config[key], args, cg.uint32)))
    if CONF_UNTIL_DARK in config:
        cg.add(var.set_until_dark(await cg.templatable(config[CONF_UNTIL_DARK], args, cg.bool_)))
    for key in SLIDERS:
        if key in config:
            cg.add(getattr(var, f"set_{key}")(await cg.templatable(config[key], args, cg.int_)))
    for key in CHECKS:
        if key in config:
            cg.add(getattr(var, f"set_{key}")(await cg.templatable(config[key], args, cg.bool_)))
    for conf in config.get(CONF_ON_DONE, []):
        trigger = cg.new_Pvariable(conf[automation.CONF_TRIGGER_ID])
        cg.add(var.set_done_trigger(trigger))
        await automation.build_automation(trigger, [], conf)
    return var


# A display front end only: a light effect is started and stopped by its light.
_DISPLAY_PARENT_SCHEMA = automation.maybe_simple_id(
    {cv.GenerateID(): cv.use_id(WledFxDisplay)}
)


@automation.register_action(
    "wled_fx.start", StartAction, _DISPLAY_PARENT_SCHEMA, synchronous=True
)
@automation.register_action(
    "wled_fx.stop", StopAction, _DISPLAY_PARENT_SCHEMA, synchronous=True
)
async def lifecycle_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


# --- light effect ---------------------------------------------------------------


@register_addressable_effect(
    "wled_fx",
    WledFxLightEffect,
    "WLED FX",
    LIGHT_EFFECT_SCHEMA,
    _validate_light_effect,
)
async def wled_fx_light_effect_to_code(config, effect_id):
    var = cg.new_Pvariable(config.get(CONF_ID, effect_id), config[CONF_NAME])
    cg.add(var.set_dimensions(config.get(CONF_WIDTH, 0), config.get(CONF_HEIGHT, 0)))
    cg.add(var.set_serpentine(config[CONF_SERPENTINE]))
    if (transform := config.get(CONF_TRANSFORM)) is not None:
        cg.add(
            var.set_transform(
                transform[CONF_SWAP_XY],
                transform[CONF_MIRROR_X],
                transform[CONF_MIRROR_Y],
            )
        )
    cg.add(var.set_use_light_color(config[CONF_USE_LIGHT_COLOR]))
    cg.add(var.set_layout_2d(_light_effect_is_2d(config)))
    cg.add(var.set_include_1d_effects(config[CONF_INCLUDE_1D_EFFECTS]))
    cg.add(var.set_frame_interval(config[CONF_UPDATE_INTERVAL]))
    await pacing_to_code(var, config)
    await apply_controls(var, config)
    await controls_to_code(var, config.get(CONF_CONTROLS) or {})
    return var
