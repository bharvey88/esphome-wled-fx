#pragma once

#include "esphome/components/select/select.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "../wled_fx.h"

namespace esphome {
namespace wled_fx {

enum class WledFxSelectType : uint8_t {
  WLED_FX_SELECT_TYPE_EFFECT,
  WLED_FX_SELECT_TYPE_PALETTE,
};

/* Which slice of the offered effects an `effect` select lists.
 *
 * ALL is the whole of what this output offers, which is the only thing that
 * existed before and is still the default.
 *
 * The other two exist for the case `include_1d_effects: true` creates. On a
 * matrix that has opted in, the offered list is every effect in the build, and
 * 159 of the 223 are 1D-only: they reach the panel through WLED's 1D to 2D
 * mapping and most of them are a short line crawling along a 4096 pixel strip
 * wrapped across the panel. That is faithful and it is not what somebody
 * scrolling a dropdown is looking for. PANEL is the 64 an untouched 2D output
 * would offer; STRIP is what a 1D output would offer. Both read
 * effect_available() rather than a list, so they are the same rule the
 * component enforces and the same one the hardware-test tour groups use.
 *
 * A configuration can therefore give a panel two dropdowns, one of the effects
 * that suit it and one clearly labelled as the mapped strip effects, instead of
 * one list of 223 in which the two kinds are indistinguishable. */
enum class WledFxSelectScope : uint8_t {
  WLED_FX_SELECT_SCOPE_ALL,
  WLED_FX_SELECT_SCOPE_PANEL,
  WLED_FX_SELECT_SCOPE_STRIP,
};

/* Populates its option list at setup from whatever was compiled in, so the
 * dropdown in Home Assistant always matches the firmware. A palette select
 * also lists the custom palettes that are set, and reads them again when one
 * is set or cleared later. */
class WledFxSelect : public select::Select, public Component, public Parented<WledFxController> {
 public:
  explicit WledFxSelect(WledFxSelectType type) : type_(type) {}

  void set_scope(WledFxSelectScope scope) { this->scope_ = scope; }

  void setup() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

  /* Keeps the choice across a reboot instead of taking the configured effect, or
   * the effect's own default palette, again. See the same option on WledFxNumber
   * for why it is off unless a configuration asks for it. The stored value is a
   * hash of the option's name, not its position: an update that adds an effect
   * moves the ones after it, and a name that is gone falls back to whatever the
   * engine has. */
  void set_restore_value(bool restore) { this->restore_ = restore; }

 protected:
  void control(const std::string &value) override;
  // Publishes whatever the engine currently has, if it is not already published.
  void publish_current_();
  // True when this select lists the effect at `index`.
  bool in_scope_(size_t index) const;
  // The 72 palettes, then each custom palette that is set, in slot order.
  void set_palette_options_();

  WledFxSelectType type_;
  WledFxSelectScope scope_{WledFxSelectScope::WLED_FX_SELECT_SCOPE_ALL};
  char *name_arena_{nullptr};  // holds the effect names, and the option list from ESPHome 2026.11.0 on
  bool restore_{false};
  bool palette_options_copied_{false};  // the palette list was copied once, see set_palette_options_()
  // custom_palette_generation() when the palette options were last built.
  uint8_t palette_generation_{0};
  ESPPreferenceObject pref_;
};

}  // namespace wled_fx
}  // namespace esphome
