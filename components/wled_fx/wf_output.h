#pragma once

/* The last stage of a frame on its way out of the engine: the output table and
 * the conversion of the 32 bit canvas into the 16 bit RGB565 words a display
 * driver or an LVGL canvas takes.
 *
 * Framework free, so the host tests run exactly the code the firmware runs.
 * Original work for this repository; nothing here comes from WLED. */

#include <cstddef>
#include <cstdint>

namespace esphome {
namespace wled_fx {

/* One channel scaled by a brightness, where 255 leaves it alone and 0 turns it
 * off. (v * (b + 1)) >> 8 is the scaling the display front end has always used
 * for the master brightness, so a frame at 255 is byte for byte what it was. */
inline uint8_t scale_channel(uint8_t value, uint8_t brightness) {
  return static_cast<uint8_t>((static_cast<uint16_t>(value) * (brightness + 1)) >> 8);
}

/* The table every pixel goes through: gamma first, then the master brightness,
 * then the cap, each a plain linear scale of what the stage before it produced.
 * Rebuilt only when one of the two brightnesses moves, never per frame, so the
 * per-pixel cost is three lookups whatever the settings are. */
inline void build_output_lut(const uint8_t gamma_lut[256], uint8_t brightness, uint8_t max_brightness,
                             uint8_t out[256]) {
  for (int i = 0; i < 256; i++) {
    uint8_t v = gamma_lut[i];
    if (brightness != 255)
      v = scale_channel(v, brightness);
    if (max_brightness != 255)
      v = scale_channel(v, max_brightness);
    out[i] = v;
  }
}

/* One 0x00RRGGBB pixel through the table, packed as RGB565 (red in the top five
 * bits). The three 8 bit channels out of the table are added to `sum`, which is
 * what the power estimate is made of. */
inline uint16_t to_rgb565(uint32_t c, const uint8_t lut[256], uint32_t &sum) {
  const uint16_t r = lut[(c >> 16) & 0xFF];
  const uint16_t g = lut[(c >> 8) & 0xFF];
  const uint16_t b = lut[c & 0xFF];
  sum += r + g + b;
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

/* The 4x4 Bayer matrix: 0 to 15 once each, placed so that thresholds close in
 * value sit as far apart as the tile allows. */
constexpr uint8_t BAYER4[4][4] = {
    {0, 8, 2, 10},
    {12, 4, 14, 6},
    {3, 11, 1, 9},
    {15, 7, 13, 5},
};

/* The same pixel with an ordered dither. Before the low bits are dropped, the
 * pixel's threshold from BAYER4 is added, scaled to the step being dropped: 0
 * to 7 for the five bit channels, 0 to 3 for green. Over a 4x4 tile every
 * offset comes up equally often, so the tile's average five or six bit value
 * is the eight bit value divided by the step. A red of 3, which truncation
 * turns into black, lights 6 of the 16 pixels instead. A channel that reaches
 * 32 (green 64) at the top of the range is pulled back to 31 (63). */
inline uint16_t to_rgb565_dither(uint32_t c, const uint8_t lut[256], uint8_t threshold, uint32_t &sum) {
  const uint8_t d5 = threshold >> 1;
  const uint8_t d6 = threshold >> 2;
  const uint16_t r8 = lut[(c >> 16) & 0xFF];
  const uint16_t g8 = lut[(c >> 8) & 0xFF];
  const uint16_t b8 = lut[c & 0xFF];
  sum += r8 + g8 + b8;
  uint16_t r = static_cast<uint16_t>(r8 + d5) >> 3;
  uint16_t g = static_cast<uint16_t>(g8 + d6) >> 2;
  uint16_t b = static_cast<uint16_t>(b8 + d5) >> 3;
  r -= r >> 5;
  g -= g >> 6;
  b -= b >> 5;
  return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

/* A whole canvas into RGB565 words, `out_stride` words from the start of one
 * row to the start of the next. Native uint16_t, so the bytes land little-endian
 * on every ESP32, which is what LVGL's LV_COLOR_FORMAT_RGB565 means. Words past
 * `width` in a padded row are left alone. With `dither` the threshold is picked
 * by the output pixel's own x and y, so the pattern stays fixed to the panel.
 * Returns the sum of every 8 bit channel out of the table, before the low bits
 * are dropped, which is what the power estimate below is made of. */
inline uint32_t canvas_to_rgb565(const uint32_t *in, int width, int height, uint16_t *out, size_t out_stride,
                                 const uint8_t lut[256], bool dither = false) {
  uint32_t sum = 0;
  if (!dither) {
    for (int y = 0; y < height; y++) {
      uint16_t *row = out + static_cast<size_t>(y) * out_stride;
      for (int x = 0; x < width; x++)
        row[x] = to_rgb565(*in++, lut, sum);
    }
    return sum;
  }
  for (int y = 0; y < height; y++) {
    uint16_t *row = out + static_cast<size_t>(y) * out_stride;
    const uint8_t *thresholds = BAYER4[y & 3];
    for (int x = 0; x < width; x++)
      row[x] = to_rgb565_dither(*in++, lut, thresholds[x & 3], sum);
  }
  return sum;
}

/* --- the frame's power -------------------------------------------------------
 *
 * A LED's current follows the share of time it is on, which is its channel
 * value once the output table has applied gamma and brightness, so the sum of
 * all channels over a frame against what full white would give (three times
 * 255 a pixel) is the frame's drive as a fraction of the most the panel can
 * draw. WLED's automatic brightness limiter estimates current the same way, from
 * the channel sum (BusDigital::setPixelColor() and estimateCurrent() in
 * wled00/bus_manager.cpp). The 32 bit sum holds full white up to 5.6 million
 * pixels. */
inline uint32_t full_white_sum(int width, int height) {
  return 765u * static_cast<uint32_t>(width) * static_cast<uint32_t>(height);
}

/* The brightness that brings a frame whose channels sum to `sum` under `limit`,
 * as WLED's limiter works it out (BusManager::applyABL()): limit * 255 / sum,
 * plus one so a limit too low for the frame still shows something. 255, no
 * change, when the frame is already within the limit. */
inline uint8_t power_cap_brightness(uint32_t sum, uint32_t limit) {
  if (sum <= limit)
    return 255;
  const uint32_t bri = static_cast<uint32_t>((static_cast<uint64_t>(limit) * 255u) / sum) + 1u;
  return static_cast<uint8_t>(bri > 255u ? 255u : bri);
}

/* One pixel of a crossfade: `from` weighted 256 - mix and `to` weighted mix,
 * out of 256, on all four channels, white included. Two channels at a time in
 * 16 bit lanes, which cannot carry into each other: each lane's sum is at most
 * 255 * 256. mix 128 is the two averaged, rounded down. */
inline uint32_t crossfade_pixel(uint32_t from, uint32_t to, uint16_t mix) {
  const uint32_t keep = 256u - mix;
  const uint32_t rb = (((from & 0x00FF00FFu) * keep + (to & 0x00FF00FFu) * mix) >> 8) & 0x00FF00FFu;
  const uint32_t wg = ((((from >> 8) & 0x00FF00FFu) * keep + ((to >> 8) & 0x00FF00FFu) * mix) >> 8) & 0x00FF00FFu;
  return rb | (wg << 8);
}

/* canvas_to_rgb565() of a crossfade: each pixel of `in` blended with the one
 * at the same place in `from` first, then converted, dithered and summed
 * exactly as the plain call does. A separate loop, so a frame with no
 * crossfade runs the plain one. */
inline uint32_t canvas_to_rgb565(const uint32_t *in, const uint32_t *from, uint16_t mix, int width, int height,
                                 uint16_t *out, size_t out_stride, const uint8_t lut[256], bool dither = false) {
  if (from == nullptr)
    return canvas_to_rgb565(in, width, height, out, out_stride, lut, dither);
  uint32_t sum = 0;
  for (int y = 0; y < height; y++) {
    uint16_t *row = out + static_cast<size_t>(y) * out_stride;
    const uint8_t *thresholds = BAYER4[y & 3];
    for (int x = 0; x < width; x++) {
      const uint32_t c = crossfade_pixel(*from++, *in++, mix);
      row[x] = dither ? to_rgb565_dither(c, lut, thresholds[x & 3], sum) : to_rgb565(c, lut, sum);
    }
  }
  return sum;
}

}  // namespace wled_fx
}  // namespace esphome
