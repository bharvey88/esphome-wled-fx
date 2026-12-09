// Built at -O2 when `optimize: speed` is set. Must come first; see wf_optimize.h.
#include "wf_optimize.h"

#include "wled_fx.h"
#include "wf_output.h"

#include <cinttypes>
#include <cmath>
#include <cstring>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/core/macros.h"
#include "esphome/core/version.h"

namespace esphome {
namespace wled_fx {

static const char *const TAG = "wled_fx";

bool WledFxController::effect_offered(size_t index) const {
  const EffectInfo *info = EffectRegistry::at(index);
  if (info == nullptr)
    return false;
  return effect_available(*info, this->layout_2d_, this->include_1d_effects_);
}

size_t WledFxController::first_offered_effect() const {
  const size_t total = EffectRegistry::count();
  for (size_t i = 0; i < total; i++) {
    if (this->effect_offered(i))
      return i;
  }
  return SIZE_MAX;
}

void WledFxController::ensure_offered_effect() {
  if (this->effect_offered(this->engine_.effect_index()))
    return;
  const size_t first = this->first_offered_effect();
  if (first == SIZE_MAX) {
    /* Config validation refuses a build in which no effect can be offered, so
     * reaching this means the guard there and the rule here disagree. Say so
     * rather than render whatever index 0 happens to be. */
    ESP_LOGE(TAG, "No compiled-in effect can run on a %s output", this->layout_2d_ ? "2D" : "1D");
    return;
  }
  char buffer[64];
  effect_name(*EffectRegistry::at(this->engine_.effect_index()), buffer, sizeof(buffer));
  ESP_LOGW(TAG, "'%s' does not run on a %s output, starting on the first one that does", buffer,
           this->layout_2d_ ? "2D" : "1D");
  this->engine_.set_effect_index(first);
  this->notify_state_change();
}

bool WledFxController::set_effect_by_name(const std::string &name) {
  const int index = EffectRegistry::index_of(name.c_str());
  if (index < 0)
    return false;
  if (!this->effect_offered(static_cast<size_t>(index))) {
    /* Not an error: the build carries the effect, this output just cannot show
     * it. A select that offers only what fits never asks for this, so anything
     * arriving here is an action or an API call, and ignoring it leaves the
     * panel on what it was running. */
    ESP_LOGW(TAG, "'%s' does not run on a %s output, ignoring. %s", name.c_str(),
             this->layout_2d_ ? "2D" : "1D",
             this->layout_2d_ ? "Add 'include_1d_effects: true' to offer the 1D effects here."
                              : "Give this output a width and a height to run the 2D effects.");
    return false;
  }
  if (!this->engine_.set_effect_index(static_cast<size_t>(index)))
    return false;
  // The new effect's metadata just refilled every unpinned control.
  this->notify_state_change();
  return true;
}

bool WledFxController::set_palette_by_name(const std::string &name) {
  if (!this->engine_.set_palette_by_name(name.c_str()))
    return false;
  this->notify_state_change();
  return true;
}

void WledFxController::next_effect() {
  const size_t total = EffectRegistry::count();
  if (total == 0)
    return;
  /* Steps over the effects this output does not offer, so "next" on a matrix
   * never lands on a 1D-only effect that the select does not even list. One
   * pass at most: if nothing is offered, it stops where it started. */
  for (size_t step = 1; step <= total; step++) {
    const size_t candidate = (this->engine_.effect_index() + step) % total;
    if (!this->effect_offered(candidate))
      continue;
    this->engine_.set_effect_index(candidate);
    this->notify_state_change();
    return;
  }
}

std::string WledFxController::current_effect_name() const {
  const EffectInfo *info = this->engine_.effect();
  if (info == nullptr)
    return "";
  char buffer[64];
  effect_name(*info, buffer, sizeof(buffer));
  return buffer;
}

std::string WledFxController::current_palette_name() const {
  const uint8_t id = const_cast<Engine &>(this->engine_).segment().palette;
  if (id >= palette_count())
    return "";
  return PALETTE_NAMES[id];
}

bool WledFxController::frame_due_(uint32_t now) {
  const uint32_t interval = this->paced_interval_();
  if (!this->have_deadline_) {
    this->have_deadline_ = true;
    this->next_frame_ = now + interval;
    return true;  // first frame after a start, draw something straight away
  }
  // Signed comparison, so this stays right across the millis() wrap.
  if (static_cast<int32_t>(now - this->next_frame_) < 0)
    return false;
  this->next_frame_ += interval;
  // More than a whole period behind: the loop stalled, so start again from here
  // rather than render a burst of frames to catch up. Every deadline from
  // next_frame_ up to now goes without a frame, and is counted.
  if (static_cast<int32_t>(now - this->next_frame_) >= 0) {
    this->skipped_frames_ += 1 + (now - this->next_frame_) / interval;
    this->next_frame_ = now + interval;
  }
  return true;
}

void WledFxController::dump_pacing_() const {
  ESP_LOGCONFIG(TAG,
                "  Skip late frames: %s\n"
                "  Render limit: %" PRIu32 " ms for %u frames in a row (0 is off)",
                this->skip_late_frames_ ? "yes" : "no", this->render_limit_us_ / 1000u,
                static_cast<unsigned>(this->render_limit_frames_));
}

void WledFxController::set_throttle(uint8_t divisor) {
  this->throttle_ = divisor > 0 ? divisor : 1;
  this->sync_engine_frame_time_();
}

void WledFxController::pace_frame_(uint32_t render_us, uint32_t frame_us, uint32_t now) {
  const uint32_t interval = this->paced_interval_();
  if (this->skip_late_frames_ && frame_us > interval * 1000u) {
    /* frame_due_() already moved next_frame_ one interval on from the deadline
     * this frame was for, and the frame ran longer than that, so that deadline
     * and any after it that have also passed are dropped here rather than
     * rendered back to back on the next ticks. */
    if (static_cast<int32_t>(now - this->next_frame_) >= 0) {
      const uint32_t dropped = 1 + (now - this->next_frame_) / interval;
      this->next_frame_ += dropped * interval;
      this->skipped_frames_ += dropped;
    }
  }

  if (this->render_limit_us_ == 0)
    return;
  const size_t index = this->engine_.effect_index();
  if (index != this->render_over_index_) {
    this->render_over_index_ = index;
    this->render_over_count_ = 0;
  }
  if (render_us <= this->render_limit_us_) {
    this->render_over_count_ = 0;
    return;
  }
  if (this->render_over_count_ == UINT8_MAX)
    return;  // already reported, and there was nothing to fall back to
  if (++this->render_over_count_ < this->render_limit_frames_)
    return;

  char slow[64];
  effect_name(*EffectRegistry::at(index), slow, sizeof(slow));
  const size_t first = this->first_offered_effect();
  if (first == SIZE_MAX || first == index) {
    ESP_LOGW(TAG,
             "'%s' took %" PRIu32 " ms to render, over the %" PRIu32 " ms limit for %u frames in a row, and it is "
             "the first effect this output offers, so it keeps running",
             slow, render_us / 1000u, this->render_limit_us_ / 1000u, this->render_limit_frames_);
    this->render_over_count_ = UINT8_MAX;  // quiet until the effect changes
    return;
  }
  char fallback[64];
  effect_name(*EffectRegistry::at(first), fallback, sizeof(fallback));
  ESP_LOGW(TAG, "'%s' took %" PRIu32 " ms to render, over the %" PRIu32 " ms limit for %u frames in a row, "
                "switching to '%s'",
           slow, render_us / 1000u, this->render_limit_us_ / 1000u, this->render_limit_frames_, fallback);
  this->runaway_trips_++;
  this->render_over_count_ = 0;
  this->engine_.set_effect_index(first);
  this->notify_state_change();
}

void WledFxController::set_text_value(const std::string &text) {
  this->text_ = text;
  this->engine_.set_text(this->text_.c_str());
}

void WledFxController::set_color_slot(unsigned slot, uint32_t rgb) {
  switch (slot) {
    case 0:
      this->engine_.set_primary_color(rgb);
      break;
    case 1:
      this->engine_.set_secondary_color(rgb);
      break;
    case 2:
      this->engine_.set_tertiary_color(rgb);
      break;
    default:
      break;
  }
}

uint32_t WledFxController::color_slot(unsigned slot) const {
  return slot < 3 ? const_cast<Engine &>(this->engine_).segment().colors[slot] : 0;
}

void WledFxController::reset_profile(uint32_t now) {
  this->profile_ = ProfileStats{};
  this->profile_effect_start_ = now;
  this->profile_counting_ = false;
}

/* The first second is dropped rather than averaged in, so the figure is the
 * steady state rather than the steady state plus one allocation. */
static const uint32_t PROFILE_WARMUP_MS = 1000;

void WledFxController::profile_frame_(uint32_t now, uint32_t render_us, uint32_t output_us) {
  const size_t index = this->engine_.effect_index();
  if (index != this->profile_effect_index_) {
    this->profile_effect_index_ = index;
    this->reset_profile(now);
    return;
  }
  if (!this->profile_counting_) {
    if (now - this->profile_effect_start_ < PROFILE_WARMUP_MS)
      return;
    this->profile_counting_ = true;
    this->profile_effect_start_ = now;
    return;  // this frame is the boundary, so it starts the next window
  }

  ProfileStats &p = this->profile_;
  if (p.frames == 0) {
    p.render_min_us = p.render_max_us = render_us;
    p.output_min_us = p.output_max_us = output_us;
  } else {
    if (render_us < p.render_min_us)
      p.render_min_us = render_us;
    if (render_us > p.render_max_us)
      p.render_max_us = render_us;
    if (output_us < p.output_min_us)
      p.output_min_us = output_us;
    if (output_us > p.output_max_us)
      p.output_max_us = output_us;
  }
  p.render_total_us += render_us;
  p.output_total_us += output_us;
  p.frames++;
  p.window_ms = now - this->profile_effect_start_;
}

#ifdef USE_DISPLAY

bool WledFxDisplay::size_output_() {
  if (this->display_ == nullptr) {
    ESP_LOGE(TAG, "No display");
    return false;
  }
  if (this->width_ <= 0)
    this->width_ = this->display_->get_width();
  if (this->height_ <= 0)
    this->height_ = this->display_->get_height();
  if (this->width_ <= 0 || this->height_ <= 0) {
    ESP_LOGE(TAG, "Display reports a size of %dx%d, set width and height instead", this->width_, this->height_);
    return false;
  }
  return true;
}

bool WledFxDisplay::attach_output_() {
  /* Packed pixels in the output format, which draw_pixels_at() takes and the
   * hub75 driver reads straight through. It is written once and read once per
   * frame, both sequentially, so it wants internal RAM less badly than the
   * canvas does; it asks second and takes whatever is left. */
  this->frame_ = static_cast<uint8_t *>(platform_alloc_fast(this->frame_bytes_(), &this->frame_internal_));
  if (this->frame_ == nullptr) {
    ESP_LOGE(TAG, "Frame buffer allocation failed");
    return false;
  }
  return true;
}

void WledFxDisplay::setup() {
  if (!this->size_output_()) {
    this->mark_failed();
    return;
  }

  build_output_gamma_lut(this->gamma_, this->gamma_lut_);

  if (!this->engine_.init(static_cast<uint16_t>(this->width_), static_cast<uint16_t>(this->height_))) {
    ESP_LOGE(TAG, "Canvas allocation failed for %dx%d", this->width_, this->height_);
    this->mark_failed();
    return;
  }

  if (!this->attach_output_()) {
    this->frame_ = nullptr;
    this->mark_failed();
    return;
  }
  this->rebuild_output_lut_();
  this->engine_.set_text(this->text_.c_str());
  this->ensure_offered_effect();
  if (this->autostart_) {
    this->start();
  } else {
    // Parked from the start, so an idle panel never renders a frame.
    this->disable_loop();
  }
}

void WledFxDisplay::start() {
  if (this->frame_ == nullptr) {
    // Before setup(), say what it should do; after a failed one, nothing.
    if (!this->is_failed())
      this->autostart_ = true;
    return;
  }
  if (this->running_)
    return;
  // Frame 0 on a clear canvas, not whatever the last run left in it.
  this->engine_.restart_effect();
  this->reset_frame_clock();
  this->reset_profile(millis());
  this->lower_loop_interval_();
  this->running_ = true;
  this->enable_loop();
  this->on_started_();
  for (auto &callback : this->running_callbacks_)
    callback(true);
}

void WledFxDisplay::stop() {
  if (this->frame_ == nullptr) {
    if (!this->is_failed())
      this->autostart_ = false;
    return;
  }
  if (!this->running_)
    return;
  this->running_ = false;
  this->disable_loop();
  this->restore_loop_interval_();
  this->on_stopped_();
  for (auto &callback : this->running_callbacks_)
    callback(false);
}

void WledFxDisplay::lower_loop_interval_() {
  if (this->loop_interval_ == 0)
    return;
  const uint32_t current = App.get_loop_interval();
  if (this->loop_interval_ >= current)
    return;  // already at least this responsive, so leave it where it is
  ESP_LOGD(TAG, "Main loop interval %" PRIu32 " ms -> %" PRIu32 " ms while the effect runs, so the %" PRIu32
                " ms frame deadline is not rounded up to the next tick",
           current, this->loop_interval_, this->frame_interval());
  this->saved_loop_interval_ = current;
  App.set_loop_interval(this->loop_interval_);
}

void WledFxDisplay::restore_loop_interval_() {
  if (this->saved_loop_interval_ == 0)
    return;
  // Something else moved it while the effect ran: its value, not ours, stands.
  if (App.get_loop_interval() == this->loop_interval_)
    App.set_loop_interval(this->saved_loop_interval_);
  this->saved_loop_interval_ = 0;
}

void WledFxDisplay::rebuild_output_lut_() {
  const uint8_t brightness = this->output_brightness();
  build_output_lut(this->gamma_lut_, brightness, this->max_brightness_, this->output_lut_);
  this->output_lut_brightness_ = brightness;
}

void WledFxDisplay::blank_output_(bool blank) {
  if (!blank)
    return;
  memset(this->frame_, 0, this->frame_bytes_());
  this->push_frame_();
  /* Say so. Colour 1 is the master and it restores its last state from
   * flash, so a panel that came up dark because that light was left off
   * looks exactly like a panel that is broken. One line each time it goes
   * dark is cheap and it is the first thing anybody needs to know. */
  ESP_LOGI(TAG, "Output off, panel blanked. The colour 1 light is the master switch.");
}

void WledFxDisplay::loop() {
  if (this->frame_ == nullptr)
    return;
  const uint32_t now = App.get_loop_component_start_time();
  if (!this->frame_due_(now))
    return;
  // An LVGL layer that is hidden, or on a page not showing, renders nothing.
  if (!this->output_visible_())
    return;

  if (!this->output_enabled()) {
    /* Blank once and then leave the panel alone. The engine is not run at all,
     * so an off panel costs nothing, and the effect picks up where the clock is
     * when it comes back, which is what WLED's power button does. */
    if (!this->blanked_) {
      this->blank_output_(true);
      this->blanked_ = true;
    }
    return;
  }
  if (this->blanked_) {
    this->blank_output_(false);
    this->blanked_ = false;
  }

  const uint32_t render_start = micros();
  this->engine_.render(now);
  const uint32_t render_end = micros();

  /* One table and one loop. The master brightness is a plain linear dim of the
   * finished frame, applied after gamma rather than bent by it, and folding it
   * into the table gives exactly the same bytes as scaling each channel did
   * while taking a lookup instead of a lookup, a multiply and a shift. The
   * brightness only moves when somebody moves it, so the compare is the whole
   * per-frame cost of noticing. */
  if (this->output_lut_brightness_ != this->output_brightness())
    this->rebuild_output_lut_();

  this->write_frame_();
  const uint32_t frame_end = micros();
  this->profile_frame_(now, render_end - render_start, frame_end - render_end);
  this->pace_frame_(render_end - render_start, frame_end - render_start, millis());
}

void WledFxDisplay::write_frame_() {
  const Canvas &canvas = this->engine_.canvas();
  const size_t pixels = canvas.size();
  const uint32_t *in = canvas.pixels();
  const uint8_t *const lut = this->output_lut_;
  if (this->output_format_ == OutputFormat::RGB565) {
    // Native uint16_t words, so the bytes land little-endian on every ESP32.
    canvas_to_rgb565(in, this->width_, this->height_, reinterpret_cast<uint16_t *>(this->frame_),
                     static_cast<size_t>(this->width_), lut);
  } else {
    uint8_t *out = this->frame_;
    for (size_t i = 0; i < pixels; i++) {
      const uint32_t c = in[i];
#if ESPHOME_VERSION_CODE >= VERSION_CODE(2026, 11, 0)
      // 2026.11.0 reads 24 bit pixels as B, G, R in memory; see push_frame_().
      *out++ = lut[c & 0xFF];
      *out++ = lut[(c >> 8) & 0xFF];
      *out++ = lut[(c >> 16) & 0xFF];
#else
      *out++ = lut[(c >> 16) & 0xFF];
      *out++ = lut[(c >> 8) & 0xFF];
      *out++ = lut[c & 0xFF];
#endif
    }
  }

  this->push_frame_();
}

void WledFxDisplay::push_frame_() {
  /* big_endian is true because the frame holds each pixel as the three bytes
   * R, G, B in that order, and that is the 24 bit value 0xRRGGBB stored most
   * significant byte first.
   *
   * It said false until a capture of a real WLED device put the two hue
   * histograms side by side and every effect came out rotated half a turn.
   * hub75 never noticed: its draw_pixels_at() hands packed 24 bit straight to
   * its driver, which reads the three bytes in memory order and ignores the
   * flag. Every display that does not override draw_pixels_at() falls back to
   * Display::draw_pixels_at(), which for 888 with big_endian false packs the
   * first byte as the LEAST significant one and hands red and blue to each
   * other. So this rendered correctly on the one panel it had been tried on
   * and swapped on every SPI display, every DisplayBuffer and the snapshot
   * display the comparison harness uses.
   *
   * RGB565 is the other way round: the frame holds native uint16_t words,
   * little-endian, so big_endian is false. esp-hub75 and
   * Display::draw_pixels_at() both read the word in the order the call
   * declares, whatever byte order LVGL itself was configured with.
   *
   * ESPHome 2026.11.0 made pixels always RGB and deprecated the form that
   * takes a ColorOrder; 2027.5.0 removes it. Before 2026.11.0 that form is the
   * only one there is. 2026.11.0 also fixed the 24 bit layout as LVGL's,
   * B, G, R in memory, and ignores big_endian for it, on every display and
   * in hub75's own copy; loop() writes the frame that way from 2026.11.0 on,
   * and false says so. 565 is unchanged. */
#if ESPHOME_VERSION_CODE >= VERSION_CODE(2026, 11, 0)
  if (this->output_format_ == OutputFormat::RGB565) {
    this->display_->draw_pixels_at(0, 0, this->width_, this->height_, this->frame_, display::COLOR_BITNESS_565, false);
  } else {
    this->display_->draw_pixels_at(0, 0, this->width_, this->height_, this->frame_, display::COLOR_BITNESS_888, false);
  }
#else
  if (this->output_format_ == OutputFormat::RGB565) {
    this->display_->draw_pixels_at(0, 0, this->width_, this->height_, this->frame_, display::COLOR_ORDER_RGB,
                                   display::COLOR_BITNESS_565, false);
  } else {
    this->display_->draw_pixels_at(0, 0, this->width_, this->height_, this->frame_, display::COLOR_ORDER_RGB,
                                   display::COLOR_BITNESS_888, true);
  }
#endif
  /* Pushes the frame out. On hub75 with double buffering this is the flip, and
   * the flip does not wait. An LVGL build has no double buffer (hub75 insists
   * on double_buffer: false there), so the frame above landed in the buffer
   * the panel is scanning and this call does nothing. Where there is a flip,
   * it does not wait: esp-hub75's GdmaDma::flip_buffer() splices one
   * descriptor `next` pointer and swaps two indices. The panel refreshes itself
   * from a circular GDMA chain at about 76 Hz whatever this component does, so
   * nothing here is ever blocked on a panel refresh and the frame rate is set
   * by how long the work above takes, not by the display. See PORTING.md,
   * "What the output path costs". */
  this->display_->update();
}

void WledFxDisplay::dump_config() {
  ESP_LOGCONFIG(TAG,
                "WLED FX display:\n"
                "  Canvas: %dx%d\n"
                "  Frame interval: %" PRIu32 " ms\n"
                "  Output gamma: %.2f\n"
                "  Output format: %s\n"
                "  Main loop interval while running: %" PRIu32 " ms (0 leaves it alone)\n"
                "  Autostart: %s\n"
                "  Optimised for: %s\n"
                "  Memory policy: %s (canvas in %s RAM, frame buffer in %s RAM)\n"
                "  Internal heap free: %u bytes, largest block %u\n"
                "  Effect scratch profile: %s, %u bytes a segment\n"
                "  Effects compiled in: %u\n"
                "  Effect: %s\n"
                "  Palette: %s",
                this->width_, this->height_, this->frame_interval(), this->gamma_,
                this->output_format_ == OutputFormat::RGB565 ? "RGB565" : "RGB888", this->loop_interval_,
                this->autostart_ ? "yes" : "no",
#ifdef WLED_FX_OPTIMIZE_SPEED
                "speed",
#else
                "size",
#endif
                platform_memory_policy_name(), this->engine_.canvas().in_internal_ram() ? "internal" : "external",
                this->frame_internal_ ? "internal" : "external", static_cast<unsigned>(platform_internal_free()),
                static_cast<unsigned>(platform_internal_largest_block()), segment_data_profile(), FAIR_DATA_PER_SEG,
                static_cast<unsigned>(EffectRegistry::count()), this->current_effect_name().c_str(),
                this->current_palette_name().c_str());
  this->dump_pacing_();
}

#endif  // USE_DISPLAY

}  // namespace wled_fx
}  // namespace esphome
