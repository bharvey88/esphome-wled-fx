#pragma once

/* Derived from WLED 16.0.1 wled00/FX.h (class Segment), wled00/FX_fcn.cpp and
 * wled00/FX_2Dfcn.cpp.
 * Copyright (c) 2016 Harm Aldick, Segment class (c) 2022 Blaz Kristan (@blazoncek),
 * FX_2Dfcn.cpp (c) 2022 Blaz Kristan (https://blaz.at/home), parts of it adapted
 * from WLED Sound Reactive,
 * (c) 2016-present Christian Schwinne and individual WLED contributors.
 * Licensed under the EUPL v. 1.2 or later, distributed here under GPLv3 per the
 * EUPL Article 5 compatibility clause.
 *
 * This is the whole surface an effect sees. Effect porters should never need to
 * change this file: if something an effect needs is missing, that is a bug in this
 * header, not something to work around in the effect. See PORTING.md.
 */

#include <cstdint>

#include "wf_audio.h"
#include "wf_canvas.h"
#include "wf_color.h"
#include "wf_font.h"
#include "wf_math.h"
#include "wf_palettes.h"
#include "wf_platform.h"

namespace esphome {
namespace wled_fx {

// How a 1D effect is laid out on a 2D canvas. Same numbering as WLED's
// mapping1D2D_t so the metadata key m12 carries over unchanged.
enum Mapping1D2D : uint8_t {
  M12_PIXELS = 0,
  M12_P_BAR = 1,
  M12_P_ARC = 2,
  M12_P_CORNER = 3,
  M12_S_PINWHEEL = 4,
};

// WLED's nominal frame period at its default WLED_FPS of 42.
inline constexpr uint32_t FRAMETIME = 1000 / 42;

// WLED FX.h's FRAMETIME_FIXED, the frame period at WLED_FPS regardless of what the
// strip is actually managing. Effects that rate limit themselves against a fixed
// period use this rather than FRAMETIME.
inline constexpr uint32_t FRAMETIME_FIXED = 1000 / 42;

// WLED const.h: the number of colour slots a segment carries.
inline constexpr unsigned NUM_COLORS = 3;

/* WLED's effect data budget, FX.h:82-101, reproduced per platform rather than
 * flattened to one number.
 *
 * MAX_NUM_SEGMENTS is how many segments a WLED build *could* have, not how many
 * are running. Effects ask both questions and they are different questions: an
 * effect that wants a bigger scratch block asks "am I one of only a few segments
 * out of the many this build allows?" and doubles its budget twice when it is.
 * Collapsing MAX_NUM_SEGMENTS to 1 turns `segs <= (MAX_NUM_SEGMENTS / 2)` into
 * `1 <= 0`, which is false, and the effect silently keeps the undoubled budget.
 * Fireworks Starburst lost three quarters of its stars that way.
 *
 * So the two upstream constants are kept as constants, and
 * strip_active_segments_num() is the one that is 1 here. With one segment both
 * doublings always fire, giving FAIR_DATA_PER_SEG * 4:
 *
 *   ESP32-S3 or ESP32 with PSRAM   64 segments, 64k  -> FAIR 1024 -> 4096 bytes
 *   ESP32 or ESP32-S3, no PSRAM    32 segments, 64k  -> FAIR 2048 -> 8192 bytes
 *   ESP32-S2                       32 segments, 20k  -> FAIR  640 -> 2560 bytes
 *
 * The no-PSRAM board getting the larger budget looks backwards and is upstream's
 * behaviour: the budget is a fair *share*, and a board that allows twice as many
 * segments shares it twice as many ways. It is not a licence to use more heap
 * than the board has, which is why allocate_data() enforces MAX_SEGMENT_DATA on
 * exactly the builds upstream enforces it on, the ones without PSRAM.
 *
 * The host builds, the simulator and the ESPHome host platform take the PSRAM
 * profile: both stand in for the reference hardware, an ESP32-S3 with PSRAM, and
 * a comparison against it is only meaningful if both sides size their scratch
 * the same way. */
/* The ladder is upstream's, in upstream's order, which matters: the S2 test
 * comes before the PSRAM test, so an S2 with PSRAM still gets 32 segments and
 * 20 KB. Testing PSRAM first, which this did until round 2, gave an S2 with
 * PSRAM twice the segments and three times the budget of the board upstream
 * singles out as short of RAM.
 *
 * The spellings are ESPHome's, because upstream's are not defined in an ESPHome
 * build: `CONFIG_IDF_TARGET_ESP32S2` lives in sdkconfig.h, which nothing here
 * includes and which ESP-IDF does not force-include, so the branch that named
 * it could never be taken. `USE_ESP32_VARIANT_ESP32S2` is a real -D on the
 * compiler command line (esp32/__init__.py emits it for every variant).
 *
 * WLED_FX_ESP8266 cannot be set today: the Python schema refuses the platform,
 * because nothing here has ever been built or run on one. The branch is kept so
 * the table is upstream's whole table and so the effect bodies that already
 * branch on ESP8266 have a budget that matches them if that ever changes. */
#if WLED_FX_ESP8266
inline constexpr unsigned MAX_NUM_SEGMENTS = 16;
inline constexpr unsigned MAX_SEGMENT_DATA = 6 * 1024;
inline constexpr bool SEGMENT_DATA_IS_CAPPED = true;
#elif WLED_FX_ESP32S2
inline constexpr unsigned MAX_NUM_SEGMENTS = 32;
inline constexpr unsigned MAX_SEGMENT_DATA = 20 * 1024;
inline constexpr bool SEGMENT_DATA_IS_CAPPED = true;
#elif WLED_FX_PSRAM
inline constexpr unsigned MAX_NUM_SEGMENTS = 64;
inline constexpr unsigned MAX_SEGMENT_DATA = 64 * 1024;
inline constexpr bool SEGMENT_DATA_IS_CAPPED = false;
#else
inline constexpr unsigned MAX_NUM_SEGMENTS = 32;
inline constexpr unsigned MAX_SEGMENT_DATA = 64 * 1024;
inline constexpr bool SEGMENT_DATA_IS_CAPPED = true;
#endif

// What the build actually took, for dump_config. A user whose board has PSRAM
// and whose YAML has no `psram:` block gets the no-PSRAM profile and twice the
// particle counts of a WLED device, and this is where that is visible.
inline constexpr const char *segment_data_profile() {
#if WLED_FX_ESP8266
  return "ESP8266";
#elif WLED_FX_ESP32S2
  return "ESP32-S2";
#elif WLED_FX_PSRAM
  return "PSRAM";
#else
  return "no PSRAM";
#endif
}

// WLED FX.h:101. The share of the budget one segment out of many may claim, which
// effects use as an upper bound on how many particles, balls or sparks they size.
inline constexpr unsigned FAIR_DATA_PER_SEG = MAX_SEGMENT_DATA / MAX_NUM_SEGMENTS;

/* WLED FX.h:937 and FX_fcn.cpp:1846. `getMaxSegments()` is a build constant;
 * `getActiveSegmentsNum()` counts what is running, and here that is always the one
 * canvas. Effect bodies call these exactly as upstream does. */
inline constexpr unsigned strip_max_segments() { return MAX_NUM_SEGMENTS; }
inline constexpr unsigned strip_active_segments_num() { return 1; }

class Segment {
 public:
  // --- user controls, names and ranges as in WLED ------------------------------
  uint8_t speed{128};
  uint8_t intensity{128};
  uint8_t custom1{128};
  uint8_t custom2{128};
  uint8_t custom3{16};  // 0 to 31
  bool check1{false};
  bool check2{false};
  bool check3{false};
  uint8_t palette{0};
  /* What palette 0 renders as, which on WLED depends on the effect: the palette
   * its metadata declares, or Party when it declares none. WLED's
   * `_default_palette` (FX.h:474, set in setMode at FX_fcn.cpp:619 and read in
   * loadPalette at FX_fcn.cpp:234), initialised to 6 as upstream does at
   * FX.h:594. It is not a control: nothing the user sets writes here, the
   * effect change does. */
  uint8_t default_palette{6};
  // WLED's DEFAULT_COLOR, FX.h line 45. It is 0xFFA000, an amber with 160 of
  // green; 0xFFAA00, with 170, is a different amber and is what this was until
  // a capture of a real device showed the hue was off on every effect that
  // paints the primary colour.
  uint32_t colors[3]{0xFFA000, 0x000000, 0x000000};
  uint8_t map1d2d{M12_PIXELS};
  uint8_t sound_sim{0};
  // 0 wrap when moving, 1 always wrap, 2 never wrap, 3 no interpolation
  uint8_t palette_blend{0};

  // --- runtime scratch, zeroed when the effect changes --------------------------
  uint32_t step{0};
  uint32_t call{0};
  uint16_t aux0{0};
  uint16_t aux1{0};
  uint8_t *data{nullptr};

  // Frame timestamp in milliseconds. Every effect in a frame sees the same value.
  uint32_t now{0};
  /* The same instant in microseconds, for the handful of upstream effects that
   * call micros() for sub-millisecond pacing. Derived from `now`, so it steps in
   * 1000 microsecond jumps and the host simulator stays reproducible.
   *
   * 32 bits of microseconds wraps every 71.6 minutes, exactly as upstream's
   * micros() does on an ESP32. All seven effects that read this divide it down
   * to a counter and compare the counter to the previous frame's; none of them
   * subtracts two timestamps. A wrap therefore costs one glitched frame every
   * 71.6 minutes and nothing else, which is upstream's behaviour too. */
  uint32_t now_us{0};

  // Text for the text effects. Never null; empty string when unset.
  const char *text{""};

  ~Segment();

  // Binds the canvas and allocates the one row of scratch that move_x / move_y
  // need. Call once at setup, after the canvas is allocated.
  bool set_canvas(Canvas *canvas);
  Canvas *canvas() const { return this->canvas_; }

  // Called once per frame before the effect function. Resolves the palette.
  void begin_draw(const CRGBPalette16 &random_palette);

  // Zeroes the runtime scratch and frees the effect data. Call on effect change.
  void reset();

  /* --- geometry ---------------------------------------------------------------
   *
   * All five read members rather than the canvas, and all five are inline.
   *
   * They are the hottest code in the component. A 2D effect calls
   * set_pixel_color_xy() once a pixel, that calls is_active(), width(), height()
   * and then width() again inside the raw setter, and an effect running through
   * the 1D to 2D mapping calls length(), is_2d(), width() and height() again on
   * top of that. Through the canvas pointer, each of those was a null test and
   * two loads, so a single pixel of Fire 2012 was a dozen redundant loads behind
   * two out-of-line calls, 4096 times a frame, at -Os. WLED caches the same
   * figures on the segment for the same reason.
   *
   * The cache is filled by set_canvas(). Nothing else can change it: the canvas
   * is allocated once at setup and never resized while an effect is running,
   * which is the contract wf_canvas.h already states and what lets the effect
   * bodies keep WLED's lossless read-back. */
  uint16_t width() const { return this->vw_; }
  uint16_t height() const { return this->vh_; }
  bool is_2d() const { return this->is_2d_; }
  // Raw pixel count of the canvas, what the fade and blur helpers walk.
  size_t raw_length() const { return this->raw_len_; }
  bool is_active() const { return this->canvas_pixels_ != nullptr; }

  /* Virtual 1D length, which depends on the 1D-to-2D mapping. WLED's SEGLEN.
   * Inline, and reading the cached geometry, because a 1D effect evaluates it
   * once per loop iteration and again inside every set_pixel_color(). The
   * switch stays live rather than being cached with the rest: map1d2d is a
   * plain public field that an effect is entitled to read, and caching it would
   * be the one piece of this that could go stale mid frame. */
  unsigned length() const {
    if (this->vw_ == 0)
      return 0;
    if (!this->is_2d_)
      return this->raw_len_;
    switch (this->map1d2d) {
      case M12_P_BAR:
        return this->vh_;
      case M12_P_CORNER:
        return this->vw_ > this->vh_ ? this->vw_ : this->vh_;
      case M12_P_ARC:
        return arc_length(this->vw_, this->vh_);
      case M12_S_PINWHEEL:
        return pinwheel_length(this->vw_, this->vh_);
      default:
        return this->raw_len_;
    }
  }

  // WLED's nrOfVStrips() / indexToVStrip(). In M12_P_BAR a 1D effect is run once
  // per matrix column, with the column number packed into the high half of the index.
  unsigned nr_of_v_strips() const { return (this->is_2d() && this->map1d2d == M12_P_BAR) ? this->width() : 1; }
  static int index_to_v_strip(int i, int n) { return i | (static_cast<int>(n + 1) << 16); }

  // WLED's getPinwheelLength(). A multiple of 8, which stops the rays overdrawing.
  static int pinwheel_length(int vw, int vh) { return ((vw > vh ? vw : vh) + 15) & ~7; }

  // The number of rings in the arc mapping: the diagonal, rounded to nearest. The
  // particle system must size its buffer with this too. Out of line because length()
  // is inlined into most 1D effects.
  static unsigned arc_length(unsigned vw, unsigned vh);

  // --- colour and palette --------------------------------------------------------
  uint32_t color(unsigned i) const { return this->colors[i < 3 ? i : 0]; }
  const CRGBPalette16 &palette_ref() const { return this->current_palette_; }
  bool palette_solid_wrap() const { return this->palette_blend == 1 || this->palette_blend == 3; }
  bool palette_moving_wrap() const {
    return !(this->palette_blend == 2 || (this->palette_blend == 0 && this->speed == 0));
  }
  uint32_t color_from_palette(uint16_t i, bool mapping, bool moving, uint8_t mcol, uint8_t pbri = 255) const;
  uint32_t color_wheel(uint8_t pos) const;

  // --- audio ----------------------------------------------------------------------
  // WLED's getAudioData(). Returns the attached source's latest analysis, or the
  // simulated sound when nothing is attached, so audio effects always animate.
  // Non-const because a few effects write max_vol and bin_num back from their own
  // sliders, exactly as upstream does through the um_data pointers.
  AudioData &audio() const { return audio_data(this->sound_sim, this->now); }

  /* WLED's `UsermodManager::getUMData(&um_data, USERMOD_ID_AUDIOREACTIVE)`. A
   * handful of effects test that call not to obtain the data, which audio()
   * already gives them, but to ask "is a real microphone feeding me?", and run a
   * different animation when the answer is no. `audio()` never says no: it falls
   * back to simulateSound() so every audio effect animates with nothing attached.
   * This is the one place that distinction is made, so those effects keep
   * upstream's two branches. */
  bool has_real_audio() const {
    const AudioSource *src = audio_source();
    return src != nullptr && src->has_data();
  }

  /* --- effect scratch data --------------------------------------------------
   *
   * Allocated on effect start only, never per frame. Zero filled. A repeat call
   * with the same length is a no-op, matching WLED.
   *
   * Unlike WLED this block grows and is then reused: changing the effect marks
   * it stale rather than freeing it, and the next effect gets the same memory
   * zeroed, reallocating only when it needs more. WLED frees and reallocates on
   * every effect change, which on an ESP32 with no PSRAM and a long uptime is a
   * fragmentation source: the blocks are tens of kilobytes and every size is
   * different. Keeping the high water mark trades a little idle RAM, bounded by
   * the largest effect the device can run at all, for never fragmenting the
   * heap after setup. See PORTING.md.
   *
   * deallocate_data() is still a real free, because the particle system uses it
   * to make `data` null when there is no valid system in it. */
  bool allocate_data(size_t len);
  void deallocate_data();
  // The length the running effect asked for, not the capacity held.
  size_t data_size() const { return this->data_len_; }

  // --- raw pixel access ----------------------------------------------------------
  // No mapping, no bounds check. The fade, blur and move helpers use these.
  void set_pixel_color_raw(unsigned i, uint32_t c) const { this->canvas_pixels_[i] = c; }
  uint32_t get_pixel_color_raw(unsigned i) const { return this->canvas_pixels_[i]; }
  void set_pixel_color_xy_raw(unsigned x, unsigned y, uint32_t c) const {
    this->canvas_pixels_[x + y * this->vw_] = c;
  }
  uint32_t get_pixel_color_xy_raw(unsigned x, unsigned y) const { return this->canvas_pixels_[x + y * this->vw_]; }

  // --- 1D pixel access -----------------------------------------------------------
  void set_pixel_color(int n, uint32_t c) const;
  void set_pixel_color(unsigned n, uint32_t c) const { this->set_pixel_color(static_cast<int>(n), c); }
  void set_pixel_color(int n, uint8_t r, uint8_t g, uint8_t b, uint8_t w = 0) const {
    this->set_pixel_color(n, RGBW32(r, g, b, w));
  }
  void set_pixel_color(int n, CRGB c) const { this->set_pixel_color(n, RGBW32(c.r, c.g, c.b, 0)); }
  uint32_t get_pixel_color(int i) const;
  void blend_pixel_color(int n, uint32_t color, uint8_t blend) const {
    this->set_pixel_color(n, color_blend(this->get_pixel_color(n), color, blend));
  }
  void blend_pixel_color(int n, CRGB c, uint8_t blend) const {
    this->blend_pixel_color(n, RGBW32(c.r, c.g, c.b, 0), blend);
  }
  void add_pixel_color(int n, uint32_t color, bool preserve_cr = true) const {
    this->set_pixel_color(n, color_add(this->get_pixel_color(n), color, preserve_cr));
  }
  void add_pixel_color(int n, uint8_t r, uint8_t g, uint8_t b, uint8_t w = 0, bool preserve_cr = true) const {
    this->add_pixel_color(n, RGBW32(r, g, b, w), preserve_cr);
  }
  void add_pixel_color(int n, CRGB c, bool preserve_cr = true) const {
    this->add_pixel_color(n, RGBW32(c.r, c.g, c.b, 0), preserve_cr);
  }
  void fade_pixel_color(int n, uint8_t fade) const {
    this->set_pixel_color(n, color_fade(this->get_pixel_color(n), fade, true));
  }

  /* --- 2D pixel access -----------------------------------------------------
   *
   * The bounds checked pair is inline. They are three member loads, a compare
   * and a store now that the geometry is cached, which is less code at the
   * call site than the call itself, and they are the single most called pair
   * of functions in the component: every 2D effect, every particle renderer
   * and every one of the 1D to 2D mappings goes through them once a pixel. */
  void set_pixel_color_xy(int x, int y, uint32_t c) const {
    if (static_cast<unsigned>(x) >= this->vw_ || static_cast<unsigned>(y) >= this->vh_)
      return;
    this->canvas_pixels_[static_cast<unsigned>(x) + static_cast<unsigned>(y) * this->vw_] = c;
  }
  void set_pixel_color_xy(unsigned x, unsigned y, uint32_t c) const {
    this->set_pixel_color_xy(static_cast<int>(x), static_cast<int>(y), c);
  }
  void set_pixel_color_xy(int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t w = 0) const {
    this->set_pixel_color_xy(x, y, RGBW32(r, g, b, w));
  }
  void set_pixel_color_xy(int x, int y, CRGB c) const { this->set_pixel_color_xy(x, y, RGBW32(c.r, c.g, c.b, 0)); }
  /* No is_active() test in either: an inactive segment has vw_ and vh_ at zero,
   * so the unsigned compare already rejects every coordinate, negative ones
   * included, and the pixel pointer is never followed. */
  uint32_t get_pixel_color_xy(int x, int y) const {
    if (static_cast<unsigned>(x) >= this->vw_ || static_cast<unsigned>(y) >= this->vh_)
      return 0;
    return this->canvas_pixels_[static_cast<unsigned>(x) + static_cast<unsigned>(y) * this->vw_];
  }
  void blend_pixel_color_xy(int x, int y, uint32_t color, uint8_t blend) const {
    this->set_pixel_color_xy(x, y, color_blend(this->get_pixel_color_xy(x, y), color, blend));
  }
  void blend_pixel_color_xy(int x, int y, CRGB c, uint8_t blend) const {
    this->blend_pixel_color_xy(x, y, RGBW32(c.r, c.g, c.b, 0), blend);
  }
  void add_pixel_color_xy(int x, int y, uint32_t color, bool preserve_cr = true) const {
    this->set_pixel_color_xy(x, y, color_add(this->get_pixel_color_xy(x, y), color, preserve_cr));
  }
  void add_pixel_color_xy(int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t w = 0, bool preserve_cr = true) const {
    this->add_pixel_color_xy(x, y, RGBW32(r, g, b, w), preserve_cr);
  }
  void add_pixel_color_xy(int x, int y, CRGB c, bool preserve_cr = true) const {
    this->add_pixel_color_xy(x, y, RGBW32(c.r, c.g, c.b, 0), preserve_cr);
  }
  void fade_pixel_color_xy(int x, int y, uint8_t fade) const {
    this->set_pixel_color_xy(x, y, color_fade(this->get_pixel_color_xy(x, y), fade, true));
  }

  // --- whole canvas operations -----------------------------------------------------
  void fill(uint32_t c) const;
  void fill_solid(CRGB c) const { this->fill(RGBW32(c.r, c.g, c.b, 0)); }
  void clear() const { this->fill(BLACK); }
  void fade_out(uint8_t rate) const;
  void fade_to_secondary_by(uint8_t fade_by) const;
  void fade_to_black_by(uint8_t fade_by) const;
  void blur(uint8_t blur_amount, bool smear = false) const;
  void blur2d(uint8_t blur_x, uint8_t blur_y, bool smear = false) const;
  void blur_rows(uint8_t blur_amount, bool smear = false) const { this->blur2d(blur_amount, 0, smear); }
  void blur_cols(uint8_t blur_amount, bool smear = false) const { this->blur2d(0, blur_amount, smear); }
  void move_x(int delta, bool wrap = false) const;
  void move_y(int delta, bool wrap = false) const;
  void move(unsigned dir, unsigned delta, bool wrap = false) const;

  // --- 2D drawing ------------------------------------------------------------------
  void draw_circle(int cx, int cy, uint8_t radius, uint32_t c, bool soft = false) const;
  void draw_circle(int cx, int cy, uint8_t radius, CRGB c, bool soft = false) const {
    this->draw_circle(cx, cy, radius, RGBW32(c.r, c.g, c.b, 0), soft);
  }
  void fill_circle(int cx, int cy, uint8_t radius, uint32_t c, bool soft = false) const;
  void fill_circle(int cx, int cy, uint8_t radius, CRGB c, bool soft = false) const {
    this->fill_circle(cx, cy, radius, RGBW32(c.r, c.g, c.b, 0), soft);
  }
  void draw_line(int x0, int y0, int x1, int y1, uint32_t c, bool soft = false) const;
  void draw_line(int x0, int y0, int x1, int y1, CRGB c, bool soft = false) const {
    this->draw_line(x0, y0, x1, y1, RGBW32(c.r, c.g, c.b, 0), soft);
  }
  void wu_pixel(uint32_t x, uint32_t y, CRGB c) const;

  // Draws one glyph. rotate is -2 or +2 for upside down, -1 for 90 degrees
  // clockwise, 0 for upright, +1 for 90 degrees counterclockwise. col2 different
  // from col1 paints a vertical gradient between the two, as WLED does.
  void draw_character(const Font &font, uint8_t chr, int x, int y, uint32_t col1, uint32_t col2,
                      int8_t rotate = 0) const;

 protected:
  // WLED's setPinwheelParameters(). Fills the start point and the sine and cosine
  // steps for two consecutive rays, all in 14 bit fixed point.
  void pinwheel_parameters_(int i, int vw, int vh, int &startx, int &starty, int *cos_val, int *sin_val,
                            bool get_pixel = false) const;

  Canvas *canvas_{nullptr};
  /* The canvas geometry, copied out of it by set_canvas(). See the note on
   * width() above for why these exist. canvas_pixels_ doubles as the
   * "is there a canvas" flag, so is_active() is one load. */
  uint32_t *canvas_pixels_{nullptr};
  uint16_t vw_{0};
  uint16_t vh_{0};
  bool is_2d_{false};
  uint32_t raw_len_{0};
  CRGBPalette16 current_palette_{};
  size_t data_len_{0};  // what the running effect asked for
  size_t data_cap_{0};  // what is actually allocated, never smaller
  uint32_t *scratch_{nullptr};  // one row or column, for move_x / move_y
  // Bresenham coordinates for the two rays of the pinwheel mapping. Upstream puts
  // these on the stack as variable length arrays, which this port does not allow,
  // so they are allocated once with the canvas: 2 lines x (max(w, h) + 2) points
  // x 2 coordinates.
  uint16_t *pinwheel_coords_{nullptr};
  unsigned pinwheel_max_line_{0};
  // The two previously drawn ray numbers, so adjacent rays do not double draw.
  mutable int prev_rays_[2]{0x7FFFFFFF, 0x7FFFFFFF};
};

}  // namespace wled_fx
}  // namespace esphome
