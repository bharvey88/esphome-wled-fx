/* Effects that show the time of day, ported from WLED's wled00/FX.cpp on the main
 * branch at commit 40ffb77, with the mechanical transform described in PORTING.md.
 *
 * Copyright (c) 2016 Harm Aldick.
 * Copyright (c) 2016-present Christian Schwinne and individual WLED contributors.
 * Licensed under the EUPL v. 1.2 or later, distributed here under GPLv3 per the
 * EUPL Article 5 compatibility clause.
 * Adapted from code originally licensed under the MIT license.
 *
 * Every effect in this file needs `time_id:`. A build without it does not link
 * this group, so nothing offers an effect that could not tell the time.
 */

// Built at -O2 when `optimize: speed` is set. Must come first; see wf_optimize.h.
#include "wf_optimize.h"

#include "wf_clock.h"
#include "wf_effects.h"

// Whole-file guard: with an allow-list that selects nothing from this group, the
// translation unit compiles to nothing at all.
#define WLED_FX_GROUP_CLOCK (WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_ANALOG_CLOCK_2D)

#if WLED_FX_GROUP_CLOCK

namespace esphome {
namespace wled_fx {
namespace {

#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_ANALOG_CLOCK_2D
// 2D Analog Clock. By Andras Fekete (bandi13)
void mode_2DAnalogClock(Segment &seg) {
  if (!seg.is_2d())
    FX_FALLBACK_STATIC;  // not a 2D set-up
  const int cols = seg.width();
  const int rows = seg.height();

  // use odd sized circle, to have a well-defined center pixel
  const int centerX = (cols - 1) / 2;
  const int centerY = (rows - 1) / 2;

  const int radius = std::min(centerX, centerY);
  const bool soft = radius > 6 && seg.check2;

  constexpr uint32_t darkgrey = 0x333333;
  seg.fade_to_black_by(240);
  seg.draw_circle(centerX, centerY, radius, darkgrey, soft);
  if (radius > 8)
    seg.draw_circle(centerX, centerY, radius - 1, darkgrey, soft);  // thicker circle

  // Upstream draws the time since boot until its clock is set. Here the dial
  // waits without hands: see PORTING.md, 43.
  LocalTime time;
  if (!local_time(seg.now, time))
    return;
  unsigned hoursInDay = time.hour % 12;  // analog clock is always 12 hours not 24 hours
  unsigned minutesInDay = time.minute;
  unsigned secondsInDay = time.second;

  float hourAngle = radians(30.0f * (hoursInDay + minutesInDay / 60.0f) - 90.0f);
  int hourLen = radius / 2;
  int hourX = centerX + hourLen * cos_t(hourAngle);
  int hourY = centerY + hourLen * sin_t(hourAngle);

  float minuteAngle = radians(6.0f * (minutesInDay + secondsInDay / 60.0f) - 90.0f);
  int minuteLen = (radius * 7) / 10;
  int minuteX = centerX + minuteLen * cos_t(minuteAngle);
  int minuteY = centerY + minuteLen * sin_t(minuteAngle);

  if (seg.check1) {
    float secondAngle = radians(6.0f * secondsInDay - 90.0f);
    int secondLen = (radius * 9) / 10;
    int secondX = centerX + secondLen * cos_t(secondAngle);
    int secondY = centerY + secondLen * sin_t(secondAngle);
    seg.draw_line(centerX, centerY, secondX, secondY, seg.color(2) != BLACK ? seg.color(2) : BLUE, soft);
  }

  seg.draw_line(centerX, centerY, minuteX, minuteY, seg.color(1) != BLACK ? seg.color(1) : GREEN, soft);
  seg.draw_line(centerX, centerY, hourX, hourY, seg.color(0) != BLACK ? seg.color(0) : RED, soft);
}
#endif

const EffectInfo ENTRIES[] = {
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_ANALOG_CLOCK_2D
    {"Analog Clock 2D@,,,,,Seconds,Soft;Hour,Minute,Second;;2;o1=1,o2=1", mode_2DAnalogClock},
#endif
};
constexpr size_t ENTRY_COUNT = sizeof(ENTRIES) / sizeof(ENTRIES[0]);

}  // namespace

// extern first: a bare `const` at namespace scope has internal linkage and the
// generated group table below would not be able to see it.
extern const EffectGroup EFFECT_GROUP_CLOCK;
const EffectGroup EFFECT_GROUP_CLOCK{"clock", ENTRIES, ENTRY_COUNT};

}  // namespace wled_fx
}  // namespace esphome

#endif  // WLED_FX_GROUP_CLOCK
