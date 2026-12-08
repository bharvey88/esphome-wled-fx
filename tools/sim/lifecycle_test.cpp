// Tests for the display front end's lifecycle (start, stop, running, autostart,
// the on_start and on_stop callbacks, the main loop interval it lowers while
// running) and for reset_control() and effect_uses_background_slot() in api.h.
//
// WledFxDisplay is built here for real, from wled_fx.cpp with USE_DISPLAY,
// against the stubs in esphome_stub/: a Component whose loop the test calls
// when ESPHome would, an Application holding the loop interval, a clock the
// test sets, and a display that keeps every frame it is handed.
//
// Expected values do not come from the code under test. Frame 0 is what a
// second, fresh Engine renders when it selects the effect and draws one frame
// at the same millisecond; the loop intervals are the numbers the test set;
// the control defaults and the background slot are read off WLED 16.0.1's
// metadata strings, quoted below as they are in wled00/FX.cpp, by a parser in
// this file.
//
// Exit status is the number of failures.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "wled_fx.h"

#if !defined(WLED_FX_API_LEVEL) || WLED_FX_API_LEVEL < 2
#error "api.h does not have the lifecycle calls"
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
using esphome::wled_fx::WledFxDisplay;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

constexpr int W = 16;
constexpr int H = 16;
// The tick ESPHome runs at unless something lowers it.
constexpr uint32_t DEFAULT_TICK = 16;
// What Game Day's effects page sets by hand today, and what the rig asks for.
constexpr uint32_t RUNNING_TICK = 8;

/* Keeps every frame drawn, and when. A frame is 24 bit here (the rig asks for
 * RGB888), in ESPHome 2026.11.0's B, G, R byte order, which is the version the
 * stub's version.h names. */
class Panel : public esphome::display::Display {
 public:
  int get_width() override { return this->width; }
  int get_height() override { return this->height; }
  void draw_pixels_at(int x, int y, int w, int h, const uint8_t *ptr, esphome::display::ColorBitness bitness,
                      bool big_endian) override {
    const size_t bytes = static_cast<size_t>(w) * h * (bitness == esphome::display::COLOR_BITNESS_565 ? 2 : 3);
    this->frames.emplace_back(ptr, ptr + bytes);
    this->times.push_back(now_ms);
  }
  void update() override { this->updates++; }

  int width{W};
  int height{H};
  std::vector<std::vector<uint8_t>> frames;
  std::vector<uint32_t> times;
  int updates{0};
};

// A canvas as the frame the rig would push: B, G, R a pixel, gamma 1.0 and
// full brightness being the identity.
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

/* What a fresh engine draws as the effect's first frame at `at`, on palette
 * `palette`. The palette is passed in because DNA names none, so selecting it
 * keeps whatever palette the engine was on before, and a fresh engine starts
 * on the first registered effect's. */
std::vector<uint8_t> frame_zero(const char *effect, uint32_t at, uint8_t palette) {
  Engine e;
  e.init(W, H);
  e.set_effect(effect);
  e.segment().palette = palette;
  e.render(at);
  return as_frame(e);
}

bool lit(const std::vector<uint8_t> &frame) {
  for (uint8_t b : frame)
    if (b != 0)
      return true;
  return false;
}

/* DNA, "DNA@Scroll speed,Blur,,,,Smear;;!;2;ix=0": it draws from the frame
 * time alone, no random numbers, and fades what the last frame left
 * (fadeToBlackBy(64)), so its frame 0 is one exact picture and a run that did
 * not start over from a clear canvas draws a different one. */
constexpr const char *EFFECT = "DNA";

struct Rig {
  Panel panel;
  WledFxDisplay fx;
  int starts{0};
  int stops{0};
  bool running_in_start{false};
  bool running_in_stop{true};

  Rig(bool autostart, uint32_t loop_interval) {
    this->fx.set_display(&this->panel);
    this->fx.set_gamma(1.0f);
    this->fx.set_output_format(OutputFormat::RGB888);
    this->fx.set_layout_2d(true);
    this->fx.set_frame_interval(23);
    this->fx.set_loop_interval(loop_interval);
    this->fx.set_autostart(autostart);
    this->fx.add_on_running_callback([this](bool running) {
      if (running) {
        this->starts++;
        this->running_in_start = this->fx.running();
      } else {
        this->stops++;
        this->running_in_stop = this->fx.running();
      }
    });
  }

  // One pass of ESPHome's main loop: loop() if the component is in the loop
  // list, then the clock moves on by the loop interval in force.
  void tick() {
    App.loop_component_start_time_ = now_ms;
    if (this->fx.stub_looping())
      this->fx.loop();
    now_ms += App.get_loop_interval();
  }
  // Ticks until `n` more frames are drawn, or two seconds pass.
  size_t frames(size_t n) {
    const size_t want = this->panel.frames.size() + n;
    const uint32_t until = now_ms + 2000;
    while (this->panel.frames.size() < want && static_cast<int32_t>(until - now_ms) > 0)
      this->tick();
    return this->panel.frames.size();
  }
  void idle(uint32_t ms) {
    const uint32_t until = now_ms + ms;
    while (static_cast<int32_t>(until - now_ms) > 0)
      this->tick();
  }
};

/* A component is never destroyed on a device, and WledFxDisplay frees nothing,
 * so every rig lives until the process ends, as it would there. Kept here
 * rather than on the stack, so the leak checker sees them still reachable. */
Rig &make_rig(bool autostart, uint32_t loop_interval) {
  static auto *const rigs = new std::vector<Rig *>();  // never destroyed, like the rigs
  rigs->push_back(new Rig(autostart, loop_interval));
  return *rigs->back();
}

void reset_world() {
  now_ms = 100000;
  App.loop_interval_ = DEFAULT_TICK;
}

void test_parked_start_stop_start() {
  printf("autostart: false, start, frames, stop, start again\n");
  reset_world();
  Rig &r = make_rig(false, RUNNING_TICK);
  check(r.fx.set_effect_by_name(EFFECT), "DNA is selectable on a matrix");
  r.fx.setup();
  check(!r.fx.is_failed(), "setup() succeeds");
  check(!r.fx.running() && !r.fx.stub_looping(), "after setup the loop is parked and running() is false");
  check(App.get_loop_interval() == DEFAULT_TICK, "and the main loop interval is left at 16 ms");
  r.idle(500);
  check(r.panel.frames.empty(), "a parked loop draws nothing in half a second");
  check(r.starts == 0, "and on_start has not fired");

  // First run, 60 frames, which is past the profiler's one second warm-up so
  // there is a window to see reset.
  fx::start(&r.fx);
  check(fx::running(&r.fx) && r.fx.stub_looping(), "start(): running, loop enabled");
  check(r.starts == 1 && r.running_in_start, "on_start fired once, with running() already true");
  check(App.get_loop_interval() == RUNNING_TICK, "the main loop interval is 8 ms while running");
  const uint32_t first_start = now_ms;
  r.tick();
  check(r.panel.frames.size() == 1 && r.panel.times[0] == first_start, "the first tick after start() draws");
  check(r.panel.frames[0] == frame_zero(EFFECT, first_start, r.fx.engine().segment().palette),
        "and what it draws is DNA's frame 0 at that millisecond, as a fresh engine draws it");
  check(r.frames(59) == 60, "60 frames in the first run");
  const auto &p = fx::profile(&r.fx);
  check(p.frames > 0 && p.window_ms > 0, "the profiler counted frames after its warm-up (" +
                                             std::to_string(p.frames) + " frames)");
  const std::vector<uint32_t> run1_times = r.panel.times;

  fx::stop(&r.fx);
  check(!fx::running(&r.fx) && !r.fx.stub_looping(), "stop(): not running, loop parked");
  check(r.stops == 1 && !r.running_in_stop, "on_stop fired once, with running() already false");
  check(App.get_loop_interval() == DEFAULT_TICK, "the main loop interval is back to 16 ms");
  r.idle(1000);
  check(r.panel.frames.size() == 60, "a stopped loop draws nothing in a second");

  fx::start(&r.fx);
  check(r.starts == 2, "start() again fires on_start again");
  check(fx::profile(&r.fx).frames == 0 && fx::profile(&r.fx).window_ms == 0, "and the profiler window starts over");
  check(App.get_loop_interval() == RUNNING_TICK, "and lowers the interval again");
  const uint32_t second_start = now_ms;
  r.tick();
  check(r.panel.frames.size() == 61 && r.panel.times[60] == second_start,
        "the first tick after the second start() draws at once");
  const std::vector<uint8_t> expected = frame_zero(EFFECT, second_start, r.fx.engine().segment().palette);
  check(lit(expected), "DNA's frame 0 lights something on a 16x16 canvas");
  check(r.panel.frames[60] == expected, "and it is DNA's frame 0 again, not the last run carried on");

  // The check above has teeth: an engine that ran the same 60 frames and then
  // drew one more at the same millisecond, without starting over, draws
  // something else.
  Engine carried;
  carried.init(W, H);
  carried.set_effect(EFFECT);
  carried.segment().palette = r.fx.engine().segment().palette;
  for (uint32_t t : run1_times)
    carried.render(t);
  carried.render(second_start);
  check(as_frame(carried) != expected, "a run carried on from the last frame would have drawn a different frame");

  check(r.frames(9) == 70, "ten frames in the second run");
  fx::stop(&r.fx);
  check(App.get_loop_interval() == DEFAULT_TICK, "stop() puts 16 ms back again");
  check(r.stops == 2, "on_stop fired again");

  fx::stop(&r.fx);
  fx::stop(&r.fx);
  check(r.stops == 2, "stop() when stopped does nothing and fires nothing");
  fx::start(&r.fx);
  fx::start(&r.fx);
  check(r.starts == 3, "start() when running does nothing and fires nothing");
  fx::stop(&r.fx);
}

void test_autostart() {
  printf("autostart: true, the default\n");
  reset_world();
  Rig &r = make_rig(true, RUNNING_TICK);
  r.fx.set_effect_by_name(EFFECT);
  r.fx.setup();
  check(r.fx.running() && r.fx.stub_looping(), "setup() starts it");
  check(r.starts == 1, "on_start fired from setup()");
  check(App.get_loop_interval() == RUNNING_TICK, "and the interval is lowered, as loop_interval always did");
  const uint32_t at = now_ms;
  r.tick();
  check(r.panel.frames.size() == 1 && r.panel.frames[0] == frame_zero(EFFECT, at, r.fx.engine().segment().palette), "the first tick draws frame 0");
  r.fx.stop();
  check(App.get_loop_interval() == DEFAULT_TICK && !r.fx.stub_looping(), "stop() works the same after autostart");
}

void test_before_setup() {
  printf("start() and stop() before setup()\n");
  reset_world();
  Rig &parked = make_rig(false, RUNNING_TICK);
  parked.fx.start();
  check(!parked.fx.running() && parked.starts == 0, "start() before setup() starts nothing yet");
  parked.fx.setup();
  check(parked.fx.running() && parked.starts == 1, "and setup() then starts it");
  parked.fx.stop();

  reset_world();
  Rig &started = make_rig(true, RUNNING_TICK);
  started.fx.stop();
  started.fx.setup();
  check(!started.fx.running() && !started.fx.stub_looping() && started.stops == 0,
        "stop() before setup() makes setup() park it, with no on_stop");
  check(App.get_loop_interval() == DEFAULT_TICK, "and the interval is never touched");
}

void test_failed_setup() {
  printf("a failed setup\n");
  reset_world();
  Rig &r = make_rig(true, RUNNING_TICK);
  r.panel.width = 0;
  r.panel.height = 0;
  r.fx.setup();
  check(r.fx.is_failed(), "a display that reports no size fails setup()");
  r.fx.start();
  check(!r.fx.running() && r.starts == 0, "start() after a failed setup() does nothing");
  check(App.get_loop_interval() == DEFAULT_TICK, "and leaves the interval alone");
}

void test_loop_interval() {
  printf("loop_interval\n");
  reset_world();
  Rig &never = make_rig(false, 0);
  never.fx.setup();
  never.fx.start();
  check(App.get_loop_interval() == DEFAULT_TICK, "loop_interval: never, start() leaves 16 ms alone");
  check(never.frames(5) == 5, "and it still renders");
  never.fx.stop();
  check(App.get_loop_interval() == DEFAULT_TICK, "stop() leaves it alone too");

  reset_world();
  App.loop_interval_ = 4;
  Rig &faster = make_rig(false, RUNNING_TICK);
  faster.fx.setup();
  faster.fx.start();
  check(App.get_loop_interval() == 4, "an interval already shorter than 8 ms is not raised");
  faster.fx.stop();
  check(App.get_loop_interval() == 4, "and stop() does not change it");

  reset_world();
  Rig &moved = make_rig(false, RUNNING_TICK);
  moved.fx.setup();
  moved.fx.start();
  App.set_loop_interval(12);  // something else in the firmware, while the effect runs
  moved.fx.stop();
  check(App.get_loop_interval() == 12, "an interval somebody else set while it ran is left as they set it");
  App.set_loop_interval(DEFAULT_TICK);
  moved.fx.start();
  moved.fx.stop();
  check(App.get_loop_interval() == DEFAULT_TICK, "and the next start() and stop() pair works as before");
}

/* --- reset_control and effect_uses_background_slot ------------------------- */

// WLED 16.0.1, wled00/FX.cpp, as written there.
constexpr const char *FIREWORKS_META = "Fireworks@,Frequency;!,!;!;12;ix=192,pal=11";
constexpr const char *DNA_META = "DNA@Scroll speed,Blur,,,,Smear;;!;2;ix=0";
constexpr const char *GAME_OF_LIFE_META = "Game Of Life@!,,Blur,,,,,Mutation;!,!;!;2;pal=11,sx=128";
constexpr const char *ROTOZOOMER_META = "Rotozoomer@!,Scale,,,,Alt;;!;2;pal=54";
constexpr const char *MATRIX_META = "Matrix@!,Spawning rate,Trail,,,Custom color;Spawn,Trail;;2";
constexpr const char *BLACK_HOLE_META =
    "Black Hole@Fade rate,Outer Y freq.,Outer X freq.,Inner X freq.,Inner Y freq.,Solid,,Blur;!;!;2;pal=11";
constexpr const char *LISSAJOUS_META = "Lissajous@X frequency,Fade rate,Blur,,Speed,Smear;!;!;2;c1=0";

// The nth ';' separated section of a metadata string, the '@' part being 0.
std::string section(const char *meta, int n) {
  std::string s(meta);
  const size_t at = s.find('@');
  s = at == std::string::npos ? "" : s.substr(at + 1);
  for (int i = 0; i < n; i++) {
    const size_t semi = s.find(';');
    if (semi == std::string::npos)
      return "";
    s = s.substr(semi + 1);
  }
  return s.substr(0, s.find(';'));
}

// A default from the last section, "key=value,...", or `fallback` when the
// string does not name one. WLED's fallbacks: 128 for the sliders, 16 for
// custom 3, off for the checks, and no palette.
int meta_default(const char *meta, const char *key, int fallback) {
  const std::string defaults = section(meta, 4);
  const std::string want = std::string(key) + "=";
  size_t pos = 0;
  while (pos < defaults.size()) {
    const size_t comma = defaults.find(',', pos);
    const std::string item = defaults.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
    if (item.compare(0, want.size(), want) == 0)
      return std::stoi(item.substr(want.size()));
    if (comma == std::string::npos)
      break;
    pos = comma + 1;
  }
  return fallback;
}

// WLED's colour section: slot 1, the background, is used when the section has
// a second label.
bool meta_uses_slot1(const char *meta) {
  const std::string colors = section(meta, 1);
  const size_t comma = colors.find(',');
  return comma != std::string::npos && comma + 1 < colors.size() && colors[comma + 1] != ',';
}

void test_reset_control() {
  printf("reset_control\n");
  fx::Controller c;
  c.set_layout_2d(true);
  c.engine().init(W, H);
  int notified = 0;
  c.add_on_state_change_callback([&notified]() { notified++; });

  const int fw_pal = meta_default(FIREWORKS_META, "pal", -1);
  const int fw_ix = meta_default(FIREWORKS_META, "ix", 128);
  check(fw_pal == 11 && fw_ix == 192, "Fireworks' metadata names pal=11 and ix=192");

  fx::set_effect(&c, "Fireworks");
  fx::set_control(&c, fx::Control::PALETTE, 5);
  fx::set_control(&c, fx::Control::INTENSITY, 10);
  fx::set_effect_index(&c, fx::current_effect_index(&c));
  check(fx::control(&c, fx::Control::PALETTE) == 5 && fx::control(&c, fx::Control::INTENSITY) == 10,
        "pinned palette 5 and intensity 10 survive selecting Fireworks again");
  notified = 0;
  fx::reset_control(&c, fx::Control::PALETTE);
  check(fx::control(&c, fx::Control::PALETTE) == fw_pal, "reset_control(PALETTE) puts Fireworks' pal=11 back now");
  check(notified == 1, "and republishes once");
  fx::reset_control(&c, fx::Control::INTENSITY);
  check(fx::control(&c, fx::Control::INTENSITY) == fw_ix, "reset_control(INTENSITY) puts ix=192 back");

  // Unpinned now: the next effect's own palette comes in.
  const int roto_pal = meta_default(ROTOZOOMER_META, "pal", -1);
  fx::set_effect(&c, "Rotozoomer");
  check(fx::control(&c, fx::Control::PALETTE) == roto_pal,
        "and it is unpinned: Rotozoomer then starts on its own pal=" + std::to_string(roto_pal));

  // An effect that names no palette: Default, which renders as its own.
  check(meta_default(DNA_META, "pal", -1) == -1, "DNA's metadata names no palette");
  fx::set_effect(&c, "DNA");
  fx::set_control(&c, fx::Control::PALETTE, 5);
  fx::set_control(&c, fx::Control::INTENSITY, 99);
  fx::set_control(&c, fx::Control::SPEED, 99);
  fx::reset_control(&c, fx::Control::PALETTE);
  fx::reset_control(&c, fx::Control::INTENSITY);
  fx::reset_control(&c, fx::Control::SPEED);
  check(fx::control(&c, fx::Control::PALETTE) == 0, "reset_control(PALETTE) on DNA gives Default, 0");
  check(fx::control(&c, fx::Control::INTENSITY) == meta_default(DNA_META, "ix", 128), "intensity back to ix=0");
  check(fx::control(&c, fx::Control::SPEED) == meta_default(DNA_META, "sx", 128),
        "speed back to WLED's 128, which DNA does not name");

  fx::set_effect(&c, "Game Of Life");
  fx::set_control(&c, fx::Control::CHECK3, 1);
  fx::set_control(&c, fx::Control::SPEED, 3);
  fx::reset_control(&c, fx::Control::CHECK3);
  fx::reset_control(&c, fx::Control::SPEED);
  check(fx::control(&c, fx::Control::CHECK3) == meta_default(GAME_OF_LIFE_META, "o3", 0),
        "Game Of Life's check 3 (Mutation) back to off");
  check(fx::control(&c, fx::Control::SPEED) == meta_default(GAME_OF_LIFE_META, "sx", 128), "and speed to sx=128");
}

void test_background_slot() {
  printf("effect_uses_background_slot\n");
  fx::Controller c;
  c.set_layout_2d(true);
  c.engine().init(W, H);
  struct Case {
    const char *name;
    const char *meta;
    bool uses;  // by hand, from the colour section quoted above
  };
  const Case cases[] = {
      {"Fireworks", FIREWORKS_META, true},       // "!,!"
      {"Game Of Life", GAME_OF_LIFE_META, true},  // "!,!"
      {"Matrix", MATRIX_META, true},             // "Spawn,Trail"
      {"Black Hole", BLACK_HOLE_META, false},    // "!"
      {"Lissajous", LISSAJOUS_META, false},      // "!"
      {"DNA", DNA_META, false},                  // ""
  };
  for (const Case &k : cases) {
    check(meta_uses_slot1(k.meta) == k.uses, std::string("the hand list agrees with ") + k.name + "'s metadata");
    check(fx::set_effect(&c, k.name), std::string("set_effect('") + k.name + "')");
    check(fx::effect_uses_background_slot(&c) == k.uses,
          std::string(k.name) + (k.uses ? " uses" : " does not use") + " the background slot");
  }
}

}  // namespace

int main() {
  test_parked_start_stop_start();
  test_autostart();
  test_before_setup();
  test_failed_setup();
  test_loop_interval();
  test_reset_control();
  test_background_slot();
  printf("%d failure(s)\n", failures);
  return failures;
}
