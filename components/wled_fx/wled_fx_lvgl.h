#pragma once

#include "esphome/core/defines.h"

// USE_LVGL_CANVAS, not USE_LVGL: LVGL compiles its canvas widget only when a
// configuration asks for it, which a wled_fx layer does (in __init__.py), so a
// build with LVGL and no layer leaves this file out.
#if defined(USE_DISPLAY) && defined(USE_LVGL_CANVAS)
#include <lvgl.h>

#include "esphome/components/lvgl/lvgl_esphome.h"
#include "wled_fx.h"

namespace esphome {
namespace wled_fx {

/* The LVGL layer: the effect draws into an LVGL canvas while LVGL keeps the
 * panel, so labels, images and overlays stay on screen over or under it.
 *
 * It is the display front end with a different last step. The frame clock,
 * start() and stop(), autostart, on_start and on_stop, the controls, the
 * entities and the profiler are WledFxDisplay's; what changes is where the
 * frame goes. Instead of a draw_pixels_at() to a display, the 32 bit canvas is
 * converted straight into the LVGL canvas's own RGB565 draw buffer and the
 * canvas is invalidated. LVGL then redraws that area with whatever sits over
 * it and flushes it to the display in its own loop, through the same driver
 * it uses for everything else. Nothing here pauses LVGL or touches the display.
 *
 * The canvas is either one the configuration already has (an `lvgl` canvas
 * widget, whose buffer LVGL allocated), or one this class creates on a page at
 * setup with its buffer from LVGL's allocator, which is PSRAM first. Either
 * way that buffer is the frame: there is no frame buffer of wled_fx's own, so
 * the layer costs the engine canvas and nothing else.
 *
 * A frame is skipped, render included, while lv_obj_is_visible() says no: the
 * canvas or a parent hidden, or its page not the one showing. A stopped layer
 * has its loop parked, as the display front end does.
 *
 * Blend `under` puts the canvas below its siblings and `over` above them, at
 * setup and again on every start(), because a firmware that brings something
 * to the front in between moves the canvas too. Opacity is the canvas's
 * image_opa, which LVGL applies as it draws the canvas over whatever is under
 * it. A stopped layer, and one whose master output is off, is fully
 * transparent rather than black or frozen, so the board shows as if the effect
 * were not there; it shows again with the first frame written after that. */
class WledFxLvgl : public WledFxDisplay {
 public:
  enum class Blend : uint8_t { UNDER, OVER };

  /* An existing canvas widget. A pointer to the variable holding it, because
   * the LVGL code that creates the widget and the code that wires this up are
   * both in the generated setup and either can come first. */
  void set_canvas_slot(lv_obj_t **slot) { this->canvas_slot_ = slot; }
  // Or a canvas this class creates on `page` at x, y, sized by set_dimensions().
  void set_page(lvgl::LvPageType *page) { this->page_ = page; }
  void set_position(int x, int y) {
    this->x_ = x;
    this->y_ = y;
  }
  void set_blend(Blend blend) { this->blend_ = blend; }
  // The canvas's image_opa. Applies at once when the layer is already up.
  void set_opacity(uint8_t opacity);
  uint8_t opacity() const { return this->opacity_; }

  lv_obj_t *canvas() const { return this->canvas_; }
  /* Puts the canvas under or over its siblings again. start() calls it; a
   * firmware that reorders the page while the layer runs can call it too. */
  void apply_z_order();

  void dump_config() override;

 protected:
  bool size_output_() override;
  bool attach_output_() override;
  bool output_visible_() override;
  void write_frame_() override;
  uint32_t convert_frame_(const uint8_t *lut) override;
  void blank_output_(bool blank) override;
  void on_started_() override;
  void on_stopped_() override;
  // Puts image_opa at opacity_ when showing, at fully transparent when not.
  void show_(bool show);

  lv_obj_t **canvas_slot_{nullptr};
  lvgl::LvPageType *page_{nullptr};
  lv_obj_t *canvas_{nullptr};
  // The canvas's draw buffer: what the frame is written into, and its row pitch.
  lv_draw_buf_t *draw_buf_{nullptr};
  size_t stride_px_{0};
  int x_{0};
  int y_{0};
  Blend blend_{Blend::UNDER};
  uint8_t opacity_{255};
  /* Whether the canvas is drawn at all. It is not until a frame has been
   * written into it, and not while the layer is stopped or the output is off. */
  bool showing_{false};
  // True when this class created the canvas, for dump_config.
  bool created_{false};
};

/* The layer's part of the stated surface (api.h, level 3). Here rather than in
 * api.h so that it follows the class whichever header is included first. */
namespace api {

using Layer = WledFxLvgl;

// The canvas object the effect draws into, to hide, show or move it.
inline lv_obj_t *canvas(const Layer *l) { return l->canvas(); }
// The canvas's opacity as LVGL draws it over what is under it, 0 to 255.
inline void set_opacity(Layer *l, uint8_t opacity) { l->set_opacity(opacity); }
/* Puts the canvas back under (or over) its siblings, as `blend` says. start()
 * does it; call it after bringing another widget to the front while the layer
 * runs. */
inline void apply_z_order(Layer *l) { l->apply_z_order(); }

}  // namespace api
}  // namespace wled_fx
}  // namespace esphome

#endif  // USE_DISPLAY && USE_LVGL_CANVAS
