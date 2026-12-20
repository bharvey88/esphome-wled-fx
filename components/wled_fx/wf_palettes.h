#pragma once

/* Palette handling derived from WLED 16.0.1 wled00/palettes.cpp, wled00/colors.cpp
 * and Segment::loadPalette() in wled00/FX_fcn.cpp.
 * Copyright (c) 2016-present Christian Schwinne and individual WLED contributors.
 * Licensed under the EUPL v. 1.2 or later, distributed here under GPLv3 per the
 * EUPL Article 5 compatibility clause.
 */

#include <cstddef>
#include <cstdint>

#include "wf_color.h"

namespace esphome {
namespace wled_fx {

// Palette ID layout, identical to WLED:
//   0             "Default", resolves to the effect's own default palette
//   1             randomly generated, morphing
//   2 to 5        built from the segment colours
//   6 to 12       FastLED palettes
//   13 to 72      gradient palettes, most of them from cpt-city
inline constexpr uint8_t DYNAMIC_PALETTE_COUNT = 6;

extern const TProgmemRGBPalette16 *const FASTLED_PALETTES[];
extern const uint8_t *const GRADIENT_PALETTES[];
extern const size_t FASTLED_PALETTE_COUNT;
extern const size_t GRADIENT_PALETTE_COUNT;

// Display names, in palette ID order. Taken from WLED's JSON_palette_names.
extern const char *const PALETTE_NAMES[];
size_t palette_count();

// Resolves a palette name to its ID. Returns -1 when unknown. Case insensitive.
// A custom palette's name resolves only while that palette is set.
int palette_id_by_name(const char *name);

// The palette's name for any ID, a custom one included while it is set, or
// nullptr when the ID is not a palette.
const char *palette_name_by_id(uint8_t id);

/* Custom palettes, WLED's palette0.json to palette3.json filled from code.
 *
 * Slot k takes WLED's ID for custom palette k, 200 - k, and is listed as
 * "Team", "Team 2", "Team 3", "Team 4". Until a slot is set it is not a
 * palette: its name does not resolve and it is not on the palette select, so
 * a build that never sets one lists the 73 fixed palettes. One set of
 * four for the whole build, as on WLED, so every output sees the same ones.
 *
 * The 16 entries are built once, when the slot is set, the way WLED builds a
 * palette file (loadCustomPalettes() in colors.cpp, then FastLED's
 * loadDynamicGradientPalette()). A frame copies them, as it copies any other
 * palette, and builds nothing. */
inline constexpr uint8_t CUSTOM_PALETTE_SLOTS = 4;
inline constexpr uint8_t CUSTOM_PALETTE_ID_BASE = 200;  // WLED_CUSTOM_PALETTE_ID_BASE
// WLED reads at most 18 stops from a palette file (its 72 byte buffer).
inline constexpr size_t CUSTOM_PALETTE_MAX_STOPS = 18;

// One gradient stop, laid out like an entry of a WLED palette file:
// position 0 to 255, then the colour.
struct PaletteStop {
  uint8_t position;
  uint8_t r;
  uint8_t g;
  uint8_t b;
};

/* Builds slot `slot` from 2 to 18 stops. As on WLED, the first stop's colour
 * is the palette's start whatever its position, stops are read in the order
 * given, and a gradient whose last stop is below 255 runs on to white at 255,
 * because WLED pads the file's buffer with 255s. False, and the slot is left
 * as it was, for a slot past 3 or a stop count outside 2 to 18. */
bool set_custom_palette(uint8_t slot, const PaletteStop *stops, size_t count);

/* The same from 2 to 18 colours (0xRRGGBB) spread evenly from 0 to 255:
 * colour i of n sits at i * 255 / (n - 1). */
bool set_custom_palette_colors(uint8_t slot, const uint32_t *colors, size_t count);

// Takes the slot off the list. A segment still on its ID falls back to Party,
// as WLED's does when a palette file is removed.
void clear_custom_palette(uint8_t slot);

bool custom_palette_is_set(uint8_t slot);
// The slot's palette ID, 200 - slot. 0 for a slot past 3.
inline constexpr uint8_t custom_palette_id(uint8_t slot) {
  return slot < CUSTOM_PALETTE_SLOTS ? CUSTOM_PALETTE_ID_BASE - slot : 0;
}
// "Team", "Team 2", "Team 3", "Team 4", set or not; "" past slot 3.
const char *custom_palette_name(uint8_t slot);
// The built 16 entries, or nullptr while the slot is not set.
const CRGBPalette16 *custom_palette(uint8_t slot);
// Changes whenever a slot is set or cleared, so a list of names can tell when
// to read them again. Wraps.
uint8_t custom_palette_generation();

/* Fills target with palette pal. Colours 0 to 2 are the segment colours, used by
 * the dynamic palettes 2 to 5. random_palette is the shared morphing palette.
 * `default_palette` is what a pal of 0 resolves to, which on WLED is the
 * running effect's own declared palette; the default of 6 is Party, upstream's
 * value when an effect declares none. */
void load_palette(CRGBPalette16 &target, uint8_t pal, const uint32_t colors[3], const CRGBPalette16 &random_palette,
                  uint8_t default_palette = 6);

CRGBPalette16 generate_random_palette();
CRGBPalette16 generate_harmonic_random_palette(const CRGBPalette16 &basepalette);

/* Shared "Random Cycle" palette, stepped once per frame by the engine.
 * `frame_time_ms` is the output's frame period: upstream sizes the blend from
 * it so that a new palette arrives within the transition time whatever rate
 * the strip runs at. */
class RandomPalette {
 public:
  void step(uint32_t now, uint16_t frame_time_ms = 23);
  const CRGBPalette16 &current() const { return this->current_; }

 protected:
  CRGBPalette16 current_{};
  CRGBPalette16 target_{};
  uint32_t last_change_{0};
  uint32_t next_blend_{0};
  bool started_{false};
};

}  // namespace wled_fx
}  // namespace esphome
