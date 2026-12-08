// Tests for api.h, the surface CHANGELOG.md promises does not move in a minor
// release.
//
// Two kinds of check. The names: every effect name and every palette name, and
// the palette order, against lists read out of WLED's own source by
// expected_names.py, not out of this code. And the calls: the Game Day fixture
// (gameday_fixture.cpp) run against a real WledFxController, with the values
// it should see worked out by hand from the WLED metadata strings quoted next
// to each check.
//
// Exit status is the number of failures.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "gameday_fixture.h"
#include "wled_fx.h"

#if !defined(WLED_FX_API_LEVEL) || WLED_FX_API_LEVEL < 1
#error "wled_fx.h no longer brings in api.h"
#endif

namespace fx = esphome::wled_fx::api;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

std::vector<std::string> read_list(const char *file) {
  std::vector<std::string> out;
  const std::string path = std::string(WLED_FX_EXPECTED_DIR) + "/" + file;
  FILE *in = fopen(path.c_str(), "rb");
  if (in == nullptr) {
    check(false, "could not open " + path);
    return out;
  }
  char buf[256];
  while (fgets(buf, sizeof(buf), in) != nullptr) {
    std::string line(buf);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
      line.pop_back();
    if (line.empty() || line[0] == '#')
      continue;
    out.push_back(line);
  }
  fclose(in);
  return out;
}

std::string lower(std::string s) {
  for (char &ch : s)
    if (ch >= 'A' && ch <= 'Z')
      ch = static_cast<char>(ch - 'A' + 'a');
  return s;
}

void test_palettes() {
  printf("palettes\n");
  const auto expected = read_list("expected_palettes.txt");
  check(fx::palette_count() == expected.size(),
        "palette_count() is " + std::to_string(fx::palette_count()) + ", WLED 16.0.1 has " +
            std::to_string(expected.size()));
  int wrong = 0;
  for (size_t id = 0; id < expected.size() && id < fx::palette_count(); id++) {
    if (expected[id] != fx::palette_name(id)) {
      check(false, "palette " + std::to_string(id) + " is '" + fx::palette_name(id) + "', WLED's is '" +
                       expected[id] + "'");
      wrong++;
    }
    if (fx::palette_index(expected[id].c_str()) != static_cast<int>(id)) {
      check(false, "palette_index('" + expected[id] + "') is not " + std::to_string(id));
      wrong++;
    }
  }
  check(wrong == 0, "every palette name, and its ID, matches WLED's list in order");
  check(fx::palette_index("* colors only") == 5, "palette_index ignores case");
  check(fx::palette_index("No Such Palette") == -1, "palette_index of an unknown name is -1");
  check(std::strcmp(fx::palette_name(fx::palette_count()), "") == 0, "palette_name past the end is \"\"");
}

void test_effect_names() {
  printf("effect names\n");
  const auto expected = read_list("expected_effects.txt");
  check(fx::effect_count() == expected.size(), "effect_count() is " + std::to_string(fx::effect_count()) +
                                                    ", the list has " + std::to_string(expected.size()));
  std::set<std::string> want;
  for (const auto &name : expected)
    want.insert(name);
  int wrong = 0;
  char buf[64];
  for (size_t i = 0; i < fx::effect_count(); i++) {
    fx::effect_display_name(i, buf, sizeof(buf));
    if (want.erase(buf) == 0) {
      check(false, std::string("registered effect '") + buf + "' is not in the list");
      wrong++;
    }
    if (fx::effect_index(buf) != static_cast<int>(i) || fx::effect_index(lower(buf).c_str()) != static_cast<int>(i)) {
      check(false, std::string("effect_index('") + buf + "') does not find it");
      wrong++;
    }
  }
  for (const auto &name : want) {
    check(false, "'" + name + "' from the list is not registered");
    wrong++;
  }
  check(wrong == 0, "the registry holds exactly the listed effects, each found by its name in any case");
  check(fx::effect_index("No Such Effect") == -1, "effect_index of an unknown name is -1");
  check(fx::effect_at(fx::effect_count()) == nullptr, "effect_at past the end is nullptr");
  std::strcpy(buf, "x");
  check(fx::effect_display_name(fx::effect_count(), buf, sizeof(buf)) == 0 && buf[0] == '\0',
        "effect_display_name past the end writes \"\" and returns 0");
}

void test_fixture() {
  printf("Game Day fixture against a 2D controller\n");
  fx::Controller c;
  c.set_layout_2d(true);
  c.engine().init(16, 16);
  int notified = 0;
  c.add_on_state_change_callback([&notified]() { notified++; });

  // "Blink@!,Duty cycle;!,!;!;01": 0D and 1D only, so a matrix does not offer it.
  check(gameday_fixture::effect(&c, "matrix") == "Matrix", "effect('matrix') gives WLED's spelling, 'Matrix'");
  check(gameday_fixture::effect(&c, "Blink").empty(), "effect('Blink') is \"\" on a matrix, which does not offer it");
  check(gameday_fixture::effect(&c, "No Such Effect").empty(), "effect() of an unknown name is \"\"");

  // JSON_palette_names: "Default","* Random Cycle","* Color 1","* Colors 1&2","* Color Gradient","* Colors Only"
  check(gameday_fixture::palette_id("* Colors Only") == 5, "palette_id('* Colors Only') is 5");
  check(gameday_fixture::palette_name(5) == "* Colors Only", "palette_name(5) is '* Colors Only'");
  check(gameday_fixture::palette_name(200).empty(), "palette_name(200) is \"\"");

  const uint32_t team[3] = {0x0030FF, 0xFFFFFF, 0x000000};
  gameday_fixture::slots(&c, team);
  check(fx::color_slot(&c, 0) == 0x0030FF && fx::color_slot(&c, 1) == 0xFFFFFF && fx::color_slot(&c, 2) == 0,
        "slots() lands in color_slot 0 to 2");
  check(fx::color_slot(&c, 3) == 0, "color_slot past 2 reads 0");

  // "Fireworks@,Frequency;!,!;!;12;ix=192,pal=11": colours "!,!", so slot 1 is
  // its background. "Black Hole@...;!;!;2;pal=11": one colour, slot 0.
  const int fireworks = fx::effect_index("Fireworks");
  const int black_hole = fx::effect_index("Black Hole");
  check(fireworks >= 0 && black_hole >= 0, "Fireworks and Black Hole are registered");
  notified = 0;
  check(fx::set_effect(&c, "Fireworks"), "set_effect('Fireworks')");
  check(notified == 1, "set_effect republishes once");
  check(gameday_fixture::bg_slot(&c), "bg_slot() is true on Fireworks");
  check(fx::control(&c, fx::Control::PALETTE) == 11, "Fireworks starts on its own palette, 11");
  check(fx::control(&c, fx::Control::INTENSITY) == 192, "and its own intensity, 192");
  check(fx::control(&c, fx::Control::SPEED) == 128, "and WLED's default speed, 128, which it does not name");
  check(fx::set_effect_index(&c, (size_t) black_hole), "set_effect_index(Black Hole)");
  check(!gameday_fixture::bg_slot(&c), "bg_slot() is false on Black Hole");

  // Pinned palette: survives the effect being selected again, and palette_unpin
  // gives the effect its own back.
  fx::set_effect(&c, "Fireworks");
  notified = 0;
  fx::set_control(&c, fx::Control::PALETTE, 5);
  check(notified == 1, "set_control republishes once");
  fx::set_effect_index(&c, fx::current_effect_index(&c));
  check(fx::control(&c, fx::Control::PALETTE) == 5, "a pinned palette survives selecting the effect again");
  check(fx::current_palette_name(&c) == "* Colors Only", "current_palette_name follows it");
  gameday_fixture::palette_unpin(&c);
  check(fx::control(&c, fx::Control::PALETTE) == 11, "palette_unpin puts Fireworks' own palette, 11, back");

  // A pinned control follows into the next effect; unpinned, it refills.
  fx::set_control(&c, fx::Control::INTENSITY, 50);
  fx::set_effect_index(&c, (size_t) black_hole);
  fx::set_effect(&c, "Fireworks");
  check(fx::control(&c, fx::Control::INTENSITY) == 50, "a pinned intensity survives two effect changes");
  fx::unpin_control(&c, fx::Control::INTENSITY);
  check(fx::control(&c, fx::Control::INTENSITY) == 50, "unpin_control does not change the value now");
  fx::set_effect(&c, "Fireworks");
  check(fx::control(&c, fx::Control::INTENSITY) == 192, "and the next effect change refills it, to 192");

  fx::set_control(&c, fx::Control::CUSTOM3, 200);
  check(fx::control(&c, fx::Control::CUSTOM3) == 31, "custom 3 is clamped to 31");
  fx::set_control(&c, fx::Control::CHECK2, 7);
  check(fx::control(&c, fx::Control::CHECK2) == 1, "a check reads back as 1");

  // Not offered, or past the end: nothing changes and nothing is republished.
  const int blink = fx::effect_index("Blink");
  const size_t before = fx::current_effect_index(&c);
  notified = 0;
  check(blink >= 0 && !fx::effect_offered(&c, (size_t) blink), "Blink is registered and not offered on a matrix");
  check(!fx::set_effect_index(&c, (size_t) blink), "set_effect_index refuses Blink here");
  check(!fx::set_effect_index(&c, fx::effect_count()), "set_effect_index refuses an index past the end");
  check(!fx::set_effect(&c, "Blink"), "set_effect refuses Blink here");
  check(fx::current_effect_index(&c) == before && notified == 0, "and the effect and entities are left alone");

  check(gameday_fixture::start(&c, 1000) == "Fireworks", "start() names the running effect");
  check(std::isnan(gameday_fixture::fps(&c)) && std::isnan(gameday_fixture::render_us(&c)) &&
            std::isnan(gameday_fixture::output_us(&c)),
        "the sensors read NAN before a frame is measured");
}

}  // namespace

int main() {
  test_palettes();
  test_effect_names();
  test_fixture();
  printf("%d failure(s)\n", failures);
  return failures;
}
