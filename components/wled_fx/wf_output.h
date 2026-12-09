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

// One 0x00RRGGBB pixel through the table, packed as RGB565 (red in the top five bits).
inline uint16_t to_rgb565(uint32_t c, const uint8_t lut[256]) {
  const uint16_t r = lut[(c >> 16) & 0xFF];
  const uint16_t g = lut[(c >> 8) & 0xFF];
  const uint16_t b = lut[c & 0xFF];
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

/* A whole canvas into RGB565 words, `out_stride` words from the start of one
 * row to the start of the next. Native uint16_t, so the bytes land little-endian
 * on every ESP32, which is what LVGL's LV_COLOR_FORMAT_RGB565 means. Words past
 * `width` in a padded row are left alone. */
inline void canvas_to_rgb565(const uint32_t *in, int width, int height, uint16_t *out, size_t out_stride,
                             const uint8_t lut[256]) {
  for (int y = 0; y < height; y++) {
    uint16_t *row = out + static_cast<size_t>(y) * out_stride;
    for (int x = 0; x < width; x++)
      row[x] = to_rgb565(*in++, lut);
  }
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
 * at the same place in `from` first. A separate loop, so a frame with no
 * crossfade pays nothing for it. */
inline void canvas_to_rgb565(const uint32_t *in, const uint32_t *from, uint16_t mix, int width, int height,
                             uint16_t *out, size_t out_stride, const uint8_t lut[256]) {
  if (from == nullptr) {
    canvas_to_rgb565(in, width, height, out, out_stride, lut);
    return;
  }
  for (int y = 0; y < height; y++) {
    uint16_t *row = out + static_cast<size_t>(y) * out_stride;
    for (int x = 0; x < width; x++)
      row[x] = to_rgb565(crossfade_pixel(*from++, *in++, mix), lut);
  }
}

}  // namespace wled_fx
}  // namespace esphome
