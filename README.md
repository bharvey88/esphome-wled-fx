# esphome-wled-fx

The WLED 16.0.1 LED effect engine, ported to ESPHome as an external component.

It runs WLED's effects on an ESPHome device with no WLED firmware, no FastLED and
no Arduino dependency, on plain addressable strips through the light stack and on
matrix panels such as HUB75 through the display stack.

All 214 of WLED's 216 effects are ported, plus twelve WLED-MM exclusives, three
effects WLED added after 16.0.1 and nine from WLED's usermods, for 238
registered effects. The two that are not ported, Image and Copy Segment, need
a filesystem and a multi-segment model this component does not have; `BATCHES.md`
records why.

## What works today

* WLED's segment model, 32 bit lossless framebuffer, palettes and colour maths
* All 72 WLED palettes: the dynamic ones, the seven FastLED ones and the 59
  gradients, plus Fireworks from WLED after 16.0.1
* Up to four custom palettes built from a list of colours, WLED's custom
  palettes without the files
* Effects keyed by name, with their WLED defaults read out of the original
  metadata strings
* A compile-time allow-list, so a build only carries the effects it uses
* Addressable light effect front end, for any `light::AddressableLight` driver
* Display front end, one bulk frame push per tick, hub75 aware, and straight
  into the light on an `addressable_light` display
* LVGL layer front end: the effect drawn into an LVGL canvas under or over
  the page's widgets, with LVGL still running the display
* Runtime control from Home Assistant and from the ESPHome web page, with no
  Home Assistant needed: `select`, `number`, `switch`, `light`, `text_sensor`
  and `sensor` platforms plus actions
* Per-effect control labels, read out of the WLED metadata, so a generic
  "Custom 1" slider says what it does in the effect that is running
* Named controls for a configuration that pins one effect: one entity per
  control that effect uses, called what WLED calls it, and nothing called
  Custom 1
* One-shot playback: an effect for a few seconds, with fades, then back to
  exactly what was running
* Crossfades between effects, both animating, at the cost of a second canvas
* Per-effect frame timings, so the effects that are slow on a given board can
  be found without reflashing
* A host simulator that renders every effect to a PNG contact sheet
* A real audio source for the audio reactive effects: microphone, FFT and AGC,
  ported from WLED's `audioreactive` usermod, with simulated sound as the
  fallback when no microphone is configured

## Known limitations

* **ESP32 family boards only.** Config validation refuses the ESP8266 with a
  message saying so. WLED runs there, on a build that gives one effect 384
  bytes of scratch against the 4096 an ESP32-S3 gets, and nothing here has ever
  been compiled or measured on one. An untested branch that half works is worse
  than a clear no.
* **Barely any of this has run on real hardware.** One session on an Apollo M-1,
  a 64x64 HUB75 panel on an ESP32-S3, is the whole of it. Everything else is
  verified in a host simulator, and every example config is verified by
  compilation. `HARDWARE-CHECKLIST.md` lists what a real panel or a real
  microphone would settle, grouped by what you have to flash to check it.
* **One segment.** WLED's multi-segment model is not ported, so there is one
  canvas, one effect and one set of controls per front end. Image and Copy
  Segment are the two upstream effects that need what is missing.
* **The control entities do not restore across a reboot by default.** A
  `select`, `number` or `switch` publishes what the YAML and the effect metadata
  say, so a change made from Home Assistant is lost on restart. Pin the value in
  YAML, or set `restore_value: true` on a `select` or a `number` to bring back
  the last value set through that entity. A `switch` takes ESPHome's
  `restore_mode` for the same thing, defaulting to `DISABLED` because the engine
  owns the checkmark. [Named controls](#named-controls-for-one-pinned-effect)
  take `restore_value: true` too.
* **Panels wider than 180 pixels hit upstream's own arithmetic.** A handful of
  2D effects hold a coordinate or a scale factor in 8 or 16 bits, which is
  upstream's code unchanged and is fine to the 256x64 and 128x128 this has
  been run at on the host, but 2D Octopus loses its radius scale above 180,
  as it does in WLED, and Game Of Life loses spaceship detection above about
  16384 pixels with coprime dimensions. Both degrade to a duller animation
  rather than misbehaving. Two effects broke outright on a 256 pixel side,
  which WLED never builds, and are fixed here: PS Galaxy (PORTING.md,
  deviation 38) and Crazy Bees, with WLED's own later fix (deviation 40).
  See [Matrix sizes](#matrix-sizes).
* **No transition or preset model.** ESPHome owns both: the light's own
  transitions apply on top of the light front end. Brightness and blanking are
  the Colour 1 light, which is WLED's own arrangement, and the display front end
  also takes `gamma_correct`. That option is WLED's output gamma stage and
  nothing else; the gamma effects and the particle renderer apply while drawing
  is the engine's and is always on, because it is part of the picture rather
  than a preference. See [Gamma and what the panel emits](#gamma-and-what-the-panel-emits).

[docs/HARDWARE-TESTING.md](docs/HARDWARE-TESTING.md) is the session guide for
changing that first line, with four ready to flash test firmwares in
[examples/hardware-test](examples/hardware-test) and a tour mode that walks
every effect.

## ESPHome versions

| What | Oldest ESPHome |
|---|---|
| The display front end, the light effect and the control entities | 2026.3.0 |
| The LVGL layer (`lvgl:`) | 2026.5.0 |
| The audio source (`audio:`) | 2026.5.0 |

There is no upper limit: the current beta and ESPHome's dev branch are built on
every pull request and every Monday, so a change upstream that breaks wled_fx
shows up before it is in a release.

Each floor was found by compiling the examples on older releases, not read off
a changelog. 2026.3.0 is the first release whose actions take the
`synchronous` argument every `wled_fx.*` action registers with. 2026.5.0 is
the first with the `ring_buffer` component the audio source reads the
microphone through, and the first whose `lvgl` package has what the layer
needs at config time. On an older release, config validation stops with a
message that names the release the part needs, for example
`wled_fx needs ESPHome 2026.3.0 or newer, and this is ESPHome 2026.2.4.`

What CI builds, in [esphome-versions.yml](.github/workflows/esphome-versions.yml)
and the `compile` job in [ci.yml](.github/workflows/ci.yml):

| ESPHome | Examples |
|---|---|
| 2026.3.0 | `m1-hub75.yaml`, `strip-esp32.yaml` |
| 2026.5.0 | `m1-hub75-lvgl-layer.yaml`, `m1-hub75-audio.yaml` |
| Latest release | every example (the `compile` job) |
| Current beta, when one is newer than the release | `m1-hub75.yaml`, `m1-hub75-lvgl-layer.yaml`, `strip-esp32.yaml`, `m1-hub75-audio.yaml` |
| dev | the same four |

The floor builds matter beyond the floor itself: they are the only builds of
the code paths for releases before 2026.11.0, which changed how
`draw_pixels_at()` takes a frame and how a microphone hands over its samples.
Releases between a floor and the latest one are not built. The examples
encrypt OTA with the API key, which ESPHome takes from 2026.9.0 on, so the
floor builds drop the `encryption:` line under `ota:`; do the same to build an
example on an older release. A change that raises a floor moves `MIN_ESPHOME`,
`MIN_ESPHOME_LVGL` or `MIN_ESPHOME_AUDIO` in `components/wled_fx/__init__.py`,
the pins in the workflow, this table and CHANGELOG.md together.

## Effects

[docs/gallery](docs/gallery) is an animated preview of every effect below, with
its parameters and a copy-ready snippet. Serve it with
`python -m http.server 8731 --directory docs/gallery` and open
[localhost:8731](http://localhost:8731); it gets a GitHub Pages address too
once Pages is switched on, which
[docs/gallery/README.md](docs/gallery/README.md) explains.

<!-- BEGIN EFFECT LIST (generated by tools/gen_readme_effects.py) -->

238 effects are registered. Names are the WLED display names and they are what an `effects:` allow-list, the `effect:` option and the `select` entity all use.

Which of them an output offers depends on its shape: **173 on a 1D output** and **73 on a 2D output**, or all 238 on a 2D output that sets `include_1d_effects: true`. The "Runs on" column below is what decides that; see [Which effects an output offers](#which-effects-an-output-offers).

**1D, batch A** (`1d_a`, 7)

| Effect | Runs on |
|---|---|
| Solid | 1D |
| Blink | 1D |
| Rainbow | 1D |
| Pride 2015 | 1D |
| Fire 2012 | 1D |
| Noise 1 | 1D |
| Plasma | 1D |

**1D, batch B** (`1d_b`, 30)

| Effect | Runs on |
|---|---|
| Wipe | 1D |
| Wipe Random | 1D |
| Sweep | 1D |
| Sweep Random | 1D |
| Strobe | 1D |
| Strobe Rainbow | 1D |
| Blink Rainbow | 1D |
| Twinkle | 1D |
| Twinkleup | 1D |
| Fairytwinkle | 1D |
| Colortwinkles | 1D |
| Twinklefox | 1D |
| Twinklecat | 1D |
| Gradient | 1D |
| Loading | 1D |
| Glitter | 1D |
| Solid Glitter | 1D |
| Dynamic | 1D |
| Dynamic Smooth | 1D |
| Rolling Balls | 1D |
| Tetrix | 1D |
| ICU | 1D |
| Oscillate | 1D |
| Sunrise | 1D |
| Stream | 1D |
| Solid Pattern Tri | 1D |
| Chunchun | 1D |
| Sine | 1D |
| Perlin Move | 1D |
| Wavesins | 1D |

**1D, batch C** (`1d_c`, 24)

| Effect | Runs on |
|---|---|
| Dissolve | 1D |
| Dissolve Rnd | 1D |
| Scan | 1D |
| Scan Dual | 1D |
| Scanner | 1D |
| Scanner Dual | 1D |
| Sinelon | 1D |
| Sinelon Dual | 1D |
| Sinelon Rainbow | 1D |
| Spots | 1D |
| Spots Fade | 1D |
| Washing Machine | 1D |
| PacMan | 1D |
| TV Simulator | 1D |
| Drip | 1D |
| Fairy | 1D |
| Meteor | 1D |
| Tri Fade | 1D |
| Traffic Light | 1D |
| Fire Flicker | 1D |
| Two Dots | 1D |
| Juggle | 1D |
| Colorloop | 1D |
| Fade | 1D |

**1D, batch D** (`1d_d`, 30)

| Effect | Runs on |
|---|---|
| Theater | 1D |
| Theater Rainbow | 1D |
| Chase 2 | 1D |
| Running | 1D |
| Saw | 1D |
| Running Dual | 1D |
| Chase Flash | 1D |
| Chase Flash Rnd | 1D |
| Random Colors | 1D |
| Pacifica | 1D |
| Noise 2 | 1D |
| Noise 3 | 1D |
| Noise 4 | 1D |
| Fill Noise | 1D |
| Noise Pal | 1D |
| Sparkle | 1D |
| Sparkle Dark | 1D |
| Sparkle+ | 1D |
| Dancing Shadows | 1D |
| Shimmer | 1D |
| Popcorn | 1D |
| Colorful | 1D |
| Aurora | 1D |
| Tri Wipe | 1D |
| Flow | 1D |
| Railway | 1D |
| Strobe Mega | 1D |
| Blends | 1D |
| Breathe | 1D |
| Flow Stripe | 1D |

**1D, batch E** (`1d_e`, 24)

| Effect | Runs on |
|---|---|
| Android | 1D |
| Chase | 1D |
| Chase Random | 1D |
| Chase Rainbow | 1D |
| Rainbow Runner | 1D |
| Lighthouse | 1D |
| Chase 3 | 1D |
| Multi Comet | 1D |
| Stream 2 | 1D |
| Lightning | 1D |
| Colorwaves | 1D |
| Bpm | 1D |
| Lake | 1D |
| Solid Pattern | 1D |
| Bouncing Balls | 1D |
| Candle | 1D |
| Candle Multi | 1D |
| Fireworks Starburst | 1D |
| Percent | 1D |
| Heartbeat | 1D |
| Phased | 1D |
| Phased Noise | 1D |
| Color Clouds | 1D |
| Slow Transition | 1D |

**1D, from WLED after 16.0.1** (`1d_f`, 2)

| Effect | Runs on |
|---|---|
| Xmas Twinkle | 1D |
| Morse Code | 1D |

**1D, from WLED's user_fx usermod** (`1d_g`, 3)

| Effect | Runs on |
|---|---|
| Ants | 1D |
| Dissolve Plus | 1D |
| Spinning Wheel | 1D |

**2D, batch A** (`2d_a`, 3)

| Effect | Runs on |
|---|---|
| Matrix | 2D |
| Metaballs | 2D |
| Scrolling Text | 2D |

**2D, batch B** (`2d_b`, 29)

| Effect | Runs on |
|---|---|
| Black Hole | 2D |
| Colored Bursts | 2D |
| DNA | 2D |
| DNA Spiral | 2D |
| Drift | 2D |
| Firenoise | 2D |
| Frizzles | 2D |
| Game Of Life | 2D |
| Hiphotic | 2D |
| Julia | 2D |
| Lissajous | 2D |
| Noise2D | 2D |
| Plasma Ball | 2D |
| Polar Lights | 2D |
| Pulser | 2D |
| Sindots | 2D |
| Squared Swirl | 2D |
| Sun Radiation | 2D |
| Tartan | 2D |
| Spaceships | 2D |
| Crazy Bees | 2D |
| Ghost Rider | 2D |
| Blobs | 2D |
| Drift Rose | 2D |
| Rotozoomer | 2D |
| Distortion Waves | 2D |
| Soap | 2D |
| Octopus | 2D |
| Waving Cell | 2D |

**2D, from WLED's usermods** (`2d_c`, 6)

| Effect | Runs on |
|---|---|
| Diffusion Fire | 2D |
| Jack-o-Lantern | 2D, volume |
| Lava Lamp | 2D |
| Magma | 2D |
| Perlinscape | 2D |
| PS Comet | 2D |

**2D, showing the time (needs `time_id:`)** (`clock`, 1)

| Effect | Runs on |
|---|---|
| Analog Clock 2D | 2D |

**Audio reactive, FFT** (`audio_fft`, 13)

| Effect | Runs on |
|---|---|
| Gravfreq | 1D, FFT |
| Freqwave | 1D, FFT |
| Freqmatrix | 1D, FFT |
| GEQ | 2D, FFT |
| Waterfall | 1D, FFT |
| Freqpixels | 1D, FFT |
| Noisemove | 1D, FFT |
| Freqmap | 1D, FFT |
| DJ Light | 1D, FFT |
| Funky Plank | 2D, FFT |
| Blurz | 1D, FFT |
| Rocktaves | 1D, FFT |
| Akemi | 2D, FFT |

**Audio reactive, particle** (`audio_particle`, 8)

| Effect | Runs on |
|---|---|
| PS Spray | 2D, volume |
| PS GEQ 2D | 2D, FFT |
| PS GEQ Nova | 2D, FFT |
| PS Blobs | 2D, volume |
| PS GEQ 1D | 1D, FFT |
| PS Sonic Stream | 1D, FFT |
| PS Sonic Boom | 1D, FFT |
| PS Springy | 1D, FFT |

**Audio reactive, volume** (`audio_vol`, 16)

| Effect | Runs on |
|---|---|
| Ripple Peak | 1D, volume |
| Swirl | 2D, volume |
| Waverly | 2D, volume |
| Gravcenter | 1D, volume |
| Gravcentric | 1D, volume |
| Gravimeter | 1D, volume |
| Juggles | 1D, volume |
| Matripix | 1D, volume |
| Midnoise | 1D, volume |
| Noisefire | 1D, volume |
| Noisemeter | 1D, volume |
| Pixelwave | 1D, volume |
| Plasmoid | 1D, volume |
| Puddlepeak | 1D, volume |
| Puddles | 1D, volume |
| Pixels | 1D, volume |

**Native 1D and 2D** (`1d2d`, 7)

| Effect | Runs on |
|---|---|
| Fireworks | 1D, 2D |
| Rain | 1D, 2D |
| Ripple | 1D, 2D |
| Ripple Rainbow | 1D, 2D |
| Palette | 1D, 2D |
| Halloween Eyes | 1D, 2D |
| Fireworks 1D | 1D, 2D |

**Particle, 1D** (`particle_1d`, 11)

| Effect | Runs on |
|---|---|
| PS DripDrop | 1D |
| PS Pinball | 1D |
| PS Dancing Shadows | 1D |
| PS Fireworks 1D | 1D |
| PS Sparkler | 1D |
| PS Hourglass | 1D |
| PS Spray 1D | 1D |
| PS 1D Balance | 1D |
| PS Chase | 1D |
| PS Starburst | 1D |
| PS Fire 1D | 1D |

**Particle, 2D** (`particle_2d`, 12)

| Effect | Runs on |
|---|---|
| PS Fire | 2D |
| PS Fireworks | 2D |
| PS Vortex | 2D |
| PS Volcano | 2D |
| PS Ballpit | 2D |
| PS Waterfall | 2D |
| PS Box | 2D |
| PS Fuzzy Noise | 2D |
| PS Impact | 2D |
| PS Attractor | 2D |
| PS Ghost Rider | 2D |
| PS Galaxy | 2D |

**WLED-MM exclusives** (`mm`, 12)

| Effect | Runs on |
|---|---|
| Meteor Smooth | 1D |
| Party jerk | 1D, volume |
| Popcorn audio | 1D, volume |
| Multi Comet audio | 1D, volume |
| Fw Starburst audio | 1D, volume |
| Fireworks audio | 1D, 2D, volume |
| GEQ 3D | 2D, FFT |
| Paintbrush | 2D, FFT |
| Snow Fall | 2D |
| Blurz Plus | 1D, FFT |
| Pong | 2D |
| 3D Cube | 2D |

<!-- END EFFECT LIST -->

## Quick start, addressable strip

```yaml
external_components:
  # @main is the latest release. @beta is the next one, for testing.
  - source: github://bharvey88/esphome-wled-fx@main

# A bare wled_fx block is what puts the effect into the light effect registry.
wled_fx:

light:
  - platform: esp32_rmt_led_strip
    id: strip
    name: Strip
    pin: GPIO16
    num_leds: 60
    rgb_order: GRB
    chipset: WS2812
    effects:
      - wled_fx:
          name: WLED FX
          effect: Pride 2015
```

## Quick start, HUB75 matrix

The engine owns the frame clock, so the display must be handed over with
`update_interval: never` and `auto_clear_enabled: false`. That is enforced at
codegen time.

```yaml
display:
  - platform: hub75
    id: matrix
    board: apollo-automation-m1-rev6
    panel_width: 64
    panel_height: 64
    update_interval: never
    auto_clear_enabled: false

wled_fx:
  id: fx
  display_id: matrix
  update_interval: 23ms
  effect: PS Fire

select:
  - platform: wled_fx
    wled_fx_id: fx
    type: effect
    name: Effect
```

Full configurations are in `examples/`.

**With LVGL in the same firmware.** ESPHome's hub75 driver is compiled for
LVGL's colour depth, which ESPHome pins at 16 bits, and its `draw_pixels_at()`
then refuses a 24 bit frame with `Unsupported LV_COLOR_DEPTH: 16` on every
frame. wled_fx sees LVGL in the configuration and hands that display RGB565
instead, as native little-endian words with the call saying so; esp-hub75
reads each word in the order the call declares, so this holds whatever
`byte_order` LVGL itself is given. `output_format` makes the choice explicit.
Two more things follow from LVGL being there. hub75's own validation requires
`double_buffer: false` in an LVGL build, so every wled_fx frame goes straight
into the buffer the panel is scanning and `update()` no longer flips: expect
some tearing on fast effects. And both would draw into the same panel, so
pause LVGL while an effect runs (`lvgl.pause`) and resume it afterwards
(`lvgl.resume` redraws the screen by itself). RGB565 also costs the dark end
of the picture; see [Gamma and what the panel emits](#gamma-and-what-the-panel-emits).
Checked on a 128x64 HUB75 panel, ESPHome 2026.8.2.

## Configuration

### `wled_fx:`

Accepts one entry or a list of them. An entry with neither `display_id` nor `lvgl` is just the
registration stub that makes the light effect available, or the place an `audio:`
block lives; it never becomes a component, so it takes no control keys. Put those
on the light effect instead.

| Option | Type | Default | Notes |
|---|---|---|---|
| `id` | id | generated | needed to point a select, number or switch at it |
| `display_id` | id | none | the display to drive; makes this a display front end |
| `lvgl` | mapping | none | draw into an LVGL canvas instead of a display; makes this an LVGL layer. See [An effect as an LVGL layer](#an-effect-as-an-lvgl-layer) |
| `effects` | list of names | all | compile-time allow-list, see below; the lists of every entry are merged into one |
| `include_1d_effects` | bool | `false` | offer the 1D-only effects on this display too, through WLED's 1D-to-2D mapping. See [Which effects an output offers](#which-effects-an-output-offers) |
| `width` / `height` | int | from the display | canvas size override |
| `update_interval` | time | `23ms`; `33ms` on an LVGL layer | one rendered frame per interval, WLED's own 42 fps |
| `gamma_correct` | 0.1 to 10.0 | `2.2` | this is WLED's `show()` stage: the whole frame on its way to the display, at WLED's own default. Set it to `1.0` for an output that already applies a curve of its own, and see [Gamma and what the panel emits](#gamma-and-what-the-panel-emits) before doing that on a hub75 panel. It is not the gamma effects and the particle renderer do while drawing, which the engine always does with WLED's real tables. See PORTING.md deviation 33 |
| `effect` | name | first registered | |
| `palette` | name | effect default | a custom palette's name (`Team` to `Team 4`) works too |
| `custom_palettes` | list | none | up to four gradients, each `colors:` with 2 to 18 colours. One list for the whole build, on one entry. See [Custom palettes](#custom-palettes) |
| `time_id` | id | none | the ESPHome `time:` the effects that show the time read. One clock for the whole build, on one entry. Those effects are not offered without it. See [Effects that show the time](#effects-that-show-the-time) |
| `speed`, `intensity` | 0 to 255 | effect default | |
| `custom1`, `custom2` | 0 to 255 | effect default | |
| `custom3` | 0 to 31 | effect default | |
| `check1`, `check2`, `check3` | bool | effect default | |
| `text` | string | empty | read by Scrolling Text and Morse Code, which sends "I Love WLED!" when it is empty |
| `controls` | bool or mapping | off | build a named entity for every control the pinned `effect:` uses, instead of the generic eight. Needs exactly one `effect:`; see [Named controls for one pinned effect](#named-controls-for-one-pinned-effect) |
| `optimize` | `speed`, `size` | `speed` | compile this component's own sources at -O2 rather than ESPHome's -Os. One setting for the whole build, so every entry has to agree. See [Performance](#performance) |
| `canvas_memory` | `auto`, `internal`, `psram` | `auto` | where the canvas and the small per-frame buffers go. One setting for the whole build. See [Performance](#performance) |
| `loop_interval` | time, `auto`, `never` | `auto` | the main loop interval to ask ESPHome for while the effect runs, so the frame deadline is not rounded up to the next tick. `auto` is a third of `update_interval`, floored at 4 ms, and never longer than what the firmware already has. Stopping puts the old interval back. See [Performance](#performance) |
| `render_scale` | `1`, `2`, `4` | `1` | render at the output's size divided by this, each way, and draw each canvas pixel as a block that size. See [`render_scale:` and `mirror:`](#render_scale-and-mirror) |
| `mirror` | `none`, `x`, `y`, `both` | `none` | render half the output on that axis and reflect it into the other half. Same section |
| `skip_late_frames` | bool | `false` | when a frame takes longer than the frame interval, drop the deadlines it ran over instead of rendering the next frame on the very next tick. See [Frame pacing](#frame-pacing) |
| `render_limit` | time, `never` | `never` | the runaway guard: an effect whose render takes longer than this for `render_limit_frames` frames in a row is logged once and replaced by the first effect the output offers. See [Frame pacing](#frame-pacing) |
| `render_limit_frames` | 1 to 100 | `5` | how many frames in a row over `render_limit` trip the guard. Needs `render_limit` |
| `autostart` | bool | `true` | start rendering at boot. `false` keeps the loop parked until `wled_fx.start` or `api::start()`. See [Starting and stopping](#starting-and-stopping) |
| `on_start` / `on_stop` | automation | none | run when the effect starts or stops; with `autostart: true`, `on_start` runs once from setup |
| `output_format` | `rgb888`, `rgb565` | `rgb888`; `rgb565` with LVGL and hub75 | the pixel format handed to the display. `rgb888` is WLED's own 24 bit output. A build with LVGL and a hub75 display gets `rgb565`, because ESPHome's hub75 driver refuses anything else there; see [Quick start, HUB75 matrix](#quick-start-hub75-matrix) |
| `dither` | bool | `true` for RGB565 output (an LVGL layer, or `output_format: rgb565`); not allowed for RGB888 | a 4x4 ordered dither on the way into RGB565, so values under one five bit step light a share of the pixels instead of going black. See [Gamma and what the panel emits](#gamma-and-what-the-panel-emits) |
| `max_power` | percentage | none (`100%`) | a cap on the frame's drive as a share of full white; a frame over it goes out scaled down, the way WLED's automatic brightness limiter does it. See [Power: the estimate and the cap](#power-the-estimate-and-the-cap) |

Every control key here, and on the light effect below, is **pinned**: naming
`speed:` in YAML keeps that value when the effect changes, and leaving it out
lets the new effect's own metadata refill it. That is the single most surprising
thing about the component, and it is what the `select`, `number` and `switch`
entities follow when they republish.

A control moved **at runtime** is pinned the same way unless something turns
pinning off. That is a deliberate difference from WLED, and the palette is
where it shows: on a WLED device, choosing Fire 2012 puts the palette back to
Fire whatever the user had picked, because the effect's metadata declares
`pal=35`. Here the picked palette stays. The four hardware test firmwares turn
runtime pinning off at boot with their "Pin controls" switch, so they behave as
WLED does; the plain examples have no such switch and keep it on. If a select
or number entity that "will not go back to the effect's own value" is not what
you want, add the same switch, or call
`id(fx)->engine().set_sticky_controls(false);` in an `on_boot` lambda.

The 1D-to-2D mapping is not configurable. It comes from each effect's `m12`
metadata key, which is what WLED's "Expand 1D FX" selector sets. The simulator's
`--map` can force it; the component cannot.

### The light effect

```yaml
effects:
  - wled_fx:
      id: strip_fx          # optional, for the select/number/switch platforms
      name: WLED FX
      width: 16             # for a matrix wired as one strip
      height: 16
      serpentine: true
      transform:            # optional, how the strip runs; see below
        swap_xy: false
        mirror_x: false
        mirror_y: false
      use_light_color: true # the light's own colour becomes segment colour 1
      include_1d_effects: true  # only on a matrix, see below
      update_interval: 23ms
      controls: true        # named controls for this pinned effect
      skip_late_frames: true    # see Frame pacing
      render_limit: 60ms
      # plus every control key from the table above
```

`width` and `height` describe a matrix wired as one strip. Give both or neither:
`width` on its own leaves the height at one, which is a strip. Giving both makes
this a 2D output, with everything that follows from it in
[Which effects an output offers](#which-effects-an-output-offers), and giving
neither makes it a 1D one.

By default the first LED is at the top left of the picture, as seen from the
front, and the strip runs along the rows; `serpentine: true` turns every other
row round. `transform` covers the other ways a matrix gets wired, in the words
ESPHome's displays use for the same thing:

| Key | Default | Meaning | WLED's 2D setting |
|-----|---------|---------|-------------------|
| `swap_xy` | `false` | the strip runs along the columns | Vertical |
| `mirror_x` | `false` | the first LED is on the right | Start: right |
| `mirror_y` | `false` | the first LED is at the bottom | Start: bottom |

`mirror_x` and `mirror_y` name a corner of the picture whichever way the strip
runs, and `serpentine` then turns every other column round instead of every
other row. A panel wired in columns from the top right, snaking:

```yaml
      width: 35
      height: 25
      serpentine: true
      transform:
        swap_xy: true
        mirror_x: true
```

`transform` needs a `width` and a `height`; a strip with neither refuses it.
It only moves where each pixel goes: a few comparisons a pixel and no memory.
The display front end's `mirror:` is a different thing: it reflects half of
the picture onto the other half.

Each `wled_fx:` entry in a light's `effects:` list owns a canvas of its own, and
keeps it once it has run, so two of them on one light hold two canvases. Turning
the light off puts the effect back to frame zero but does not hand the memory
back; see the memory note under Licence.

### Gamma and what the panel emits

WLED corrects the finished frame once, with gamma 2.2, in `show()`, and the
LED driver gets the corrected bytes. This component's display front end is that
stage, and since v0.4.0 it carries the same default. A mid grey of 128 in the
engine buffer leaves as 56, which is what a WLED device sends.

Two things sit either side of it and both matter.

**A hub75 panel.** WLED's HUB75 builds compile the panel library with
`-D NO_CIE1931`, so nothing after `show()` touches the value. ESPHome's hub75
driver applies CIE1931 by default, which on top of gamma 2.2 is two curves and
a panel far darker than a WLED one. The four shipped matrix configurations set
`gamma_correct: LINEAR` on the display for that reason, and a configuration
that does not gets a warning at validation naming both curves. The other way
round, `gamma_correct: 1.0` on `wled_fx` with the driver left on CIE1931, is a
reasonable look and is not WLED's.

**A hub75 panel in an LVGL build** gets RGB565 (see the quick start), and the
quantisation happens after this stage: red and blue keep five bits, green six.
With gamma 2.2, plain truncation folds every canvas value below 52 (37 for
green) into black, where the 24 bit path still sends 1 to 7 and the panel shows
faint embers; slow fades and the particle fire lose their tails.

So RGB565 output is dithered by default. Before the low bits are dropped, each
pixel adds a threshold from a 4x4 Bayer matrix, fixed to its place on the
panel, and a value between two steps lights that share of each 4x4 tile at the
step above: a red of 3 out of a step of 8 lights 6 pixels in 16. The tile
keeps the value's average, so a fade goes out as a thinning pattern instead
of stepping to black, at the cost of a fixed fine grain in the dark parts.
`dither: false` puts plain truncation back; `api::set_dither()` flips it at
runtime. It costs a 16 byte table in flash and a little time on the
conversion; see the pull request that added it for measured numbers.

Without the dither, the other ordering is the better one for that build:
`gamma_correct: 1.0` on `wled_fx` and the driver's CIE1931 left on, so the 32
levels are spent on linear values and the curve runs on the widened 8 bit
value inside the driver.

**A light.** ESPHome owns the output stage of a light, its `gamma_correct`
defaults to 2.8, and it corrects *after* its own brightness scaling where WLED
corrects before. Set `gamma_correct: 2.2` on the light, as the strip examples
now do, and a full brightness strip matches a WLED one. A dimmed strip does
not: at half brightness a buffer value of 128 reaches a WLED strip as 28
(`gamma2.2(128) * 128/255`) and an ESPHome strip as 5 (`gamma2.8(64)`). There
is no setting that fixes the ordering, because the light applies the curve
itself after this component has handed over the frame.
The light effect has no `gamma_correct` of its own: it takes the light's, which
also applies to anything else drawn on that light, such as ESPHome's
`addressable_light` display.

| engine buffer | WLED, and this display front end at 2.2 | display front end at 1.0 | light at ESPHome's 2.8 |
|---:|---:|---:|---:|
| 32 | 3 | 32 | 1 |
| 64 | 12 | 64 | 5 |
| 128 | 56 | 128 | 37 |
| 192 | 137 | 192 | 115 |
| 215 | 175 | 215 | 158 |

The last row is Matrix's spawn pixel. The effect builds it as
`gamma8inv(175)` so that the output stage turns it back into 175, which is the
round trip this table is really about.

### Power: the estimate and the cap

A display front end and an LVGL layer add up every channel of a frame while
they convert it, after gamma and both brightness caps, so the sum is what the
panel is driven with. Against full white, three times 255 a pixel, that is the
frame's drive from 0 to 1: `api::power()` for the last frame, and a sensor for
the mean over its polling interval.

```yaml
wled_fx:
  id: fx
  display_id: matrix
  max_power: 40%     # optional; leaving it out is no cap

sensor:
  - platform: wled_fx
    wled_fx_id: fx
    type: power      # percent of full white
    name: Panel drive
```

A LED's current follows the share of time it is on, so this share times the
panel's full white draw estimates the LEDs' current, which is how WLED's
automatic brightness limiter estimates it from the same channel sum. What it
does not see: the hub75 driver's own `brightness`, which scales every LED the
same way, and what the board and the panel draw with every LED off. See the
pull request that added it for a panel measured against a plug.

`max_power` scales a frame over it down with the brightness WLED's limiter
picks, `limit * 255 / sum + 1`, in the same frame rather than the next: the
canvas is converted a second time through a table scaled by that brightness.
A frame under the cap costs nothing extra. Like WLED's, the result can sit one
step over the cap, for the `+ 1`. `api::power_demand()` reads the frame before
the cap; `api::set_max_power()` moves the cap at runtime. A light effect has
neither: its frame goes through the light, which has its own output stage.

### Audio reactive effects

WLED's audio reactive effects read one shared analysis struct: a smoothed volume,
a 16 channel graphic equaliser, a dominant frequency and a beat flag. With no
microphone configured they run on WLED's own `simulateSound()`, so every audio
effect animates out of the box and nothing has to be set up to try them.

Point `audio:` at a microphone and they run on real sound instead. This is a port
of WLED's `audioreactive` usermod: the same pre-filter, the same 512 point FFT,
the same GEQ bin mapping with its pink noise correction, the same AGC presets and
the same post-processing.

```yaml
microphone:
  - platform: i2s_audio
    id: board_mic
    i2s_audio_id: i2s_mic_bus
    i2s_din_pin: GPIO12
    adc_type: external
    channel: left
    bits_per_sample: 32bit
    sample_rate: 22050

wled_fx:
  id: fx
  display_id: matrix
  effect: GEQ
  audio:
    microphone: board_mic
    agc: normal
```

The block sits on a `wled_fx` entry, but the analysis source is process wide:
there is one canvas and one segment, so one microphone serves both front ends.
An entry that carries nothing but `audio:` is the normal way to give the light
effect a microphone, and only one entry may carry the block.

| Option | Type | Default | Notes |
|---|---|---|---|
| `microphone` | microphone source | required | `microphone`, `bits_per_sample`, `channels`, `gain_factor`, exactly as `sound_level` takes them. One channel of 16 bit audio |
| `passive` | bool | `false` | leave the microphone to another component to start and stop, and only listen in. Only useful when something else, a voice assistant or `sound_level`, is already running that microphone; on its own it leaves the analysis permanently silent |
| `gain` | 0 to 255 | `60` | WLED `sampleGain`, the manual input gain. Ignored while AGC is on |
| `squelch` | 0 to 255 | `10` | WLED `soundSquelch`, the noise gate |
| `input_level` | 0 to 255 | `128` | WLED `inputLevel`, and 128 is unity. With AGC off it multiplies the pre-amplifier on both the volume and the GEQ channels, alongside `gain`. With AGC on the AGC owns that stage, and `input_level` becomes a post-amplifier on the GEQ channels only, softened below unity so it cannot mute them |
| `agc` | `off`, `normal`, `vivid`, `lazy` | `normal` | WLED's three AGC presets, a PI controller over the input level |
| `scaling` | `none`, `log`, `linear`, `sqrt` | `sqrt` | WLED `FFTScalingMode`, how a GEQ channel maps to 0 to 255 |
| `limiter` | bool | `true` | WLED's dynamics limiter on the smoothed volume |
| `attack` / `decay` | time | `80ms` / `1400ms` | limiter attack and decay, and the decay picks the GEQ fall-off curve |
| `mic_filter` | bool | `false` | an IIR band pass, 90 Hz to 20 kHz, over the raw samples |
| `bandpass` | bool | `false` | WLED's alternative bin mapping that ignores everything under 100 Hz |
| `task_in_psram` | bool | `false` | put the analysis task's stack in PSRAM |

Notes worth knowing before you tune it:

* **Sample rate.** 22050 Hz is what the usermod assumes and is the best match for
  its bin mapping. Any rate the microphone supports works: the GEQ bin ranges are
  rescaled from upstream's 22050 Hz reference so each channel keeps the frequency
  band WLED gave it, and the dominant frequency is reported in Hz either way.
* **The noise gate is aggressive.** Upstream's gate zeroes the filter state, not
  just its output, so a signal has to be roughly five times `squelch` before
  anything passes at all. If everything stays dark, lower `squelch` before
  reaching for `gain`.
* **Prefer `agc` over `gain_factor`.** The microphone source's `gain_factor` is a
  plain integer multiplier applied before the analysis; the AGC is a controller
  that tracks the room.
* ESP32 only, because ESPHome's `microphone` is.

The FFT runs on its own FreeRTOS task, never in the render loop, and every buffer
it uses is allocated once at setup. On ESP32 it uses `espressif/esp-dsp`, which
ESPHome already pins, so this adds no new third party dependency: the ESP32
assembly kernel on a plain ESP32, the S3 one on an S3, and the library's ANSI C
one elsewhere. The host simulator, and any target without esp-dsp, falls back to a
small radix-2 transform in `wf_fft.cpp`, and the analysis itself is identical
either way.

Enabling audio on an ESP32 costs about 55 to 60 KB of flash and 9 KB of static
RAM, most of it the `microphone`, `i2s_audio` and `audio` components rather than
the analysis, plus a 12 KB task stack and an 11 KB ring buffer at runtime.

### Effects that show the time

Analog Clock 2D, from WLED after 16.0.1, reads the local time. WLED has a clock of
its own; ESPHome has the `time:` component, so point `time_id:` at one:

```yaml
time:
  - platform: homeassistant
    id: ha_time

wled_fx:
  id: fx
  display_id: matrix
  time_id: ha_time
```

Any `time:` platform does, and its `timezone:` is the one shown. One entry carries
the option for the whole build, and an entry with nothing else is fine beside a
light effect. Without it the effect is left out of the firmware and of every list,
and naming it is a configuration error, in a `wled_fx.set_effect` or
`wled_fx.play_once` action too. A name that comes from a lambda is only known on
the device, which logs a warning and keeps the effect it is on. Until the clock has
been set, the dial is drawn without hands.

### Which effects an output offers

Not every effect runs on every shape of output, so a `wled_fx` front end offers
the ones that do and hides the rest. The shape is fixed by the configuration,
so this is decided when you build rather than guessed at runtime.

| Output | What it is | What it offers |
|---|---|---|
| 1D | an addressable light with no `width` and `height` | 1D effects and 1D+2D effects |
| 2D | any display, or a light given `width` and `height` | 2D, 1D+2D, 2D particle and 2D audio effects |

A 2D-only effect on a strip paints a solid colour and nothing else, which is
what WLED does too and is never what anybody meant, so it is not offered and
there is no way to ask for it. A 1D effect on a matrix does work, through WLED's
own 1D-to-2D mapping, but a line stretched over a panel is rarely what somebody
was after, so those are hidden by default and one option brings them back:

```yaml
wled_fx:
  id: fx
  display_id: matrix
  include_1d_effects: true
```

That is the one line an error message will tell you to add. Naming an effect the
configured output cannot run is a configuration error that says which case it is
and what to do about it, the `select` entity only lists what is offered, and an
action or an API call asking for something else logs a warning and is ignored
rather than leaving the panel on a solid fill.

It also decides what gets compiled. With no `effects:` allow-list, a build whose
only outputs are matrices carries only the effects a matrix can show, so the
1D-only effects cost nothing. Measured on `examples/m1-hub75.yaml`, an ESP32-S3
esp-idf build, ESPHome 2026.11.3: 889,783 bytes of flash with the 72 effects a
matrix offers without a clock and 975,951 with `include_1d_effects: true` and
the 237 it can carry, so the 165 effects a panel was never going to show are
**86,168 bytes**, about 84 KB. RAM is identical to the byte, because the
canvas is sized from the panel and not from the effect list. The two totals
move with the ESPHome version; the difference between them does not.

`effects:` and `include_1d_effects` are independent. The allow-list narrows what
is built; this decides what a given output may show of it. An allow-list naming
something no configured output could ever show is an error, because it would be
flash spent on nothing.

Dimensionality comes from each effect's own WLED metadata, with one exception.
`Flow Stripe`'s metadata string has no dimensionality group at all, so the
fourth `;` group that WLED and this port both read as one is really its
defaults; the answer that falls out is right and the reasoning is not. The
`FLAG_OVERRIDES` table in `components/wled_fx/wf_registry.cpp` pins it, and both
the firmware and the config validation read that one table.

#### Upgrading from 0.2.x

A configuration that names a 1D effect on a display, or on a light with a
`width` and a `height`, used to build and now fails with an error naming the one
line to add. Two ways out, and the error says both: add
`include_1d_effects: true` to keep exactly what you had, or pick a 2D effect and
take the flash back. Nothing on a plain strip changes.

### Trimming the build

Listing effects compiles only those in. Measured on an ESP32 with esp-idf, on a
config stripped to nothing but the light and the component so the delta is all
effects: 343,343 bytes of flash with all 223 compiled in, 226,115 with an
allow-list naming one, so the other 222 effects are 117,228 bytes, about 114 KB.
RAM is the same either way, within a hundred bytes, because the canvas is sized
from the strip and not from the effect list. `PLAN.md` records the config and
the whole-firmware figures for the four examples.

```yaml
wled_fx:
  effects:
    - Fire 2012
    - Rainbow
```

Names are the WLED display names, case insensitive. A name that matches nothing
is a configuration error, with the nearest registered name suggested. The same
check applies to `effect:` and `palette:` anywhere they appear, so a typo is
caught at `esphome config` time rather than silently leaving the device on
whatever it booted with.

### Platforms and actions

```yaml
select:
  - platform: wled_fx
    wled_fx_id: fx
    type: effect      # or palette
    name: Effect
    # `scope` narrows an effect list. `all`, the default, is everything this
    # output offers. On a matrix with include_1d_effects: true that is all 238
    # and two thirds of them are 1D effects drawn through WLED's 1D-to-2D
    # mapping, which look like a line crawling across the panel. `panel` lists
    # what a 2D output offers without the opt-in and `strip` lists what a 1D
    # output offers, both read from the same rule the component enforces, so a
    # panel can have one dropdown of the effects that suit it and a second,
    # named for what it is, holding the mapped ones. While an effect outside
    # its scope is running, a select holds its last value.
    scope: all        # or panel, strip
    # `true` brings back the last choice made here after a reboot, instead of
    # the effect in the YAML or the effect's own palette. With two effect
    # selects, set it on one of them only.
    restore_value: false

number:
  - platform: wled_fx
    wled_fx_id: fx
    type: speed       # intensity, custom1, custom2, custom3
    name: Speed       # the range is fixed by the type, 0 to 255 or 0 to 31
    restore_value: false  # or true, as on the select

switch:
  - platform: wled_fx
    wled_fx_id: fx
    type: check1      # check2, check3
    name: Check 1

# The three WLED colour slots. A light is the only ESPHome entity that renders
# as a colour picker, in web_server and in Home Assistant both.
light:
  - platform: wled_fx
    wled_fx_id: fx
    type: color1      # color2, color3
    name: Color 1

# What those generic controls are called in the effect that is running, read
# out of its WLED metadata and republished on every effect change. Controls the
# effect does not use are left out.
#   Effect speed · Effect intensity: Spawning rate · Custom 1: Trail · Check 1: Custom color
#   Color 1: Spawn · Color 2: Trail
text_sensor:
  - platform: wled_fx
    wled_fx_id: fx
    type: controls    # or colors
    name: Effect controls

# Microseconds per frame, averaged over the time the current effect has been
# running, with its first second left out. `type: power` on a display front end
# or a layer is the frame's drive instead; see Power: the estimate and the cap.
sensor:
  - platform: wled_fx
    wled_fx_id: fx
    type: render_time  # or output_time
    name: Effect render time
  # Frame deadlines that passed without a frame, counted since boot.
  - platform: wled_fx
    wled_fx_id: fx
    type: skipped_frames
    name: Skipped frames
```

Colour 1 is also the master, as it is in WLED: its brightness scales the whole
finished frame and turning it off blanks a panel driven by the display front
end. Colour 2 and colour 3 are plain slots, so their brightness dims that
colour and off makes it black. On the light front end set `use_light_color:
false` if you want colour 1 to come from this entity rather than from the
light's own colour.

Actions: `wled_fx.set_effect`, `wled_fx.next_effect`, `wled_fx.set_palette`,
`wled_fx.set_custom_palette` (see [Custom palettes](#custom-palettes)), `wled_fx.set_text`, `wled_fx.set_speed`, `wled_fx.set_intensity`,
`wled_fx.set_custom1` to `set_custom3`, `wled_fx.set_check1` to `set_check3`,
`wled_fx.set_color`, `wled_fx.set_throttle` (see [Frame pacing](#frame-pacing)),
and on a display front end `wled_fx.start` and `wled_fx.stop`.

```yaml
- wled_fx.set_color:
    id: fx
    color: 2      # 1, 2 or 3
    red: 255
    green: 170
    blue: 0
```

### Custom palettes

Up to four palettes can be built from colours, in YAML or at runtime. They are
WLED's custom palettes: the same 16 entry gradient WLED builds from a palette
file with the same stops, the same IDs (200 for the first, down to 197), and
listed after the 73 fixed ones as `Team`, `Team 2`, `Team 3` and `Team 4`. A
custom palette that was never set is not on any list, so a build without them
offers the 73 fixed palettes only.

```yaml
wled_fx:
  id: fx
  display_id: matrix
  palette: Team
  custom_palettes:
    - colors: ["#0C2340", "#FA4616"]             # Team
    - colors: ["#C8102E", "#FFB81C", "#FFFFFF"]  # Team 2
```

Colours are `"#RRGGBB"`, `"RRGGBB"`, or a number such as `0xC8102E`, and are
spread evenly from one end of the gradient to the other. `custom_palettes` is
one list for the whole build, written on one entry (a bare entry with nothing
else is fine); every output and light effect can use them.

To change one while running, for a team picked from Home Assistant or a game
feed:

```yaml
- wled_fx.set_custom_palette:
    id: fx
    index: 0                          # 0 to 3, Team to Team 4
    colors: ["#002244", "#69BE28"]
- wled_fx.set_custom_palette:
    id: fx
    index: 1
    colors: !lambda "return {0x002244, 0x69BE28, 0xA5ACAF};"
```

The gradient is built once, when it is set; a frame only copies it. An output
already on that palette shows the new colours from its next frame. A palette
select lists a new one at its next republish, and Home Assistant only learns a
new option when it connects again, so set them at boot (in YAML, or an
`on_boot` action) when the dropdown there should list them. From C++, `api.h`
has `set_custom_palette()` taking positioned stops, `set_custom_palette_colors()`,
`clear_custom_palette()` and `custom_palette_id()`. A cleared or unset custom
palette draws as Party, as on WLED.

### Named controls for one pinned effect

The eight generic entities above are as good as it gets for a build that
switches between effects: an ESPHome entity's name is fixed when the firmware
is built, and WLED renames and hides its controls per effect. A configuration
that runs **one** effect and never changes it can have the other trade instead.

```yaml
wled_fx:
  id: fx
  display_id: matrix
  effect: Matrix
  controls: true
```

That builds, at compile time, one entity per control Matrix actually uses,
named what WLED names it:

| Entity | What it is |
|---|---|
| `number` Effect speed | Matrix leaves the speed slider at WLED's own name |
| `number` Spawning rate | intensity |
| `number` Trail | custom1 |
| `switch` Custom color | check1 |
| `light` Spawn | colour 1, and the panel's master brightness and on/off |
| `light` Trail | colour 2 |

There is no effect select, no palette select because Matrix does not use a
palette, no Custom 2, and no "Effect controls" text sensor explaining what
Custom 1 means today, because the answer is fixed.

On the light front end it goes on the effect, which is the thing that owns the
engine there:

```yaml
light:
  - platform: esp32_rmt_led_strip
    # ...
    effects:
      - wled_fx:
          id: strip_fx
          name: Fire
          effect: Fire 2012
          controls: true
```

Colour 1 is the light's own colour while `use_light_color` is true, which is
the default, so no second entity is made for it. On a display, colour 1 always
gets a light even when the effect uses no colour slot, because there it also
carries the master brightness and the on/off for the whole panel; it is called
"Panel" in that case.

Everything about what exists and what it is called comes from the effect's
verbatim WLED metadata string, read out of the C++ registration tables at
config time. There is no table of effect parameters on the Python side.

#### Customising

`controls:` also takes a mapping. Every key is optional.

| Option | Notes |
|---|---|
| `name_prefix` | put in front of every name, so "Fall speed" becomes "Rain Fall speed" |
| `icon`, `entity_category` | applied to every entity |
| `web_server` | applied to every entity, which is how they share a sorting group; the entity's own schema validates it, so the fields are whatever the installed ESPHome supports |
| `restore_value` | keep the value across a reboot instead of taking the effect's default again. Sliders and the palette store it; a checkmark becomes a switch whose `restore_mode` comes up on the effect's own default. Colour slots already restore, being lights, and naming it on one is an error |
| `speed:`, `intensity:`, `custom1:` … `check3:`, `palette:`, `color1:` … `color3:` | the same four keys again plus `name`, for one control. `false` leaves that control out entirely |

```yaml
wled_fx:
  id: fx
  display_id: matrix
  effect: PS Fire
  controls:
    name_prefix: Fire
    speed:
      restore_value: true
      icon: mdi:speedometer
    check2: false        # Cylinder, which a flat panel never wants
    color1:
      name: Panel
```

A control is addressed by its slot, `custom1` and `check2`, rather than by the
name WLED gives it, because two controls of one effect can share a name: Matrix
has both a slider and a colour slot called Trail. Naming a slot the effect does
not use is an error that lists every slot it does, with WLED's name beside
each, so the spelling is one failed build away rather than something to look
up. The **entity** names never say Custom 1 or Check 1.

#### What it will not do

`controls:` is for one pinned effect, and the three ways of asking for
something else are errors rather than something that half works:

* **No `effect:`.** There is nothing to name the entities after.
* **A generic `number`, `switch`, `select` or `light` platform pointing at the
  same controller.** That is two entities over one control, one of them called
  Custom 1.
* **An `effects:` allow-list naming anything but the pinned effect.** The named
  entities would be the wrong ones for whatever else got selected.

A build that switches between effects keeps the generic entities and the
`controls` text sensor, which is what that text sensor is for.

#### What it costs

Pinning also decides what gets compiled: with no `effects:` list of its own, a
build whose every output is pinned carries that one effect and nothing else.
Measured on `examples/m1-matrix-named.yaml` against the same configuration with
the generic entity set and every effect a 64x64 panel offers, both ESP32-S3
esp-idf builds, ESPHome 2026.11.3, built on Linux:

| Build | Flash | RAM |
|---|---:|---:|
| Pinned to Matrix, named controls | 808,883 | 110,271 |
| Pinned to Matrix, generic entities | 819,427 | 111,199 |
| All 64 matrix effects, generic entities | 890,511 | 111,295 |

So the six named entities are **10,544 bytes** of flash and **928 bytes** of
RAM less than the seventeen generic ones they replace, and compiling Matrix
alone instead of the 64 a panel offers is another **71,084 bytes**: **81,628
bytes**, about 80 KB, between the two ends. The canvas is sized from the panel
rather than from the effect list, so the 96 bytes of RAM between the last two
rows is the registry tables and nothing else.

A configuration that does not use `controls:` pays almost nothing for it: the
entity platforms are only pulled into a build that asked for them. Measured on
`examples/m1-hub75.yaml`, which uses none of this, the difference is **440
bytes of flash and 24 bytes of RAM**, which is the optional `restore_value`
storage on the three numbers and two selects that configuration does have.

`docs/NAMED-CONTROLS-REVIEW.md` has the full entity list for each of the three
examples and the exact error messages.

### Starting and stopping

A display front end renders from boot unless it has `autostart: false`. A
firmware that shows the effect as one page among others, and hands the panel
to LVGL or its own drawing the rest of the time, starts and stops it:

```yaml
wled_fx:
  id: fx
  display_id: matrix
  autostart: false
  loop_interval: 8ms
  on_start:
    - lvgl.pause:
  on_stop:
    - lvgl.resume:

# then, from a page change, a button or a script
- wled_fx.start: fx
- wled_fx.stop: fx
```

`start` restarts the current effect so it draws its first frame again, resets
the frame clock and the profiler, lowers the main loop interval (see
[`loop_interval:`](#loop_interval)) and enables the loop. `stop` parks the loop
and puts the interval back. Both do nothing when the effect is already in that
state, and `on_start` / `on_stop` only run on a real change. Called before setup
they decide what setup does; after a failed setup they do nothing. A lambda has
the same three calls in `api.h`: `start()`, `stop()` and `running()`.

Starting does not touch the effect's controls. To put one back to the running
effect's own default, for example the palette a page pinned, call
`api::reset_control(id(fx), api::Control::PALETTE)` before starting.

A firmware that did this by hand (a priority -200 `on_boot` lambda calling
`disable_loop()`, then saving the loop interval, setting 8 ms, resetting the
frame clock and the profiler and calling `enable_loop()` on each page change)
can drop all of it for `autostart: false`, `loop_interval: 8ms` and the two
actions. `8ms` keeps exactly what the hand steps did; `auto` would ask for 7 ms
at the default 23 ms frame. Don't mix the two: `running()` only knows about
`start()` and `stop()`.

### Playing an effect once

`wled_fx.play_once` plays one effect for a set time, for a score or a doorbell,
then puts back what was running: the same effect from its first frame, with
its palette, every control and which of them were pinned exactly as before.

```yaml
button:
  - platform: template
    name: Celebrate
    on_press:
      - wled_fx.play_once:
          id: fx
          effect: PS Fireworks
          duration: 6s
          fade_in: 200ms      # optional, default none
          fade_out: 500ms     # optional, default none
          until_dark: true    # optional: end once the last spark is out
          palette: Party      # optional, like every control below
          intensity: 180      # speed, custom1 to custom3, check1 to check3 too
          on_done:
            - logger.log: "Celebration over"
```

- The one-shot starts on its own effect's defaults, not on the controls
  pinned for the effect it interrupts, then takes the ones given here. Every
  option can be a lambda.
- Its clock starts on its first rendered frame. The fades scale the whole
  frame through the brightness table, so they cost nothing between level
  changes.
- `until_dark` ends it once the frame has been lit and then stayed dark (no
  channel above 8) for 3 frames in a row. It still ends at `duration` if that
  never happens. PS Fireworks at its defaults on a 32x32 output burns out a
  few frames before 3 s.
- A second `play_once` while one plays replaces it, and what comes back is the
  state from before the first. The first one's `on_done` does not run. A
  second score restarts the celebration rather than being dropped.
- Picking an effect any other way while one plays (a select, an action, a
  lambda) ends it and keeps the new effect. A control changed while one plays
  is dropped when the old state comes back.
- On a display or LVGL layer that is stopped, `play_once` starts it and the
  end stops it again, so `on_start` and `on_stop` run around it. `wled_fx.stop`
  ends a one-shot.
- On a light effect it plays only while that effect is the light's running
  effect; otherwise it is refused with a warning in the log.
- `on_done` runs once however it ends, after the old state is back.

From C++, `api.h` has the same: `one_shot()`, `set_one_shot_control()`,
`play_once()` with an optional done callback, `one_shot_active()` and
`end_one_shot()`. `examples/m1-hub75-api.yaml` uses both.

### Crossfading between effects

`transition` fades from one effect to the next instead of cutting. Both keep
animating while it runs: the old one fades out as the new one fades in.

```yaml
wled_fx:
  - id: fx
    display_id: matrix
    effect: DNA
    transition: 1s    # default 0s: an effect change cuts, as before
```

The light effect takes the same key under `wled_fx:` in `effects:`.

- At 0, the default, nothing changes: no second canvas, no extra work.
- Above 0, setup allocates a second canvas once and keeps it, in PSRAM where
  the board has some. That is 4 bytes a pixel: 32 KB at 128x64, 64 KB at
  128x128 or 256x64. The outgoing effect also keeps a scratch block of its own,
  which grows once to the largest effect it has run (33 KB for Soap at 128x64)
  and is reused after that. Nothing is allocated per crossfade.
- During a crossfade both effects render every frame, so a frame takes the
  two effects' render times plus the blend. A pair of heavy effects runs
  slower for the length of the fade.
- The blend is linear in the effect's own colours, before brightness and
  gamma, in 256 steps. The midpoint is the two frames averaged.
- An effect change during a crossfade starts a new one from the effect that
  was fading in. A one-shot cuts in and out with its own fades, and ends any
  crossfade that was running.
- From C++: `set_transition_ms()`, `transition_ms()`, `can_transition()` and
  `in_transition()` in `api.h`. A build configured at 0 has no second canvas,
  so setting a time later still cuts; `can_transition()` says which kind of
  build this is.

### An effect as an LVGL layer

A firmware whose display belongs to LVGL can put an effect behind (or in
front of) its widgets instead of pausing LVGL to hand the panel over. An entry
with an `lvgl:` block, in place of `display_id`, draws into an LVGL canvas.
LVGL keeps the panel: it draws the canvas with the labels and images over or
under it and flushes the result through the same display driver it always uses.

```yaml
wled_fx:
  id: fx
  lvgl:
    page_id: clock_page   # make a canvas on this page...
    x: 0
    y: 0
    width: 128
    height: 64
    # canvas_id: my_canvas  # ...or draw into a canvas widget the page has
    blend: under            # under every other widget on the page, or `over`
    opacity: 100%
    max_brightness: 60%     # cap the effect so text over it stays readable
  effect: Plasma Ball
```

| option | default | what it does |
|---|---|---|
| `page_id` | | an LVGL page to create a canvas on, at `x`, `y`, `width`, `height`. Its buffer comes from LVGL's allocator, which ESPHome points at PSRAM first |
| `canvas_id` | | an existing `canvas` widget to draw into instead, sized and placed by the widget. It must not be `transparent: true` |
| `blend` | `under` | `under` puts the canvas below its siblings, `over` above them. Applied at setup and on every start, and from a lambda with `api::apply_z_order()` after a firmware brings something else to the front |
| `opacity` | `100%` | how much of the effect LVGL draws over what is under the canvas. `0%` is refused: stop the layer instead |
| `max_brightness` | `100%` | a cap on every pixel, on top of the master brightness. It is folded into the output table, so it costs nothing per pixel |

Exactly one of `page_id` and `canvas_id`. `display_id`, the top level `width`
and `height`, and `output_format` do not apply. Everything else does:
`autostart`, `wled_fx.start` / `wled_fx.stop`, `on_start` / `on_stop`, the
entities, the actions and `api.h`, where a layer is an `api::Layer`, which is
also an `api::Display`. The frame interval defaults to 33 ms here, about 30
frames a second, because LVGL redraws the canvas and whatever is over it each
frame and flushes it to the panel.

What it does and does not do each frame:

- One loop over the region converts the 32 bit canvas straight into the LVGL
  canvas's RGB565 buffer through the output table (gamma, master brightness,
  the cap), then invalidates the canvas. There is no frame buffer of wled_fx's
  own and no `draw_pixels_at()`.
- Nothing is rendered while the canvas is hidden, or a parent of it is, or its
  page is not the one showing (`lv_obj_is_visible()`).
- A stopped layer is parked, renders nothing, and is fully transparent rather
  than frozen on its last frame. The master output off (colour 1's light)
  makes it transparent too. It shows again with the first frame after.
- A canvas buffer wider than the display, a page laid out for two panels
  running on one, is drawn only as far as the display shows.

Nothing pauses LVGL, so `lvgl.pause` / `lvgl.resume` in `on_start` /
`on_stop` are not needed and would stop the layer being seen at all.
`examples/m1-hub75-lvgl-layer.yaml` is a full configuration.

What it costs, measured on an ESP32-S3 with ESPHome 2026.11.3, built on
Linux, a 128x64 HUB75 panel and one LVGL page with a label (the example's
configuration):

| build | flash | static RAM |
|---|---:|---:|
| LVGL page, no wled_fx | 931,583 | 108,895 |
| wled_fx through `display_id`, same page | 1,037,619 | 110,943 |
| wled_fx as a layer on the page | 1,045,651 | 110,975 |

So the layer costs 8,032 bytes of flash and 32 bytes of static RAM over the
display front end, most of it LVGL's own canvas and image widgets, which a
configuration without a layer leaves out. At run time a 128x64 layer holds
the engine's 32 bit canvas (32 KB, `canvas_memory` decides where) and the
LVGL canvas's RGB565 buffer (16 KB, from LVGL's allocator), and no frame
buffer of its own.

On the panel, the conversion into the LVGL canvas took about 0.9 ms a frame
at 128x64, and LVGL redrew the panel once per frame. The effect's own render
sets the rest: Plasma Ball renders in about 22.5 ms at 128x64, so it held 20.4
frames a second against the 33 ms interval, and Crazy Bees held 30.3. On a
page that is not showing, and while the layer is stopped, both counts fell to
0 and the loop time from 50 ms to 12 to 17 ms.

## Matrix sizes

Any size up to 16384 pixels runs. 128x128 (four 64x64 panels in a square)
and 256x64 (four 64x64 panels in a row, or two 128x64 panels side by side)
are the two largest layouts, and each has an example:
[`examples/hub75-128x128.yaml`](examples/hub75-128x128.yaml) and
[`examples/hub75-256x64.yaml`](examples/hub75-256x64.yaml).

**No 128x128 or 256x64 hardware has been on the bench.** Everything below
comes from the host simulator and from builds. Running these sizes on real
panels, and judging how they look and how fast they run, is still to be done
by whoever has the panels.

What has been checked:

* Every effect runs at 128x128 and 256x64 in the host simulator under
  AddressSanitizer and UndefinedBehaviorSanitizer, in CI, with no
  out-of-bounds write, no overflow and no allocation after the first frame.
* WLED refuses a matrix side over 255, so 256x64 is past anything WLED
  builds. Crazy Bees put every bee in column 0 there, and PS Galaxy's star
  field overflowed a 32 bit product from 128 columns up at full speed; both
  are fixed. PS Galaxy keeps WLED's behaviour at every size WLED builds;
  Crazy Bees, with eight others, takes WLED's own later fixes for large
  panels (PORTING.md, deviation 40).
* Both examples compile on an ESP32-S3 with ESPHome 2026.11.3. The panel
  size changes neither flash nor static RAM, because every buffer that grows
  with it is allocated at boot. Those are about 245 KB at 16384 pixels, most
  of it the canvas and frame buffer in PSRAM and the hub75 driver's 131 KB DMA
  buffer in internal RAM; [docs/MEMORY.md](docs/MEMORY.md#panel-size-what-128x128-and-256x64-cost)
  has them buffer by buffer.
* The driver's second DMA buffer for `double_buffer: true` would be another
  131 KB of internal RAM, which an ESP32-S3 does not have free with wifi up,
  so both examples set `double_buffer: false`.
* Render time per effect at both sizes, on the host, is in
  [docs/EFFECT-COSTS.md](docs/EFFECT-COSTS.md). The median effect takes about
  4 times as long as at 64x64 (3.9 times at 128x128, half of them between 3.7
  and 4.0; 4.0 times at 256x64). Device frame rates at these sizes have not
  been measured.
* A crossfade (`transition_length` above 0) allocates a second canvas at
  setup: 67,152 B at 128x128 and 68,688 B at 256x64, in PSRAM, plus the
  outgoing effect's scratch block while one runs. The dither, frame pacing,
  the power estimate and the custom palettes allocate nothing that grows
  with the panel. The host tests run the dither, the power estimate and frame
  pacing at both sizes; a custom palette is a 48 B table at any size.

ESPHome 2026.11.3, built on Linux:

| Build | Flash | Static RAM |
|---|---:|---:|
| `m1-hub75.yaml`, 64x64, for comparison | 873,519 B | 110,183 B |
| `hub75-128x128.yaml` | 872,019 B | 110,119 B |
| `hub75-256x64.yaml` | 872,015 B | 110,119 B |

## Performance

The frame gate targets WLED's own 23 ms, about 43 fps. Whether an effect
reaches it depends on the board, the canvas size and the effect.

Measured on an Apollo M-1, an ESP32-S3 at 240 MHz with octal PSRAM driving a
64x64 HUB75 panel, against a WLED 16.0.1 device on the same panel: at v0.4.1
this port held 40 fps or better on 58 of its 223 effects with a median of
34.6 fps, where WLED holds it on 199 of 216 with a median of 43.0. v0.5.0 is
about closing that. On the host benchmark, over all 223 effects at 64x64, a
frame went from 94.0 us to 54.8 us, a factor of 1.71, with no pixel of any
frame of any effect changing.

Three options control it, and each can be turned off on its own.

### `optimize:`

ESPHome compiles a firmware with -Os on both frameworks. That is right for a
firmware, which is mostly setup code, and wrong for a per-pixel loop that runs
43 times a second, which is why WLED compiles its own hottest functions with
`__attribute__((optimize("O2")))`.

`optimize: speed`, the default, puts this component's own translation units, and
nothing else in the build, on -O2 through a `#pragma GCC optimize` in
`wf_optimize.h`. `optimize: size` leaves them at -Os. It is one flag for the
whole build, so every `wled_fx:` entry has to agree and config validation says
so rather than taking the last one.

The flash cost, ESPHome 2026.8.2:

Image size in bytes, ESPHome 2026.8.2, `esphome compile` of each example:

| Configuration | v0.4.1 | v0.5.0 `optimize: size` | v0.5.0 `optimize: speed` | speed costs |
|---|---|---|---|---|
| `examples/m1-hub75.yaml` | 883,027 | 882,567 | 894,643 | **+12,076** |
| `examples/m1-hub75-audio.yaml` | 937,107 | 936,707 | 948,567 | **+11,860** |
| `examples/strip-esp32.yaml` | 888,287 | 888,267 | 911,475 | **+23,208** |
| `examples/strip-esp32-arduino.yaml` | 975,659 | 975,451 | 998,587 | **+23,136** |
| `hardware-test/m1-test.yaml` | 1,036,315 | 1,036,215 | 1,069,655 | **+33,440** |
| `hardware-test/m1-test-audio.yaml` | 1,096,123 | 1,095,975 | 1,132,335 | **+36,360** |
| `hardware-test/matrix-test.yaml` | 1,024,251 | 1,023,459 | 1,056,331 | **+32,872** |
| `hardware-test/strip-test.yaml` | 977,919 | 977,783 | 1,004,163 | **+26,380** |

`optimize: size` lands within a few hundred bytes of v0.4.1 on every one
of them, and slightly under it, because the two 2D pixel accessors moved
into a header and stopped being emitted as functions. So the column to read
is the last one: speed costs 12 KB on a matrix build that compiles only the
64 effects a matrix offers, and up to 36 KB on a build carrying all 223.

Statically allocated RAM, bytes:

| Configuration | v0.4.1 | v0.5.0 `optimize: size` | v0.5.0 `optimize: speed` |
|---|---|---|---|
| `examples/m1-hub75.yaml` | 126,411 | 126,691 | 126,691 |
| `examples/m1-hub75-audio.yaml` | 135,331 | 135,603 | 135,603 |
| `examples/strip-esp32.yaml` | 126,115 | 126,155 | 126,147 |
| `examples/strip-esp32-arduino.yaml` | 126,883 | 126,907 | 126,899 |
| `hardware-test/m1-test.yaml` | 129,959 | 130,303 | 130,303 |
| `hardware-test/m1-test-audio.yaml` | 140,239 | 140,591 | 140,591 |
| `hardware-test/matrix-test.yaml` | 129,619 | 129,707 | 129,707 |
| `hardware-test/strip-test.yaml` | 129,619 | 129,643 | 129,635 |

The setting does not move RAM. The few hundred bytes v0.5.0 adds are the
new lookup table and the cached geometry, not the optimisation level.

### `canvas_memory:`

ESPHome's default allocator prefers PSRAM. The canvas is 16 KB on a 64x64 panel
and every effect reads and writes it several times a frame in scattered order,
which is the access pattern PSRAM is worst at.

`canvas_memory: auto`, the default, asks for internal RAM for the canvas, the
frame buffer and the small per-frame scratch buffers, then looks at what is left
and hands the block back if taking it would leave less than 48 KB of internal
heap or no free block of 16 KB. Wifi, the API and OTA all want internal RAM
after `setup()` has run, and a panel that renders fast and cannot join a network
is not a trade worth making. `internal` takes it whenever the allocation
succeeds at all. `psram` never does, which is v0.4.1's behaviour.

The effect scratch block is deliberately left in PSRAM whatever this is set to:
it reaches 25 KB on the particle effects and would be competing with the canvas
for exactly the memory the canvas needs.

The floors are deliberately cautious, because a device that renders fast and
cannot join a network is a worse outcome than one that renders at v0.4.1's
speed. If `dump_config` says the canvas went to external RAM on a board you know
has room, `canvas_memory: internal` takes it anyway; that is what the log line
is there for.

`dump_config` prints the policy, where each buffer landed and how much internal
heap is left:

```
[C][wled_fx]: WLED FX display:
[C][wled_fx]:   Canvas: 64x64
[C][wled_fx]:   Main loop interval: 7 ms
[C][wled_fx]:   Optimised for: speed
[C][wled_fx]:   Memory policy: auto (canvas in internal RAM, frame buffer in external RAM)
[C][wled_fx]:   Internal heap free: 58240 bytes, largest block 22528
```

### `loop_interval:`

ESPHome runs its component phase at most every 16 ms. A 23 ms frame deadline
against a 16 ms tick is meant to alternate one tick and two for an average of
23 ms, and for a cheap effect it does. It stops working as soon as a rendered
tick runs long: ESPHome times the next tick from the start of the last one, so a
tick that took 19 ms pushes the one after it a further 16 ms out, the deadline
falls in the gap and the frame lands at 35 ms instead of 23.

`loop_interval: auto`, the default, asks ESPHome for a third of `update_interval`
floored at 4 ms, so the gate lands within one short tick of every deadline. It
only ever lowers the interval and never raises it, so nothing else in the
firmware loses responsiveness it already had, and the frame gate still
accumulates its deadline, so nothing renders faster than it was asked to. The
cost is that every component's `loop()` is polled more often, which on a mains
powered panel is idle time being spent.

The interval is only lowered while the effect runs. `wled_fx.stop` puts back
the value it found, unless something else changed the interval in the meantime,
in which case that change is left alone. With `autostart: true` and nothing
ever stopping it, that is the same as before: lowered once at boot.

This is the one setting here that changes something outside this component.
`loop_interval: never` means wled-fx never reads or writes ESPHome's interval,
not at start and not at stop, and it is the first thing to try if anything else
in a firmware starts behaving oddly.

It is a display front end option and the light effect has no equivalent, which
is deliberate rather than an omission: the quantisation only bites when a
rendered tick overruns 16 ms on its own, and that takes a canvas of thousands of
pixels. A 60 LED strip, or a 16x16 matrix on the light path, renders in
microseconds and the alternating pattern the frame gate was designed around
works exactly as intended.

### `render_scale:` and `mirror:`

A big panel costs an effect its frame rate: most effects take four to five
times as long at 128x64 as at 64x32. `render_scale` trades resolution for
that time. At `render_scale: 2` a 128x64 display renders a 64x32 canvas and
each canvas pixel is drawn as a 2x2 block; `4` renders 32x16 and draws 4x4
blocks. This is WLED's segment grouping, done once at the output instead of
inside every effect. The canvas and every effect's scratch memory shrink with
the render size, because an effect sizes everything from the segment it is
given: Soap's scratch goes from 33,164 bytes at 128x64 to 8,396 at 64x32.

`mirror: x` renders the left half and reflects it into the right half,
`mirror: y` the top half into the bottom, and `both` a quarter into all four.
It is a reflection, as WLED's segment mirror is, not a copy: the right edge
shows the left edge's column. With an odd number of columns the middle one is
drawn once.

The two combine: `render_scale: 2` and `mirror: x` on 128x128 renders 32x64.

```yaml
wled_fx:
  - display_id: matrix
    render_scale: 2
```

| Effect at 128x64, host us a frame | Scale 1 (128x64) | Scale 2 (64x32) | Scale 4 (32x16) |
|---|---:|---:|---:|
| Soap | 409.6 | 98.4 | 23.6 |
| Plasma Ball | 343.8 | 90.8 | 23.9 |
| Sun Radiation | 347.9 | 77.8 | 20.4 |

The rest of the output stage works on the enlarged frame as it would on a
full size one. A crossfade blends the two small canvases, and its second
canvas shrinks with the first. The `dither` threshold comes from each output
pixel's own position, so the pattern stays fixed to the panel at any scale.
The power estimate and `max_power` count every output pixel, so `power` reads
the same share of white as the same picture drawn at full size.

Without the dither, writing the frame also gets cheaper, because each canvas
pixel goes through the output table once and is then copied: 13.1 us at
scale 1, 4.9 at scale 2 and 2.7 at scale 4 for a 128x64 RGB565 frame on the
host. With the dither every output pixel is converted, so it saves less:
41.8, 37.6 and 32.2 us. The host numbers are from the same host as
[What each effect costs](#what-each-effect-costs).

On a MoonHub75 driving two 64x64 panels as 128x64 (ESP32-S3, RGB888 output,
`update_interval: 23ms`, speed and intensity 128, median of eight readings):

| Effect | fps, scale 1 | fps, scale 2 | Render ms, scale 1 | Render ms, scale 2 |
|---|---:|---:|---:|---:|
| Soap | 18.8 | 37.0 | 32.4 | 6.5 |
| Plasma Ball | 23.2 | 38.4 | 22.6 | 5.8 |
| Sun Radiation | 25.4 | 39.9 | 18.9 | 4.9 |

The output time stays about 13.5 ms at both scales: it includes the display's
own redraw, which is the same 128x64 either way. At scale 2, render plus
output is 18 to 20 ms of each frame, close to the 23 ms interval.

Both are display front end and LVGL layer options. The light front end has no
equivalent: a strip or a small matrix renders in microseconds.

### Frame pacing

Three settings and one action decide what happens when frames do not fit the
interval. Leaving all of them out is the frame gate as it was before they
existed.

`skip_late_frames: true` drops the deadlines a slow frame ran over. Without
it, a frame that takes 30 ms on a 23 ms interval is followed by the next one on
the very next loop tick, so a slow effect renders back to back and leaves the
rest of the firmware only the gaps between ticks. With it, the next frame waits
for the next deadline that has not passed yet: that effect renders every 46 ms
instead of every 30, and the loop gets 16 ms of every 46 to itself. An effect
that fits the interval is not affected at all.

`render_limit: 60ms` turns on the runaway guard. An effect whose render alone
(not the output to the panel) takes longer than that for `render_limit_frames`
frames in a row, 5 unless set, is logged once with its name and time and
replaced by the first effect the output offers:

```
[W][wled_fx]: '<effect>' took 80 ms to render, over the 60 ms limit for 5 frames in a row, switching to 'Fireworks'
```

The effect select follows the switch. If the slow effect is itself the first
one offered, there is nothing to switch to: it is logged once and keeps running.
The guard is off unless set because what is slow depends on the canvas: on a
128x64 Game Day panel the slowest of its 52 effects, Distortion Waves, averaged
53 ms to render on the Default palette and 68 ms on a team colors palette, which
is already over 60, and at 256x64 it would roughly double. Set the limit from
the `render_time` sensor on your own panel, with the palettes you use and room
to spare.

`wled_fx.set_throttle` renders one frame every `divisor` intervals until it is
set back to 1, for when something else needs the CPU for a while, a firmware
update check or a burst of network traffic:

```yaml
- wled_fx.set_throttle:
    id: fx
    divisor: 2    # half the frame rate; 1 puts it back
```

Most effects are timed by the clock and keep their speed while throttled, only
drawing fewer frames; the few that move one step a frame slow down with it.
Throttled frames are not counted as skipped.

`api::skipped_frames()` and the `skipped_frames` sensor count every frame
deadline that passed without a frame since boot: the ones `skip_late_frames`
drops, and the ones the frame gate has always dropped when the loop stalled for
more than a whole interval. `api::set_throttle()` and `api::throttle()` are the
action's C++ side.

### Measuring it

The two per-effect sensors are always compiled in:

```yaml
sensor:
  - platform: wled_fx
    wled_fx_id: fx
    type: render_time   # or output_time
    name: Effect render time
```

`render_time` is microseconds in the effect function and `output_time` is
microseconds from the canvas to the output, both averaged over the time the
current effect has been running with its first second left out. On the M-1 the
output side is a flat figure for every effect, most of it inside the HUB75
driver turning pixels into bit planes; PORTING.md section 11 has the whole
accounting, including what a second core would and would not buy.

On the host, `tools/wsl/wfx.ps1 bench` times every effect and
`tools/wsl/wfx.ps1 golden` checks that none of them draws anything different.

### What each effect costs

[docs/EFFECT-COSTS.md](docs/EFFECT-COSTS.md) lists every effect's flash on an
ESP32-S3, its host microseconds a frame at 64x64 and 128x64, and the fps a Game
Day panel holds for the effects it carries, at 64x64 and 128x64. The same
numbers are in [docs/effect-costs.json](docs/effect-costs.json) for tools.
[docs/SOAK-0.7.0.md](docs/SOAK-0.7.0.md) is the 16.6 hour panel run behind the
0.7.0 column: what ran, memory, and what it does not show.
`tools/effect_costs.py` writes both. Pull requests into `beta` leave them alone:
CI only reports what is out of date there, and a maintainer rewrites the table
before a release. On `main`, CI fails when the flash column no longer matches
the code: an effect added or gone, or an effect's bytes, or the
own, shared or metadata totals, moved by more than 32 B or 3 percent,
whichever is larger. Smaller moves are the linker shifting sections when other
code changes, and the gap between a Windows and a Linux build, so they are
listed in the log and do not fail. The engine row is listed, not checked: a
front end change moves it, and each PR measures that with its own compiles.
To rebuild the table, compile
`tools/effect_costs/matrix-s3.yaml` with the ESPHome version the JSON names,
then run `python tools/effect_costs.py flash --build
tools/effect_costs/.esphome/build/wfx-costs-s3 --out flash.json` and
`python tools/effect_costs.py write --flash flash.json`.

## Calling wled_fx from C++, and what a version bump may change

A lambda or another component reaches wled_fx through
`components/wled_fx/api.h`, namespace `esphome::wled_fx::api`. Every build that
has a `wled_fx:` block can see it, because `wled_fx.h` includes it, so a
lambda needs no `includes:`:

```yaml
wled_fx:
  id: my_fx
  display_id: matrix

button:
  - platform: template
    name: "Team colours"
    on_press:
      - lambda: |-
          namespace fx = esphome::wled_fx::api;
          fx::set_color_slot(id(my_fx), 0, 0x0030FF);
          fx::set_color_slot(id(my_fx), 1, 0xFFFFFF);
          fx::set_palette(id(my_fx), "* Colors Only");
```

It covers effects by name and index, whether this output offers one, display
names, palettes by name and ID, the per-effect controls (set, read, unpin so
the next effect's default comes back, and reset to the running effect's
default now), the colour slots and which of them the running effect draws
with, whether it draws a background with colour 2, the profiler, one-shot
playback, crossfades, and on a display front end start, stop and running. The comments in the header are its
documentation. `WLED_FX_API_LEVEL` says which calls a build has.

`CHANGELOG.md` states the version promise: a patch or minor release never
breaks a call in `api.h`, never renames an effect and never renames or reorders
a palette, so a configuration can pin a minor version and take its patches
without reading the code. Anything else in the component, including the
`Engine` and `EffectRegistry` classes some older lambdas reach, can change in
any release. Effect indices are never stable; look them up by name.

Every call takes the component as a pointer, which is what `id(my_fx)` gives
when it is passed as an argument in a lambda.

CI holds the promise two ways. `wled_fx_api_test` compiles and runs a copy of
the Game Day Scoreboard firmware's calls written against `api.h`
(`tools/sim/gameday_fixture.cpp`), and compares the registry's effect names and
the palette names and order with lists read out of WLED 16.0.1's source by
`tools/sim/expected_names.py`. And `examples/m1-hub75-api.yaml` makes the same
calls from a real ESPHome lambda, in the compile matrix.

## Host simulator

Renders every effect at 16x16, 64x64, 60x1, 64x32, 32x64 and 31x17, checks the
framebuffer guard bands after every frame, checks that no two effects derive the
same allow-list macro or the same output file name, and writes a PNG contact
sheet per effect.

```
cmake -S tools/sim -B tools/sim/build -G Ninja
cmake --build tools/sim/build
tools/sim/build/wled_fx_sim --out tools/sim/out
```

`--effect NAME`, `--group NAME`, `--palette N`, `--team RRGGBB,RRGGBB` (custom palette `Team` from those colours), `--frames N`, `--size WxH`,
`--map N`, `--speed N`, `--intensity N`, `--text STRING`, `--no-images` and
`--list` narrow it down. `--speed`, `--intensity` and the `--custom` and
`--check` options are how a state seen on hardware gets reproduced here, since
a control left over from a previous effect is what most "this effect is broken"
reports turn out to be. `--map` only applies to
effects that can run in 1D, because that is the only place the 1D to 2D mapping
means anything. `-DWLED_FX_SANITIZE=ON` adds ASan and UBSan on toolchains
that have them.

`--size` is how the geometries the defaults do not cover get run: `1x1`, `1x2`,
`2x1` and `3x1` for the division-by-a-tiny-length class of bug, and `128x64`,
`256x64` and `1000x1` for the does-this-index-still-fit class. CI runs the small
ones next to the sanitizers and the large ones in a second job without them,
because a 256x64 frame is sixteen times a 64x64 one and the sanitizers cannot
afford it.

Contact sheets are large, about 726 MB for a full run, so CI only renders and
uploads them on a manual run or a tag, and keeps them for five days. Every push
still runs every effect; it just does not draw the pictures.

The same build produces `wled_fx_audio_test`, which feeds synthetic PCM through
the audio processing core, the same code the firmware runs, and checks the
answers: a 1 kHz sine lights the right GEQ channel and reports the right
frequency, a sweep walks up the channels, a kick drum pulse train fires the beat
flag, silence and anything under the squelch stay dark, the AGC presets wind the
gain up and down, and the bin mapping still works at 16000, 32000 and 44100 Hz.
Add `--verbose` to see every band.

It also produces `wled_fx_effect_test`, which answers the questions a still
image cannot: which way Scrolling Text moves across a 64x64 panel and that its
glyphs are upright at the metadata defaults, that a control set with sticky
controls off does not follow you into the next effect, that `custom3` is five
bits everywhere, and that every effect's control labels parse to something
readable that fits in a Home Assistant state.

And `wled_fx_alloc_test`. Every simulator run counts the heap allocations each
frame makes and fails an effect that allocates after its first frame; this
proves that count is real with a self-test whose answers are known in advance,
and checks that an effect change allocates only when the new effect needs a
bigger scratch block. [docs/MEMORY.md](docs/MEMORY.md) lists everything the
component does allocate, where it lands and when.

### Rendering from another program

The same CMake project builds `wled_fx_render`, a static library with a plain C
header, [`tools/sim/render/wled_fx_render.h`](tools/sim/render/wled_fx_render.h),
so another program can render an effect into its own buffer: any size, the
controls, the colour slots, a palette or a custom gradient, a seed, a clock,
and RGB888 or the RGB565 a hub75 panel gets, optionally through the firmware's
gamma. Another CMake project links it like this:

```cmake
add_subdirectory(path/to/esphome-wled-fx/tools/sim wled_fx EXCLUDE_FROM_ALL)
target_link_libraries(my_tool PRIVATE wled_fx::render)
```

```c
wled_fx_render_spec spec;
wled_fx_render_preview_spec(&spec, "Matrix", 128, 64);  /* the gallery's timing */
spec.format = WLED_FX_RENDER_RGB565;
void *frames = malloc(wled_fx_render_buffer_bytes(&spec));
int rc = wled_fx_render(&spec, frames, wled_fx_render_buffer_bytes(&spec));
```

A render is deterministic, and with `wled_fx_render_preview_spec()` an effect's
frames are byte for byte the gallery's. CI holds it to that:
[`tools/sim/render/example`](tools/sim/render/example) is a C program built as a
separate project, and `tools/sim/check_render_lib.py` compares every frame of
every effect it renders with `wled_fx_sim --anim`, on a panel, a strip, a team
gradient, in RGB565, and at 128x128 and 256x64. One process renders one spec at
a time: the engine's random generator and custom palettes are globals.

### What changed between two releases

`tools/compare_tags.py` builds the golden-frame bench from two git refs and
lists the effects that draw differently:

```
python tools/compare_tags.py v0.6.2 HEAD --markdown
```

Both builds run on the same machine with the same compiler, so a changed hash
is a code change, not a platform one. `--size` and `--frames` render more than
the golden file's 40 frames at 64x64, and `--effect` one effect only.

## Branches and releases

- `beta` is the default branch. Open pull requests against it.
- A prerelease (`v0.8.0-beta.1` and so on) is tagged on `beta` once it is worth
  testing on real hardware.
- When a beta has held up, `beta` is merged into `main` and the release is
  tagged there. `main` only moves for a release.
- To try what is coming, point at `@beta`. To stay on releases, point at `@main`
  or a tag such as `@v0.7.0`.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) has the short version: which branch, what to
run, and which files to leave alone.

### Contributing an effect

Read `PORTING.md`. It has the exact transform table, the file conventions, how the
metadata string is parsed, the traps, and the workflow for porting a batch of
effects in parallel with other people.

`BATCHES.md` is the work breakdown: it assigns every WLED 16.0.1 effect that is not
ported yet to exactly one batch, one translation unit and one branch, so the
batches cannot collide.

## Licence

GPL-3.0-or-later. [NOTICE.md](NOTICE.md) lists the files that came from WLED,
who wrote them and when they were changed.

This is a port of [WLED](https://github.com/wled/WLED), not a rewrite. The
effect engine, palettes, colour maths and effect bodies are modified WLED code,
from v16.0.1 and, for a few newer effects, from WLED's main branch. WLED is
licensed under the EUPL v1.2 or later, and a copy of that licence is in
[LICENSES/EUPL-1.2.txt](LICENSES/EUPL-1.2.txt).

EUPL-1.2 Article 5 lets a work based on both EUPL code and code under a
compatible licence be distributed under that compatible licence, and its
Appendix lists GPL-3.0. The GPL-3.0 code this is built on is ESPHome's C++
runtime, along with the Paintbrush and Magma effects described below. Every
derived file either carries its own header naming the upstream file and authors,
or points at the sibling header that does.

Parts of the scaling, wave and colour container code, and seven of the palettes,
originate in [FastLED](https://github.com/FastLED/FastLED) 3.6.0 and stay under
the MIT licence, with the notice reproduced in
`components/wled_fx/wf_math.h`.

The bitmap fonts come from WLED's console fonts, credited upstream to
[raster-fonts](https://github.com/idispatch/raster-fonts). The gradient palettes
come from [cpt-city](http://seaviewsensing.com/pub/cpt-city).

The Python side of the component is independent work and holds no effect list,
palette data or parameter tables copied from WLED: it reads what it needs out of
the C++ sources at config time. Everything WLED-derived is on the C++ side, so
the Python can be relicensed when it goes upstream into ESPHome's MIT-licensed
Python tree. As shipped here it is GPL-3.0-or-later like the rest of the repo.

### WLED-MM derived effects and their licences

Twelve effects come from [WLED-MM](https://github.com/MoonModules/WLED-MM), the
MoonModules fork, rather than from WLED itself: Meteor Smooth, Party jerk,
Popcorn audio, Multi Comet audio, Fw Starburst audio, Fireworks audio, GEQ 3D,
Paintbrush, Snow Fall, Blurz Plus, Pong and 3D Cube. They all live in
`components/wled_fx/wf_effects_mm.cpp`.

WLED-MM as a whole is EUPL-1.2-or-later, the same licence as upstream WLED, so
the same Article 5 compatibility route to GPL-3.0-or-later applies. Two of the
twelve carry their own notice on top of that, and both are reproduced verbatim in
the source above the effect they belong to:

* **Paintbrush** carries an explicit GPLv3 grant block, `@license GNU GENERAL
  PUBLIC LICENSE Version 3, 29 June 2007`, and the standard "free software ... 
  either version 3 of the License, or (at your option) any later version"
  paragraphs. Author `@TroyHacks`, copyright "(c) 2024 Github MoonModules Commit
  Authors".
* **GEQ 3D** is labelled two different ways four lines apart upstream. Its file
  block says `@license Licensed under the EUPL-1.2 or later`; the first comment
  inside `mode_GEQLASER` says `@license GNU GENERAL PUBLIC LICENSE Version 3, 29
  June 2007`. Both statements are quoted in full in the source rather than one
  being chosen. Author `@TroyHacks`, copyright "(c) 2024 Github MoonModules
  Commit Authors". The contradiction is unresolved upstream and only the authors
  can settle it; it does not block this port, because EUPL-1.2-or-later and
  GPLv3 are each compatible with GPL-3.0-or-later.

Snow Fall is credited upstream to Brandon Butler, Multi Comet audio to
`@softhack007`, Party jerk to `@tonyxforce` and the merged Meteor core to
`@dedehai`; all four are plain EUPL-1.2-or-later.

### Magma and its licence

Magma, in `components/wled_fx/wf_effects_2d_c.cpp`, reached WLED's `user_fx`
usermod from
[FireLamp_JeeUI](https://github.com/DmytroKorniienko/FireLamp_JeeUI/tree/dev),
which is GPL-3.0. The credits WLED gives it, to SottNick, kostyamat and Bob
Loeffler, are kept above the effect.

The 51 ANIMartRIX effects WLED-MM also ships are **not** ported and must not be:
they are CC BY-NC 3.0, which is not compatible with GPL-3.0-or-later. The
ARTI-FX scripting interpreter and IMUTest, a debug view of a motion sensor's
readings, are out of scope for a different reason, that they are not effects.
