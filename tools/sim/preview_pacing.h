#pragma once

/* How long the simulator runs an effect, and how fast its clock goes: the
 * default verification run, and the animated preview the gallery is made from.
 * Shared by the simulator and the render library (wled_fx_render.h), so a
 * preview rendered through the library is the gallery's frame for frame. */

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace wfsim {

// The default run, in frames and in milliseconds of effect time per frame.
constexpr int DEFAULT_FRAMES = 300;
constexpr uint32_t DEFAULT_STEP_MS = 23;  // WLED's nominal frame period

/* --anim writes raw RGB24 frames instead of a contact sheet, for the animated
 * gallery previews: 100 frames at 50 ms is five seconds of effect time played
 * back at 20 fps. The PACING table still applies, because its time acceleration
 * is the only way a slow effect shows anything: a longer frame period is scaled
 * by the same ratio it has in the default run, and an effect that needs a few
 * hundred frames to build its picture gets them as a warm-up that is rendered
 * and not written. The short warm-up every effect gets skips the opening frames,
 * where a lot of effects are still fading up from black. */
constexpr int ANIM_FRAMES = 100;
constexpr uint32_t ANIM_STEP_MS = 50;
constexpr int ANIM_WARMUP = 20;

/* A few effects are paced against wall-clock time so slowly that 300 frames at
 * 23 ms, about seven seconds, never reaches anything visible. Rather than let
 * them fail the non-black check, or run them for the hundreds of thousands of
 * frames real time would need, the simulator hands those effects a longer frame
 * period. Nothing in the effect changes: it still only reads `seg.now`, so this
 * is time acceleration, not a special case that lets an effect off. */
struct Pacing {
  const char *effect;
  int frames;
  uint32_t step_ms;
};

const Pacing PACING[] = {
    // Sunrise's default speed is a 60 minute sunrise, and its palette lookup stays
    // black for the first quarter of it. 300 frames at 12 s covers an hour.
    {"Sunrise", DEFAULT_FRAMES, 12000},
    /* PS Galaxy spirals its particles out from the centre a little each frame, so
     * for the first few hundred frames it is a bright blob and the arms are not
     * there yet. This one needs real frames rather than a longer frame period,
     * because the motion is per-frame and not clock driven. */
    {"PS Galaxy", 1500, DEFAULT_STEP_MS},
    /* Dissolve Plus starts by dissolving a strip that is already dark, and only
     * turns to filling once it has counted (255 - speed) + 15 frames: 143 at its
     * default speed, which is past the whole preview. Its counter is per frame,
     * so this is real frames again: a warm-up of 140 lets the preview open just
     * before the fill starts. */
    {"Dissolve Plus", 420, DEFAULT_STEP_MS},
};

inline Pacing pacing_for(const char *name) {
  for (const Pacing &p : PACING) {
    if (strcmp(p.effect, name) == 0)
      return p;
  }
  return Pacing{name, DEFAULT_FRAMES, DEFAULT_STEP_MS};
}

/* The preview's clock for one effect, as `wled_fx_sim --anim` runs it with no
 * --frames or --step-ms: frames written, frames rendered first and thrown away,
 * and milliseconds of effect time per frame. */
struct PreviewTiming {
  int frames;
  int warmup;
  uint32_t step_ms;
};

inline PreviewTiming preview_timing(const char *name) {
  const Pacing pacing = pacing_for(name);
  return PreviewTiming{ANIM_FRAMES, ANIM_WARMUP + std::max(0, pacing.frames - DEFAULT_FRAMES),
                       std::max<uint32_t>(1, pacing.step_ms * ANIM_STEP_MS / DEFAULT_STEP_MS)};
}

}  // namespace wfsim
