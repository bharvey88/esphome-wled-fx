#pragma once

#include <functional>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/helpers.h"
#include "wf_engine.h"
#include "wf_output.h"

#ifdef USE_DISPLAY
#include "esphome/components/display/display.h"
#endif
#ifdef WLED_FX_ADDRESSABLE_LIGHT
#include "esphome/components/addressable_light/addressable_light_display.h"
#endif
#ifdef USE_TIME
#include "esphome/components/time/real_time_clock.h"
#endif

namespace esphome {
namespace wled_fx {

#ifdef USE_TIME
// What `time_id:` sets: the clock the effects that show the time read.
void set_time_source(time::RealTimeClock *source);
#endif

/* Shared runtime surface. Both front ends own an Engine and expose the same
 * controls, so the actions and the select / number / switch platforms work
 * against either one. */
class WledFxController {
 public:
  virtual ~WledFxController() = default;

  Engine &engine() { return this->engine_; }

  /* --- the shape of this output ----------------------------------------------
   *
   * Set by codegen, because the shape is fixed by the configuration: a display
   * front end is a matrix, and a light effect is one only when it was given a
   * width and a height. Which effects the output offers follows from it; see
   * effect_available() in wf_registry.h for the rule and why it exists.
   *
   * Both are set before any component's setup() runs, so an entity that builds
   * a list of effects in its own setup() already sees the right answer. */
  void set_layout_2d(bool two_dimensional) { this->layout_2d_ = two_dimensional; }
  bool layout_2d() const { return this->layout_2d_; }
  void set_include_1d_effects(bool include) { this->include_1d_effects_ = include; }
  bool include_1d_effects() const { return this->include_1d_effects_; }

  // True when this output offers the registered effect at `index`.
  bool effect_offered(size_t index) const;
  // The registered index of the first effect this output offers, or SIZE_MAX.
  size_t first_offered_effect() const;
  /* Moves off an effect this output does not offer. The engine starts on the
   * first registered effect, which on a matrix in a build that also carries a
   * strip is usually a 1D one, so a configuration that named no effect would
   * otherwise boot on something it is not allowed to select. Called by both
   * front ends once their canvas exists. */
  void ensure_offered_effect();

  // Returns false when the effect or palette name is not compiled in, or when
  // this output does not offer it.
  bool set_effect_by_name(const std::string &name);
  bool set_palette_by_name(const std::string &name);
  // Steps to the next effect this output offers, wrapping round.
  void next_effect();

  std::string current_effect_name() const;
  std::string current_palette_name() const;

  void set_text_value(const std::string &text);

  /* The three WLED colour slots. Which of them an effect uses, and what it
   * calls them, is in its metadata: see format_effect_colors(). The light
   * platform and the wled_fx.set_color action both come through here. */
  void set_color_slot(unsigned slot, uint32_t rgb);
  uint32_t color_slot(unsigned slot) const;

  /* Master output, which is what WLED's brightness slider and power button do:
   * the effect keeps running and the frame is scaled on its way out, and with
   * the output off the panel is blanked once and then left alone. Both front
   * ends honour this. */
  void set_output_brightness(uint8_t brightness) { this->output_brightness_ = brightness; }
  uint8_t output_brightness() const { return this->output_brightness_; }
  void set_output_enabled(bool enabled) { this->output_enabled_ = enabled; }
  bool output_enabled() const { return this->output_enabled_; }

  /* --- per-effect profiling --------------------------------------------------
   *
   * Microseconds in the effect function and microseconds pushing the frame out,
   * as min, max and a running total, for as long as the current effect has been
   * running. Eight counters and two micros() calls a frame, so it is always
   * compiled in rather than hidden behind an option: at 43 fps that is under a
   * thousandth of the frame budget and it is the only way to answer "which
   * effects are slow on this board" without reflashing.
   *
   * The first second of an effect is left out. Allocating the particle system
   * or the first pass of a noise field is real work, but it is start-up cost,
   * not the steady state the frame rate depends on. */
  struct ProfileStats {
    uint32_t frames{0};
    uint32_t window_ms{0};  // over which those frames were counted
    uint32_t render_min_us{0};
    uint32_t render_max_us{0};
    uint64_t render_total_us{0};
    uint32_t output_min_us{0};
    uint32_t output_max_us{0};
    uint64_t output_total_us{0};

    uint32_t render_avg_us() const {
      return this->frames == 0 ? 0 : static_cast<uint32_t>(this->render_total_us / this->frames);
    }
    uint32_t output_avg_us() const {
      return this->frames == 0 ? 0 : static_cast<uint32_t>(this->output_total_us / this->frames);
    }
    // Frames per second over the measured window, times ten so it stays integer.
    uint32_t fps_x10() const {
      return this->window_ms == 0 ? 0 : static_cast<uint32_t>(this->frames * 10000ull / this->window_ms);
    }
  };

  const ProfileStats &profile() const { return this->profile_; }
  // Starts a fresh window, which an effect change does on its own.
  void reset_profile(uint32_t now);

  /* The frame clock. ESPHome's main loop ticks about every 16 ms and its
   * scheduler re-arms an interval from the moment the callback ran, so a 23 ms
   * interval becomes 32 ms in practice, and every effect runs at 31 fps instead
   * of the 42 fps WLED's FRAMETIME means. Speeds are visibly wrong.
   *
   * Accumulating the deadline instead of re-arming it fixes that: the gate
   * alternates between one tick and two, and the average comes out at the
   * configured period. If the loop stalls long enough that the deadline is more
   * than one period in the past, it resynchronises rather than trying to catch
   * up with a burst of frames nobody would see.
   *
   * Both front ends use this, so the light effect and the display front end run
   * at the same rate from the same code. */
  void set_frame_interval(uint32_t interval_ms) {
    // The pacing code divides by this, so 0 is taken as 1 ms.
    this->frame_interval_ = interval_ms > 0 ? interval_ms : 1;
    this->sync_engine_frame_time_();
  }
  uint32_t frame_interval() const { return this->frame_interval_; }

  // Restarts the clock so the next call to due_() renders immediately.
  void reset_frame_clock() { this->have_deadline_ = false; }

  /* --- frame pacing ------------------------------------------------------------
   *
   * Three things, each off until something asks for it, so a configuration
   * that names none of them renders exactly the frames it always did.
   *
   * Throttle. The frame interval is multiplied by `divisor` until it is set
   * back to 1, for a host that is about to do something heavy on the main loop
   * (a TLS fetch) and wants the loop time back. The engine's own frame time
   * follows, so the effects that size a step from it (the "* Random Cycle"
   * palette blend) keep their wall clock speed. 0 counts as 1.
   *
   * Late frames. With skip_late_frames on, a frame whose render and output
   * together took longer than the interval drops every deadline that passed
   * while it ran, at least one, so the next frame waits for a deadline still in
   * the future instead of starting on the very next tick. The main loop gets
   * that gap back. Off, a slow frame is followed straight away by the next one,
   * which is how the frame gate has always behaved.
   *
   * Runaway guard. An effect whose render() alone (not the output) takes longer
   * than render_limit on `frames` frames in a row is logged once, with its name
   * and time, and replaced by the first effect this output offers. One slow
   * frame, such as an effect allocating its particle system, never trips it.
   * During a crossfade both effects render, so the count waits for the
   * crossfade to end, and a trip cuts rather than fades. 0 ms is off. It cannot stop a single frame that never returns: that is the
   * task watchdog's job.
   *
   * skipped_frames() counts every frame deadline that passed without a frame
   * rendered for it since boot: the ones a late frame drops, and the ones the
   * frame gate has always dropped when the loop fell more than a whole interval
   * behind. A throttled interval is not counted as skipping. */
  void set_throttle(uint8_t divisor);
  uint8_t throttle() const { return this->throttle_; }
  void set_skip_late_frames(bool skip) { this->skip_late_frames_ = skip; }
  bool skip_late_frames() const { return this->skip_late_frames_; }
  void set_render_limit(uint32_t limit_ms, uint8_t frames) {
    this->render_limit_us_ = limit_ms * 1000u;
    this->render_limit_frames_ = frames > 0 ? frames : 1;
    this->render_over_count_ = 0;
  }
  uint32_t render_limit_ms() const { return this->render_limit_us_ / 1000u; }
  uint8_t render_limit_frames() const { return this->render_limit_frames_; }
  uint32_t skipped_frames() const { return this->skipped_frames_; }
  // Effects the runaway guard has replaced since boot.
  uint32_t runaway_trips() const { return this->runaway_trips_; }

  /* Changing the effect refills every control the user did not pin from the new
   * effect's own metadata defaults, so a `select`, `number` or `switch` entity
   * that published its value at setup is stale the moment anything else moves.
   * Those entities subscribe here and republish. The callbacks run on the main
   * loop, from whatever changed the state, never per frame. */
  void add_on_state_change_callback(std::function<void()> &&callback) {
    this->state_change_callbacks_.push_back(std::move(callback));
  }
  // Called by whatever touched the engine outside this class, the actions.
  void notify_state_change() {
    for (auto &callback : this->state_change_callbacks_)
      callback();
  }

  /* --- one-shot playback ------------------------------------------------------
   *
   * A few seconds of one effect, then back to what ran before: Engine::
   * play_once() has the rules (what is saved, what a second call does, what an
   * effect change in the middle does). This adds what a front end has to do
   * around it:
   *
   * - The fade rides the master brightness: the frame goes out at
   *   frame_brightness_(), so on a display the output table is rebuilt only on
   *   the frames where the level moves.
   * - `on_done(arg)` runs once when the one-shot ends, whatever ended it, after
   *   the saved effect is back and the entities have republished. A one-shot
   *   that a second play_once() replaced never ends, so its on_done never runs.
   *   A plain function and a pointer, so starting one allocates nothing.
   * - A display front end or LVGL layer that is stopped is started for it, and
   *   stopped again when it ends. Stopping it ends the one-shot. A light effect
   *   has to be the light's running effect: it is started and stopped by its
   *   light, not here.
   *
   * False, and nothing changes, when this output does not offer the effect,
   * or the front end cannot play it now (before setup, a light whose effect is
   * not running). */
  using OneShotDone = void (*)(void *arg);
  bool play_once(const OneShotRequest &request, OneShotDone on_done = nullptr, void *arg = nullptr);
  bool one_shot_active() const { return this->engine_.one_shot_active(); }
  // Ends a playing one-shot now: the saved state comes back and on_done runs.
  void end_one_shot();

 protected:
  // True when this front end can play a one-shot now.
  virtual bool one_shot_ready_() const { return true; }
  // After the engine switched to a one-shot: a stopped display starts here.
  virtual void one_shot_began_() {}
  // After a one-shot ended and the saved state is back, before on_done runs.
  virtual void one_shot_finished_() {}
  /* Reports a one-shot that ended since the last call: republishes the
   * entities, runs one_shot_finished_() and then on_done. True when it did.
   * The front ends call it once a frame, and after anything that can end one. */
  bool service_one_shot_();

  // The brightness the frame goes out at: the master brightness times the fade.
  uint8_t frame_brightness_() const {
    const uint8_t level = this->engine_.one_shot_level();
    if (level == 255)
      return this->output_brightness_;
    return static_cast<uint8_t>((static_cast<uint16_t>(this->output_brightness_) * (level + 1)) >> 8);
  }
  // True when `now` has reached the next frame deadline, which it then advances.
  bool frame_due_(uint32_t now);

  /* Called once per rendered frame by whichever front end is driving. Restarts
   * the window when the effect changed, and folds the two timings in once the
   * effect has been running for a second. */
  void profile_frame_(uint32_t now, uint32_t render_us, uint32_t output_us);

  /* Called once per rendered frame, after profile_frame_(), with the render
   * time, the render plus output time and millis() at the end of the frame.
   * Applies skip_late_frames and the
   * runaway guard; see "frame pacing" above. */
  void pace_frame_(uint32_t render_us, uint32_t frame_us, uint32_t now);

  // The pacing settings as dump_config lines.
  void dump_pacing_() const;

  // The frame interval with the throttle applied.
  uint32_t paced_interval_() const { return this->frame_interval_ * this->throttle_; }

  // The engine needs the period too: "* Random Cycle" sizes its palette blend
  // from it. WLED reads the same number out of the strip.
  void sync_engine_frame_time_() {
    const uint32_t ms = this->paced_interval_();
    this->engine_.set_frame_time(static_cast<uint16_t>(ms > 0xFFFF ? 0xFFFF : ms));
  }

  // One channel at `brightness`. 255 is a no-op and is skipped by the callers.
  static uint8_t scale_output_(uint8_t value, uint8_t brightness) {
    return static_cast<uint8_t>((static_cast<uint16_t>(value) * (brightness + 1)) >> 8);
  }

  Engine engine_;
  std::string text_;
  std::vector<std::function<void()>> state_change_callbacks_;
  uint32_t frame_interval_{FRAMETIME};
  uint32_t next_frame_{0};
  bool have_deadline_{false};
  uint8_t output_brightness_{255};
  bool output_enabled_{true};
  bool layout_2d_{false};
  bool include_1d_effects_{false};
  OneShotDone one_shot_done_{nullptr};
  void *one_shot_done_arg_{nullptr};

  ProfileStats profile_;
  uint32_t profile_effect_start_{0};
  size_t profile_effect_index_{SIZE_MAX};
  bool profile_counting_{false};

  uint32_t skipped_frames_{0};
  uint32_t runaway_trips_{0};
  uint32_t render_limit_us_{0};  // 0 is off
  // The effect the over-limit run below belongs to; a change starts it over.
  size_t render_over_index_{SIZE_MAX};
  uint8_t render_limit_frames_{5};
  uint8_t render_over_count_{0};
  uint8_t throttle_{1};
  bool skip_late_frames_{false};
};

#ifdef USE_DISPLAY
/* What push_frame_() hands the display. Packed 24 bit RGB is what WLED's output
 * stage produces and what Display::draw_pixels_at() takes on every display
 * (bytes R, G, B before ESPHome 2026.11.0, B, G, R from it on).
 * The hub75 driver in a build that also has LVGL is the exception: it is
 * compiled for LVGL's 16 bit colour and refuses a 24 bit frame outright, so
 * that build must get RGB565. Codegen picks the default from the configuration. */
enum class OutputFormat : uint8_t { RGB888, RGB565 };

/* Display front end. Owns the frame clock, renders into the canvas and pushes the
 * whole frame with a single draw_pixels_at() call.
 *
 * hub75 only flips its double buffer inside update(), and update() is never called
 * when the display has `update_interval: never`, so this component calls update()
 * itself right after the blit. With `auto_clear_enabled: false` and no lambda or
 * pages on the display, that update() is just the buffer flip. Both of those
 * display settings are enforced at codegen time. */
class WledFxDisplay : public Component, public WledFxController {
 public:
  ~WledFxDisplay() override { platform_free(this->gamma_lut_); }
  void set_display(display::Display *display) { this->display_ = display; }
#ifdef WLED_FX_ADDRESSABLE_LIGHT
  /* The display is ESPHome's addressable_light, a matrix wired as one strip.
   * The frame then goes straight into the strip's light instead of through
   * draw_pixels_at() into the display's own buffer and from there, in
   * display(), into the light: the same pixels, written once instead of three
   * times. `mapper` is the display's `pixel_mapper`, or empty for none; the
   * display keeps its copy private, so codegen hands this one its own. */
  void set_light_display(addressable_light::AddressableLightDisplay *display, std::function<int(int, int)> &&mapper) {
    this->light_display_ = display;
    this->light_mapper_ = std::move(mapper);
  }
#endif
  void set_dimensions(int width, int height) {
    this->width_ = width;
    this->height_ = height;
  }
  void set_gamma(float gamma) { this->gamma_ = gamma; }
  void set_output_format(OutputFormat format) { this->output_format_ = format; }
  /* Render smaller and enlarge on the way out: the engine's canvas is the
   * output divided by `scale` each way, and each canvas pixel fills a
   * scale x scale block. Mirroring halves the canvas again on that axis and
   * reflects it into the other half. 1 and no mirror, the defaults, are the
   * output's own size, written exactly as before. Set before setup(); the
   * canvas is sized once. See canvas_to_scaled() in wf_output.h. */
  void set_render_scale(uint8_t scale) { this->scale_ = scale > 0 ? scale : 1; }
  void set_mirror(bool mirror_x, bool mirror_y) {
    this->mirror_x_ = mirror_x;
    this->mirror_y_ = mirror_y;
  }
  uint8_t render_scale() const { return this->scale_; }
  /* An ordered dither on the way into RGB565, so values below a five bit step
   * light a share of the pixels instead of all going black. Only an RGB565
   * output has anything to dither; codegen turns it on there by default. Can
   * be flipped at any time; the next frame follows. */
  void set_dither(bool dither) { this->dither_ = dither; }
  bool dither() const { return this->dither_; }
  /* A cap on the finished frame, applied after the master brightness and
   * folded into the same table, so it costs nothing per pixel. 255 is no cap.
   * The LVGL layer's `max_brightness` comes through here: an effect under a
   * score stays dim enough for the score to read. */
  void set_max_brightness(uint8_t max_brightness) {
    this->max_brightness_ = max_brightness;
    this->output_lut_brightness_ = 256;  // rebuild on the next frame
  }
  uint8_t max_brightness() const { return this->max_brightness_; }

  /* --- the frame's power ----------------------------------------------------
   *
   * Every frame's channels are summed while they are converted, after gamma,
   * the master brightness and max_brightness, so the estimate is what the panel
   * is driven with. power() is the last frame as it went out, as a share of
   * full white: 0.0 is black, 1.0 every channel at 255. It does not see the
   * display's own hardware brightness or what the board draws at idle. 0.0
   * before the first frame, with the output off and while a layer is hidden;
   * a stopped display front end keeps its last frame on the panel, and its
   * reading with it. */
  float power() const { return this->share_of_white_(this->power_sum_); }
  /* The mean of power() over the frames since the last call, then starts a
   * new window; power() itself when no frame went out in between. What the
   * power sensor publishes, so a reading every few seconds covers all the
   * frames in between rather than whichever one it happened to land on. */
  float take_power_average();
  // The same frame before max_power scaled it; equal to power() when it did not.
  float power_demand() const { return this->share_of_white_(this->power_demand_sum_); }
  /* A cap on power(), 0.0 to 1.0, where 1.0 (the default) is none. A frame over
   * it is converted a second time with every channel scaled down by the
   * brightness WLED's limiter would pick (power_cap_brightness() in
   * wf_output.h), so it goes out within the cap in the same frame, not the
   * next. Costs nothing on a frame under the cap. */
  void set_max_power(float max_power) {
    this->max_power_ = max_power < 0.0f ? 0.0f : (max_power > 1.0f ? 1.0f : max_power);
  }
  float max_power() const { return this->max_power_; }

  /* How often ESPHome should run its component phase while the effect runs, in
   * milliseconds, or 0 to leave it alone. See lower_loop_interval_() for what
   * this is for. */
  void set_loop_interval(uint32_t interval_ms) { this->loop_interval_ = interval_ms; }

  /* --- lifecycle --------------------------------------------------------------
   *
   * Running means the component's loop renders and pushes a frame every
   * update_interval. Stopped means its loop is parked (ESPHome's
   * disable_loop(), so it costs nothing a tick) and the display is left with
   * whatever was last drawn on it, for something else to draw over.
   *
   * start() puts the running effect back to its frame 0 with a clear canvas,
   * so the first frame pushed is the effect's first frame rather than a
   * continuation of the frame left over from the last run. It restarts the
   * frame clock, so that frame goes out on the next loop, and the profiler
   * window, and lowers the main loop interval to loop_interval_ while it runs.
   * stop() parks the loop and puts the interval back. Each fires its
   * callbacks after the change, so running() already reads the new state in
   * them. Both do nothing when already in that state.
   *
   * autostart (true by default, which is how this component has always
   * behaved) starts it at the end of setup(). With it off, setup() parks the
   * loop and nothing renders until start(). Before setup() has run, start()
   * and stop() only set what setup() will do. After a failed setup() start()
   * does nothing. */
  void set_autostart(bool autostart) { this->autostart_ = autostart; }
  void start();
  void stop();
  bool running() const { return this->running_; }
  // Called with true after start() and false after stop(). The on_start and
  // on_stop triggers come through here.
  void add_on_running_callback(std::function<void(bool)> &&callback) {
    this->running_callbacks_.push_back(std::move(callback));
  }

  void setup() override;
  /* A plain loop(), not a PollingComponent's update(). ESPHome's scheduler
   * re-arms an interval from the moment the callback ran, which on a 16 ms main
   * loop turns a 23 ms interval into 32 ms and every effect into a 31 fps
   * version of itself. The gate in WledFxController accumulates instead, so the
   * average rate is the one that was asked for. */
  void loop() override;
  void dump_config() override;
  // Runs after the display driver, which needs to be up before get_width() works.
  float get_setup_priority() const override { return setup_priority::LATE; }

 protected:
  /* --- where the frame goes -------------------------------------------------
   *
   * The display front end pushes it to a display::Display. WledFxLvgl
   * (wled_fx_lvgl.h) writes it into an LVGL canvas instead and overrides
   * these; everything else, the frame clock, the lifecycle, the controls and
   * the profiler, is this class's for both.
   *
   * size_output_() sets width_ and height_ before the engine is sized from
   * them, attach_output_() then makes frame_ point at somewhere to write the
   * frame. Either returning false fails setup(). */
  virtual bool size_output_();
  virtual bool attach_output_();
  // False skips the frame entirely: nothing rendered, nothing written.
  virtual bool output_visible_() { return true; }
  // Converts the rendered canvas through output_lut_ and hands it on.
  virtual void write_frame_();
  /* Converts the canvas through `lut` into wherever this front end's frame
   * goes and returns the sum of the channels it wrote (canvas_to_rgb565()). */
  virtual uint32_t convert_frame_(const uint8_t *lut);
  /* convert_frame_() through output_lut_, then once more scaled down when the
   * frame is over max_power. Records both sums. */
  void convert_capped_();
  void clear_power_() {
    this->power_sum_ = 0;
    this->power_demand_sum_ = 0;
  }
  float share_of_white_(uint32_t sum) const {
    const uint32_t full = full_white_sum(this->width_, this->height_);
    return full == 0 ? 0.0f : static_cast<float>(sum) / static_cast<float>(full);
  }
  // The master output going off (true) or coming back on (false).
  virtual void blank_output_(bool blank);
  // Runs in start(), after the loop is enabled and before the callbacks.
  virtual void on_started_() {}
  // Runs in stop(), after the loop is parked and before the callbacks.
  virtual void on_stopped_() {}

  // A one-shot needs setup() to have run; a stopped front end is started for it.
  bool one_shot_ready_() const override { return this->frame_ != nullptr; }
  void one_shot_began_() override;
  void one_shot_finished_() override;

  // Blits the frame buffer and flips the display's own buffer.
  void push_frame_();
  /* Folds the master brightness into the gamma table, so the per-pixel loop is
   * three lookups and nothing else whatever the brightness is. Called from
   * loop() when the brightness has moved, which is a slider, not a frame. */
  void rebuild_output_lut_();

  /* --- the main loop, and why the frame gate is not enough ------------------
   *
   * The frame gate renders when the deadline has passed, but it can only be
   * asked once a loop tick, and ESPHome runs its component phase at most every
   * `loop_interval_`, 16 ms by default (esphome/core/application.h). A 23 ms
   * deadline against a 16 ms tick is meant to alternate one tick and two, an
   * average of 23 ms, and for a cheap effect it does: Solid measured 43.1 fps
   * on the M-1.
   *
   * It stops working as soon as a rendered tick runs long. ESPHome times the
   * next tick from the start of the last one, so a tick that took 19 ms is
   * followed by the next at 16 ms after it began, which is 3 ms of waiting, and
   * then the one after that is a further 16 ms away. The 23 ms deadline lands
   * in that gap and the frame is 35 ms late instead of 23. That is the shape of
   * the measured median: 34.6 fps, about 29 ms, on effects whose own work is
   * nowhere near 29 ms.
   *
   * Asking for a shorter tick fixes the quantisation rather than the work: with
   * a tick well inside the frame period the gate lands within one tick of every
   * deadline and the long run average is the period that was configured. The
   * frame gate still accumulates, so nothing renders faster than it was asked
   * to; the shorter tick only stops it rendering slower.
   *
   * A third of the frame period, floored at 4 ms, and never longer than what
   * the application already has, so this can lower the interval and never raise
   * it: whatever else is in the firmware keeps at least the responsiveness it
   * had. The cost is that every component's loop() is polled more often, which
   * on a mains powered panel is idle time being spent. `loop_interval: never`
   * turns it off.
   *
   * Only while the effect runs: start() calls this and stop() calls
   * restore_loop_interval_(), which puts back the value it replaced, unless
   * something else has changed the interval since, which it then leaves
   * alone. */
  void lower_loop_interval_();
  void restore_loop_interval_();

  // Whether the canvas is the output's own size, the path every frame took
  // before render scale existed.
  bool unscaled_() const { return this->scale_ == 1 && !this->mirror_x_ && !this->mirror_y_; }
  // The canvas the engine renders, from the output size, the scale and the mirror.
  int render_width_() const;
  int render_height_() const;
  // The mirror setting as the YAML spells it, for dump_config().
  const char *mirror_name_() const {
    if (this->mirror_x_)
      return this->mirror_y_ ? "both" : "x";
    return this->mirror_y_ ? "y" : "none";
  }
  /* The canvas into RGB565 words through `lut`, `stride` words a row, with
   * the crossfade and the dither, enlarged and mirrored when either is on.
   * Returns the channel sum over the whole output, as canvas_to_rgb565()
   * does. The display front end and the LVGL layer both convert through it. */
  uint32_t convert_rgb565_(const uint8_t *lut, uint16_t *out, size_t stride);

  // Bytes in one frame: three a pixel for RGB888, two for RGB565.
  size_t frame_bytes_() const {
    return static_cast<size_t>(this->width_) * this->height_ * (this->output_format_ == OutputFormat::RGB565 ? 2 : 3);
  }

  display::Display *display_{nullptr};
#ifdef WLED_FX_ADDRESSABLE_LIGHT
  /* Builds light_map_ from the display's rotation and pixel_mapper. False
   * leaves the ordinary display path in place. */
  bool build_light_map_();
  // The frame into the light through light_map_, then schedule_show().
  void push_to_light_();
  addressable_light::AddressableLightDisplay *light_display_{nullptr};
  std::function<int(int, int)> light_mapper_;
  /* The LED each frame pixel lands on, row by row as the frame is laid out,
   * or NO_LED for a pixel the display would have dropped. Two bytes an LED,
   * built once in setup(). */
  static constexpr uint16_t NO_LED = 0xFFFF;
  uint16_t *light_map_{nullptr};
#endif
  // The finished frame in output_format_, packed with no stride.
  uint8_t *frame_{nullptr};
  int width_{0};
  int height_{0};
  uint8_t scale_{1};
  bool mirror_x_{false};
  bool mirror_y_{false};
  OutputFormat output_format_{OutputFormat::RGB888};
  bool dither_{false};
  /* WLED's show() stage, on by default there and on by default here. See the
   * `gamma_correct` option in README.md: a display that applies a curve of its
   * own wants this at 1.0 instead, and the hub75 driver is exactly that case
   * until its own `gamma_correct` is set to LINEAR. */
  float gamma_{2.2f};
  /* Gamma alone, kept so the combined table can be rebuilt without pow().
   * Allocated by setup() (PSRAM first) and only when gamma_ is not 1.0; null
   * is the identity, so a display with a curve of its own keeps the 256 bytes.
   * Read once per rebuild of output_lut_, never per pixel. */
  uint8_t *gamma_lut_{nullptr};
  // Gamma, the master brightness, then the cap: what the frame is built from.
  uint8_t output_lut_[256]{};
  // The brightness output_lut_ was built for. 256 is "rebuild it".
  uint16_t output_lut_brightness_{256};
  uint8_t max_brightness_{255};
  // The last frame's channel sum as it went out, and before the cap.
  uint32_t power_sum_{0};
  uint32_t power_demand_sum_{0};
  float max_power_{1.0f};
  // Sums of power_sum_ and frames since take_power_average() last ran.
  uint64_t power_acc_{0};
  uint32_t power_frames_{0};
  // True when the frame buffer landed in internal RAM. dump_config prints it.
  bool frame_internal_{false};
  // The main loop interval to ask for, or 0 for "leave it alone".
  uint32_t loop_interval_{0};
  // What lower_loop_interval_() replaced, or 0 when it changed nothing.
  uint32_t saved_loop_interval_{0};
  std::vector<std::function<void(bool)>> running_callbacks_;
  bool autostart_{true};
  bool running_{false};
  // True while running only because a one-shot started it; its end stops it.
  bool started_for_one_shot_{false};
  // True once the all-black frame that the output being off asks for has been
  // pushed, so a blanked panel costs nothing per frame.
  bool blanked_{false};
};
#endif  // USE_DISPLAY

}  // namespace wled_fx
}  // namespace esphome

/* The LVGL layer, in a build that has LVGL. Here so that a lambda that names
 * one, and api.h below, see it through the same include as everything else. */
#include "wled_fx_lvgl.h"

/* The stated surface, so that every lambda and component that can see the
 * classes above can also see api.h without an `includes:` of its own. Last,
 * because api.h is written against those classes. */
#include "api.h"
