// Tests for frame pacing: skip_late_frames, the runaway guard, the throttle and
// the skipped frame count, on the display front end built for real from
// wled_fx.cpp with USE_DISPLAY against the stubs in esphome_stub/.
//
// The clock is simulated. A probe effect registered by this file (group
// "pacing_probe") moves the clock on by however long the test says its frame
// takes, so a frame "takes" 30 or 80 ms without the test waiting for it, and
// micros() reads the same clock, so the render time the component measures is
// exactly that cost. Ticks follow ESPHome's main loop: the next one starts a
// loop interval after the last one started, or at once if that one ran over.
//
// Expected values do not come from the code under test. Every frame time and
// skip count below is worked out by hand in the comment above its check, from
// the rule each setting states: a deadline every interval from the first
// frame on, and which deadlines go without a frame.
//
// Every test runs at 64x64, 128x128 and 256x64. Pacing adds no buffer and
// nothing per pixel, so the schedule must not depend on the size; running it at
// the big sizes is what shows that.
//
// Exit status is the number of failures.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "alloc_count.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "wf_registry.h"
#include "wled_fx.h"

namespace esphome {
Application App;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
namespace {
uint32_t now_ms = 0;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
}  // namespace
uint32_t millis() { return now_ms; }
uint32_t micros() { return now_ms * 1000u; }
}  // namespace esphome

namespace {

/* The probe's frame costs, in milliseconds. Frame n costs costs[n] while n is
 * inside the list and `steady` after it. Plain arrays, so a frame allocates
 * nothing. */
struct ProbeCost {
  uint32_t costs[16]{};
  unsigned count{0};
  unsigned calls{0};
  uint32_t steady{0};
};
ProbeCost probe;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

}  // namespace

namespace esphome {
namespace wled_fx {

static void probe_cost(Segment &seg) {
  seg.fill(0x203040);
  const uint32_t cost = probe.calls < probe.count ? probe.costs[probe.calls] : probe.steady;
  probe.calls++;
  now_ms += cost;
}

// 2D only, so the first effect a matrix offers is a real one, not this.
const EffectInfo PACING_PROBE_ENTRIES[] = {
    {"Probe Cost@;;;2", probe_cost},
};

extern const EffectGroup EFFECT_GROUP_PACING_PROBE;
const EffectGroup EFFECT_GROUP_PACING_PROBE{"pacing_probe", PACING_PROBE_ENTRIES, 1};

}  // namespace wled_fx
}  // namespace esphome

namespace fx = esphome::wled_fx::api;
using esphome::App;
using esphome::now_ms;
using esphome::wled_fx::OutputFormat;
using esphome::wled_fx::WledFxDisplay;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

std::string list(const std::vector<uint32_t> &v) {
  std::string s = "{";
  for (size_t i = 0; i < v.size(); i++)
    s += (i ? "," : "") + std::to_string(v[i]);
  return s + "}";
}

/* The first effect a 2D output offers when 1D-only effects are left out. The
 * simulator links the effect files in name order, and wf_effects_1d2d.cpp's
 * table opens with "Fireworks@...;!;12;...", whose flags "12" say 1D and 2D. */
constexpr const char *FIRST_OFFERED = "Fireworks";

constexpr uint32_t INTERVAL = 23;
constexpr uint32_t TICK = 8;
constexpr uint32_t T0 = 100000;

// Keeps when each frame was drawn, relative to T0, and nothing else.
class Panel : public esphome::display::Display {
 public:
  Panel(int w, int h) : width(w), height(h) {}
  int get_width() override { return this->width; }
  int get_height() override { return this->height; }
  void draw_pixels_at(int, int, int, int, const uint8_t *, esphome::display::ColorBitness, bool) override {}
  void update() override { this->times.push_back(now_ms - T0); }

  int width;
  int height;
  std::vector<uint32_t> times;
};

struct Rig {
  Panel panel;
  WledFxDisplay fx;

  Rig(int w, int h) : panel(w, h) {
    this->panel.times.reserve(256);
    this->fx.set_display(&this->panel);
    this->fx.set_gamma(1.0f);
    this->fx.set_output_format(OutputFormat::RGB888);
    this->fx.set_layout_2d(true);
    this->fx.set_frame_interval(INTERVAL);
    this->fx.set_loop_interval(0);  // the tick below is the test's own
  }

  /* One pass of the main loop. The next starts TICK after this one started,
   * or straight away if this one took longer than that, which is what
   * ESPHome's loop does. */
  void tick() {
    const uint32_t start = now_ms;
    App.loop_component_start_time_ = start;
    if (this->fx.stub_looping())
      this->fx.loop();
    if (static_cast<int32_t>(now_ms - (start + TICK)) < 0)
      now_ms = start + TICK;
  }
  // Ticks while the clock is before T0 + until.
  void run_until(uint32_t until) {
    while (static_cast<int32_t>(now_ms - (T0 + until)) < 0)
      this->tick();
  }
};

// A component is never destroyed on a device; nor is a rig here.
Rig &make_rig(int w, int h) {
  static auto *const rigs = new std::vector<Rig *>();
  rigs->push_back(new Rig(w, h));
  return *rigs->back();
}

void reset_world(uint32_t steady, std::initializer_list<uint32_t> costs = {}) {
  now_ms = T0;
  App.loop_interval_ = TICK;
  probe = ProbeCost{};
  probe.steady = steady;
  for (uint32_t c : costs)
    probe.costs[probe.count++] = c;
}

std::string at(int w, int h) { return " at " + std::to_string(w) + "x" + std::to_string(h); }

Rig &start_probe(int w, int h) {
  Rig &r = make_rig(w, h);
  check(r.fx.set_effect_by_name("Probe Cost"), "the probe is selectable on a matrix" + at(w, h));
  r.fx.setup();
  check(!r.fx.is_failed() && r.fx.running(), "setup() succeeds and starts" + at(w, h));
  return r;
}

/* Defaults, 30 ms frames on a 23 ms interval: the frame gate as it always was.
 *
 * Each frame ends 30 ms after it starts and the next tick starts there. The
 * deadlines run 23, 46, 69, ... from the frame at 0, and the gate renders on
 * any tick at or past the next one, so every tick renders: 0, 30, 60, ..., 270.
 * It skips only when a tick is a whole interval past the deadline it serves:
 *   t=120 serves 92, the next is 115 and 120 >= 115, so 115 goes unrendered;
 *   t=240 serves 212, the next is 235 and 240 >= 235, so 235 goes as well.
 * Ten frames and two skips in the first 300 ms. */
void test_default_gate(int w, int h) {
  printf("defaults, 30 ms frames on a 23 ms interval%s\n", at(w, h).c_str());
  reset_world(30);
  Rig &r = start_probe(w, h);
  check(!r.fx.skip_late_frames() && r.fx.render_limit_ms() == 0 && r.fx.throttle() == 1,
        "skip_late_frames off, no render limit, throttle 1");
  r.run_until(300);
  const std::vector<uint32_t> want = {30, 60, 90, 120, 150, 180, 210, 240, 270, 300};
  // update() runs after the frame's 30 ms, so each time is the frame's end.
  check(r.panel.times == want, "frames end at " + list(want) + ", read " + list(r.panel.times));
  check(fx::skipped_frames(&r.fx) == 2, "two deadlines skipped, read " + std::to_string(fx::skipped_frames(&r.fx)));
}

/* skip_late_frames: true, 30 ms frames on a 23 ms interval.
 *
 * Frame at 0 ends at 30; its next deadline, 23, passed while it ran, so 23 is
 * dropped and the next is 46. Ticks at 30 and 38 find nothing due; 46 renders
 * and ends at 76, dropping 69, so the next is 92. Every frame starts 46 ms
 * after the last and drops one deadline: starts 0, 46, ..., 414, ends 30, 76,
 * ..., 444, and ten skips once the frame at 414 has ended. In between the loop
 * has 16 ms a frame to itself. */
void test_skip_late(int w, int h) {
  printf("skip_late_frames, 30 ms frames on a 23 ms interval%s\n", at(w, h).c_str());
  reset_world(30);
  Rig &r = start_probe(w, h);
  fx::reset_frame_clock(&r.fx);
  r.fx.set_skip_late_frames(true);
  std::vector<uint32_t> want;
  for (uint32_t start = 0; start < 460; start += 46)
    want.push_back(start + 30);
  r.run_until(460);
  check(r.panel.times == want, "frames end at " + list(want) + ", read " + list(r.panel.times));
  check(fx::skipped_frames(&r.fx) == 10, "ten deadlines skipped, read " + std::to_string(fx::skipped_frames(&r.fx)));
}

/* skip_late_frames: true, 80 ms frames: more than three intervals each.
 *
 * Frame at 0 ends at 80; 23, 46 and 69 have all passed, so three are dropped
 * and the next deadline is 92. Ticks at 80 and 88 are early; 96 renders (92 is
 * due) and the next is 115; it ends at 176, past 115, 138 and 161, so three
 * more and the next is 184, which the tick at 184 renders. That one ends at 264
 * past 207, 230 and 253; the next is 276 and the tick at 280 renders it.
 * Starts 0, 96, 184, 280; three skips each, nine once the frame at 184 is done. */
void test_skip_late_long(int w, int h) {
  printf("skip_late_frames, 80 ms frames on a 23 ms interval%s\n", at(w, h).c_str());
  reset_world(80);
  Rig &r = start_probe(w, h);
  r.fx.set_skip_late_frames(true);
  r.run_until(270);
  const std::vector<uint32_t> want = {80, 176, 264};
  check(r.panel.times == want, "frames end at " + list(want) + ", read " + list(r.panel.times));
  check(fx::skipped_frames(&r.fx) == 9, "nine deadlines skipped, read " + std::to_string(fx::skipped_frames(&r.fx)));
}

/* The runaway guard: render_limit 60 ms over 5 frames, a probe that takes
 * 80 ms a frame. With skip_late_frames off the frames run back to back at 0,
 * 80, 160, 240 and 320, and the fifth is the fifth in a row over the limit, so
 * the guard replaces the probe once it ends at 400, with the first effect a
 * matrix offers. Four frames in, it has not. */
void test_guard_trips(int w, int h) {
  printf("render_limit 60 ms over 5 frames, an 80 ms effect%s\n", at(w, h).c_str());
  reset_world(80);
  Rig &r = start_probe(w, h);
  r.fx.set_render_limit(60, 5);
  r.run_until(320);
  check(r.panel.times.size() == 4 && fx::current_effect_name(&r.fx) == "Probe Cost",
        "after 4 frames over the limit the probe still runs (" + std::to_string(r.panel.times.size()) + " frames)");
  check(r.fx.runaway_trips() == 0, "and the guard has not tripped");
  r.tick();  // the fifth frame, 320 to 400
  check(r.panel.times.size() == 5 && r.panel.times.back() == 400, "the fifth frame ends at 400");
  check(fx::current_effect_name(&r.fx) == FIRST_OFFERED,
        std::string("after it, the effect is ") + FIRST_OFFERED + ", read " + fx::current_effect_name(&r.fx));
  check(r.fx.runaway_trips() == 1, "the guard tripped once");
  const unsigned probe_frames = probe.calls;
  r.run_until(600);
  check(probe.calls == probe_frames && probe_frames == 5, "the probe rendered exactly 5 frames and no more");
  check(r.fx.runaway_trips() == 1, "and the replacement never trips it");
}

/* The guard and skip_late_frames through a crossfade. A 500 ms crossfade from
 * Fireworks, which costs nothing here, into the 80 ms probe. Both effects
 * render on every crossfade frame, so those frames say nothing about the probe
 * alone and the guard waits: it trips on the fifth probe frame after the
 * crossfade is over, not on the fifth frame of it, and it cuts to Fireworks
 * rather than fading the slow effect out. skip_late_frames paces the crossfade
 * like any frame: each 80 ms frame drops three 23 ms deadlines (80 - 23 = 57
 * ms past the next one, two more whole intervals), so the count is three per
 * probe frame. */
void test_guard_and_skip_through_a_crossfade(int w, int h) {
  printf("render_limit and skip_late_frames through a 500 ms crossfade%s\n", at(w, h).c_str());
  reset_world(80);
  Rig &r = make_rig(w, h);
  r.fx.engine().set_transition_ms(500);
  check(r.fx.set_effect_by_name(FIRST_OFFERED), std::string(FIRST_OFFERED) + " is selectable");
  r.fx.setup();
  check(fx::can_transition(&r.fx), "setup() allocated the second canvas" + at(w, h));
  r.fx.set_render_limit(60, 5);
  r.fx.set_skip_late_frames(true);
  r.tick();  // Fireworks' first frame, so there is something to fade from
  check(r.fx.set_effect_by_name("Probe Cost") && fx::in_transition(&r.fx), "the probe crossfades in");
  unsigned during = 0;
  unsigned after = 0;
  while (r.fx.runaway_trips() == 0 && static_cast<int32_t>(now_ms - (T0 + 3000)) < 0) {
    const unsigned before = probe.calls;
    r.tick();
    if (probe.calls == before)
      continue;
    if (fx::in_transition(&r.fx))
      during++;
    else
      after++;
  }
  check(during >= 5, "at least 5 frames over the limit inside the crossfade (" + std::to_string(during) + ")");
  check(r.fx.runaway_trips() == 1 && after == 5,
        "the guard tripped on the fifth probe frame after it, read " + std::to_string(after));
  check(fx::current_effect_name(&r.fx) == FIRST_OFFERED && !fx::in_transition(&r.fx),
        std::string("and cut to ") + FIRST_OFFERED + " without a crossfade");
  check(fx::skipped_frames(&r.fx) == 3u * probe.calls, "three deadlines skipped per probe frame: " +
                                                          std::to_string(fx::skipped_frames(&r.fx)) + " for " +
                                                          std::to_string(probe.calls));
}

/* Over the limit on 4 frames, under on the fifth, then over on 4 more: never
 * 5 in a row, so the guard never trips. Then 59 ms frames, under a 60 ms limit,
 * for 40 frames: never over, never trips. */
void test_guard_needs_a_run(int w, int h) {
  printf("render_limit 60 ms over 5 frames, interrupted runs and a 59 ms effect%s\n", at(w, h).c_str());
  reset_world(59, {80, 80, 80, 80, 10, 80, 80, 80, 80});
  Rig &r = start_probe(w, h);
  r.fx.set_render_limit(60, 5);
  r.run_until(4000);
  check(r.fx.runaway_trips() == 0 && fx::current_effect_name(&r.fx) == "Probe Cost",
        "4 over, 1 under, 4 over, then 59 ms frames: never tripped, read " + std::to_string(r.fx.runaway_trips()));
  check(probe.calls >= 49, "and it ran on, " + std::to_string(probe.calls) + " frames");
}

/* The throttle. A probe costing 0 ms, a 23 ms interval, ticks every 8 ms. The
 * deadlines run 0, 23, 46, ... and each is served by the first tick at or after
 * it, which is less than 8 ms late, so none is ever a whole interval behind and
 * nothing is skipped. 920 ms holds 40 deadlines, 0 to 897, the last served at
 * 904: 40 frames. Throttle 2 makes the interval 46: deadlines 0 to 874, the
 * last served at 880, 20 frames, exactly half. Back to 1 for the next 920 ms:
 * 40 again. No allocation in any of it after the first frame. */
void test_throttle(int w, int h) {
  printf("throttle 1, 2 and back to 1%s\n", at(w, h).c_str());
  reset_world(0);
  Rig &r = start_probe(w, h);
  r.run_until(920);
  check(r.panel.times.size() == 40, "throttle 1: 40 frames in 920 ms, read " + std::to_string(r.panel.times.size()));

  r.panel.times.clear();
  now_ms = T0;
  fx::set_throttle(&r.fx, 2);
  fx::reset_frame_clock(&r.fx);
  check(fx::throttle(&r.fx) == 2, "throttle reads back 2");
  const wfsim::AllocWindow window;
  r.run_until(920);
  const uint64_t allocs = window.calls();  // before check() builds its strings
  check(r.panel.times.size() == 20, "throttle 2: 20 frames in 920 ms, read " + std::to_string(r.panel.times.size()));
  check(allocs == 0, "no allocation in those frames, read " + std::to_string(allocs));

  r.panel.times.clear();
  now_ms = T0;
  fx::set_throttle(&r.fx, 1);
  fx::reset_frame_clock(&r.fx);
  r.run_until(920);
  check(r.panel.times.size() == 40, "back to throttle 1: 40 again, read " + std::to_string(r.panel.times.size()));
  check(fx::skipped_frames(&r.fx) == 0, "and a throttled interval skips nothing");
  fx::set_throttle(&r.fx, 0);
  check(fx::throttle(&r.fx) == 1, "throttle 0 counts as 1");
}

/* Late frames, the guard and the throttle together, and no allocation: a run of
 * skipped frames with the guard watching allocates nothing. */
void test_no_alloc_while_pacing(int w, int h) {
  printf("skip_late_frames and the guard, no allocation%s\n", at(w, h).c_str());
  reset_world(30);
  Rig &r = start_probe(w, h);
  r.fx.set_skip_late_frames(true);
  r.fx.set_render_limit(60, 5);
  r.tick();  // frame 0, where an effect may size its scratch
  const wfsim::AllocWindow window;
  r.run_until(2000);
  const uint64_t allocs = window.calls();  // before check() builds its strings
  check(allocs == 0, "no allocation over 2 s of paced frames, read " + std::to_string(allocs));
  check(fx::skipped_frames(&r.fx) > 0, "and frames were skipped");
}

}  // namespace

int main() {
  const int sizes[][2] = {{64, 64}, {128, 128}, {256, 64}};
  for (const auto &s : sizes) {
    test_default_gate(s[0], s[1]);
    test_skip_late(s[0], s[1]);
    test_skip_late_long(s[0], s[1]);
    test_guard_trips(s[0], s[1]);
    test_guard_needs_a_run(s[0], s[1]);
    test_guard_and_skip_through_a_crossfade(s[0], s[1]);
    test_throttle(s[0], s[1]);
    test_no_alloc_while_pacing(s[0], s[1]);
  }
  printf("%d failure(s)\n", failures);
  return failures;
}
