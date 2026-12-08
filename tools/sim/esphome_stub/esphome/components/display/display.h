#pragma once
// See README.txt. The part of ESPHome's Display that WledFxDisplay calls, in
// its 2026.11.0 form (no ColorOrder argument), which is what version.h says.

#include <cstdint>

namespace esphome {
namespace display {

enum ColorBitness : uint8_t { COLOR_BITNESS_888, COLOR_BITNESS_565, COLOR_BITNESS_332 };

class Display {
 public:
  virtual ~Display() = default;
  virtual int get_width() = 0;
  virtual int get_height() = 0;
  virtual void draw_pixels_at(int x_start, int y_start, int w, int h, const uint8_t *ptr, ColorBitness bitness,
                              bool big_endian) = 0;
  virtual void update() {}
};

}  // namespace display
}  // namespace esphome
