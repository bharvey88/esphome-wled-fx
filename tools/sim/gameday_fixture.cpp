// See gameday_fixture.h. Each body is the firmware's lambda with its calls
// moved onto api.h names and nothing else changed.

#include "gameday_fixture.h"

#include <cmath>

namespace fx = esphome::wled_fx::api;

namespace gameday_fixture {

std::string effect(Controller &c, const std::string &name) {
  const int i = fx::effect_index(name.c_str());
  if (i < 0 || !fx::effect_offered(c, (size_t) i))
    return "";
  char buf[64];
  fx::effect_display_name((size_t) i, buf, sizeof(buf));
  return buf;
}

int palette_id(const std::string &name) { return fx::palette_index(name.c_str()); }

std::string palette_name(uint8_t p) { return p < fx::palette_count() ? fx::palette_name(p) : ""; }

void slots(Controller &c, const uint32_t rgb[3]) {
  for (unsigned i = 0; i < 3; i++)
    fx::set_color_slot(c, i, rgb[i]);
}

bool bg_slot(Controller &c) {
  const fx::Effect *e = fx::current_effect(c);
  return e != nullptr && fx::effect_uses_color(*e, 1);
}

void palette_unpin(Controller &c) {
  fx::unpin_control(c, fx::Control::PALETTE);
  // Selecting the effect again puts its own palette back.
  fx::set_effect_index(c, fx::current_effect_index(c));
}

std::string start(Controller &c, uint32_t now_ms) {
  fx::reset_frame_clock(c);
  fx::reset_profile(c, now_ms);
  return fx::current_effect_name(c);
}

float fps(Controller &c) {
  if (fx::profile(c).frames == 0)
    return NAN;
  return fx::profile(c).fps_x10() / 10.0f;
}

float render_us(Controller &c) {
  if (fx::profile(c).frames == 0)
    return NAN;
  return fx::profile(c).render_avg_us();
}

float output_us(Controller &c) {
  if (fx::profile(c).frames == 0)
    return NAN;
  return fx::profile(c).output_avg_us();
}

}  // namespace gameday_fixture
