#pragma once

#include <vector>

#include "esphome/core/automation.h"
#include "esphome/core/log.h"
#include "wled_fx.h"

namespace esphome {
namespace wled_fx {

/* A literal name in YAML is checked at config time. A templated one cannot be,
 * so when the lambda produces something the build does not carry, say so rather
 * than do nothing. This is an automation, not the render loop, so a log line
 * here is not in any hot path. */
static const char *const ACTION_TAG = "wled_fx.action";

template<typename... Ts> class SetEffectAction : public Action<Ts...>, public Parented<WledFxController> {
 public:
  TEMPLATABLE_VALUE(std::string, effect)
  void play(const Ts &...x) override {
    const std::string name = this->effect_.value(x...);
    if (!this->parent_->set_effect_by_name(name))
      ESP_LOGW(ACTION_TAG, "'%s' is not an effect this build carries", name.c_str());
  }
};

template<typename... Ts> class NextEffectAction : public Action<Ts...>, public Parented<WledFxController> {
 public:
  void play(const Ts &...x) override { this->parent_->next_effect(); }
};

template<typename... Ts> class SetPaletteAction : public Action<Ts...>, public Parented<WledFxController> {
 public:
  TEMPLATABLE_VALUE(std::string, palette)
  void play(const Ts &...x) override {
    const std::string name = this->palette_.value(x...);
    if (!this->parent_->set_palette_by_name(name))
      ESP_LOGW(ACTION_TAG, "'%s' is not a palette this build carries", name.c_str());
  }
};

template<typename... Ts> class SetTextAction : public Action<Ts...>, public Parented<WledFxController> {
 public:
  TEMPLATABLE_VALUE(std::string, text)
  void play(const Ts &...x) override { this->parent_->set_text_value(this->text_.value(x...)); }
};

// One action covers every 0 to 255 slider; which one is picked at codegen time.
enum class ControlSlider : uint8_t {
  CONTROL_SLIDER_SPEED,
  CONTROL_SLIDER_INTENSITY,
  CONTROL_SLIDER_CUSTOM1,
  CONTROL_SLIDER_CUSTOM2,
  CONTROL_SLIDER_CUSTOM3,
};

template<typename... Ts> class SetSliderAction : public Action<Ts...>, public Parented<WledFxController> {
 public:
  explicit SetSliderAction(ControlSlider slider) : slider_(slider) {}
  TEMPLATABLE_VALUE(int, value)
  void play(const Ts &...x) override {
    const uint8_t v = static_cast<uint8_t>(this->value_.value(x...));
    switch (this->slider_) {
      case ControlSlider::CONTROL_SLIDER_SPEED:
        this->parent_->engine().set_speed(v);
        break;
      case ControlSlider::CONTROL_SLIDER_INTENSITY:
        this->parent_->engine().set_intensity(v);
        break;
      case ControlSlider::CONTROL_SLIDER_CUSTOM1:
        this->parent_->engine().set_custom1(v);
        break;
      case ControlSlider::CONTROL_SLIDER_CUSTOM2:
        this->parent_->engine().set_custom2(v);
        break;
      case ControlSlider::CONTROL_SLIDER_CUSTOM3:
        this->parent_->engine().set_custom3(v);
        break;
    }
    this->parent_->notify_state_change();
  }

 protected:
  ControlSlider slider_;
};

/* One of the three WLED colour slots. Which slot is picked at codegen time; the
 * three channels are templatable so a lambda or a Home Assistant value can
 * drive them. The light platform is the entity form of the same thing. */
template<typename... Ts> class SetColorAction : public Action<Ts...>, public Parented<WledFxController> {
 public:
  explicit SetColorAction(uint8_t slot) : slot_(slot) {}
  TEMPLATABLE_VALUE(int, red)
  TEMPLATABLE_VALUE(int, green)
  TEMPLATABLE_VALUE(int, blue)
  void play(const Ts &...x) override {
    const auto clamp = [](int v) { return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v)); };
    this->parent_->set_color_slot(this->slot_, RGBW32(clamp(this->red_.value(x...)), clamp(this->green_.value(x...)),
                                                      clamp(this->blue_.value(x...)), 0));
  }

 protected:
  uint8_t slot_;
};

/* Builds custom palette `index` (0 is "Team") from the colours, spread evenly,
 * and republishes so a palette select lists it. The colours are a list in the
 * YAML or a lambda returning one; a lambda's list is checked here, since
 * config validation never saw it. */
template<typename... Ts> class SetCustomPaletteAction : public Action<Ts...>, public Parented<WledFxController> {
 public:
  explicit SetCustomPaletteAction(uint8_t index) : index_(index) {}
  TEMPLATABLE_VALUE(std::vector<uint32_t>, colors)
  void play(const Ts &...x) override {
    const std::vector<uint32_t> colors = this->colors_.value(x...);
    if (!set_custom_palette_colors(this->index_, colors.data(), colors.size())) {
      ESP_LOGW(ACTION_TAG, "A custom palette takes 2 to %u colours, not %u", unsigned(CUSTOM_PALETTE_MAX_STOPS),
               unsigned(colors.size()));
      return;
    }
    this->parent_->notify_state_change();
  }

 protected:
  uint8_t index_;
};

enum class ControlCheck : uint8_t {
  CONTROL_CHECK_CHECK1,
  CONTROL_CHECK_CHECK2,
  CONTROL_CHECK_CHECK3,
};

template<typename... Ts> class SetCheckAction : public Action<Ts...>, public Parented<WledFxController> {
 public:
  explicit SetCheckAction(ControlCheck check) : check_(check) {}
  TEMPLATABLE_VALUE(bool, value)
  void play(const Ts &...x) override {
    const bool v = this->value_.value(x...);
    switch (this->check_) {
      case ControlCheck::CONTROL_CHECK_CHECK1:
        this->parent_->engine().set_check1(v);
        break;
      case ControlCheck::CONTROL_CHECK_CHECK2:
        this->parent_->engine().set_check2(v);
        break;
      case ControlCheck::CONTROL_CHECK_CHECK3:
        this->parent_->engine().set_check3(v);
        break;
    }
    this->parent_->notify_state_change();
  }

 protected:
  ControlCheck check_;
};

/* Renders one frame every `divisor` intervals until set back to 1. See
 * WledFxController::set_throttle(). The value is clamped to 1 to 255, so a
 * lambda that works one out cannot wrap it. */
template<typename... Ts> class SetThrottleAction : public Action<Ts...>, public Parented<WledFxController> {
 public:
  TEMPLATABLE_VALUE(int, divisor)
  void play(const Ts &...x) override {
    const int d = this->divisor_.value(x...);
    this->parent_->set_throttle(static_cast<uint8_t>(d < 1 ? 1 : (d > 255 ? 255 : d)));
  }
};

// The `on_done` of a `wled_fx.play_once` action.
class OneShotDoneTrigger : public Trigger<> {};

/* `wled_fx.play_once`: WledFxController::play_once() from YAML. A literal
 * effect or palette name is kept as the string literal codegen wrote and looked
 * up as it is, so a fixed action builds no std::string when it runs; a
 * lambda's goes through the templatable value. Each control is set on the
 * request only when the configuration gave it. */
template<typename... Ts> class PlayOnceAction : public Action<Ts...>, public Parented<WledFxController> {
 public:
  void set_effect_name(const char *name) { this->effect_name_ = name; }
  void set_palette_name(const char *name) { this->palette_name_ = name; }
  TEMPLATABLE_VALUE(std::string, effect)
  TEMPLATABLE_VALUE(std::string, palette)
  TEMPLATABLE_VALUE(uint32_t, duration)
  TEMPLATABLE_VALUE(uint32_t, fade_in)
  TEMPLATABLE_VALUE(uint32_t, fade_out)
  TEMPLATABLE_VALUE(bool, until_dark)
  TEMPLATABLE_VALUE(int, speed)
  TEMPLATABLE_VALUE(int, intensity)
  TEMPLATABLE_VALUE(int, custom1)
  TEMPLATABLE_VALUE(int, custom2)
  TEMPLATABLE_VALUE(int, custom3)
  TEMPLATABLE_VALUE(bool, check1)
  TEMPLATABLE_VALUE(bool, check2)
  TEMPLATABLE_VALUE(bool, check3)
  void set_done_trigger(OneShotDoneTrigger *trigger) { this->done_trigger_ = trigger; }

  void play(const Ts &...x) override {
    OneShotRequest shot;
    int index;
    if (this->effect_name_ != nullptr) {
      index = EffectRegistry::index_of(this->effect_name_);
    } else {
      const std::string name = this->effect_.value(x...);
      index = EffectRegistry::index_of(name.c_str());
      if (index < 0) {
        ESP_LOGW(ACTION_TAG, "'%s' is not an effect this build carries", name.c_str());
        return;
      }
    }
    shot.effect_index = index < 0 ? SIZE_MAX : static_cast<size_t>(index);
    shot.duration_ms = this->duration_.value(x...);
    if (this->fade_in_.has_value())
      shot.fade_in_ms = this->fade_in_.value(x...);
    if (this->fade_out_.has_value())
      shot.fade_out_ms = this->fade_out_.value(x...);
    if (this->until_dark_.has_value())
      shot.until_dark = this->until_dark_.value(x...);
    if (this->palette_name_ != nullptr) {
      this->set_palette_(shot, this->palette_name_);
    } else if (this->palette_.has_value()) {
      const std::string name = this->palette_.value(x...);
      this->set_palette_(shot, name.c_str());
    }
    const auto byte = [](int v) { return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v)); };
    if (this->speed_.has_value())
      shot.set_control(OVERRIDE_SPEED, byte(this->speed_.value(x...)));
    if (this->intensity_.has_value())
      shot.set_control(OVERRIDE_INTENSITY, byte(this->intensity_.value(x...)));
    if (this->custom1_.has_value())
      shot.set_control(OVERRIDE_CUSTOM1, byte(this->custom1_.value(x...)));
    if (this->custom2_.has_value())
      shot.set_control(OVERRIDE_CUSTOM2, byte(this->custom2_.value(x...)));
    if (this->custom3_.has_value())
      shot.set_control(OVERRIDE_CUSTOM3, byte(this->custom3_.value(x...)));
    if (this->check1_.has_value())
      shot.set_control(OVERRIDE_CHECK1, this->check1_.value(x...) ? 1 : 0);
    if (this->check2_.has_value())
      shot.set_control(OVERRIDE_CHECK2, this->check2_.value(x...) ? 1 : 0);
    if (this->check3_.has_value())
      shot.set_control(OVERRIDE_CHECK3, this->check3_.value(x...) ? 1 : 0);
    if (!this->parent_->play_once(shot, this->done_trigger_ != nullptr ? &PlayOnceAction::done_ : nullptr,
                                  this->done_trigger_)) {
      ESP_LOGW(ACTION_TAG, "play_once refused: the effect does not run on this output, or the output is not running");
    }
  }

 protected:
  static void set_palette_(OneShotRequest &shot, const char *name) {
    const int id = palette_id_by_name(name);
    if (id < 0) {
      ESP_LOGW(ACTION_TAG, "'%s' is not a palette this build carries", name);
      return;
    }
    shot.set_control(OVERRIDE_PALETTE, static_cast<uint8_t>(id));
  }
  static void done_(void *arg) { static_cast<OneShotDoneTrigger *>(arg)->trigger(); }

  const char *effect_name_{nullptr};
  const char *palette_name_{nullptr};
  OneShotDoneTrigger *done_trigger_{nullptr};
};

#ifdef USE_DISPLAY
/* The display front end's lifecycle: see WledFxDisplay::start() and stop(). A
 * light effect is started and stopped by its light, so these take a display
 * front end only. */
template<typename... Ts> class StartAction : public Action<Ts...>, public Parented<WledFxDisplay> {
 public:
  void play(const Ts &...x) override { this->parent_->start(); }
};

template<typename... Ts> class StopAction : public Action<Ts...>, public Parented<WledFxDisplay> {
 public:
  void play(const Ts &...x) override { this->parent_->stop(); }
};

// After start(), so this is where an `lvgl.pause` goes.
class StartTrigger : public Trigger<> {
 public:
  explicit StartTrigger(WledFxDisplay *parent) {
    parent->add_on_running_callback([this](bool running) {
      if (running)
        this->trigger();
    });
  }
};

// After stop(), so this is where an `lvgl.resume` goes.
class StopTrigger : public Trigger<> {
 public:
  explicit StopTrigger(WledFxDisplay *parent) {
    parent->add_on_running_callback([this](bool running) {
      if (!running)
        this->trigger();
    });
  }
};
#endif  // USE_DISPLAY

}  // namespace wled_fx
}  // namespace esphome
