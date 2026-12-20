/* Effect bodies ported from WLED's user_fx usermod, usermods/user_fx/user_fx.cpp
 * on the main branch at commit 40ffb77, with the mechanical transform described
 * in PORTING.md.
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
#define WLED_FX_GROUP_2D_C (WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_DIFFUSION_FIRE)

#if WLED_FX_GROUP_2D_C

namespace esphome {
namespace wled_fx {
namespace {

#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_DIFFUSION_FIRE
// Diffusion Fire: fire effect intended for 2D setups smaller than 16x16
void mode_diffusionfire(Segment &seg) {
  if (!seg.is_2d())
    FX_FALLBACK_STATIC;  // not a 2D set-up

  const int cols = seg.width();
  const int rows = seg.height();
  const auto XY = [&](int x, int y) { return x + y * cols; };

  const uint8_t refresh_hz = wf_map(seg.speed, 0, 255, 20, 80);
  const unsigned refresh_ms = 1000 / refresh_hz;
  const int16_t diffusion = wf_map(seg.custom1, 0, 255, 0, 100);
  const uint8_t spark_rate = seg.intensity;
  const uint8_t turbulence = seg.custom2;

  // One row more than upstream, for tmp_row, which is a VLA there.
  unsigned dataSize = cols * rows + cols;
  if (!seg.allocate_data(dataSize))
    FX_FALLBACK_STATIC;  // allocation failed

  if (seg.call == 0) {
    seg.fill(BLACK);
    seg.step = 0;
  }

  if ((seg.now - seg.step) >= refresh_ms) {
    uint8_t *tmp_row = seg.data + cols * rows;
    seg.step = seg.now;
    // scroll up
    for (int y = 1; y < rows; y++) {
      for (int x = 0; x < cols; x++) {
        unsigned src = XY(x, y);
        unsigned dst = XY(x, y - 1);
        seg.data[dst] = seg.data[src];
      }
    }

    if (hw_random8() > turbulence) {
      // create new sparks at bottom row
      for (int x = 0; x < cols; x++) {
        uint8_t p = hw_random8();
        if (p < spark_rate) {
          unsigned dst = XY(x, rows - 1);
          seg.data[dst] = 255;
        }
      }
    }

    // diffuse
    for (int y = 0; y < rows; y++) {
      for (int x = 0; x < cols; x++) {
        unsigned v = seg.data[XY(x, y)];
        if (x > 0) {
          v += seg.data[XY(x - 1, y)];
        }
        if (x < (cols - 1)) {
          v += seg.data[XY(x + 1, y)];
        }
        tmp_row[x] = std::min(255, static_cast<int>(v * 100 / (300 + diffusion)));
      }

      for (int x = 0; x < cols; x++) {
        seg.data[XY(x, y)] = tmp_row[x];
        if (seg.check1) {
          // Upstream scales the index by the segment length: see PORTING.md, 43.
          uint32_t color = seg.color_from_palette(tmp_row[x], false, false, 0);
          seg.set_pixel_color_xy(x, y, color);
        } else {
          uint32_t base = seg.color(0);
          seg.set_pixel_color_xy(x, y, color_fade(base, tmp_row[x]));
        }
      }
    }
  }
}
#endif

const EffectInfo ENTRIES[] = {
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_DIFFUSION_FIRE
    // Upstream's groups are one too far along, ";;Color;;2;": see PORTING.md, 43.
    {"Diffusion Fire@!,Spark rate,Diffusion Speed,Turbulence,,Use palette;Color;!;2;pal=35", mode_diffusionfire},
#endif
};
constexpr size_t ENTRY_COUNT = sizeof(ENTRIES) / sizeof(ENTRIES[0]);

}  // namespace

// extern first: a bare `const` at namespace scope has internal linkage and the
// generated group table below would not be able to see it.
extern const EffectGroup EFFECT_GROUP_2D_C;
const EffectGroup EFFECT_GROUP_2D_C{"2d_c", ENTRIES, ENTRY_COUNT};

}  // namespace wled_fx
}  // namespace esphome

#endif  // WLED_FX_GROUP_2D_C
