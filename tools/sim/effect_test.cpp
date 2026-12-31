// Behaviour tests for the engine that the contact sheet run cannot express.
//
// The main simulator answers "does every effect draw something without walking
// off the end of the canvas". These are the questions that need a specific
// effect at a specific size over a specific number of frames, and that a still
// image would not have caught: which way Scrolling Text moves, whether a
// control the user moved leaks into the next effect, whether custom3 is
// really the five bit value the effects treat it as, whether the effects
// with timers keep going when millis() wraps, whether Stream holds still
// within a step after an hour, whether Drift draws the same picture after
// weeks, whether Gravimeter brightens with the
// volume all the way up, what Meteor's and PS Hourglass's new options do, and
// whether the effects from outside WLED 16.0.1's FX.cpp (Xmas Twinkle, Morse
// Code and the ones from its usermods), Blurz Plus, Pong and 3D Cube do what
// their controls say.
//
// Exit status is the number of failures.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "../../components/wled_fx/wf_clock.h"
#include "../../components/wled_fx/wf_engine.h"
#include "../../components/wled_fx/wf_math.h"
#include "../../components/wled_fx/wf_palettes.h"
#include "../../components/wled_fx/wf_particle.h"
#include "../../components/wled_fx/wf_audio.h"
#include "../../components/wled_fx/wf_registry.h"

using namespace esphome::wled_fx;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

struct Frame {
  int width{0};
  int height{0};
  std::vector<uint8_t> lit;  // one byte per pixel, non-zero when the pixel is on
};

Frame capture(const Canvas &canvas) {
  Frame f;
  f.width = canvas.width();
  f.height = canvas.height();
  f.lit.resize(static_cast<size_t>(f.width) * f.height);
  for (size_t i = 0; i < f.lit.size(); i++)
    f.lit[i] = (canvas.get(i) & 0x00FFFFFFu) != 0 ? 1 : 0;
  return f;
}

struct Bounds {
  int min_x{0}, max_x{0}, min_y{0}, max_y{0};
  size_t count{0};
  bool empty() const { return this->count == 0; }
  int width() const { return this->max_x - this->min_x + 1; }
  int height() const { return this->max_y - this->min_y + 1; }
};

Bounds bounds_of(const Frame &f) {
  Bounds b;
  b.min_x = f.width;
  b.min_y = f.height;
  b.max_x = -1;
  b.max_y = -1;
  for (int y = 0; y < f.height; y++) {
    for (int x = 0; x < f.width; x++) {
      if (!f.lit[static_cast<size_t>(y) * f.width + x])
        continue;
      b.count++;
      if (x < b.min_x)
        b.min_x = x;
      if (x > b.max_x)
        b.max_x = x;
      if (y < b.min_y)
        b.min_y = y;
      if (y > b.max_y)
        b.max_y = y;
    }
  }
  return b;
}

/* The (dx, dy) that lines frame `a` up with frame `b` best, searched over a
 * small window. This is what says "the picture moved sideways" rather than
 * "some pixels changed", which is the whole question for a scrolling effect. */
void best_shift(const Frame &a, const Frame &b, int range, int &out_dx, int &out_dy) {
  long best_score = -1;
  int best_distance = 0;
  out_dx = 0;
  out_dy = 0;
  for (int dy = -range; dy <= range; dy++) {
    for (int dx = -range; dx <= range; dx++) {
      long score = 0;
      for (int y = 0; y < a.height; y++) {
        const int sy = y + dy;
        if (sy < 0 || sy >= a.height)
          continue;
        for (int x = 0; x < a.width; x++) {
          const int sx = x + dx;
          if (sx < 0 || sx >= a.width)
            continue;
          if (a.lit[static_cast<size_t>(y) * a.width + x] && b.lit[static_cast<size_t>(sy) * a.width + sx])
            score++;
        }
      }
      // Ties go to the smaller shift, so a still picture reads as (0, 0)
      // rather than as whichever corner of the search window came first.
      const int distance = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
      if (score > best_score || (score == best_score && distance < best_distance)) {
        best_score = score;
        best_distance = distance;
        out_dx = dx;
        out_dy = dy;
      }
    }
  }
}

// Renders `frames` frames at WLED's nominal 23 ms and hands back the last one.
Frame run(Engine &engine, int frames, uint32_t &now) {
  Frame last;
  for (int i = 0; i < frames; i++) {
    engine.render(now);
    now += 23;
    last = capture(engine.canvas());
  }
  return last;
}

// --- Scrolling Text ---------------------------------------------------------

void test_scrolling_text() {
  printf("Scrolling Text\n");

  const EffectInfo *info = EffectRegistry::find("Scrolling Text");
  if (info == nullptr) {
    check(false, "Scrolling Text is registered");
    return;
  }

  /* WLED packs the rotation into custom3, which is a five bit control: the
   * effect maps 0..31 onto -2..+2 and 16 is the metadata default, so the text
   * has to come out upright with no control touched. A custom3 declared or
   * published on a 0..255 range would land in the rotated part of that map. */
  const EffectDefaults defaults = effect_defaults(*info);
  check(defaults.custom3 == 16, "custom3 defaults to 16");
  check(wf_map(defaults.custom3, 0, 31, -2, 2) == 0, "the default custom3 is no rotation");

  /* Long enough not to fit across 64 columns, which is the branch that
   * scrolls. WLED positions text that does fit in the centre and leaves it
   * there, so the short case is tested separately below rather than treated
   * as a bug. */
  {
    Engine engine;
    check(engine.init(64, 64), "64x64 canvas");
    check(engine.set_effect("Scrolling Text"), "selected by name");
    engine.set_text("WLED FX SCROLLING TEXT");

    uint32_t now = 1000;
    run(engine, 40, now);  // let the first scroll step land
    const Frame a = capture(engine.canvas());
    run(engine, 40, now);
    const Frame b = capture(engine.canvas());

    const Bounds ba = bounds_of(a);
    check(!ba.empty(), "something is drawn");
    // A 6x8 font upright is eight rows tall. Rotated ninety degrees each glyph
    // would be six rows tall and eight columns wide, so the row extent is what
    // tells the two apart without depending on which glyphs are on screen.
    check(ba.height() <= 8, "the glyphs are upright, not rotated on their side");

    int dx = 0, dy = 0;
    best_shift(a, b, 12, dx, dy);
    printf("      shift over 40 frames: dx=%d dy=%d\n", dx, dy);
    check(dx < 0, "the text moves right to left");
    check(dy == 0, "the text does not drift up or down");
  }

  // Text that fits is centred and still, which is what WLED does. The hardware
  // review read this as a fault, so it is written down here as the expectation.
  {
    Engine engine;
    engine.init(64, 64);
    engine.set_effect("Scrolling Text");
    engine.set_text("WLED FX");

    uint32_t now = 1000;
    run(engine, 40, now);
    const Frame a = capture(engine.canvas());
    run(engine, 80, now);
    const Frame b = capture(engine.canvas());

    int dx = 0, dy = 0;
    best_shift(a, b, 12, dx, dy);
    check(dx == 0 && dy == 0, "text that fits the panel is held still");
    const Bounds ba = bounds_of(a);
    const int left_margin = ba.min_x;
    const int right_margin = 63 - ba.max_x;
    check(left_margin > 0 && right_margin > 0 && (left_margin - right_margin) <= 1 &&
              (right_margin - left_margin) <= 1,
          "text that fits the panel is centred");
  }

  /* Intensity is the one control that changes which of those two branches
   * runs, which is why a value left over from the previous effect was enough
   * to make the text travel down the panel instead of across it. */
  {
    Engine engine;
    engine.init(64, 64);
    engine.set_effect("Scrolling Text");
    engine.set_text("WLED FX");
    engine.set_intensity(255);

    uint32_t now = 1000;
    run(engine, 20, now);
    const Frame a = capture(engine.canvas());
    // Ten frames, because the vertical sweep crosses the whole panel in about
    // three seconds and a longer gap would run off the bottom.
    run(engine, 10, now);
    const Frame b = capture(engine.canvas());
    int dx = 0, dy = 0;
    best_shift(a, b, 20, dx, dy);
    printf("      with intensity pinned at 255: dx=%d dy=%d\n", dx, dy);
    check(dy > 0, "intensity 255 is what makes it travel down the panel");
  }
}

// --- controls ---------------------------------------------------------------

void test_control_defaults() {
  printf("Controls\n");

  // Sticky is the default, which is what a control pinned in YAML needs.
  {
    Engine engine;
    engine.init(16, 16);
    engine.set_effect("Scrolling Text");
    engine.set_intensity(255);
    engine.set_custom3(7);
    engine.set_effect("Matrix");
    check(engine.segment().intensity == 255, "a pinned intensity survives an effect change");
    check(engine.segment().custom3 == 7, "a pinned custom3 survives an effect change");
  }

  // With sticky off a control belongs to the effect it was set on.
  {
    Engine engine;
    engine.init(16, 16);
    engine.set_sticky_controls(false);
    engine.set_effect("Scrolling Text");
    engine.set_intensity(255);
    engine.set_custom3(7);
    check(engine.segment().intensity == 255, "the value still applies to the running effect");

    engine.set_effect("Matrix");
    const EffectDefaults matrix = effect_defaults(*EffectRegistry::find("Matrix"));
    check(engine.segment().intensity == matrix.intensity, "intensity is refilled from the new effect");
    check(engine.segment().custom3 == matrix.custom3, "custom3 is refilled from the new effect");

    engine.set_effect("Scrolling Text");
    const EffectDefaults text = effect_defaults(*EffectRegistry::find("Scrolling Text"));
    check(engine.segment().intensity == text.intensity, "and from this one when it comes back");
  }

  // custom3 is five bits everywhere: the setter clamps and no effect declares a
  // default outside the range the effects divide down.
  {
    Engine engine;
    engine.init(16, 16);
    engine.set_effect("Scrolling Text");
    engine.set_custom3(200);
    check(engine.segment().custom3 == 31, "set_custom3 clamps to 31");

    size_t out_of_range = 0;
    std::string names;
    for (size_t i = 0; i < EffectRegistry::count(); i++) {
      const EffectInfo *info = EffectRegistry::at(i);
      if (effect_defaults(*info).custom3 > 31) {
        char buffer[64];
        effect_name(*info, buffer, sizeof(buffer));
        names += std::string(names.empty() ? "" : ", ") + buffer;
        out_of_range++;
      }
    }
    check(out_of_range == 0,
          std::string("no effect declares a c3 default above 31") + (names.empty() ? std::string() : ": " + names));
  }
}

// --- palette defaults -------------------------------------------------------

/* Round 2 findings R2-2 and R2-3, the two halves of WLED's odd palette rule.
 *
 * Palette 0 is not Party: it is "whatever this effect declared", resolved at
 * load time (FX_fcn.cpp:234). And selecting an effect whose metadata declares
 * no palette leaves the palette where it was (FX_fcn.cpp:617), which is 112 of
 * the effects here.
 *
 * Both were proved on a real device: Fire 2012 at pal=0 and at pal=35 are the
 * same picture, and Ripple selected after Fire 2012 stays on 35. */
void test_palette_defaults() {
  printf("Palette defaults\n");

  // The palette the running effect would actually draw from, rendered out of
  // the segment so the comparison is on the resolved palette and not on the ID.
  auto loaded = [](Engine &engine) {
    CRGBPalette16 out{};
    load_palette(out, engine.segment().palette, engine.segment().colors, CRGBPalette16{},
                 engine.segment().default_palette);
    return out;
  };
  auto same = [](const CRGBPalette16 &a, const CRGBPalette16 &b) {
    for (int i = 0; i < 16; i++) {
      if (a[i].r != b[i].r || a[i].g != b[i].g || a[i].b != b[i].b)
        return false;
    }
    return true;
  };

  /* Declared palette against "Default" on the same effect, over the three the
   * device was probed with plus two more from other families. */
  struct Case {
    const char *effect;
    uint8_t declared;
  };
  const Case cases[] = {
      {"Fire 2012", 35}, {"Glitter", 11}, {"Flow Stripe", 11}, {"Firenoise", 66}, {"Pacifica", 51},
  };
  for (const auto &c : cases) {
    if (EffectRegistry::find(c.effect) == nullptr) {
      check(false, std::string(c.effect) + " is registered");
      continue;
    }
    Engine engine;
    engine.init(16, 16);
    engine.set_effect(c.effect);
    const EffectDefaults d = effect_defaults(*EffectRegistry::find(c.effect));
    check(d.palette == c.declared, std::string(c.effect) + " declares its palette in its metadata");
    check(engine.segment().palette == c.declared, std::string(c.effect) + " loads it on selection");
    const CRGBPalette16 declared = loaded(engine);
    engine.set_palette(0);
    check(same(loaded(engine), declared),
          std::string(c.effect) + " on \"Default\" renders the palette it declared, not Party");
  }

  /* An effect that declares none resolves "Default" to Party, which is what
   * upstream's `if (sOpt <= 0) sOpt = 6;` means. */
  {
    Engine engine;
    engine.init(16, 16);
    engine.set_effect("Ripple");
    check(effect_defaults(*EffectRegistry::find("Ripple")).palette < 0, "Ripple declares no palette");
    check(engine.segment().default_palette == 6, "so \"Default\" on it is Party, upstream's fallback");
    engine.set_palette(0);
    CRGBPalette16 party{};
    load_palette(party, 6, engine.segment().colors, CRGBPalette16{});
    check(same(loaded(engine), party), "and it renders as Party");
  }

  // An effect change does not throw the palette away unless the new effect
  // names one of its own.
  {
    Engine engine;
    engine.init(16, 16);
    engine.set_sticky_controls(false);
    engine.set_effect("Fire 2012");
    check(engine.segment().palette == 35, "Fire 2012 loads palette 35");
    engine.set_effect("Ripple");
    check(engine.segment().palette == 35, "Ripple declares no palette, so 35 stays");
    engine.set_effect("Colortwinkles");
    check(engine.segment().palette == 35, "and through a second effect that declares none");
    engine.set_effect("Glitter");
    check(engine.segment().palette == 11, "an effect that does declare one still loads it");
  }

  /* The count itself, against the metadata. The device readback in round 2 put
   * it at 112 of the 216 effects it offers; this build has a few more. */
  {
    size_t declared = 0;
    size_t silent = 0;
    for (size_t i = 0; i < EffectRegistry::count(); i++) {
      if (effect_defaults(*EffectRegistry::at(i)).palette >= 0)
        declared++;
      else
        silent++;
    }
    printf("  %zu effects declare a palette, %zu leave it alone\n", declared, silent);
    /* Stock WLED 16.0.1 declares `pal=` on 59 of its 216 metadata strings, and
     * this build on 69 of 238, the extras being five WLED-MM effects and five
     * from WLED's usermods. Round 2
     * reported "104 of 223 declare pal=" and "112 of 216 reset the palette".
     * Those came from a device readback taken during a capture run, where the
     * palette an effect inherits is whatever the effect before it left, so
     * they count carried-over values and not declarations. The behaviour is
     * real and was reproduced on the device directly; the counts are not. */
    check(declared == 69 && silent == 169, "the counts are upstream's 59 plus five MM and five usermod effects");
  }

  // si and m12 are the other two keys upstream only applies when present.
  {
    Engine engine;
    engine.init(16, 16);
    engine.set_effect("Matrix");
    const uint8_t before = engine.segment().sound_sim;
    engine.set_effect("Ripple");
    check(engine.segment().sound_sim == before, "an effect with no si= leaves the sound simulation alone");
    size_t bad = 0;
    for (size_t i = 0; i < EffectRegistry::count(); i++) {
      const EffectDefaults d = effect_defaults(*EffectRegistry::at(i));
      if (d.map1d2d > 7 || d.sound_sim > 3)
        bad++;
    }
    check(bad == 0, "every declared m12 and si is inside upstream's constrain()");
  }
}

// --- the whole palette list -------------------------------------------------

/* Two rounds of verification compared every effect against a real WLED device
 * on that effect's own default palette, which left 71 of the 72 palettes
 * unmeasured. This is the part of that gap a host test can close: every
 * palette index resolves to the table upstream's tables say it should, the
 * four dynamic palettes follow the segment colours, and a palette-driven
 * effect renders at a brightness tied to the palette it was given. The other
 * part, the same sweep against a device, is tools/compare/palette_sweep.py. */
void test_palette_sweep() {
  printf("Palette sweep\n");

  uint32_t colors[3] = {0xFFA000, 0x000000, 0x000000};  // WLED's DEFAULT_COLOR and two empty slots
  const CRGBPalette16 no_random{};

  auto entry_is = [](const CRGBPalette16 &pal, int i, uint32_t rgb) {
    return pal[i].r == R(rgb) && pal[i].g == G(rgb) && pal[i].b == B(rgb);
  };
  /* The far end of a gradient is one accumulated fixed point step short of the
   * colour it was built from: upstream's fill_gradient_RGB walks a 16.16 delta
   * that it floors, so a green of 160 over seven steps arrives as 159. Exact
   * for a flat fill, within a couple of counts for an endpoint. */
  auto entry_near = [](const CRGBPalette16 &pal, int i, uint32_t rgb) {
    return std::abs(pal[i].r - static_cast<int>(R(rgb))) <= 2 &&
           std::abs(pal[i].g - static_cast<int>(G(rgb))) <= 2 &&
           std::abs(pal[i].b - static_cast<int>(B(rgb))) <= 2;
  };

  /* What a palette is worth, as the mean of its own 256 interpolated samples
   * measured the way the capture harness measures a frame: the largest of the
   * three channels. This is the number a render of that palette is held
   * against below, so a palette that loads as black, as Party, or as a
   * quarter of itself cannot pass. */
  auto palette_value = [](const CRGBPalette16 &pal) {
    uint32_t sum = 0;
    for (int i = 0; i < 256; i++) {
      const CRGBW c = ColorFromPalette(pal, static_cast<unsigned>(i), 255, LINEARBLEND);
      sum += std::max(c.r, std::max(c.g, c.b));
    }
    return static_cast<double>(sum) / 256.0;
  };

  // Every palette the select offers resolves to something, and to something
  // different from its neighbours.
  {
    const size_t count = palette_count();
    check(count == 73, "the select offers upstream's 72 palettes and Fireworks");
    size_t black = 0;
    size_t flat = 0;
    size_t same_as_party = 0;
    CRGBPalette16 party{};
    load_palette(party, 6, colors, no_random, 6);
    for (size_t p = 0; p < count; p++) {
      CRGBPalette16 pal{};
      load_palette(pal, static_cast<uint8_t>(p), colors, no_random, 6);
      if (palette_value(pal) < 1.0)
        black++;
      bool varies = false;
      for (int i = 1; i < 16; i++) {
        if (pal[i].r != pal[0].r || pal[i].g != pal[0].g || pal[i].b != pal[0].b)
          varies = true;
      }
      if (!varies)
        flat++;
      if (p >= 6 && p != 6 && pal == party)
        same_as_party++;
    }
    /* Palette 1 is the random palette, which is black when none has been
     * generated, and palette 2 is one colour by definition. Nothing else may
     * be black or flat, and no named palette may collapse onto Party, which
     * is what a lost `_default_palette` or a dropped table would look like. */
    check(black == 1, "only the ungenerated random palette resolves to black");
    check(flat == 2, "only the random palette and \"* Color 1\" are one flat colour");
    check(same_as_party == 0, "no other palette resolves to Party");
  }

  // The four dynamic palettes are built from the segment colours, and follow
  // them when they change.
  {
    CRGBPalette16 pal{};
    load_palette(pal, 2, colors, no_random, 6);
    bool all_primary = true;
    for (int i = 0; i < 16; i++)
      all_primary &= entry_is(pal, i, 0xFFA000);
    check(all_primary, "\"* Color 1\" is the primary colour in all sixteen entries");

    load_palette(pal, 3, colors, no_random, 6);
    check(entry_is(pal, 0, 0xFFA000) && entry_is(pal, 15, 0x000000),
          "\"* Colors 1&2\" runs from the primary to the secondary");

    load_palette(pal, 4, colors, no_random, 6);
    check(entry_is(pal, 0, 0x000000) && entry_near(pal, 15, 0xFFA000),
          "\"* Color Gradient\" runs from the tertiary to the primary");

    load_palette(pal, 5, colors, no_random, 6);
    check(entry_is(pal, 0, 0xFFA000) && entry_is(pal, 15, 0x000000),
          "\"* Colors Only\" is the primary then the secondary, with no tertiary set");

    uint32_t moved[3] = {0x00FF00, 0x0000FF, 0x000000};
    load_palette(pal, 2, moved, no_random, 6);
    check(entry_is(pal, 0, 0x00FF00), "and a new primary colour moves them");
    load_palette(pal, 3, moved, no_random, 6);
    check(entry_is(pal, 0, 0x00FF00) && entry_near(pal, 15, 0x0000FF), "including the two colour one");

    CRGBPalette16 marker{};
    for (int i = 0; i < 16; i++)
      marker[i] = CRGB(1 + i, 2, 3);
    load_palette(pal, 1, colors, marker, 6);
    check(pal == marker, "\"* Random Cycle\" is the shared random palette, not a copy of something else");
  }

  /* "* Random Cycle" reaches each palette it generates and then holds it,
   * which is what upstream's blend budget buys. Blending once a frame instead
   * takes longer than the five second change interval, so the palette never
   * arrives and the effect is a permanent half-blended drift. */
  {
    RandomPalette rp;
    uint32_t now = 0;
    for (int i = 0; i < 44; i++) {  // just past the 750 ms blend window
      rp.step(now, 23);
      now += 23;
    }
    const CRGBPalette16 settled = rp.current();
    for (int i = 0; i < 100; i++) {  // on to about 3.3 s, still before the change
      rp.step(now, 23);
      now += 23;
    }
    check(rp.current() == settled, "\"* Random Cycle\" arrives at a palette and holds it");
    while (now < 6200) {  // past the five second change, and its blend window
      rp.step(now, 23);
      now += 23;
    }
    check(!(rp.current() == settled), "and has moved to a new one five seconds later");
  }

  // Names and IDs agree in both directions, which is what the select's
  // name-to-index lookup relies on.
  {
    size_t bad = 0;
    for (size_t p = 0; p < palette_count(); p++) {
      if (palette_id_by_name(PALETTE_NAMES[p]) != static_cast<int>(p))
        bad++;
    }
    check(bad == 0, "every palette name resolves back to its own index");
    check(palette_id_by_name("oCeAn") == 9, "and the lookup is case insensitive");
    check(palette_id_by_name("Nonesuch") < 0, "an unknown name is rejected rather than guessed at");
  }

  /* The render. "Palette" lays the palette straight across the panel and
   * "Noise 1" reads it through a noise field, so between them they sample
   * every entry. What each one draws has to track the palette it was handed:
   * the bounds are wide because an effect is free to weight the palette
   * unevenly, and narrow enough that a palette rendering at a fraction of
   * itself, or not at all, fails. */
  {
    const char *effects[] = {"Palette", "Noise 1"};
    for (const char *name : effects) {
      if (EffectRegistry::find(name) == nullptr) {
        check(false, std::string(name) + " is registered");
        continue;
      }
      double worst_low = 99.0, worst_high = 0.0;
      int worst_low_pal = -1, worst_high_pal = -1;
      size_t outside = 0;
      for (size_t p = 6; p < palette_count(); p++) {  // the 66 named palettes
        Engine engine;
        engine.init(32, 32);
        engine.set_effect(name);
        engine.set_palette(static_cast<uint8_t>(p));
        uint32_t now = 1000;
        for (int f = 0; f < 40; f++) {
          engine.render(now);
          now += 23;
        }
        const Canvas &canvas = engine.canvas();
        uint64_t sum = 0;
        for (size_t i = 0; i < canvas.size(); i++) {
          const uint32_t c = canvas.get(i);
          sum += std::max(R(c), std::max(G(c), B(c)));
        }
        const double drawn = static_cast<double>(sum) / static_cast<double>(canvas.size());
        CRGBPalette16 pal{};
        load_palette(pal, static_cast<uint8_t>(p), colors, no_random, 6);
        const double expected = palette_value(pal);
        const double ratio = expected > 0.0 ? drawn / expected : 0.0;
        if (ratio < worst_low) {
          worst_low = ratio;
          worst_low_pal = static_cast<int>(p);
        }
        if (ratio > worst_high) {
          worst_high = ratio;
          worst_high_pal = static_cast<int>(p);
        }
        if (ratio < 0.70 || ratio > 1.30)
          outside++;
      }
      printf("  %s: dimmest %.2f of its palette (%s), brightest %.2f (%s)\n", name, worst_low,
             worst_low_pal >= 0 ? PALETTE_NAMES[worst_low_pal] : "-", worst_high,
             worst_high_pal >= 0 ? PALETTE_NAMES[worst_high_pal] : "-");
      check(outside == 0,
            std::string(name) + " renders every named palette at 0.70 to 1.30 of that palette's own value");
    }
  }
}

// --- control labels ---------------------------------------------------------

void test_labels() {
  printf("Control labels\n");
  struct Case {
    const char *effect;
    const char *controls;
    const char *colors;
  };
  // Read straight out of the WLED metadata these effects carry, so a change to
  // the parser that quietly drops a label shows up here.
  const Case cases[] = {
      {"Matrix",
       "Effect speed \xC2\xB7 Effect intensity: Spawning rate \xC2\xB7 Custom 1: Trail \xC2\xB7 Check 1: Custom color",
       "Color 1: Spawn \xC2\xB7 Color 2: Trail"},
      {"Solid", "Effect speed \xC2\xB7 Effect intensity",
       "Palette: Color palette \xC2\xB7 Color 1: Fx \xC2\xB7 Color 2: Bg \xC2\xB7 Color 3: Cs"},
  };
  for (const Case &c : cases) {
    const EffectInfo *info = EffectRegistry::find(c.effect);
    if (info == nullptr) {
      check(false, std::string(c.effect) + " is registered");
      continue;
    }
    char buffer[256];
    format_effect_controls(*info, buffer, sizeof(buffer));
    check(strcmp(buffer, c.controls) == 0, std::string(c.effect) + " controls: " + buffer);
    format_effect_colors(*info, buffer, sizeof(buffer));
    check(strcmp(buffer, c.colors) == 0, std::string(c.effect) + " colours: " + buffer);
  }

  // Every effect has to produce something a person can read, and it has to fit
  // in a state Home Assistant will accept.
  size_t longest = 0;
  for (size_t i = 0; i < EffectRegistry::count(); i++) {
    char buffer[512];
    const size_t a = format_effect_controls(*EffectRegistry::at(i), buffer, sizeof(buffer));
    const size_t b = format_effect_colors(*EffectRegistry::at(i), buffer, sizeof(buffer));
    longest = std::max(longest, std::max(a, b));
  }
  printf("      longest line: %u bytes\n", static_cast<unsigned>(longest));
  check(longest > 0 && longest <= 255, "every label line fits a Home Assistant state");
}

// --- gamma ------------------------------------------------------------------

// The brightest channel of a packed colour, ignoring white.
uint8_t peak_channel(uint32_t c) { return std::max(R(c), std::max(G(c), B(c))); }

/* Round 1 finding F1. The engine used to define gamma8, gamma8inv, gamma32 and
 * gamma32inv as identities on the grounds that gamma belongs to the output
 * stage. That is true of WLED's one gamma pass in show(), and false of the
 * gamma maths effects and the particle renderer do while drawing, which is
 * visible in WLED's own pre-output buffer. Twenty particle effects rendered
 * between 0.43 and 0.85 times WLED's brightness, and Pride 2015 at 0.59,
 * because of it.
 *
 * These are the assertions that would have caught it. */
void test_gamma() {
  printf("Gamma\n");

  // The tables are constants in wf_color.cpp; this is upstream's formula from
  // NeoGammaWLEDMethod::calcGammaTable(2.2), wled00/colors.cpp:652.
  int wrong = 0;
  for (int i = 1; i < 256; i++) {
    const int forward = static_cast<int>(powf(static_cast<float>(i) / 255.0f, 2.2f) * 255.0f + 0.5f);
    const int inverse = static_cast<int>(powf((static_cast<float>(i) - 0.5f) / 255.0f, 1.0f / 2.2f) * 255.0f + 0.5f);
    if (GAMMA_T[i] != forward || GAMMA_T_INV[i] != inverse)
      wrong++;
  }
  check(wrong == 0, "both gamma tables are WLED's, recomputed from powf at gamma 2.2");
  check(GAMMA_T[0] == 0 && GAMMA_T_INV[0] == 0, "both tables are zero at zero");
  check(gamma8(255) == 255 && gamma8inv(255) == 255, "both tables are unity at full scale");
  check(gamma8(128) == 56 && gamma8inv(128) == 186, "the tables are not identities");
  check(gamma32inv(RGBW32(64, 64, 64, 0)) == RGBW32(136, 136, 136, 0),
        "gamma32inv lifts a colour, which is what Pride 2015 rides on");

  /* Round 2 finding R2-1, the other half of the same pair. The display front
   * end stands in for WLED's show(), and its table is what decides whether the
   * round trip gamma2.2(gamma8inv(175)) comes back out at 175. Nothing in the
   * capture harness can see this stage, so it is pinned here instead. */
  {
    uint8_t lut[256];
    build_output_gamma_lut(2.2f, lut);
    int drift = 0;
    for (int i = 0; i < 256; i++) {
      if (lut[i] != GAMMA_T[i])
        drift++;
    }
    check(drift == 0, "the output table at 2.2 is WLED's show() table byte for byte");
    check(lut[128] == 56, "a mid grey of 128 leaves the output stage as 56, as it does on WLED");
    check(lut[215] == 175 && lut[255] == 255,
          "Matrix's spawn pixel of 215 leaves as the 175 its gamma8inv(175) started from");
    check(lut[32] == 3 && lut[64] == 12 && lut[192] == 137, "the rest of R2-1's table");

    build_output_gamma_lut(1.0f, lut);
    int identity = 0;
    for (int i = 0; i < 256; i++) {
      if (lut[i] != i)
        identity++;
    }
    check(identity == 0, "gamma_correct 1.0 is the identity, for an output that carries its own curve");

    /* 2.8 is ESPHome's light default and not WLED's, and the two numbers a
     * reader of deviation 33 needs are these. */
    build_output_gamma_lut(2.8f, lut);
    check(lut[128] == 37 && lut[215] == 158, "ESPHome's light default of 2.8 is a third darker at mid grey");
  }

  /* The particle renderer's matched pair. A particle sitting exactly between
   * four pixels splits its brightness four ways; upstream then puts the inverse
   * gamma back on each quarter, so the four pixels come out at gamma8inv(63)
   * rather than at 63. Rendering the same particle centred on one pixel gives
   * the unsplit colour to compare against, so the check does not depend on
   * which colour the palette handed out. */
  {
    Engine engine;
    if (!engine.init(16, 16)) {
      check(false, "16x16 canvas for the particle renderer");
      return;
    }
    Segment &seg = engine.segment();
    // No effect is selected, so nothing has loaded the palette the renderer
    // colours particles from. Palette 0 builds it from the segment colours.
    seg.begin_draw(CRGBPalette16(CRGB(0xFFFFFF)));
    ParticleSystem2D *ps = nullptr;
    if (!initParticleSystem2D(seg, ps, 1) || ps == nullptr || ps->usedParticles < 1) {
      check(false, "2D particle system allocated");
      return;
    }
    ps->updateSystem();
    ps->setParticleSize(1);  // the 2x2 bilinear path, which is the one with the gamma pair and the 2D default
    ps->setMotionBlur(0);
    ps->setSmearBlur(0);
    for (uint32_t i = 0; i < ps->usedParticles; i++)
      ps->particles[i].ttl = 0;

    const auto place_and_render = [&](int32_t x, int32_t y) {
      ps->particles[0] = {static_cast<int16_t>(x), static_cast<int16_t>(y), 200, 0, 0, 0, 255};
      ps->particleFlags[0].outofbounds = false;
      ps->update();
    };

    // Dead centre of pixel (8, 8): the whole brightness lands on one pixel.
    place_and_render(8 * PS_P_RADIUS + PS_P_HALFRADIUS, 8 * PS_P_RADIUS + PS_P_HALFRADIUS);
    uint32_t whole = 0;
    size_t whole_lit = 0;
    for (size_t i = 0; i < engine.canvas().size(); i++) {
      const uint32_t c = engine.canvas().get(i) & 0x00FFFFFFu;
      if (c != 0) {
        whole_lit++;
        whole = std::max(whole, static_cast<uint32_t>(peak_channel(c)));
      }
    }
    check(whole_lit == 1 && whole > 0, "a particle on a pixel centre lights exactly that pixel");

    // On the corner between four pixels: each gets a quarter of the surface.
    place_and_render(8 * PS_P_RADIUS, 8 * PS_P_RADIUS);
    uint32_t quarter = 0;
    size_t quarter_lit = 0;
    for (size_t i = 0; i < engine.canvas().size(); i++) {
      const uint32_t c = engine.canvas().get(i) & 0x00FFFFFFu;
      if (c != 0) {
        quarter_lit++;
        quarter = std::max(quarter, static_cast<uint32_t>(peak_channel(c)));
      }
    }
    check(quarter_lit == 4, "a particle on a pixel corner lights four pixels");

    /* (64-32) * (64-32) * 255 >> 12 is 63, the bilinear weight, and
     * gamma8inv(63) is 135. Without the inverse gamma each pixel would carry 63
     * and this lands at 0.247 instead of 0.529. */
    const double ratio = whole > 0 ? static_cast<double>(quarter) / static_cast<double>(whole) : 0.0;
    const double expected = static_cast<double>(gamma8inv(63)) / 255.0;
    printf("      2D: one pixel %u, each of four %u, ratio %.3f, expected %.3f\n", whole, quarter, ratio, expected);
    check(std::fabs(ratio - expected) < 0.02, "the 2D renderer puts the inverse gamma back on the sub-pixel weights");
    seg.deallocate_data();
  }

  // The 1D renderer splits two ways rather than four, at PS_P_RADIUS_1D.
  {
    Engine engine;
    if (!engine.init(32, 1)) {
      check(false, "32x1 canvas for the 1D particle renderer");
      return;
    }
    Segment &seg = engine.segment();
    seg.begin_draw(CRGBPalette16(CRGB(0xFFFFFF)));
    ParticleSystem1D *ps = nullptr;
    if (!initParticleSystem1D(seg, ps, 1) || ps == nullptr || ps->usedParticles < 1) {
      check(false, "1D particle system allocated");
      return;
    }
    ps->updateSystem();
    // The 1D default is 0, single pixel and no interpolation. Size 1 is the two
    // pixel path, which is what every 1D particle effect that straddles pixels
    // selects, and the one carrying the gamma pair.
    ps->setParticleSize(1);
    ps->setMotionBlur(0);
    ps->setSmearBlur(0);
    for (uint32_t i = 0; i < ps->usedParticles; i++)
      ps->particles[i].ttl = 0;

    const auto place_and_render = [&](int32_t x) {
      ps->particles[0] = {x, 200, 0, 0};
      ps->particleFlags[0].outofbounds = false;
      ps->update();
    };

    place_and_render(16 * PS_P_RADIUS_1D + PS_P_HALFRADIUS_1D);
    uint32_t whole = 0;
    size_t whole_lit = 0;
    for (size_t i = 0; i < engine.canvas().size(); i++) {
      const uint32_t c = engine.canvas().get(i) & 0x00FFFFFFu;
      if (c != 0) {
        whole_lit++;
        whole = std::max(whole, static_cast<uint32_t>(peak_channel(c)));
      }
    }
    check(whole_lit == 1 && whole > 0, "a 1D particle on a pixel centre lights exactly that pixel");

    place_and_render(16 * PS_P_RADIUS_1D);
    uint32_t half = 0;
    size_t half_lit = 0;
    for (size_t i = 0; i < engine.canvas().size(); i++) {
      const uint32_t c = engine.canvas().get(i) & 0x00FFFFFFu;
      if (c != 0) {
        half_lit++;
        half = std::max(half, static_cast<uint32_t>(peak_channel(c)));
      }
    }
    check(half_lit == 2, "a 1D particle between two pixels lights both");
    const double ratio = whole > 0 ? static_cast<double>(half) / static_cast<double>(whole) : 0.0;
    const double expected = static_cast<double>(gamma8inv(127)) / 255.0;
    printf("      1D: one pixel %u, each of two %u, ratio %.3f, expected %.3f\n", whole, half, ratio, expected);
    check(std::fabs(ratio - expected) < 0.02, "the 1D renderer puts the inverse gamma back on the sub-pixel weights");
    seg.deallocate_data();
  }
}

// --- the effect scratch budget ----------------------------------------------

/* Round 1 finding F2. `strip.getMaxSegments()` was transformed to the literal 1,
 * which turned upstream's `segs <= (getMaxSegments() / 2)` into `1 <= 0`, so the
 * two doublings never fired and every effect that sizes a pool from the scratch
 * budget got a quarter of what WLED gives it. Fireworks Starburst rendered 34
 * stars where the reference device renders 68. */
void test_segment_data_budget() {
  printf("Effect scratch budget\n");

  check(strip_active_segments_num() == 1, "one canvas, one active segment");
  check(strip_max_segments() == MAX_NUM_SEGMENTS && MAX_NUM_SEGMENTS > 1,
        "getMaxSegments() is the build's segment limit, not the active count");
  check(strip_active_segments_num() <= strip_max_segments() / 4,
        "one segment out of many, so both of upstream's doublings fire");
  check(FAIR_DATA_PER_SEG == MAX_SEGMENT_DATA / MAX_NUM_SEGMENTS, "FAIR_DATA_PER_SEG is derived, not a magic number");

  /* The host build stands in for the reference hardware, an ESP32-S3 with
   * PSRAM: 64 segments out of a 64 KB budget is 1024 each, doubled twice is
   * 4096, and a star is 60 bytes. `leds.maxseg` from the device's own
   * /json/info says 64, which is where the 68 comes from. */
  const unsigned max_data = FAIR_DATA_PER_SEG * 4;
  printf("      FAIR_DATA_PER_SEG %u, budget %u bytes\n", FAIR_DATA_PER_SEG, max_data);
  check(max_data == 4096, "the host profile is the reference device's: 4096 bytes");

  Engine engine;
  if (!engine.init(64, 64)) {
    check(false, "64x64 canvas");
    return;
  }
  if (!engine.set_effect("Fireworks Starburst")) {
    check(false, "Fireworks Starburst is registered");
    return;
  }
  uint32_t now = 1000;
  run(engine, 2, now);
  const size_t stars = engine.segment().data_size() / 60;
  printf("      Fireworks Starburst: %u bytes, %u stars\n", static_cast<unsigned>(engine.segment().data_size()),
         static_cast<unsigned>(stars));
  check(stars == 68, "Fireworks Starburst gets the reference device's 68 stars, not the collapsed 34");

  if (engine.set_effect("Fireworks 1D")) {
    run(engine, 2, now);
    printf("      Fireworks 1D: %u bytes\n", static_cast<unsigned>(engine.segment().data_size()));
    check(engine.segment().data_size() > 2048,
          "Fireworks 1D's spark pool also grew past the undoubled FAIR_DATA_PER_SEG");
  }
}

// --- collision binning ------------------------------------------------------

/* Round 2 finding R2-6, which does not survive. The critic read the two lines
 *
 *   uint32_t maxBinParticles = max(50, (usedParticles + 1) / 4);
 *   if (maxBinParticles > binArrayEntries) maxBinParticles = binArrayEntries;
 *
 * as a clamp that fires on a short strip and changes which particles collide,
 * because upstream's `binIndices` is a stack array of exactly that size and
 * cannot be short. It cannot fire here either: this port's bin array is sized
 * by calculateBinArrayEntries1D() as the same max(50, (numParticles + 1) / 4)
 * rounded up, and `usedParticles` is never above `numParticles`
 * (setUsedParticles multiplies by at most 256/256). This walks every strip
 * length the 1D systems are built at and every fraction the effects ask for,
 * and measures the headroom. */
void test_collision_bins() {
  printf("Collision binning\n");
  size_t clamped = 0;
  size_t checked = 0;
  uint32_t tightest = 0xFFFFFFFFu;
  const uint8_t fractions[] = {255, 191, 128, 64, 32, 8, 1};
  for (int length : {2, 3, 4, 8, 16, 32, 60, 100, 128, 200, 300, 512, 1000}) {
    Engine engine;
    if (!engine.init(static_cast<uint16_t>(length), 1))
      continue;
    Segment &seg = engine.segment();
    seg.begin_draw(CRGBPalette16(CRGB(0xFFFFFF)));
    ParticleSystem1D *ps = nullptr;
    if (!initParticleSystem1D(seg, ps, 1) || ps == nullptr)
      continue;
    /* binArrayEntries is private, and at 255 setUsedParticles hands back
     * numParticles exactly ((n * 256) >> 8), which is what the array was
     * sized from. */
    ps->setUsedParticles(255);
    const uint32_t bins = calculateBinArrayEntries1D(ps->usedParticles);
    for (uint8_t fraction : fractions) {
      ps->setUsedParticles(fraction);
      const uint32_t want = std::max<uint32_t>(50, (ps->usedParticles + 1) / 4);
      checked++;
      if (want > bins)
        clamped++;
      else
        tightest = std::min(tightest, bins - want);
    }
    seg.deallocate_data();
  }
  printf("      %zu length and fraction combinations, tightest headroom %u slots\n", checked,
         static_cast<unsigned>(tightest));
  check(checked > 50, "the 1D particle system was built at every length that matters");
  check(clamped == 0, "the bin array is never smaller than the binning asks for, so the clamp is dead code");
}

// --- simulated sound --------------------------------------------------------

/* Round 1 finding F5. Puddlepeak, Ripple Peak and Waterfall draw only on
 * `sample_peak`, and the simulation fired it on about 2 percent of frames, so
 * all three were blank with no microphone. */
void test_simulated_peak() {
  printf("Simulated sound\n");

  // Every simulation mode has to produce a beat, because the three peak-driven
  // effects pin si=0 in their metadata and cannot pick another one.
  for (uint8_t mode = 0; mode < 4; mode++) {
    unsigned peaks = 0;
    // Four seconds at WLED's 23 ms frame, which is 174 frames.
    for (uint32_t now = 1000; now < 5000; now += 23)
      peaks += simulate_sound(mode, now).sample_peak ? 1 : 0;
    const double per_second = peaks / 4.0;
    printf("      si=%u: %.1f peaks per second\n", mode, per_second);
    check(per_second > 1.0 && per_second < 4.0, std::string("si=") + std::to_string(mode) + " beats at about 120 bpm");
  }

  // Frame rate must not change the beat rate: the simulator runs at 50 ms and
  // both front ends at 23 ms, and a peak counted per frame would differ.
  unsigned slow = 0;
  for (uint32_t now = 1000; now < 5000; now += 50)
    slow += simulate_sound(0, now).sample_peak ? 1 : 0;
  check(slow >= 7 && slow <= 9, "the beat is counted off the clock, not off the frame");

  // And the effects that need it are no longer blank.
  const char *peak_effects[] = {"Puddlepeak", "Ripple Peak", "Waterfall"};
  for (const char *name : peak_effects) {
    Engine engine;
    engine.init(64, 64);
    if (!engine.set_effect(name)) {
      check(false, std::string(name) + " is registered");
      continue;
    }
    uint32_t now = 1000;
    double total = 0.0;
    const int frames = 260;  // six seconds
    for (int i = 0; i < frames; i++) {
      engine.render(now);
      now += 23;
      for (size_t p = 0; p < engine.canvas().size(); p++)
        total += peak_channel(engine.canvas().get(p));
    }
    const double mean = total / (frames * static_cast<double>(engine.canvas().size()));
    printf("      %s mean brightness %.2f\n", name, mean);
    /* The bar is "not blank", which is what the finding was: Puddlepeak
     * measured 0.01 before the beat and is two orders above that now. It is
     * not a pinned number, because these three draw random positions and
     * colours: restoring upstream's discarded random draw in round 2 moved
     * Puddlepeak from 0.54 to 0.48 without changing a line of the effect. */
    check(mean > 0.2, std::string(name) + " renders something with the simulated source");
  }
}

/* --- what each output shape offers -----------------------------------------
 *
 * effect_available() is the one rule three separate things now read: the
 * component's own select and set_effect_by_name(), the `scope:` option on the
 * effect select, and the "Panel" and "Strip" groups of the hardware test tour
 * (examples/hardware-test/hwtest.h, matches()). Because all three call it
 * rather than keep a list, pinning the sizes here pins all three.
 *
 * The count matters on its own. The two panel test firmwares set
 * `include_1d_effects: true` so the tour and the profile run can reach every
 * effect, which means their Effect dropdown used to hold all 223 and their
 * "Panel" tour group holds however many this says. A 1D-only effect reached by
 * accident on a 64x64 panel is a short band crawling along a 4096 pixel strip
 * wrapped across it, which looks like a broken panel to anybody who does not
 * already know what WLED's 1D to 2D mapping does. Gradient and Fireworks
 * Starburst are the two that were reported that way, so they are named. */
void test_output_availability() {
  printf("\n-- what each output shape offers --\n");
  size_t panel = 0;      // an untouched 2D output: the "Panel" group
  size_t strip = 0;      // a 1D output: the "Strip" group
  size_t panel_opt = 0;  // a 2D output with include_1d_effects: true
  const size_t total = EffectRegistry::count();
  for (size_t i = 0; i < total; i++) {
    const EffectInfo *info = EffectRegistry::at(i);
    if (effect_available(*info, true, false))
      panel++;
    if (effect_available(*info, false, false))
      strip++;
    if (effect_available(*info, true, true))
      panel_opt++;
  }
  printf("      %zu registered, panel %zu, strip %zu, panel with the opt-in %zu\n", total, panel, strip,
         panel_opt);
  check(total == 238, "238 effects are registered");
  check(panel == 73, "a 2D output offers 73 effects, which is what the tour's Panel group walks");
  check(panel_opt == total, "include_1d_effects offers every one of them, which is why Panel is needed");
  check(panel + strip >= total, "every effect runs on at least one shape");

  /* A 1D-only effect is, exactly, one the Panel group leaves out and the Strip
   * group keeps. The tour marks these "(strip effect, mapped)" and the effect
   * select puts them behind `scope: strip`. */
  size_t mapped = 0;
  for (size_t i = 0; i < total; i++) {
    const EffectInfo *info = EffectRegistry::at(i);
    if (!effect_available(*info, true, false) && effect_available(*info, false, false))
      mapped++;
  }
  check(mapped == total - panel, "the rest are 1D only, so the two lists partition the registry");

  const char *reported_as_strip_effects[] = {"Gradient", "Fireworks Starburst"};
  for (const char *name : reported_as_strip_effects) {
    const EffectInfo *info = EffectRegistry::find(name);
    if (info == nullptr) {
      check(false, std::string(name) + " is registered");
      continue;
    }
    check(!effect_available(*info, true, false), std::string(name) + " is not in the Panel group");
    check(effect_available(*info, false, false), std::string(name) + " is in the Strip group");
    check(effect_available(*info, true, true),
          std::string(name) + " is still reachable on a panel that opted in");
  }
}

}  // namespace

// --- panels past WLED's 255 pixel side ------------------------------------

/* WLED's setUpMatrix() refuses a side over 255, so 256x64 (two 128x64 panels
 * side by side) is a size upstream never runs. Two effects broke there, both
 * in ways the contact sheet run does not fail (PORTING.md, deviation 38).
 *
 * Crazy Bees aimed with an eight bit limit, so at 256 every bee flew to
 * column 0. The bees pick a target anywhere on the panel and fly one pixel a
 * step, and at speed 255 they step every frame, so over 3000 frames some bee
 * reaches the right quarter whatever the generator draws. 255 columns is the
 * control: the same question at WLED's own limit.
 *
 * PS Galaxy's starfield multiplied past INT32_MAX at 256x64 and full speed.
 * The sanitized build is what catches that; here it only has to run there and
 * draw. */
void test_past_255() {
  printf("Panels past WLED's 255 pixel side\n");
  for (int width : {255, 256}) {
    Engine engine;
    if (!engine.init(width, 64) || !engine.set_effect("Crazy Bees")) {
      check(false, "Crazy Bees at " + std::to_string(width) + "x64");
      continue;
    }
    engine.set_speed(255);
    uint32_t now = 1000;
    int rightmost = -1;
    for (int i = 0; i < 3000; i++) {
      const Frame f = run(engine, 1, now);
      for (size_t p = 0; p < f.lit.size(); p++)
        if (f.lit[p])
          rightmost = std::max(rightmost, static_cast<int>(p % f.width));
    }
    printf("      Crazy Bees %dx64: rightmost lit column %d\n", width, rightmost);
    check(rightmost >= width * 3 / 4,
          "Crazy Bees at " + std::to_string(width) + "x64 reaches the right quarter of the panel");
  }

  Engine engine;
  if (!engine.init(256, 64) || !engine.set_effect("PS Galaxy")) {
    check(false, "PS Galaxy at 256x64");
    return;
  }
  engine.set_speed(255);
  engine.set_check2(true);  // starfield
  uint32_t now = 1000;
  size_t lit = 0;
  for (int i = 0; i < 600; i++) {
    const Frame f = run(engine, 1, now);
    lit = std::max(lit, static_cast<size_t>(std::count(f.lit.begin(), f.lit.end(), 1)));
  }
  check(lit > 0, "PS Galaxy's starfield at 256x64 and speed 255 draws");
}

// --- the clock wrapping ----------------------------------------------------

/* millis() wraps to zero after 49.7 days. An effect that keeps a deadline as
 * "now + delay" and waits for "now >= deadline" freezes when the deadline
 * falls after the last frame before the wrap: the clock comes back round
 * below it and stays below it for another 49.7 days. WLED fixed this in the
 * effects below (#5922, #5906) by measuring the time since a step instead.
 *
 * Whether a deadline lands in that last gap depends on where the effect's
 * steps fall against the wrap, so each effect runs across it once for every
 * millisecond of starting offset over WRAP_SWEEP_MS, longer than any delay the
 * controls below give it, and must still be moving two seconds after the wrap
 * in every run. A frame is moving when any pixel's colour differs from the
 * frame before it. */
constexpr uint32_t WRAP_SWEEP_MS = 400;

size_t moving_frames(Engine &engine, uint32_t start, int frames, int tail) {
  uint32_t now = start;
  std::vector<uint32_t> previous;
  size_t moving = 0;
  for (int i = 0; i < frames; i++) {
    engine.render(now);
    now += 23;
    const Canvas &canvas = engine.canvas();
    std::vector<uint32_t> pixels(canvas.pixels(), canvas.pixels() + canvas.size());
    if (i >= frames - tail && pixels != previous)
      moving++;
    previous = std::move(pixels);
  }
  return moving;
}

void test_clock_wrap() {
  printf("Clock wrap\n");
  struct Case {
    const char *name;
    int width, height;
    int speed, intensity, custom1;  // -1 leaves the effect's default
    const char *text;
  };
  const Case cases[] = {
      {"Android", 64, 1, 0, -1, -1, nullptr},          // 34 ms a step
      {"Chase Flash", 64, 1, 0, -1, -1, nullptr},      // 129 ms
      {"Chase Flash Rnd", 64, 1, 0, -1, -1, nullptr},  // 129 ms
      {"Scanner", 64, 1, 255, -1, 8, nullptr},         // a 200 ms pause at each end
      {"Tetrix", 64, 1, -1, -1, -1, nullptr},
      {"Halloween Eyes", 64, 1, 1, 0, -1, nullptr},    // on 128 ms, off 128 to 256
      {"PS Hourglass", 64, 1, 2, -1, -1, nullptr},     // a drop every 200 ms
      {"PS Springy", 64, 1, -1, -1, -1, nullptr},
      {"Spaceships", 32, 32, -1, -1, -1, nullptr},
      {"Blobs", 32, 32, -1, -1, -1, nullptr},
      {"Scrolling Text", 32, 32, 0, -1, -1, "WLED FX SCROLLING TEXT"},
      // Crazy Bees and Ghost Rider take the same fix in WLED #5908; PacMan's
      // counter is this port's own fix (PORTING.md, 42).
      {"Crazy Bees", 32, 32, 0, -1, -1, nullptr},  // 368 ms a step
      {"Ghost Rider", 32, 32, -1, -1, -1, nullptr},
      {"PacMan", 64, 1, -1, -1, -1, nullptr},
      {"Xmas Twinkle", 64, 1, -1, -1, -1, nullptr},
      {"Morse Code", 64, 1, -1, -1, -1, nullptr},
      {"Diffusion Fire", 16, 16, 0, -1, -1, nullptr},  // 50 ms a step
      {"Perlinscape", 32, 32, -1, -1, -1, nullptr},
      {"Ants", 64, 1, -1, -1, -1, nullptr},
      {"PS Comet", 32, 32, -1, -1, -1, nullptr},
      {"Analog Clock 2D", 32, 32, -1, -1, -1, nullptr},
  };
  const int frames = 260;  // 6 s at 23 ms, the wrap after 3
  const int tail = 87;     // the last 2 s
  for (const Case &c : cases) {
    int frozen = 0, runs = 0;
    size_t control = 0;
    for (int offset = -1; offset < static_cast<int>(WRAP_SWEEP_MS); offset++) {
      Engine engine;
      if (!engine.init(static_cast<uint16_t>(c.width), static_cast<uint16_t>(c.height)) ||
          !engine.set_effect(c.name)) {
        check(false, std::string(c.name) + " runs");
        break;
      }
      Segment &seg = engine.segment();
      if (c.speed >= 0)
        seg.speed = static_cast<uint8_t>(c.speed);
      if (c.intensity >= 0)
        seg.intensity = static_cast<uint8_t>(c.intensity);
      if (c.custom1 >= 0)
        seg.custom1 = static_cast<uint8_t>(c.custom1);
      if (c.text != nullptr)
        engine.set_text(c.text);
      // offset -1 is the control, from second one; the others start three
      // seconds and `offset` milliseconds before the wrap.
      const uint32_t start = offset < 0 ? 1000u : 0u - 3000u - static_cast<uint32_t>(offset);
      const size_t moving = moving_frames(engine, start, frames, tail);
      if (offset < 0) {
        control = moving;
        continue;
      }
      runs++;
      if (moving == 0)
        frozen++;
    }
    printf("      %-16s moving frames in the last 2 s from second one: %2u; still moving across the wrap: %d of %d\n",
           c.name, static_cast<unsigned>(control), runs - frozen, runs);
    if (control > 0)
      check(frozen == 0, std::string(c.name) + " keeps going after millis() wraps");
  }
}

// --- Stream past 65535 steps ------------------------------------------------

/* Stream keeps its step counter in 32 bits and remembers the last one in the
 * 16 bit aux1. Once the counter passes 65535, which at full speed is 27
 * minutes in, the two never compare equal again, and every frame that lands on
 * the start of a zone starts another one: the stream jumps ahead on frames
 * where it should hold. WLED #5739 compares the low 16 bits. Two frames 1 ms
 * apart within one step must be the same picture. */
void test_stream_past_16_bits() {
  printf("Stream past 65535 steps\n");
  for (uint32_t step : {1000u, 70000u, 1000000u}) {
    Engine engine;
    if (!engine.init(64, 1) || !engine.set_effect("Stream")) {
      check(false, "Stream runs");
      return;
    }
    Segment &seg = engine.segment();
    seg.speed = 255;      // a step every 25 ms
    seg.intensity = 255;  // zones one pixel long, so every step starts one
    const uint32_t start = step * 25;
    engine.render(start - 25);  // the step before
    engine.render(start);
    std::vector<uint32_t> a(engine.canvas().pixels(), engine.canvas().pixels() + engine.canvas().size());
    engine.render(start + 1);
    std::vector<uint32_t> b(engine.canvas().pixels(), engine.canvas().pixels() + engine.canvas().size());
    check(a == b, "step " + std::to_string(step) + ": a second frame inside the step draws the same picture");
  }
}

// --- Drift after days of running ---------------------------------------------

/* Drift turns each dot by the running time times its distance from the edge.
 * That product used to grow until it no longer fit the sine's int conversion,
 * and dot after dot landed on one angle: most were gone after four hours. Its
 * angles repeat every 1440 steps and its colours every 5120, so 46080 steps
 * later the whole picture must be the same, however many times that has gone by. */
void test_drift_after_days() {
  printf("Drift after days of running\n");
  constexpr uint32_t REPEAT_STEPS = 46080;
  constexpr uint32_t HOUR_MS = 3600000;
  struct Case {
    int width, height, speed;
    uint32_t step_ms;  // 32 - speed / 8
    bool twin;
  };
  const Case cases[] = {{128, 64, 128, 16, false}, {128, 64, 255, 1, true}, {64, 64, 0, 32, false},
                        {256, 64, 128, 16, true}};
  for (const Case &c : cases) {
    auto picture = [&c](uint32_t start) {
      Engine engine;
      std::vector<uint32_t> pixels;
      if (!engine.init(static_cast<uint16_t>(c.width), static_cast<uint16_t>(c.height)) || !engine.set_effect("Drift"))
        return pixels;
      engine.segment().speed = static_cast<uint8_t>(c.speed);
      engine.segment().check1 = c.twin;
      for (int i = 0; i < 40; i++)
        engine.render(start + i * 23);
      pixels.assign(engine.canvas().pixels(), engine.canvas().pixels() + engine.canvas().size());
      return pixels;
    };
    auto dots = [](const std::vector<uint32_t> &pixels) {
      return std::count_if(pixels.begin(), pixels.end(), [](uint32_t p) { return (p & 0x00FFFFFFu) != 0; });
    };
    const std::string name = std::to_string(c.width) + "x" + std::to_string(c.height) + " at speed " +
                             std::to_string(c.speed);
    const std::vector<uint32_t> fresh = picture(1000);
    check(dots(fresh) > c.height, name + ": Drift draws");
    const uint32_t repeat_ms = REPEAT_STEPS * c.step_ms;
    for (uint32_t hours : {1u, 4u, 24u, 14u * 24u, 49u * 24u}) {
      const std::vector<uint32_t> later = picture(1000 + hours * HOUR_MS / repeat_ms * repeat_ms);
      printf("      %s, %u h: %d pixels lit, %d fresh\n", name.c_str(), static_cast<unsigned>(hours),
             static_cast<int>(dots(later)), static_cast<int>(dots(fresh)));
      check(later == fresh, name + ": the same picture after " + std::to_string(hours) + " hours");
    }
  }
}

// --- Gravimeter at full volume -----------------------------------------------

/* Gravimeter blends each lit pixel from colour 2 towards the palette by
 * eight times the volume. Past 255 that number used to be cut to eight bits,
 * so a sound just loud enough to pass 255 dropped back to an almost black
 * blend: 264 became 8 of 255. WLED #5893 holds the blend at 255 and adds what
 * is left over on top (letting the channels wrap past 255 on purpose, which is
 * upstream's look, so brightness is not checked any higher than this). Fed a
 * steady volume, the lit pixels just past a blend of 255 must stay about as
 * bright as just below it. */
struct SteadyAudio : AudioSource {
  AudioData d;
  const AudioData &data() const override { return d; }
  bool has_data() const override { return true; }
};

double gravimeter_brightness(float volume) {
  SteadyAudio audio;
  audio.d.volume_smth = volume;
  audio.d.volume_raw = static_cast<uint16_t>(volume);
  set_audio_source(&audio);
  Engine engine;
  double mean = 0;
  if (engine.init(64, 1) && engine.set_effect("Gravimeter")) {
    engine.segment().intensity = 255;
    uint32_t now = 1000;
    run(engine, 20, now);
    const Canvas &c = engine.canvas();
    double sum = 0;
    int lit = 0;
    for (size_t i = 0; i < c.size(); i++) {
      const uint32_t p = c.get(i);
      const int v = ((p >> 16) & 0xFF) + ((p >> 8) & 0xFF) + (p & 0xFF);
      if (v > 0) {
        sum += v;
        lit++;
      }
    }
    mean = lit > 0 ? sum / lit : 0;
  }
  set_audio_source(nullptr);
  return mean;
}

void test_gravimeter_loud() {
  printf("Gravimeter at full volume\n");
  // With intensity 255 the blend is volume * 2: 124 gives 248, 132 gives 264.
  const double below = gravimeter_brightness(124.0f);
  const double above = gravimeter_brightness(132.0f);
  printf("      mean of the lit pixels' channels: %.0f at a blend of 248, %.0f at 264\n", below, above);
  check(below > 0 && above >= 0.9 * below, "just past a blend of 255 the pixels stay as bright as just below it");
}

// --- color_fade, video ----------------------------------------------------------

/* The "video" fade every fade_to_black_by() uses keeps a dominant channel from
 * reaching zero. Before WLED #5897 it did that by OR-ing 1 into the rounded
 * result, which can only make an odd number and so could brighten a channel:
 * 2 faded by 254 came out 3. A fade must never make any channel brighter, and
 * must leave a lit dominant channel lit. */
void test_color_fade_video() {
  printf("color_fade, video\n");
  int brighter = 0, dropped = 0;
  uint32_t example = 0;
  for (int shift : {0, 8, 16, 24}) {
    for (uint32_t v = 1; v < 256; v++) {
      const uint32_t c = v << shift;
      for (int amount = 1; amount < 255; amount++) {
        const uint32_t out = (color_fade(c, static_cast<uint8_t>(amount), true) >> shift) & 0xFF;
        if (out > v) {
          if (brighter++ == 0)
            example = (v << 8) | static_cast<uint32_t>(amount);
        }
        if (out == 0)
          dropped++;
      }
    }
  }
  if (brighter > 0)
    printf("      first case: %u faded by %u\n", static_cast<unsigned>(example >> 8),
           static_cast<unsigned>(example & 0xFF));
  check(brighter == 0, "no channel comes out brighter (" + std::to_string(brighter) + " cases)");
  check(dropped == 0, "a lit channel on its own stays lit (" + std::to_string(dropped) + " cases)");
}

// --- Meteor: number of meteors and Slow ----------------------------------------

/* WLED #5758 gives Meteor a "# of Meteors" slider (custom1, 1 to 8 meteors
 * spread evenly along the strip) and a Slow checkbox (check2), and makes
 * custom3, which has no slider, a one-time flag: a value other than 1 is read
 * as a configuration from before the slider and puts custom1 back to 0.
 *
 * On the first frame the trail buffer is still empty, so only the meteors
 * themselves are lit: meteorSize pixels each, 1 + 160 / 20 = 9 here. And
 * without Smooth a meteor's position is a function of the clock alone, so two
 * first frames at two times say how far it went in between. */
size_t meteor_first_frame(int custom1, int custom3, bool slow, uint32_t now, int &first_lit) {
  Engine engine;
  first_lit = -1;
  if (!engine.init(160, 1) || !engine.set_effect("Meteor"))
    return 0;
  Segment &seg = engine.segment();
  seg.custom1 = static_cast<uint8_t>(custom1);
  if (custom3 >= 0)
    seg.custom3 = static_cast<uint8_t>(custom3);
  seg.check2 = slow;
  engine.render(now);
  const Frame f = capture(engine.canvas());
  size_t lit = 0;
  for (size_t i = 0; i < f.lit.size(); i++) {
    if (!f.lit[i])
      continue;
    if (first_lit < 0)
      first_lit = static_cast<int>(i);
    lit++;
  }
  return lit;
}

void test_meteor_options() {
  printf("Meteor options\n");
  const EffectDefaults d = effect_defaults(*EffectRegistry::find("Meteor"));
  check(d.custom1 == 0 && d.custom3 == 1, "the metadata defaults are c1=0 and c3=1");

  int first = 0;
  const size_t one = meteor_first_frame(0, -1, false, 1000, first);
  const size_t eight = meteor_first_frame(255, -1, false, 1000, first);
  const size_t legacy = meteor_first_frame(255, 16, false, 1000, first);
  printf("      lit on the first frame: %u at c1=0, %u at c1=255, %u at c1=255 with c3=16\n",
         static_cast<unsigned>(one), static_cast<unsigned>(eight), static_cast<unsigned>(legacy));
  check(one == 9, "one meteor by default");
  check(eight == 8 * one, "eight meteors at the top of the slider");
  check(legacy == one, "a custom3 other than 1 puts the meteor count back to one");

  int fast_a = 0, fast_b = 0, slow_a = 0, slow_b = 0;
  meteor_first_frame(0, -1, false, 1000, fast_a);
  meteor_first_frame(0, -1, false, 1500, fast_b);
  meteor_first_frame(0, -1, true, 1000, slow_a);
  meteor_first_frame(0, -1, true, 1500, slow_b);
  printf("      pixels moved in 500 ms at speed 128: %d, %d with Slow\n", fast_b - fast_a, slow_b - slow_a);
  check(fast_b > fast_a && slow_b > slow_a && 3 * (slow_b - slow_a) < fast_b - fast_a,
        "Slow moves the meteor at under a third of the speed");
}

// --- PS Hourglass fill mode -----------------------------------------------------

/* WLED #5890: PS Hourglass at intensity 0 starts empty and fills the strip
 * from one end, each particle dropped in from just outside it. Before, an
 * intensity of 0 was one particle sitting in place from the first frame, and
 * the first frame did not even initialise it, because the setting tracker
 * starts at 0 too. */
void test_hourglass_fill() {
  printf("PS Hourglass fill mode\n");
  Engine engine;
  if (!engine.init(64, 1) || !engine.set_effect("PS Hourglass")) {
    check(false, "PS Hourglass runs");
    return;
  }
  engine.segment().intensity = 0;
  uint32_t now = 1000;
  const Bounds start = bounds_of(run(engine, 1, now));
  const Frame later = run(engine, 435, now);  // 10 s, a drop every 500 ms
  std::string strip;
  for (uint8_t on : later.lit)
    strip += on ? '#' : '.';
  printf("      lit on the first frame: %u; after 10 s: %s\n", static_cast<unsigned>(start.count), strip.c_str());
  check(start.empty(), "the strip starts empty");
  // The drops still falling are lit too; what has landed is a solid run from
  // pixel 0, about one particle in two dropped by now.
  check(strip.find('.') >= 8, "and fills up from the bottom");
}

// --- Xmas Twinkle -----------------------------------------------------------

/* Every light switches on its own clock, so what can be checked is the share of
 * lights on: the Duty Cycle slider moves it, Density sets how many lights there
 * are, and Glow lets a light fade out instead of cutting it. */
void test_xmas_twinkle() {
  printf("Xmas Twinkle\n");
  // Mean share of the strip lit over a minute, and the most distinct levels of
  // one pixel, which is 2 when lights only switch on and off.
  struct Seen {
    double lit{0};
    size_t most{0};
    bool dim{false};
  };
  const auto watch = [](int intensity, int custom1, int custom3) {
    Seen seen;
    Engine engine;
    if (!engine.init(100, 1) || !engine.set_effect("Xmas Twinkle")) {
      check(false, "Xmas Twinkle runs");
      return seen;
    }
    engine.set_palette(2);  // "* Color 1", the same colour for every light
    engine.set_primary_color(0x00FF0000u);
    engine.set_intensity(static_cast<uint8_t>(intensity));
    engine.set_custom1(static_cast<uint8_t>(custom1));
    engine.set_custom3(static_cast<uint8_t>(custom3));
    const int frames = 2600;
    for (int i = 0; i < frames; i++) {
      engine.render(1000 + i * 23);
      size_t lit = 0;
      for (size_t x = 0; x < 100; x++) {
        const uint32_t c = engine.canvas().get(x) & 0x00FFFFFFu;
        if (c != 0)
          lit++;
        if (c != 0 && c < 0x00F00000u)
          seen.dim = true;
      }
      seen.lit += static_cast<double>(lit) / (100.0 * frames);
      seen.most = std::max(seen.most, lit);
    }
    return seen;
  };
  const Seen few = watch(255, 10, 0), normal = watch(255, 43, 0), many = watch(255, 220, 0);
  const Seen sparse = watch(64, 220, 0), glow = watch(255, 43, 16);
  printf("      mean share lit at duty 10, 43 and 220: %.2f %.2f %.2f; most lit at density 64: %u of 100\n", few.lit,
         normal.lit, many.lit, static_cast<unsigned>(sparse.most));
  check(few.lit > 0 && few.lit < normal.lit && normal.lit < many.lit, "Duty Cycle sets how long lights stay on");
  check(sparse.most > 0 && sparse.most <= 25, "Density 64 puts a light on one pixel in four");
  check(!normal.dim, "with Glow at 0 a light is on or off");
  check(glow.dim, "and with Glow up it fades");
}

// --- Morse Code -------------------------------------------------------------

/* The strip against the code written out by hand: a dot is one pixel, a dash
 * three, with one dark pixel inside a letter, three between letters and seven
 * between words. The message ends on 14 dark pixels, the last letter's three
 * and eleven more. Drawn before the first step, so pixel 0 is the start. */
void test_morse_code() {
  printf("Morse Code\n");
  const auto draw = [](const char *text, bool punctuation, bool end) {
    std::string strip;
    Engine engine;
    if (!engine.init(200, 1) || !engine.set_effect("Morse Code")) {
      check(false, "Morse Code runs");
      return strip;
    }
    engine.set_text(text);
    engine.set_check2(punctuation);
    engine.set_check3(end);
    engine.render(1);
    for (size_t x = 0; x < 200; x++)
      strip += (engine.canvas().get(x) & 0x00FFFFFFu) != 0 ? '#' : '.';
    return strip;
  };
  const std::string gap = "..";  // after the dark pixel that ends every element
  const std::string s = "#.#.#." + gap, o = "###.###.###." + gap, e = "#." + gap, t = "###." + gap;
  const std::string tail(11, '.');
  const auto starts = [](const std::string &strip, const std::string &with) {
    return strip.compare(0, with.size(), with) == 0;
  };

  const std::string sos = s + o + s + tail;
  printf("      SOS: %s\n", draw("SOS", true, false).substr(0, sos.size()).c_str());
  check(starts(draw("SOS", true, false), sos + sos), "SOS is dots, dashes, dots, and repeats along the strip");
  check(draw("sos", true, false) == draw("SOS", true, false), "lower case is the same");
  check(starts(draw("E T", true, false), e + "...." + t + tail), "a space is seven dark pixels");
  const std::string comma = "###.###.#.#.###.###." + gap;
  check(starts(draw("E,T", true, false), e + comma + t + tail), "punctuation is sent with Check 2 on");
  check(starts(draw("E,T", false, false), e + t + tail), "and left out with it off");
  check(starts(draw("E", true, true), e + "#.###.#.###.#." + gap + tail), "Check 3 ends the message with .-.-.");
  check(starts(draw("E\xC3\xA9T", true, false), e + t + tail), "a character with no code is skipped");
  check(draw("", true, false) == draw("I Love WLED!", true, false), "an empty text sends WLED's own");
  const std::string longest(2000, '0');
  check(!draw(longest.c_str(), true, false).empty(), "a text past the 1023 pixel pattern is cut, not overrun");
}

// --- WLED's user_fx effects -------------------------------------------------

// Rows with a lit pixel, counted from the bottom up to the highest one.
int lit_height(const Canvas &canvas, int width, int height) {
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      if ((canvas.get(y * width + x) & 0x00FFFFFFu) != 0)
        return height - y;
    }
  }
  return 0;
}

// --- Diffusion Fire ---------------------------------------------------------

/* The palette has to span the flame at any size: upstream scales its index by
 * the number of pixels, which left 64x64 nearly black (PORTING.md, 43). */
void test_diffusion_fire() {
  printf("Diffusion Fire\n");
  struct Seen {
    int brightest{0};
    int height{0};
  };
  const auto watch = [](int side, int intensity, int custom1, int custom2) {
    Seen seen;
    Engine engine;
    if (!engine.init(side, side) || !engine.set_effect("Diffusion Fire")) {
      check(false, "Diffusion Fire runs");
      return seen;
    }
    engine.set_check1(true);
    engine.set_intensity(static_cast<uint8_t>(intensity));
    engine.set_custom1(static_cast<uint8_t>(custom1));
    engine.set_custom2(static_cast<uint8_t>(custom2));
    for (int i = 0; i < 400; i++) {
      engine.render(1000 + i * 23);
      for (int p = 0; p < side * side; p++) {
        const uint32_t c = engine.canvas().get(p);
        seen.brightest = std::max<int>(seen.brightest, R(c) + G(c) + B(c));
      }
      seen.height = std::max(seen.height, lit_height(engine.canvas(), side, side));
    }
    return seen;
  };
  const Seen small = watch(16, 128, 128, 128), large = watch(64, 128, 128, 128);
  const Seen slow = watch(64, 128, 0, 128), fast = watch(64, 128, 255, 128);
  printf("      brightest at 16x16 and 64x64: %d %d of 765; height at diffusion 0 and 255: %d %d\n", small.brightest,
         large.brightest, slow.height, fast.height);
  check(large.brightest > 300 && large.brightest * 10 > small.brightest * 9, "the palette is used as far at 64x64 as at 16x16");
  check(slow.height > fast.height, "Diffusion Speed shortens the flames");
  check(watch(16, 0, 128, 128).brightest == 0, "Spark rate 0 lights nothing");
  check(watch(16, 128, 128, 255).brightest == 0, "Turbulence 255 lets no spark through");
}

// --- Lava Lamp --------------------------------------------------------------

/* Blobs take up to half a minute to leave the bottom, so a still image of the
 * contact sheet run only shows the start. */
void test_lava_lamp() {
  printf("Lava Lamp\n");
  struct Seen {
    int height{0};
    size_t first{0};
    std::set<int> hues;
  };
  const auto watch = [](int custom1, int frames) {
    Seen seen;
    Engine engine;
    if (!engine.init(64, 64) || !engine.set_effect("Lava Lamp")) {
      check(false, "Lava Lamp runs");
      return seen;
    }
    engine.set_palette(11);  // Rainbow
    engine.set_custom1(static_cast<uint8_t>(custom1));
    for (int i = 0; i < frames; i++) {
      engine.render(1000 + i * 23);
      seen.height = std::max(seen.height, lit_height(engine.canvas(), 64, 64));
      for (int p = 0; p < 64 * 64; p++) {
        const uint32_t c = engine.canvas().get(p);
        if (i == 200 && (c & 0x00FFFFFFu) != 0)
          seen.first++;
        const int top = std::max({R(c), G(c), B(c)});
        if (top > 128)  // which channels are up, so one bit each for red, green and blue
          seen.hues.insert((R(c) * 2 > top) | (G(c) * 2 > top) << 1 | (B(c) * 2 > top) << 2);
      }
    }
    return seen;
  };
  const Seen normal = watch(128, 6000);
  const size_t small = watch(0, 201).first, big = watch(255, 201).first;
  printf("      highest row %d of 64, %u kinds of colour; pixels lit at blob size 0 and 255: %u %u\n", normal.height,
         static_cast<unsigned>(normal.hues.size()), static_cast<unsigned>(small), static_cast<unsigned>(big));
  check(normal.height == 64, "a blob rises from the bottom to the top");
  check(normal.hues.size() >= 3, "the blobs take their colours from the whole palette at 64x64");
  check(small > 0 && small < big, "Blob size makes them larger");
}

// --- Magma ------------------------------------------------------------------

void test_magma() {
  printf("Magma\n");
  // Mean share of the panel lit, and whether the last frame is one flat colour.
  struct Seen {
    double lit{0};
    bool flat{true};
  };
  const auto watch = [](int width, int height, int intensity, int custom1) {
    Seen seen;
    Engine engine;
    if (!engine.init(width, height) || !engine.set_effect("Magma")) {
      check(false, "Magma runs");
      return seen;
    }
    engine.set_intensity(static_cast<uint8_t>(intensity));
    engine.set_custom1(static_cast<uint8_t>(custom1));
    const int frames = 300, pixels = width * height;
    for (int i = 0; i < frames; i++) {
      engine.render(1000 + i * 23);
      int lit = 0;
      for (int p = 0; p < pixels; p++)
        lit += (engine.canvas().get(p) & 0x00FFFFFFu) != 0;
      seen.lit += static_cast<double>(lit) / pixels / frames;
    }
    for (int p = 1; p < pixels; p++)
      seen.flat = seen.flat && engine.canvas().get(p) == engine.canvas().get(0);
    return seen;
  };
  const double low = watch(64, 64, 0, 0).lit, high = watch(64, 64, 255, 0).lit, bombs = watch(64, 64, 0, 255).lit;
  printf("      mean share lit at height 0 and 255, and at 0 with every bomb: %.2f %.2f %.2f\n", low, high, bombs);
  check(low > 0 && low < high, "Magma height raises the magma");
  check(low < bombs, "Lava bombs adds bombs over it");
  // Half of 512 columns does not fit the uint8_t the bombs are counted in.
  check(!watch(512, 16, 192, 128).flat, "it runs on 512 columns");
}

// --- Perlinscape ------------------------------------------------------------

void test_perlinscape() {
  printf("Perlinscape\n");
  // Mean difference between neighbours in a row, and between two frames.
  struct Seen {
    double detail{0};
    double change{0};
  };
  const auto watch = [](int speed, int intensity, int custom3) {
    Seen seen;
    Engine engine;
    if (!engine.init(32, 32) || !engine.set_effect("Perlinscape")) {
      check(false, "Perlinscape runs");
      return seen;
    }
    engine.set_check1(false);  // one direction
    engine.set_speed(static_cast<uint8_t>(speed));
    engine.set_intensity(static_cast<uint8_t>(intensity));
    engine.set_custom3(static_cast<uint8_t>(custom3));
    const int frames = 200;
    std::vector<int> previous(32 * 32);
    for (int i = 0; i < frames; i++) {
      engine.render(1000 + i * 23);
      for (int p = 0; p < 32 * 32; p++) {
        const int red = R(engine.canvas().get(p));
        if (p % 32 != 0)
          seen.detail += std::abs(red - static_cast<int>(R(engine.canvas().get(p - 1)))) / (992.0 * frames);
        if (i > 0)
          seen.change += std::abs(red - previous[p]) / (1024.0 * (frames - 1));
        previous[p] = red;
      }
    }
    return seen;
  };
  const Seen normal = watch(64, 64, 0), wide = watch(64, 0, 0), fast = watch(255, 64, 0), turning = watch(64, 64, 31);
  printf("      detail at zoom 0 and 64: %.1f %.1f; change at speed 64 and 255, and turning: %.1f %.1f %.1f\n",
         wide.detail, normal.detail, normal.change, fast.change, turning.change);
  check(wide.detail * 2 < normal.detail, "Zoom sets how fine the landscape is");
  check(normal.change > 0 && normal.change < fast.change, "Speed sets how fast it moves");
  check(normal.change < turning.change, "Rotation speed turns it");
}

// --- Ants -------------------------------------------------------------------

void test_ants() {
  printf("Ants\n");
  struct Seen {
    double lit{0};  // mean pixels lit
    bool food{false};
  };
  const auto watch = [](int intensity, int custom1, bool gather) {
    Seen seen;
    Engine engine;
    if (!engine.init(200, 1) || !engine.set_effect("Ants")) {
      check(false, "Ants runs");
      return seen;
    }
    engine.set_palette(2);  // "* Color 1", so white can only be food
    engine.set_primary_color(0x00FF0000u);
    engine.set_intensity(static_cast<uint8_t>(intensity));
    engine.set_custom1(static_cast<uint8_t>(custom1));
    engine.set_check1(gather);
    const int frames = 2000;
    for (int i = 0; i < frames; i++) {
      engine.render(1000 + i * 23);
      for (size_t x = 0; x < 200; x++) {
        const uint32_t c = engine.canvas().get(x) & 0x00FFFFFFu;
        seen.lit += (c != 0) / static_cast<double>(frames);
        seen.food = seen.food || c == WHITE;
      }
    }
    return seen;
  };
  const Seen one = watch(0, 0, false), many = watch(255, 0, false), big = watch(0, 255, false);
  printf("      mean pixels lit: one ant %.1f, 13 ants %.1f, one ant at full size %.1f\n", one.lit, many.lit, big.lit);
  check(one.lit > 0.9 && one.lit < 1.1, "# of ants at 0 is one ant, of one pixel");
  check(many.lit > 8 && many.lit <= 13, "and at 255 thirteen on 200 pixels");
  check(big.lit > 15 && big.lit <= 20, "Ant size goes up to 20 pixels");
  check(!many.food && watch(255, 0, true).food, "ants carry food only when they gather it");
}

// --- Dissolve Plus ----------------------------------------------------------

/* Counts the times the strip goes from full to all background. Over a colour
 * the fade rounds to a stop short of it, which upstream waits on for good with
 * Complete on (PORTING.md, 43). */
void test_dissolve_plus() {
  printf("Dissolve Plus\n");
  const auto cycles = [](uint32_t background, int fade) {
    Engine engine;
    if (!engine.init(60, 1) || !engine.set_effect("Dissolve Plus")) {
      check(false, "Dissolve Plus runs");
      return 0;
    }
    engine.set_secondary_color(background);
    engine.set_speed(255);
    engine.set_intensity(255);
    engine.set_custom1(255);
    engine.set_custom3(static_cast<uint8_t>(fade));
    int seen = 0;
    bool full = false;
    for (int i = 0; i < 6000; i++) {
      engine.render(1000 + i * 23);
      size_t empty = 0;
      for (size_t x = 0; x < 60; x++)
        empty += engine.canvas().get(x) == background;
      if (empty == 0)
        full = true;
      if (empty == 60 && full) {
        full = false;
        seen++;
      }
    }
    return seen;
  };
  const int black = cycles(0x00000000u, 16), blue = cycles(0x00102040u, 16), at_once = cycles(0x00102040u, 0);
  printf("      times emptied in 6000 frames: over black %d, over blue %d, over blue with no fade %d\n", black, blue,
         at_once);
  check(black > 2, "it fills and empties over black");
  check(blue > 2, "and over a colour");
  check(at_once > blue, "Fade rate 0 drops a pixel at once");

  Engine engine;
  if (!engine.init(60, 1) || !engine.set_effect("Dissolve Plus")) {
    check(false, "Dissolve Plus runs");
    return;
  }
  engine.set_speed(255);
  engine.set_intensity(255);
  engine.set_custom1(255);
  engine.set_custom2(255);  // keep the last one
  engine.set_custom3(0);
  engine.set_check3(true);
  size_t lit = 0;
  for (int i = 0; i < 3000; i++) {
    engine.render(1000 + i * 23);
    lit = 0;
    for (size_t x = 0; x < 60; x++)
      lit += engine.canvas().get(x) != 0;
  }
  check(lit == 1, "Last one leaves a single pixel lit");
}

// --- Spinning Wheel ---------------------------------------------------------

void test_spinning_wheel() {
  printf("Spinning Wheel\n");
  // The lit pixel on every frame of one strip, the first of them if several.
  const auto positions = [](bool spin, int custom1, size_t &size) {
    std::vector<int> seen;
    Engine engine;
    if (!engine.init(60, 1) || !engine.set_effect("Spinning Wheel")) {
      check(false, "Spinning Wheel runs");
      return seen;
    }
    engine.set_custom1(static_cast<uint8_t>(custom1));
    engine.set_check1(spin);
    for (int i = 0; i < 3000; i++) {
      engine.render(1000 + i * 23);
      int first = -1;
      size = 0;
      for (int x = 0; x < 60; x++) {
        if ((engine.canvas().get(x) & 0x00FFFFFFu) == 0)
          continue;
        size++;
        if (first < 0)
          first = x;
      }
      seen.push_back(first);
    }
    return seen;
  };
  size_t small = 0, large = 0;
  const std::vector<int> still = positions(false, 0, small), spun = positions(true, 0, small);
  positions(true, 255, large);
  check(std::all_of(still.begin(), still.end(), [](int x) { return x <= 0 || x == 59; }),
        "without Spin me! it stays at the start");
  // A stop is three seconds on one pixel; after it the wheel starts again.
  int stops = 0, held = 0;
  std::set<int> where;
  for (size_t i = 1; i < spun.size(); i++) {
    held = spun[i] == spun[i - 1] ? held + 1 : 0;
    if (held == 130) {
      stops++;
      where.insert(spun[i]);
    }
  }
  printf("      %d stops in 69 s, on %u pixels\n", stops, static_cast<unsigned>(where.size()));
  check(stops >= 3, "it stops, waits and spins again");
  check(where.size() > 1, "and not always in the same place");
  check(small == 1 && large == 10, "Spinner size goes from 1 to 10 pixels");
}

// --- Jack-o-Lantern ---------------------------------------------------------

void test_jack_o_lantern() {
  printf("Jack-o-Lantern\n");
  // Candle light seen through the face on the fullest frame of the last of
  // three seconds, in pixels. Skin, candle and stem are red, green and blue.
  const auto face = [](float volume, bool real_audio, bool animate, size_t &stem) {
    SteadyAudio audio;
    audio.d.volume_smth = volume;
    if (real_audio)
      set_audio_source(&audio);
    Engine engine;
    size_t most = 0;
    if (engine.init(64, 64) && engine.set_effect("Jack-o-Lantern")) {
      engine.set_check2(animate);
      engine.set_check3(true);
      engine.set_primary_color(0x00FF0000u);
      engine.set_secondary_color(0x0000FF00u);
      engine.set_tertiary_color(0x000000FFu);
      for (int i = 0; i < 130; i++) {
        engine.render(1000 + i * 23);
        size_t lit = 0;
        stem = 0;
        for (size_t p = 0; p < 64 * 64; p++) {
          const uint32_t c = engine.canvas().get(p);
          lit += G(c) > R(c);
          stem += B(c) == 255;
        }
        if (i >= 87)
          most = std::max(most, lit);
      }
    }
    set_audio_source(nullptr);
    return most;
  };
  size_t stem = 0;
  const size_t shut = face(0, true, false, stem), loud = face(200, true, false, stem);
  const size_t alone = face(0, true, true, stem), simulated = face(0, false, false, stem);
  printf("      face pixels lit: silence %u, loud %u, animated in silence %u, no microphone %u\n",
         static_cast<unsigned>(shut), static_cast<unsigned>(loud), static_cast<unsigned>(alone),
         static_cast<unsigned>(simulated));
  check(shut > 0 && loud > shut + 50, "sound opens the mouth");
  check(alone > shut, "Animate in silence moves it without sound");
  check(simulated > shut, "and it always moves with no microphone");
  check(stem > 0, "Custom colors takes the three segment colours");
}

// --- Blurz Plus -------------------------------------------------------------

void test_blurz_plus() {
  printf("Blurz Plus\n");
  // Where the light is on a strip of 160, as a mean position weighted by brightness.
  const auto place = [](float peak, int band, bool freq_map, bool scanner, float volume) {
    SteadyAudio audio;
    audio.d.volume_smth = volume;
    audio.d.fft_major_peak = peak;
    for (int i = 0; i < 16; i++)
      audio.d.fft_result[i] = band < 0 || band == i ? 200 : 0;
    set_audio_source(&audio);
    Engine engine;
    double sum = 0, weight = 0;
    if (engine.init(160, 1) && engine.set_effect("Blurz Plus")) {
      engine.set_check1(freq_map);
      engine.set_check2(scanner);
      for (int i = 0; i < 400; i++) {
        engine.render(1000 + i * 23);
        for (int x = 0; x < 160; x++) {
          const uint32_t c = engine.canvas().get(x);
          const double v = R(c) + G(c) + B(c);
          sum += v * x;
          weight += v;
        }
      }
    }
    set_audio_source(nullptr);
    return weight > 0 ? sum / weight : -1.0;
  };
  const double low = place(100, -1, true, false, 100), high = place(8000, -1, true, false, 100);
  const double bass = place(100, 1, false, true, 100), treble = place(100, 14, false, true, 100);
  printf("      FreqMap at 100 Hz and 8 kHz: %.0f %.0f of 160; GEQ Scanner on bands 1 and 14: %.0f %.0f\n", low, high,
         bass, treble);
  check(low >= 0 && low < 40 && high > 120, "FreqMap places the blob by frequency");
  check(bass >= 0 && bass < 40 && treble > 120, "GEQ Scanner places it by band");
  check(place(100, -1, false, false, 0) < 0, "silence draws nothing");
}

// --- Pong -------------------------------------------------------------------

/* As MM has it, the ball jumps past the rackets: at the default speed neither
 * one is hit in ten minutes at any of these sizes (PORTING.md, 49). */
void test_pong() {
  printf("Pong\n");
  struct Seen {
    int left{0};      // times each racket turns white
    int right{0};
    int max_step{0};  // most columns the ball crosses in one frame
  };
  const auto watch = [](int width, int height, int speed, int frames) {
    Seen seen;
    Engine engine;
    if (!engine.init(width, height) || !engine.set_effect("Pong")) {
      check(false, "Pong runs");
      return seen;
    }
    engine.set_speed(static_cast<uint8_t>(speed));
    bool was_left = false, was_right = false;
    int last = -1;
    for (int i = 0; i < frames; i++) {
      engine.render(1000 + i * 23);
      bool left = false, right = false;
      int ball = -1;
      for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
          const uint32_t c = engine.canvas().get(y * width + x) & 0x00FFFFFFu;
          left |= x == 0 && c == WHITE;
          right |= x == width - 1 && c == WHITE;
          // The score is in the top 6 rows, the net in the middle column.
          if (c != 0 && y >= 6 && x != 0 && x != width - 1 && x != width / 2)
            ball = x;
        }
      }
      seen.left += left && !was_left;
      seen.right += right && !was_right;
      if (ball >= 0 && last >= 0)
        seen.max_step = std::max(seen.max_step, std::abs(ball - last));
      last = ball;
      was_left = left;
      was_right = right;
    }
    return seen;
  };
  const int sizes[][2] = {{16, 16}, {64, 32}, {64, 64}};
  for (const auto &size : sizes) {
    const Seen seen = watch(size[0], size[1], 128, 26000);
    printf("      %dx%d, ten minutes: left racket hit %d times, right %d; ball moves %d columns a frame at most\n",
           size[0], size[1], seen.left, seen.right, seen.max_step);
    check(seen.left > 100 && seen.right > 100, "both rackets hit the ball at the default speed");
    check(seen.max_step <= 5, "the ball never moves further than Speed says, 128 / 30 pixels");
  }
  check(watch(64, 64, 0, 500).max_step == 0, "Speed 0 holds the ball still");

  // The colours of the first frame, the two rackets first.
  const auto colors = [](int palette) {
    std::vector<uint32_t> seen;
    Engine engine;
    if (engine.init(32, 32) && engine.set_effect("Pong")) {
      engine.set_palette(palette);
      engine.set_primary_color(GREEN);
      engine.render(1000);
      for (int x : {0, 31, 16})
        seen.push_back(engine.canvas().get(16 * 32 + x) & 0x00FFFFFFu);
    }
    return seen;
  };
  const auto plain = colors(0), rainbow = colors(11);
  check(plain.size() == 3 && plain[0] == GREEN && plain[1] == GREEN && plain[2] == GREEN,
        "without a palette everything takes the first colour");
  check(rainbow.size() == 3 && rainbow[0] != rainbow[1] && rainbow[0] != 0 && rainbow[1] != 0,
        "with one the two rackets differ");
}

// --- 3D Cube ----------------------------------------------------------------

/* As MM has it, the cube turns a degree a frame. Here it goes by time
 * (PORTING.md, 49), so frames drawn at the same moment match at any rate. */
void test_3d_cube() {
  printf("3D Cube\n");
  constexpr int SIDE = 64;
  constexpr uint32_t TURN = 360 * FRAMETIME;
  // A turn and the first frame of the next, a frame every step ms, and the widest column span of any.
  const auto turn = [](int intensity, uint32_t step, int &span) {
    std::vector<std::vector<uint32_t>> frames;
    span = 0;
    Engine engine;
    if (!engine.init(SIDE, SIDE) || !engine.set_effect("3D Cube")) {
      check(false, "3D Cube runs");
      return frames;
    }
    engine.set_palette(11);  // Rainbow, since its own default changes with time
    engine.set_intensity(static_cast<uint8_t>(intensity));
    for (uint32_t t = 0; t <= TURN; t += step) {
      engine.render(1000 + t);
      std::vector<uint32_t> frame(SIDE * SIDE);
      int first = SIDE, last = -1;
      for (int p = 0; p < SIDE * SIDE; p++) {
        frame[p] = engine.canvas().get(p) & 0x00FFFFFFu;
        if (frame[p] != 0) {
          first = std::min(first, p % SIDE);
          last = std::max(last, p % SIDE);
        }
      }
      span = std::max(span, last - first + 1);
      frames.push_back(std::move(frame));
    }
    return frames;
  };
  int small = 0, normal = 0;
  turn(32, FRAMETIME, small);
  const auto frames = turn(128, FRAMETIME, normal);
  printf("      widest over a turn at Perspective 32 and 128: %d %d of %d columns\n", small, normal, SIDE);
  check(small > 0 && small < normal, "Perspective makes the cube larger");
  if (frames.size() == 361) {
    check(frames[0] == frames[360], "it is back where it started after a turn");
    check(frames[0] != frames[90], "and it turns in between");
    int span = 0;
    const auto slow = turn(128, 3 * FRAMETIME, span);
    bool same = slow.size() == 121;
    for (size_t i = 0; same && i < slow.size(); i++)
      same = slow[i] == frames[i * 3];
    check(same, "at a third of the frame rate it turns as fast");
  }
}

// --- PS Comet ---------------------------------------------------------------

/* 200 columns is more than the particle system has sources, and upstream then
 * leaves the right of the panel empty (PORTING.md, 43). */
void test_ps_comet() {
  printf("PS Comet\n");
  const auto columns = [](int width, int intensity, int &rightmost) {
    Engine engine;
    size_t lit = 0;
    rightmost = -1;
    if (!engine.init(width, 16) || !engine.set_effect("PS Comet")) {
      check(false, "PS Comet runs");
      return lit;
    }
    engine.set_intensity(static_cast<uint8_t>(intensity));
    for (int i = 0; i < 2000; i++) {
      engine.render(1000 + i * 23);
      for (int x = 0; x < width; x++) {
        for (int y = 0; y < 16; y++) {
          if ((engine.canvas().get(y * width + x) & 0x00FFFFFFu) != 0) {
            lit++;
            rightmost = std::max(rightmost, x);
            break;
          }
        }
      }
    }
    return lit;
  };
  int right = 0, wide = 0;
  const size_t many = columns(32, 255, right), few = columns(32, 0, right);
  columns(200, 255, wide);
  printf("      columns lit over 2000 frames at frequency 0 and 255: %u %u; rightmost of 200: %d\n",
         static_cast<unsigned>(few), static_cast<unsigned>(many), wide);
  check(few > 0 && few * 2 < many, "Comet Frequency brings more of them");
  check(wide >= 195, "comets fall over the whole width of a wide panel");
}

// --- Analog Clock 2D --------------------------------------------------------

LocalTime g_clock_time{};
bool g_clock_set = true;
bool test_clock_source(LocalTime &out) {
  out = g_clock_time;
  return g_clock_set;
}

void test_analog_clock() {
  printf("Analog Clock 2D\n");
  // The centre is 16, 16, the hands 8, 11 and 14 pixels long.
  const auto draw = [](uint8_t hour, uint8_t minute, uint8_t second, bool seconds, Engine &engine) {
    g_clock_time = {hour, minute, second};
    if (!engine.init(33, 33) || !engine.set_effect("Analog Clock 2D"))
      return false;
    engine.set_check1(seconds);
    engine.set_check2(false);
    engine.set_primary_color(0xFF0000);
    engine.set_secondary_color(0x00FF00);
    engine.set_tertiary_color(0x0000FF);
    for (int i = 0; i < 3; i++)
      engine.render(1000 + i * 23);
    return true;
  };
  const auto at = [](Engine &engine, int x, int y) { return engine.canvas().get(y * 33 + x) & 0x00FFFFFFu; };
  const auto hands = [](Engine &engine) {
    size_t lit = 0;
    for (size_t i = 0; i < 33 * 33; i++) {
      const uint32_t c = engine.canvas().get(i) & 0x00FFFFFFu;
      lit += c == 0xFF0000 || c == 0x00FF00 || c == 0x0000FF;
    }
    return lit;
  };

  set_clock_source(test_clock_source);
  {
    Engine engine;
    check(draw(3, 0, 30, true, engine) && at(engine, 22, 16) == 0xFF0000 && at(engine, 16, 8) == 0x00FF00 &&
              at(engine, 16, 28) == 0x0000FF,
          "3:00:30 points right, up and down");
  }
  {
    Engine engine;
    check(draw(21, 30, 0, false, engine) && at(engine, 16, 24) == 0x00FF00 && at(engine, 11, 14) == 0xFF0000,
          "21:30 is half past nine");
  }
  {
    Engine engine;
    g_clock_set = false;
    check(draw(3, 0, 30, true, engine) && hands(engine) == 0 && at(engine, 16, 0) == 0x333333,
          "a clock that is not set yet has a dial and no hands");
    g_clock_set = true;
  }
  set_clock_source(nullptr);
  {
    Engine engine;
    check(draw(0, 0, 0, true, engine) && hands(engine) > 0, "with no source the simulator's clock runs");
  }
}

// --- circles --------------------------------------------------------------------

/* WLED #5798. The filled disc stopped at the exact radius, which leaves one
 * pixel alone at each of the four ends; the hard edged outline stepped its error
 * term with the next pixel's x and y, and cut up to 1.2 pixels inside the circle.
 * Both are held to the true distance from the centre here, in squares: half a
 * pixel either side of r is r * r - r to r * r + r. */
void test_circles() {
  printf("circles\n");
  constexpr int SIZE = 72, C = SIZE / 2;
  Engine engine;
  if (!engine.init(SIZE, SIZE) || !engine.set_effect("Blobs")) {
    check(false, "a 72x72 canvas");
    return;
  }
  Segment &seg = engine.segment();
  using Mask = std::vector<uint8_t>;
  const auto draw = [&](bool filled, int radius) {
    seg.fill(0);
    if (filled)
      seg.fill_circle(C, C, radius, 0xFFFFFF);
    else
      seg.draw_circle(C, C, radius, 0xFFFFFF);
    Mask mask(SIZE * SIZE);
    for (int y = 0; y < SIZE; y++)
      for (int x = 0; x < SIZE; x++)
        mask[y * SIZE + x] = seg.get_pixel_color_xy(x, y) != 0;
    return mask;
  };
  int wrong = 0, off = 0, gaps = 0;
  for (int radius = 2; radius <= 32; radius++) {
    const Mask disc = draw(true, radius);
    const Mask ring = draw(false, radius);
    const int inner = radius * radius - radius, outer = radius * radius + radius;
    // The columns of the lower right octant the outline has a pixel in.
    std::vector<uint8_t> column(radius + 1);
    for (int y = 0; y < SIZE; y++) {
      for (int x = 0; x < SIZE; x++) {
        const int dx = x - C, dy = y - C;
        const int d2 = dx * dx + dy * dy;
        wrong += disc[y * SIZE + x] != (d2 < outer);
        if (!ring[y * SIZE + x])
          continue;
        off += d2 <= inner || d2 > outer;
        if (dx >= 0 && dy >= dx && dx <= radius)
          column[dx] = 1;
      }
    }
    for (int x = 0; 2 * x * x <= radius * radius; x++)
      gaps += !column[x];
  }
  printf("      radius 2 to 32: %d wrong disc pixels, %d outline pixels over half a pixel off, %d gaps\n", wrong, off,
         gaps);
  check(wrong == 0, "a filled circle is every pixel within half a pixel of its radius");
  check(off == 0 && gaps == 0, "the outline follows the circle all the way round");
}

// --- the arc mapping ------------------------------------------------------------

/* WLED #4994. The arc mapping draws a 1D effect as rings around the top left
 * corner. The rings were sampled by angle, which left pixels on larger panels
 * that no ring touched, and reading a ring back looked along the top edge only,
 * so every ring wider than the panel read black. */
void test_arc_mapping() {
  printf("The arc mapping\n");
  static const int SIZES[][2] = {{2, 2},   {2, 9},   {9, 2},    {3, 2},    {16, 16}, {31, 17},
                                 {32, 64}, {64, 32}, {64, 64}, {128, 64}, {64, 128}, {128, 128}};
  constexpr uint32_t BACK = 0x010203;
  int undrawn = 0, misread = 0;
  for (const auto &size : SIZES) {
    const int w = size[0], h = size[1];
    Engine engine;
    if (!engine.init(w, h) || !engine.set_effect("Blobs")) {
      check(false, "a canvas for the arc mapping");
      return;
    }
    Segment &seg = engine.segment();
    seg.map1d2d = M12_P_ARC;
    const int rings = static_cast<int>(seg.length());
    // Each ring alone, on a background no ring uses, must read back as itself.
    for (int i = 0; i < rings; i++) {
      seg.fill(BACK);
      seg.set_pixel_color(i, 0xFFFFFF);
      misread += seg.get_pixel_color(i) != 0xFFFFFF;
    }
    // All of them, innermost first, must leave nothing of the background.
    seg.fill(BACK);
    for (int i = 0; i < rings; i++)
      seg.set_pixel_color(i, 0x100000u + i);
    int left = 0;
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
        left += seg.get_pixel_color_xy(x, y) == BACK;
    undrawn += left;
    if (left != 0)
      printf("      %dx%d: %d pixels no ring draws\n", w, h, left);
  }
  printf("      over 12 sizes: %d pixels no ring draws, %d rings that read back wrong\n", undrawn, misread);
  check(undrawn == 0, "every pixel is on a ring");
  check(misread == 0, "every ring reads back what was drawn on it");
}

/* The 1D particle system draws a mapped effect into its own buffer, one entry
 * per ring. PS Fire 1D keeps nothing after that buffer, so the sanitizers stop
 * on it when it is a ring short. 64x64 is a size where the diagonal rounds up
 * (90.5 to 91) and is longer than the pinwheel. */
void test_arc_particle_buffer() {
  printf("1D particles on the arc mapping\n");
  Engine engine;
  if (!engine.init(64, 64) || !engine.set_effect("PS Fire 1D")) {
    check(false, "PS Fire 1D runs at 64x64");
    return;
  }
  engine.segment().map1d2d = M12_P_ARC;
  uint32_t now = 1000;
  run(engine, 200, now);
  const unsigned rings = engine.segment().length();
  const unsigned room = particleMaxMappingLength(engine.segment());
  printf("      %u rings, room for %u\n", rings, room);
  check(rings == 91 && room >= rings, "the particle buffer holds every ring");
}

int main() {
  test_clock_wrap();
  test_stream_past_16_bits();
  test_drift_after_days();
  test_gravimeter_loud();
  test_color_fade_video();
  test_meteor_options();
  test_hourglass_fill();
  test_xmas_twinkle();
  test_morse_code();
  test_diffusion_fire();
  test_lava_lamp();
  test_magma();
  test_perlinscape();
  test_ants();
  test_dissolve_plus();
  test_spinning_wheel();
  test_jack_o_lantern();
  test_blurz_plus();
  test_pong();
  test_3d_cube();
  test_ps_comet();
  test_analog_clock();
  test_circles();
  test_arc_mapping();
  test_arc_particle_buffer();
  test_scrolling_text();
  test_control_defaults();
  test_palette_defaults();
  test_palette_sweep();
  test_labels();
  test_gamma();
  test_segment_data_budget();
  test_collision_bins();
  test_simulated_peak();
  test_output_availability();
  test_past_255();
  printf("\n%d failure(s)\n", failures);
  return failures;
}
