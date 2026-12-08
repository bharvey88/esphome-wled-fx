#pragma once

/* What the Game Day Scoreboard firmware calls in wled_fx, written against
 * api.h. Its calls live in YAML lambdas (firmware/pages/effects.yaml in
 * gameday-scoreboard/gameday-scoreboard); each function here is one of them,
 * with `id(gd_fx)`, a pointer, as the Controller argument, so that a change to api.h that
 * would break that firmware fails this repository's CI first.
 *
 * If a change here is needed to make the build pass, the change broke the
 * promise in CHANGELOG.md and is a major version. */

#include <cstdint>
#include <string>

#include "wled_fx.h"

namespace gameday_fixture {

using esphome::wled_fx::api::Controller;

// FxNames: the effect and palette names a saved remote button is stored and
// shown by. effect() gives the name in WLED's spelling, or "" when this build
// or this output has no such effect.
std::string effect(Controller *c, const std::string &name);
int palette_id(const std::string &name);
std::string palette_name(uint8_t id);

// FxHooks: team colours into the three slots, "does the running effect draw
// its background with slot 2", and letting go of the palette the panel
// picked so the effect's own comes back.
void slots(Controller *c, const uint32_t rgb[3]);
bool bg_slot(Controller *c);
void palette_unpin(Controller *c);

// gd_fx_start, less the loop and LVGL calls that are ESPHome's: a fresh frame
// clock and profiler window, and the effect's name for the log.
std::string start(Controller *c, uint32_t now_ms);

// The three diagnostic sensors. NAN while nothing has been measured.
float fps(Controller *c);
float render_us(Controller *c);
float output_us(Controller *c);

}  // namespace gameday_fixture
