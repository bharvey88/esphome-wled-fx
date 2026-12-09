// Tests for the output stage (wf_output.h and WledFxDisplay::write_frame_()):
// the ordered dither on the way into RGB565.
//
// Expected values do not come from the code under test:
//   - the gamma 2.2 values are worked out from WLED's formula,
//     255 * (v / 255)^2.2 + 0.5 truncated (wled00/colors.cpp), in the comments
//     next to each one;
//   - the 4x4 Bayer matrix is built here from its recursive definition and a
//     second converter written out in this file packs with it;
//   - the share of lit pixels in a tile follows from counting the offsets by
//     hand, and the tile sums from Hermite's identity,
//     sum over d = 0..n-1 of floor((v + d) / n) = v.
//
// WledFxDisplay is built for real, from wled_fx.cpp with USE_DISPLAY, against
// the stubs in esphome_stub/, as in lifecycle_test.cpp.
//
// Exit status is the number of failures.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "wf_output.h"
#include "wled_fx.h"

namespace esphome {
Application App;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
namespace {
uint32_t now_ms = 0;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
}  // namespace
uint32_t millis() { return now_ms; }
uint32_t micros() { return now_ms * 1000u; }
}  // namespace esphome

namespace fx = esphome::wled_fx::api;
using esphome::App;
using esphome::now_ms;
using esphome::wled_fx::Engine;
using esphome::wled_fx::OutputFormat;
using esphome::wled_fx::WledFxDisplay;
namespace wf = esphome::wled_fx;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

std::string num(long v) { return std::to_string(v); }

/* The 4x4 Bayer matrix from its definition, M1 = [0] and
 * M2n = [[4M, 4M + 2], [4M + 3, 4M + 1]], not copied from the component. */
struct Bayer {
  int m[4][4];
  Bayer() {
    const int m2[2][2] = {{0, 2}, {3, 1}};
    for (int y = 0; y < 4; y++)
      for (int x = 0; x < 4; x++)
        this->m[y][x] = 4 * m2[y & 1][x & 1] + m2[y >> 1][x >> 1];
  }
};
const Bayer BAYER;

/* The dithered converter written out again: add the threshold scaled to the
 * step (16 thresholds over a step of 8 is a half, over 4 a quarter), drop the
 * low bits, keep the top value from wrapping. */
uint16_t ref_dither(unsigned r, unsigned g, unsigned b, int x, int y) {
  const unsigned t = static_cast<unsigned>(BAYER.m[y & 3][x & 3]);
  unsigned r5 = (r + t / 2) / 8, g6 = (g + t / 4) / 4, b5 = (b + t / 2) / 8;
  if (r5 > 31)
    r5 = 31;
  if (g6 > 63)
    g6 = 63;
  if (b5 > 31)
    b5 = 31;
  return static_cast<uint16_t>((r5 << 11) | (g6 << 5) | b5);
}
uint16_t ref_plain(unsigned r, unsigned g, unsigned b) {
  return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

unsigned r5(uint16_t w) { return w >> 11; }
unsigned g6(uint16_t w) { return (w >> 5) & 0x3F; }
unsigned b5(uint16_t w) { return w & 0x1F; }

void identity(uint8_t lut[256]) {
  for (int i = 0; i < 256; i++)
    lut[i] = static_cast<uint8_t>(i);
}

void test_matrix() {
  printf("BAYER4 is the 4x4 Bayer matrix\n");
  bool same = true;
  bool each_once = true;
  int seen[16] = {};
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 4; x++) {
      same = same && wf::BAYER4[y][x] == BAYER.m[y][x];
      seen[wf::BAYER4[y][x] & 15]++;
    }
  for (int n : seen)
    each_once = each_once && n == 1;
  check(same, "every entry matches M4 built from M2");
  check(each_once, "and holds 0 to 15 once each");
}

/* At gamma 2.2, by hand:
 *   red 51: 255 * (51/255)^2.2 = 7.39, + 0.5 truncates to 7: under the red step of 8
 *   red 52: 255 * (52/255)^2.2 = 7.72, + 0.5 = 8.22, so 8: red 1
 *   green 36: 3.44 + 0.5 = 3.94, so 3: under the green step of 4
 *   green 37: 3.65 + 0.5 = 4.15, so 4: green 1
 * so plain truncation folds red and blue below 52 and green below 37 into black. */
void test_black_threshold() {
  printf("without dither, red and blue under 52 and green under 37 are black at gamma 2.2\n");
  uint8_t lut[256];
  wf::build_output_gamma_lut(2.2f, lut);
  check(lut[51] == 7 && lut[52] == 8 && lut[36] == 3 && lut[37] == 4,
        "the gamma table: 51 -> 7, 52 -> 8, 36 -> 3, 37 -> 4 (read " + num(lut[51]) + ", " + num(lut[52]) + ", " +
            num(lut[36]) + ", " + num(lut[37]) + ")");
  const uint32_t in[4] = {0x330000, 0x340000, 0x002400, 0x002500};
  uint16_t out[4];
  wf::canvas_to_rgb565(in, 4, 1, out, 4, lut, false);
  check(out[0] == 0 && r5(out[1]) == 1 && out[2] == 0 && g6(out[3]) == 1,
        "red 51 is black and 52 lights; green 36 is black and 37 lights");
}

/* A flat canvas of 0x21142E: red 33, green 20, blue 46. At gamma 2.2, by hand:
 *   red 33:   255 * (33/255)^2.2 = 2.84, + 0.5 truncates to 3
 *   green 20: 0.94 + 0.5 truncates to 1
 *   blue 46:  5.89 + 0.5 truncates to 6
 * Every one is under its step, so plain truncation is black everywhere. With
 * the dither a channel lights where value + offset reaches the step:
 *   red   3 + t/2 >= 8, t/2 in 5..7,  t in 10..15: 6 of 16
 *   green 1 + t/4 >= 4, t/4 = 3,      t in 12..15: 4 of 16
 *   blue  6 + t/2 >= 8, t/2 in 2..7,  t in 4..15: 12 of 16
 * and a pixel is lit when any channel is, t in 4..15: 12 of 16. */
void test_flat_dark_canvas(int w, int h) {
  printf("a flat 0x21142E canvas at %dx%d, gamma 2.2\n", w, h);
  uint8_t lut[256];
  wf::build_output_gamma_lut(2.2f, lut);
  std::vector<uint32_t> in(static_cast<size_t>(w) * h, 0x21142E);
  std::vector<uint16_t> out(in.size());
  wf::canvas_to_rgb565(in.data(), w, h, out.data(), static_cast<size_t>(w), lut, false);
  size_t lit = 0;
  for (uint16_t v : out)
    lit += v != 0;
  check(lit == 0, "plain: every pixel black (" + num(static_cast<long>(lit)) + " lit)");

  wf::canvas_to_rgb565(in.data(), w, h, out.data(), static_cast<size_t>(w), lut, true);
  size_t red = 0, green = 0, blue = 0, any = 0;
  bool ones = true;
  for (uint16_t v : out) {
    red += r5(v) != 0;
    green += g6(v) != 0;
    blue += b5(v) != 0;
    any += v != 0;
    ones = ones && r5(v) <= 1 && g6(v) <= 1 && b5(v) <= 1;
  }
  const size_t tiles = in.size() / 16;
  check(red == tiles * 6, "dithered: red lights 6 of 16, " + num(static_cast<long>(tiles * 6)) + " (read " +
                              num(static_cast<long>(red)) + ")");
  check(green == tiles * 4, "green 4 of 16, " + num(static_cast<long>(tiles * 4)) + " (read " +
                                num(static_cast<long>(green)) + ")");
  check(blue == tiles * 12, "blue 12 of 16, " + num(static_cast<long>(tiles * 12)) + " (read " +
                                num(static_cast<long>(blue)) + ")");
  check(any == tiles * 12, "a pixel lit in 12 of 16, " + num(static_cast<long>(tiles * 12)) + " (read " +
                               num(static_cast<long>(any)) + ")");
  check(ones, "and every lit channel is the lowest step, 1");
}

/* Hermite's identity: for each value the offsets 0..7 (0..3 for green) each
 * come up twice (four times) in a tile, so the tile's five bit sum is
 * 2 * sum floor((v + d) / 8) = 2v and the six bit one 4v, wherever nothing
 * reaches the top: v up to 248 for five bits, 252 for six. */
void test_tile_average() {
  printf("over a 4x4 tile the dithered value averages the 8 bit value exactly\n");
  uint8_t lut[256];
  identity(lut);
  bool exact = true;
  int first_bad = -1;
  for (int v = 0; v <= 248; v++) {
    uint32_t in[16];
    uint16_t out[16];
    for (uint32_t &p : in)
      p = (static_cast<uint32_t>(v) << 16) | (static_cast<uint32_t>(v) << 8) | static_cast<uint32_t>(v);
    wf::canvas_to_rgb565(in, 4, 4, out, 4, lut, true);
    unsigned rs = 0, gs = 0, bs = 0;
    for (uint16_t o : out) {
      rs += r5(o);
      gs += g6(o);
      bs += b5(o);
    }
    if (rs != 2u * v || bs != 2u * v || gs != 4u * v) {
      exact = false;
      if (first_bad < 0)
        first_bad = v;
    }
  }
  check(exact, "red and blue sum to 2v and green to 4v for every v from 0 to 248" +
                   (first_bad >= 0 ? " (first wrong at " + num(first_bad) + ")" : std::string()));
  const uint32_t white[16] = {0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF,
                              0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF};
  uint16_t out[16];
  wf::canvas_to_rgb565(white, 4, 4, out, 4, lut, true);
  bool full = true;
  for (uint16_t o : out)
    full = full && o == 0xFFFF;
  check(full, "full white stays 0xFFFF: the top step does not wrap");
}

/* The whole picture against the converter in this file, at a padded stride,
 * so a pattern tied to the canvas index instead of the output pixel, or a
 * write past the row, shows. */
void test_word_for_word(int w, int h) {
  printf("a %dx%d gradient, word for word against the reference, rows padded by 3\n", w, h);
  uint8_t lut[256];
  wf::build_output_gamma_lut(2.2f, lut);
  std::vector<uint32_t> in(static_cast<size_t>(w) * h);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
      in[static_cast<size_t>(y) * w + x] = (static_cast<uint32_t>(x * 7 & 0xFF) << 16) |
                                           (static_cast<uint32_t>(y * 5 & 0xFF) << 8) |
                                           static_cast<uint32_t>((x + y) & 0xFF);
  const size_t stride = static_cast<size_t>(w) + 3;
  std::vector<uint16_t> out(stride * h, 0xABCD);
  wf::canvas_to_rgb565(in.data(), w, h, out.data(), stride, lut, true);
  bool same = true, padding = true;
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      const uint32_t c = in[static_cast<size_t>(y) * w + x];
      same = same && out[y * stride + x] == ref_dither(lut[(c >> 16) & 0xFF], lut[(c >> 8) & 0xFF], lut[c & 0xFF], x, y);
    }
    for (size_t x = w; x < stride; x++)
      padding = padding && out[y * stride + x] == 0xABCD;
  }
  check(same, "every word matches");
  check(padding, "and the padding is untouched");
}

/* Keeps the last RGB565 frame. */
class Panel : public esphome::display::Display {
 public:
  Panel(int w, int h) : width(w), height(h) {}
  int get_width() override { return this->width; }
  int get_height() override { return this->height; }
  void draw_pixels_at(int x, int y, int w, int h, const uint8_t *ptr, esphome::display::ColorBitness bitness,
                      bool big_endian) override {
    this->is_565 = bitness == esphome::display::COLOR_BITNESS_565;
    this->words.assign(static_cast<size_t>(w) * h, 0);
    if (this->is_565)
      memcpy(this->words.data(), ptr, this->words.size() * 2);
    this->frames++;
  }
  void update() override {}

  int width;
  int height;
  bool is_565{false};
  std::vector<uint16_t> words;
  int frames{0};
};

struct Rig {
  Panel panel;
  WledFxDisplay fx;
  explicit Rig(int w, int h) : panel(w, h) {
    this->fx.set_display(&this->panel);
    this->fx.set_gamma(1.0f);
    this->fx.set_output_format(OutputFormat::RGB565);
    this->fx.set_layout_2d(true);
    this->fx.set_include_1d_effects(true);  // Solid is a 1D effect
    this->fx.set_frame_interval(23);
    this->fx.set_loop_interval(0);
  }
  void frame() {
    now_ms += 23;
    App.loop_component_start_time_ = now_ms;
    this->fx.loop();
  }
};

/* A component is never destroyed on a device, and WledFxDisplay frees nothing,
 * so every rig lives until the process ends, as in lifecycle_test.cpp. Kept
 * here so the leak checker sees them still reachable. */
Rig *make_rig(int w, int h) {
  static auto *const rigs = new std::vector<Rig *>();  // never destroyed, like the rigs
  rigs->push_back(new Rig(w, h));
  return rigs->back();
}

/* White through the display front end with the cap at 5:
 *   scale_channel(255, 5) = 255 * 6 >> 8 = 5
 * Red and blue: 5 + t/2 >= 8 for t/2 in 3..7, t in 6..15: 10 of 16 at 1, the
 * rest 0. Green: (5 + t/4) / 4 is 2 where t/4 = 3, t in 12..15, else 1: 12 of
 * 16 at 1 and 4 at 2. Plain truncation: red and blue 0, green 5 / 4 = 1. */
void test_display_front_end(int w, int h) {
  printf("Solid white on a %dx%d display front end, RGB565, max_brightness 5\n", w, h);
  now_ms = 100000;
  Rig *r = make_rig(w, h);
  r->fx.set_effect_by_name("Solid");
  r->fx.set_color_slot(0, 0xFFFFFF);
  r->fx.set_max_brightness(5);
  r->fx.setup();
  check(!r->fx.is_failed(), "setup() succeeds");
  check(!fx::dither(&r->fx), "dither is off until something turns it on");
  r->frame();
  bool plain = r->panel.is_565 && r->panel.words.size() == static_cast<size_t>(w) * h;
  for (uint16_t v : r->panel.words)
    plain = plain && v == ref_plain(0, 4, 0);
  check(plain, "plain: every word is green 1 alone, " + num(ref_plain(0, 4, 0)));

  fx::set_dither(&r->fx, true);
  check(fx::dither(&r->fx), "api dither() reads it back");
  r->frame();
  size_t red = 0, green1 = 0, green2 = 0;
  bool same = true;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const uint16_t v = r->panel.words[static_cast<size_t>(y) * w + x];
      red += r5(v) == 1 && b5(v) == 1;
      green1 += g6(v) == 1;
      green2 += g6(v) == 2;
      same = same && v == ref_dither(5, 5, 5, x, y);
    }
  const size_t tiles = static_cast<size_t>(w) * h / 16;
  check(red == tiles * 10, "dithered: red and blue at 1 in 10 of 16, " + num(static_cast<long>(tiles * 10)) +
                               " (read " + num(static_cast<long>(red)) + ")");
  check(green1 == tiles * 12 && green2 == tiles * 4, "green 1 in 12 of 16 and 2 in 4 of 16");
  check(same, "every word matches the reference converter");

  // The master brightness folds into the same table: 255 -> scale(255, 128) = 128, which is a whole step.
  r->fx.set_max_brightness(255);
  r->fx.set_output_brightness(128);
  r->frame();
  bool half = true;
  for (uint16_t v : r->panel.words)
    half = half && v == ref_plain(128, 128, 128);
  check(half, "master brightness 128: 128 is a whole step, so no pattern, " + num(ref_plain(128, 128, 128)));
}

/* PS Fire at 128x64, the bench panel's size, for 300 frames on a fixed seed,
 * then the same final canvas converted both ways. Without the dither a pixel
 * is lit only when a channel reaches the thresholds above (red or blue 52,
 * green 37), counted on the canvas itself; with it, the count is whatever the
 * reference converter in this file lights. */
void test_ps_fire_tail() {
  printf("PS Fire at 128x64, gamma 2.2: lit pixels with and without the dither\n");
  constexpr int W = 128, H = 64;
  Engine e;
  e.init(W, H);
  wf::platform_seed_random(0xC0FFEE11u);
  check(e.set_effect("PS Fire"), "PS Fire is registered");
  for (int f = 0; f < 300; f++)
    e.render(10000u + 23u * static_cast<uint32_t>(f));
  uint8_t lut[256];
  wf::build_output_gamma_lut(2.2f, lut);
  const uint32_t *px = e.canvas().pixels();
  std::vector<uint16_t> out(static_cast<size_t>(W) * H);

  size_t canvas_lit = 0, want_plain = 0, want_dither = 0;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      const uint32_t c = px[y * W + x];
      const unsigned r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
      canvas_lit += c != 0;
      want_plain += r >= 52 || g >= 37 || b >= 52;
      want_dither += ref_dither(lut[r], lut[g], lut[b], x, y) != 0;
    }

  wf::canvas_to_rgb565(px, W, H, out.data(), W, lut, false);
  size_t plain = 0;
  for (uint16_t v : out)
    plain += v != 0;
  wf::canvas_to_rgb565(px, W, H, out.data(), W, lut, true);
  size_t dithered = 0;
  for (uint16_t v : out)
    dithered += v != 0;

  printf("        canvas pixels not black: %zu, at 565 plain: %zu, dithered: %zu\n", canvas_lit, plain, dithered);
  check(plain == want_plain, "plain: " + num(static_cast<long>(want_plain)) +
                                 " lit, the pixels at or over the thresholds (read " +
                                 num(static_cast<long>(plain)) + ")");
  check(dithered == want_dither, "dithered: " + num(static_cast<long>(want_dither)) +
                                     " lit, what the reference converter lights (read " +
                                     num(static_cast<long>(dithered)) + ")");
  check(dithered > plain, "the dither keeps more of the tail lit than truncation does");
  check(canvas_lit > want_plain, "and the canvas has a tail below the thresholds to keep");
}

/* Not a test: microseconds to convert one frame, plain and dithered, best of
 * 200, on a PS Fire canvas. Host numbers, so only the ratio means much. */
void bench(int w, int h) {
  Engine e;
  e.init(static_cast<uint16_t>(w), static_cast<uint16_t>(h));
  wf::platform_seed_random(0xC0FFEE11u);
  e.set_effect("PS Fire");
  for (int f = 0; f < 100; f++)
    e.render(10000u + 23u * static_cast<uint32_t>(f));
  uint8_t lut[256];
  wf::build_output_gamma_lut(2.2f, lut);
  std::vector<uint16_t> out(static_cast<size_t>(w) * h);
  double best[2] = {1e30, 1e30};
  unsigned sink = 0;
  for (int rep = 0; rep < 200; rep++)
    for (int d = 0; d < 2; d++) {
      const auto t0 = std::chrono::steady_clock::now();
      wf::canvas_to_rgb565(e.canvas().pixels(), w, h, out.data(), static_cast<size_t>(w), lut, d == 1);
      const auto t1 = std::chrono::steady_clock::now();
      sink += out[static_cast<size_t>(rep) % out.size()];
      const double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
      if (us < best[d])
        best[d] = us;
    }
  printf("%dx%d: plain %.1f us, dithered %.1f us a frame (%u)\n", w, h, best[0], best[1], sink & 1);
}

}  // namespace

int main(int argc, char **argv) {
  if (argc > 1 && strcmp(argv[1], "--bench") == 0) {
    bench(64, 64);
    bench(128, 64);
    bench(128, 128);
    bench(256, 64);
    return 0;
  }
  test_matrix();
  test_black_threshold();
  test_flat_dark_canvas(64, 64);
  test_flat_dark_canvas(128, 128);
  test_flat_dark_canvas(256, 64);
  test_tile_average();
  test_word_for_word(37, 13);
  test_word_for_word(256, 64);
  test_display_front_end(128, 64);
  test_display_front_end(128, 128);
  test_display_front_end(256, 64);
  test_ps_fire_tail();
  printf("\n%d failure(s)\n", failures);
  return failures;
}
