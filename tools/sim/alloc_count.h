#pragma once

// Heap allocation counter for the host simulator.
//
// Counts every call to malloc, calloc and realloc made from the simulator's own
// object files, which includes the engine, every effect and platform_alloc()'s
// host implementation, and every global operator new, which this file replaces.
// The counting happens in __wrap_malloc and friends, so the binary has to be
// linked with -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc; CMakeLists.txt
// does that for the targets that use this file.
//
// operator new is routed through malloc rather than counted on its own, so one
// `new` is one count and not two. That also keeps it working under ASan, which
// replaces malloc itself: the wrapper calls __real_malloc, which is whatever
// malloc the process has, ASan's included.
//
// What it cannot see: an allocation made inside the C library on our behalf,
// strdup() for example, because that call never passes through a symbol our
// objects reference. The engine calls nothing of the kind; alloc_test's
// self-test pins down what is and is not counted on each toolchain.

#include <cstddef>
#include <cstdint>

namespace wfsim {

struct AllocTotals {
  uint64_t calls{0};       // malloc, calloc, realloc and operator new, all kinds
  uint64_t bytes{0};       // bytes asked for across those calls
  size_t last_size{0};     // size of the most recent request
};

// Running totals since the process started.
AllocTotals alloc_totals();

/* The allocations made between construction and the call to `calls()`. Cheap
 * enough to wrap around every frame. */
class AllocWindow {
 public:
  AllocWindow() : start_(alloc_totals()) {}
  uint64_t calls() const { return alloc_totals().calls - this->start_.calls; }
  uint64_t bytes() const { return alloc_totals().bytes - this->start_.bytes; }
  size_t last_size() const { return alloc_totals().last_size; }

 private:
  AllocTotals start_;
};

/* The rule both the simulator sweep and alloc_test's self-test apply, kept in
 * one place so the self-test is testing the rule the sweep uses. Frame 0 is
 * where an effect sizes its scratch block and may allocate; every frame after
 * that must not. */
inline bool frame_may_allocate(int frame) { return frame == 0; }

// The allocations one call of `fn` made.
template<typename Fn> uint64_t count_allocs(Fn &&fn) {
  const AllocWindow window;
  fn();
  return window.calls();
}

}  // namespace wfsim
