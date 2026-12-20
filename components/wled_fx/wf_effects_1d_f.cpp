/* Effect bodies ported from WLED's main branch, after 16.0.1, wled00/FX.cpp at
 * commit 40ffb77, with the mechanical transform described in PORTING.md.
 *
 * Copyright (c) 2016 Harm Aldick.
 * Copyright (c) 2016-present Christian Schwinne and individual WLED contributors.
 * Licensed under the EUPL v. 1.2 or later, distributed here under GPLv3 per the
 * EUPL Article 5 compatibility clause.
 * Adapted from code originally licensed under the MIT license.
 *
 * Per-effect credits are kept on the effect they belong to.
 */

// Built at -O2 when `optimize: speed` is set. Must come first; see wf_optimize.h.
#include "wf_optimize.h"

#include "wf_effects.h"

// Whole-file guard: with an allow-list that selects nothing from this group, the
// translation unit compiles to nothing at all.
#define WLED_FX_GROUP_1D_F (WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_XMAS_TWINKLE)

#if WLED_FX_GROUP_1D_F

namespace esphome {
namespace wled_fx {
namespace {

#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_XMAS_TWINKLE
// Xmas Twinkle
// by Nick Pisarro, Jr. (PR #4843) rewritten and enhanced by DedeHai
// mimics classic bimetallic strip driven christmas twinkling lights
struct TwinkleLight {
  int16_t nextEvent;   // ms until next on/off flip (may dip below 0 while catching up)
  uint8_t colorIdx;    // palette index for this light
  uint8_t isOn : 1;    // on or off state
  uint8_t cycleQ : 7;  // this light's max cycle = 200 + cycleQ * 80 ms
};

// distribution of per-light max cycle (10 buckets, each sums to 100%): mostly short, some very long
const uint8_t twFast[10] = {23, 20, 12, 10, 6, 2, 2, 2, 5, 18};
const uint8_t twSlow[10] = {0, 0, 0, 0, 0, 11, 14, 17, 24, 34};

// upper bound for a light's next on- or off-time, scaled by the duty slider (custom1):
// below 128 shortens on-times, above 128 shortens off-times. Default 43 gives on-times up to ~maxC/3.
uint16_t twMaxCycle(const Segment &seg, const TwinkleLight &light) {
  int scale = light.isOn ? std::min<int>(seg.custom1, 128) : std::min<int>(256 - seg.custom1, 128);
  return ((200 + light.cycleQ * 80) * scale) >> 7;
}

// Roll a quantized per-light max cycle: pick a table (by speed), subtract bucket weight until an index is determined,
// cycle depends on that index
uint8_t twRollCycle(uint8_t speed) {
  int slow = 255 - speed;  // below speeds of 64 favors twSlow table
  const uint8_t *tbl = hw_random8() < (slow - 192) * 4 ? twSlow : twFast;
  uint8_t r = hw_random(100);
  uint8_t i = 0;
  uint8_t w;
  while (r >= (w = tbl[i]) && i < 9) {  // index determined by bucket weights
    r -= w;
    i++;
  }
  return (1000 + slow * 35) * ((i << 8) + hw_random8()) / 204800;  // 0..maxT ms, in 80 ms steps
}

void mode_XmasTwinkle(Segment &seg) {
  const unsigned seg_len = seg.length();
  uint16_t numLights = std::max<int>(1, static_cast<int>(seg_len) * seg.intensity / 255);
  if (!seg.allocate_data(sizeof(TwinkleLight) * numLights))
    FX_FALLBACK_STATIC;
  TwinkleLight *lights = reinterpret_cast<TwinkleLight *>(seg.data);

  bool init = seg.call == 0 || seg.aux0 != numLights;  // first run or light count changed
  bool speedChanged = seg.aux1 != seg.speed;
  uint32_t interval = seg.now - seg.step;  // unsigned math survives rollover
  if (init || interval > 1500)
    interval = 0;  // ignore long gaps (time jumps)

  bool storedColor = seg.check1 || seg.custom2 == 255;  // use per-twinkler stored random index
  // spread palette (0 = spread palette across the strip, higher = repeat)
  uint32_t colorspread = 256 + (numLights >> 2) * seg.custom2;

  uint8_t fade = seg.custom3;
  // ~160 ms..2 s cool-down (0 = hard on/off)
  uint32_t rate = fade ? (interval * 12 + fade + 1) / (fade + 2) : 0;
  uint8_t fadeOn = std::min<uint32_t>(255, rate << 2);  // fast fade-in
  uint8_t fadeOff = std::min<uint32_t>(255, rate);      // slower fade-out (incandescent filament after-glow)

  if (init || !fade)
    seg.fill(BLACK);

  for (int i = 0; i < numLights; i++) {
    TwinkleLight &twinkle = lights[i];
    if (init || speedChanged)
      twinkle.cycleQ = twRollCycle(seg.speed);
    if (init) {
      twinkle.colorIdx = hw_random8();
      twinkle.isOn = 0;  // start off, first turn-on is spread over cycle
      twinkle.nextEvent = hw_random(200 + twinkle.cycleQ * 80);
    }

    int32_t t = twinkle.nextEvent - static_cast<int32_t>(interval);
    if (t <= 0) {
      twinkle.isOn = !twinkle.isOn;  // toggle on/off state
      uint16_t minCycle = twinkle.isOn ? 100 : 500;
      uint16_t delay = hw_random16(minCycle, std::max(minCycle, twMaxCycle(seg, twinkle)));
      if (twinkle.isOn && seg.check1)
        twinkle.colorIdx = hw_random8();
      t += delay;
      if (hw_random(20000) < delay)
        twinkle.cycleQ = twRollCycle(seg.speed);  // new "character" every ~20 s on average
    }
    twinkle.nextEvent = t;

    // filament lamp fade emulation (fast fade-in, slow after glow fade out)
    if (twinkle.isOn || fade) {
      uint16_t px = i * seg_len / numLights;
      uint32_t col = twinkle.isOn
                         ? ColorFromPalette(seg.palette_ref(), storedColor ? twinkle.colorIdx
                                                                           : static_cast<uint8_t>(i * colorspread / numLights))
                         : BLACK;
      if (fade)
        col = color_blend(seg.get_pixel_color(px), col, twinkle.isOn ? fadeOn : fadeOff);
      seg.set_pixel_color(px, col);
    }
  }
  // update state
  seg.aux0 = numLights;
  seg.step = seg.now;
  seg.aux1 = seg.speed;
}
#endif

const EffectInfo ENTRIES[] = {
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_XMAS_TWINKLE
    {"Xmas Twinkle@!,Density,Duty Cycle,Pattern,Glow,Random;;!;01;m12=0,c1=43,c2=255,c3=0", mode_XmasTwinkle},
#endif
};
constexpr size_t ENTRY_COUNT = sizeof(ENTRIES) / sizeof(ENTRIES[0]);

}  // namespace

// extern first: a bare `const` at namespace scope has internal linkage and the
// generated group table below would not be able to see it.
extern const EffectGroup EFFECT_GROUP_1D_F;
const EffectGroup EFFECT_GROUP_1D_F{"1d_f", ENTRIES, ENTRY_COUNT};

}  // namespace wled_fx
}  // namespace esphome

#endif  // WLED_FX_GROUP_1D_F
