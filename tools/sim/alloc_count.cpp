// See alloc_count.h.

#include "alloc_count.h"

#include <cstdlib>
#include <cstring>
#include <new>

namespace {

// The simulator is single threaded, so plain counters are enough.
wfsim::AllocTotals totals;

inline void note(size_t size) {
  totals.calls++;
  totals.bytes += size;
  totals.last_size = size;
}

}  // namespace

namespace wfsim {
AllocTotals alloc_totals() { return totals; }
}  // namespace wfsim

/* The linker's --wrap turns every reference to malloc in our objects into one to
 * __wrap_malloc, and every reference to __real_malloc into one to the real
 * malloc, so these sit in front of the C library without replacing it. */
extern "C" {
void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *ptr, size_t size);

void *__wrap_malloc(size_t size) {
  note(size);
  return __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size) {
  note(count * size);
  return __real_calloc(count, size);
}

void *__wrap_realloc(void *ptr, size_t size) {
  note(size);
  return __real_realloc(ptr, size);
}
}

/* Global operator new, every form. Each goes through malloc, which is wrapped
 * above, so the count happens in one place. */

namespace {

void *plain_new(size_t size) {
  void *p = std::malloc(size == 0 ? 1 : size);
  if (p == nullptr)
    throw std::bad_alloc();
  return p;
}

/* Over-allocates and keeps the pointer malloc returned just below the aligned
 * block, so the matching delete can hand the right one back. */
void *aligned_new(size_t size, std::align_val_t align) {
  const size_t a = static_cast<size_t>(align) < sizeof(void *) ? sizeof(void *) : static_cast<size_t>(align);
  void *raw = std::malloc(size + a + sizeof(void *));
  if (raw == nullptr)
    throw std::bad_alloc();
  const uintptr_t base = reinterpret_cast<uintptr_t>(raw) + sizeof(void *);
  const uintptr_t aligned = (base + a - 1) & ~(static_cast<uintptr_t>(a) - 1);
  std::memcpy(reinterpret_cast<void *>(aligned - sizeof(void *)), &raw, sizeof(void *));
  return reinterpret_cast<void *>(aligned);
}

void aligned_delete(void *p) {
  if (p == nullptr)
    return;
  void *raw;
  std::memcpy(&raw, static_cast<char *>(p) - sizeof(void *), sizeof(void *));
  std::free(raw);
}

}  // namespace

void *operator new(size_t size) { return plain_new(size); }
void *operator new[](size_t size) { return plain_new(size); }
void *operator new(size_t size, const std::nothrow_t &) noexcept { return std::malloc(size == 0 ? 1 : size); }
void *operator new[](size_t size, const std::nothrow_t &) noexcept { return std::malloc(size == 0 ? 1 : size); }
void *operator new(size_t size, std::align_val_t align) { return aligned_new(size, align); }
void *operator new[](size_t size, std::align_val_t align) { return aligned_new(size, align); }
void *operator new(size_t size, std::align_val_t align, const std::nothrow_t &) noexcept {
  try {
    return aligned_new(size, align);
  } catch (...) {
    return nullptr;
  }
}
void *operator new[](size_t size, std::align_val_t align, const std::nothrow_t &) noexcept {
  try {
    return aligned_new(size, align);
  } catch (...) {
    return nullptr;
  }
}

void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, size_t) noexcept { std::free(p); }
void operator delete[](void *p, size_t) noexcept { std::free(p); }
void operator delete(void *p, const std::nothrow_t &) noexcept { std::free(p); }
void operator delete[](void *p, const std::nothrow_t &) noexcept { std::free(p); }
void operator delete(void *p, std::align_val_t) noexcept { aligned_delete(p); }
void operator delete[](void *p, std::align_val_t) noexcept { aligned_delete(p); }
void operator delete(void *p, size_t, std::align_val_t) noexcept { aligned_delete(p); }
void operator delete[](void *p, size_t, std::align_val_t) noexcept { aligned_delete(p); }
void operator delete(void *p, std::align_val_t, const std::nothrow_t &) noexcept { aligned_delete(p); }
void operator delete[](void *p, std::align_val_t, const std::nothrow_t &) noexcept { aligned_delete(p); }
