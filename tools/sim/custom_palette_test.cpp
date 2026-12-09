// Tests for the custom palettes, "Team" to "Team 4" (api.h level 3).
//
// Every expected colour below is worked out by hand from the stops, with the
// arithmetic in the comment next to it, not read back from the code under
// test. The rule the arithmetic follows is WLED's: loadCustomPalettes() in
// colors.cpp puts the stops in a buffer of 255s, and FastLED's
// loadDynamicGradientPalette() spreads each pair of stops over the 16 entries
// with fill_gradient_RGB(), which steps each channel by
// trunc(distance * 65536 / steps) and keeps the top 16 bits. So entry 0 is
// always the first stop, and the last entry is the last stop or one count
// under it, when 15 does not divide the distance.
//
// Exit status is the number of failures.

#include <cstdio>
#include <string>

#include "wled_fx.h"

namespace fx = esphome::wled_fx::api;
using esphome::wled_fx::CRGB;
using esphome::wled_fx::CRGBPalette16;
using esphome::wled_fx::Engine;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

std::string hex(uint32_t c) {
  char buf[16];
  snprintf(buf, sizeof(buf), "%06X", static_cast<unsigned>(c & 0xFFFFFF));
  return buf;
}

uint32_t rgb(const CRGB &c) { return (uint32_t(c.r) << 16) | (uint32_t(c.g) << 8) | c.b; }

void check_entry(const CRGBPalette16 &pal, int entry, uint32_t expected, const std::string &what) {
  const uint32_t got = rgb(pal.entries[entry]);
  check(got == expected, what + ": entry " + std::to_string(entry) + " is " + hex(got) + ", expected " + hex(expected));
}

// What an engine on `palette` hands an effect: begin_draw() loads it.
CRGBPalette16 rendered_palette(uint8_t palette) {
  Engine engine;
  engine.init(16, 1);
  engine.set_effect("Solid");
  engine.set_palette(palette);
  engine.render(1000);
  return engine.segment().palette_ref();
}

void test_default_build() {
  printf("nothing set: today's list\n");
  check(fx::palette_count() == 72, "palette_count() is still 72");
  check(fx::palette_index("Team") == -1, "'Team' is not a palette until it is set");
  check(std::string(fx::palette_name(200)).empty(), "palette_name(200) is \"\"");
  check(fx::custom_palette_id(0) == -1, "custom_palette_id(0) is -1");
  // An unset custom ID renders as Party (ID 6), WLED's fallback.
  const CRGBPalette16 unset = rendered_palette(200);
  const CRGBPalette16 party = rendered_palette(6);
  bool same = true;
  for (int i = 0; i < 16; i++)
    same = same && rgb(unset.entries[i]) == rgb(party.entries[i]);
  check(same, "an engine on ID 200 with nothing set draws Party");
}

void test_two_stops() {
  printf("two stops, navy to silver\n");
  // Navy 002080 to silver C0C0C0, at 0 and 255: one span over entries 0 to 15.
  //   r: 0 to 192, step trunc(192 * 65536 / 15) = 838860
  //   g: 32 to 192, step trunc(160 * 65536 / 15) = 699050
  //   b: 128 to 192, step trunc(64 * 65536 / 15) = 279620
  // Entry 8, the midpoint, which ColorFromPalette returns for index 128:
  //   r = (8 * 838860) >> 16 = 6710880 >> 16 = 102
  //   g = (32 * 65536 + 8 * 699050) >> 16 = 7689552 >> 16 = 117
  //   b = (128 * 65536 + 8 * 279620) >> 16 = 10625568 >> 16 = 162
  // Entry 15: r = 12582900 >> 16 = 191, g = 12582902 >> 16 = 191,
  //   b = 12582908 >> 16 = 191, one under the stop on each channel.
  const fx::PaletteStop stops[2] = {{0, 0x00, 0x20, 0x80}, {255, 0xC0, 0xC0, 0xC0}};
  check(fx::set_custom_palette(0, stops, 2), "set_custom_palette(0, 2 stops)");
  const CRGBPalette16 &pal = *esphome::wled_fx::custom_palette(0);
  check_entry(pal, 0, 0x002080, "first end equals the first stop");
  check_entry(pal, 8, 0x6675A2, "midpoint is the hand-computed blend (102, 117, 162)");
  check_entry(pal, 15, 0xBFBFBF, "last end is the stop, less FastLED's one count (191, 191, 191)");

  // What an effect reads: the engine on ID 200 hands over the same 16 entries.
  const CRGBPalette16 seen = rendered_palette(200);
  check_entry(seen, 8, 0x6675A2, "an engine on ID 200 draws with it");
  check(esphome::wled_fx::ColorFromPalette(seen, 128) == 0x6675A2u,
        "ColorFromPalette at 128 is entry 8, " + hex(esphome::wled_fx::ColorFromPalette(seen, 128)));

  // Black to white divides by 15 exactly: step 255 * 65536 / 15 = 1114112, 17 a
  // step, so entry 8 is 136 and entry 15 is exactly 255.
  const fx::PaletteStop bw[2] = {{0, 0, 0, 0}, {255, 255, 255, 255}};
  fx::set_custom_palette(0, bw, 2);
  check_entry(*esphome::wled_fx::custom_palette(0), 15, 0xFFFFFF, "black to white ends exactly on white");
  check_entry(*esphome::wled_fx::custom_palette(0), 8, 0x888888, "and its entry 8 is 8 x 17 = 136");
}

void test_three_colors() {
  printf("three colours, evenly spread\n");
  // set_custom_palette_colors puts colour i of 3 at i * 255 / 2: 0, 127, 255.
  // Span 1, 0 to 127: entries 0 / 16 = 0 to 127 / 16 = 7, navy to silver over 7
  //   steps. r step trunc(192 * 65536 / 7) = 1797558, entry 7 r = 12582906 >> 16 = 191;
  //   g step 1497965, entry 7 g = (2097152 + 10485755) >> 16 = 191;
  //   b step 599186, entry 7 b = (8388608 + 4194302) >> 16 = 191.
  // Span 2, 127 to 255: would start on entry 7 again, which span 1 used, so
  //   FastLED starts it on 8: silver exactly at 8, then to white over 7 steps,
  //   63 * 65536 / 7 = 589824 exactly, 9 a step, so entry 15 is 255.
  const uint32_t colors[3] = {0x002080, 0xC0C0C0, 0xFFFFFF};
  check(fx::set_custom_palette_colors(1, colors, 3), "set_custom_palette_colors(1, navy, silver, white)");
  const CRGBPalette16 &pal = *esphome::wled_fx::custom_palette(1);
  check_entry(pal, 0, 0x002080, "starts on navy");
  check_entry(pal, 7, 0xBFBFBF, "entry 7 is one under silver");
  check_entry(pal, 8, 0xC0C0C0, "the middle colour lands whole on entry 8");
  check_entry(pal, 12, 0xE4E4E4, "entry 12 is 192 + 4 x 9 = 228");
  check_entry(pal, 15, 0xFFFFFF, "ends on white");
  check(fx::custom_palette_id(1) == 199, "slot 1 is WLED's custom palette ID 199");
  check(std::string(fx::palette_name(199)) == "Team 2", "and is called 'Team 2'");
}

void test_short_last_stop() {
  printf("a last stop below 255 runs on to white, as on WLED\n");
  // Red at 0, blue at 128, then WLED's padding reads as white at 255.
  // Span 1: entries 0 to 128 / 16 = 8, red to blue, 255 * 65536 / 8 = 2088960
  //   exactly, so entry 8 is pure blue. Span 2: entries 9 to 15, blue to white,
  //   255 * 65536 / 6 = 2785280 exactly, so entry 15 is white.
  const fx::PaletteStop stops[2] = {{0, 255, 0, 0}, {128, 0, 0, 255}};
  check(fx::set_custom_palette(2, stops, 2), "set_custom_palette(2, red at 0, blue at 128)");
  check_entry(*esphome::wled_fx::custom_palette(2), 8, 0x0000FF, "entry 8 is the blue stop");
  check_entry(*esphome::wled_fx::custom_palette(2), 15, 0xFFFFFF, "entry 15 is WLED's white");
  fx::clear_custom_palette(2);
}

void test_refusals() {
  printf("refusals leave everything as it was\n");
  const uint8_t generation = esphome::wled_fx::custom_palette_generation();
  const uint32_t one[1] = {0xFF0000};
  uint32_t nineteen[19] = {};
  check(!fx::set_custom_palette_colors(3, one, 1), "one colour is refused");
  check(!fx::set_custom_palette_colors(3, nineteen, 19), "19 colours are refused");
  const uint32_t two[2] = {0xFF0000, 0x0000FF};
  check(!fx::set_custom_palette_colors(4, two, 2), "index 4 is refused");
  check(fx::set_custom_palette_colors(3, nineteen, 18), "18 colours, WLED's most, are taken");
  check(esphome::wled_fx::custom_palette_generation() == static_cast<uint8_t>(generation + 1),
        "only the one that was taken changed anything");
  fx::clear_custom_palette(3);
}

void test_names_and_controller() {
  printf("names, the controller and clearing\n");
  fx::Controller c;
  c.set_layout_2d(true);
  c.engine().init(16, 16);
  int notified = 0;
  c.add_on_state_change_callback([&notified]() { notified++; });
  check(fx::palette_index("Team") == 200 && fx::palette_index("team") == 200,
        "'Team' resolves to 200 once set, without regard to case");
  check(fx::palette_index("Team 3") == -1, "'Team 3', never set, does not");
  check(fx::set_palette(&c, "Team"), "set_palette('Team')");
  check(notified == 1, "and republishes once");
  check(fx::control(&c, fx::Control::PALETTE) == 200, "the palette control reads 200");
  check(fx::current_palette_name(&c) == "Team", "current_palette_name is 'Team'");
  // Rebuilding a slot that is in use: the next frame has the new colours.
  const uint32_t red_gold[2] = {0xC8102E, 0xFFB81C};
  fx::set_custom_palette_colors(0, red_gold, 2);
  c.engine().render(2000);
  check(rgb(c.engine().segment().palette_ref().entries[0]) == 0xC8102E,
        "setting the slot again shows on the next frame");
  fx::clear_custom_palette(0);
  check(fx::palette_index("Team") == -1, "cleared, 'Team' no longer resolves");
  check(fx::current_palette_name(&c).empty(), "and the controller on it names no palette");
  check(!fx::set_palette(&c, "Team"), "set_palette('Team') is refused again");
  fx::clear_custom_palette(1);
}

}  // namespace

int main() {
  test_default_build();
  test_two_stops();
  test_three_colors();
  test_short_last_stop();
  test_refusals();
  test_names_and_controller();
  printf("%d failure(s)\n", failures);
  return failures;
}
