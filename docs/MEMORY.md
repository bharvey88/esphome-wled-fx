# Memory: what wled_fx allocates, where, and when

A device that runs effects for weeks needs a heap that stops changing once it is
set up. This page is the audit of that: every heap allocation wled_fx makes or
causes, its size, when it happens, whether it lands in internal RAM or PSRAM,
and whether it repeats. Internal RAM is the scarce kind on an ESP32-S3 with
PSRAM, because wifi, TLS and the API all need it, so that column matters most.

Two rules on ESP32 builds decide where a block lands:

- Plain `malloc`, `new`, `std::string` and `std::vector` go to **internal RAM**.
  ESPHome's `psram:` component sets `CONFIG_SPIRAM_USE_CAPS_ALLOC`, so PSRAM is
  only used when it is asked for by capability.
- `RAMAllocator` with no flags, which is what `platform_alloc()` and ESPHome's
  `RingBuffer::create()` use, tries **PSRAM first** and falls back to internal.
  `platform_alloc_fast()` is the one exception and is described below.

## Per frame: nothing

No effect allocates on any frame after its first. This is checked in CI, not
assumed:

- Every simulator run counts the heap allocations each `render()` makes, through
  wrappers on `malloc`, `calloc` and `realloc` and a replaced global
  `operator new` (`tools/sim/alloc_count.cpp`), and fails an effect that
  allocates on any frame after frame 0. That covers all 223 effects at all six
  default geometries and both control passes, the four smallest geometries, the
  five 1D to 2D mapping modes, and 128x64, 256x64 and 1000x1.
- `tools/sim/alloc_test.cpp` proves the counter is real: each kind of
  allocation is made once and must be counted exactly once, and five probe
  effects run through `Engine::render()` under the same rule must be caught on
  exactly the frames they were written to allocate on. It runs under ASan and
  UBSan in CI.
- The same file switches every effect to the next one in the registry and back,
  at 16x16 and 64x64, on the defaults and with all checkmarks on. Going from A
  to B allocates once, exactly B's size, and only when B needs a bigger scratch
  block than A did; going back to A allocates nothing.

Local run on Windows (WinLibs GCC 16.1), 2026-12-08: 19,178 simulator runs and
5,856,600 frames counted, 0 allocations after the first frame. 892 effect
changes each way, 222 of them expected to grow the block, 222 allocations seen,
0 failures.

The front ends add nothing per frame either. `WledFxDisplay::loop()` and
`WledFxLightEffect::apply()` render, convert the canvas into a buffer allocated
at setup, and hand it to the display or the light. This was checked by reading
the code, since the simulator runs the engine and not the ESPHome front ends.

## At setup, once

Sizes are for a 64x64 panel unless a row says otherwise. "Repeats" says whether
the allocation can happen again after setup.

| What | Size | Where | When | Repeats |
|---|---|---|---|---|
| Canvas, `Canvas::allocate()` | (w x h + 16) x 4 B: 16,448 B at 64x64, 32,832 B at 128x64 | `platform_alloc_fast()`: internal while at least 48 KB internal free and a 16 KB block would be left, PSRAM otherwise (`memory: auto`) | setup | no |
| Row scratch for `move_x`/`move_y`, `Segment::set_canvas()` | max(w, h) x 4 B: 256 B | `platform_alloc_fast()` | setup | no |
| Pinwheel line table, same place | 4 x (max(w, h) + 2) x 2 B: 528 B | `platform_alloc_fast()` | setup | no |
| Display frame buffer, `WledFxDisplay::setup()` | w x h x 2 B for RGB565, x 3 for RGB888: 8,192 or 12,288 B | `platform_alloc_fast()`, asked after the canvas | setup | no |
| Effect select name arena | 652 B for the 64 effects a 2D output offers, 2,299 B for all 223, 1,736 B for the 167 a 1D output offers | `RAMAllocator`, PSRAM first | setup | no, never freed |
| Select option pointer list, `SelectTraits::set_options()` | 4 B an option: 256 B for 64 effects, 288 B for the 72 palettes | internal (ESPHome copies the list) | setup | no |
| Temporary option list in `WledFxSelect::setup()` | same as the row above | internal, freed at the end of setup | setup | no |
| State change callbacks, `std::vector<std::function<void()>>` | 16 B a subscriber, one per wled_fx entity, grown by doubling | internal | setup | no |
| Audio ring buffer | 250 ms of 16 bit mono: 11,024 B at 22,050 Hz | `RingBuffer::create()`, PSRAM first | setup | no |
| FFT task stack | 3,072 B | internal, or PSRAM with `task_in_psram: true`; its TCB is always internal | setup | no |
| esp-dsp twiddle table, `dsps_fft2r_init_fc32(nullptr, 512)` | not measured; esp-dsp allocates it itself | internal | setup | no |

The component objects themselves are not on the heap. ESPHome's code generator
puts them in static storage, so they count in the static RAM figure a build
prints, not in the free heap. From the `m1-hub75-audio` ELF: the audio source is
7,824 B (most of it the 4 KB FFT buffer, the 2 KB window and the 1 KB sample
block), the display component 952 B.

## When an effect changes

| What | Size | Where | Repeats |
|---|---|---|---|
| Effect scratch block, `Segment::allocate_data()` | the effect's own need; 89 of the 223 effects use one; the largest is 26,012 B at 64x64 (PS Fire) and 33,164 B at 128x64 (Soap), measured on the host | `platform_alloc()`, PSRAM first; internal on a board without PSRAM, where it is also capped | only when the new effect needs more than the block already holds, so at most once per new high-water mark |
| Effect and palette name for the select, `current_effect_name()` / `current_palette_name()` | a `std::string`, on the heap only past 15 characters: 6 of the 223 effect names, 1 of the 72 palette names | internal, freed straight away | every effect or palette change |
| Text sensor state | ESPHome keeps the last label in a `std::string`, up to 255 characters | internal, reused once it is long enough | rarely |

The scratch block is kept across effect changes rather than freed and
reallocated as WLED does, so a long running device does not fragment the heap
with blocks of every size. One exception: a 2D particle effect on a strip (a 1D
segment) frees the block outright, because `initParticleSystem2D()` calls
`deallocate_data()` when the segment is not 2D, and the next effect allocates
again. That is an effect change on a strip, not a per frame cost.

Host figures for the scratch block come from a 64 bit build. A struct that
holds a pointer or a `size_t` is smaller on the ESP32, so the device need is the
same or a little less.

## From Home Assistant and actions

| What | Size | Where | Repeats |
|---|---|---|---|
| `select` choice from Home Assistant | ESPHome's `Select::control(size_t)` turns the index into a `std::string` before our `control()` sees it: heap past 15 characters | internal, transient | every selection |
| `wled_fx.set_effect`, `set_palette`, `set_text` actions | each run builds a `std::string` from its templatable value | internal, transient | every time the action runs |
| Scrolling text, `WledFxController::text_` | the text's length | internal | when a new text is longer than the current capacity |

These are ESPHome's signatures (`TEMPLATABLE_VALUE(std::string, ...)`,
`Select::control(const std::string &)`), transient, and only happen when
somebody changes something, so they are left as they are.

## Fixed in this change

**The microphone callback.** ESPHome 2026.11.0 changed microphone data callbacks
to take `const microphone::AudioCapture &`, a view of the microphone's own
buffer. A callback that still takes the old `const std::vector<uint8_t> &` keeps
compiling, but ESPHome wraps it in a shim (`as_capture_callback()` in
`microphone.h`) that copies every block into a new `std::vector` before calling
it. With the I2S microphone reading in 16 ms blocks, that was a heap allocation
and free in internal RAM about sixty times a second for as long as the
microphone ran, sized to one processed block (about 700 B at 22,050 Hz, 16 bit
mono, worked out from ESPHome's I2S read size rather than measured). The build
also warned about it:

```
warning: ... is deprecated: Take const microphone::AudioCapture & in data callbacks instead. Removed in 2027.5.0
```

`wf_audio_source.cpp` now takes `AudioCapture` on 2026.11.0 and later, and keeps
the vector form for older ESPHome, where `MicrophoneSource` hands over its own
reused vector and nothing is copied.

## Left for later

- **Static option lists for the selects.** `SelectTraits::set_options_static()`
  points at a table that outlives the select instead of copying it. The palette
  names are already a static table and the effect name arena lives for the life
  of the device, so both selects could use it and save the copy (256 to 892 B
  internal) and the temporary list. It is a change to `select/`, which another
  branch is reworking, so it waits for that to land.
- **The audio source's 7.8 KB of static RAM**, mostly the FFT buffers. That is
  the audio memory diet, a separate proposal.
- **The 24 hour panel run.** The simulator proves the engine does not allocate
  per frame; the largest free internal block across a long effect playlist on a
  real panel is the check that covers ESPHome, the display driver and the
  network stack too.
