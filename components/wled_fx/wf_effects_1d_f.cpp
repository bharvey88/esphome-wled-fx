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

#include <cctype>

#include "wf_effects.h"

// Whole-file guard: with an allow-list that selects nothing from this group, the
// translation unit compiles to nothing at all.
#define WLED_FX_GROUP_1D_F (WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_XMAS_TWINKLE || WLED_FX_FX_MORSE_CODE)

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

#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_MORSE_CODE
/*
 *  Morse Code by Bob Loeffler (#5252) - size optimized and extended by @dedehai
 *  Adapted from code by automaticaddison.com and optimized using claude.ai
 */

// Bit manipulation, macros upstream
inline void SET_BIT8(uint8_t *arr, unsigned i) { arr[i >> 3] |= (1 << (i & 7)); }
inline bool GET_BIT8(const uint8_t *arr, unsigned i) { return (arr[i >> 3] & (1 << (i & 7))) != 0; }

// Morse lookup as a binary tree: the index in the char array is the morse code (0 = dot, 1 = dash) with a leading "1"
// for example the second char is 'E' at index 2 (binary 10), discard the "1" -> 0 (dot)
// Finding the Morse code for a character can be done by finding the index using strchr()
// Tree structure: the char at index i has its "dot" child at 2i and its "dash" child at 2i+1
const char morseTree[] =
    "  ETIANMSURWDKGO" "HVF L PJBXCYZQ  " "54 3   2& +    1" "6=/   ( 7   8 90"  // note: 16-char block strings are concatenated at compile time
    "            ?   " "     .    @   ' " " -         ! )  " "   ,    :";

constexpr uint16_t MORSE_MAX_LEN = 1023;
constexpr uint8_t MORSE_WORD_GAP = 7;  // 7 empty pixels in a row mark the end of a word

struct MorseData {
  uint16_t hash;                           // detects text / option changes
  uint16_t length;                         // pattern length in pixels
  uint8_t words;                           // word count (for color spacing)
  uint8_t bits[(MORSE_MAX_LEN + 7) / 8];  // 1 bit per pixel
};

// Append 'count' pixels (lit or empty) to the pattern
void morse_put(MorseData &m, bool on, uint8_t count) {
  while (count-- && m.length < MORSE_MAX_LEN) {
    if (on)
      SET_BIT8(m.bits, m.length);
    m.length++;
  }
}

// Append one character; idx = index of the character in morseTree
void morse_addchar(MorseData &m, uint8_t idx) {
  uint8_t bit = 0x40;
  while (!(idx & bit))
    bit >>= 1;           // skip to the leading 1 (marker bit)
  while (bit >>= 1) {    // one pass per dot/dash
    morse_put(m, true, (idx & bit) ? 3 : 1);  // dot = 1 pixel, dash = 3 pixels
    morse_put(m, false, 1);                   // 1 gap between elements
  }
  morse_put(m, false, 2);  // +2 = 3 gaps between letters
}

void mode_morsecode(Segment &seg) {
  const unsigned seg_len = seg.length();
  if (seg_len < 1)
    FX_FALLBACK_STATIC;
  if (!seg.allocate_data(sizeof(MorseData)))
    FX_FALLBACK_STATIC;
  MorseData *m = reinterpret_cast<MorseData *>(seg.data);

  // Get the text to display
  const char *text = seg.text != nullptr && *seg.text ? seg.text : "I Love WLED!";

  // 16-bit hash of text + option flags decides whether to rebuild the pattern
  uint16_t hash = seg.check2 | (seg.check3 << 1);
  for (const char *c = text; *c; c++)
    hash = hash * 33 + *c;

  // ---- Build the pattern (first call, or text/options changed) ----
  if (seg.call == 0 || hash != m->hash) {
    m->hash = hash;
    m->length = 0;
    memset(m->bits, 0, sizeof(m->bits));
    uint8_t words = 1;

    for (const char *c = text; *c && m->length <= MORSE_MAX_LEN - 24; c++) {
      // Through unsigned char: a UTF-8 byte is negative as a char, which <cctype> does not take.
      const int ch = toupper(static_cast<unsigned char>(*c));
      if (ch == ' ') {  // 3 gaps after the letter + 4 = 7 between words
        words++;
        morse_put(*m, false, 4);
        continue;
      }
      if (!isalnum(ch) && !seg.check2)
        continue;  // punctuation is optional
      uint8_t idx = 0;
      for (uint8_t i = 2; i < sizeof(morseTree) - 1; i++) {
        if (morseTree[i] == ch) {
          idx = i;
          break;
        }
      }
      if (!idx)
        continue;  // skip characters not in the morseTree
      morse_addchar(*m, idx);
    }

    if (seg.check3)
      morse_addchar(*m, 42);                   // end of message ".-.-."
    morse_put(*m, false, MORSE_WORD_GAP + 4);  // double word gap at end of message
    m->words = words;
    seg.aux0 = 0;  // restart
  }

  // Timing: advance one step per tick
  uint32_t it = seg.now / (50 + (255 - seg.speed) * 3);
  if (seg.step != it) {
    seg.aux0++;
    seg.step = it;
  }

  const uint16_t length = m->length;           // length of the Morse code pattern in pixels
  const uint16_t scroll = seg.aux0 % length;   // pattern index currently shown on pixel 0
  const uint8_t wordSpacing = 255 / m->words;  // spread word colors evenly
  const uint8_t hueStep = seg.custom3;         // hue change per pixel, 0 = color by word
  const bool useWheel = seg.palette > 0;       // otherwise use the selected palette

  // Flash mode: whole strip blinks the message
  if (seg.check1) {
    for (unsigned i = 0; i < seg_len; i++) {
      uint8_t colorPos;
      colorPos = i * hueStep;
      bool lightUp = GET_BIT8(m->bits, seg.aux0 % length);
      seg.set_pixel_color(i, lightUp ? seg.color_wheel(colorPos) : BLACK);
    }
    return;
  }
  // Scroll mode: paint the message onto the strip with scrolling
  seg.fill(BLACK);
  int word = 0;
  int emptyRun = 0;

  for (uint16_t index = 0; index < length; index++) {
    if (!GET_BIT8(m->bits, index)) {
      emptyRun++;
      if (emptyRun == MORSE_WORD_GAP)
        word++;  // word gap detected, count word (for coloring below)
      continue;  // skip non-lit pixels
    }
    emptyRun = 0;

    // Scrolling means pattern index N is shown on pixel (N - scroll), wrapped around.
    // If the strip is longer than the pattern, the pattern repeats every 'length' pixels.
    int firstPixel = (index + length - scroll) % length;

    for (unsigned pixel = firstPixel; pixel < seg_len; pixel += length) {
      uint8_t colorPos;

      if (hueStep == 0) {  // color by word: each word gets its own color
        colorPos = word * wordSpacing;
        if (useWheel)
          colorPos += seg.aux0 / 4;  // slowly cycle the hue
      } else {                       // gradient along the strip, hueStep per pixel
        colorPos = pixel * hueStep;
        if (useWheel)
          colorPos += seg.aux0;  // cycle the hue as it scrolls
      }

      seg.set_pixel_color(pixel, seg.color_wheel(colorPos));  // uses HSV color if pal=0, use palette otherwise
    }
  }
}
#endif

const EffectInfo ENTRIES[] = {
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_XMAS_TWINKLE
    {"Xmas Twinkle@!,Density,Duty Cycle,Pattern,Glow,Random;;!;01;m12=0,c1=43,c2=255,c3=0", mode_XmasTwinkle},
#endif
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_MORSE_CODE
    {"Morse Code@!,,,,Color,Flash,Punctuation,EndOfMessage;;!;1;sx=192,c3=0,o2=1", mode_morsecode},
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
