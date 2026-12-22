# The 0.7.0 panel soak

Before 0.7.0 was tagged, its code ran for 16.6 hours on a real panel, on
2026-12-20 and 2026-12-21. It did not crash, and nothing in it looked like
a leak. The panel restarted once, when the building lost power. The run was
planned for 24 hours and stopped early, so the last 7.4 hours were never run.

## What ran

- **Panel**: a MoonHub75 (ESP32-S3) driving two 64x64 HUB75 panels as one
  128x64 canvas, brightness 255, canvas and frame buffer in PSRAM.
- **Firmware**: a development build of Game Day Scoreboard on ESPHome
  2026.11.3, with wled-fx at commit 18d4e7a. 0.7.0 is that code; only
  CHANGELOG.md changed after it. The one addition was a log line with the frame
  rate and times every 10 seconds.
- **Effects**: the 52 that Game Day carries, all 2D capable, none of them audio.
- **Settings**: the panel's own, not the defaults. That is Game Day's team
  colors palette (`* Colors Only`), with speed 50 and intensity 200 when they
  were read partway through the run.

## What it did

| Test | Result |
|---|---|
| Every effect for a minute | 52 of 52 selected and read back |
| Stop the effect by leaving its page, then start it again | 20 of 20 |
| A new effect every five minutes, in turn | 184 of 184 selected and read back |
| Leave the page and come back, once an hour | 15 of 15 |
| Restarts | 1, from the power cut. The reset reason was "power" and no crash was stored |

After the power cut the same build came back and ran for another 4.1 hours.

## Memory

| Free memory | After the first hour | Just before the power cut, 12.5 hours in | At the end, 4.1 hours after the restart |
|---|---:|---:|---:|
| Internal heap | 130.9 KiB | 124.9 KiB | 130.3 KiB |
| Largest internal block | 76 KiB | 76 KiB | 80 KiB |
| PSRAM | 4,135 KiB | 4,135 KiB | 4,138 KiB |

The least internal heap the firmware ever reported free was 105.5 KiB.

Internal heap was flat overnight, 130.9 KiB at 1 AM and 130.7 at 9:45 AM. Around
10 AM the scoreboard started following a live game and it stepped down to about
126 KiB, where it stayed until the power went out. It was back at 130.3 KiB at
the end of the run. A leak would keep falling, and this did not, but the restart
came while it was still at the lower level, so the run never showed that memory
coming back by itself. These are whole-firmware figures: Game Day's own network
fetches are in them.

## Speed

Two effects moved by more than 2 ms a frame from the 0.6.2 measurement of
2026-12-08:

| Effect | 0.6.2 | 0.7.0 | Why |
|---|---:|---:|---|
| Plasma Ball | 22.5 ms, 23.0 fps | 8.1 ms, 33.3 fps | WLED's rework of the effect (WLED #5907) draws less per frame |
| Distortion Waves | 53.3 ms, 13.4 fps | 68.0 ms, 11.1 fps | Most likely the palette, see below |

The two runs used different settings. The 0.6.2 run had speed and intensity at
128 and the Default palette, so a difference between them is not always a
difference in the code. Distortion Waves has the same code in both versions. On
the Default palette it writes its colors straight to the canvas; on any other it
converts every pixel to a hue and looks that up in the palette. That fits the
extra time, but nobody has timed 0.7.0 on the Default palette to confirm it.

Every effect's frame rate from this run is in
[EFFECT-COSTS.md](EFFECT-COSTS.md), and its render and output times are in
[effect-costs.json](effect-costs.json).

## What it does not show

- Anything past 12.5 hours without a restart.
- The other 171 effects, including Meteor and PS Hourglass, which changed in
  0.7.0, and every audio effect.
- Any other size, an LED strip, or a chip other than the ESP32-S3.
- OTA encryption as the examples now set it, and `restore_value` on the generic
  number and select. Neither has run on an ESP32 yet, only in host builds.
