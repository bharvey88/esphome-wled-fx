#pragma once
// See README.txt. The main loop interval and the tick's start time, both set
// by the test that drives the stub.

#include <cstdint>

namespace esphome {

class Application {
 public:
  uint32_t get_loop_interval() const { return this->loop_interval_; }
  void set_loop_interval(uint32_t loop_interval) { this->loop_interval_ = loop_interval; }
  uint32_t get_loop_component_start_time() const { return this->loop_component_start_time_; }

  // Stub only, for the test that drives the main loop.
  uint32_t loop_interval_{16};
  uint32_t loop_component_start_time_{0};
};

// Defined by whichever test uses it.
extern Application App;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

}  // namespace esphome
