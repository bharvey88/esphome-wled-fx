// The render library behind wled_fx_render.h: the simulator's preview loop
// (tools/sim/main.cpp, --anim) as a call that fills a buffer.

#include "wled_fx_render.h"

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../../../components/wled_fx/wf_color.h"
#include "../../../components/wled_fx/wf_engine.h"
#include "../../../components/wled_fx/wf_output.h"
#include "../../../components/wled_fx/wf_palettes.h"
#include "../../../components/wled_fx/wf_platform.h"
#include "../../../components/wled_fx/wf_registry.h"
#include "../preview_pacing.h"

using namespace esphome::wled_fx;

namespace {

constexpr uint32_t DEFAULT_SEED = 0xC0FFEEu;
constexpr uint32_t DEFAULT_START_MS = 1000;

const std::vector<std::string> &effect_names() {
  static const std::vector<std::string> names = [] {
    std::vector<std::string> out;
    for (size_t gi = 0; gi < EffectRegistry::group_count(); gi++) {
      const EffectGroup &group = EffectRegistry::group(gi);
      for (size_t i = 0; i < group.count; i++) {
        char name[64];
        effect_name(group.entries[i], name, sizeof(name));
        out.emplace_back(name);
      }
    }
    return out;
  }();
  return names;
}

bool in_range(int v, int hi) { return v >= -1 && v <= hi; }

bool spec_valid(const wled_fx_render_spec *s) {
  if (s == nullptr || s->effect == nullptr || s->width == 0 || s->height == 0)
    return false;
  if (s->frames < 0 || s->warmup < 0 || s->step_ms == 0)
    return false;
  if (s->format != WLED_FX_RENDER_RGB888 && s->format != WLED_FX_RENDER_RGB565)
    return false;
  if (!(s->gamma >= 0.1f && s->gamma <= 10.0f))
    return false;
  if (!in_range(s->speed, 255) || !in_range(s->intensity, 255) || !in_range(s->custom1, 255) ||
      !in_range(s->custom2, 255) || !in_range(s->custom3, 31) || !in_range(s->check1, 1) ||
      !in_range(s->check2, 1) || !in_range(s->check3, 1) || !in_range(s->map1d2d, 255))
    return false;
  if (s->team_count == 0 && !(s->palette >= -1 && s->palette < static_cast<int>(palette_count())))
    return false;
  if (s->team_count != 0 &&
      (s->team_colors == nullptr || s->team_count < 2 || s->team_count > CUSTOM_PALETTE_MAX_STOPS))
    return false;
  return true;
}

}  // namespace

extern "C" {

void wled_fx_render_default_spec(wled_fx_render_spec *spec, const char *effect, uint16_t width, uint16_t height) {
  if (spec == nullptr)
    return;
  std::memset(spec, 0, sizeof(*spec));
  spec->effect = effect;
  spec->width = width;
  spec->height = height;
  spec->speed = spec->intensity = -1;
  spec->custom1 = spec->custom2 = spec->custom3 = -1;
  spec->check1 = spec->check2 = spec->check3 = -1;
  spec->palette = -1;
  spec->map1d2d = -1;
  spec->text = "WLED FX";  // the simulator's default, which the gallery renders with
  spec->seed = DEFAULT_SEED;
  spec->start_ms = DEFAULT_START_MS;
  spec->step_ms = wfsim::DEFAULT_STEP_MS;
  spec->warmup = 0;
  spec->frames = 1;
  spec->format = WLED_FX_RENDER_RGB888;
  spec->gamma = 1.0f;
  spec->brightness = 255;
}

void wled_fx_render_preview_spec(wled_fx_render_spec *spec, const char *effect, uint16_t width, uint16_t height) {
  wled_fx_render_default_spec(spec, effect, width, height);
  if (spec == nullptr || effect == nullptr)
    return;
  const wfsim::PreviewTiming timing = wfsim::preview_timing(effect);
  spec->frames = timing.frames;
  spec->warmup = timing.warmup;
  spec->step_ms = timing.step_ms;
}

size_t wled_fx_render_frame_bytes(const wled_fx_render_spec *spec) {
  if (spec == nullptr)
    return 0;
  const size_t pixels = static_cast<size_t>(spec->width) * spec->height;
  return pixels * (spec->format == WLED_FX_RENDER_RGB565 ? 2 : 3);
}

size_t wled_fx_render_buffer_bytes(const wled_fx_render_spec *spec) {
  if (spec == nullptr || spec->frames < 0)
    return 0;
  return wled_fx_render_frame_bytes(spec) * static_cast<size_t>(spec->frames);
}

int wled_fx_render(const wled_fx_render_spec *spec, void *out, size_t out_size) {
  if (!spec_valid(spec))
    return WLED_FX_RENDER_BAD_SPEC;
  const size_t frame_bytes = wled_fx_render_frame_bytes(spec);
  if (out == nullptr ? spec->frames > 0 : out_size < wled_fx_render_buffer_bytes(spec))
    return WLED_FX_RENDER_BUFFER_TOO_SMALL;

  // In the simulator's order (main.cpp): seed, engine, effect, then the controls.
  platform_seed_random(spec->seed);
  std::unique_ptr<Engine> engine(new Engine());
  if (!engine->init(spec->width, spec->height))
    return WLED_FX_RENDER_NO_MEMORY;
  if (!engine->set_effect(spec->effect))
    return WLED_FX_RENDER_UNKNOWN_EFFECT;

  engine->set_text(spec->text);
  engine->set_frame_time(static_cast<uint16_t>(spec->step_ms > 0xFFFF ? 0xFFFF : spec->step_ms));

  /* The custom gradient is palette "Team" for the length of this call, and is
   * taken off again after it, so one render never leaks into the next. */
  struct TeamGuard {
    bool set{false};
    ~TeamGuard() {
      if (set)
        clear_custom_palette(0);
    }
  } team;
  if (spec->team_count != 0) {
    std::vector<uint32_t> colors(spec->team_colors, spec->team_colors + spec->team_count);
    for (uint32_t &c : colors)
      c &= 0xFFFFFFu;
    if (!set_custom_palette_colors(0, colors.data(), colors.size()))
      return WLED_FX_RENDER_BAD_SPEC;
    team.set = true;
    engine->set_palette(custom_palette_id(0));
  } else if (spec->palette >= 0) {
    engine->set_palette(static_cast<uint8_t>(spec->palette));
  }
  if (spec->speed >= 0)
    engine->set_speed(static_cast<uint8_t>(spec->speed));
  if (spec->intensity >= 0)
    engine->set_intensity(static_cast<uint8_t>(spec->intensity));
  for (int slot = 0; slot < 3; slot++) {
    if (spec->colors_set & (1u << slot))
      engine->segment().colors[slot] = spec->colors[slot] & 0xFFFFFFu;
  }
  // As in the simulator: a mapping only means anything to an effect that can run in 1D.
  if (spec->map1d2d >= 0) {
    for (size_t gi = 0; gi < EffectRegistry::group_count(); gi++) {
      const EffectGroup &group = EffectRegistry::group(gi);
      for (size_t i = 0; i < group.count; i++) {
        if (effect_name_equals(group.entries[i], spec->effect) &&
            (effect_defaults(group.entries[i]).flags & EFFECT_FLAG_1D) != 0)
          engine->segment().map1d2d = static_cast<uint8_t>(spec->map1d2d);
      }
    }
  }
  // Controls::apply() in main.cpp: the checks, then the customs.
  if (spec->check1 >= 0)
    engine->set_check1(spec->check1 != 0);
  if (spec->check2 >= 0)
    engine->set_check2(spec->check2 != 0);
  if (spec->check3 >= 0)
    engine->set_check3(spec->check3 != 0);
  if (spec->custom1 >= 0)
    engine->set_custom1(static_cast<uint8_t>(spec->custom1));
  if (spec->custom2 >= 0)
    engine->set_custom2(static_cast<uint8_t>(spec->custom2));
  if (spec->custom3 >= 0)
    engine->set_custom3(static_cast<uint8_t>(spec->custom3));

  uint8_t gamma_lut[256];
  uint8_t lut[256];
  build_output_gamma_lut(spec->gamma, gamma_lut);
  build_output_lut(gamma_lut, spec->brightness, 255, lut);

  uint8_t *dest = static_cast<uint8_t *>(out);
  uint32_t now = spec->start_ms;
  for (int f = 0; f < spec->warmup + spec->frames; f++) {
    engine->render(now);
    now += spec->step_ms;
    if (f < spec->warmup)
      continue;
    const Canvas &canvas = engine->canvas();
    if (spec->format == WLED_FX_RENDER_RGB565) {
      canvas_to_rgb565(canvas.pixels(), spec->width, spec->height, reinterpret_cast<uint16_t *>(dest), spec->width,
                       lut);
    } else {
      for (size_t i = 0; i < canvas.size(); i++) {
        const uint32_t c = canvas.get(i);
        dest[i * 3] = lut[(c >> 16) & 0xFF];
        dest[i * 3 + 1] = lut[(c >> 8) & 0xFF];
        dest[i * 3 + 2] = lut[c & 0xFF];
      }
    }
    dest += frame_bytes;
  }
  return WLED_FX_RENDER_OK;
}

size_t wled_fx_render_effect_count(void) { return effect_names().size(); }

const char *wled_fx_render_effect_name(size_t index) {
  const auto &names = effect_names();
  return index < names.size() ? names[index].c_str() : nullptr;
}

size_t wled_fx_render_palette_count(void) { return palette_count(); }

const char *wled_fx_render_palette_name(size_t id) { return id < palette_count() ? PALETTE_NAMES[id] : nullptr; }

}  // extern "C"
