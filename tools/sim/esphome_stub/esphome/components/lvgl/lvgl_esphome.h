#pragma once
// See esphome/core/README.txt. The one member of ESPHome's LvPageType the
// layer reads: the page's screen object.

#include <lvgl.h>

namespace esphome {
namespace lvgl {

class LvPageType {
 public:
  lv_obj_t *obj{nullptr};
};

}  // namespace lvgl
}  // namespace esphome
