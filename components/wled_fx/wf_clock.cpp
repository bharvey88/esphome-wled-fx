/* See wf_clock.h. */

// Built at -O2 when `optimize: speed` is set. Must come first; see wf_optimize.h.
#include "wf_optimize.h"

#include "wf_clock.h"

namespace esphome {
namespace wled_fx {
namespace {

ClockSource g_source = nullptr;

constexpr uint32_t DEMO_START_S = 10 * 3600 + 10 * 60;

}  // namespace

void set_clock_source(ClockSource source) { g_source = source; }

bool local_time(uint32_t now, LocalTime &out) {
  if (g_source != nullptr)
    return g_source(out);
  const uint32_t seconds = DEMO_START_S + now / 1000;
  out.hour = (seconds / 3600) % 24;
  out.minute = (seconds / 60) % 60;
  out.second = seconds % 60;
  return true;
}

}  // namespace wled_fx
}  // namespace esphome
