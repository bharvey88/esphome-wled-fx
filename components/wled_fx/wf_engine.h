#pragma once

/* Ties the canvas, the segment, the registry and the shared random palette
 * together. Both front ends and the host simulator drive the engine through this
 * one class; nothing else needs to know how an effect is invoked.
 *
 * Loading an effect's defaults follows WLED's Segment::setMode(). See wf_segment.h
 * for the WLED attribution and licence notice. */

#include <cstdint>
#include <memory>

#include "wf_canvas.h"
#include "wf_registry.h"
#include "wf_segment.h"

namespace esphome {
namespace wled_fx {

// Which segment fields the user pinned in YAML or at runtime. Anything not pinned
// is refilled from the effect's own metadata defaults when the effect changes.
enum ControlOverride : uint16_t {
  OVERRIDE_SPEED = 1 << 0,
  OVERRIDE_INTENSITY = 1 << 1,
  OVERRIDE_CUSTOM1 = 1 << 2,
  OVERRIDE_CUSTOM2 = 1 << 3,
  OVERRIDE_CUSTOM3 = 1 << 4,
  OVERRIDE_CHECK1 = 1 << 5,
  OVERRIDE_CHECK2 = 1 << 6,
  OVERRIDE_CHECK3 = 1 << 7,
  OVERRIDE_PALETTE = 1 << 8,
};

/* A few seconds of one effect, after which whatever ran before comes back:
 * Engine::play_once() takes one of these. Plain data, copied in, so starting
 * one allocates nothing.
 *
 * The effect starts on its own metadata defaults, not on the controls the
 * user pinned for the effect it interrupts, and then takes the values set
 * below. `controls` says which of them were set: OVERRIDE_* bits, the palette
 * included. A palette left unset is the effect's own `pal=`, or the palette
 * already running when the effect names none, as on any effect change. */
struct OneShotRequest {
  size_t effect_index{SIZE_MAX};
  // How long it plays, from its first rendered frame. Required; 0 ends it at once.
  uint32_t duration_ms{0};
  // Linear fades of the whole frame, through the output's brightness table.
  uint32_t fade_in_ms{0};
  uint32_t fade_out_ms{0};
  /* End early once the frame has been lit and then goes dark for
   * ONE_SHOT_DARK_FRAMES frames in a row: a particle burst that has burnt
   * out. Still ends at duration_ms if it never does. */
  bool until_dark{false};
  uint16_t controls{0};
  uint8_t speed{0};
  uint8_t intensity{0};
  uint8_t custom1{0};
  uint8_t custom2{0};
  uint8_t custom3{0};
  bool check1{false};
  bool check2{false};
  bool check3{false};
  uint8_t palette{0};

  // Sets one control (an OVERRIDE_* flag) and marks it given. Checks take 0 or 1.
  void set_control(uint16_t flag, uint8_t value);
};

/* Frames in a row with nothing lit that end an `until_dark` one-shot. One dark
 * frame is not enough: a rocket in PS Fireworks is a single pixel and a burst
 * can go dark for a frame between one spark fading and the next being drawn. */
inline constexpr uint8_t ONE_SHOT_DARK_FRAMES = 3;
/* A pixel counts as dark when no channel is above this. Particle effects fade
 * by scaling, which leaves the odd 1 or 2 behind for a long time; at gamma 2.2
 * anything up to 8 is drawn as 0 on an 8 bit panel anyway. */
inline constexpr uint8_t ONE_SHOT_DARK_LEVEL = 8;

class Engine {
 public:
  /* Allocates the canvas, and the second one a crossfade needs when
   * set_transition_ms() asked for one. Call once from setup(). Returns false
   * on failure. */
  bool init(uint16_t width, uint16_t height);

  // The running effect's canvas and segment. During a crossfade these are the
  // incoming effect's; transition_from() is the outgoing one's canvas.
  Canvas &canvas() { return *this->canvas_; }
  Segment &segment() { return *this->seg_; }

  /* --- crossfades ---------------------------------------------------------------
   *
   * With a transition time above 0, an effect change fades from the old
   * effect to the new one over that time instead of cutting. Both effects
   * render every frame of it, each on its own canvas and segment, and the
   * front end blends the two as it writes the frame out: the old one weighted
   * 256 - transition_mix(), the new one transition_mix(), out of 256.
   *
   * The second canvas and segment are allocated by init(), once, and only when
   * the time was above 0 then: 0, the default, is today's behaviour and
   * allocates nothing. Setting a time after init() on an engine that started
   * at 0 changes nothing until the next init(). A time of 0 after init() cuts
   * again but keeps the canvas.
   *
   * Only set_effect() and set_effect_index() crossfade. A one-shot and the
   * state it puts back cut, since a one-shot has fades of its own. An effect
   * change during a crossfade starts a new one from the effect fading in; the
   * one fading out is dropped. restart_effect() ends one. */
  void set_transition_ms(uint32_t ms) { this->transition_ms_ = ms; }
  uint32_t transition_ms() const { return this->transition_ms_; }
  // Whether init() allocated the second canvas.
  bool can_transition() const { return this->from_canvas_ != nullptr && this->from_canvas_->is_allocated(); }
  bool in_transition() const { return this->from_effect_ != nullptr; }
  /* The outgoing effect's canvas, while in_transition(). Its frame is the one
   * render() last drew, at the same timestamp as canvas(). */
  const Canvas &transition_from() const { return *this->from_canvas_; }
  // The incoming effect's weight, 0 to 256, for the frame render() last drew.
  uint16_t transition_mix() const { return this->transition_mix_; }
  // Ends a crossfade now: the incoming effect alone from the next frame.
  void end_transition() { this->from_effect_ = nullptr; }

  const EffectInfo *effect() const { return this->effect_; }
  // Selects by display name. Returns false and leaves the effect alone when the
  // name is not registered (or was not compiled in).
  bool set_effect(const char *name);
  bool set_effect_index(size_t index);
  size_t effect_index() const { return this->effect_index_; }

  /* Whether a control set from here on sticks across an effect change.
   *
   * True, the default, is WLED's own behaviour and what a control pinned in
   * YAML needs: the value survives every later effect. False makes a control
   * belong to the effect it was set on, so the next effect change refills it
   * from that effect's own metadata defaults. Turning it off does not unpin
   * what is already pinned; clear_override() does that.
   *
   * Nothing in the component changes this by itself. It is here so a front end
   * can offer the choice, because a slider that silently follows you into the
   * next effect leaves that effect in a state its author never meant. */
  void set_sticky_controls(bool sticky) { this->sticky_ = sticky; }

  /* The output's frame period, which "* Random Cycle" needs: upstream sizes
   * its palette blend from the frame time so the new palette lands inside the
   * transition time whatever rate the output runs at. WLED's own FRAMETIME
   * until a front end says otherwise. */
  void set_frame_time(uint16_t ms) { this->frame_time_ = ms > 0 ? ms : 1; }
  bool sticky_controls() const { return this->sticky_; }

  // Setting a control applies it now, and keeps it across effect changes while
  // sticky_controls() is true.
  void set_speed(uint8_t v);
  void set_intensity(uint8_t v);
  void set_custom1(uint8_t v);
  void set_custom2(uint8_t v);
  void set_custom3(uint8_t v);
  void set_check1(bool v);
  void set_check2(bool v);
  void set_check3(bool v);
  void set_palette(uint8_t v);
  bool set_palette_by_name(const char *name);
  void clear_override(uint16_t flag) { this->overrides_ &= ~flag; }
  /* Unpins the controls in `flags` and puts each back to what the running
   * effect starts on, at once: its metadata default, or for the palette its
   * `pal=`, and Default (0) when it names none, which renders as the effect's
   * own default palette. Where a fresh engine that selected this effect would
   * have them. Leaves the rest of the effect's state alone. */
  void reset_control(uint16_t flags);

  void set_primary_color(uint32_t c) { this->seg_->colors[0] = c; }
  void set_secondary_color(uint32_t c) { this->seg_->colors[1] = c; }
  void set_tertiary_color(uint32_t c) { this->seg_->colors[2] = c; }
  void set_text(const char *text) { this->seg_->text = text != nullptr ? text : ""; }

  /* Puts the current effect back to frame zero, the way selecting it again
   * would: the scratch block is kept but marked stale, so the effect reinitialises
   * into it. The light front end calls this when the effect is stopped, so turning
   * the light on starts the animation rather than resuming it mid stride. */
  void restart_effect() {
    this->end_transition();
    this->seg_->reset();
  }

  // Runs one frame at timestamp now (milliseconds).
  void render(uint32_t now);

  /* --- one-shot playback ------------------------------------------------------
   *
   * play_once() saves the running effect, its controls and which of them are
   * pinned, and switches to the request's effect. The clock starts on the
   * first frame rendered after it, so frame 0 of the one-shot is the first one
   * anybody sees. When duration_ms has passed (or the frame has gone dark, for
   * until_dark) the saved effect is selected again, from its frame 0, with
   * every control and pin exactly as it was, and one_shot_ended() turns true
   * once.
   *
   * A second play_once() while one plays replaces it: the new one starts from
   * its own frame 0 and the state saved before the first is the one that comes
   * back. An effect chosen through set_effect() or set_effect_index() while one
   * plays ends it there: the saved controls and pins come back first, and then
   * the chosen effect is selected over them, as if the one-shot had never
   * run. A control set while one plays applies to the one-shot and is gone
   * when the saved state comes back.
   *
   * Returns false, and changes nothing, for an index past the registry. */
  bool play_once(const OneShotRequest &request);
  bool one_shot_active() const { return this->one_shot_active_; }
  // Ends a playing one-shot now and puts the saved state back. Nothing when none plays.
  void end_one_shot();
  /* Advances the one-shot to `now`: ends it when its time is up or its frame
   * has gone dark, and works out the fade level. render() calls it; a front
   * end also calls it on frames it does not render (output off, layer hidden)
   * so a one-shot still ends on time. Calling it twice at one `now` is the
   * same as once. */
  void update_one_shot(uint32_t now);
  /* The fade, 0 to 255, for the frame update_one_shot() last worked out: 255
   * with no one-shot playing. The front ends fold it into the master
   * brightness, so the output table is rebuilt only on frames where it moves. */
  uint8_t one_shot_level() const { return this->one_shot_level_; }
  // True once after a one-shot ended, whatever ended it; reading it clears it.
  bool take_one_shot_ended() {
    const bool ended = this->one_shot_ended_;
    this->one_shot_ended_ = false;
    return ended;
  }

 protected:
  // Selects the effect without touching a one-shot.
  void select_effect_(size_t index);
  // Puts the controls, pins and the effect saved by play_once() back.
  void restore_saved_();
  // After a one-shot frame is drawn: is any pixel lit?
  void note_one_shot_frame_();

  void apply_effect_defaults_();
  // Records or clears the override for one control, according to sticky_.
  void note_override_(uint16_t flag) {
    if (this->sticky_)
      this->overrides_ |= flag;
    else
      this->overrides_ &= ~flag;
  }

  /* Starts a crossfade from the running effect, when one can run: swaps to
   * the other canvas and segment and carries the user's settings over. The
   * caller then selects the new effect into it. */
  void begin_transition_();
  // Advances a crossfade to `now`, ending it when its time is up.
  void update_transition_(uint32_t now);

  /* Two of each for a crossfade. The second pair is made by the first init()
   * with transition_ms() above 0 and kept, so a build without crossfades
   * keeps its 168 bytes of internal RAM (a Segment is 152). The pointers are
   * the running effect's, and the other pair, which is the outgoing effect's
   * during a crossfade; from_ are null until the second pair exists. The two
   * swap at each crossfade, so either can be the running one. */
  struct Pair {
    Canvas canvas;
    Segment seg;
  };
  Canvas first_canvas_;
  Segment first_seg_;
  std::unique_ptr<Pair> second_;
  Canvas *canvas_{&first_canvas_};
  Segment *seg_{&first_seg_};
  Canvas *from_canvas_{nullptr};
  Segment *from_seg_{nullptr};
  const EffectInfo *from_effect_{nullptr};
  uint32_t transition_ms_{0};
  uint32_t transition_start_{0};
  bool transition_started_{false};
  uint16_t transition_mix_{256};
  /* Frees a block platform_alloc() made for one object, after its destructor. */
  struct PlatformDelete {
    template<typename T> void operator()(T *ptr) const {
      if (ptr == nullptr)
        return;
      ptr->~T();
      platform_free(ptr);
    }
  };
  /* The random palette's two tables, 108 bytes, made by init() (PSRAM first)
   * rather than held in the component: stepped once a frame and copied from
   * once per palette load, never read per pixel. Null until init(). */
  std::unique_ptr<RandomPalette, PlatformDelete> random_palette_;
  const EffectInfo *effect_{nullptr};
  size_t effect_index_{0};
  uint16_t overrides_{0};
  uint16_t frame_time_{23};
  bool sticky_{true};

  // What play_once() replaced, put back when the one-shot ends.
  struct SavedState {
    size_t effect_index{0};
    uint16_t overrides{0};
    uint8_t speed{0};
    uint8_t intensity{0};
    uint8_t custom1{0};
    uint8_t custom2{0};
    uint8_t custom3{0};
    bool check1{false};
    bool check2{false};
    bool check3{false};
    uint8_t palette{0};
    uint8_t sound_sim{0};
  };
  /* The request playing and what it replaced, 48 bytes, made by init() (PSRAM
   * first) rather than held in the component. Null until init(), and
   * play_once() refuses until then. */
  struct OneShotState {
    OneShotRequest request{};
    SavedState saved{};
  };
  std::unique_ptr<OneShotState, PlatformDelete> one_shot_state_;
  uint32_t one_shot_start_{0};
  bool one_shot_active_{false};
  bool one_shot_started_{false};  // its first frame has been rendered
  bool one_shot_ended_{false};
  bool one_shot_lit_{false};      // a pixel has been lit since it started
  uint8_t one_shot_dark_frames_{0};
  uint8_t one_shot_level_{255};
};

}  // namespace wled_fx
}  // namespace esphome
