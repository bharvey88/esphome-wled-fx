#pragma once

#include "esphome/core/defines.h"

#ifdef USE_LIGHT

#include "esphome/components/light/addressable_light.h"
#include "esphome/components/light/addressable_light_effect.h"
#include "wled_fx.h"

namespace esphome {
namespace wled_fx {

/* Addressable light front end. The canvas is width x height; for a plain strip
 * that is size() x 1. A matrix wired as one strip is described with width, height
 * and serpentine, matching the vocabulary the addressable_light display platform
 * already uses, and with transform (swap_xy, mirror_x, mirror_y), the words
 * ESPHome's displays use, for a strip that does not start at the top left or
 * runs along the columns. See matrix_index() in wf_output.h. */
class WledFxLightEffect : public light::AddressableLightEffect, public WledFxController {
 public:
  explicit WledFxLightEffect(const char *name) : light::AddressableLightEffect(name) {}

  void set_dimensions(int width, int height) {
    this->width_ = width;
    this->height_ = height;
  }
  void set_serpentine(bool serpentine) { this->serpentine_ = serpentine; }
  void set_transform(bool swap_xy, bool mirror_x, bool mirror_y) {
    this->swap_xy_ = swap_xy;
    this->mirror_x_ = mirror_x;
    this->mirror_y_ = mirror_y;
  }
  void set_use_light_color(bool use) { this->use_light_color_ = use; }

  void start() override;
  void stop() override;
  void apply(light::AddressableLight &it, const Color &current_color) override;

 protected:
  // Only while the light is running this effect.
  bool one_shot_ready_() const override { return this->ready_; }

  int width_{0};
  int height_{0};
  bool serpentine_{false};
  bool swap_xy_{false};
  bool mirror_x_{false};
  bool mirror_y_{false};
  bool use_light_color_{true};
  bool ready_{false};
};

}  // namespace wled_fx
}  // namespace esphome

#endif  // USE_LIGHT
