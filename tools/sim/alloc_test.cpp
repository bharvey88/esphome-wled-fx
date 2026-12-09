// Heap allocation tests for the engine.
//
// The simulator sweep (main.cpp) counts the allocations every frame of every
// effect makes and fails any after frame 0. This file proves that count means
// something and covers the one case the sweep cannot, an effect change:
//
// 1. Self-test, counter. Each kind of allocation the engine could make is made
//    once inside a window, and the window must see exactly the count written
//    next to it. A counter that silently counted nothing fails here.
// 2. Self-test, rule. Five probe effects, registered alongside the real ones,
//    run through Engine::render() under the same rule the sweep applies. The
//    ones built to allocate on every frame must be caught on every frame but
//    the first, and the one built to allocate only on its first frame must not
//    be caught at all. The expected counts follow from how each probe is
//    written, not from running it.
// 3. Effect changes. Every real effect is switched to the next one in the
//    registry and back, at 16x16 and 64x64, on its defaults and with all three
//    checkmarks on. The scratch block is kept across a change and grows only
//    when the new effect needs more (Segment::allocate_data), so A to B may
//    allocate once, exactly B's size, and only if B needs more than A did; and
//    B back to A must allocate nothing at all. Each effect's need is measured
//    on its own beforehand, on a fresh engine.
// 4. One-shot playback. Engine::play_once() of PS Fireworks over DNA, with
//    fades and until_dark, run to its end twenty times at each geometry. The
//    first frame of the first round may grow the scratch block to PS
//    Fireworks' size; nothing else may allocate: not play_once(), not a frame,
//    not the end that puts DNA back.
//
// Exit status is the number of failures.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../../components/wled_fx/wf_engine.h"
#include "../../components/wled_fx/wf_platform.h"
#include "../../components/wled_fx/wf_registry.h"
#include "alloc_count.h"

using namespace esphome::wled_fx;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

// Somewhere the optimiser has to assume a pointer escapes to, so a new and
// delete pair cannot be folded away.
void *volatile sink;

/* --- probe effects ----------------------------------------------------------
 *
 * Registered as their own group, so they go through the registry, set_effect()
 * and Engine::render() exactly as a real effect does. Each draws one pixel so
 * it is doing something an effect would do. */

void probe_first_frame_only(Segment &seg) {
  // The same size every frame: allocate_data() reuses the block after frame 0.
  if (!seg.allocate_data(256))
    return;
  seg.data[0]++;
  seg.set_pixel_color_xy(0, 0, 0xFF0000);
}

void probe_grow(Segment &seg) {
  // A bigger block on every frame, so every frame reallocates through
  // platform_alloc().
  if (!seg.allocate_data(64 + 16 * seg.call))
    return;
  seg.set_pixel_color_xy(0, 0, 0x00FF00);
}

void probe_vector(Segment &seg) {
  std::vector<uint8_t> tmp(32, 1);  // operator new, every frame
  sink = tmp.data();
  seg.set_pixel_color_xy(0, 0, tmp[0]);
}

void probe_malloc(Segment &seg) {
  void *p = std::malloc(48);  // plain malloc, every frame
  sink = p;
  std::free(p);
  seg.set_pixel_color_xy(0, 0, 0x0000FF);
}

void probe_string(Segment &seg) {
  std::string s(40, 'a');  // longer than any small string buffer, so heap
  sink = &s[0];
  seg.set_pixel_color_xy(0, 0, static_cast<uint32_t>(s.size()));
}

const EffectInfo PROBE_ENTRIES[] = {
    {"Probe First Frame Only@;;;12", probe_first_frame_only},
    {"Probe Grow@;;;12", probe_grow},
    {"Probe Vector@;;;12", probe_vector},
    {"Probe Malloc@;;;12", probe_malloc},
    {"Probe String@;;;12", probe_string},
};

}  // namespace

namespace esphome {
namespace wled_fx {
extern const EffectGroup EFFECT_GROUP_ALLOC_PROBE;
const EffectGroup EFFECT_GROUP_ALLOC_PROBE{"alloc_probe", PROBE_ENTRIES,
                                           sizeof(PROBE_ENTRIES) / sizeof(PROBE_ENTRIES[0])};
}  // namespace wled_fx
}  // namespace esphome

namespace {

constexpr uint32_t STEP_MS = 23;

/* --- 1. the counter -------------------------------------------------------- */

struct alignas(64) Aligned {
  char bytes[128];
};

void self_test_counter() {
  printf("Counter self-test\n");
  using wfsim::count_allocs;

  check(count_allocs([] {}) == 0, "nothing allocated: 0");
  check(count_allocs([] {
          int *p = new int(7);
          sink = p;
          delete p;
        }) == 1,
        "new int: 1");
  check(count_allocs([] {
          int *p = new int[5];
          sink = p;
          delete[] p;
        }) == 1,
        "new int[5]: 1");
  check(count_allocs([] {
          Aligned *p = new Aligned;
          sink = p;
          delete p;
        }) == 1,
        "new of a 64 byte aligned type: 1");
  check(count_allocs([] {
          std::vector<uint32_t> v(37);
          sink = v.data();
        }) == 1,
        "std::vector<uint32_t>(37): 1");
  check(count_allocs([] {
          std::vector<uint32_t> v;
          for (int i = 0; i < 3; i++)
            v.push_back(i);  // capacity 1, then 2, then 4
          sink = v.data();
        }) == 3,
        "std::vector push_back x3 from empty: 3");
  check(count_allocs([] {
          std::string s(100, 'x');
          sink = &s[0];
        }) == 1,
        "std::string of 100 characters: 1");
  check(count_allocs([] {
          void *p = std::malloc(16);
          sink = p;
          std::free(p);
        }) == 1,
        "malloc: 1");
  check(count_allocs([] {
          void *p = std::calloc(4, 16);
          sink = p;
          std::free(p);
        }) == 1,
        "calloc: 1");
  check(count_allocs([] {
          void *p = std::realloc(nullptr, 32);
          sink = p;
          p = std::realloc(p, 64);
          sink = p;
          std::free(p);
        }) == 2,
        "realloc from null, then realloc larger: 2");
  check(count_allocs([] {
          void *p = platform_alloc(1000);
          sink = p;
          platform_free(p);
        }) == 1,
        "platform_alloc: 1");
  check(count_allocs([] {
          bool internal = false;
          void *p = platform_alloc_fast(1000, &internal);
          sink = p;
          platform_free(p);
        }) == 1,
        "platform_alloc_fast: 1");

  // The bytes are counted too, which the failure messages print.
  const wfsim::AllocWindow window;
  void *p = std::malloc(123);
  sink = p;
  std::free(p);
  // Read before check() builds its message string, which allocates too.
  const bool bytes_ok = window.bytes() == 123 && window.last_size() == 123;
  check(bytes_ok, "malloc(123) is counted as 123 bytes");
}

/* --- 2. the rule, through the engine ---------------------------------------- */

void self_test_rule() {
  printf("Rule self-test, probe effects through Engine::render()\n");
  constexpr int FRAMES = 10;
  struct Expectation {
    const char *effect;
    int late_frames;  // frames after frame 0 that allocate
  };
  /* Known by construction. The first probe allocates its block on frame 0 and
   * asks for the same size afterwards, so only frame 0 allocates. The other
   * four allocate on every frame, so all nine frames after the first trip. */
  const Expectation expected[] = {
      {"Probe First Frame Only", 0},
      {"Probe Grow", FRAMES - 1},
      {"Probe Vector", FRAMES - 1},
      {"Probe Malloc", FRAMES - 1},
      {"Probe String", FRAMES - 1},
  };
  for (const Expectation &e : expected) {
    Engine engine;
    if (!engine.init(16, 16) || !engine.set_effect(e.effect)) {
      check(false, std::string(e.effect) + ": could not start");
      continue;
    }
    int late = 0;
    uint64_t first = 0;
    uint32_t now = 1000;
    for (int f = 0; f < FRAMES; f++) {
      const uint64_t calls = wfsim::count_allocs([&] { engine.render(now); });
      now += STEP_MS;
      if (f == 0)
        first = calls;
      if (calls > 0 && !wfsim::frame_may_allocate(f))
        late++;
    }
    char line[160];
    snprintf(line, sizeof(line), "%s: %d of %d frames after the first allocate (expected %d), frame 0 made %llu",
             e.effect, late, FRAMES - 1, e.late_frames, static_cast<unsigned long long>(first));
    check(late == e.late_frames && first >= 1, line);
  }
}

/* --- 3. effect changes ------------------------------------------------------ */

struct Pass {
  const char *label;
  bool checks_on;
};

void start(Engine &engine, const Pass &pass) {
  platform_seed_random(0xC0FFEEu);
  if (pass.checks_on) {
    engine.set_check1(true);
    engine.set_check2(true);
    engine.set_check3(true);
  }
}

// Runs `frames` frames and returns the largest scratch block the effect asked
// for along the way.
size_t run(Engine &engine, int frames, uint32_t &now) {
  size_t peak = engine.segment().data_size();
  for (int f = 0; f < frames; f++) {
    engine.render(now);
    now += STEP_MS;
    if (engine.segment().data_size() > peak)
      peak = engine.segment().data_size();
  }
  return peak;
}

struct Geometry {
  std::string label;
  uint16_t w, h;
};

struct SwitchTotals {
  int effects{0};
  int pairs{0};
  int grew{0};             // changes expected to allocate once
  uint64_t allocations{0};  // allocations seen across every change
};

/* 2D sizes only. On a strip the 2D particle effects free the scratch block
 * outright (initParticleSystem2D calls deallocate_data() when the segment is
 * not 2D), so "the block never shrinks" is not the rule there, and an effect
 * after one of them allocates again. That is a free on an effect change, not
 * an allocation per frame, and docs/MEMORY.md says so. */
void switch_test(SwitchTotals &totals, const std::vector<Geometry> &geometries) {
  constexpr int LEG_FRAMES = 16;
  const Pass passes[] = {{"defaults", false}, {"checks", true}};

  std::vector<std::string> names;
  for (size_t gi = 0; gi < EffectRegistry::group_count(); gi++) {
    const EffectGroup &group = EffectRegistry::group(gi);
    if (strcmp(group.group_name, "alloc_probe") == 0)
      continue;
    for (size_t i = 0; i < group.count; i++) {
      char name[64];
      effect_name(group.entries[i], name, sizeof(name));
      names.emplace_back(name);
    }
  }
  totals.effects = static_cast<int>(names.size());
  printf("Effect changes: %d effects, each to the next and back, %d frames a leg\n", totals.effects, LEG_FRAMES);

  for (const auto &geo : geometries) {
    for (const Pass &pass : passes) {
      // Each effect's own need, on a fresh engine.
      std::vector<size_t> need(names.size(), 0);
      for (size_t i = 0; i < names.size(); i++) {
        Engine engine;
        start(engine, pass);
        if (!engine.init(geo.w, geo.h) || !engine.set_effect(names[i].c_str())) {
          check(false, names[i] + ": could not start");
          continue;
        }
        uint32_t now = 1000;
        need[i] = run(engine, LEG_FRAMES, now);
      }
      // The high-water mark a device that visits every effect ends up holding.
      size_t largest = 0, users = 0;
      for (size_t i = 0; i < names.size(); i++) {
        if (need[i] > need[largest])
          largest = i;
        if (need[i] > 0)
          users++;
      }
      printf("  %s %s: %zu effects use a scratch block, largest %zu bytes (%s)\n", geo.label.c_str(), pass.label, users,
             need[largest], names[largest].c_str());

      for (size_t i = 0; i < names.size(); i++) {
        const size_t j = (i + 1) % names.size();
        const char *a = names[i].c_str();
        const char *b = names[j].c_str();
        Engine engine;
        start(engine, pass);
        if (!engine.init(geo.w, geo.h) || !engine.set_effect(a))
          continue;  // reported above
        uint32_t now = 1000;
        run(engine, LEG_FRAMES, now);

        // A to B: once, of exactly B's size, and only if B needs more than A.
        const bool grows = need[j] > need[i];
        wfsim::AllocWindow to_b;
        engine.set_effect(b);
        run(engine, LEG_FRAMES, now);
        const uint64_t to_b_calls = to_b.calls();
        const bool to_b_ok = grows ? (to_b_calls == 1 && to_b.last_size() == need[j]) : to_b_calls == 0;

        // B back to A: the block is at least as big as either needs, so nothing.
        wfsim::AllocWindow back;
        engine.set_effect(a);
        run(engine, LEG_FRAMES, now);
        const uint64_t back_calls = back.calls();

        totals.pairs++;
        totals.allocations += to_b_calls + back_calls;
        if (grows)
          totals.grew++;
        if (!to_b_ok) {
          fprintf(stderr,
                  "FAIL %s %s: %s (%zu bytes) to %s (%zu bytes) made %llu allocation(s), last %zu bytes; "
                  "expected %s\n",
                  geo.label.c_str(), pass.label, a, need[i], b, need[j], static_cast<unsigned long long>(to_b_calls),
                  to_b.last_size(), grows ? "1 of B's size" : "0");
          failures++;
        }
        if (back_calls != 0) {
          fprintf(stderr, "FAIL %s %s: %s back to %s made %llu allocation(s), last %zu bytes; expected 0\n",
                  geo.label.c_str(), pass.label, b, a, static_cast<unsigned long long>(back_calls), back.last_size());
          failures++;
        }
      }
    }
  }
}

/* --- 4. one-shot playback ---------------------------------------------------- */

struct OneShotTotals {
  int rounds{0};
  uint64_t late_allocations{0};
};

void one_shot_test(OneShotTotals &totals, const std::vector<Geometry> &geometries) {
  constexpr int ROUNDS = 20;
  printf("One-shot playback: PS Fireworks over DNA, %d rounds a geometry\n", ROUNDS);
  const size_t dna = static_cast<size_t>(EffectRegistry::index_of("DNA"));
  for (const auto &geo : geometries) {
    Engine engine;
    platform_seed_random(0xC0FFEEu);
    if (!engine.init(geo.w, geo.h) || !engine.set_effect("DNA")) {
      check(false, geo.label + ": could not start DNA");
      continue;
    }
    OneShotRequest shot;
    shot.effect_index = static_cast<size_t>(EffectRegistry::index_of("PS Fireworks"));
    shot.duration_ms = 600;
    shot.fade_in_ms = 100;
    shot.fade_out_ms = 200;
    shot.until_dark = true;
    shot.set_control(OVERRIDE_PALETTE, 6);
    uint32_t now = 1000;
    run(engine, 4, now);
    uint64_t late = 0;
    int ended = 0;
    for (int round = 0; round < ROUNDS; round++) {
      // play_once() itself, then every frame, each counted on its own.
      uint64_t calls = wfsim::count_allocs([&] { engine.play_once(shot); });
      for (int f = 0; f < 40 && engine.one_shot_active(); f++) {
        const uint64_t frame_calls = wfsim::count_allocs([&] { engine.render(now); });
        now += STEP_MS;
        // Round 0, frame 0 is where PS Fireworks sizes its particle system.
        if (!(round == 0 && f == 0))
          calls += frame_calls;
      }
      if (engine.take_one_shot_ended())
        ended++;
      calls += wfsim::count_allocs([&] { run(engine, 4, now); });
      late += calls;
    }
    totals.rounds += ROUNDS;
    totals.late_allocations += late;
    const bool back = engine.effect_index() == dna;
    char line[200];
    snprintf(line, sizeof(line), "%s: %d of %d one-shots ended, back on %s, %llu allocation(s) after the first frame",
             geo.label.c_str(), ended, ROUNDS, back ? "DNA" : "something else", static_cast<unsigned long long>(late));
    check(ended == ROUNDS && late == 0 && back, line);
  }
}

/* --- 5. figures for docs/MEMORY.md ----------------------------------------
 *
 * Not a test. The device keeps a few things on the heap that are sized from
 * the registry, and this prints them from the registry so the document quotes
 * a measured figure rather than a count by hand. */
void memory_figures() {
  size_t all = 0, panel = 0, strip = 0, panel_count = 0, strip_count = 0, longer_than_sso = 0, longest = 0;
  size_t total = 0;
  for (size_t gi = 0; gi < EffectRegistry::group_count(); gi++) {
    const EffectGroup &group = EffectRegistry::group(gi);
    if (strcmp(group.group_name, "alloc_probe") == 0)
      continue;
    for (size_t i = 0; i < group.count; i++) {
      char name[64];
      const size_t len = effect_name(group.entries[i], name, sizeof(name));
      total++;
      all += len + 1;
      if (effect_available(group.entries[i], true, false)) {
        panel += len + 1;
        panel_count++;
      }
      if (effect_available(group.entries[i], false, false)) {
        strip += len + 1;
        strip_count++;
      }
      // libstdc++ keeps up to 15 characters inside the std::string itself.
      if (len > 15)
        longer_than_sso++;
      if (len > longest)
        longest = len;
    }
  }
  printf("\nFigures for docs/MEMORY.md\n");
  printf("  effect select name arena: %zu bytes for all %zu effects, %zu for the %zu a 2D output offers, "
         "%zu for the %zu a 1D output offers\n",
         all, total, panel, panel_count, strip, strip_count);
  printf("  effect names longer than 15 characters (a heap std::string when copied): %zu of %zu, longest %zu\n",
         longer_than_sso, total, longest);
}

}  // namespace

// Usage: wled_fx_alloc_test [--size WxH]. --size replaces the two default
// geometries for the effect change test, to measure another panel size.
int main(int argc, char **argv) {
  std::vector<Geometry> geometries = {{"16x16", 16, 16}, {"64x64", 64, 64}};
  for (int i = 1; i < argc; i++) {
    int w = 0, h = 0;
    if (strcmp(argv[i], "--size") == 0 && i + 1 < argc && sscanf(argv[i + 1], "%dx%d", &w, &h) == 2 && w > 1 &&
        h > 1) {
      geometries.assign(1, Geometry{argv[++i], static_cast<uint16_t>(w), static_cast<uint16_t>(h)});
    } else {
      fprintf(stderr, "usage: wled_fx_alloc_test [--size WxH], a 2D size\n");
      return 2;
    }
  }

  self_test_counter();
  self_test_rule();
  const int self_test_failures = failures;
  if (self_test_failures != 0) {
    // A counter that cannot be trusted makes the rest meaningless.
    printf("\nself-test failed, %d failure(s); not running the effect change test\n", self_test_failures);
    return failures;
  }

  SwitchTotals totals;
  switch_test(totals, geometries);
  OneShotTotals one_shots;
  one_shot_test(one_shots, geometries);
  printf("\n%d effect(s), %d change(s) each way, %d expected to grow the block, %llu allocation(s) seen; "
         "%d one-shot(s), %llu allocation(s) after the first frame; %d failure(s)\n",
         totals.effects, totals.pairs, totals.grew, static_cast<unsigned long long>(totals.allocations),
         one_shots.rounds, static_cast<unsigned long long>(one_shots.late_allocations), failures);
  memory_figures();
  return failures;
}
