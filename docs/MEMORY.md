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
  allocates on any frame after frame 0. That covers all 236 effects at all six
  default geometries and both control passes, the four smallest geometries, the
  five 1D to 2D mapping modes, and 128x64, 256x64, 128x128 and 1000x1.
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
| Output gamma table, `WledFxDisplay::setup()` | 256 B, only when `gamma_correct` is not 1.0 (1.0 is the identity and needs none) | `platform_alloc()`, PSRAM first; read only when the brightness table is rebuilt | setup | no, never freed |
| Crossfade canvas and segment, `Engine::init()` | the second canvas, (w x h + 16) x 4 B, plus a 168 B canvas and segment pair; only with `transition:` above 0 | the pair internal (`new`), since after a crossfade it can hold the running effect; the canvas `platform_alloc()` | setup | no |
| Random palette tables and one-shot state, `Engine::init()` | 108 B and 48 B | `platform_alloc()`, PSRAM first; the palette is stepped once a frame and copied once per palette load, never read per pixel | setup | no, never freed |
| Custom palette table, the first `set_custom_palette()` | 4 x 48 B: 192 B | `platform_alloc()`, PSRAM first; a palette is copied out once per palette load, not read per pixel | the first custom palette set | no, never freed |
| Effect select name arena | 735 B for the 71 effects a 2D output offers, 2,451 B for all 236, 1,805 B for the 173 a 1D output offers; from ESPHome 2026.11.0 the option list too, 4 B an effect in front of the names (284 B for 71, 944 B for 236) | `RAMAllocator`, PSRAM first | setup | no, never freed |
| Palette select option list | none from ESPHome 2026.11.0 without custom palettes: `SelectTraits::set_options_static()` points at `PALETTE_NAMES` in flash. With custom palettes, 4 B an option, 296 B for the 73 palettes and one custom one | internal (ESPHome copies the list) | setup, and again when a custom palette is set or cleared | when the custom palettes change |
| Select option pointer list before ESPHome 2026.11.0, `SelectTraits::set_options()` | 4 B an option: 284 B for 71 effects, 292 B for the 73 palettes | internal (ESPHome copies the list) | setup | no |
| Temporary option list in `WledFxSelect::setup()` | same as the row above, before ESPHome 2026.11.0, and for a palette select with custom palettes | internal, freed at the end of setup | setup | no |
| State change callbacks, `std::vector<std::function<void()>>` | 16 B a subscriber, one per wled_fx entity, grown by doubling | internal | setup | no |
| Audio ring buffer | 250 ms of 16 bit mono: 11,024 B at 22,050 Hz | `RingBuffer::create()`, PSRAM first | setup | no |
| FFT task stack | 3,072 B | internal, or PSRAM with `task_in_psram: true`; its TCB is always internal | setup | no |
| esp-dsp twiddle table, `dsps_fft2r_init_fc32(nullptr, 512)` | not measured; esp-dsp allocates it itself | internal | setup | no |

The component objects themselves are not on the heap. ESPHome's code generator
puts them in static storage, so they count in the static RAM figure a build
prints, not in the free heap. From the `m1-hub75-audio` ELF: the audio source is
7,824 B (most of it the 4 KB FFT buffer, the 2 KB window and the 1 KB sample
block), the display component 952 B on 0.6.2. In Game Day Scoreboard's build on
0.7.1, which sets `gamma_correct: 1.0` and uses no crossfade or custom palette,
the display component is 880 B.

## When an effect changes

| What | Size | Where | Repeats |
|---|---|---|---|
| Effect scratch block, `Segment::allocate_data()` | the effect's own need; 100 of the 236 effects use one; the largest is 26,012 B at 64x64 (PS Fire) and 33,164 B at 128x64 (Soap), measured on the host | `platform_alloc()`, PSRAM first; internal on a board without PSRAM, where it is also capped | only when the new effect needs more than the block already holds, so at most once per new high-water mark |
| Effect and palette name for the select, `current_effect_name()` / `current_palette_name()` | a `std::string`, on the heap only past 15 characters: 6 of the 236 effect names, 1 of the 73 palette names | internal, freed straight away | every effect or palette change |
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

## Panel size: what 128x128 and 256x64 cost

Both are 16384 pixels, four 64x64 panels: a 2x2 square, or two 128x64 panels
side by side. 16384 is WLED's own `MAX_LEDS` on an ESP32-S3, and 128x128 is
the largest square WLED builds; 256x64 is wider than the 255 WLED's
`setUpMatrix()` accepts. Every buffer below that scales with the panel scales
with the pixel count, so the two sizes cost the same except where a buffer
follows the longer side.

| What | 64x64 | 128x64 | 128x128 | 256x64 | Where it lands |
|---|---:|---:|---:|---:|---|
| Canvas, (w x h + 16) x 4 B | 16,448 | 32,832 | 65,600 | 65,600 | `platform_alloc_fast()`, see below |
| Display frame buffer, RGB888 (w x h x 3) | 12,288 | 24,576 | 49,152 | 49,152 | `platform_alloc_fast()`, after the canvas |
| Display frame buffer, RGB565 (w x h x 2), when LVGL is in the build | 8,192 | 16,384 | 32,768 | 32,768 | same |
| Row scratch, max(w, h) x 4 | 256 | 512 | 512 | 1,024 | `platform_alloc_fast()` |
| Pinwheel table, 4 x (max(w, h) + 2) x 2 | 528 | 1,040 | 1,040 | 2,064 | `platform_alloc_fast()` |
| Effect scratch, largest of the 71 matrix effects (host) | 26,012 PS Fire | 33,164 Soap | 65,932 Soap | 66,316 Soap | `platform_alloc()`, PSRAM first |
| Effect scratch, largest 2D particle effect (host) | 26,012 PS Fire | 27,292 PS Fire | 27,292 PS Fire | 27,292 PS Fire | same |
| Effect scratch, Dissolve and Fairytwinkle, 1D effects at 4 B a pixel once a matrix maps them (host, `include_1d_effects: true`) | 16,384 | 32,768 | 65,536 | 65,536 | same |
| LVGL layer: the LVGL canvas's buffer, w x h x 2, instead of the frame buffer | 8,192 | 16,384 | 32,768 | 32,768 | LVGL's allocator, PSRAM first |
| Crossfade, `transition_length` above 0: a second canvas with its row scratch and pinwheel table (host, `wled_fx_crossfade_test`) | 17,232 | 34,384 | 67,152 | 68,688 | `platform_alloc()`, PSRAM first, once at setup |
| Crossfade: the outgoing effect's scratch block, as large as the row for effect scratch above | 26,012 | 33,164 | 65,932 | 66,316 | `platform_alloc()`, PSRAM first |
| hub75 driver's DMA bit planes, one buffer (esp-hub75 0.3.5, not wled_fx's) | 32,768 | 65,536 | 131,072 | 131,072 | internal DMA RAM, always |

The scratch figures come from the host simulator's largest block per effect,
over the first pass of every effect at each size (the `data` column of
`wled_fx_sim`). Particle effects stop growing above 2048 pixels because
`MAXPARTICLES_2D` on an ESP32-S3 with PSRAM is 2048, so the particle count is
already at its ceiling on a 64x64 panel. The effects that keep growing are the
ones with a byte or a word for every pixel: Soap, and the 1D effects that hold
a value per LED, which a matrix maps to w x h LEDs. `MAX_SEGMENT_DATA` is not
a cap on a board with PSRAM, so Soap's 66 KB is allowed.

The hub75 row is the driver's: rows / 2 scan lines x the chained width x 8 bit
planes x 2 bytes, read from `gdma_dma.cpp` in esp-hub75 0.3.5, and always
`MALLOC_CAP_DMA`, which is internal RAM. `double_buffer: true` asks for a
second buffer the same size; if that allocation fails the driver logs
"Continuing in single-buffer mode" and runs with one. At 128x128 or 256x64 the
two together are 262,144 bytes, more internal RAM than an ESP32-S3 has free
with wifi up, so both example configurations set `double_buffer: false`.
`bit_depth` scales it: 6 bit planes instead of 8 is three quarters of it.

Things that do not scale with the panel: the select arenas, the audio ring
buffer and FFT task, the four custom palettes (`Team` to `Team 4`, 48 B each,
made by the first one set), the dither, frame pacing and the power estimate (none of the
three allocates; full white at 16384 pixels sums to 12,533,760, well inside the
32 bit total, which `wled_fx_output_test` checks at 256x64), and the static RAM
of the build (the component objects
are the same size at any panel size; the README's Matrix sizes section has the
compiled figures).

**`canvas_memory: auto` at this size.** The canvas is 65,600 bytes and is kept
in internal RAM only if at least 48 KB of internal heap and a free block of
16 KB would be left after it. With the hub75 driver's 131 KB already taken
from internal RAM, that leaves too little on an ESP32-S3, so under the default
the canvas and the frame buffer go to PSRAM; `dump_config` says where each one
landed. `canvas_memory: internal` would take internal RAM for the canvas at
the cost of what wifi and the API have left, and is not recommended at this
size. A board without PSRAM cannot run either size: the canvas, the frame
buffer and the driver's buffer alone are about 245 KB.

**`render_scale` and `mirror`.** Both shrink the canvas and the effect
scratch, not the frame buffer or the driver's buffer, which stay the output's
size. At `render_scale: 2` a 128x128 output renders a 64x64 canvas: 16,448
bytes instead of 65,600, and Soap's scratch is 16,588 bytes instead of 65,932.
`mirror: x` or `y` halves the canvas again on that axis.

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

- **The audio source's 7.8 KB of static RAM**, mostly the FFT buffers. That is
  the audio memory diet, a separate proposal.
- **The 24 hour panel run.** The simulator proves the engine does not allocate
  per frame; the largest free internal block across a long effect playlist on a
  real panel is the check that covers ESPHome, the display driver and the
  network stack too.
