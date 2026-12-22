/* Derived from WLED 16.0.1 wled00/FX_fcn.cpp (Segment::loadPalette,
 * Segment::handleRandomPalette), wled00/colors.cpp (generateRandomPalette,
 * generateHarmonicRandomPalette) and the JSON_palette_names table.
 * Copyright (c) 2016-present Christian Schwinne and individual WLED contributors.
 * Licensed under the EUPL v. 1.2 or later, distributed here under GPLv3 per the
 * EUPL Article 5 compatibility clause.
 */

// Built at -O2 when `optimize: speed` is set. Must come first; see wf_optimize.h.
#include "wf_optimize.h"

#include <cstring>
#include <new>
#include <utility>

#include "wf_palettes.h"
#include "wf_platform.h"

namespace esphome {
namespace wled_fx {

const char *const PALETTE_NAMES[] = {
    "Default",    "* Random Cycle", "* Color 1",  "* Colors 1&2", "* Color Gradient", "* Colors Only",
    "Party",      "Cloud",          "Lava",       "Ocean",        "Forest",           "Rainbow",
    "Rainbow Bands", "Sunset",      "Rivendell",  "Breeze",       "Red & Blue",       "Yellowout",
    "Analogous",  "Splash",         "Pastel",     "Sunset 2",     "Beach",            "Vintage",
    "Departure",  "Landscape",      "Beech",      "Sherbet",      "Hult",             "Hult 64",
    "Drywet",     "Jul",            "Grintage",   "Rewhi",        "Tertiary",         "Fire",
    "Icefire",    "Cyane",          "Light Pink", "Autumn",       "Magenta",          "Magred",
    "Yelmag",     "Yelblu",         "Orange & Teal", "Tiamat",    "April Night",      "Orangery",
    "C9",         "Sakura",         "Aurora",     "Atlantica",    "C9 2",             "C9 New",
    "Temperature", "Aurora 2",      "Retro Clown", "Candy",       "Toxy Reaf",        "Fairy Reaf",
    "Semi Blue",  "Pink Candy",     "Red Reaf",   "Aqua Flash",   "Yelblu Hot",       "Lite Light",
    "Red Flash",  "Blink Red",      "Red Shift",  "Red Tide",     "Candy2",           "Traffic Light",
    "Fireworks",
};

size_t palette_count() { return DYNAMIC_PALETTE_COUNT + FASTLED_PALETTE_COUNT + GRADIENT_PALETTE_COUNT; }

namespace {

bool name_equals_ci(const char *a, const char *b) {
  while (*a && *b) {
    char ca = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a;
    char cb = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
    if (ca != cb)
      return false;
    a++;
    b++;
  }
  return *a == *b;
}

}  // namespace

int palette_id_by_name(const char *name) {
  if (name == nullptr)
    return -1;
  const size_t count = palette_count();
  for (size_t i = 0; i < count; i++) {
    if (name_equals_ci(PALETTE_NAMES[i], name))
      return static_cast<int>(i);
  }
  for (uint8_t slot = 0; slot < CUSTOM_PALETTE_SLOTS; slot++) {
    if (custom_palette_is_set(slot) && name_equals_ci(custom_palette_name(slot), name))
      return custom_palette_id(slot);
  }
  return -1;
}

namespace {

const char *const CUSTOM_PALETTE_NAMES[CUSTOM_PALETTE_SLOTS] = {"Team", "Team 2", "Team 3", "Team 4"};

/* 4 x 48 bytes, built when a slot is set and only read after that. Allocated
 * by the first set_custom_palette() (PSRAM first, like the effect scratch), so
 * a build that never sets one keeps the 192 bytes of internal RAM a static
 * table would hold. A palette is copied out of here once per palette load,
 * never read per pixel. Kept for the life of the device once made. */
CRGBPalette16 *custom_palettes = nullptr;
uint8_t custom_set_mask = 0;
uint8_t custom_generation = 0;

// The slot an ID names when that slot is set, or -1.
int custom_slot_for_id(uint8_t id) {
  if (id > CUSTOM_PALETTE_ID_BASE || id <= CUSTOM_PALETTE_ID_BASE - CUSTOM_PALETTE_SLOTS)
    return -1;
  const uint8_t slot = CUSTOM_PALETTE_ID_BASE - id;
  return custom_palette_is_set(slot) ? slot : -1;
}

}  // namespace

const char *palette_name_by_id(uint8_t id) {
  if (id < palette_count())
    return PALETTE_NAMES[id];
  const int slot = custom_slot_for_id(id);
  return slot < 0 ? nullptr : CUSTOM_PALETTE_NAMES[slot];
}

bool set_custom_palette(uint8_t slot, const PaletteStop *stops, size_t count) {
  if (slot >= CUSTOM_PALETTE_SLOTS || stops == nullptr || count < 2 || count > CUSTOM_PALETTE_MAX_STOPS)
    return false;
  /* WLED colors.cpp:262, loadCustomPalettes(): the stops go into a buffer
   * filled with 255 first, so the entry after the last stop reads as position
   * 255, white, and ends the gradient there. WLED's buffer is exactly 18
   * entries, so 18 stops with none at 255 would run its reader off the end;
   * one spare entry here always holds that terminator. Words rather than
   * bytes, because the builder reads each entry as one 32 bit word. */
  TRGBGradientPaletteEntryUnion buffer[CUSTOM_PALETTE_MAX_STOPS + 1];
  memset(buffer, 255, sizeof(buffer));
  for (size_t i = 0; i < count; i++) {
    buffer[i].index = stops[i].position;
    buffer[i].r = stops[i].r;
    buffer[i].g = stops[i].g;
    buffer[i].b = stops[i].b;
  }
  if (custom_palettes == nullptr) {
    void *block = platform_alloc(sizeof(CRGBPalette16) * CUSTOM_PALETTE_SLOTS);
    if (block == nullptr)
      return false;
    custom_palettes = static_cast<CRGBPalette16 *>(block);
    for (uint8_t i = 0; i < CUSTOM_PALETTE_SLOTS; i++)
      new (&custom_palettes[i]) CRGBPalette16();
  }
  // FastLED's loadDynamicGradientPalette() and the operator= the cpt-city
  // palettes use are the same code; this port has the one.
  custom_palettes[slot] = reinterpret_cast<const uint8_t *>(buffer);
  custom_set_mask |= static_cast<uint8_t>(1u << slot);
  custom_generation++;
  return true;
}

bool set_custom_palette_colors(uint8_t slot, const uint32_t *colors, size_t count) {
  if (colors == nullptr || count < 2 || count > CUSTOM_PALETTE_MAX_STOPS)
    return false;
  PaletteStop stops[CUSTOM_PALETTE_MAX_STOPS];
  for (size_t i = 0; i < count; i++) {
    stops[i].position = static_cast<uint8_t>(i * 255 / (count - 1));
    stops[i].r = static_cast<uint8_t>(colors[i] >> 16);
    stops[i].g = static_cast<uint8_t>(colors[i] >> 8);
    stops[i].b = static_cast<uint8_t>(colors[i]);
  }
  return set_custom_palette(slot, stops, count);
}

void clear_custom_palette(uint8_t slot) {
  if (slot >= CUSTOM_PALETTE_SLOTS || !custom_palette_is_set(slot))
    return;
  custom_set_mask &= static_cast<uint8_t>(~(1u << slot));
  custom_generation++;
}

bool custom_palette_is_set(uint8_t slot) { return slot < CUSTOM_PALETTE_SLOTS && (custom_set_mask >> slot) & 1u; }

const char *custom_palette_name(uint8_t slot) { return slot < CUSTOM_PALETTE_SLOTS ? CUSTOM_PALETTE_NAMES[slot] : ""; }

const CRGBPalette16 *custom_palette(uint8_t slot) {
  return custom_palette_is_set(slot) ? &custom_palettes[slot] : nullptr;
}

uint8_t custom_palette_generation() { return custom_generation; }

CRGBPalette16 generate_random_palette() {
  return CRGBPalette16(CHSV(hw_random8(), hw_random8(160, 255), hw_random8(128, 255)),
                       CHSV(hw_random8(), hw_random8(160, 255), hw_random8(128, 255)),
                       CHSV(hw_random8(), hw_random8(160, 255), hw_random8(128, 255)),
                       CHSV(hw_random8(), hw_random8(160, 255), hw_random8(128, 255)));
}

CRGBPalette16 generate_harmonic_random_palette(const CRGBPalette16 &basepalette) {
  CHSV palettecolors[4];
  // The mask is a no-op on hw_random8(4). It is there because hw_random8 is
  // defined in another translation unit, so a static analyser cannot prove the
  // bound and reports palettecolors as possibly unwritten.
  uint8_t keepcolorposition = hw_random8(4) & 0x03;
  palettecolors[keepcolorposition] = rgb2hsv(basepalette.entries[keepcolorposition * 5]);
  palettecolors[keepcolorposition].hue += hw_random8(10) - 5;

  for (int i = 0; i < 3; i++) {
    palettecolors[i].saturation = hw_random8(200, 255);
    palettecolors[i].value = hw_random8(220, 255);
  }
  palettecolors[3].saturation = hw_random8(20, 255);
  palettecolors[3].value = hw_random8(80, 255);

  for (int i = 3; i > 0; i--) {
    std::swap(palettecolors[i].saturation, palettecolors[hw_random8(i + 1)].saturation);
    std::swap(palettecolors[i].value, palettecolors[hw_random8(i + 1)].value);
  }

  uint8_t basehue = palettecolors[keepcolorposition].hue;
  uint8_t harmonics[3]{};
  uint8_t type = hw_random8(5);

  switch (type) {
    case 0:  // analogous
      harmonics[0] = basehue + hw_random8(30, 50);
      harmonics[1] = basehue + hw_random8(10, 30);
      harmonics[2] = basehue - hw_random8(10, 30);
      break;
    case 1:  // triadic
      harmonics[0] = basehue + 113 + hw_random8(15);
      harmonics[1] = basehue + 233 + hw_random8(15);
      harmonics[2] = basehue - 7 + hw_random8(15);
      break;
    case 2:  // split complementary
      harmonics[0] = basehue + 145 + hw_random8(10);
      harmonics[1] = basehue + 205 + hw_random8(10);
      harmonics[2] = basehue - 5 + hw_random8(10);
      break;
    case 3:  // square
      harmonics[0] = basehue + 85 + hw_random8(10);
      harmonics[1] = basehue + 175 + hw_random8(10);
      harmonics[2] = basehue + 265 + hw_random8(10);
      break;
    default:  // tetradic
      harmonics[0] = basehue + 80 + hw_random8(20);
      harmonics[1] = basehue + 170 + hw_random8(20);
      harmonics[2] = basehue - 15 + hw_random8(30);
      break;
  }

  if (hw_random8() < 128) {
    for (int i = 2; i > 0; i--)
      std::swap(harmonics[i], harmonics[hw_random8(i + 1) % 3]);
  }

  int j = 0;
  for (int i = 0; i < 4; i++) {
    if (i == static_cast<int>(keepcolorposition))
      continue;
    palettecolors[i].hue = harmonics[j];
    j++;
  }

  bool makepastelpalette = hw_random8() < 25;

  CRGB rgb_palette_colors[4];
  for (int i = 0; i < 4; i++) {
    if (makepastelpalette && palettecolors[i].saturation > 180)
      palettecolors[i].saturation -= 160;
    rgb_palette_colors[i] = CRGB(palettecolors[i]);
  }

  return CRGBPalette16(rgb_palette_colors[0], rgb_palette_colors[1], rgb_palette_colors[2], rgb_palette_colors[3]);
}

void load_palette(CRGBPalette16 &target, uint8_t pal, const uint32_t colors[3], const CRGBPalette16 &random_palette,
                  uint8_t default_palette) {
  /* WLED FX_fcn.cpp:234. Palette 0 is not a palette: it is "whatever this
   * effect declared", which setMode worked out when the effect was selected.
   * It falls back to Party, which is what `default_palette` holds when the
   * metadata declares nothing. Note that an effect reading a colour through
   * color_from_palette() never gets here at palette 0: upstream returns the
   * segment colour instead, and so does this port. */
  if (pal == 0)
    pal = default_palette;
  const size_t fixed_count = DYNAMIC_PALETTE_COUNT + FASTLED_PALETTE_COUNT + GRADIENT_PALETTE_COUNT;
  if (pal >= fixed_count) {
    // A custom palette that is set; anything else past the fixed ones is Party,
    // as on WLED (FX_fcn.cpp:237).
    const int slot = custom_slot_for_id(pal);
    if (slot >= 0) {
      target = custom_palettes[slot];
      return;
    }
    pal = 0;
  }
  switch (pal) {
    case 0:
      target = *FASTLED_PALETTES[0];  // Party, WLED's fallback default
      break;
    case 1:
      target = random_palette;
      break;
    case 2: {
      CRGB prim = colors[0];
      target = CRGBPalette16(prim);
      break;
    }
    case 3: {
      CRGB prim = colors[0];
      CRGB sec = colors[1];
      target = CRGBPalette16(prim, prim, sec, sec);
      break;
    }
    case 4: {
      CRGB prim = colors[0];
      CRGB sec = colors[1];
      CRGB ter = colors[2];
      target = CRGBPalette16(ter, sec, prim);
      break;
    }
    case 5: {
      CRGB prim = colors[0];
      CRGB sec = colors[1];
      if (colors[2]) {
        CRGB ter = colors[2];
        target = CRGBPalette16(prim, prim, prim, prim, prim, sec, sec, sec, sec, sec, ter, ter, ter, ter, ter, prim);
      } else {
        target = CRGBPalette16(prim, prim, prim, prim, prim, prim, prim, prim, sec, sec, sec, sec, sec, sec, sec, sec);
      }
      break;
    }
    default:
      if (pal < DYNAMIC_PALETTE_COUNT + FASTLED_PALETTE_COUNT) {
        target = *FASTLED_PALETTES[pal - DYNAMIC_PALETTE_COUNT];
      } else {
        target = GRADIENT_PALETTES[pal - (DYNAMIC_PALETTE_COUNT + FASTLED_PALETTE_COUNT)];
      }
      break;
  }
}

void RandomPalette::step(uint32_t now, uint16_t frame_time_ms) {
  /* WLED FX_fcn.cpp:435, Segment::handleRandomPalette.
   *
   * `randomPaletteChangeTime` is 5 seconds (wled00/wled.h:613) and
   * `transitionDelay` is 750 ms (wled00/wled.h:609). The port has no segment
   * transitions, but the transition time is the only thing upstream uses here
   * and it is not used as a transition: it is the window the blend has to
   * finish inside. Upstream works out how many frames fit in that window and
   * runs enough 48-step blends per frame to cover all 255 of them, then stops
   * until the next change. Blending once a frame instead, which is what this
   * did, needs about 5.9 s at a 23 ms frame and so never reaches the palette
   * it is heading for before the next one is drawn: "* Random Cycle" came out
   * as a permanent half-blended drift rather than upstream's sequence of
   * whole harmonic palettes. */
  constexpr uint32_t change_interval_ms = 5000;
  constexpr uint32_t transition_ms = 750;

  if (!this->started_) {
    this->current_ = generate_random_palette();
    this->target_ = generate_random_palette();
    this->last_change_ = now;
    this->next_blend_ = now;
    this->started_ = true;
    return;
  }
  if (now - this->last_change_ > change_interval_ms) {
    this->target_ = generate_harmonic_random_palette(this->current_);
    this->last_change_ = now;
    this->next_blend_ = now;
  }

  const uint32_t frame_time = frame_time_ms > 0 ? frame_time_ms : 1;
  // Not yet time, or past the window and already arrived. Both measured from
  // the time they start, so they survive the millis() wrap (WLED #5922 made
  // upstream's version wrap-safe the same way).
  if (static_cast<int32_t>(now - this->next_blend_) < 0 ||
      now - this->last_change_ > transition_ms + 2 * frame_time)
    return;
  const uint32_t transition_frames = frame_time > transition_ms ? 1 : transition_ms / frame_time;
  const uint32_t blends = transition_frames > 255 ? 1 : (255 + (transition_frames >> 1)) / transition_frames;
  for (uint32_t i = 0; i < blends; i++)
    nblendPaletteTowardPalette(this->current_, this->target_, 48);
  this->next_blend_ = now + (transition_frames >> 8) * frame_time;
}

}  // namespace wled_fx
}  // namespace esphome
