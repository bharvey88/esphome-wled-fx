#pragma once

/* The stated C++ surface of wled_fx: what another component, or a lambda in a
 * configuration, may call and keep calling across minor releases.
 *
 * Everything in esphome::wled_fx::api is covered by the version promise in
 * CHANGELOG.md: a patch or minor release never removes, renames or changes the
 * meaning of a call here. A minor release may add calls, and raises
 * WLED_FX_API_LEVEL when it does, so code that wants a newer call can say so
 * with #if. A major release lists every change to this file.
 *
 * Everything outside this namespace (Engine, Segment, EffectRegistry, the
 * WledFxController members) is internal and can change in any release. The
 * calls below are inline forwards to it, so including this header costs no
 * flash and a call costs what the internal call it wraps costs.
 *
 * Every component and lambda that sees wled_fx.h sees this file, because
 * wled_fx.h includes it at the end. Every call takes the component as a
 * pointer, `c` below, because that is what a lambda's id() gives as an
 * argument (ESPHome turns `id(x).f()` into `x->f()` and a bare `id(x)` into
 * the pointer) and what another component holds:
 *
 *   namespace fx = esphome::wled_fx::api;
 *   const int i = fx::effect_index("matrix");
 *   if (i >= 0 && fx::effect_offered(id(my_fx), i))
 *     fx::set_effect_index(id(my_fx), i);
 *
 * Names: effect and palette names are WLED's, compared without regard to
 * case. They are part of the promise. Effect indices are not: an index is the
 * effect's place in this build's registry, which an `effects:` allow-list or a
 * new effect changes, so look it up by name at runtime and never store it.
 * Palette IDs are WLED's own and are part of the promise. */

#include <cstddef>
#include <cstdint>
#include <string>

#include "wf_engine.h"
#include "wf_palettes.h"
#include "wf_registry.h"
#include "wled_fx.h"

// 1: the first stated surface.
// 2: start(), stop() and running() on a display front end, reset_control()
//    and effect_uses_background_slot().
// 3: the LVGL layer: Layer, canvas(), set_opacity(), set_max_brightness()
//    and apply_z_order(); set_dither() and dither(); power(),
//    power_demand(), set_max_power() and max_power(). One-shot playback:
//    OneShot, one_shot(), set_one_shot_control(), play_once(),
//    one_shot_active() and end_one_shot(). Crossfades:
//    set_transition_ms(), transition_ms(), can_transition() and
//    in_transition(). Frame pacing: set_throttle(), throttle() and
//    skipped_frames().
#define WLED_FX_API_LEVEL 3

namespace esphome {
namespace wled_fx {
namespace api {

// WledFxDisplay and the light effect's controller are both one of these.
using Controller = WledFxController;
// One registered effect. Only ever handled by pointer or reference.
using Effect = EffectInfo;
using ProfileStats = WledFxController::ProfileStats;

/* The per-effect controls. The values are the internal override flags, so a
 * Control converts to one without a table. */
enum class Control : uint16_t {
  SPEED = OVERRIDE_SPEED,
  INTENSITY = OVERRIDE_INTENSITY,
  CUSTOM1 = OVERRIDE_CUSTOM1,
  CUSTOM2 = OVERRIDE_CUSTOM2,
  CUSTOM3 = OVERRIDE_CUSTOM3,
  CHECK1 = OVERRIDE_CHECK1,
  CHECK2 = OVERRIDE_CHECK2,
  CHECK3 = OVERRIDE_CHECK3,
  PALETTE = OVERRIDE_PALETTE,
};

/* --- effects ----------------------------------------------------------------- */

// Effects compiled into this build, whether or not this output offers them.
inline size_t effect_count() { return EffectRegistry::count(); }

// The index of the effect with this name, or -1 when the build has none.
inline int effect_index(const char *name) { return EffectRegistry::index_of(name); }

// The effect at this index, or nullptr past the end.
inline const Effect *effect_at(size_t index) { return EffectRegistry::at(index); }

// True when this output can run the effect at `index` (see "Which effects an
// output offers" in README.md). False past the end.
inline bool effect_offered(const Controller *c, size_t index) { return c->effect_offered(index); }

/* Writes the effect's name, as WLED spells it, into dest and returns its
 * length. dest_size includes the terminator. The index form writes "" and
 * returns 0 past the end. */
inline size_t effect_display_name(const Effect &effect, char *dest, size_t dest_size) {
  return effect_name(effect, dest, dest_size);
}
inline size_t effect_display_name(size_t index, char *dest, size_t dest_size) {
  const Effect *effect = EffectRegistry::at(index);
  if (effect == nullptr) {
    if (dest_size > 0)
      dest[0] = '\0';
    return 0;
  }
  return effect_name(*effect, dest, dest_size);
}

/* --- the running effect ------------------------------------------------------ */

inline const Effect *current_effect(Controller *c) { return c->engine().effect(); }
inline size_t current_effect_index(Controller *c) { return c->engine().effect_index(); }
inline std::string current_effect_name(const Controller *c) { return c->current_effect_name(); }

/* Both select an effect only when this output offers it, refill every control
 * that is not pinned from the new effect's defaults, and republish the
 * entities. Selecting the running effect again starts it over and refills the
 * same way. False, and nothing changes, when the effect is unknown or not
 * offered here. */
inline bool set_effect(Controller *c, const std::string &name) { return c->set_effect_by_name(name); }
inline bool set_effect_index(Controller *c, size_t index) {
  if (!c->effect_offered(index) || !c->engine().set_effect_index(index))
    return false;
  c->notify_state_change();
  return true;
}

/* --- palettes ---------------------------------------------------------------- */

// 72 in this release. IDs run from 0 in WLED's order, which is promised.
inline size_t palette_count() { return wled_fx::palette_count(); }

// The palette's name, or "" for an ID past the end.
inline const char *palette_name(size_t id) { return id < wled_fx::palette_count() ? PALETTE_NAMES[id] : ""; }

// The palette's ID, or -1 for a name that is not one.
inline int palette_index(const char *name) { return palette_id_by_name(name); }

// Pins the palette (see Controls below) and republishes. False for an unknown name.
inline bool set_palette(Controller *c, const std::string &name) { return c->set_palette_by_name(name); }

inline std::string current_palette_name(const Controller *c) { return c->current_palette_name(); }

/* --- controls ---------------------------------------------------------------- *
 *
 * Speed, intensity, custom 1 to 3, the three checks and the palette. Setting
 * one pins it: it keeps its value across later effect changes, the way WLED's
 * sliders do and the way a value set in YAML does (unless the engine's sticky
 * controls were turned off, when it belongs to the running effect). Unpinning it lets the next
 * effect change refill it from that effect's own default again; it does not
 * change the value now. */

/* Sets the control and republishes. Checks take 0 or 1, the palette takes an
 * ID, custom 3 is clamped to its 0 to 31 range. */
inline void set_control(Controller *c, Control control, uint8_t value) {
  Engine &e = c->engine();
  switch (control) {
    case Control::SPEED:
      e.set_speed(value);
      break;
    case Control::INTENSITY:
      e.set_intensity(value);
      break;
    case Control::CUSTOM1:
      e.set_custom1(value);
      break;
    case Control::CUSTOM2:
      e.set_custom2(value);
      break;
    case Control::CUSTOM3:
      e.set_custom3(value);
      break;
    case Control::CHECK1:
      e.set_check1(value != 0);
      break;
    case Control::CHECK2:
      e.set_check2(value != 0);
      break;
    case Control::CHECK3:
      e.set_check3(value != 0);
      break;
    case Control::PALETTE:
      e.set_palette(value);
      break;
  }
  c->notify_state_change();
}

// The control's value now: checks read 0 or 1, the palette reads its ID.
inline uint8_t control(Controller *c, Control control) {
  const Segment &s = c->engine().segment();
  switch (control) {
    case Control::SPEED:
      return s.speed;
    case Control::INTENSITY:
      return s.intensity;
    case Control::CUSTOM1:
      return s.custom1;
    case Control::CUSTOM2:
      return s.custom2;
    case Control::CUSTOM3:
      return s.custom3;
    case Control::CHECK1:
      return s.check1;
    case Control::CHECK2:
      return s.check2;
    case Control::CHECK3:
      return s.check3;
    case Control::PALETTE:
      return s.palette;
  }
  return 0;
}

// Lets the control follow the effect again from the next effect change on.
inline void unpin_control(Controller *c, Control control) {
  c->engine().clear_override(static_cast<uint16_t>(control));
}

/* --- colour slots ------------------------------------------------------------ *
 *
 * WLED's three colours, slot 0 to 2. Which ones an effect uses, and what for,
 * is in its metadata: effect_uses_color() below. Setting a slot does not
 * republish anything, because no entity shows the slots back. */

inline void set_color_slot(Controller *c, unsigned slot, uint32_t rgb) { c->set_color_slot(slot, rgb); }
// 0xRRGGBB, or 0 for a slot past 2.
inline uint32_t color_slot(const Controller *c, unsigned slot) { return c->color_slot(slot); }

// True when the effect's metadata names colour slot `slot` (0 to 2) as one it
// draws with. False past slot 2.
inline bool effect_uses_color(const Effect &effect, unsigned slot) {
  return slot < 3 && effect_labels(effect).color[slot].used();
}

/* --- profiler ---------------------------------------------------------------- *
 *
 * Render and output time per frame and the frame rate, for the effect running
 * now, its first second left out. ProfileStats has frames, window_ms, the
 * min, max and total of each time, and render_avg_us(), output_avg_us() and
 * fps_x10(). */

inline const ProfileStats &profile(const Controller *c) { return c->profile(); }
// Starts a fresh window at `now` (milliseconds); an effect change does this itself.
inline void reset_profile(Controller *c, uint32_t now) { c->reset_profile(now); }
// The next loop renders a frame at once instead of waiting out the old deadline.
inline void reset_frame_clock(Controller *c) { c->reset_frame_clock(); }

// Republishes every wled_fx entity, for code that changed the engine some
// other way. The setters above already do it.
inline void notify_state_change(Controller *c) { c->notify_state_change(); }

/* --- frame pacing (level 3) ---------------------------------------------------
 *
 * set_throttle() renders one frame every `divisor` intervals, for a host about
 * to do something heavy on the main loop, such as a TLS fetch, that wants the
 * loop time back meanwhile. 1 (or 0) is the configured rate again. An
 * effect timed by the clock keeps its speed and draws fewer frames; one that
 * steps once a frame slows down with it. Takes effect from the next frame;
 * the `wled_fx.set_throttle` action is the YAML side.
 *
 * skipped_frames() is every frame deadline since boot that passed without a
 * frame: the loop fell a whole interval behind, or, with `skip_late_frames:
 * true`, a frame that took longer than the interval dropped the deadlines
 * that passed while it ran. A throttled frame is not a skipped one. */
inline void set_throttle(Controller *c, uint8_t divisor) { c->set_throttle(divisor); }
inline uint8_t throttle(const Controller *c) { return c->throttle(); }
inline uint32_t skipped_frames(const Controller *c) { return c->skipped_frames(); }

/* --- resetting a control ------------------------------------------------------ */

/* Unpins the control and puts it back to what the running effect starts on,
 * now, and republishes: its metadata default, or for the palette the
 * effect's own (`pal=` in its metadata, or Default, which renders as the
 * effect's default palette, when it names none). The next effect change
 * refills it from that effect, as for any unpinned control. */
inline void reset_control(Controller *c, Control control) {
  c->engine().reset_control(static_cast<uint16_t>(control));
  c->notify_state_change();
}

/* True when the running effect draws with colour slot 1, which WLED calls
 * the background colour. False with no effect. */
inline bool effect_uses_background_slot(Controller *c) {
  const Effect *e = c->engine().effect();
  return e != nullptr && effect_uses_color(*e, 1);
}

/* --- one-shot playback --------------------------------------------------------- *
 *
 * One effect for a few seconds, then whatever ran before comes back: the
 * same effect from its first frame, with every control, the palette and which
 * of them were pinned exactly as they were. The `wled_fx.play_once`
 * action is the YAML side.
 *
 *   namespace fx = esphome::wled_fx::api;
 *   fx::OneShot shot = fx::one_shot("PS Fireworks", 3000);
 *   shot.fade_in_ms = 200;
 *   shot.fade_out_ms = 600;
 *   fx::set_one_shot_control(shot, fx::Control::PALETTE, fx::palette_index("Party"));
 *   fx::play_once(id(my_fx), shot);
 *
 * The one-shot starts on its effect's own defaults, not on the controls pinned
 * for the effect it interrupts, then takes the controls set on it. Its clock
 * starts on its first rendered frame. The fades scale the whole frame through
 * the output's brightness table. `until_dark` ends it early once the frame has
 * been lit and then gone dark, for a particle burst that has burnt out; it
 * still ends at duration_ms if that never happens.
 *
 * A second play_once() while one plays replaces it, and the state from before
 * the first is what comes back. An effect selected any other way while one
 * plays ends it, and the selected effect stays. On a display front end or an
 * LVGL layer that is stopped, play_once() starts it and the end stops it again;
 * stopping it ends the one-shot. A light effect plays one only while it is the
 * light's running effect.
 *
 * on_done(arg) runs once when the one-shot ends, by time, by going dark, by an
 * effect change or by end_one_shot(), after the old state is back. Not for a
 * one-shot that a second call replaced. Nothing here allocates. */

using OneShot = OneShotRequest;
using OneShotDone = WledFxController::OneShotDone;

/* A request for `duration_ms` of the named effect, with no fades and nothing
 * else set. An unknown name gives a request play_once() refuses. */
inline OneShot one_shot(const char *effect, uint32_t duration_ms) {
  OneShot shot;
  const int index = EffectRegistry::index_of(effect);
  shot.effect_index = index < 0 ? SIZE_MAX : static_cast<size_t>(index);
  shot.duration_ms = duration_ms;
  return shot;
}

// Sets one control on the request; the palette takes an ID, checks 0 or 1.
inline void set_one_shot_control(OneShot &shot, Control control, uint8_t value) {
  shot.set_control(static_cast<uint16_t>(control), value);
}

/* Starts it. False, and nothing changes, for an effect this output does not
 * offer, or before setup, or on a light that is not running this effect. */
inline bool play_once(Controller *c, const OneShot &shot, OneShotDone on_done = nullptr, void *arg = nullptr) {
  return c->play_once(shot, on_done, arg);
}
inline bool one_shot_active(const Controller *c) { return c->one_shot_active(); }
// Ends the one playing now; its on_done runs. Nothing when none plays.
inline void end_one_shot(Controller *c) { c->end_one_shot(); }

/* --- crossfades ----------------------------------------------------------------- *
 *
 * With a transition time above 0, an effect change fades from the old effect
 * to the new one over that time, both animating, instead of cutting. The
 * `transition:` option sets it in YAML. It needs a second canvas, which setup
 * allocates once when the time is above 0 then (in PSRAM where there is
 * some: 32 KB at 128x64, 64 KB at 128x128 or 256x64). A build that starts at
 * 0 never has one, so set_transition_ms() later only changes how long a fade
 * is on a build that started above 0; can_transition() says which this is.
 * 0 at runtime cuts again and keeps the canvas.
 *
 * Only an effect change crossfades; a one-shot cuts in and out, with fades of
 * its own. An effect change during a crossfade starts a new one from the
 * effect that was fading in. */

inline void set_transition_ms(Controller *c, uint32_t ms) { c->engine().set_transition_ms(ms); }
inline uint32_t transition_ms(const Controller *c) { return const_cast<Controller *>(c)->engine().transition_ms(); }
inline bool can_transition(const Controller *c) { return const_cast<Controller *>(c)->engine().can_transition(); }
inline bool in_transition(const Controller *c) { return const_cast<Controller *>(c)->engine().in_transition(); }

/* --- lifecycle ---------------------------------------------------------------- *
 *
 * The display front end only, and only in a build with a display. Started, its
 * loop renders a frame every update_interval; stopped, its loop is parked and
 * the display keeps whatever was drawn last, for something else to draw over.
 * The `autostart`, `on_start` and `on_stop` options and the `wled_fx.start` and
 * `wled_fx.stop` actions are the YAML side of the same calls.
 *
 * start() begins the running effect again from its first frame on a clear
 * canvas, restarts the frame clock and the profiler window, and lowers the
 * main loop interval to `loop_interval` while it runs. stop() parks the loop
 * and puts the interval it replaced back. Neither does anything when the
 * component is already in that state, so on_start and on_stop fire once per
 * change. */

#ifdef USE_DISPLAY
using Display = WledFxDisplay;

inline void start(Display *d) { d->start(); }
inline void stop(Display *d) { d->stop(); }
inline bool running(const Display *d) { return d->running(); }

/* A cap on the finished frame, 0 to 255, on top of the master brightness. For
 * a layer under text it is what keeps the text readable; on a display front
 * end it is a second, independent dimmer. Costs nothing per pixel. */
inline void set_max_brightness(Display *d, uint8_t max_brightness) { d->set_max_brightness(max_brightness); }

/* The ordered dither on an RGB565 output (the `dither` option): on, a value
 * below one five bit step lights a share of the pixels in each 4x4 tile
 * instead of going black. Takes effect from the next frame. An RGB888 output
 * has nothing to dither and ignores it. */
inline void set_dither(Display *d, bool dither) { d->set_dither(dither); }
inline bool dither(const Display *d) { return d->dither(); }

/* The last frame's drive as a share of full white, 0.0 to 1.0, worked out from
 * the channels as they went out (after gamma and both brightness caps). Times
 * the panel's full white draw it estimates the LEDs' current; the board's own
 * idle draw is not in it. power_demand() is the same frame before max_power
 * scaled it down. */
inline float power(const Display *d) { return d->power(); }
inline float power_demand(const Display *d) { return d->power_demand(); }

/* A cap on power(), 0.0 to 1.0; 1.0 is none. A frame over it goes out scaled
 * down, in the same frame, the way WLED's automatic brightness limiter does. */
inline void set_max_power(Display *d, float max_power) { d->set_max_power(max_power); }
inline float max_power(const Display *d) { return d->max_power(); }
#endif

/* --- the LVGL layer (level 3) ------------------------------------------------
 *
 * A `wled_fx` entry with an `lvgl:` block draws into an LVGL canvas instead of
 * a display, while LVGL keeps running. It is a Display as well, so start(),
 * stop(), running() and set_max_brightness() above take it too. Its own calls,
 * api::Layer, canvas(), set_opacity() and apply_z_order(), are in this
 * namespace as well, but written at the end of wled_fx_lvgl.h, right after the
 * class they forward to, so they compile whichever of the two headers a file
 * includes first. They carry the same promise as everything here. */

}  // namespace api
}  // namespace wled_fx
}  // namespace esphome
