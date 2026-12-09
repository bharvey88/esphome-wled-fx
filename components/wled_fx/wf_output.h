#pragma once

/* The last stage of a frame on its way out of the engine: the output table and
 * the conversion of the 32 bit canvas into the 16 bit RGB565 words a display
 * driver or an LVGL canvas takes.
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
 * `BPP` bytes a pixel, `out_stride` bytes from one row to the next. `pack`
 * converts one canvas pixel and writes its BPP bytes. Each canvas pixel is
 * converted once per block row and copied across the block, and the first
 * output row of a block is copied to the rest of it, so the per-pixel cost
 * stays one conversion per canvas pixel per block row, not one per output
 * pixel. Bytes past `out_w` in a padded row are left alone. */
template<size_t BPP, typename Pack>
inline void canvas_to_scaled(const uint32_t *in, int canvas_w, int canvas_h, int scale, bool mirror_x, bool mirror_y,
                             uint8_t *out, int out_w, int out_h, size_t out_stride, Pack pack) {
  const int logical_w = scaled_length(out_w, scale);
  const int logical_h = scaled_length(out_h, scale);
  const size_t row_bytes = static_cast<size_t>(out_w) * BPP;
  for (int ly = 0; ly < logical_h; ly++) {
    const int y0 = ly * scale;
    const uint32_t *src = in + static_cast<size_t>(mirrored_source(ly, logical_h, canvas_h, mirror_y)) * canvas_w;
    uint8_t *row = out + static_cast<size_t>(y0) * out_stride;
    int x = 0;
    for (int lx = 0; lx < logical_w; lx++) {
      uint8_t px[BPP];
      pack(src[mirrored_source(lx, logical_w, canvas_w, mirror_x)], px);
      for (int k = 0; k < scale && x < out_w; k++, x++) {
        for (size_t b = 0; b < BPP; b++)
          row[static_cast<size_t>(x) * BPP + b] = px[b];
      }
    }
    for (int k = 1; k < scale && y0 + k < out_h; k++)
      memcpy(out + static_cast<size_t>(y0 + k) * out_stride, row, row_bytes);
  }
}

// The RGB565 form, native uint16_t words as canvas_to_rgb565() writes them.
inline void canvas_to_rgb565_scaled(const uint32_t *in, int canvas_w, int canvas_h, int scale, bool mirror_x,
                                    bool mirror_y, uint16_t *out, int out_w, int out_h, size_t out_stride,
                                    const uint8_t lut[256]) {
  canvas_to_scaled<2>(in, canvas_w, canvas_h, scale, mirror_x, mirror_y, reinterpret_cast<uint8_t *>(out), out_w,
                      out_h, out_stride * sizeof(uint16_t), [lut](uint32_t c, uint8_t *dst) {
                        const uint16_t v = to_rgb565(c, lut);
                        memcpy(dst, &v, sizeof(v));
                      });
}

}  // namespace wled_fx
}  // namespace esphome
