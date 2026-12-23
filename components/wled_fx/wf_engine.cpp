// Built at -O2 when `optimize: speed` is set. Must come first; see wf_optimize.h.
#include "wf_optimize.h"

#include "wf_engine.h"

#include <new>

namespace esphome {
namespace wled_fx {

bool Engine::init(uint16_t width, uint16_t height) {
  this->end_transition();
  if (this->random_palette_ == nullptr) {
    void *block = platform_alloc(sizeof(RandomPalette));
    if (block == nullptr)
      return false;
    this->random_palette_.reset(new (block) RandomPalette());
  }
  /* Made here rather than by the first play_once(), so nothing is allocated
   * after the first frame (docs/MEMORY.md). */
  if (this->one_shot_state_ == nullptr) {
    void *block = platform_alloc(sizeof(OneShotState));
    if (block == nullptr)
      return false;
    this->one_shot_state_.reset(new (block) OneShotState());
  }
  if (!this->canvas_->allocate(width, height))
    return false;
  if (!this->seg_->set_canvas(this->canvas_))
    return false;
  /* The second canvas a crossfade draws the outgoing effect into: allocated
   * here once and kept, never per crossfade. PSRAM first, since it is read
   * once a frame by the blend, not drawn into pixel by pixel more than the
   * first one is. */
  if (this->transition_ms_ > 0) {
    if (this->second_ == nullptr) {
      /* Internal RAM, from the ordinary heap: half the time it holds the
       * running effect's segment, which every effect reads per pixel. */
      this->second_.reset(new (std::nothrow) Pair());
      if (this->second_ == nullptr)
        return false;
      this->from_canvas_ = &this->second_->canvas;
      this->from_seg_ = &this->second_->seg;
    }
    if (!this->from_canvas_->allocate(width, height, false) || !this->from_seg_->set_canvas(this->from_canvas_))
      return false;
  } else if (this->from_canvas_ != nullptr) {
    this->from_canvas_->release();
  }
  if (this->effect_ == nullptr && EffectRegistry::count() > 0)
    this->set_effect_index(0);
  return true;
}

void Engine::apply_effect_defaults_() {
  if (this->effect_ == nullptr)
    return;
  const EffectDefaults d = effect_defaults(*this->effect_);
  if (!(this->overrides_ & OVERRIDE_SPEED))
    this->seg_->speed = d.speed;
  if (!(this->overrides_ & OVERRIDE_INTENSITY))
    this->seg_->intensity = d.intensity;
  if (!(this->overrides_ & OVERRIDE_CUSTOM1))
    this->seg_->custom1 = d.custom1;
  if (!(this->overrides_ & OVERRIDE_CUSTOM2))
    this->seg_->custom2 = d.custom2;
  if (!(this->overrides_ & OVERRIDE_CUSTOM3))
    this->seg_->custom3 = d.custom3;
  if (!(this->overrides_ & OVERRIDE_CHECK1))
    this->seg_->check1 = d.check1;
  if (!(this->overrides_ & OVERRIDE_CHECK2))
    this->seg_->check2 = d.check2;
  if (!(this->overrides_ & OVERRIDE_CHECK3))
    this->seg_->check3 = d.check3;
  /* The palette is upstream's odd one out (wled00/FX_fcn.cpp:616-619). The
   * metadata is read for `pal=` on every effect change, but the segment's
   * palette is only written when the metadata names one: an effect that
   * declares no palette leaves the palette the user is on alone. 168 of the
   * 236 effects here declare none, so this is most of them.
   *
   * `default_palette` is set either way, and it is what a palette of 0,
   * "Default" in the select, renders as while this effect runs. */
  if (d.palette >= 0 && !(this->overrides_ & OVERRIDE_PALETTE))
    this->seg_->palette = static_cast<uint8_t>(d.palette);
  this->seg_->default_palette = d.default_palette;
  // Upstream resets the mapping mode when the metadata does not name one, and
  // leaves the sound simulation alone.
  this->seg_->map1d2d = d.map1d2d >= 0 ? static_cast<uint8_t>(d.map1d2d) : static_cast<uint8_t>(M12_PIXELS);
  if (d.sound_sim >= 0)
    this->seg_->sound_sim = static_cast<uint8_t>(d.sound_sim);
}

void Engine::reset_control(uint16_t flags) {
  this->overrides_ &= ~flags;
  if (this->effect_ == nullptr)
    return;
  const EffectDefaults d = effect_defaults(*this->effect_);
  if (flags & OVERRIDE_SPEED)
    this->seg_->speed = d.speed;
  if (flags & OVERRIDE_INTENSITY)
    this->seg_->intensity = d.intensity;
  if (flags & OVERRIDE_CUSTOM1)
    this->seg_->custom1 = d.custom1;
  if (flags & OVERRIDE_CUSTOM2)
    this->seg_->custom2 = d.custom2;
  if (flags & OVERRIDE_CUSTOM3)
    this->seg_->custom3 = d.custom3;
  if (flags & OVERRIDE_CHECK1)
    this->seg_->check1 = d.check1;
  if (flags & OVERRIDE_CHECK2)
    this->seg_->check2 = d.check2;
  if (flags & OVERRIDE_CHECK3)
    this->seg_->check3 = d.check3;
  /* Unlike an effect change, which leaves the palette alone when the metadata
   * names none (see apply_effect_defaults_()), this puts Default back: the
   * caller asked for the effect's own palette, and Default is what renders as
   * it. */
  if (flags & OVERRIDE_PALETTE)
    this->seg_->palette = d.palette >= 0 ? static_cast<uint8_t>(d.palette) : 0;
}

bool Engine::set_effect(const char *name) {
  const int index = EffectRegistry::index_of(name);
  if (index < 0)
    return false;
  return this->set_effect_index(static_cast<size_t>(index));
}

bool Engine::set_effect_index(size_t index) {
  if (EffectRegistry::at(index) == nullptr)
    return false;
  if (this->one_shot_active_) {
    /* Somebody chose an effect while a one-shot played: theirs wins. The saved
     * controls and pins come back first, so the chosen effect starts the way
     * it would have if the one-shot had never run. */
    this->restore_saved_();
    this->one_shot_active_ = false;
    this->one_shot_ended_ = true;
    this->one_shot_level_ = 255;
  }
  this->begin_transition_();
  this->select_effect_(index);
  return true;
}

void Engine::begin_transition_() {
  /* Nothing to fade from before the first frame, and nothing to fade with
   * when init() allocated no second canvas or the time is now 0. */
  if (this->transition_ms_ == 0 || !this->can_transition() || this->effect_ == nullptr || this->seg_->call == 0) {
    this->end_transition();
    return;
  }
  // The running effect becomes the outgoing one, as it is, mid animation.
  Canvas *const canvas = this->from_canvas_;
  Segment *const seg = this->from_seg_;
  this->from_canvas_ = this->canvas_;
  this->from_seg_ = this->seg_;
  this->from_effect_ = this->effect_;
  this->canvas_ = canvas;
  this->seg_ = seg;
  /* The incoming one starts with the user's settings, which select_effect_()
   * then treats exactly as an effect change on one segment would: pinned
   * controls stay, the rest come from the new effect's metadata. */
  const Segment &from = *this->from_seg_;
  seg->speed = from.speed;
  seg->intensity = from.intensity;
  seg->custom1 = from.custom1;
  seg->custom2 = from.custom2;
  seg->custom3 = from.custom3;
  seg->check1 = from.check1;
  seg->check2 = from.check2;
  seg->check3 = from.check3;
  seg->palette = from.palette;
  seg->default_palette = from.default_palette;
  for (int i = 0; i < 3; i++)
    seg->colors[i] = from.colors[i];
  seg->map1d2d = from.map1d2d;
  seg->sound_sim = from.sound_sim;
  seg->palette_blend = from.palette_blend;
  seg->text = from.text;
  this->transition_started_ = false;
  this->transition_mix_ = 0;
}

void Engine::update_transition_(uint32_t now) {
  if (this->from_effect_ == nullptr)
    return;
  // The clock starts on the first frame drawn with both, as a one-shot's does.
  if (!this->transition_started_) {
    this->transition_started_ = true;
    this->transition_start_ = now;
  }
  const uint32_t elapsed = now - this->transition_start_;
  if (this->transition_ms_ == 0 || elapsed >= this->transition_ms_) {
    this->end_transition();
    this->transition_mix_ = 256;
    return;
  }
  this->transition_mix_ = static_cast<uint16_t>(256ull * elapsed / this->transition_ms_);
}

void Engine::select_effect_(size_t index) {
  this->effect_ = EffectRegistry::at(index);
  this->effect_index_ = index;
  this->seg_->reset();
  this->apply_effect_defaults_();
}

void OneShotRequest::set_control(uint16_t flag, uint8_t value) {
  switch (flag) {
    case OVERRIDE_SPEED:
      this->speed = value;
      break;
    case OVERRIDE_INTENSITY:
      this->intensity = value;
      break;
    case OVERRIDE_CUSTOM1:
      this->custom1 = value;
      break;
    case OVERRIDE_CUSTOM2:
      this->custom2 = value;
      break;
    case OVERRIDE_CUSTOM3:
      this->custom3 = value > 31 ? 31 : value;
      break;
    case OVERRIDE_CHECK1:
      this->check1 = value != 0;
      break;
    case OVERRIDE_CHECK2:
      this->check2 = value != 0;
      break;
    case OVERRIDE_CHECK3:
      this->check3 = value != 0;
      break;
    case OVERRIDE_PALETTE:
      this->palette = value;
      break;
    default:
      return;  // not one control, so nothing is marked given
  }
  this->controls |= flag;
}

bool Engine::play_once(const OneShotRequest &request) {
  if (EffectRegistry::at(request.effect_index) == nullptr)
    return false;
  if (this->one_shot_state_ == nullptr)
    return false;  // init() has not run
  // A one-shot cuts in, with fades of its own: what was fading in is what it saves.
  this->end_transition();
  if (!this->one_shot_active_) {
    SavedState &s = this->one_shot_state_->saved;
    s.effect_index = this->effect_index_;
    s.overrides = this->overrides_;
    s.speed = this->seg_->speed;
    s.intensity = this->seg_->intensity;
    s.custom1 = this->seg_->custom1;
    s.custom2 = this->seg_->custom2;
    s.custom3 = this->seg_->custom3;
    s.check1 = this->seg_->check1;
    s.check2 = this->seg_->check2;
    s.check3 = this->seg_->check3;
    s.palette = this->seg_->palette;
    s.sound_sim = this->seg_->sound_sim;
  }
  this->one_shot_state_->request = request;
  this->one_shot_active_ = true;
  this->one_shot_started_ = false;
  this->one_shot_lit_ = false;
  this->one_shot_dark_frames_ = 0;
  // Black until the first frame works the level out, if it fades in.
  this->one_shot_level_ = request.fade_in_ms > 0 ? 0 : 255;

  // The one-shot's own defaults, not the pins of the effect it interrupts.
  this->overrides_ = 0;
  this->select_effect_(request.effect_index);
  const uint16_t given = request.controls;
  if (given & OVERRIDE_SPEED)
    this->seg_->speed = request.speed;
  if (given & OVERRIDE_INTENSITY)
    this->seg_->intensity = request.intensity;
  if (given & OVERRIDE_CUSTOM1)
    this->seg_->custom1 = request.custom1;
  if (given & OVERRIDE_CUSTOM2)
    this->seg_->custom2 = request.custom2;
  if (given & OVERRIDE_CUSTOM3)
    this->seg_->custom3 = request.custom3 > 31 ? 31 : request.custom3;
  if (given & OVERRIDE_CHECK1)
    this->seg_->check1 = request.check1;
  if (given & OVERRIDE_CHECK2)
    this->seg_->check2 = request.check2;
  if (given & OVERRIDE_CHECK3)
    this->seg_->check3 = request.check3;
  if (given & OVERRIDE_PALETTE)
    this->seg_->palette = request.palette;
  return true;
}

void Engine::restore_saved_() {
  const SavedState &s = this->one_shot_state_->saved;
  this->overrides_ = s.overrides;
  this->select_effect_(s.effect_index);
  /* Every value, pinned or not: an unpinned control the user had moved, or
   * one the old effect's defaults filled, is what it was either way. */
  this->seg_->speed = s.speed;
  this->seg_->intensity = s.intensity;
  this->seg_->custom1 = s.custom1;
  this->seg_->custom2 = s.custom2;
  this->seg_->custom3 = s.custom3;
  this->seg_->check1 = s.check1;
  this->seg_->check2 = s.check2;
  this->seg_->check3 = s.check3;
  this->seg_->palette = s.palette;
  this->seg_->sound_sim = s.sound_sim;
}

void Engine::end_one_shot() {
  if (!this->one_shot_active_)
    return;
  this->restore_saved_();
  this->one_shot_active_ = false;
  this->one_shot_ended_ = true;
  this->one_shot_level_ = 255;
}

void Engine::update_one_shot(uint32_t now) {
  if (!this->one_shot_active_)
    return;
  if (!this->one_shot_started_) {
    this->one_shot_started_ = true;
    this->one_shot_start_ = now;
  }
  const OneShotRequest &r = this->one_shot_state_->request;
  const uint32_t elapsed = now - this->one_shot_start_;
  if (elapsed >= r.duration_ms || (r.until_dark && this->one_shot_dark_frames_ >= ONE_SHOT_DARK_FRAMES)) {
    this->end_one_shot();
    return;
  }
  uint32_t level = 255;
  if (r.fade_in_ms > 0 && elapsed < r.fade_in_ms)
    level = static_cast<uint32_t>(255ull * elapsed / r.fade_in_ms);
  const uint32_t remaining = r.duration_ms - elapsed;
  if (r.fade_out_ms > 0 && remaining < r.fade_out_ms) {
    const uint32_t out = static_cast<uint32_t>(255ull * remaining / r.fade_out_ms);
    if (out < level)
      level = out;
  }
  this->one_shot_level_ = static_cast<uint8_t>(level);
}

void Engine::note_one_shot_frame_() {
  /* Stops at the first lit pixel, so a lit frame costs a few reads; only a
   * dark one is a whole pass over the canvas. */
  const uint32_t *px = this->canvas_->pixels();
  const size_t n = this->canvas_->size();
  bool lit = false;
  for (size_t i = 0; i < n; i++) {
    const uint32_t c = px[i];
    if (((c >> 16) & 0xFF) > ONE_SHOT_DARK_LEVEL || ((c >> 8) & 0xFF) > ONE_SHOT_DARK_LEVEL ||
        (c & 0xFF) > ONE_SHOT_DARK_LEVEL || (c >> 24) > ONE_SHOT_DARK_LEVEL) {
      lit = true;
      break;
    }
  }
  if (lit) {
    this->one_shot_lit_ = true;
    this->one_shot_dark_frames_ = 0;
  } else if (this->one_shot_lit_ && this->one_shot_dark_frames_ < 255) {
    this->one_shot_dark_frames_++;
  }
}

void Engine::set_speed(uint8_t v) {
  this->seg_->speed = v;
  this->note_override_(OVERRIDE_SPEED);
}
void Engine::set_intensity(uint8_t v) {
  this->seg_->intensity = v;
  this->note_override_(OVERRIDE_INTENSITY);
}
void Engine::set_custom1(uint8_t v) {
  this->seg_->custom1 = v;
  this->note_override_(OVERRIDE_CUSTOM1);
}
void Engine::set_custom2(uint8_t v) {
  this->seg_->custom2 = v;
  this->note_override_(OVERRIDE_CUSTOM2);
}
void Engine::set_custom3(uint8_t v) {
  this->seg_->custom3 = v > 31 ? 31 : v;
  this->note_override_(OVERRIDE_CUSTOM3);
}
void Engine::set_check1(bool v) {
  this->seg_->check1 = v;
  this->note_override_(OVERRIDE_CHECK1);
}
void Engine::set_check2(bool v) {
  this->seg_->check2 = v;
  this->note_override_(OVERRIDE_CHECK2);
}
void Engine::set_check3(bool v) {
  this->seg_->check3 = v;
  this->note_override_(OVERRIDE_CHECK3);
}
void Engine::set_palette(uint8_t v) {
  this->seg_->palette = v;
  this->note_override_(OVERRIDE_PALETTE);
}

bool Engine::set_palette_by_name(const char *name) {
  const int id = palette_id_by_name(name);
  if (id < 0)
    return false;
  this->set_palette(static_cast<uint8_t>(id));
  return true;
}

void Engine::render(uint32_t now) {
  if (this->effect_ == nullptr || !this->canvas_->is_allocated() || this->random_palette_ == nullptr)
    return;
  this->update_one_shot(now);
  this->random_palette_->step(now, this->frame_time_);
  this->update_transition_(now);
  if (this->from_effect_ != nullptr) {
    // The outgoing effect first, at the same instant, into its own canvas.
    Segment &from = *this->from_seg_;
    from.now = now;
    from.now_us = now * 1000u;
    from.begin_draw(this->random_palette_->current());
    this->from_effect_->fn(from);
    from.call++;
  }
  this->seg_->now = now;
  this->seg_->now_us = now * 1000u;
  this->seg_->begin_draw(this->random_palette_->current());
  this->effect_->fn(*this->seg_);
  this->seg_->call++;
  if (this->one_shot_active_ && this->one_shot_state_->request.until_dark)
    this->note_one_shot_frame_();
}

}  // namespace wled_fx
}  // namespace esphome
