#pragma once

/* The last stage of a frame on its way out of the engine: the output table and
 * the conversion of the 32 bit canvas into the 16 bit RGB565 words a display
 * driver or an LVGL canvas takes, and the place of each pixel on a matrix the
 * light front end drives as one strip.
 *
 * Framework free, so the host tests run exactly the code the firmware runs.
 * Original work for this repository; nothing here comes from WLED. */

#include <cstddef>
#include <cstdint>
#include <cstring>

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
 * per-pixel cost is three lookups whatever the settings are. A null
 * `gamma_lut` is gamma 1.0, the identity. */
inline void build_output_lut(const uint8_t gamma_lut[256], uint8_t brightness, uint8_t max_brightness,
                             uint8_t out[256]) {
  for (int i = 0; i < 256; i++) {
    uint8_t v = gamma_lut != nullptr ? gamma_lut[i] : static_cast<uint8_t>(i);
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

/* --- render scale and mirror ----------------------------------------------
 *
 * With `render_scale: s` the engine renders a canvas s times smaller each way
 * and every canvas pixel becomes an s x s block on the output, which is WLED's
 * segment grouping applied at the output instead of inside every effect. With
 * `mirror:` the engine renders half the width, half the height or both, and
 * the other half of the output is that half reflected, the way WLED's segment
 * mirror reflects rather than repeats.
 *
 * Scale first, then mirror: the output divides into a grid of s x s blocks,
 * `logical` blocks across, and the canvas covers the first half of that grid
 * when it is mirrored. An output side that does not divide by s gets a last
 * block cut short; a grid with an odd number of blocks puts its middle block on
 * the canvas and mirrors the rest around it. */

// Blocks across (or down) an output `out` pixels long at scale `scale`.
inline int scaled_length(int out, int scale) { return (out + scale - 1) / scale; }

// The canvas side that covers `out` output pixels at this scale and mirror.
inline int render_length(int out, int scale, bool mirror) {
  const int logical = scaled_length(out, scale);
  return mirror ? (logical + 1) / 2 : logical;
}

/* The canvas column (or row) block `l` of `logical` reads. Past the end of a
 * mirrored canvas it walks back from the far edge: with 64 blocks and a 32
 * pixel canvas, block 32 reads 31 and block 63 reads 0. */
inline int mirrored_source(int l, int logical, int canvas, bool mirror) {
  return (mirror && l >= canvas) ? logical - 1 - l : l;
}

/* The canvas, `canvas_w` x `canvas_h`, onto an `out_w` x `out_h` output of
 * `BPP` bytes a pixel, `out_stride` bytes from one row to the next. `from` and
 * `mix` are a crossfade, as in canvas_to_rgb565(): each canvas pixel is blended
 * with the outgoing effect's first, null for none. `pack(c, dst, x, y)`
 * converts one pixel for output position x, y, writes its BPP bytes and
 * returns the sum of its three channels out of the output table.
 *
 * With `per_pixel` false each canvas pixel is converted once per block row and
 * copied across the block, and the first output row of a block is copied to
 * the rest of it, so the cost is one conversion per canvas pixel per block
 * row. A pixel that depends on its output position, as the dither does, needs
 * `per_pixel` true: every output pixel is converted, still from one blended
 * canvas pixel per block. Either way the return is the channel sum over every
 * output pixel written, which is what the power estimate is made of. Bytes
 * past `out_w` in a padded row are left alone. */
template<size_t BPP, typename Pack>
inline uint32_t canvas_to_scaled(const uint32_t *in, const uint32_t *from, uint16_t mix, int canvas_w, int canvas_h,
                                 int scale, bool mirror_x, bool mirror_y, uint8_t *out, int out_w, int out_h,
                                 size_t out_stride, bool per_pixel, Pack pack) {
  const int logical_w = scaled_length(out_w, scale);
  const int logical_h = scaled_length(out_h, scale);
  const size_t row_bytes = static_cast<size_t>(out_w) * BPP;
  uint32_t sum = 0;
  for (int ly = 0; ly < logical_h; ly++) {
    const int y0 = ly * scale;
    const int rows = (out_h - y0) < scale ? (out_h - y0) : scale;
    const size_t src_row = static_cast<size_t>(mirrored_source(ly, logical_h, canvas_h, mirror_y)) * canvas_w;
    const uint32_t *src = in + src_row;
    const uint32_t *src_from = from != nullptr ? from + src_row : nullptr;
    for (int k = 0; k < (per_pixel ? rows : 1); k++) {
      const int y = y0 + k;
      uint8_t *row = out + static_cast<size_t>(y) * out_stride;
      int x = 0;
      for (int lx = 0; lx < logical_w; lx++) {
        const int sx = mirrored_source(lx, logical_w, canvas_w, mirror_x);
        const uint32_t c = src_from != nullptr ? crossfade_pixel(src_from[sx], src[sx], mix) : src[sx];
        if (per_pixel) {
          for (int j = 0; j < scale && x < out_w; j++, x++)
            sum += pack(c, row + static_cast<size_t>(x) * BPP, x, y);
          continue;
        }
        uint8_t px[BPP];
        const uint32_t channels = pack(c, px, x, y);
        const int x0 = x;
        for (int j = 0; j < scale && x < out_w; j++, x++) {
          for (size_t b = 0; b < BPP; b++)
            row[static_cast<size_t>(x) * BPP + b] = px[b];
        }
        sum += channels * static_cast<uint32_t>((x - x0) * rows);
      }
    }
    if (!per_pixel) {
      uint8_t *row = out + static_cast<size_t>(y0) * out_stride;
      for (int k = 1; k < rows; k++)
        memcpy(out + static_cast<size_t>(y0 + k) * out_stride, row, row_bytes);
    }
  }
  return sum;
}

/* The RGB565 form, native uint16_t words as canvas_to_rgb565() writes them,
 * dithered by output position when `dither` is set. Returns the channel sum
 * over every output pixel. */
inline uint32_t canvas_to_rgb565_scaled(const uint32_t *in, const uint32_t *from, uint16_t mix, int canvas_w,
                                        int canvas_h, int scale, bool mirror_x, bool mirror_y, uint16_t *out,
                                        int out_w, int out_h, size_t out_stride, const uint8_t lut[256],
                                        bool dither = false) {
  uint8_t *const bytes = reinterpret_cast<uint8_t *>(out);
  const size_t stride_bytes = out_stride * sizeof(uint16_t);
  if (dither) {
    return canvas_to_scaled<2>(in, from, mix, canvas_w, canvas_h, scale, mirror_x, mirror_y, bytes, out_w, out_h,
                               stride_bytes, true, [lut](uint32_t c, uint8_t *dst, int x, int y) -> uint32_t {
                                 uint32_t channels = 0;
                                 const uint16_t v = to_rgb565_dither(c, lut, BAYER4[y & 3][x & 3], channels);
                                 memcpy(dst, &v, sizeof(v));
                                 return channels;
                               });
  }
  return canvas_to_scaled<2>(in, from, mix, canvas_w, canvas_h, scale, mirror_x, mirror_y, bytes, out_w, out_h,
                             stride_bytes, false, [lut](uint32_t c, uint8_t *dst, int, int) -> uint32_t {
                               uint32_t channels = 0;
                               const uint16_t v = to_rgb565(c, lut, channels);
                               memcpy(dst, &v, sizeof(v));
                               return channels;
                             });
}

/* --- matrix wiring ---------------------------------------------------------
 *
 * Where canvas pixel (x, y) sits on a matrix wired as one strip, for the light
 * front end. The canvas is width x height with (0, 0) at the top left, as the
 * picture is seen from the front. With no transform the first LED is at the top
 * left and the strip runs along the rows, which is what the light front end has
 * always done. The transform gives the other seven ways to wire it:
 *
 *   swap_xy   the strip runs along the columns instead of the rows
 *   mirror_x  the first LED is on the right
 *   mirror_y  the first LED is at the bottom
 *
 * and serpentine turns every other row (or column) round, so the strip snakes.
 * Together they say what WLED's 2D panel settings say ("vertical", "start at
 * the right", "start at the bottom", "serpentine"); the corner names a corner
 * of the picture whichever way the strip runs. */
inline int32_t matrix_index(int x, int y, int width, int height, bool serpentine, bool swap_xy, bool mirror_x,
                            bool mirror_y) {
  const int px = mirror_x ? width - 1 - x : x;
  const int py = mirror_y ? height - 1 - y : y;
  // One line of LEDs is a row, or a column with swap_xy.
  const int line = swap_xy ? px : py;
  const int length = swap_xy ? height : width;
  int along = swap_xy ? py : px;
  if (serpentine && (line & 1))
    along = length - 1 - along;
  return static_cast<int32_t>(line) * length + along;
}

}  // namespace wled_fx
}  // namespace esphome
