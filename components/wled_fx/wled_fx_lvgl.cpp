// Built at -O2 when `optimize: speed` is set. Must come first; see wf_optimize.h.
#include "wf_optimize.h"

#include "wled_fx_lvgl.h"

#if defined(USE_DISPLAY) && defined(USE_LVGL_CANVAS)

#include <cinttypes>
#include <cstring>

#include "esphome/core/log.h"
#include "wf_output.h"

namespace esphome {
namespace wled_fx {

static const char *const TAG = "wled_fx.lvgl";

bool WledFxLvgl::size_output_() {
  if (this->canvas_slot_ != nullptr) {
    this->canvas_ = *this->canvas_slot_;
    if (this->canvas_ == nullptr) {
      ESP_LOGE(TAG, "The canvas widget does not exist yet");
      return false;
    }
    this->draw_buf_ = lv_canvas_get_draw_buf(this->canvas_);
    if (this->draw_buf_ == nullptr || this->draw_buf_->data == nullptr) {
      ESP_LOGE(TAG, "The canvas widget has no draw buffer");
      return false;
    }
    if (this->draw_buf_->header.cf != LV_COLOR_FORMAT_RGB565) {
      /* A `transparent: true` canvas is ARGB8888. Writing RGB565 words into it
       * would draw garbage, so refuse it here; config validation says so too. */
      ESP_LOGE(TAG, "The canvas widget is not RGB565 (colour format %u); it must not be transparent",
               static_cast<unsigned>(this->draw_buf_->header.cf));
      return false;
    }
    /* The buffer can be wider than the display: a page laid out for two panels
     * runs on one as well, and the canvas clips. Rendering what can never show
     * would cost the effect its frame rate, so the engine is sized to what the
     * display can show. */
    int w = static_cast<int>(this->draw_buf_->header.w);
    int h = static_cast<int>(this->draw_buf_->header.h);
    lv_display_t *disp = lv_obj_get_display(this->canvas_);
    if (disp != nullptr) {
      const int dw = static_cast<int>(lv_display_get_horizontal_resolution(disp));
      const int dh = static_cast<int>(lv_display_get_vertical_resolution(disp));
      if (dw > 0 && dw < w)
        w = dw;
      if (dh > 0 && dh < h)
        h = dh;
    }
    this->width_ = w;
    this->height_ = h;
  } else if (this->page_ != nullptr) {
    if (this->page_->obj == nullptr) {
      ESP_LOGE(TAG, "The page does not exist yet");
      return false;
    }
    if (this->width_ <= 0 || this->height_ <= 0) {
      ESP_LOGE(TAG, "A layer on a page needs a width and a height");
      return false;
    }
  } else {
    ESP_LOGE(TAG, "No canvas and no page");
    return false;
  }
  return this->width_ > 0 && this->height_ > 0;
}

bool WledFxLvgl::attach_output_() {
  if (this->canvas_ == nullptr) {
    /* LVGL's own allocator, through lv_draw_buf_create(), so the buffer has
     * the alignment and stride LVGL's draw units expect. ESPHome points that
     * allocator at PSRAM first. Once, at setup; the layer never frees it. */
    this->draw_buf_ = lv_draw_buf_create(static_cast<uint32_t>(this->width_), static_cast<uint32_t>(this->height_),
                                         LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    if (this->draw_buf_ == nullptr) {
      ESP_LOGE(TAG, "Canvas buffer allocation failed for %dx%d", this->width_, this->height_);
      return false;
    }
    this->canvas_ = lv_canvas_create(this->page_->obj);
    lv_canvas_set_draw_buf(this->canvas_, this->draw_buf_);
    lv_obj_set_pos(this->canvas_, this->x_, this->y_);
    // Not clickable already: LVGL's image class, which a canvas is built on,
    // clears that in its constructor, so touches reach the widgets under it.
    lv_obj_set_size(this->canvas_, this->width_, this->height_);
    this->created_ = true;
  }
  this->stride_px_ = this->draw_buf_->header.stride / sizeof(uint16_t);
  // Black until the first frame, rather than whatever the allocator left there.
  memset(this->draw_buf_->data, 0, static_cast<size_t>(this->draw_buf_->header.stride) * this->draw_buf_->header.h);
  this->frame_ = this->draw_buf_->data;
  // Not drawn until the first frame is in it.
  this->show_(false);
  this->apply_z_order();
  lv_obj_invalidate(this->canvas_);
  return true;
}

bool WledFxLvgl::output_visible_() { return lv_obj_is_visible(this->canvas_); }

uint32_t WledFxLvgl::convert_frame_(const uint8_t *lut) {
  // During a crossfade the outgoing effect's frame is blended in on the way.
  const uint32_t *from = this->engine_.in_transition() ? this->engine_.transition_from().pixels() : nullptr;
  return canvas_to_rgb565(this->engine_.canvas().pixels(), from, this->engine_.transition_mix(), this->width_,
                          this->height_, reinterpret_cast<uint16_t *>(this->draw_buf_->data), this->stride_px_,
                          lut, this->dither_);
}

void WledFxLvgl::write_frame_() {
  this->convert_capped_();
  lv_obj_invalidate(this->canvas_);
  if (!this->showing_)
    this->show_(true);
}

void WledFxLvgl::show_(bool show) {
  this->showing_ = show;
  lv_obj_set_style_image_opa(this->canvas_, show ? this->opacity_ : static_cast<lv_opa_t>(LV_OPA_TRANSP),
                             LV_PART_MAIN);
}

void WledFxLvgl::blank_output_(bool blank) {
  /* Transparent rather than black: with the master output off the effect is
   * gone and the board shows as if the layer were not there. LVGL does not
   * draw an image at zero opacity, so an off layer costs it nothing either.
   * Coming back on, the next write_frame_() shows it again. */
  if (!blank)
    return;
  this->show_(false);
  ESP_LOGI(TAG, "Output off, layer hidden. The colour 1 light is the master switch.");
}

void WledFxLvgl::on_stopped_() {
  /* A stopped effect would otherwise sit frozen over or under the page. start()
   * begins again from frame 0, and the layer shows once that frame is in. */
  this->show_(false);
  this->clear_power_();
}

void WledFxLvgl::set_opacity(uint8_t opacity) {
  this->opacity_ = opacity;
  if (this->canvas_ != nullptr && this->showing_)
    this->show_(true);
}

void WledFxLvgl::apply_z_order() {
  if (this->canvas_ == nullptr)
    return;
  if (this->blend_ == Blend::UNDER) {
    lv_obj_move_background(this->canvas_);
  } else {
    lv_obj_move_foreground(this->canvas_);
  }
}

void WledFxLvgl::on_started_() {
  this->apply_z_order();
  /* Where the canvas sits among its siblings, read back from LVGL rather than
   * assumed: index 0 is drawn first, so it is under everything else on its
   * parent, and the last index is over everything. */
  lv_obj_t *parent = lv_obj_get_parent(this->canvas_);
  ESP_LOGI(TAG, "Layer started: canvas is child %" PRId32 " of %" PRIu32 " on its parent (blend %s)",
           static_cast<int32_t>(lv_obj_get_index(this->canvas_)),
           static_cast<uint32_t>(parent != nullptr ? lv_obj_get_child_count(parent) : 0),
           this->blend_ == Blend::UNDER ? "under" : "over");
}

void WledFxLvgl::dump_config() {
  ESP_LOGCONFIG(TAG,
                "WLED FX LVGL layer:\n"
                "  Canvas: %s, %dx%d engine canvas, buffer %" PRIu32 "x%" PRIu32 " (stride %u px)\n"
                "  Blend: %s, opacity %u, max brightness %u\n"
                "  Frame interval: %" PRIu32 " ms\n"
                "  Output gamma: %.2f, %s\n"
                "  Main loop interval while running: %" PRIu32 " ms (0 leaves it alone)\n"
                "  Autostart: %s\n"
                "  Memory policy: %s (engine canvas in %s RAM)\n"
                "  Internal heap free: %u bytes, largest block %u\n"
                "  Effect: %s\n"
                "  Palette: %s",
                this->created_ ? "created on its page" : "the configured widget", this->width_, this->height_,
                static_cast<uint32_t>(this->draw_buf_ != nullptr ? this->draw_buf_->header.w : 0),
                static_cast<uint32_t>(this->draw_buf_ != nullptr ? this->draw_buf_->header.h : 0),
                static_cast<unsigned>(this->stride_px_), this->blend_ == Blend::UNDER ? "under" : "over",
                static_cast<unsigned>(this->opacity_), static_cast<unsigned>(this->max_brightness_),
                this->frame_interval(), this->gamma_, this->dither_ ? "dithered" : "not dithered",
                this->loop_interval_, this->autostart_ ? "yes" : "no",
                platform_memory_policy_name(), this->engine_.canvas().in_internal_ram() ? "internal" : "external",
                static_cast<unsigned>(platform_internal_free()),
                static_cast<unsigned>(platform_internal_largest_block()), this->current_effect_name().c_str(),
                this->current_palette_name().c_str());
  this->dump_pacing_();
}

}  // namespace wled_fx
}  // namespace esphome

#endif  // USE_DISPLAY && USE_LVGL_CANVAS
