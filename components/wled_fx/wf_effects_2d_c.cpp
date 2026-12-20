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
 * Per-effect credits are kept on the effect they belong to. Magma is adapted from
 * FireLamp_JeeUI, which is GPL-3.0.
 */

// Built at -O2 when `optimize: speed` is set. Must come first; see wf_optimize.h.
#include "wf_optimize.h"

#include "wf_effects.h"

// Whole-file guard: with an allow-list that selects nothing from this group, the
// translation unit compiles to nothing at all.
#define WLED_FX_GROUP_2D_C \
  (WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_DIFFUSION_FIRE || WLED_FX_FX_LAVA_LAMP || WLED_FX_FX_MAGMA)

#if WLED_FX_GROUP_2D_C

namespace esphome {
namespace wled_fx {
namespace {

#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_DIFFUSION_FIRE
// Diffusion Fire: fire effect intended for 2D setups smaller than 16x16
void mode_diffusionfire(Segment &seg) {
  if (!seg.is_2d())
    FX_FALLBACK_STATIC;  // not a 2D set-up

  const int cols = seg.width();
  const int rows = seg.height();
  const auto XY = [&](int x, int y) { return x + y * cols; };

  const uint8_t refresh_hz = wf_map(seg.speed, 0, 255, 20, 80);
  const unsigned refresh_ms = 1000 / refresh_hz;
  const int16_t diffusion = wf_map(seg.custom1, 0, 255, 0, 100);
  const uint8_t spark_rate = seg.intensity;
  const uint8_t turbulence = seg.custom2;

  // One row more than upstream, for tmp_row, which is a VLA there.
  unsigned dataSize = cols * rows + cols;
  if (!seg.allocate_data(dataSize))
    FX_FALLBACK_STATIC;  // allocation failed

  if (seg.call == 0) {
    seg.fill(BLACK);
    seg.step = 0;
  }

  if ((seg.now - seg.step) >= refresh_ms) {
    uint8_t *tmp_row = seg.data + cols * rows;
    seg.step = seg.now;
    // scroll up
    for (int y = 1; y < rows; y++) {
      for (int x = 0; x < cols; x++) {
        unsigned src = XY(x, y);
        unsigned dst = XY(x, y - 1);
        seg.data[dst] = seg.data[src];
      }
    }

    if (hw_random8() > turbulence) {
      // create new sparks at bottom row
      for (int x = 0; x < cols; x++) {
        uint8_t p = hw_random8();
        if (p < spark_rate) {
          unsigned dst = XY(x, rows - 1);
          seg.data[dst] = 255;
        }
      }
    }

    // diffuse
    for (int y = 0; y < rows; y++) {
      for (int x = 0; x < cols; x++) {
        unsigned v = seg.data[XY(x, y)];
        if (x > 0) {
          v += seg.data[XY(x - 1, y)];
        }
        if (x < (cols - 1)) {
          v += seg.data[XY(x + 1, y)];
        }
        tmp_row[x] = std::min(255, static_cast<int>(v * 100 / (300 + diffusion)));
      }

      for (int x = 0; x < cols; x++) {
        seg.data[XY(x, y)] = tmp_row[x];
        if (seg.check1) {
          // Upstream scales the index by the segment length: see PORTING.md, 43.
          uint32_t color = seg.color_from_palette(tmp_row[x], false, false, 0);
          seg.set_pixel_color_xy(x, y, color);
        } else {
          uint32_t base = seg.color(0);
          seg.set_pixel_color_xy(x, y, color_fade(base, tmp_row[x]));
        }
      }
    }
  }
}
#endif

#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_LAVA_LAMP
/*
/  Lava Lamp 2D effect
*   Uses particles to simulate rising blobs of "lava" or wax
*   Particles slowly rise, merge to create organic flowing shapes, and then fall to the bottom to start again
*   Created by Bob Loeffler using claude.ai
*   The first slider sets the number of active blobs
*   The second slider sets the size range of the blobs
*   The third slider sets the damping value for horizontal blob movement
*   The Attract checkbox sets the attraction of blobs (checked will make the blobs attract other close blobs horizontally)
*   The Keep Color Ratio checkbox sets whether we preserve the color ratio when displaying pixels that are in 2 or more overlapping blobs
*   aux0 keeps track of the blob size value
*   aux1 keeps track of the number of blobs
*/
struct LavaParticle {
  float x, y;            // Position
  float vx, vy;          // Velocity
  float size;            // Blob size
  uint8_t hue;           // Color
  bool active;           // will not be displayed if false
  uint16_t delayTop;     // number of frames to wait at top before falling again
  bool idleTop;          // sitting idle at the top
  uint16_t delayBottom;  // number of frames to wait at bottom before rising again
  bool idleBottom;       // sitting idle at the bottom
};

void mode_2D_lavalamp(Segment &seg) {
  if (!seg.is_2d())
    FX_FALLBACK_STATIC;  // not a 2D set-up

  const uint16_t cols = seg.width();
  const uint16_t rows = seg.height();
  constexpr float MAX_BLOB_RADIUS = 20.0f;    // cap to prevent frame rate drops on large matrices
  constexpr int MAX_LAVA_PARTICLES = 34;      // increasing this value could cause slowness for large matrices
  constexpr int MAX_TOP_FPS_DELAY = 900;      // max delay when particles are at the top
  constexpr int MAX_BOTTOM_FPS_DELAY = 1200;  // max delay when particles are at the bottom

  // Allocate per-segment storage
  if (!seg.allocate_data(sizeof(LavaParticle) * MAX_LAVA_PARTICLES))
    FX_FALLBACK_STATIC;
  LavaParticle *lavaParticles = reinterpret_cast<LavaParticle *>(seg.data);

  // Initialize particles on first call
  if (seg.call == 0) {
    for (int i = 0; i < MAX_LAVA_PARTICLES; i++) {
      lavaParticles[i].active = false;
    }
  }

  // Track particle size and particle count slider changes, re-initialize if either changes
  uint8_t currentNumParticles = (seg.intensity >> 3) + 3;
  uint8_t currentSize = seg.custom1;
  if (currentNumParticles > MAX_LAVA_PARTICLES)
    currentNumParticles = MAX_LAVA_PARTICLES;
  bool needsReinit = (currentSize != seg.aux0) || (currentNumParticles != seg.aux1);

  if (needsReinit) {
    for (int i = 0; i < MAX_LAVA_PARTICLES; i++) {
      lavaParticles[i].active = false;
    }
    seg.aux0 = currentSize;
    seg.aux1 = currentNumParticles;
  }

  uint8_t size = currentSize;
  uint8_t numParticles = currentNumParticles;

  // blob size based on matrix width
  const float minSize = cols * 0.15f;  // Minimum 15% of width
  const float maxSize = cols * 0.4f;   // Maximum 40% of width
  float sizeRange = (maxSize - minSize) * (size / 255.0f);
  int rangeInt = std::max(1, static_cast<int>(sizeRange));

  // calculate the spawning area for the particles
  const float spawnXStart = cols * 0.20f;
  const float spawnXWidth = cols * 0.60f;
  int spawnX = std::max(1, static_cast<int>(spawnXWidth));

  bool preserveColorRatio = seg.check3;

  // Spawn new particles at the bottom near the center
  for (int i = 0; i < MAX_LAVA_PARTICLES; i++) {
    if (!lavaParticles[i].active && hw_random8() < 32) {  // spawn when slot available
      // Spawn in the middle 60% of the matrix width
      lavaParticles[i].x = spawnXStart + static_cast<float>(hw_random16(spawnX));
      lavaParticles[i].y = rows - 1;
      lavaParticles[i].vx = (hw_random16(7) - 3) / 250.0f;
      lavaParticles[i].vy = -(hw_random16(20) + 10) / 100.0f * 0.3f;

      lavaParticles[i].size = minSize + static_cast<float>(hw_random16(rangeInt));
      if (lavaParticles[i].size > MAX_BLOB_RADIUS)
        lavaParticles[i].size = MAX_BLOB_RADIUS;

      lavaParticles[i].hue = hw_random8();
      lavaParticles[i].active = true;

      // Set random delays when particles are at top and bottom
      lavaParticles[i].delayTop = hw_random16(MAX_TOP_FPS_DELAY);
      lavaParticles[i].delayBottom = hw_random16(MAX_BOTTOM_FPS_DELAY);
      lavaParticles[i].idleBottom = true;
      break;
    }
  }

  // Fade background slightly for trailing effect
  seg.fade_to_black_by(40);

  // Update and draw particles
  int activeCount = 0;
  uint32_t currentMillis = seg.now;
  for (int i = 0; i < MAX_LAVA_PARTICLES; i++) {
    if (!lavaParticles[i].active)
      continue;
    activeCount++;

    // Keep particle count on target by deactivating excess particles
    if (activeCount > numParticles) {
      lavaParticles[i].active = false;
      activeCount--;
      continue;
    }

    LavaParticle *p = &lavaParticles[i];

    // Physics update
    p->x += p->vx;
    p->y += p->vy;

    // Optional particle/blob attraction
    if (seg.check2) {
      for (int j = 0; j < MAX_LAVA_PARTICLES; j++) {
        if (i == j || !lavaParticles[j].active)
          continue;

        LavaParticle *other = &lavaParticles[j];

        // Skip attraction if moving in same vertical direction (both up or both down)
        if ((p->vy < 0 && other->vy < 0) || (p->vy > 0 && other->vy > 0))
          continue;

        float dx = other->x - p->x;
        float dy = other->y - p->y;

        // Apply weak horizontal attraction only
        float attractRange = p->size + other->size;
        float distSq = dx * dx + dy * dy;
        float attractRangeSq = attractRange * attractRange;
        if (distSq > 0 && distSq < attractRangeSq) {
          float dist = sqrtf(distSq);  // Only compute sqrt when needed
          float force = (1.0f - (dist / attractRange)) * 0.0001f;
          p->vx += (dx / dist) * force;
        }
      }
    }

    // Horizontal oscillation (makes it more organic)
    float damping = wf_map(seg.custom2, 0, 255, 97, 87) / 100.0f;
    p->vx += sinf((currentMillis / 1000.0f + i) * 0.5f) * 0.002f;  // Reduced oscillation
    p->vx *= damping;  // damping for more or less horizontal drift

    // Bounce off sides (don't affect vertical velocity)
    if (p->x < 0) {
      p->x = 0;
      p->vx = fabsf(p->vx);  // reverse horizontal
    }
    if (p->x >= cols) {
      p->x = cols - 1;
      p->vx = -fabsf(p->vx);  // reverse horizontal
    }

    // Adjust rise/fall velocity depending on approx distance from heat source (at bottom)
    // In top 1/4th of rows...
    if (p->y < rows * .25f) {
      if (p->vy >= 0) {  // if going down, delay the particles so they won't go down immediately
        if (p->delayTop > 0 && p->idleTop) {
          p->vy = 0.0f;
          p->delayTop--;
          p->idleTop = true;
        } else {
          p->vy = 0.01f;
          p->delayTop = hw_random16(MAX_TOP_FPS_DELAY);
          p->idleTop = false;
        }
      } else if (p->vy <= 0) {  // if going up, slow down the rise rate
        p->vy = -0.03f;
      }
    }

    // In next 1/4th of rows...
    if (p->y <= rows * .50f && p->y >= rows * .25f) {
      if (p->vy > 0) {  // if going down, speed up the fall rate
        p->vy = 0.03f;
      } else if (p->vy <= 0) {  // if going up, speed up the rise rate a little more
        p->vy = -0.05f;
      }
    }

    // In next 1/4th of rows...
    if (p->y <= rows * .75f && p->y >= rows * .50f) {
      if (p->vy > 0) {  // if going down, speed up the fall rate a little more
        p->vy = 0.04f;
      } else if (p->vy <= 0) {  // if going up, speed up the rise rate
        p->vy = -0.03f;
      }
    }

    // In bottom 1/4th of rows...
    if (p->y > rows * .75f) {
      if (p->vy >= 0) {  // if going down, slow down the fall rate
        p->vy = 0.02f;
      } else if (p->vy <= 0) {  // if going up, delay the particles so they won't go up immediately
        if (p->delayBottom > 0 && p->idleBottom) {
          p->vy = 0.0f;
          p->delayBottom--;
          p->idleBottom = true;
        } else {
          p->vy = -0.01f;
          p->delayBottom = hw_random16(MAX_BOTTOM_FPS_DELAY);
          p->idleBottom = false;
        }
      }
    }

    // Boundary handling with reversal of direction
    // When reaching TOP (y=0 area), reverse to fall back down, but need to delay first
    if (p->y <= 0.5f * p->size) {
      p->y = 0.5f * p->size;
      if (p->vy < 0) {
        p->vy = 0.005f;  // set to a tiny positive value to start falling very slowly
        p->idleTop = true;
      }
    }

    // When reaching BOTTOM (y=rows-1 area), reverse to rise back up, but need to delay first
    if (p->y >= rows - 0.5f * p->size) {
      p->y = rows - 0.5f * p->size;
      if (p->vy > 0) {
        p->vy = -0.005f;  // set to a tiny negative value to start rising very slowly
        p->idleBottom = true;
      }
    }

    // Get color
    uint32_t color;
    // Upstream scales the index by the segment length: see PORTING.md, 43.
    color = seg.color_from_palette(p->hue, false, seg.palette_solid_wrap(), 0);

    // Extract RGB and apply life/opacity
    uint8_t w = (W(color) * 255) >> 8;
    uint8_t r = (R(color) * 255) >> 8;
    uint8_t g = (G(color) * 255) >> 8;
    uint8_t b = (B(color) * 255) >> 8;

    // Draw blob with sub-pixel accuracy using bilinear distribution
    float sizeSq = p->size * p->size;

    // Get fractional offsets of particle center
    float fracX = p->x - floorf(p->x);
    float fracY = p->y - floorf(p->y);
    int centerX = static_cast<int>(floorf(p->x));
    int centerY = static_cast<int>(floorf(p->y));

    for (int dy = -static_cast<int>(p->size) - 1; dy <= static_cast<int>(p->size) + 1; dy++) {
      for (int dx = -static_cast<int>(p->size) - 1; dx <= static_cast<int>(p->size) + 1; dx++) {
        int px = centerX + dx;
        int py = centerY + dy;

        if (px < 0 || px >= cols || py < 0 || py >= rows)
          continue;

        // Sub-pixel distance: measure from true float center to pixel center
        float subDx = dx - fracX;  // distance from true center to this pixel's center
        float subDy = dy - fracY;
        float distSq = subDx * subDx + subDy * subDy;

        if (distSq < sizeSq) {
          float intensity = 1.0f - (distSq / sizeSq);
          intensity = intensity * intensity;  // smooth falloff

          uint8_t bw = static_cast<uint8_t>(w * intensity);
          uint8_t br = static_cast<uint8_t>(r * intensity);
          uint8_t bg = static_cast<uint8_t>(g * intensity);
          uint8_t bb = static_cast<uint8_t>(b * intensity);

          uint32_t existing = seg.get_pixel_color_xy(px, py);
          uint32_t newColor = RGBW32(br, bg, bb, bw);
          seg.set_pixel_color_xy(px, py, color_add(existing, newColor, preserveColorRatio));
        }
      }
    }
  }
}
#endif

#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_MAGMA
/*
/  Magma effect
*   2D magma/lava animation
*   Adapted from FireLamp_JeeUI implementation (https://github.com/DmytroKorniienko/FireLamp_JeeUI/tree/dev)
*   Original idea by SottNick, remastered by kostyamat
*   Adapted to WLED by Bob Loeffler and claude.ai
*   First slider (speed) is for the speed or flow rate of the moving magma.
*   Second slider (intensity) is for the height of the magma.
*   Third slider (lava bombs) is for the number of lava bombs (particles).  The max # is 1/2 the number of columns on the 2D matrix.
*   Fourth slider (gravity) is for how high the lava bombs will go.
*   The checkbox (check2) is for whether the lava bombs can be seen in the magma or behind it.
*
*   FireLamp_JeeUI is licensed under the GNU General Public License v3.0.
*/

// Draw the magma
void drawMagma(Segment &seg, const uint16_t width, const uint16_t height, float *ff_y, float *ff_z,
               uint8_t *shiftHue) {
  // Noise parameters - adjust these for different magma characteristics
  // deltaValue: higher = more detailed/turbulent magma
  // deltaHue: higher = taller magma structures
  constexpr uint8_t magmaDeltaValue = 12U;
  constexpr uint8_t magmaDeltaHue = 10U;

  uint16_t ff_y_int = static_cast<uint16_t>(*ff_y);
  uint16_t ff_z_int = static_cast<uint16_t>(*ff_z);

  for (uint16_t i = 0; i < width; i++) {
    for (uint16_t j = 0; j < height; j++) {
      // Generate Perlin noise value (0-255)
      uint8_t noise = perlin8(i * magmaDeltaValue, (j + ff_y_int + hw_random8(2)) * magmaDeltaHue, ff_z_int);
      uint8_t paletteIndex = qsub8(noise, shiftHue[j]);  // Apply the vertical fade gradient
      CRGB col = seg.color_from_palette(paletteIndex, false, seg.palette_solid_wrap(), 0);  // Get color from palette
      seg.add_pixel_color_xy(i, height - 1 - j, col);  // magma rises from bottom of display
    }
  }
}

// Move and draw lava bombs (particles)
void drawLavaBombs(Segment &seg, const uint16_t width, const uint16_t height, float *particleData, float gravity,
                   uint8_t particleCount) {
  for (uint16_t i = 0; i < particleCount; i++) {
    uint16_t idx = i * 4;

    particleData[idx + 3] -= gravity;
    particleData[idx + 0] += particleData[idx + 2];
    particleData[idx + 1] += particleData[idx + 3];

    float posX = particleData[idx + 0];
    float posY = particleData[idx + 1];

    if (posY > height + height / 4) {
      particleData[idx + 3] = -particleData[idx + 3] * 0.8f;
    }

    if (posY < static_cast<float>(height / 8) - 1.0f || posX < 0 || posX >= width) {
      particleData[idx + 0] = hw_random(0, width * 100) / 100.0f;
      particleData[idx + 1] = hw_random(0, height * 25) / 100.0f;
      particleData[idx + 2] = hw_random(-75, 75) / 100.0f;

      float baseVelocity = hw_random(60, 120) / 100.0f;
      if (hw_random8() < 50) {
        baseVelocity *= 1.6f;
      }
      particleData[idx + 3] = baseVelocity;
      continue;
    }

    int16_t xi = static_cast<int16_t>(posX);
    int16_t yi = static_cast<int16_t>(posY);

    if (xi >= 0 && xi < width && yi >= 0 && yi < height) {
      // Get a random color from the current palette
      uint8_t randomIndex = hw_random8(64, 128);
      CRGB pcolor = ColorFromPalette(seg.palette_ref(), randomIndex, 255, LINEARBLEND);

      // Pre-calculate anti-aliasing weights
      float xf = posX - xi;
      float yf = posY - yi;
      float ix = 1.0f - xf;
      float iy = 1.0f - yf;

      uint8_t w0 = 255 * ix * iy;
      uint8_t w1 = 255 * xf * iy;
      uint8_t w2 = 255 * ix * yf;
      uint8_t w3 = 255 * xf * yf;

      int16_t yFlipped = height - 1 - yi;  // Flip Y coordinate

      seg.add_pixel_color_xy(xi, yFlipped, pcolor.scale8(w0));
      if (xi + 1 < width)
        seg.add_pixel_color_xy(xi + 1, yFlipped, pcolor.scale8(w1));
      if (yFlipped - 1 >= 0)
        seg.add_pixel_color_xy(xi, yFlipped - 1, pcolor.scale8(w2));
      if (xi + 1 < width && yFlipped - 1 >= 0)
        seg.add_pixel_color_xy(xi + 1, yFlipped - 1, pcolor.scale8(w3));
    }
  }
}

void mode_2D_magma(Segment &seg) {
  if (!seg.is_2d())
    FX_FALLBACK_STATIC;  // not a 2D set-up
  const uint16_t width = seg.width();
  const uint16_t height = seg.height();
  // Upstream has no cap and wraps to 0 from 512 columns: see PORTING.md, 43.
  const uint8_t MAGMA_MAX_PARTICLES = std::min(width / 2, 255);
  if (MAGMA_MAX_PARTICLES < 2)
    FX_FALLBACK_STATIC;                     // matrix too narrow for lava bombs
  constexpr size_t SETTINGS_SUM_BYTES = 4;  // 4 bytes for settings sum

  // Allocate memory: particles (4 floats each) + 2 floats for noise counters + shiftHue cache + settingsSum
  const uint16_t dataSize =
      (MAGMA_MAX_PARTICLES * 4 + 2) * sizeof(float) + height * sizeof(uint8_t) + SETTINGS_SUM_BYTES;
  if (!seg.allocate_data(dataSize))
    FX_FALLBACK_STATIC;  // allocation failed

  float *particleData = reinterpret_cast<float *>(seg.data);
  float *ff_y = &particleData[MAGMA_MAX_PARTICLES * 4];
  float *ff_z = &particleData[MAGMA_MAX_PARTICLES * 4 + 1];
  uint32_t *settingsSumPtr = reinterpret_cast<uint32_t *>(&particleData[MAGMA_MAX_PARTICLES * 4 + 2]);
  uint8_t *shiftHue = reinterpret_cast<uint8_t *>(settingsSumPtr) + SETTINGS_SUM_BYTES;

  // Check if settings changed
  uint32_t settingsKey = static_cast<uint32_t>(seg.speed) | (static_cast<uint32_t>(seg.intensity) << 8) |
                         (static_cast<uint32_t>(seg.custom1) << 16) | (static_cast<uint32_t>(seg.custom2) << 24);
  bool settingsChanged = (*settingsSumPtr != settingsKey);

  if (seg.call == 0 || settingsChanged) {
    // Intensity slider controls magma height
    uint16_t intensity = seg.intensity;
    uint16_t fadeRange = wf_map(intensity, 0, 255, height / 3, height);

    // shiftHue controls the vertical color gradient (magma fades out toward top)
    for (uint16_t j = 0; j < height; j++) {
      if (j < fadeRange) {
        // prevent division issues and ensure smooth gradient
        if (fadeRange > 1) {
          shiftHue[j] = static_cast<uint8_t>(j * 255 / (fadeRange - 1));
        } else {
          shiftHue[j] = 0;  // Single row magma = no fade
        }
      } else {
        shiftHue[j] = 255;
      }
    }

    // Initialize all particles
    for (uint16_t i = 0; i < MAGMA_MAX_PARTICLES; i++) {
      uint16_t idx = i * 4;
      particleData[idx + 0] = hw_random(0, width * 100) / 100.0f;
      particleData[idx + 1] = hw_random(0, height * 25) / 100.0f;
      particleData[idx + 2] = hw_random(-75, 75) / 100.0f;

      float baseVelocity = hw_random(60, 120) / 100.0f;
      if (hw_random8() < 50) {
        baseVelocity *= 1.6f;
      }
      particleData[idx + 3] = baseVelocity;
    }
    *ff_y = 0.0f;
    *ff_z = 0.0f;
    *settingsSumPtr = settingsKey;
  }

  // Speed control
  float speedfactor = seg.speed / 255.0f;
  speedfactor = speedfactor * speedfactor * 1.5f;
  if (speedfactor < 0.001f)
    speedfactor = 0.001f;

  // Gravity control
  float gravity = wf_map(seg.custom2, 0, 255, 5, 20) / 100.0f;

  // Number of particles (lava bombs)
  uint8_t particleCount = wf_map(seg.custom1, 0, 255, 0, MAGMA_MAX_PARTICLES);
  particleCount = constrain(particleCount, 0, MAGMA_MAX_PARTICLES);

  // Draw lava bombs in front of magma (or behind it)
  if (seg.check2) {
    drawMagma(seg, width, height, ff_y, ff_z, shiftHue);
    seg.fade_to_black_by(70);  // Dim the entire display to create trailing effect
    if (particleCount > 0)
      drawLavaBombs(seg, width, height, particleData, gravity, particleCount);
  } else {
    if (particleCount > 0)
      drawLavaBombs(seg, width, height, particleData, gravity, particleCount);
    seg.fade_to_black_by(70);  // Dim the entire display to create trailing effect
    drawMagma(seg, width, height, ff_y, ff_z, shiftHue);
  }

  // noise counters based on speed slider
  *ff_y += speedfactor * 2.0f;
  *ff_z += speedfactor;
  // Kept in the 16 bits they are read as, which upstream does not do: see PORTING.md, 43.
  if (*ff_y >= 65536.0f)
    *ff_y -= 65536.0f;
  if (*ff_z >= 65536.0f)
    *ff_z -= 65536.0f;

  seg.step++;
}
#endif

const EffectInfo ENTRIES[] = {
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_DIFFUSION_FIRE
    // Upstream's groups are one too far along, ";;Color;;2;": see PORTING.md, 43.
    {"Diffusion Fire@!,Spark rate,Diffusion Speed,Turbulence,,Use palette;Color;!;2;pal=35", mode_diffusionfire},
#endif
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_LAVA_LAMP
    {"Lava Lamp@,# of blobs,Blob size,H. Damping,,,Attract,Keep Color Ratio;;!;2;ix=64,c2=192,o2=1,o3=1,pal=47",
     mode_2D_lavalamp},
#endif
#if WLED_FX_DEFAULT_ENABLE || WLED_FX_FX_MAGMA
    {"Magma@Flow rate,Magma height,Lava bombs,Gravity,,,Bombs in front;;!;2;ix=192,c2=32,o2=1,pal=35", mode_2D_magma},
#endif
};
constexpr size_t ENTRY_COUNT = sizeof(ENTRIES) / sizeof(ENTRIES[0]);

}  // namespace

// extern first: a bare `const` at namespace scope has internal linkage and the
// generated group table below would not be able to see it.
extern const EffectGroup EFFECT_GROUP_2D_C;
const EffectGroup EFFECT_GROUP_2D_C{"2d_c", ENTRIES, ENTRY_COUNT};

}  // namespace wled_fx
}  // namespace esphome

#endif  // WLED_FX_GROUP_2D_C
