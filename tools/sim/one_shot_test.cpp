// Tests for one-shot playback: WledFxController::play_once() on the display
// front end, built for real from wled_fx.cpp with USE_DISPLAY against the
// stubs in esphome_stub/, as lifecycle_test.cpp does.
//
// Expected values do not come from the code under test:
//
// - The frame the one-shot ends on is worked out by hand. At 43 fps frame k is
//   drawn k * 1000 / 43 ms after frame 0, so a 3000 ms one-shot has drawn
//   frames 0 to 128 when frame 129 lands at 129 * 1000 / 43 = 3000 ms, and
//   ends there.
// - The effect that comes back is checked against what a second, fresh Engine
//   draws when it selects that effect with the same controls and renders one
//   frame at the same millisecond: the old effect starts again from frame 0.
// - The fades are checked against a linear ramp written out here, on Solid in
//   white, where gamma 1.0 makes every output byte the brightness itself.
// - until_dark uses probe effects registered by this file, lit for a known
//   number of frames, so the frame it ends on follows from how the probe is
//   written and the documented three dark frames.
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

#if !defined(WLED_FX_API_LEVEL) || WLED_FX_API_LEVEL < 3
#error "api.h does not have play_once"
#endif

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
using esphome::wled_fx::Segment;
using esphome::wled_fx::WledFxDisplay;

/* --- probe effects ------------------------------------------------------------
 *
 * Registered in the table the allocation test also uses (CMakeLists.txt builds
 * this file against groups_alloc_test.cpp, which has one probe group slot). */
namespace {

constexpr uint32_t BURST_LIT_FRAMES = 10;

// White for its first BURST_LIT_FRAMES frames, black after: a burst that burns out.
void probe_burst(Segment &seg) { seg.fill(seg.call < BURST_LIT_FRAMES ? 0xFFFFFF : 0); }
// Never anything lit.
void probe_dark(Segment &seg) { seg.fill(0); }
// Lit, but only up to the dark threshold: still counts as dark.
void probe_dim(Segment &seg) { seg.fill(0x080808); }

const esphome::wled_fx::EffectInfo PROBE_ENTRIES[] = {
    {"Probe Burst@;;;2", probe_burst},
    {"Probe Dark@;;;2", probe_dark},
    {"Probe Dim@;;;2", probe_dim},
};

}  // namespace

namespace esphome {
namespace wled_fx {
extern const EffectGroup EFFECT_GROUP_ALLOC_PROBE;
const EffectGroup EFFECT_GROUP_ALLOC_PROBE{"one_shot_probe", PROBE_ENTRIES,
                                           sizeof(PROBE_ENTRIES) / sizeof(PROBE_ENTRIES[0])};
}  // namespace wled_fx
}  // namespace esphome

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

constexpr int W = 32;
constexpr int H = 32;
constexpr uint32_t FPS = 43;

class Panel : public esphome::display::Display {
 public:
  int get_width() override { return W; }
  int get_height() override { return H; }
  void draw_pixels_at(int x, int y, int w, int h, const uint8_t *ptr, esphome::display::ColorBitness bitness,
                      bool big_endian) override {
    this->drawn++;
    if (!this->keep)
      return;
    const size_t bytes = static_cast<size_t>(w) * h * 3;
    this->last.assign(ptr, ptr + bytes);
  }
  int drawn{0};
  bool keep{true};  // off while allocations are counted: assign() allocates
  std::vector<uint8_t> last;
};

std::vector<uint8_t> as_frame(Engine &e) {
  std::vector<uint8_t> out;
  const uint32_t *px = e.canvas().pixels();
  for (size_t i = 0; i < e.canvas().size(); i++) {
    out.push_back(static_cast<uint8_t>(px[i] & 0xFF));
    out.push_back(static_cast<uint8_t>((px[i] >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((px[i] >> 16) & 0xFF));
  }
  return out;
}

struct Controls {
  uint8_t speed, intensity, custom1, custom2, custom3, palette;
  bool check1, check2, check3;
  bool operator==(const Controls &o) const {
    return speed == o.speed && intensity == o.intensity && custom1 == o.custom1 && custom2 == o.custom2 &&
           custom3 == o.custom3 && palette == o.palette && check1 == o.check1 && check2 == o.check2 &&
           check3 == o.check3;
  }
};

Controls controls_of(WledFxDisplay &d) {
  const Segment &s = d.engine().segment();
  return {s.speed, s.intensity, s.custom1, s.custom2, s.custom3, s.palette, s.check1, s.check2, s.check3};
}

/* What a fresh engine draws as `effect`'s first frame at `at`, with these
 * controls. The effect running before a one-shot starts over from frame 0 when
 * it comes back, so this is what the panel must show on that frame. */
std::vector<uint8_t> frame_zero(const char *effect, uint32_t at, const Controls &c, uint32_t color0 = 0xFFA000) {
  Engine e;
  e.init(W, H);
  e.set_effect(effect);
  // Palette 5 is "* Colors Only", built from the colour slots.
  e.set_primary_color(color0);
  Segment &s = e.segment();
  s.speed = c.speed;
  s.intensity = c.intensity;
  s.custom1 = c.custom1;
  s.custom2 = c.custom2;
  s.custom3 = c.custom3;
  s.palette = c.palette;
  s.check1 = c.check1;
  s.check2 = c.check2;
  s.check3 = c.check3;
  e.render(at);
  return as_frame(e);
}

struct Rig {
  Panel panel;
  WledFxDisplay fx;
  uint32_t t0{100000};
  uint32_t k{0};  // frames since the clock was zeroed
  int starts{0};
  int stops{0};
  std::vector<char> order;  // 'S' start, 's' stop, 'D' done, in the order they ran
  bool record{true};        // off while allocations are counted: order grows

  explicit Rig(bool autostart) {
    this->fx.set_display(&this->panel);
    this->fx.set_gamma(1.0f);
    this->fx.set_output_format(OutputFormat::RGB888);
    this->fx.set_layout_2d(true);
    this->fx.set_frame_interval(23);
    this->fx.set_loop_interval(0);
    this->fx.set_autostart(autostart);
    this->fx.add_on_running_callback([this](bool running) {
      (running ? this->starts : this->stops)++;
      if (this->record)
        this->order.push_back(running ? 'S' : 's');
    });
  }
  // Frame k of a 43 fps clock: k * 1000 / 43 ms, rounded, after t0.
  uint32_t time_of(uint32_t frame) const {
    return this->t0 + static_cast<uint32_t>(std::lround(frame * 1000.0 / FPS));
  }
  // Starts counting frames from 0 at the next tick.
  void zero_clock() {
    this->t0 = now_ms + 1000;
    this->k = 0;
  }
  // One main loop pass at the next 43 fps instant. The 23 ms frame gate is due
  // at every one of them, since they are never less than 23 ms apart.
  void tick() {
    now_ms = this->time_of(this->k++);
    App.loop_component_start_time_ = now_ms;
    if (this->fx.stub_looping())
      this->fx.loop();
  }
};

Rig &make_rig(bool autostart) {
  static auto *const rigs = new std::vector<Rig *>();  // never destroyed, like a component
  rigs->push_back(new Rig(autostart));
  return *rigs->back();
}

struct DoneCounter {
  int count{0};
  int at_frame{-1};  // the rig frame index it last ran on
  Rig *rig{nullptr};
  static void on_done(void *arg) {
    auto *self = static_cast<DoneCounter *>(arg);
    self->count++;
    // tick() has already advanced k past the frame being drawn.
    self->at_frame = self->rig != nullptr ? static_cast<int>(self->rig->k) - 1 : -1;
    if (self->rig != nullptr)
      self->rig->order.push_back('D');
  }
};

// The state a one-shot interrupts: DNA, palette 5 and speed 77 pinned,
// intensity moved but not pinned.
void set_up_dna(Rig &r) {
  check(fx::set_effect(&r.fx, "DNA"), "DNA selected");
  fx::set_control(&r.fx, fx::Control::PALETTE, 5);
  fx::set_control(&r.fx, fx::Control::SPEED, 77);
  r.fx.engine().segment().intensity = 33;  // moved, not pinned
}

void test_fireworks_three_seconds() {
  printf("play_once PS Fireworks for 3 s at 43 fps\n");
  Rig &r = make_rig(true);
  set_up_dna(r);
  r.fx.setup();
  r.zero_clock();
  for (int i = 0; i < 10; i++)
    r.tick();
  const size_t dna = fx::current_effect_index(&r.fx);
  const Controls before = controls_of(r.fx);

  DoneCounter done;
  done.rig = &r;
  r.zero_clock();
  fx::OneShot shot = fx::one_shot("PS Fireworks", 3000);
  check(fx::play_once(&r.fx, shot, &DoneCounter::on_done, &done), "play_once accepted");
  check(fx::one_shot_active(&r.fx) && fx::current_effect_name(&r.fx) == "PS Fireworks",
        "PS Fireworks is the running effect at once");
  // Its own defaults, not DNA's pins: "...;!;2;pal=11,ix=50,c1=40,c2=0,c3=12" and sx 128.
  const Controls during = controls_of(r.fx);
  check(during.palette == 11 && during.intensity == 50 && during.custom1 == 40 && during.custom2 == 0 &&
            during.custom3 == 12 && during.speed == 128,
        "on its own metadata defaults (pal=11, ix=50, c1=40, c2=0, c3=12, sx 128), not DNA's pinned palette and speed");

  for (int i = 0; i < 300; i++)
    r.tick();
  check(done.count == 1, "on_done ran once in 300 frames (ran " + std::to_string(done.count) + ")");
  check(done.at_frame >= 128 && done.at_frame <= 130,
        "on frame 129 plus or minus one (frame " + std::to_string(done.at_frame) + ")");
  check(!fx::one_shot_active(&r.fx), "no one-shot active after it");
  check(fx::current_effect_index(&r.fx) == dna, "DNA is back");
  check(controls_of(r.fx) == before, "every control is what it was, the moved intensity 33 included");
  check(fx::running(&r.fx), "the display keeps running: it was running before");

  // The frame drawn as it ended is DNA's frame 0 at that millisecond.
  r.zero_clock();
  DoneCounter again;
  again.rig = &r;
  fx::play_once(&r.fx, fx::one_shot("PS Fireworks", 3000), &DoneCounter::on_done, &again);
  for (int i = 0; i <= 129; i++)
    r.tick();
  check(again.count == 1 && again.at_frame == 129, "a second run ends on frame 129 too");
  check(r.panel.last == frame_zero("DNA", r.time_of(129), before),
        "and frame 129 is DNA's frame 0, drawn by a fresh engine with the same controls");

  // The pins are back too: selecting another effect keeps palette 5 and speed
  // 77, and intensity follows the new effect again.
  fx::set_effect(&r.fx, "Rotozoomer");
  const Controls after = controls_of(r.fx);
  check(after.palette == 5 && after.speed == 77, "palette 5 and speed 77 are still pinned afterwards");
  check(after.intensity == 128, "and the unpinned intensity follows Rotozoomer again (WLED's default 128)");
}

void test_second_call_restarts() {
  printf("a second play_once while one plays\n");
  Rig &r = make_rig(true);
  set_up_dna(r);
  r.fx.setup();
  r.tick();
  const size_t dna = fx::current_effect_index(&r.fx);
  const Controls before = controls_of(r.fx);

  DoneCounter first, second;
  first.rig = second.rig = &r;
  r.zero_clock();
  fx::play_once(&r.fx, fx::one_shot("PS Fireworks", 3000), &DoneCounter::on_done, &first);
  for (int i = 0; i < 50; i++)
    r.tick();
  // Replaces it from the next frame: that frame is the second one's frame 0.
  fx::OneShot shot = fx::one_shot("PS Fireworks", 3000);
  fx::set_one_shot_control(shot, fx::Control::INTENSITY, 200);
  check(fx::play_once(&r.fx, shot, &DoneCounter::on_done, &second), "the second play_once is accepted");
  check(fx::control(&r.fx, fx::Control::INTENSITY) == 200, "and its own intensity, 200, applies");
  for (int i = 0; i < 300; i++)
    r.tick();
  check(first.count == 0, "the replaced one's on_done never runs");
  check(second.count == 1 && second.at_frame >= 178 && second.at_frame <= 180,
        "the second's runs once, 129 frames after it started: frame 179 (frame " + std::to_string(second.at_frame) +
            ")");
  check(fx::current_effect_index(&r.fx) == dna && controls_of(r.fx) == before,
        "what comes back is the state from before the first one");
}

void test_fades() {
  printf("fade in and fade out ride the master brightness\n");
  Rig &r = make_rig(true);
  r.fx.set_include_1d_effects(true);  // Solid is a 1D effect
  set_up_dna(r);
  fx::set_color_slot(&r.fx, 0, 0xFFFFFF);
  r.fx.setup();
  r.tick();

  DoneCounter done;
  done.rig = &r;
  r.zero_clock();
  fx::OneShot shot = fx::one_shot("Solid", 2000);
  shot.fade_in_ms = 500;
  shot.fade_out_ms = 500;
  fx::play_once(&r.fx, shot, &DoneCounter::on_done, &done);
  int worst = 0;
  int frames = 0;
  bool first_black = false;
  for (uint32_t i = 0; done.count == 0 && i < 200; i++) {
    r.tick();
    if (done.count != 0)
      break;
    const int e = static_cast<int>(r.time_of(i) - r.time_of(0));
    // A straight line up over the first 500 ms and down over the last 500.
    double want = 255.0;
    if (e < 500)
      want = 255.0 * e / 500.0;
    if (2000 - e < 500)
      want = std::min(want, 255.0 * (2000 - e) / 500.0);
    const int got = r.panel.last[0];
    bool uniform = true;
    for (uint8_t b : r.panel.last)
      uniform = uniform && b == got;
    if (!uniform)
      worst = 999;
    const int off = static_cast<int>(std::lround(std::fabs(got - want)));
    if (off > worst)
      worst = off;
    if (i == 0)
      first_black = got == 0;
    frames++;
  }
  check(first_black, "frame 0 of a fade in is black");
  check(worst <= 1, "every frame of the one-shot is the linear ramp to within 1 of 255 (worst " +
                        std::to_string(worst) + " over " + std::to_string(frames) + " frames)");
  check(done.count == 1, "and it ended");
  check(fx::current_effect_name(&r.fx) == "DNA", "DNA is back after the fade");
  // The frame it ended on is DNA's frame 0 at full brightness: the table went
  // back up to 255 with the level.
  check(r.panel.last ==
            frame_zero("DNA", r.time_of(static_cast<uint32_t>(done.at_frame)), controls_of(r.fx), 0xFFFFFF),
        "the frame it ended on is DNA's frame 0 at full brightness, as a fresh engine draws it");
}

void test_until_dark() {
  printf("until_dark\n");
  Rig &r = make_rig(true);
  r.fx.setup();
  r.tick();

  DoneCounter burst;
  burst.rig = &r;
  r.zero_clock();
  fx::OneShot shot = fx::one_shot("Probe Burst", 3000);
  shot.until_dark = true;
  fx::play_once(&r.fx, shot, &DoneCounter::on_done, &burst);
  for (int i = 0; i < 200; i++)
    r.tick();
  // Frames 0 to 9 lit, 10, 11 and 12 dark, and the third dark frame ends it on
  // the next one.
  check(burst.count == 1 && burst.at_frame == static_cast<int>(BURST_LIT_FRAMES) + 3,
        "a burst lit for 10 frames ends on frame 13 (frame " + std::to_string(burst.at_frame) + ")");

  DoneCounter dark;
  dark.rig = &r;
  r.zero_clock();
  shot = fx::one_shot("Probe Dark", 3000);
  shot.until_dark = true;
  fx::play_once(&r.fx, shot, &DoneCounter::on_done, &dark);
  for (int i = 0; i < 200; i++)
    r.tick();
  check(dark.count == 1 && dark.at_frame == 129,
        "one never lit does not count as burnt out: it runs its 3 s, frame 129 (frame " +
            std::to_string(dark.at_frame) + ")");

  DoneCounter dim;
  dim.rig = &r;
  r.zero_clock();
  shot = fx::one_shot("Probe Dim", 3000);
  shot.until_dark = true;
  fx::play_once(&r.fx, shot, &DoneCounter::on_done, &dim);
  for (int i = 0; i < 200; i++)
    r.tick();
  check(dim.count == 1 && dim.at_frame == 129, "nor one lit only up to the dark level, 8 (frame " +
                                                   std::to_string(dim.at_frame) + ")");

  DoneCounter lit;
  lit.rig = &r;
  r.zero_clock();
  shot = fx::one_shot("Probe Burst", 3000);
  shot.until_dark = false;
  fx::play_once(&r.fx, shot, &DoneCounter::on_done, &lit);
  for (int i = 0; i < 200; i++)
    r.tick();
  check(lit.count == 1 && lit.at_frame == 129, "without until_dark a burst that burns out still runs 3 s (frame " +
                                                   std::to_string(lit.at_frame) + ")");

  // Not a pass or fail: what the real particle effect does with it.
  DoneCounter fw;
  fw.rig = &r;
  r.zero_clock();
  shot = fx::one_shot("PS Fireworks", 3000);
  shot.until_dark = true;
  fx::play_once(&r.fx, shot, &DoneCounter::on_done, &fw);
  for (int i = 0; i < 200; i++)
    r.tick();
  check(fw.count == 1 && fw.at_frame <= 130, "PS Fireworks with until_dark ends by frame 129 (it ended on frame " +
                                                 std::to_string(fw.at_frame) + ")");
}

void test_stopped_display() {
  printf("on a stopped display\n");
  Rig &r = make_rig(false);
  set_up_dna(r);
  check(!fx::play_once(&r.fx, fx::one_shot("PS Fireworks", 1000)), "before setup() it is refused");
  check(fx::current_effect_name(&r.fx) == "DNA", "and nothing changed");
  r.fx.setup();
  check(!fx::running(&r.fx), "parked after setup");
  const Controls before = controls_of(r.fx);

  DoneCounter done;
  done.rig = &r;
  r.zero_clock();
  check(fx::play_once(&r.fx, fx::one_shot("PS Fireworks", 1000), &DoneCounter::on_done, &done), "play_once accepted");
  check(fx::running(&r.fx) && r.starts == 1, "it starts the display, and on_start runs");
  for (int i = 0; i < 100; i++)
    r.tick();
  // 1000 ms at 43 fps: frame 43 is at 1000 ms.
  check(done.count == 1 && done.at_frame == 43, "on_done once, on frame 43 (frame " + std::to_string(done.at_frame) + ")");
  check(!fx::running(&r.fx) && r.stops == 1, "and the display is stopped again, on_stop once");
  check(r.order == std::vector<char>({'S', 's', 'D'}), "in the order start, stop, done");
  check(fx::current_effect_name(&r.fx) == "DNA" && controls_of(r.fx) == before, "DNA and its controls are back");
  const int drawn = r.panel.drawn;
  for (int i = 0; i < 50; i++)
    r.tick();
  check(r.panel.drawn == drawn, "and nothing more is drawn");
}

void test_ended_by_others() {
  printf("ended by an effect change, by stop() and by end_one_shot()\n");
  Rig &r = make_rig(true);
  set_up_dna(r);
  r.fx.setup();
  r.tick();

  DoneCounter by_change;
  by_change.rig = &r;
  r.zero_clock();
  fx::play_once(&r.fx, fx::one_shot("PS Fireworks", 3000), &DoneCounter::on_done, &by_change);
  for (int i = 0; i < 20; i++)
    r.tick();
  check(fx::set_effect(&r.fx, "Rotozoomer"), "set_effect() while it plays");
  check(by_change.count == 1, "ends it, and on_done runs at once");
  check(fx::current_effect_name(&r.fx) == "Rotozoomer", "the chosen effect stays");
  const Controls c = controls_of(r.fx);
  check(c.palette == 5 && c.speed == 77, "with DNA's pinned palette 5 and speed 77, as if no one-shot had run");
  for (int i = 0; i < 300; i++)
    r.tick();
  check(by_change.count == 1 && fx::current_effect_name(&r.fx) == "Rotozoomer", "and nothing comes back later");

  fx::set_effect(&r.fx, "DNA");
  DoneCounter by_stop;
  by_stop.rig = &r;
  r.zero_clock();
  fx::play_once(&r.fx, fx::one_shot("PS Fireworks", 3000), &DoneCounter::on_done, &by_stop);
  for (int i = 0; i < 20; i++)
    r.tick();
  fx::stop(&r.fx);
  check(by_stop.count == 1 && !fx::one_shot_active(&r.fx), "stop() ends it and on_done runs");
  check(fx::current_effect_name(&r.fx) == "DNA", "DNA is back");
  check(!fx::running(&r.fx), "and the display stays stopped: it was a stop()");
  fx::start(&r.fx);

  DoneCounter by_end;
  by_end.rig = &r;
  fx::play_once(&r.fx, fx::one_shot("PS Fireworks", 3000), &DoneCounter::on_done, &by_end);
  r.tick();
  fx::end_one_shot(&r.fx);
  check(by_end.count == 1 && fx::current_effect_name(&r.fx) == "DNA", "end_one_shot() ends it, DNA back, on_done once");
  fx::end_one_shot(&r.fx);
  check(by_end.count == 1, "a second end_one_shot() does nothing");
}

void test_refused() {
  printf("refused requests\n");
  Rig &r = make_rig(true);
  set_up_dna(r);
  r.fx.setup();
  r.tick();
  const Controls before = controls_of(r.fx);
  check(!fx::play_once(&r.fx, fx::one_shot("No Such Effect", 1000)), "an unknown effect is refused");
  check(!fx::play_once(&r.fx, fx::one_shot("Fire 2012", 1000)), "a 1D effect on a matrix without include_1d_effects is refused");
  check(!fx::one_shot_active(&r.fx) && fx::current_effect_name(&r.fx) == "DNA" && controls_of(r.fx) == before,
        "and nothing changed");
}

void test_allocations() {
  printf("allocations\n");
  Rig &r = make_rig(false);
  set_up_dna(r);
  r.fx.setup();
  r.panel.keep = false;
  r.record = false;
  DoneCounter done;
  // The first round may grow the effect scratch block to PS Fireworks' size;
  // the rule is that nothing allocates after that.
  fx::OneShot shot = fx::one_shot("PS Fireworks", 400);
  shot.fade_in_ms = 100;
  shot.fade_out_ms = 100;
  fx::play_once(&r.fx, shot, &DoneCounter::on_done, &done);
  for (int i = 0; i < 40; i++)
    r.tick();
  const int rounds = 50;
  const wfsim::AllocWindow window;
  for (int round = 0; round < rounds; round++) {
    fx::play_once(&r.fx, shot, &DoneCounter::on_done, &done);
    for (int i = 0; i < 40; i++)
      r.tick();
  }
  const uint64_t calls = window.calls();
  check(done.count == rounds + 1, "51 one-shots on a stopped display, each started and stopped it, 51 on_done (" +
                                      std::to_string(done.count) + ")");
  check(calls == 0, "and after the first, 50 of them allocated nothing (" + std::to_string(calls) + " allocations)");
  check(!fx::running(&r.fx) && fx::current_effect_name(&r.fx) == "DNA", "left stopped, on DNA");
}

}  // namespace

int main() {
  test_fireworks_three_seconds();
  test_second_call_restarts();
  test_fades();
  test_until_dark();
  test_stopped_display();
  test_ended_by_others();
  test_refused();
  test_allocations();
  printf("%d failure(s)\n", failures);
  return failures;
}
