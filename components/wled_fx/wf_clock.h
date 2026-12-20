#pragma once

/* The time of day, for effects that show it. WLED keeps it in a global,
 * `localTime`; here it comes from the ESPHome `time:` component `time_id:` names,
 * through set_time_source() in wled_fx.h. The engine knows nothing of ESPHome, so
 * it only holds a function to ask. */

#include <cstdint>

namespace esphome {
namespace wled_fx {

struct LocalTime {
  uint8_t hour;  // 0 to 23
  uint8_t minute;
  uint8_t second;
};

// Fills in the local time and returns true, or returns false while the clock has
// not been set yet.
using ClockSource = bool (*)(LocalTime &);

// One source for the whole process, as with audio. nullptr detaches it.
void set_clock_source(ClockSource source);

/* What an effect calls. With no source attached, which a firmware never is when an
 * effect needs one (see clock_effects() in effect_index.py), the time runs from
 * ten past ten with the frame clock `now`, so that the host simulator draws the
 * same frames on every run. */
bool local_time(uint32_t now, LocalTime &out);

}  // namespace wled_fx
}  // namespace esphome
