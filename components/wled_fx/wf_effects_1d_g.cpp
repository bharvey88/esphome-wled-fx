/* Effect bodies ported from WLED's user_fx usermod, usermods/user_fx/user_fx.cpp
 * on the main branch at commit 40ffb77, with the mechanical transform described
 * in PORTING.md.
 *
 * Copyright (c) 2016 Harm Aldick.
 * Copyright (c) 2016-present Christian Schwinne and individual WLED contributors.
 * Licensed under the EUPL v. 1.2 or later, distributed here under GPLv3 per the
 * EUPL Article 5 compatibility clause.
 * Adapted from code originally licensed under the MIT license.
 *
 * Per-effect credits are kept on the effect they belong to.
 */

// Built at -O2 when `optimize: speed` is set. Must come first; see wf_optimize.h.
#include "wf_optimize.h"

#include "wf_effects.h"

// Whole-file guard: with an allow-list that selects nothing from this group, the
// translation unit compiles to nothing at all.
#define WLED_FX_GROUP_1D_G \
  (WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_ANTS || WLED_FX_FX_DISSOLVE_PLUS || WLED_FX_FX_SPINNING_WHEEL)

#if WLED_FX_GROUP_1D_G

namespace esphome {
namespace wled_fx {
namespace {

#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_ANTS
/*
/  Ants (created by making modifications to the Rolling Balls code) - Bob Loeffler 2025
*   First slider is for the ants' speed.
*   Second slider is for the # of ants.
*   Third slider is for the Ants' size.
*   Fourth slider (custom2) is for blurring the LEDs in the segment.
*   Checkbox1 is for Gathering food (enabled if you want the ants to gather food, disabled if they are just walking).
*     We will switch directions when they get to the beginning or end of the segment when gathering food.
*     When gathering food, the Pass By option will automatically be enabled so they can drop off their food easier (and look for more food).
*   Checkbox2 is for Smear mode (enabled is smear pixel colors, disabled is no smearing)
*   Checkbox3 is for whether the ants will bump into each other (disabled) or just pass by each other (enabled)
*/

// Ant structure representing each ant's state
struct Ant {
  uint32_t lastBumpUpdate;  // the last time the ant bumped into another ant
  bool hasFood;
  float velocity;
  float position;  // (0.0 to 1.0 range)
};

constexpr unsigned MAX_ANTS = 32;
constexpr float MIN_COLLISION_TIME_MS = 2.0f;
constexpr float VELOCITY_MIN = 2.0f;
constexpr float VELOCITY_MAX = 10.0f;
constexpr unsigned ANT_SIZE_MIN = 1;
constexpr unsigned ANT_SIZE_MAX = 20;
constexpr uint32_t ANT_GRAY = 0x808080;  // WLED FX.h: GRAY

// Helper function to get food pixel color based on ant and background colors
uint32_t getFoodColor(uint32_t antColor, uint32_t backgroundColor) {
  if (antColor == WHITE)
    return (backgroundColor == YELLOW) ? ANT_GRAY : YELLOW;
  return (backgroundColor == WHITE) ? YELLOW : WHITE;
}

// Helper function to handle ant boundary wrapping or bouncing
void handleBoundary(Ant &ant, float &position, bool gatherFood, bool atStart, uint32_t currentTime) {
  if (gatherFood) {
    // Bounce mode: reverse direction and update food status
    position = atStart ? 0.0f : 1.0f;
    ant.velocity = -ant.velocity;
    ant.lastBumpUpdate = currentTime;
    ant.position = position;
    ant.hasFood = atStart;  // Has food when leaving start, drops it at end
  } else {
    // Wrap mode: teleport to opposite end
    position = atStart ? 1.0f : 0.0f;
    ant.lastBumpUpdate = currentTime;
    ant.position = position;
  }
}

// Helper function to calculate ant color
uint32_t getAntColor(const Segment &seg, int antIndex, int numAnts, bool usePalette) {
  if (usePalette)
    return seg.color_from_palette(antIndex * 255 / numAnts, false, seg.palette_solid_wrap(), 255);
  // Alternate between two colors for default palette
  return (antIndex % 3 == 1) ? seg.color(0) : seg.color(2);
}

// Helper function to render a single ant pixel with food handling
void renderAntPixel(Segment &seg, int pixelIndex, int pixelOffset, int antSize, const Ant &ant, uint32_t antColor,
                    uint32_t backgroundColor, bool gatherFood) {
  bool isMovingBackward = (ant.velocity < 0);
  bool isFoodPixel = gatherFood && ant.hasFood &&
                     ((isMovingBackward && pixelOffset == 0) || (!isMovingBackward && pixelOffset == antSize - 1));
  if (isFoodPixel) {
    seg.set_pixel_color(pixelIndex, getFoodColor(antColor, backgroundColor));
  } else {
    seg.set_pixel_color(pixelIndex, antColor);
  }
}

void mode_ants(Segment &seg) {
  const unsigned seg_len = seg.length();
  if (seg_len <= 1)
    FX_FALLBACK_STATIC;

  // Allocate memory for ant data
  uint32_t backgroundColor = seg.color(1);
  unsigned dataSize = sizeof(Ant) * MAX_ANTS;
  if (!seg.allocate_data(dataSize))
    FX_FALLBACK_STATIC;  // Allocation failed

  Ant *ants = reinterpret_cast<Ant *>(seg.data);

  // Extract configuration from segment settings
  const int numAnts = std::min<unsigned>(1 + (seg_len * seg.intensity >> 12), MAX_ANTS);
  bool gatherFood = seg.check1;
  bool SmearMode = seg.check2;
  bool passBy = seg.check3 || gatherFood;  // global no-collision when gathering food is enabled
  const int antSize = wf_map(seg.custom1, 0, 255, ANT_SIZE_MIN, ANT_SIZE_MAX) + (gatherFood ? 1 : 0);

  // Initialize ants on first call
  if (seg.call == 0) {
    int confusedAntIndex = hw_random(0, numAnts);  // the first random ant to go backwards

    for (int i = 0; i < static_cast<int>(MAX_ANTS); i++) {
      ants[i].lastBumpUpdate = seg.now;

      // Random velocity
      float velocity = VELOCITY_MIN + (VELOCITY_MAX - VELOCITY_MIN) * hw_random16(1000, 5000) / 5000.0f;
      // One random ant moves in opposite direction
      ants[i].velocity = (i == confusedAntIndex) ? -velocity : velocity;
      // Random starting position (0.0 to 1.0)
      ants[i].position = hw_random16(0, 10000) / 10000.0f;
      // Ants don't have food yet
      ants[i].hasFood = false;
    }
  }

  // Calculate time conversion factor based on speed slider
  float timeConversionFactor = static_cast<float>(scale8(8, 255 - seg.speed) + 1) * 20000.0f;

  // Clear background if not in Smear mode
  if (!SmearMode)
    seg.fill(backgroundColor);

  // Update and render each ant
  for (int i = 0; i < numAnts; i++) {
    float timeSinceLastUpdate =
        static_cast<float>(static_cast<int>(seg.now - ants[i].lastBumpUpdate)) / timeConversionFactor;
    float newPosition = ants[i].position + ants[i].velocity * timeSinceLastUpdate;

    // Reset ants that wandered too far off-track (e.g., after intensity change)
    if (newPosition < -0.5f || newPosition > 1.5f) {
      newPosition = ants[i].position = hw_random16(0, 10000) / 10000.0f;
      ants[i].lastBumpUpdate = seg.now;
    }

    // Handle boundary conditions (bounce or wrap)
    if (newPosition <= 0.0f && ants[i].velocity < 0.0f) {
      handleBoundary(ants[i], newPosition, gatherFood, true, seg.now);
    } else if (newPosition >= 1.0f && ants[i].velocity > 0.0f) {
      handleBoundary(ants[i], newPosition, gatherFood, false, seg.now);
    }

    // Handle collisions between ants (if not passing by)
    if (!passBy) {
      for (int j = i + 1; j < numAnts; j++) {
        if (fabsf(ants[j].velocity - ants[i].velocity) < 0.001f)
          continue;  // Moving in same direction at same speed; avoids tiny denominators

        // Calculate collision time using physics -  collisionTime formula adapted from rolling_balls
        float timeOffset = static_cast<float>(static_cast<int>(ants[j].lastBumpUpdate - ants[i].lastBumpUpdate));
        float collisionTime =
            (timeConversionFactor * (ants[i].position - ants[j].position) + ants[i].velocity * timeOffset) /
            (ants[j].velocity - ants[i].velocity);

        // Check if collision occurred in valid time window
        float timeSinceJ = static_cast<float>(static_cast<int>(seg.now - ants[j].lastBumpUpdate));
        if (collisionTime > MIN_COLLISION_TIME_MS && collisionTime < timeSinceJ) {
          // Update positions to collision point
          float adjustedTime =
              (collisionTime + static_cast<float>(static_cast<int>(ants[j].lastBumpUpdate - ants[i].lastBumpUpdate))) /
              timeConversionFactor;
          ants[i].position += ants[i].velocity * adjustedTime;
          ants[j].position = ants[i].position;

          // Update collision time
          uint32_t collisionMoment = static_cast<uint32_t>(collisionTime + 0.5f) + ants[j].lastBumpUpdate;
          ants[i].lastBumpUpdate = collisionMoment;
          ants[j].lastBumpUpdate = collisionMoment;

          // Reverse the ant with greater speed magnitude
          if (fabsf(ants[i].velocity) > fabsf(ants[j].velocity)) {
            ants[i].velocity = -ants[i].velocity;
          } else {
            ants[j].velocity = -ants[j].velocity;
          }

          // Recalculate position after collision
          newPosition = ants[i].position + ants[i].velocity *
                                               static_cast<float>(static_cast<int>(seg.now - ants[i].lastBumpUpdate)) /
                                               timeConversionFactor;
        }
      }
    }

    // Clamp position to valid range
    newPosition = constrain(newPosition, 0.0f, 1.0f);
    unsigned pixelPosition = roundf(newPosition * (seg_len - 1));

    // Determine ant color
    uint32_t antColor = getAntColor(seg, i, numAnts, seg.palette != 0);

    // Render ant pixels
    for (int pixelOffset = 0; pixelOffset < antSize; pixelOffset++) {
      unsigned currentPixel = pixelPosition + pixelOffset;
      if (currentPixel >= seg_len)
        break;
      renderAntPixel(seg, currentPixel, pixelOffset, antSize, ants[i], antColor, backgroundColor, gatherFood);
    }

    // Update ant state
    ants[i].lastBumpUpdate = seg.now;
    ants[i].position = newPosition;
  }

  seg.blur(seg.custom2 >> 1);
}
#endif

#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_DISSOLVE_PLUS
/*
 * Dissolve Plus
 *   Modifications to original Dissolve effect by Bob Loeffler
 *   slider 1 is for the delay interval between dissolving and filling
 *   slider 2 is for the dissolving speed
 *   slider 3 is for the filling speed
 *   slider 4 is for the delay when only one LED is lit and when in lastOne mode (not used if Last One checkbox is not selected)
 *     If set to max value (255), the effect will not redraw any LEDs, so this can be used with a playlist and physical button to,
 *     for example, restart the animation by unchecking checkbox 3 in a preset and then checking it again with another preset.
 *     This was requested in https://github.com/wled/WLED/issues/1044
 *   slider 5 is for the rate at which the LEDs will fade away (if set to 0, they will immediately change to the background color; this is the original Dissolve FX rate)
 *   checkbox 1 is to select random colors
 *   checkbox 2 is to force it to wait until all LEDs have been completely filled or dissolved
 *   checkbox 3 is to select whether one last LED will stay lit (like a "last one standing" or "sole survivor")
 *   aux0: 3 packed values: phase/stage of dissolve/refill process, whether done dissolving/refilling, and previous value of lastOneMode
 *   aux1: random survivor pixel index
 */
// Macros upstream.
unsigned dissolvePhase(const Segment &seg) { return seg.aux0 & 0xFF; }
bool dissolveDone(const Segment &seg) { return (seg.aux0 >> 8) & 0x01; }
bool dissolvePrevLastOne(const Segment &seg) { return (seg.aux0 >> 9) & 0x01; }
void setPhase(Segment &seg, unsigned p) { seg.aux0 = (seg.aux0 & 0xFF00) | p; }
void setDone(Segment &seg, unsigned d) { seg.aux0 = (seg.aux0 & 0xFEFF) | (d << 8); }
void setPrevLastOne(Segment &seg, unsigned d) { seg.aux0 = (seg.aux0 & 0xFDFF) | (d << 9); }

void mode_dissolveplus(Segment &seg) {
  const unsigned seg_len = seg.length();
  unsigned dataSize = sizeof(uint32_t) * (seg_len + 1);
  if (!seg.allocate_data(dataSize))
    FX_FALLBACK_STATIC;  // allocation failed
  uint32_t *pixels = reinterpret_cast<uint32_t *>(seg.data);
  uint32_t &storedBg = pixels[seg_len];

  constexpr unsigned PHASE_FILL = 0;
  constexpr unsigned PHASE_DISSOLVE = 1;
  constexpr unsigned PHASE_FILL_SURVIVOR = 2;
  constexpr unsigned PHASE_DISSOLVE_SURVIVOR = 3;
  constexpr unsigned PHASE_PAUSE_SURVIVOR = 4;

  bool lastOneMode = seg.check3;

  if (seg.call == 0) {
    for (unsigned i = 0; i < seg_len; i++)
      pixels[i] = seg.color(1);
    storedBg = seg.color(1);
    setPhase(seg, PHASE_DISSOLVE);
    seg.aux1 = hw_random16(seg_len);
    setDone(seg, 0);
    setPrevLastOne(seg, lastOneMode ? 1 : 0);
  } else if (storedBg != seg.color(1)) {
    for (unsigned i = 0; i < seg_len; i++) {
      if (pixels[i] == storedBg)
        pixels[i] = seg.color(1);
    }
    storedBg = seg.color(1);
  }

  // Restart if lastOneMode changed to true
  if (dissolvePrevLastOne(seg) != lastOneMode) {
    if (lastOneMode) {
      setPhase(seg, PHASE_DISSOLVE);
      unsigned attempts = 0;
      do {
        seg.aux1 = hw_random16(seg_len);
        attempts++;
      } while (pixels[seg.aux1] == seg.color(1) && attempts < seg_len);
    } else {
      if (dissolvePhase(seg) == PHASE_DISSOLVE_SURVIVOR) {
        setPhase(seg, PHASE_DISSOLVE);
      } else if (dissolvePhase(seg) == PHASE_FILL_SURVIVOR) {
        setPhase(seg, PHASE_FILL);
      }
    }
    setDone(seg, 0);
    seg.step = 0;
    setPrevLastOne(seg, lastOneMode ? 1 : 0);
  }

  // Phase 4: pause and keep only one pixel lit
  if (dissolvePhase(seg) == PHASE_PAUSE_SURVIVOR) {
    uint16_t lastOneDelay = seg.custom2 << 1;
    if (lastOneDelay < 1)
      lastOneDelay = 1;
    bool freezeForever = lastOneMode && seg.custom2 == 255;
    if (freezeForever) {
      seg.step++;
      return;
    }
    if (seg.step >= lastOneDelay) {
      seg.step = 0;
      setPhase(seg, PHASE_FILL_SURVIVOR);
      setDone(seg, 0);
    } else {
      seg.step++;
    }
    for (unsigned i = 0; i < seg_len; i++)
      seg.set_pixel_color(i, pixels[i]);
    return;
  }

  bool filling = (dissolvePhase(seg) == PHASE_FILL || dissolvePhase(seg) == PHASE_FILL_SURVIVOR);
  bool forceComplete =
      lastOneMode && (dissolvePhase(seg) == PHASE_FILL_SURVIVOR || dissolvePhase(seg) == PHASE_DISSOLVE_SURVIVOR);

  for (unsigned j = 0; j <= seg_len / 15; j++) {
    if (hw_random8() <= (filling ? seg.custom1 : seg.intensity)) {  // set the fill or dissolve speed
      for (size_t times = 0; times < 10; times++) {                 // attempt to spawn a new pixel 10 times
        unsigned i = hw_random16(seg_len);
        if (lastOneMode && dissolvePhase(seg) == PHASE_DISSOLVE_SURVIVOR && i == seg.aux1)
          continue;

        if (filling) {  // fill with primary/palette color
          if (pixels[i] == storedBg) {
            uint32_t c;
            if (seg.check1) {
              uint8_t pId = seg.palette;
              c = (pId == 0) ? seg.color_wheel(hw_random8())
                             : seg.color_from_palette(hw_random16(seg_len), true, seg.palette_solid_wrap(), 0);
              if (c == seg.color(1))
                c ^= 0x00000001;  // flip the last bit to make sure it is slightly different than the background color
              pixels[i] = c;
            } else {
              c = seg.color_from_palette(i, true, seg.palette_solid_wrap(), 0);
              if (c == seg.color(1))
                c ^= 0x00000001;
              pixels[i] = c;
            }
            break;
          }
        } else {  // dissolve to secondary/background color
          if (pixels[i] != storedBg) {
            uint8_t fadeRate = seg.custom3;  // (slider values are 0 -> 31)
            if (fadeRate > 0) {  // fade progressively towards the background color by the fadeRate value
              uint32_t c = color_blend(pixels[i], seg.color(1), fadeRate << 2);
              // Upstream can stop short of the background for good: see PORTING.md, 43.
              if (c == pixels[i])
                c = storedBg;
              pixels[i] = c;
            } else {  // quickly fade to the background color if 0 is selected on custom3 slider)
              pixels[i] = storedBg;
            }
            break;
          }
        }
      }
    }
  }

  if (lastOneMode &&
      (dissolvePhase(seg) == PHASE_FILL_SURVIVOR || dissolvePhase(seg) == PHASE_DISSOLVE_SURVIVOR)) {
    if (pixels[seg.aux1] == seg.color(1)) {
      uint32_t c;
      if (seg.check1) {
        uint8_t pId = seg.palette;
        c = (pId == 0) ? seg.color_wheel(hw_random8())
                       : seg.color_from_palette(hw_random16(seg_len), true, seg.palette_solid_wrap(), 0);
      } else {
        c = seg.color_from_palette(seg.aux1, true, seg.palette_solid_wrap(), 0);
      }
      if (c == seg.color(1))
        c ^= 0x00000001;
      pixels[seg.aux1] = c;
    }
  }

  unsigned incompletePixels = 0;
  for (unsigned i = 0; i < seg_len; i++) {
    seg.set_pixel_color(i, pixels[i]);  // fix for #4401
    if (seg.check2 || forceComplete) {
      if (lastOneMode && dissolvePhase(seg) == PHASE_DISSOLVE_SURVIVOR && i == seg.aux1)
        continue;
      if (filling) {
        if (pixels[i] == storedBg)
          incompletePixels++;
      } else {
        if (pixels[i] != storedBg)
          incompletePixels++;
      }
    }
  }

  if ((seg.check2 || forceComplete) && incompletePixels == 0 && !dissolveDone(seg)) {
    setDone(seg, 1);
    seg.step = 0;
  }

  bool stepReady = (dissolveDone(seg) || (!seg.check2 && !forceComplete)) && seg.step > (255 - seg.speed) + 15U;

  if (stepReady) {
    seg.step = 0;
    setDone(seg, 0);
    if (!lastOneMode) {
      setPhase(seg, dissolvePhase(seg) == PHASE_FILL ? PHASE_DISSOLVE : PHASE_FILL);
    } else {
      switch (dissolvePhase(seg)) {
        case PHASE_FILL:
          setPhase(seg, PHASE_DISSOLVE);
          break;
        case PHASE_DISSOLVE:
          setPhase(seg, PHASE_FILL_SURVIVOR);
          break;
        case PHASE_FILL_SURVIVOR: {
          unsigned attempts = 0;
          do {
            seg.aux1 = hw_random16(seg_len);
            attempts++;
          } while (pixels[seg.aux1] == seg.color(1) && attempts < seg_len);
          setPhase(seg, PHASE_DISSOLVE_SURVIVOR);
          break;
        }
        case PHASE_DISSOLVE_SURVIVOR:
          setPhase(seg, PHASE_PAUSE_SURVIVOR);
          break;
        case PHASE_PAUSE_SURVIVOR:
          setPhase(seg, PHASE_FILL_SURVIVOR);
          break;
      }
    }
  } else {
    seg.step++;
  }
}
#endif

#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_SPINNING_WHEEL
/*
 * Spinning Wheel effect - LED animates around 1D strip (or each column in a 2D matrix), slows down and stops at random position
 *  Created by Bob Loeffler and claude.ai
 *  First slider (Spin speed) is for the speed of the moving/spinning LED (random number within a narrow speed range).
 *     If value is 0, a random speed will be selected from the full range of values.
 *  Second slider (Spin slowdown start time) is for how long before the slowdown phase starts (random number within a narrow time range).
 *     If value is 0, a random time will be selected from the full range of values.
 *  Third slider (Spinner size) is for the number of pixels that make up the spinner.
 *  Fourth slider (Spin delay) is for how long it takes for the LED to start spinning again after the previous spin.
 *  The first checkbox allows the spinner to spin. If it's enabled, the spinner will do its thing. If it's not enabled, it will wait for the user to enable
 *     it either by clicking the checkbox or by pressing a physical button (e.g. using a playlist to run a couple presets that have JSON API codes).
 *  The second checkbox sets "color per block" mode. Enabled means that each spinner block will be the same color no matter what its LED position is.
 *  The third checkbox enables synchronized restart (all spinners restart together instead of individually).
 *  aux0 stores the settings checksum to detect changes
 *  aux1 stores the color scale for performance
 */
// state[0] = current position (fixed point: upper 16 bits = position, lower 16 bits = fraction)
// state[1] = velocity (fixed point: pixels per frame * 65536)
// state[2] = phase (0=fast spin, 1=slowing, 2=wobble, 3=stopped)
// state[3] = stop time (when phase 3 was entered)
// state[4] = wobble step (0=at stop pos, 1=moved back, 2=returned to stop)
// state[5] = slowdown start time (when to transition from phase 0 to phase 1)
// state[6] = wobble timing (for 200ms / 400ms / 300ms delays)
// state[7] = store the stop position per strip

// state[] index values for easier readability
constexpr unsigned CUR_POS_IDX = 0;  // state[0]
constexpr unsigned VELOCITY_IDX = 1;
constexpr unsigned PHASE_IDX = 2;
constexpr unsigned STOP_TIME_IDX = 3;
constexpr unsigned WOBBLE_STEP_IDX = 4;
constexpr unsigned SLOWDOWN_TIME_IDX = 5;
constexpr unsigned WOBBLE_TIME_IDX = 6;
constexpr unsigned STOP_POS_IDX = 7;

void runSpinnerStrip(Segment &seg, uint16_t stripNr, uint32_t *state, bool settingsChanged, bool allReadyToRestart,
                     unsigned strips) {
  const unsigned seg_len = seg.length();
  uint8_t phase = state[PHASE_IDX];
  uint32_t now = seg.now;

  // Check for restart conditions
  bool needsReset = false;
  if (seg.call == 0) {
    needsReset = true;
  } else if (settingsChanged && seg.check1) {
    needsReset = true;
  } else if (phase == 3 && state[STOP_TIME_IDX] != 0) {
    // If synchronized restart is enabled, only restart when all strips are ready
    if (seg.check3) {
      if (allReadyToRestart) {
        needsReset = true;
      }
    } else {
      // Normal mode: restart after individual strip delay
      uint16_t spin_delay = wf_map(seg.custom3, 0, 31, 2000, 15000);
      if ((now - state[STOP_TIME_IDX]) >= spin_delay) {
        needsReset = true;
      }
    }
  }

  // Initialize or restart
  if (needsReset && seg.check1) {  // spin the spinner(s) only if the "Spin me!" checkbox is enabled
    state[CUR_POS_IDX] = 0;

    // Set velocity
    uint16_t speed = wf_map(seg.speed, 0, 255, 300, 800);
    if (speed == 300) {  // random speed (user selected 0 on speed slider)
      state[VELOCITY_IDX] = hw_random16(200, 900) * 655;  // fixed-point velocity scaling (approx. 65536/100)
    } else {
      state[VELOCITY_IDX] = hw_random16(speed - 100, speed + 100) * 655;
    }

    // Set slowdown start time
    uint16_t slowdown = wf_map(seg.intensity, 0, 255, 3000, 5000);
    if (slowdown == 3000) {  // random slowdown start time (user selected 0 on intensity slider)
      state[SLOWDOWN_TIME_IDX] = now + hw_random16(2000, 6000);
    } else {
      state[SLOWDOWN_TIME_IDX] = now + hw_random16(slowdown - 1000, slowdown + 1000);
    }

    state[PHASE_IDX] = 0;
    state[STOP_TIME_IDX] = 0;
    state[WOBBLE_STEP_IDX] = 0;
    state[WOBBLE_TIME_IDX] = 0;
    state[STOP_POS_IDX] = 0;  // Initialize stop position
    phase = 0;
  }

  uint32_t pos_fixed = state[CUR_POS_IDX];
  uint32_t velocity = state[VELOCITY_IDX];

  // Phase management
  if (phase == 0) {
    // Fast spinning phase
    if (static_cast<int32_t>(now - state[SLOWDOWN_TIME_IDX]) >= 0) {
      phase = 1;
      state[PHASE_IDX] = 1;
    }
  } else if (phase == 1) {
    // Slowing phase - apply deceleration
    uint32_t decel = velocity / 80;
    if (decel < 100)
      decel = 100;

    velocity = (velocity > decel) ? velocity - decel : 0;
    state[VELOCITY_IDX] = velocity;

    // Check if stopped
    if (velocity < 2000) {
      velocity = 0;
      state[VELOCITY_IDX] = 0;
      phase = 2;
      state[PHASE_IDX] = 2;
      state[WOBBLE_STEP_IDX] = 0;
      uint16_t stop_pos = (pos_fixed >> 16) % seg_len;
      state[STOP_POS_IDX] = stop_pos;
      state[WOBBLE_TIME_IDX] = now;
    }
  } else if (phase == 2) {
    // Wobble phase (moves the LED back one and then forward one)
    uint32_t wobble_step = state[WOBBLE_STEP_IDX];
    uint16_t stop_pos = state[STOP_POS_IDX];
    uint32_t elapsed = now - state[WOBBLE_TIME_IDX];

    if (wobble_step == 0 && elapsed >= 200) {
      // Move back one LED from stop position
      uint16_t back_pos = (stop_pos == 0) ? seg_len - 1 : stop_pos - 1;
      pos_fixed = static_cast<uint32_t>(back_pos) << 16;
      state[CUR_POS_IDX] = pos_fixed;
      state[WOBBLE_STEP_IDX] = 1;
      state[WOBBLE_TIME_IDX] = now;
    } else if (wobble_step == 1 && elapsed >= 400) {
      // Move forward to the stop position
      pos_fixed = static_cast<uint32_t>(stop_pos) << 16;
      state[CUR_POS_IDX] = pos_fixed;
      state[WOBBLE_STEP_IDX] = 2;
      state[WOBBLE_TIME_IDX] = now;
    } else if (wobble_step == 2 && elapsed >= 300) {
      // Wobble complete, enter stopped phase
      phase = 3;
      state[PHASE_IDX] = 3;
      state[STOP_TIME_IDX] = now;
    }
  }

  // Update position (phases 0 and 1 only)
  if (phase == 0 || phase == 1) {
    pos_fixed += velocity;
    state[CUR_POS_IDX] = pos_fixed;
  }

  // Draw LED for all phases
  uint16_t pos = (pos_fixed >> 16) % seg_len;

  uint8_t spinnerSize = wf_map(seg.custom1, 0, 255, 1, 10);

  // Calculate color once per spinner block (based on strip number, not position)
  uint8_t hue;
  if (seg.check2) {
    // Each spinner block gets its own color based on strip number
    uint16_t numSpinners = std::max(1U, (strips + spinnerSize - 1) / spinnerSize);
    hue = 255U * (stripNr / spinnerSize) / numSpinners;
  } else {
    // Color changes with position
    hue = (seg.aux1 * pos) >> 8;
  }

  uint32_t color = ColorFromPalette(seg.palette_ref(), hue, 255, LINEARBLEND);

  // Draw the spinner with configurable size (1-10 LEDs)
  for (unsigned x = 0; x < spinnerSize; x++) {
    for (unsigned y = 0; y < spinnerSize; y++) {
      uint16_t drawPos = (pos + y) % seg_len;
      unsigned drawStrip = stripNr + x;

      // Wrap horizontally if needed, or skip if out of bounds
      if (drawStrip < strips) {
        seg.set_pixel_color(Segment::index_to_v_strip(drawPos, drawStrip), color);
      }
    }
  }
}

void mode_spinning_wheel(Segment &seg) {
  const unsigned seg_len = seg.length();
  if (seg_len < 1)
    FX_FALLBACK_STATIC;

  unsigned strips = seg.nr_of_v_strips();
  if (strips == 0)
    FX_FALLBACK_STATIC;

  constexpr unsigned stateVarsPerStrip = 8;
  unsigned dataSize = sizeof(uint32_t) * stateVarsPerStrip;
  if (!seg.allocate_data(dataSize * strips))
    FX_FALLBACK_STATIC;
  uint32_t *state = reinterpret_cast<uint32_t *>(seg.data);

  seg.fill(seg.color(1));

  // Handle random seeding globally (outside the virtual strip)
  if (seg.call == 0) {
    seg.aux1 = (255 << 8) / seg_len;  // Cache the color scaling
  }

  // Check if settings changed (do this once, not per virtual strip)
  uint32_t settingssum = seg.speed + seg.intensity + seg.custom1 + seg.custom3 + seg.check1 + seg.check3;
  bool settingsChanged = (seg.aux0 != settingssum);
  if (settingsChanged) {
    seg.aux0 = settingssum;
  }

  const unsigned spinnerSize = wf_map(seg.custom1, 0, 255, 1, 10);

  // Check if all spinners are stopped and ready to restart (for synchronized restart)
  bool allReadyToRestart = true;
  if (seg.check3) {
    uint16_t spin_delay = wf_map(seg.custom3, 0, 31, 2000, 15000);
    uint32_t now = seg.now;

    for (unsigned stripNr = 0; stripNr < strips; stripNr += spinnerSize) {
      uint32_t *stripState = &state[stripNr * stateVarsPerStrip];
      // Check if this spinner is stopped AND has waited its delay
      if (stripState[PHASE_IDX] != 3 || stripState[STOP_TIME_IDX] == 0) {
        allReadyToRestart = false;
        break;
      }
      // Check if delay has elapsed
      if ((now - stripState[STOP_TIME_IDX]) < spin_delay) {
        allReadyToRestart = false;
        break;
      }
    }
  }

  for (unsigned stripNr = 0; stripNr < strips; stripNr++) {
    // Only run on strips that are multiples of spinnerSize to avoid overlap
    if (stripNr % spinnerSize == 0) {
      runSpinnerStrip(seg, stripNr, &state[stripNr * stateVarsPerStrip], settingsChanged, allReadyToRestart, strips);
    }
  }
}
#endif

const EffectInfo ENTRIES[] = {
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_ANTS
    {"Ants@Ant speed,# of ants,Ant size,Blur,,Gathering food,Smear,Pass "
     "by;!,!,!;!;1;sx=192,ix=255,c1=32,c2=0,o1=1,o3=1",
     mode_ants},
#endif
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_DISSOLVE_PLUS
    {"Dissolve Plus@Repeat speed,Dissolve speed,Fill speed,Last one delay,Fade rate,Random,Complete,Last "
     "one;!,!;!;;o2=1",
     mode_dissolveplus},
#endif
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_SPINNING_WHEEL
    {"Spinning Wheel@Speed (0=random),Slowdown (0=random),Spinner size,,Spin delay,Spin me!,Color per block,Sync "
     "restart;!,!;!;;m12=1,c1=1,c3=8,o1=1,o3=1",
     mode_spinning_wheel},
#endif
};
constexpr size_t ENTRY_COUNT = sizeof(ENTRIES) / sizeof(ENTRIES[0]);

}  // namespace

// extern first: a bare `const` at namespace scope has internal linkage and the
// generated group table below would not be able to see it.
extern const EffectGroup EFFECT_GROUP_1D_G;
const EffectGroup EFFECT_GROUP_1D_G{"1d_g", ENTRIES, ENTRY_COUNT};

}  // namespace wled_fx
}  // namespace esphome

#endif  // WLED_FX_GROUP_1D_G
