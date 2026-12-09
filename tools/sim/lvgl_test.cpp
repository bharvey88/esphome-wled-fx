// Tests for the LVGL layer (WledFxLvgl, components/wled_fx/wled_fx_lvgl.cpp):
// the RGB565 it writes into an LVGL canvas's draw buffer, the canvas it creates
// on a page, z-order, opacity, and that a hidden, stopped or switched off layer
// renders nothing and allocates nothing.
//
// WledFxLvgl is built here for real, with USE_DISPLAY, USE_LVGL and
// USE_LVGL_CANVAS, against the stubs in esphome_stub/: lvgl.h is the handful of LVGL 9.6 calls the
// layer makes, over a tree of objects this file builds and reads back. LVGL's
// own drawing is not here; what LVGL makes of the buffer and the opacity is
// tools/snapshot/lvgl_layer.yaml's job, on the real LVGL.
//
// Expected values do not come from the code under test. The RGB565 words for
// one colour are worked out by hand in the comments next to them; a whole
// frame is checked against a fresh Engine's frame 0 packed by a converter
// written out again in this file; z-order is read back as child indices.
//
// Exit status is the number of failures.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "alloc_count.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "wled_fx.h"

#if !defined(WLED_FX_API_LEVEL) || WLED_FX_API_LEVEL < 3
#error "api.h does not have the LVGL layer"
#endif

namespace esphome {
Application App;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
namespace {
uint32_t now_ms = 0;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
}  // namespace
uint32_t millis() { return now_ms; }
uint32_t micros() { return now_ms * 1000u; }
}  // namespace esphome

namespace fx = esphome::wled_fx::api;
using esphome::App;
using esphome::now_ms;
using esphome::lvgl::LvPageType;
using esphome::wled_fx::Engine;
using esphome::wled_fx::WledFxLvgl;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
  printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
  if (!ok)
    failures++;
}

std::string hex(unsigned v) {
  char buf[16];
  snprintf(buf, sizeof(buf), "0x%04X", v);
  return buf;
}

/* 0xFF8040 at gamma 1.0 and full brightness:
 *   red   0xFF & 0xF8 = 0xF8, << 8           = 0xF800
 *   green 0x80 & 0xFC = 0x80, << 3           = 0x0400
 *   blue  0x40 >> 3   = 0x08                 = 0x0008
 *                                              0xFC08 */
constexpr uint32_t ORANGE = 0xFF8040;
constexpr uint16_t ORANGE_565 = 0xFC08;
/* max_brightness 128 scales each channel by (v * 129) >> 8:
 *   0xFF -> 32895 >> 8 = 128 = 0x80, 0x80 -> 16512 >> 8 = 64 = 0x40,
 *   0x40 -> 8256 >> 8 = 32 = 0x20
 * so 0x80 << 8 = 0x8000, 0x40 << 3 = 0x0200, 0x20 >> 3 = 0x0004: 0x8204. */
constexpr uint16_t ORANGE_565_MAX128 = 0x8204;
/* Master brightness 128 as well, applied before the cap: 0x80, 0x40, 0x20
 * becomes 0x40, 0x20, 0x10, so 0x4000 | 0x0100 | 0x0002 = 0x4102. */
constexpr uint16_t ORANGE_565_BOTH128 = 0x4102;

// A frame-0 picture packed by hand: top five bits of red, six of green, five of blue.
std::vector<uint16_t> pack565(Engine &e) {
  std::vector<uint16_t> out;
  const uint32_t *px = e.canvas().pixels();
  for (size_t i = 0; i < e.canvas().size(); i++) {
    const unsigned r = (px[i] >> 16) & 0xFF, g = (px[i] >> 8) & 0xFF, b = px[i] & 0xFF;
    out.push_back(static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)));
  }
  return out;
}

/* The display, its active screen and one page on it, which is that screen. A
 * label sits on the screen before any layer, as the YAML's widgets would. */
struct World {
  lv_display_t display;
  lv_obj_t *screen;
  lv_obj_t *label;
  LvPageType page;

  World(int w, int h) {
    this->display.hor_res = w;
    this->display.ver_res = h;
    this->screen = lv_stub_object(nullptr, &this->display);
    this->display.active_screen = this->screen;
    this->label = lv_stub_object(this->screen, nullptr);
    this->page.obj = this->screen;
  }
};

struct Rig {
  WledFxLvgl fx;

  explicit Rig(uint32_t interval) {
    this->fx.set_gamma(1.0f);
    this->fx.set_layout_2d(true);
    this->fx.set_include_1d_effects(true);
    this->fx.set_frame_interval(interval);
    this->fx.set_autostart(true);
  }
  void tick() {
    App.loop_component_start_time_ = now_ms;
    if (this->fx.stub_looping())
      this->fx.loop();
    now_ms += App.get_loop_interval();
  }
  void idle(uint32_t ms) {
    const uint32_t until = now_ms + ms;
    while (static_cast<int32_t>(until - now_ms) > 0)
      this->tick();
  }
  lv_obj_t *canvas() { return this->fx.canvas(); }
  uint16_t word(int x, int y) {
    const lv_draw_buf_t *b = this->canvas()->draw_buf;
    uint16_t v;
    memcpy(&v, b->data + static_cast<size_t>(y) * b->header.stride + static_cast<size_t>(x) * 2, 2);
    return v;
  }
  bool all(uint16_t want, int w, int h) {
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
        if (this->word(x, y) != want)
          return false;
    return true;
  }
};

// Everything a test makes lives to the end, as a component does on a device.
template<typename T, typename... A> T &keep(A &&...args) {
  static auto *const kept = new std::vector<void *>();
  T *t = new T(std::forward<A>(args)...);
  kept->push_back(t);
  return *t;
}

void reset_world() {
  now_ms = 100000;
  App.loop_interval_ = 16;
}

void test_page_layer_under() {
  printf("a 20x10 layer created on a page at 4,6, blend under\n");
  reset_world();
  World &w = keep<World>(64, 32);
  Rig &r = keep<Rig>(33);
  r.fx.set_page(&w.page);
  r.fx.set_position(4, 6);
  r.fx.set_dimensions(20, 10);
  r.fx.set_opacity(200);
  check(r.fx.set_effect_by_name("Solid"), "Solid is selectable");
  r.fx.set_color_slot(0, ORANGE);
  r.fx.setup();
  check(!r.fx.is_failed(), "setup() succeeds");
  lv_obj_t *c = r.canvas();
  check(c != nullptr && c->parent == w.screen, "the canvas is created on the page's screen");
  check(c->x == 4 && c->y == 6 && c->w == 20 && c->h == 10, "at 4,6, 20x10");
  check(!(c->flags & LV_OBJ_FLAG_CLICKABLE), "not clickable, so it never takes a touch from the widgets on it");
  const lv_draw_buf_t *b = c->draw_buf;
  check(b != nullptr && b->header.cf == LV_COLOR_FORMAT_RGB565 && b->header.w == 20 && b->header.h == 10,
        "its draw buffer is RGB565, 20x10");
  // The stub pads rows to 64 bytes: 20 pixels is 40 bytes, so 64, which is 32 words.
  check(b->header.stride == 64, "with a 64 byte stride, so rows are padded");
  check(lv_obj_get_index(c) == 0 && lv_obj_get_index(w.label) == 1, "under: the canvas is child 0, the label 1");
  check(c->image_opa == LV_OPA_TRANSP, "nothing is drawn before the first frame (image_opa 0)");
  check(r.all(0x0000, 20, 10), "and the buffer is cleared to black, not left as the allocator had it");

  r.tick();
  check(r.all(ORANGE_565, 20, 10), "first frame: every pixel is 0xFF8040 as RGB565 " + hex(ORANGE_565) +
                                        " (read " + hex(r.word(0, 0)) + ")");
  check(c->image_opa == 200, "and the canvas shows at the configured opacity, 200");
  const uint32_t inval = c->invalidations;

  // Something in the padding, and one more frame: the layer writes 20 words a row, not 32.
  for (int y = 0; y < 10; y++)
    for (int x = 20; x < 32; x++) {
      const uint16_t mark = 0xABCD;
      memcpy(c->draw_buf->data + y * 64 + x * 2, &mark, 2);
    }
  r.idle(33);
  bool padding = true;
  for (int y = 0; y < 10; y++)
    for (int x = 20; x < 32; x++)
      padding = padding && r.word(x, y) == 0xABCD;
  check(padding, "the row padding past pixel 20 is left alone");
  check(c->invalidations > inval, "each frame invalidates the canvas");

  fx::set_max_brightness(&r.fx, 128);
  r.idle(33);
  check(r.all(ORANGE_565_MAX128, 20, 10), "max_brightness 128: " + hex(ORANGE_565_MAX128) + " (read " +
                                              hex(r.word(0, 0)) + ")");
  r.fx.set_output_brightness(128);
  r.idle(33);
  check(r.all(ORANGE_565_BOTH128, 20, 10), "master brightness 128 under max_brightness 128: " +
                                               hex(ORANGE_565_BOTH128) + " (read " + hex(r.word(0, 0)) + ")");

  fx::set_opacity(&r.fx, 77);
  check(c->image_opa == 77, "set_opacity() applies at once");
  check(fx::canvas(&r.fx) == c, "api canvas() is the canvas");
}

void test_frame_matches_engine() {
  printf("a whole frame of DNA against a fresh engine's frame 0, packed by hand\n");
  reset_world();
  World &w = keep<World>(64, 32);
  Rig &r = keep<Rig>(33);
  r.fx.set_page(&w.page);
  r.fx.set_dimensions(24, 16);
  check(r.fx.set_effect_by_name("DNA"), "DNA is selectable");
  r.fx.setup();
  const uint32_t at = now_ms;
  r.tick();
  Engine e;
  e.init(24, 16);
  e.set_effect("DNA");
  e.segment().palette = r.fx.engine().segment().palette;
  e.render(at);
  const std::vector<uint16_t> want = pack565(e);
  bool same = true;
  bool lit = false;
  for (int y = 0; y < 16; y++)
    for (int x = 0; x < 24; x++) {
      same = same && r.word(x, y) == want[static_cast<size_t>(y) * 24 + x];
      lit = lit || want[static_cast<size_t>(y) * 24 + x] != 0;
    }
  check(lit, "frame 0 of DNA has something lit");
  check(same, "every word in the canvas is that frame as RGB565");
}

void test_existing_canvas_over() {
  printf("an existing 80x40 canvas on a 64x32 display, blend over\n");
  reset_world();
  World &w = keep<World>(64, 32);
  lv_obj_t *canvas = lv_canvas_create(w.screen);  // after the label, so child 1
  lv_obj_move_background(canvas);                 // and now child 0, under it
  lv_canvas_set_draw_buf(canvas, lv_draw_buf_create(80, 40, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO));
  static lv_obj_t *slot = nullptr;  // filled after the layer is wired, as generated setup can
  Rig &r = keep<Rig>(33);
  r.fx.set_canvas_slot(&slot);
  r.fx.set_blend(WledFxLvgl::Blend::OVER);
  r.fx.set_effect_by_name("Solid");
  r.fx.set_color_slot(0, ORANGE);
  slot = canvas;
  r.fx.setup();
  check(!r.fx.is_failed() && r.canvas() == canvas, "setup() takes the canvas from the slot");
  check(r.fx.engine().canvas().width() == 64 && r.fx.engine().canvas().height() == 32,
        "the engine is sized to what the display shows, 64x32, not the 80x40 buffer");
  check(lv_obj_get_index(canvas) == 1 && lv_obj_get_index(w.label) == 0, "over: the canvas is moved to the front");
  r.tick();
  check(r.all(ORANGE_565, 64, 32), "the 64x32 the display shows is drawn");
  bool rest = true;
  for (int y = 0; y < 40; y++)
    for (int x = 0; x < 80; x++)
      if (x >= 64 || y >= 32)
        rest = rest && r.word(x, y) == 0;
  check(rest, "the part past the display is left black");

  // Firmware brings a new widget to the front while the layer runs.
  lv_obj_t *popup = lv_stub_object(w.screen, nullptr);
  check(lv_obj_get_index(popup) == 2, "a widget added later is on top");
  fx::apply_z_order(&r.fx);
  check(lv_obj_get_index(canvas) == 2, "apply_z_order() puts the canvas back on top");
  lv_obj_move_foreground(popup);
  fx::stop(&r.fx);
  fx::start(&r.fx);
  check(lv_obj_get_index(canvas) == 2, "and so does start()");
}

void test_hidden_and_inactive() {
  printf("a hidden layer, and one on a page not showing, renders nothing\n");
  reset_world();
  World &w = keep<World>(64, 32);
  Rig &r = keep<Rig>(33);
  r.fx.set_page(&w.page);
  r.fx.set_dimensions(16, 16);
  r.fx.set_effect_by_name("DNA");  // draws from the clock, so a render shows
  r.fx.setup();
  r.idle(200);
  lv_obj_t *c = r.canvas();
  const std::vector<uint32_t> engine_before(r.fx.engine().canvas().pixels(),
                                            r.fx.engine().canvas().pixels() + 256);
  const uint32_t inval = c->invalidations;

  lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
  r.idle(1000);
  const std::vector<uint32_t> engine_hidden(r.fx.engine().canvas().pixels(),
                                            r.fx.engine().canvas().pixels() + 256);
  check(c->invalidations == inval, "hidden: no invalidation in a second");
  check(engine_hidden == engine_before, "hidden: the engine canvas did not move, so nothing rendered");
  lv_obj_remove_flag(c, LV_OBJ_FLAG_HIDDEN);

  static lv_obj_t *const other = lv_stub_object(nullptr, &w.display);  // a second screen, kept like the rest
  w.display.active_screen = other;
  r.idle(1000);
  check(c->invalidations == inval, "another page showing: no invalidation in a second");

  lv_obj_add_flag(w.screen, LV_OBJ_FLAG_HIDDEN);
  w.display.active_screen = w.screen;
  r.idle(500);
  check(c->invalidations == inval, "parent hidden: none either");
  lv_obj_remove_flag(w.screen, LV_OBJ_FLAG_HIDDEN);
  r.idle(100);
  check(c->invalidations > inval, "shown again: frames again");
}

void test_stop_and_output_off() {
  printf("stopped, and master output off: transparent, and nothing drawn\n");
  reset_world();
  World &w = keep<World>(64, 32);
  Rig &r = keep<Rig>(33);
  r.fx.set_page(&w.page);
  r.fx.set_dimensions(16, 16);
  r.fx.set_opacity(180);
  r.fx.set_effect_by_name("Solid");
  r.fx.set_color_slot(0, ORANGE);
  r.fx.setup();
  r.idle(100);
  lv_obj_t *c = r.canvas();
  check(c->image_opa == 180, "running: opacity 180");

  fx::stop(&r.fx);
  check(c->image_opa == LV_OPA_TRANSP, "stop(): the canvas goes transparent, not frozen on the last frame");
  const uint32_t inval = c->invalidations;
  r.idle(1000);
  check(c->invalidations == inval && !r.fx.stub_looping(), "stopped: loop parked, no invalidation in a second");
  fx::set_opacity(&r.fx, 150);
  check(c->image_opa == LV_OPA_TRANSP, "set_opacity() while stopped does not show it");
  fx::start(&r.fx);
  check(c->image_opa == LV_OPA_TRANSP, "start(): still transparent until a frame is in");
  r.tick();
  check(c->image_opa == 150, "the first frame shows it again, at the new opacity");

  r.fx.set_output_enabled(false);
  r.idle(100);
  check(c->image_opa == LV_OPA_TRANSP, "output off: transparent rather than black");
  const uint32_t inval_off = c->invalidations;
  r.idle(1000);
  check(c->invalidations == inval_off, "output off: no frames");
  r.fx.set_output_enabled(true);
  r.idle(40);
  check(c->image_opa == 150 && c->invalidations > inval_off, "output on: frames, at opacity 150 again");
}

void test_pacing_and_allocations() {
  printf("33 ms frames, and no allocation after the first\n");
  reset_world();
  App.loop_interval_ = 1;
  World &w = keep<World>(64, 32);
  Rig &r = keep<Rig>(33);
  r.fx.set_page(&w.page);
  r.fx.set_dimensions(64, 32);
  r.fx.set_effect_by_name("DNA");
  r.fx.setup();
  r.tick();
  lv_obj_t *c = r.canvas();
  const uint32_t inval = c->invalidations;
  const uint64_t allocs = wfsim::count_allocs([&] { r.idle(1000); });
  const uint32_t frames = c->invalidations - inval;
  // 1000 ms at one frame per 33 ms is 30 frames, or 31 when the window catches both ends.
  check(frames == 30 || frames == 31, "30 frames a second at 33 ms (" + std::to_string(frames) + ")");
  check(allocs == 0, "no allocation in a second of frames (" + std::to_string(allocs) + ")");
}

/* set_throttle(2) on a layer. 33 ms interval, 16 ms ticks: the deadlines run
 * 0, 33, 66, ... and each is served by the first tick at or after it, under
 * 16 ms late, so none is skipped. 990 ms of ticks (0 to 976) serve deadlines 0
 * to 957, 30 frames. Throttle 2 makes it 66 ms: deadlines 0 to 924, served by
 * the tick at 928, 15 frames. */
void test_throttle() {
  printf("throttle 2 halves a layer's frames\n");
  for (const uint8_t divisor : {1, 2}) {
    reset_world();
    World &w = keep<World>(64, 32);
    Rig &r = keep<Rig>(33);
    r.fx.set_page(&w.page);
    r.fx.set_dimensions(64, 32);
    r.fx.set_effect_by_name("Solid");
    fx::set_throttle(&r.fx, divisor);
    r.fx.setup();
    lv_obj_t *c = r.canvas();
    const uint32_t inval = c->invalidations;
    r.idle(990);
    const uint32_t frames = c->invalidations - inval;
    const uint32_t want = divisor == 1 ? 30 : 15;
    check(frames == want, "throttle " + std::to_string(divisor) + ": " + std::to_string(want) + " frames in 990 ms (" +
                              std::to_string(frames) + ")");
    check(fx::skipped_frames(&r.fx) == 0, "and none skipped");
  }
}

void test_refusals() {
  printf("configurations that cannot work fail setup()\n");
  reset_world();
  {
    static lv_obj_t *slot = nullptr;
    Rig &r = keep<Rig>(33);
    r.fx.set_canvas_slot(&slot);
    r.fx.setup();
    check(r.fx.is_failed(), "a canvas slot still empty at setup");
  }
  {
    World &w = keep<World>(64, 32);
    static lv_obj_t *slot = lv_canvas_create(w.screen);
    lv_canvas_set_draw_buf(slot, lv_draw_buf_create(16, 16, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO));
    Rig &r = keep<Rig>(33);
    r.fx.set_canvas_slot(&slot);
    r.fx.setup();
    check(r.fx.is_failed(), "a transparent (ARGB8888) canvas");
  }
  {
    World &w = keep<World>(64, 32);
    Rig &r = keep<Rig>(33);
    r.fx.set_page(&w.page);
    r.fx.setup();
    check(r.fx.is_failed(), "a page with no width and height");
  }
  {
    Rig &r = keep<Rig>(33);
    fx::start(&r.fx);
    check(!r.fx.running(), "start() before setup() starts nothing");
  }
}

/* render_scale 2 and mirror x on a layer: a 24x16 layer renders a 6x8
 * canvas, each canvas pixel is a 2x2 block of the draw buffer, the right half
 * is the left half reflected, and the row padding is still left alone. The
 * expected words are a bare 6x8 engine's frame 0, packed by hand and placed by
 * the lookup written out here. */
void test_render_scale_and_mirror() {
  printf("a 24x16 layer at render_scale 2, mirror x, against a bare 6x8 engine\n");
  reset_world();
  World &w = keep<World>(64, 32);
  Rig &r = keep<Rig>(33);
  r.fx.set_page(&w.page);
  r.fx.set_dimensions(24, 16);
  r.fx.set_render_scale(2);
  r.fx.set_mirror(true, false);
  check(r.fx.set_effect_by_name("DNA"), "DNA is selectable");
  r.fx.setup();
  check(!r.fx.is_failed(), "setup() succeeds");
  check(r.fx.engine().canvas().width() == 6 && r.fx.engine().canvas().height() == 8, "the engine renders 6x8");
  check(r.canvas()->draw_buf->header.w == 24 && r.canvas()->draw_buf->header.h == 16,
        "and the draw buffer is the layer's full 24x16");
  lv_obj_t *c = r.canvas();
  for (int y = 0; y < 16; y++)
    for (int x = 24; x < 32; x++) {
      const uint16_t mark = 0xABCD;
      memcpy(c->draw_buf->data + y * 64 + x * 2, &mark, 2);
    }
  const uint32_t at = now_ms;
  r.tick();
  Engine e;
  e.init(6, 8);
  e.set_effect("DNA");
  e.segment().palette = r.fx.engine().segment().palette;
  e.render(at);
  const std::vector<uint16_t> want = pack565(e);
  bool same = true;
  bool lit = false;
  for (int y = 0; y < 16; y++)
    for (int x = 0; x < 24; x++) {
      // Blocks 0 to 5 are canvas columns 0 to 5; blocks 6 to 11 walk back from 5 to 0.
      const int block = x / 2;
      const int col = block < 6 ? block : 11 - block;
      const uint16_t v = want[static_cast<size_t>(y / 2) * 6 + col];
      same = same && r.word(x, y) == v;
      lit = lit || v != 0;
    }
  check(lit, "frame 0 of DNA at 6x8 has something lit");
  check(same, "every word is its canvas pixel, doubled and reflected");
  bool padding = true;
  for (int y = 0; y < 16; y++)
    for (int x = 24; x < 32; x++)
      padding = padding && r.word(x, y) == 0xABCD;
  check(padding, "the row padding past pixel 24 is left alone");
}

}  // namespace

void test_one_shot() {
  printf("a one-shot on a stopped layer, and on a hidden one\n");
  reset_world();
  World &w = keep<World>(64, 32);
  Rig &r = keep<Rig>(33);
  r.fx.set_page(&w.page);
  r.fx.set_dimensions(16, 16);
  r.fx.set_effect_by_name("DNA");
  r.fx.set_color_slot(0, ORANGE);
  r.fx.set_autostart(false);
  r.fx.setup();
  r.idle(100);
  lv_obj_t *c = r.canvas();
  check(!fx::running(&r.fx) && c->image_opa == LV_OPA_TRANSP, "parked from boot: transparent");

  static int done = 0;
  fx::OneShot shot = fx::one_shot("Solid", 500);
  check(fx::play_once(&r.fx, shot, [](void *) { done++; }), "play_once on the stopped layer is accepted");
  check(fx::running(&r.fx), "and starts it");
  r.tick();
  check(c->image_opa == LV_OPA_COVER && r.all(ORANGE_565, 16, 16),
        "its first frame shows Solid in orange (RGB565 0xFC08, worked out at the top), fully opaque");
  r.idle(600);
  check(done == 1, "on_done once after 500 ms");
  check(!fx::running(&r.fx) && c->image_opa == LV_OPA_TRANSP, "the layer is stopped and transparent again");
  check(fx::current_effect_name(&r.fx) == "DNA", "with DNA back");

  // Hidden, it draws nothing, but the one-shot keeps time and still ends.
  fx::start(&r.fx);
  r.idle(100);
  lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
  const uint32_t inval = c->invalidations;
  fx::play_once(&r.fx, fx::one_shot("Solid", 500), [](void *) { done++; });
  r.idle(600);
  check(c->invalidations == inval, "hidden: nothing drawn during it");
  check(done == 2 && !fx::one_shot_active(&r.fx), "and it still ended on time");
  check(fx::running(&r.fx) && fx::current_effect_name(&r.fx) == "DNA",
        "the layer keeps running, as it was before, on DNA");
  lv_obj_remove_flag(c, LV_OBJ_FLAG_HIDDEN);
}

/* A dim grey of 3 at gamma 1.0, into an 80x40 canvas on a 64x32 display. Plain
 * truncation makes it black. With the dither, by hand: red and blue light
 * where 3 + t/2 reaches 8, t in 10..15, 6 of 16; green where 3 + t/4 reaches
 * 4, t in 4..15, 12 of 16. The 128 tiles of 64x32 give 768 and 1536. */
void test_dither() {
  printf("dither on a layer: a grey of 3 into an 80x40 canvas on a 64x32 display\n");
  reset_world();
  World &w = keep<World>(64, 32);
  lv_obj_t *canvas = lv_canvas_create(w.screen);
  lv_canvas_set_draw_buf(canvas, lv_draw_buf_create(80, 40, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO));
  static lv_obj_t *slot = nullptr;
  Rig &r = keep<Rig>(33);
  r.fx.set_canvas_slot(&slot);
  r.fx.set_effect_by_name("Solid");
  r.fx.set_color_slot(0, 0x030303);
  slot = canvas;
  r.fx.setup();
  r.tick();
  check(r.all(0x0000, 64, 32), "dither off: every pixel black");
  fx::set_dither(&r.fx, true);
  r.idle(33);
  int red = 0, green = 0, blue = 0;
  bool ones = true;
  for (int y = 0; y < 32; y++)
    for (int x = 0; x < 64; x++) {
      const uint16_t v = r.word(x, y);
      red += (v >> 11) != 0;
      green += ((v >> 5) & 0x3F) != 0;
      blue += (v & 0x1F) != 0;
      ones = ones && v >> 11 <= 1 && ((v >> 5) & 0x3F) <= 1 && (v & 0x1F) <= 1;
    }
  check(red == 768 && blue == 768 && green == 1536, "dither on: red and blue lit in 768, green in 1536 (read " +
                                                        std::to_string(red) + ", " + std::to_string(blue) + ", " +
                                                        std::to_string(green) + ")");
  check(ones, "every lit channel at the lowest step");
  bool rest = true;
  for (int y = 0; y < 40; y++)
    for (int x = 0; x < 80; x++)
      if (x >= 64 || y >= 32)
        rest = rest && r.word(x, y) == 0;
  check(rest, "the part past the display is still left black");
}

/* White on a 64x32 layer, gamma 1.0: 765 a pixel, 1.0. With max_power 0.5 the
 * limit is 765 * 2048 / 2 = 783360 and WLED's brightness 783360 * 255 /
 * 1566720 + 1 = 128, so every channel goes out at 255 * 129 >> 8 = 128, the
 * word (16 << 11) | (32 << 5) | 16 = 0x8410, and the reading is 384 / 765. */
void test_power() {
  printf("power and max_power on a layer: white on a 64x32 display\n");
  reset_world();
  World &w = keep<World>(64, 32);
  lv_obj_t *canvas = lv_canvas_create(w.screen);
  lv_canvas_set_draw_buf(canvas, lv_draw_buf_create(64, 32, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO));
  static lv_obj_t *slot = nullptr;
  Rig &r = keep<Rig>(33);
  r.fx.set_canvas_slot(&slot);
  r.fx.set_effect_by_name("Solid");
  r.fx.set_color_slot(0, 0xFFFFFF);
  slot = canvas;
  r.fx.setup();
  r.tick();
  const float full = fx::power(&r.fx);
  check(full > 0.999999f && full < 1.000001f, "white reads 1.0");
  fx::set_max_power(&r.fx, 0.5f);
  r.idle(33);
  check(r.all(0x8410, 64, 32), "max_power 0.5: every word 0x8410, each channel at 128");
  const float half = fx::power(&r.fx);
  check(half > 384.0f / 765.0f - 1e-6f && half < 384.0f / 765.0f + 1e-6f, "and it reads 384 / 765");
  fx::stop(&r.fx);
  check(fx::power(&r.fx) == 0.0f, "stopped, the layer is hidden: 0.0");
}

int main() {
  test_page_layer_under();
  test_dither();
  test_power();
  test_frame_matches_engine();
  test_render_scale_and_mirror();
  test_existing_canvas_over();
  test_hidden_and_inactive();
  test_stop_and_output_off();
  test_pacing_and_allocations();
  test_throttle();
  test_refusals();
  test_one_shot();
  printf("%d failure(s)\n", failures);
  return failures;
}
