// Tests for crossfades between effects (Engine::set_transition_ms()), through
// the display front end built for real from wled_fx.cpp with USE_DISPLAY, as
// lifecycle_test.cpp and one_shot_test.cpp are.
//
// Expected values do not come from the code under test. Each effect is
// rendered alone on a fresh Engine of its own, from the frame it starts on,
// with the settings an effect change would give it, and the blend is worked
// out here from those two frames: at the midpoint of a 1000 ms crossfade the
// panel must show the two averaged, every other frame the straight line
// between them to within 1, and the first and last frames each effect alone.
// gamma 1.0 and RGB888 make every output byte the canvas byte itself.
//
// Also: 0, the default, allocates nothing extra and cuts; the second canvas is
// allocated once at init and never per crossfade; a change during a crossfade;
// a one-shot cuts one; and, as figures rather than checks, the second
// canvas's bytes and the largest scratch block an outgoing effect can hold at
// 128x64, 128x128 and 256x64.
//
// Exit status is the number of failures.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "alloc_count.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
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
using esphome::wled_fx::EffectRegistry;
using esphome::wled_fx::OutputFormat;
using esphome::wled_fx::Segment;
using esphome::wled_fx::WledFxDisplay;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

constexpr int W = 32;
constexpr int H = 32;
constexpr uint32_t STEP = 25;  // ms between frames: 40 fps, every one due at a 23 ms frame
constexpr uint32_t T0 = 100000;
// Two effects that draw from the clock alone, so each one's frames do not
// depend on what else used the random number generator that frame.
const char *const FIRST = "DNA";
const char *const SECOND = "Rotozoomer";
const char *const THIRD = "Distortion Waves";

class Panel : public esphome::display::Display {
 public:
  int get_width() override { return W; }
  int get_height() override { return H; }
  void draw_pixels_at(int x, int y, int w, int h, const uint8_t *ptr, esphome::display::ColorBitness bitness,
                      bool big_endian) override {
    this->bytes = bitness == esphome::display::COLOR_BITNESS_565 ? 2 : 3;
    if (this->keep)
      this->last.assign(ptr, ptr + static_cast<size_t>(w) * h * this->bytes);
  }
  bool keep{true};  // off while allocations are counted: assign() allocates
  int bytes{3};
  std::vector<uint8_t> last;
};

uint32_t at(uint32_t frame) { return T0 + frame * STEP; }

struct Rig {
  Panel panel;
  WledFxDisplay fx;
  uint32_t k{0};

  Rig(uint32_t transition_ms, OutputFormat format) {
    this->fx.set_display(&this->panel);
    this->fx.set_gamma(1.0f);
    this->fx.set_output_format(format);
    this->fx.set_layout_2d(true);
    this->fx.set_frame_interval(23);
    this->fx.set_loop_interval(0);
    this->fx.engine().set_transition_ms(transition_ms);
  }
  // Draws frame k at at(k).
  void tick() {
    now_ms = at(this->k++);
    App.loop_component_start_time_ = now_ms;
    if (this->fx.stub_looping())
      this->fx.loop();
  }
};

Rig &make_rig(uint32_t transition_ms, OutputFormat format = OutputFormat::RGB888) {
  static auto *const rigs = new std::vector<Rig *>();  // never destroyed, like a component
  rigs->push_back(new Rig(transition_ms, format));
  return *rigs->back();
}

// What a segment is drawing with: the controls, palette and colours.
struct Settings {
  uint8_t speed, intensity, custom1, custom2, custom3, palette;
  bool check1, check2, check3;
  uint32_t colors[3];
};

Settings settings_of(WledFxDisplay &d) {
  const Segment &s = d.engine().segment();
  return {s.speed,  s.intensity, s.custom1, s.custom2, s.custom3, s.palette,
          s.check1, s.check2,    s.check3,  {s.colors[0], s.colors[1], s.colors[2]}};
}

/* An effect rendered alone: a fresh engine running `effect` with the
 * settings the panel's segment had, from frame `first` (its frame 0) to
 * `last` inclusive, at at(first) to at(last). Returns the canvas after each
 * frame, as 0x00RRGGBB words. */
std::vector<std::vector<uint32_t>> alone(const Settings &with, const char *effect, uint32_t first, uint32_t last) {
  Engine e;
  e.init(W, H);
  e.set_effect(effect);
  Segment &s = e.segment();
  s.speed = with.speed;
  s.intensity = with.intensity;
  s.custom1 = with.custom1;
  s.custom2 = with.custom2;
  s.custom3 = with.custom3;
  s.palette = with.palette;
  s.check1 = with.check1;
  s.check2 = with.check2;
  s.check3 = with.check3;
  for (int i = 0; i < 3; i++)
    s.colors[i] = with.colors[i];
  std::vector<std::vector<uint32_t>> frames;
  for (uint32_t f = first; f <= last; f++) {
    e.render(at(f));
    frames.emplace_back(e.canvas().pixels(), e.canvas().pixels() + e.canvas().size());
  }
  return frames;
}

// The panel's last frame back as 0x00RRGGBB words (it is B, G, R in memory).
std::vector<uint32_t> panel_words(const Panel &p) {
  std::vector<uint32_t> out;
  for (size_t i = 0; i + 2 < p.last.size(); i += 3)
    out.push_back(p.last[i] | (p.last[i + 1] << 8) | (static_cast<uint32_t>(p.last[i + 2]) << 16));
  return out;
}

// The largest difference on any channel of any pixel between the panel and
// a blend of `a` and `b` worked out in floating point: b weighted e / total.
int off_from_blend(const std::vector<uint32_t> &got, const std::vector<uint32_t> &a, const std::vector<uint32_t> &b,
                   double e, double total) {
  int worst = 0;
  for (size_t i = 0; i < got.size(); i++) {
    for (int shift = 0; shift <= 16; shift += 8) {
      const double ca = (a[i] >> shift) & 0xFF;
      const double cb = (b[i] >> shift) & 0xFF;
      const double want = ca + (cb - ca) * e / total;
      const int off = static_cast<int>(std::ceil(std::fabs(((got[i] >> shift) & 0xFF) - want) - 1e-9));
      if (off > worst)
        worst = off;
    }
  }
  return worst;
}

bool lit(const std::vector<uint32_t> &f) {
  for (uint32_t c : f)
    if ((c & 0xFFFFFF) != 0)
      return true;
  return false;
}

void test_midpoint_and_ramp() {
  printf("a 1000 ms crossfade from %s to %s, 40 fps\n", FIRST, SECOND);
  constexpr uint32_t SWITCH = 30;  // frames of FIRST before the change
  constexpr uint32_t FRAMES = 40;  // 1000 ms at 25 ms a frame
  Rig &r = make_rig(1000);
  r.fx.set_effect_by_name(FIRST);
  r.fx.setup();
  for (uint32_t i = 0; i < SWITCH; i++)
    r.tick();

  const auto a = alone(settings_of(r.fx), FIRST, 0, SWITCH + FRAMES + 2);
  check(panel_words(r.panel) == a[SWITCH - 1], "the reference frames are the panel's: frame " +
                                                   std::to_string(SWITCH - 1) + " matches before the change");

  check(fx::set_effect(&r.fx, SECOND), "set_effect() to the second");
  const auto b = alone(settings_of(r.fx), SECOND, SWITCH, SWITCH + FRAMES + 2);
  check(lit(a[SWITCH]) && lit(b[0]) && a[SWITCH] != b[0], "both effects draw something, and different things");
  check(fx::in_transition(&r.fx), "a crossfade is running");
  check(fx::current_effect_name(&r.fx) == SECOND, "and the running effect is already the new one");

  int worst = 0;
  for (uint32_t i = 0; i <= FRAMES + 1; i++) {
    r.tick();
    const uint32_t frame = SWITCH + i;
    const std::vector<uint32_t> got = panel_words(r.panel);
    const uint32_t e = i * STEP;
    if (i == 0) {
      check(got == a[frame], "its first frame is the old effect alone, which kept animating: " + std::string(FIRST) +
                                 "'s frame " + std::to_string(frame));
    } else if (e == 500) {
      // The midpoint: weight 128 of 256 each, the two averaged.
      bool exact = true;
      for (size_t p = 0; p < got.size(); p++) {
        uint32_t want = 0;
        for (int shift = 0; shift <= 16; shift += 8)
          want |= ((((a[frame][p] >> shift) & 0xFF) + ((b[i][p] >> shift) & 0xFF)) / 2) << shift;
        exact = exact && got[p] == want;
      }
      check(exact, "the midpoint frame, 500 ms in, is the two frames rendered alone averaged, rounded down, "
                   "on every channel of every pixel");
    } else if (e >= 1000) {
      check(got == b[i], "at " + std::to_string(e) + " ms it is the new effect alone");
      check(!fx::in_transition(&r.fx), "and the crossfade is over");
    }
    if (e < 1000) {
      const int off = off_from_blend(got, a[frame], b[i], e, 1000.0);
      if (off > worst)
        worst = off;
    }
  }
  // The weight is in 256ths, rounded down, and so is the blend: at most 1 off
  // from each, so 2 from the exact line.
  check(worst <= 2, "every frame of it is the straight line between the two to within 2 (worst " +
                        std::to_string(worst) + ")");
}

void test_rgb565() {
  printf("the same midpoint as RGB565\n");
  Rig &r = make_rig(1000, OutputFormat::RGB565);
  r.fx.set_effect_by_name(FIRST);
  r.fx.setup();
  for (uint32_t i = 0; i < 10; i++)
    r.tick();
  const auto a = alone(settings_of(r.fx), FIRST, 0, 30);
  fx::set_effect(&r.fx, SECOND);
  const auto b = alone(settings_of(r.fx), SECOND, 10, 30);
  for (uint32_t i = 0; i <= 20; i++)
    r.tick();  // frame 30, 500 ms in
  bool exact = r.panel.bytes == 2;
  for (size_t p = 0; exact && p < a[30].size(); p++) {
    const uint32_t red = (((a[30][p] >> 16) & 0xFF) + ((b[20][p] >> 16) & 0xFF)) / 2;
    const uint32_t green = (((a[30][p] >> 8) & 0xFF) + ((b[20][p] >> 8) & 0xFF)) / 2;
    const uint32_t blue = ((a[30][p] & 0xFF) + (b[20][p] & 0xFF)) / 2;
    const uint16_t want = static_cast<uint16_t>(((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3));
    const uint16_t got = static_cast<uint16_t>(r.panel.last[p * 2] | (r.panel.last[p * 2 + 1] << 8));
    exact = got == want;
  }
  check(exact, "the averaged frame packed by hand as 5-6-5, little-endian, on every pixel");
}

void test_default_cuts() {
  printf("transition 0, the default\n");
  Rig &r = make_rig(0);
  r.fx.set_effect_by_name(FIRST);
  wfsim::AllocWindow window;
  r.fx.setup();
  const uint64_t bytes_0 = window.bytes();
  check(!fx::can_transition(&r.fx), "no second canvas");
  for (uint32_t i = 0; i < 10; i++)
    r.tick();
  fx::set_effect(&r.fx, SECOND);
  check(!fx::in_transition(&r.fx), "an effect change cuts");
  r.tick();
  check(panel_words(r.panel) == alone(settings_of(r.fx), SECOND, 10, 10)[0], "the next frame is the new effect alone");

  Rig &with = make_rig(1000);
  with.fx.set_effect_by_name(FIRST);
  wfsim::AllocWindow window2;
  with.fx.setup();
  const uint64_t extra = window2.bytes() - bytes_0;
  check(fx::can_transition(&with.fx), "with 1000 ms, setup() allocated the second canvas");
  check(extra >= static_cast<uint64_t>(W) * H * 4,
        "and setup() asked for " + std::to_string(extra) + " bytes more than at 0, a 32x32 canvas being " +
            std::to_string(W * H * 4));

  // Setting a time later on a build that started at 0 does nothing.
  fx::set_transition_ms(&r.fx, 1000);
  fx::set_effect(&r.fx, FIRST);
  check(!fx::in_transition(&r.fx), "a time set after setup() on a build that started at 0 still cuts");
}

void test_change_during_and_one_shot() {
  printf("a change during a crossfade, and a one-shot during one\n");
  Rig &r = make_rig(1000);
  r.fx.set_effect_by_name(FIRST);
  r.fx.setup();
  for (uint32_t i = 0; i < 10; i++)
    r.tick();
  fx::set_effect(&r.fx, SECOND);
  const Settings second_settings = settings_of(r.fx);
  for (uint32_t i = 0; i < 12; i++)  // frames 10 to 21: 275 ms in
    r.tick();
  fx::set_effect(&r.fx, THIRD);
  check(fx::in_transition(&r.fx), "a new crossfade runs");
  r.tick();  // frame 22
  // The one fading in, SECOND, is now the one fading out, still animating; FIRST is gone.
  const auto second = alone(second_settings, SECOND, 10, 22);
  check(panel_words(r.panel) == second.back(),
        "its first frame is the effect that was fading in, alone and still animating (frame 12 of its own)");
  for (uint32_t i = 0; i < 41; i++)
    r.tick();
  check(!fx::in_transition(&r.fx) && fx::current_effect_name(&r.fx) == THIRD, "and it ends on the third");

  fx::set_effect(&r.fx, FIRST);
  r.tick();
  check(fx::in_transition(&r.fx), "fading back to the first");
  check(fx::play_once(&r.fx, fx::one_shot(SECOND, 200)), "a one-shot during it");
  check(!fx::in_transition(&r.fx), "cuts the crossfade");
  for (uint32_t i = 0; i < 20; i++)
    r.tick();
  check(!fx::one_shot_active(&r.fx) && !fx::in_transition(&r.fx) && fx::current_effect_name(&r.fx) == FIRST,
        "and the state it puts back, the first effect, cuts back in too");
}

/* A crossfade on the custom palette "Team": the outgoing segment is a copy of
 * the running one, palette ID included, so both sides draw from the gradient
 * set here. The midpoint must be the two effects rendered alone on Team and
 * averaged, and those frames must differ from the same effects on Default. */
void test_team_palette() {
  printf("a 1000 ms crossfade from %s to %s on the custom palette Team\n", FIRST, SECOND);
  const uint32_t team[2] = {0x0C2340, 0xFA4616};
  check(fx::set_custom_palette_colors(0, team, 2), "Team set to 0C2340, FA4616");
  constexpr uint32_t SWITCH = 10;
  Rig &r = make_rig(1000);
  r.fx.set_effect_by_name(FIRST);
  r.fx.setup();
  check(fx::set_palette(&r.fx, "Team"), "the display takes palette Team");
  for (uint32_t i = 0; i < SWITCH; i++)
    r.tick();
  const Settings before = settings_of(r.fx);
  check(before.palette == fx::custom_palette_id(0), "the segment is on Team's ID, " +
                                                        std::to_string(fx::custom_palette_id(0)));
  const auto a = alone(before, FIRST, 0, SWITCH + 20);
  check(panel_words(r.panel) == a[SWITCH - 1], "before the change the panel is " + std::string(FIRST) + " on Team");
  Settings plain = before;
  plain.palette = 0;
  check(alone(plain, FIRST, 0, SWITCH)[SWITCH - 1] != a[SWITCH - 1], "which is not what it draws on Default");

  check(fx::set_effect(&r.fx, SECOND), "set_effect() to the second");
  check(settings_of(r.fx).palette == before.palette, "the new effect stays on Team");
  const auto b = alone(settings_of(r.fx), SECOND, SWITCH, SWITCH + 20);
  bool exact = false;
  for (uint32_t i = 0; i <= 20; i++) {
    r.tick();
    if (i * STEP != 500)
      continue;
    const std::vector<uint32_t> got = panel_words(r.panel);
    exact = true;
    for (size_t p = 0; p < got.size(); p++) {
      uint32_t want = 0;
      for (int shift = 0; shift <= 16; shift += 8)
        want |= ((((a[SWITCH + i][p] >> shift) & 0xFF) + ((b[i][p] >> shift) & 0xFF)) / 2) << shift;
      exact = exact && got[p] == want;
    }
  }
  check(exact, "the midpoint frame is the two Team frames rendered alone, averaged");
  fx::clear_custom_palette(0);
}

void test_allocations() {
  printf("allocations\n");
  Rig &r = make_rig(200);
  r.fx.set_effect_by_name(FIRST);
  r.fx.setup();
  r.panel.keep = false;
  // Built here, so the calls below pass a string and do not make one: a
  // name over 15 characters would be an allocation of the test's own.
  const std::string cycle[] = {SECOND, "PS Fireworks", THIRD, FIRST, "PS Fireworks", SECOND};
  // A first round: each segment's scratch block grows to the largest effect
  // it has held, once, as one segment's does across effect changes.
  for (const std::string &name : cycle) {
    fx::set_effect(&r.fx, name);
    for (int i = 0; i < 12; i++)
      r.tick();
  }
  const wfsim::AllocWindow window;
  int crossfades = 0;
  for (int round = 0; round < 10; round++) {
    for (const std::string &name : cycle) {
      fx::set_effect(&r.fx, name);
      crossfades += fx::in_transition(&r.fx) ? 1 : 0;
      for (int i = 0; i < 12; i++)
        r.tick();
    }
  }
  // Read before check() builds its message, which allocates.
  const uint64_t calls = window.calls();
  check(crossfades == 60, std::to_string(crossfades) + " crossfades of 200 ms after the first round");
  check(calls == 0,
        "allocated nothing: the second canvas is never allocated per crossfade (" + std::to_string(calls) +
            " allocations)");
}

void figures() {
  printf("figures: the second canvas, and the largest scratch block a 2D effect holds\n");
  struct Geo {
    int w, h;
  } const geos[] = {{128, 64}, {128, 128}, {256, 64}};
  for (const Geo &g : geos) {
    wfsim::AllocWindow plain_window;
    {
      Engine plain;
      plain.init(g.w, g.h);
    }
    const uint64_t plain = plain_window.bytes();
    wfsim::AllocWindow with_window;
    {
      Engine with;
      with.set_transition_ms(500);
      with.init(g.w, g.h);
    }
    const uint64_t with = with_window.bytes();
    size_t largest = 0;
    std::string largest_name;
    for (size_t i = 0; i < EffectRegistry::count(); i++) {
      const auto *info = EffectRegistry::at(i);
      if (!esphome::wled_fx::effect_available(*info, true, false))
        continue;
      Engine e;
      e.init(g.w, g.h);
      e.set_effect_index(i);
      for (uint32_t f = 0; f < 3; f++)
        e.render(at(f));
      if (e.segment().data_size() > largest) {
        largest = e.segment().data_size();
        largest_name = info->metadata;
      }
    }
    char name[48];
    snprintf(name, sizeof(name), "%.*s", static_cast<int>(strcspn(largest_name.c_str(), "@")),
             largest_name.c_str());
    printf("  %dx%d: init() asks for %llu bytes more with a transition (a canvas is %d); the outgoing segment's "
           "scratch block grows up to %zu bytes (%s)\n",
           g.w, g.h, static_cast<unsigned long long>(with - plain), g.w * g.h * 4, largest, name);
  }
}

}  // namespace

int main() {
  test_midpoint_and_ramp();
  test_rgb565();
  test_default_cuts();
  test_change_during_and_one_shot();
  test_team_palette();
  test_allocations();
  figures();
  printf("%d failure(s)\n", failures);
  return failures;
}
