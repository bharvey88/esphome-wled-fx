#pragma once
// See README.txt. What WledFxDisplay uses of ESPHome's Component, with the
// loop state the application would act on kept where a test can read it.

namespace esphome {

namespace setup_priority {
inline constexpr float LATE = -100.0f;
}  // namespace setup_priority

class Component {
 public:
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual void dump_config() {}
  virtual float get_setup_priority() const { return 0.0f; }

  void mark_failed() {
    this->failed_ = true;
    this->looping_ = false;
  }
  bool is_failed() const { return this->failed_; }
  // ESPHome takes the component out of, and puts it back in, the list of
  // components whose loop() the application calls.
  void disable_loop() { this->looping_ = false; }
  void enable_loop() {
    if (!this->failed_)
      this->looping_ = true;
  }

  // Stub only: whether the application would call loop() on the next tick.
  bool stub_looping() const { return this->looping_; }

 protected:
  bool failed_{false};
  bool looping_{true};
};

}  // namespace esphome
