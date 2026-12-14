// Built at -O2 when `optimize: speed` is set. Must come first; see wf_optimize.h.
#include "wf_optimize.h"

#include "wled_fx_light.h"
#include "wf_output.h"

#ifdef USE_LIGHT

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace wled_fx {

static const char *const TAG = "wled_fx.light";

void WledFxLightEffect::start() {
  auto *out = static_cast<light::AddressableLight *>(this->state_->get_output());
  const int size = out->size();

  int width = this->width_;
  int height = this->height_;
  if (width <= 0 && height <= 0) {
    width = size;
    height = 1;
  } else if (width <= 0) {
    width = height > 0 ? size / height : size;
  } else if (height <= 0) {
    height = width > 0 ? size / width : 1;
  }
  if (width * height > size) {
    ESP_LOGW(TAG, "width x height (%d) is larger than the light (%d pixels), clamping", width * height, size);
    height = size / (width > 0 ? width : 1);
  }
  if (width <= 0 || height <= 0) {
    ESP_LOGE(TAG, "Bad geometry %dx%d", width, height);
    return;
  }

  if (!this->engine_.canvas().is_allocated()) {
    if (!this->engine_.init(static_cast<uint16_t>(width), static_cast<uint16_t>(height))) {
      ESP_LOGE(TAG, "Canvas allocation failed for %dx%d", width, height);
      return;
    }
    this->engine_.set_text(this->text_.c_str());
  }
  this->width_ = width;
  this->height_ = height;
  this->ready_ = true;
  this->ensure_offered_effect();
  this->reset_frame_clock();
}

void WledFxLightEffect::stop() {
  light::AddressableLightEffect::stop();
  this->ready_ = false;
  // A one-shot ends with the effect showing it: the saved state comes back now.
  this->end_one_shot();
  /* Puts the effect back to frame zero, so turning the light on starts the
   * animation rather than resuming it mid stride, which is what WLED does on a
   * segment change. The canvas and the effect's scratch block are both kept:
   * see the note on Segment::allocate_data() for why nothing is handed back to
   * the heap after setup. */
  this->engine_.restart_effect();
}

void WledFxLightEffect::apply(light::AddressableLight &it, const Color &current_color) {
  if (!this->ready_)
    return;
  const uint32_t now = App.get_loop_component_start_time();
  if (!this->frame_due_(now))
    return;
  this->engine_.update_one_shot(now);
  this->service_one_shot_();

  if (this->use_light_color_) {
    this->engine_.set_primary_color(RGBW32(current_color.r, current_color.g, current_color.b, current_color.w));
  }

  const uint32_t render_start = micros();
  this->engine_.render(now);
  const uint32_t render_end = micros();

  const Canvas &canvas = this->engine_.canvas();
  // During a crossfade the outgoing effect's pixel is blended in first.
  const uint32_t *from = this->engine_.in_transition() ? this->engine_.transition_from().pixels() : nullptr;
  const uint16_t mix = this->engine_.transition_mix();
  const int32_t size = it.size();
  // The master brightness, and a one-shot's fade on top of it.
  const uint8_t brightness = this->frame_brightness_();
  for (int y = 0; y < this->height_; y++) {
    for (int x = 0; x < this->width_; x++) {
      const size_t at = static_cast<size_t>(x) + static_cast<size_t>(y) * this->width_;
      uint32_t c = canvas.get(at);
      if (from != nullptr)
        c = crossfade_pixel(from[at], c, mix);
      const int32_t index = matrix_index(x, y, this->width_, this->height_, this->serpentine_, this->swap_xy_,
                                         this->mirror_x_, this->mirror_y_);
      if (index >= size)
        continue;
      if (brightness != 255) {
        c = RGBW32(scale_output_((c >> 16) & 0xFF, brightness), scale_output_((c >> 8) & 0xFF, brightness),
                   scale_output_(c & 0xFF, brightness), scale_output_((c >> 24) & 0xFF, brightness));
      }
      it[index].set_rgbw((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, (c >> 24) & 0xFF);
    }
  }
  it.schedule_show();
  const uint32_t frame_end = micros();
  this->profile_frame_(now, render_end - render_start, frame_end - render_end);
  this->pace_frame_(render_end - render_start, frame_end - render_start, millis());
}

}  // namespace wled_fx
}  // namespace esphome

#endif  // USE_LIGHT
