#ifndef WLED_FX_RENDER_H
#define WLED_FX_RENDER_H

/* Render a wled_fx effect on the host, into a buffer, for another program.
 *
 * The same engine and effects the firmware runs, built for a desktop by the
 * simulator's CMake project as the static library `wled_fx_render`. Another
 * CMake project links it with
 *
 *     add_subdirectory(path/to/esphome-wled-fx/tools/sim wled_fx EXCLUDE_FROM_ALL)
 *     target_link_libraries(my_tool PRIVATE wled_fx::render)
 *
 * and includes this header, which is plain C so any language with a C FFI can
 * call it too. tools/sim/render/example/ is such a project, built in CI.
 *
 * A render is deterministic: the same spec gives the same bytes on every run
 * and every machine the simulator's golden hashes agree on. With the preview
 * timing from wled_fx_render_preview_spec(), an effect's frames are byte for
 * byte the gallery's (`wled_fx_sim --anim`, seed 0xC0FFEE, clock from 1000 ms).
 *
 * The engine keeps its random generator and its custom palettes in globals,
 * so one process renders one spec at a time. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Raised when a field is added to the spec or a call is added here. 1: this
 * header as first released. */
#define WLED_FX_RENDER_VERSION 1

typedef enum {
  /* Three bytes a pixel: R, G, B. */
  WLED_FX_RENDER_RGB888 = 0,
  /* One native-endian uint16_t a pixel, red in the top five bits, packed the
   * way the firmware packs a frame for a hub75 panel or an LVGL canvas. */
  WLED_FX_RENDER_RGB565 = 1,
} wled_fx_render_format;

/* What to render. Fill it with wled_fx_render_default_spec() or
 * wled_fx_render_preview_spec() and change what you need; -1 in a control
 * leaves the effect's own default, as a firmware that never pins it would. */
typedef struct {
  const char *effect;     /* registered name, as in the README and the gallery */
  uint16_t width;         /* a strip is width x 1 */
  uint16_t height;

  int speed;              /* 0 to 255, or -1 */
  int intensity;          /* 0 to 255, or -1 */
  int custom1;            /* 0 to 255, or -1 */
  int custom2;            /* 0 to 255, or -1 */
  int custom3;            /* 0 to 31, or -1 */
  int check1;             /* 0 or 1, or -1 */
  int check2;
  int check3;
  int palette;            /* palette ID 0 to 71, or -1. Ignored when team_count is set */
  int map1d2d;            /* WLED's "Expand 1D FX" mapping for a 1D effect on a matrix, or -1 */

  /* Colour slots 1 to 3, 0x00RRGGBB, used where the matching bit of
   * colors_set is on (bit 0 for slot 1); the others keep the engine's
   * defaults. */
  uint32_t colors[3];
  uint8_t colors_set;

  /* A custom gradient: 2 to 18 colours, 0x00RRGGBB, spread evenly from one end
   * to the other exactly as set_custom_palette_colors() builds palette "Team"
   * on the firmware. The render runs on it. Null or 0 for none. */
  const uint32_t *team_colors;
  size_t team_count;

  const char *text;       /* for the text effects; null is empty */

  uint32_t seed;          /* the engine's random generator is seeded with this */
  uint32_t start_ms;      /* the effect clock at the first rendered frame */
  uint32_t step_ms;       /* effect time between frames, 1 or more */
  int warmup;             /* frames rendered first and not written */
  int frames;             /* frames written to the buffer */

  wled_fx_render_format format;

  /* The firmware's output stage, applied to every written pixel: gamma (1.0 is
   * none, the gallery's frames; 2.2 is the firmware's default), then a linear
   * brightness 0 to 255 (255 is none). */
  float gamma;
  uint8_t brightness;
} wled_fx_render_spec;

/* Results. Zero is success; everything else is a negative code. */
#define WLED_FX_RENDER_OK 0
#define WLED_FX_RENDER_BAD_SPEC (-1)        /* a field out of range, or a null effect */
#define WLED_FX_RENDER_UNKNOWN_EFFECT (-2)  /* no effect by that name */
#define WLED_FX_RENDER_BUFFER_TOO_SMALL (-3)
#define WLED_FX_RENDER_NO_MEMORY (-4)       /* the canvas could not be allocated */

/* Plain defaults: the effect's own controls, seed 0xC0FFEE, the clock from
 * 1000 ms at 23 ms a frame (WLED's 42 fps), one frame, RGB888, no gamma. */
void wled_fx_render_default_spec(wled_fx_render_spec *spec, const char *effect, uint16_t width,
                                 uint16_t height);

/* The gallery's preview of this effect: the defaults above with the frame
 * count, warm-up and clock `wled_fx_sim --anim` uses for it, so the frames are
 * the gallery's own. */
void wled_fx_render_preview_spec(wled_fx_render_spec *spec, const char *effect, uint16_t width,
                                 uint16_t height);

/* Bytes one frame takes in the spec's format, and the whole render. */
size_t wled_fx_render_frame_bytes(const wled_fx_render_spec *spec);
size_t wled_fx_render_buffer_bytes(const wled_fx_render_spec *spec);

/* Renders the spec into `out`, frames one after another, rows top to bottom.
 * `out_size` must be at least wled_fx_render_buffer_bytes(spec). */
int wled_fx_render(const wled_fx_render_spec *spec, void *out, size_t out_size);

/* The registered effects, in the simulator's order, and the fixed palettes.
 * Names are static strings; an index past the end gives null. */
size_t wled_fx_render_effect_count(void);
const char *wled_fx_render_effect_name(size_t index);
size_t wled_fx_render_palette_count(void);
const char *wled_fx_render_palette_name(size_t id);

#ifdef __cplusplus
}
#endif

#endif /* WLED_FX_RENDER_H */
