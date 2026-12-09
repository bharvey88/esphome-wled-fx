// Tests for render_scale and mirror on the display front end.
//
// The engine renders a canvas the output's size divided by render_scale, and
// halved again on a mirrored axis, and the front end enlarges and reflects it
// on the way out (canvas_to_scaled() in wf_output.h). These check that:
//
//   - the canvas really is the smaller size, so the canvas and the effect
//     scratch shrink with it;
//   - every s x s block of the output is one colour, on Soap at 128x64 and
//     128x128 at scale 2 and on 128x64 at scale 4;
//   - each block is the canvas pixel it should be, against a lookup written
//     here as plainly as possible, and against a second, fresh engine that
//     renders the small canvas from the same seed;
//   - mirror x, y and both reflect the output about its middle;
//   - sides that do not divide evenly, and odd mirrored block counts, against
//     tables worked out by hand;
//   - scale 1 with no mirror is byte for byte the unscaled frame.
//
// WledFxDisplay is built here for real, from wled_fx.cpp with USE_DISPLAY,
// against the stubs in esphome_stub/, as in lifecycle_test.cpp.
//
// Exit status is the number of failures.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "wf_output.h"
#include "wf_platform.h"
#include "wled_fx.h"

namespace esphome {
Application App;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
namespace {
uint32_t now_ms = 0;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
}  // namespace
uint32_t millis() { return now_ms; }
uint32_t micros() { return now_ms * 1000u; }
}  // namespace esphome

using esphome::App;
using esphome::now_ms;
using esphome::wled_fx::canvas_to_scaled;
using esphome::wled_fx::Engine;
using esphome::wled_fx::OutputFormat;
using esphome::wled_fx::platform_seed_random;
using esphome::wled_fx::WledFxDisplay;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

constexpr uint32_t SEED = 0x5CA1E002u;
constexpr uint32_t START_MS = 100000;
constexpr uint32_t FRAME_MS = 23;

// Keeps the last frame drawn and the size it was drawn at.
class Panel : public esphome::display::Display {
 public:
  Panel(int w, int h) : width(w), height(h) {}
  int get_width() override { return this->width; }
  int get_height() override { return this->height; }
  void draw_pixels_at(int x, int y, int w, int h, const uint8_t *ptr, esphome::display::ColorBitness bitness,
                      bool big_endian) override {
    this->bpp = bitness == esphome::display::COLOR_BITNESS_565 ? 2 : 3;
    this->drawn_w = w;
    this->drawn_h = h;
    this->frame.assign(ptr, ptr + static_cast<size_t>(w) * h * this->bpp);
    this->frames++;
  }
  // One output pixel as 0x00RRGGBB for RGB888 (stored B, G, R, the 2026.11.0
  // order the stub's version.h names), or the RGB565 word.
  uint32_t at(int x, int y) const {
    const uint8_t *p = this->frame.data() + (static_cast<size_t>(y) * this->drawn_w + x) * this->bpp;
    if (this->bpp == 2) {
      uint16_t v;
      memcpy(&v, p, 2);
      return v;
    }
    return (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[0];
  }

  int width;
  int height;
  int bpp{0};
  int drawn_w{0};
  int drawn_h{0};
  int frames{0};
  std::vector<uint8_t> frame;
};

uint32_t to565(uint32_t c) {
  const unsigned r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
  return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
}

struct Rig {
  Panel panel;
  WledFxDisplay fx;

  Rig(int w, int h, uint8_t scale, bool mx, bool my, OutputFormat format) : panel(w, h) {
    this->fx.set_display(&this->panel);
    this->fx.set_gamma(1.0f);
    this->fx.set_output_format(format);
    this->fx.set_layout_2d(true);
    this->fx.set_frame_interval(FRAME_MS);
    this->fx.set_render_scale(scale);
    this->fx.set_mirror(mx, my);
    this->fx.set_autostart(true);
  }
  // Draws `n` frames, one a frame period apart.
  void frames(int n) {
    for (int i = 0; i < n; i++) {
      App.loop_component_start_time_ = now_ms;
      this->fx.loop();
      now_ms += FRAME_MS;
    }
  }
  // The engine's canvas pixel at x, y, as the output would carry it.
  uint32_t canvas_px(int x, int y) {
    const auto &c = this->fx.engine().canvas();
    const uint32_t v = c.pixels()[static_cast<size_t>(y) * c.width() + x];
    return this->panel.bpp == 2 ? to565(v) : v;
  }
};

// Every component lives to the end of the process, as it does on a device.
Rig &make_rig(int w, int h, uint8_t scale, bool mx, bool my, OutputFormat format) {
  static auto *const rigs = new std::vector<Rig *>();
  rigs->push_back(new Rig(w, h, scale, mx, my, format));
  return *rigs->back();
}

// Whether every s x s block of the last frame is a single colour.
bool blocks_uniform(const Panel &p, int s) {
  for (int y = 0; y < p.drawn_h; y++)
    for (int x = 0; x < p.drawn_w; x++)
      if (p.at(x, y) != p.at(x - x % s, y - y % s))
        return false;
  return true;
}

// How many different colours the last frame has, capped at `cap`.
int colours(const Panel &p, int cap) {
  std::vector<uint32_t> seen;
  for (int y = 0; y < p.drawn_h; y++)
    for (int x = 0; x < p.drawn_w; x++) {
      const uint32_t v = p.at(x, y);
      bool found = false;
      for (uint32_t s : seen)
        found = found || s == v;
      if (!found) {
        seen.push_back(v);
        if (static_cast<int>(seen.size()) >= cap)
          return cap;
      }
    }
  return static_cast<int>(seen.size());
}

std::string size_name(int w, int h) { return std::to_string(w) + "x" + std::to_string(h); }

/* Soap at `w` x `h`, render_scale `s`: the canvas size, uniform blocks, each
 * block against the canvas pixel under it, and the canvas against a fresh
 * engine at the small size run from the same seed and the same clock. */
void test_soap_scaled(int w, int h, uint8_t s, OutputFormat format) {
  const char *fmt = format == OutputFormat::RGB565 ? "RGB565" : "RGB888";
  printf("Soap at %s, render_scale %u, %s\n", size_name(w, h).c_str(), s, fmt);
  now_ms = START_MS;
  App.loop_interval_ = 16;
  platform_seed_random(SEED);
  Rig &r = make_rig(w, h, s, false, false, format);
  check(r.fx.set_effect_by_name("Soap"), "Soap is selectable");
  r.fx.setup();
  check(!r.fx.is_failed(), "setup() succeeds");
  const int cw = w / s, ch = h / s;
  check(r.fx.engine().canvas().width() == cw && r.fx.engine().canvas().height() == ch,
        "the engine renders " + size_name(cw, ch) + " (got " +
            size_name(r.fx.engine().canvas().width(), r.fx.engine().canvas().height()) + ")");
  const uint32_t first = now_ms;
  r.frames(30);
  check(r.panel.drawn_w == w && r.panel.drawn_h == h, "the frame pushed is the panel's full " + size_name(w, h));
  check(colours(r.panel, 64) == 64, "frame 30 is not flat: at least 64 colours");
  check(blocks_uniform(r.panel, s), "every " + std::to_string(s) + "x" + std::to_string(s) + " block is one colour");
  bool each = true;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
      each = each && r.panel.at(x, y) == r.canvas_px(x / s, y / s);
  check(each, "output pixel x, y is canvas pixel x / s, y / s, on every pixel");

  // The same 30 frames on a bare engine of the small size, from the same seed.
  platform_seed_random(SEED);
  Engine e;
  e.init(static_cast<uint16_t>(cw), static_cast<uint16_t>(ch));
  e.set_effect("Soap");
  e.segment().palette = r.fx.engine().segment().palette;
  for (int i = 0; i < 30; i++)
    e.render(first + static_cast<uint32_t>(i) * FRAME_MS);
  check(memcmp(e.canvas().pixels(), r.fx.engine().canvas().pixels(), e.canvas().size() * 4) == 0,
        "and the canvas is what a bare " + size_name(cw, ch) + " engine draws in the same 30 frames");
}

// Mirror on Soap at 128x64: the output is symmetric about its middle on each
// mirrored axis, the canvas is the half, and the unmirrored quarter is the canvas.
void test_soap_mirror(bool mx, bool my) {
  const char *name = mx ? (my ? "both" : "x") : "y";
  printf("Soap at 128x64, mirror %s\n", name);
  now_ms = START_MS;
  platform_seed_random(SEED);
  Rig &r = make_rig(128, 64, 1, mx, my, OutputFormat::RGB888);
  r.fx.set_effect_by_name("Soap");
  r.fx.setup();
  const int cw = mx ? 64 : 128, ch = my ? 32 : 64;
  check(r.fx.engine().canvas().width() == cw && r.fx.engine().canvas().height() == ch,
        "the engine renders " + size_name(cw, ch));
  r.frames(20);
  check(colours(r.panel, 64) == 64, "frame 20 is not flat");
  bool sym = true;
  for (int y = 0; y < 64; y++)
    for (int x = 0; x < 128; x++) {
      if (mx)
        sym = sym && r.panel.at(x, y) == r.panel.at(127 - x, y);
      if (my)
        sym = sym && r.panel.at(x, y) == r.panel.at(x, 63 - y);
    }
  check(sym, std::string("the frame reads the same reflected ") +
                 (mx && my ? "left to right and top to bottom" : mx ? "left to right" : "top to bottom"));
  bool quarter = true;
  for (int y = 0; y < ch; y++)
    for (int x = 0; x < cw; x++)
      quarter = quarter && r.panel.at(x, y) == r.canvas_px(x, y);
  check(quarter, "and its top left " + size_name(cw, ch) + " is the canvas as it is");
}

// Scale 2 and mirror x together, at 128x128: a 32x64 canvas.
void test_scale_and_mirror() {
  printf("Soap at 128x128, render_scale 2, mirror x\n");
  now_ms = START_MS;
  platform_seed_random(SEED);
  Rig &r = make_rig(128, 128, 2, true, false, OutputFormat::RGB565);
  r.fx.set_effect_by_name("Soap");
  r.fx.setup();
  check(r.fx.engine().canvas().width() == 32 && r.fx.engine().canvas().height() == 64, "the engine renders 32x64");
  r.frames(20);
  check(blocks_uniform(r.panel, 2), "every 2x2 block is one colour");
  bool sym = true;
  for (int y = 0; y < 128; y++)
    for (int x = 0; x < 128; x++)
      sym = sym && r.panel.at(x, y) == r.panel.at(127 - x, y);
  check(sym, "and the frame reads the same reflected left to right");
}

// Scale 1 and no mirror set explicitly against a rig that never heard of them.
void test_scale_one_is_unchanged() {
  printf("render_scale 1, mirror none: the same bytes as before render_scale existed\n");
  for (OutputFormat format : {OutputFormat::RGB888, OutputFormat::RGB565}) {
    std::vector<uint8_t> frames[2];
    for (int i = 0; i < 2; i++) {
      now_ms = START_MS;
      platform_seed_random(SEED);
      Rig &r = make_rig(64, 32, 1, false, false, format);
      if (i == 1) {
        r.fx.set_render_scale(1);
        r.fx.set_mirror(false, false);
      }
      r.fx.set_effect_by_name("Soap");
      r.fx.setup();
      r.frames(10);
      bool each = true;
      for (int y = 0; y < 32; y++)
        for (int x = 0; x < 64; x++)
          each = each && r.panel.at(x, y) == r.canvas_px(x, y);
      check(each, std::string(format == OutputFormat::RGB565 ? "RGB565" : "RGB888") +
                      ": every output pixel is its own canvas pixel");
      frames[i] = r.panel.frame;
    }
    check(frames[0] == frames[1], "and the frames are byte for byte the same");
  }
}

/* canvas_to_scaled() on its own, with one byte a pixel so the expected rows
 * can be written out by hand. The canvas pixel value is its index, and the
 * pack function writes the low byte. */
std::vector<uint8_t> scaled(int cw, int ch, int s, bool mx, bool my, int ow, int oh, size_t stride) {
  std::vector<uint32_t> canvas(static_cast<size_t>(cw) * ch);
  for (size_t i = 0; i < canvas.size(); i++)
    canvas[i] = static_cast<uint32_t>(i);
  std::vector<uint8_t> out(stride * oh, 0xEE);
  canvas_to_scaled<1>(canvas.data(), nullptr, 0, cw, ch, s, mx, my, out.data(), ow, oh, stride, false,
                      [](uint32_t c, uint8_t *dst, int, int) -> uint32_t {
                        dst[0] = static_cast<uint8_t>(c);
                        return 0;
                      });
  // The per-pixel path, which the dither takes, has to place every pixel the
  // same way.
  std::vector<uint8_t> each(stride * oh, 0xEE);
  canvas_to_scaled<1>(canvas.data(), nullptr, 0, cw, ch, s, mx, my, each.data(), ow, oh, stride, true,
                      [](uint32_t c, uint8_t *dst, int, int) -> uint32_t {
                        dst[0] = static_cast<uint8_t>(c);
                        return 0;
                      });
  if (each != out)
    check(false, "the per-pixel path places pixels as the copying path does");
  return out;
}

void test_edges_by_hand() {
  printf("canvas_to_scaled() on short blocks, odd mirrors and padded rows, against tables by hand\n");
  {
    // 5x3 output at scale 2: blocks 3 across and 2 down, the last of each cut
    // short. Canvas 3x2, pixels 0 1 2 / 3 4 5. Stride 7, so two bytes of
    // padding a row stay 0xEE.
    const std::vector<uint8_t> got = scaled(3, 2, 2, false, false, 5, 3, 7);
    const std::vector<uint8_t> want = {
        0, 0, 1, 1, 2, 0xEE, 0xEE,  //
        0, 0, 1, 1, 2, 0xEE, 0xEE,  //
        3, 3, 4, 4, 5, 0xEE, 0xEE,  //
    };
    check(got == want, "5x3 at scale 2: short last column and row, padding untouched");
  }
  {
    // 6 wide, mirror x, scale 1: canvas 3 wide, output 0 1 2 2 1 0.
    const std::vector<uint8_t> got = scaled(3, 1, 1, true, false, 6, 1, 6);
    check(got == std::vector<uint8_t>({0, 1, 2, 2, 1, 0}), "6 wide mirrored: 0 1 2 2 1 0");
  }
  {
    // 7 wide, mirror x: canvas 4, the middle column once: 0 1 2 3 2 1 0.
    const std::vector<uint8_t> got = scaled(4, 1, 1, true, false, 7, 1, 7);
    check(got == std::vector<uint8_t>({0, 1, 2, 3, 2, 1, 0}), "7 wide mirrored: 0 1 2 3 2 1 0, middle once");
  }
  {
    // 8 wide at scale 2 mirrored: 4 blocks, canvas 2: 0 0 1 1 1 1 0 0.
    const std::vector<uint8_t> got = scaled(2, 1, 2, true, false, 8, 1, 8);
    check(got == std::vector<uint8_t>({0, 0, 1, 1, 1, 1, 0, 0}), "8 wide at scale 2 mirrored: 0 0 1 1 1 1 0 0");
  }
  {
    // 2x4 output mirrored on y: canvas 2x2, pixels 0 1 / 2 3; rows 01 23 23 01.
    const std::vector<uint8_t> got = scaled(2, 2, 1, false, true, 2, 4, 2);
    check(got == std::vector<uint8_t>({0, 1, 2, 3, 2, 3, 0, 1}), "4 tall mirrored on y: rows 0 1, 2 3, 2 3, 0 1");
  }
  {
    // 4x4 output at scale 4 is one block of canvas pixel 0.
    const std::vector<uint8_t> got = scaled(1, 1, 4, false, false, 4, 4, 4);
    check(got == std::vector<uint8_t>(16, 0), "4x4 at scale 4 is one block");
  }
}

// An output side scale 2 does not divide: 65x33 renders 33x17, and the last
// column and row are blocks one pixel wide.
void test_odd_size() {
  printf("Soap at 65x33, render_scale 2\n");
  now_ms = START_MS;
  platform_seed_random(SEED);
  Rig &r = make_rig(65, 33, 2, false, false, OutputFormat::RGB888);
  r.fx.set_effect_by_name("Soap");
  r.fx.setup();
  check(r.fx.engine().canvas().width() == 33 && r.fx.engine().canvas().height() == 17, "the engine renders 33x17");
  r.frames(10);
  check(blocks_uniform(r.panel, 2), "every 2x2 block is one colour");
  check(r.panel.at(64, 32) == r.canvas_px(32, 16), "and the corner pixel is the canvas's last pixel");
}

/* What one output pixel should be, worked out pixel by pixel from the canvas:
 * the block it is in, reflected on a mirrored axis past the canvas, blended
 * with the outgoing canvas when there is one, through the table, dithered by
 * the output pixel's own position. Adds its channels to `sum`. */
uint16_t reference_565(const std::vector<uint32_t> &in, const std::vector<uint32_t> *from, uint16_t mix, int cw,
                       int ch, int s, bool mx, bool my, int ow, int oh, int x, int y, const uint8_t *lut, bool dither,
                       uint32_t &sum) {
  const int blocks_w = (ow + s - 1) / s, blocks_h = (oh + s - 1) / s;
  int bx = x / s, by = y / s;
  if (mx && bx >= cw)
    bx = blocks_w - 1 - bx;
  if (my && by >= ch)
    by = blocks_h - 1 - by;
  const size_t i = static_cast<size_t>(by) * cw + bx;
  const uint32_t c = from != nullptr ? esphome::wled_fx::crossfade_pixel((*from)[i], in[i], mix) : in[i];
  if (dither)
    return esphome::wled_fx::to_rgb565_dither(c, lut, esphome::wled_fx::BAYER4[y & 3][x & 3], sum);
  return esphome::wled_fx::to_rgb565(c, lut, sum);
}

/* canvas_to_rgb565_scaled() against reference_565() on every output pixel, and
 * its return against the channel sum over every output pixel, with and without
 * the dither and a crossfade, on short blocks, mirrors and a padded stride. */
void test_dither_power_crossfade_converter() {
  printf("canvas_to_rgb565_scaled() with the dither, the power sum and a crossfade, pixel by pixel\n");
  uint8_t lut[256];
  for (int i = 0; i < 256; i++)
    lut[i] = static_cast<uint8_t>((i * 200) / 255);  // not the identity, so the table is used
  struct Case {
    int ow, oh, s;
    bool mx, my;
  };
  const Case cases[] = {{128, 64, 2, false, false}, {65, 33, 2, true, false}, {128, 64, 4, true, true},
                        {256, 64, 2, false, true},  {30, 18, 4, true, true}};
  uint32_t seed = 12345;
  auto next = [&seed]() {
    seed = seed * 1103515245u + 12345u;
    return (seed >> 8) & 0xFFFFFFu;
  };
  for (const Case &k : cases) {
    const int cw = esphome::wled_fx::render_length(k.ow, k.s, k.mx);
    const int ch = esphome::wled_fx::render_length(k.oh, k.s, k.my);
    std::vector<uint32_t> in(static_cast<size_t>(cw) * ch), from(in.size());
    for (size_t i = 0; i < in.size(); i++) {
      in[i] = next();
      from[i] = next();
    }
    const size_t stride = static_cast<size_t>(k.ow) + 3;
    for (int dither = 0; dither < 2; dither++) {
      for (int fade = 0; fade < 2; fade++) {
        const uint16_t mix = fade ? 77 : 0;
        std::vector<uint16_t> out(stride * k.oh, 0xBEEF);
        const uint32_t sum = esphome::wled_fx::canvas_to_rgb565_scaled(
            in.data(), fade ? from.data() : nullptr, mix, cw, ch, k.s, k.mx, k.my, out.data(), k.ow, k.oh, stride, lut,
            dither == 1);
        uint32_t want_sum = 0;
        bool pixels_ok = true, padding_ok = true;
        for (int y = 0; y < k.oh; y++) {
          for (int x = 0; x < k.ow; x++) {
            const uint16_t want = reference_565(in, fade ? &from : nullptr, mix, cw, ch, k.s, k.mx, k.my, k.ow, k.oh,
                                                x, y, lut, dither == 1, want_sum);
            pixels_ok = pixels_ok && out[static_cast<size_t>(y) * stride + x] == want;
          }
          for (size_t x = k.ow; x < stride; x++)
            padding_ok = padding_ok && out[static_cast<size_t>(y) * stride + x] == 0xBEEF;
        }
        const std::string name = size_name(k.ow, k.oh) + " scale " + std::to_string(k.s) +
                                 (k.mx ? " mirror x" : "") + (k.my ? " mirror y" : "") +
                                 (dither ? ", dithered" : "") + (fade ? ", crossfading" : "");
        check(pixels_ok && padding_ok, name + ": every pixel, padding untouched");
        check(sum == want_sum, name + ": the power sum covers every output pixel (" + std::to_string(sum) + ")");
      }
    }
  }
}

/* The display front end at scale 2 with the dither on, the power estimate and
 * a crossfade running: power() is the share of white over the whole output,
 * the same as the canvas would give drawn at full size, and the frame is the
 * blend of the two small canvases. */
void test_front_end_dither_power_crossfade() {
  printf("Display front end at 64x32 shown from 32x16: dither, power and a crossfade\n");
  now_ms = START_MS;
  platform_seed_random(SEED);
  Rig &r = make_rig(64, 32, 2, false, false, OutputFormat::RGB565);
  r.fx.set_dither(true);
  r.fx.engine().set_transition_ms(2000);
  r.fx.set_effect_by_name("Soap");
  r.fx.setup();
  r.frames(20);
  r.fx.set_effect_by_name("Plasma Ball");
  r.frames(10);
  check(r.fx.engine().in_transition(), "a crossfade is running");
  const auto &to = r.fx.engine().canvas();
  const auto &from = r.fx.engine().transition_from();
  check(from.width() == 32 && from.height() == 16, "the outgoing canvas is the small size too, 32x16");
  const std::vector<uint32_t> in(to.pixels(), to.pixels() + to.size());
  const std::vector<uint32_t> old(from.pixels(), from.pixels() + from.size());
  const uint16_t mix = r.fx.engine().transition_mix();
  uint8_t lut[256];
  for (int i = 0; i < 256; i++)
    lut[i] = static_cast<uint8_t>(i);  // gamma 1.0 at full brightness
  uint32_t sum = 0;
  bool ok = true;
  for (int y = 0; y < 32; y++)
    for (int x = 0; x < 64; x++)
      ok = ok && r.panel.at(x, y) == reference_565(in, &old, mix, 32, 16, 2, false, false, 64, 32, x, y, lut, true, sum);
  check(ok, "every output pixel is the blend, dithered by its own position");
  const float want = static_cast<float>(sum) / (765.0f * 64 * 32);
  check(r.fx.power() == want, "power() is the share of white over all 2048 output pixels (" +
                                  std::to_string(r.fx.power()) + ")");
}

}  // namespace

int main() {
  test_soap_scaled(128, 64, 2, OutputFormat::RGB888);
  test_soap_scaled(128, 64, 2, OutputFormat::RGB565);
  test_soap_scaled(128, 128, 2, OutputFormat::RGB888);
  test_soap_scaled(128, 128, 2, OutputFormat::RGB565);
  test_soap_scaled(128, 64, 4, OutputFormat::RGB888);
  test_soap_scaled(256, 64, 2, OutputFormat::RGB565);
  test_soap_mirror(true, false);
  test_soap_mirror(false, true);
  test_soap_mirror(true, true);
  test_scale_and_mirror();
  test_scale_one_is_unchanged();
  test_edges_by_hand();
  test_odd_size();
  test_dither_power_crossfade_converter();
  test_front_end_dither_power_crossfade();
  printf("%d failure(s)\n", failures);
  return failures;
}
