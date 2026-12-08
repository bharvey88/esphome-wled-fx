#pragma once
// See esphome/core/README.txt. The few LVGL 9 calls WledFxLvgl makes, over a
// tree of objects lvgl_test.cpp can build and read back. Names and argument
// types are LVGL 9.6's (src/core/lv_obj*.h, src/widgets/canvas/lv_canvas.h,
// src/draw/lv_draw_buf.h); the behaviour is only as much as the test needs,
// and what a test reads back is marked "stub only".

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

typedef uint8_t lv_opa_t;
enum { LV_OPA_TRANSP = 0, LV_OPA_COVER = 255 };
typedef uint32_t lv_style_selector_t;
enum { LV_PART_MAIN = 0 };
typedef uint32_t lv_obj_flag_t;
enum { LV_OBJ_FLAG_HIDDEN = 1u << 0, LV_OBJ_FLAG_CLICKABLE = 1u << 1, LV_OBJ_FLAG_SCROLLABLE = 1u << 4 };

typedef uint8_t lv_color_format_t;
enum { LV_COLOR_FORMAT_RGB565 = 0x12, LV_COLOR_FORMAT_ARGB8888 = 0x10 };
#define LV_STRIDE_AUTO 0

struct lv_image_header_t {
  uint32_t magic : 8;
  uint32_t cf : 8;
  uint32_t flags : 16;
  uint32_t w : 16;
  uint32_t h : 16;
  uint32_t stride : 16;
  uint32_t reserved_2 : 16;
};

struct lv_draw_buf_t {
  lv_image_header_t header;
  uint32_t data_size;
  uint8_t *data;
  void *unaligned_data;
};

struct lv_display_t {
  int32_t hor_res{0};
  int32_t ver_res{0};
  struct _lv_obj_t *active_screen{nullptr};
};

typedef struct _lv_obj_t {
  struct _lv_obj_t *parent{nullptr};
  std::vector<struct _lv_obj_t *> children;
  lv_display_t *display{nullptr};
  uint32_t flags{LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE};
  lv_draw_buf_t *draw_buf{nullptr};  // a canvas's
  lv_opa_t image_opa{LV_OPA_COVER};
  int32_t x{0}, y{0}, w{0}, h{0};
  uint32_t invalidations{0};  // stub only
} lv_obj_t;

// Stub only: an object under `parent`, last in its children, as lv_obj_create() would add it.
inline lv_obj_t *lv_stub_object(lv_obj_t *parent, lv_display_t *display) {
  auto *obj = new lv_obj_t();
  obj->parent = parent;
  obj->display = parent != nullptr ? parent->display : display;
  if (parent != nullptr)
    parent->children.push_back(obj);
  return obj;
}

/* As in LVGL, whose image constructor (a canvas is an image) clears CLICKABLE. */
inline lv_obj_t *lv_canvas_create(lv_obj_t *parent) {
  lv_obj_t *obj = lv_stub_object(parent, nullptr);
  obj->flags &= ~LV_OBJ_FLAG_CLICKABLE;
  return obj;
}
inline void lv_canvas_set_draw_buf(lv_obj_t *obj, lv_draw_buf_t *buf) { obj->draw_buf = buf; }
inline lv_draw_buf_t *lv_canvas_get_draw_buf(lv_obj_t *obj) { return obj->draw_buf; }

/* Rows padded to a multiple of 64 bytes, so the stride is not the width and a
 * test can tell the two apart. LVGL pads to LV_DRAW_BUF_STRIDE_ALIGN, which
 * ESPHome sets to 1; the padding here is deliberately worse. */
inline lv_draw_buf_t *lv_draw_buf_create(uint32_t w, uint32_t h, lv_color_format_t cf, uint32_t stride) {
  const uint32_t bpp = cf == LV_COLOR_FORMAT_RGB565 ? 2 : 4;
  if (stride == LV_STRIDE_AUTO)
    stride = (w * bpp + 63) / 64 * 64;
  auto *buf = new lv_draw_buf_t();
  buf->header.cf = cf;
  buf->header.w = w;
  buf->header.h = h;
  buf->header.stride = stride;
  buf->data_size = stride * h;
  buf->data = static_cast<uint8_t *>(std::malloc(buf->data_size));
  std::memset(buf->data, 0xEE, buf->data_size);  // stub only: not zero, so a missing clear shows
  buf->unaligned_data = buf->data;
  return buf;
}

inline void lv_obj_set_pos(lv_obj_t *obj, int32_t x, int32_t y) {
  obj->x = x;
  obj->y = y;
}
inline void lv_obj_set_size(lv_obj_t *obj, int32_t w, int32_t h) {
  obj->w = w;
  obj->h = h;
}
inline void lv_obj_add_flag(lv_obj_t *obj, lv_obj_flag_t f) { obj->flags |= f; }
inline void lv_obj_remove_flag(lv_obj_t *obj, lv_obj_flag_t f) { obj->flags &= ~f; }
inline void lv_obj_set_style_image_opa(lv_obj_t *obj, lv_opa_t opa, lv_style_selector_t) { obj->image_opa = opa; }
inline void lv_obj_invalidate(const lv_obj_t *obj) { const_cast<lv_obj_t *>(obj)->invalidations++; }

inline lv_display_t *lv_obj_get_display(const lv_obj_t *obj) { return obj->display; }
inline int32_t lv_display_get_horizontal_resolution(const lv_display_t *d) { return d->hor_res; }
inline int32_t lv_display_get_vertical_resolution(const lv_display_t *d) { return d->ver_res; }

// Hidden itself or through a parent, or not on the screen the display shows.
inline bool lv_obj_is_visible(const lv_obj_t *obj) {
  const lv_obj_t *o = obj;
  for (;; o = o->parent) {
    if (o->flags & LV_OBJ_FLAG_HIDDEN)
      return false;
    if (o->parent == nullptr)
      break;
  }
  return o->display == nullptr || o->display->active_screen == o;
}

inline lv_obj_t *lv_obj_get_parent(const lv_obj_t *obj) { return obj->parent; }
inline uint32_t lv_obj_get_child_count(const lv_obj_t *obj) { return static_cast<uint32_t>(obj->children.size()); }
inline int32_t lv_obj_get_index(const lv_obj_t *obj) {
  if (obj->parent == nullptr)
    return -1;
  auto &c = obj->parent->children;
  return static_cast<int32_t>(std::find(c.begin(), c.end(), obj) - c.begin());
}
// Index 0 is drawn first, under its siblings; the last index is drawn over them.
inline void lv_obj_move_background(lv_obj_t *obj) {
  auto &c = obj->parent->children;
  auto it = std::find(c.begin(), c.end(), obj);
  std::rotate(c.begin(), it, it + 1);
}
inline void lv_obj_move_foreground(lv_obj_t *obj) {
  auto &c = obj->parent->children;
  auto it = std::find(c.begin(), c.end(), obj);
  std::rotate(it, it + 1, c.end());
}
