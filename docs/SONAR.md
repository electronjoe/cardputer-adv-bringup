# Sonar and the motion alarm

How the `sonar` and `alarm` demo apps work, what the hardware showed, and
what to try next. Code: `src/app/sonar.*` (portable DSP), `src/app/app.cpp`
(screens and the alarm state machine), `firmware/main/main.cpp` (`EspDuplex`),
`src/sim/fake_duplex.hpp` (the simulated room).

## How it works

1. **Shared clock.** The speaker and mic run on one I2S port at 48 kHz
   (`hal::AudioDuplex`). M5Unified drives them on two ports that can't run
   together, so the firmware sets up the ES8311 for both directions itself
   (M5Unified's register values, merged).
2. **Chirps.** Every 50 ms (2,400 samples) the speaker plays a 10 ms linear
   chirp, 11-16 kHz by default (16-19.5 kHz with `b`), Tukey-windowed.
3. **Audio task.** A task on core 1 streams the playback loop and the mic in
   5 ms chunks and hands finished frames to the app. The app never blocks the
   audio. (Doing both in the app loop drifted them apart whenever the loop ran
   late, e.g. while printing over USB.)
4. **Matched filter.** Each received frame is high-passed (3 kHz below the
   band) and correlated with a Hann-tapered copy of the chirp. Because the
   signal repeats every frame, a frame is treated as one period of a loop:
   the strongest arrival is the direct speaker-to-mic path, and every echo is
   measured from it. DMA latency drops out. The lock follows small slips,
   with hysteresis so it doesn't hop between carrier peaks.
5. **CIR.** The result is the echo profile ("channel impulse response")
   for 0-2.5 m, one bin per 3.6 mm, kept signed: at these frequencies a few
   millimetres of movement turns an echo's phase.
6. **Averaging.** The last 4 CIRs are averaged (about 6 dB less noise,
   0.2 s of delay).
7. **Motion score** (`MotionDetector`). Calibration has three 0.5 s phases:
   baseline (mean CIR), per-bin still-room noise, then the typical still-room
   score. After that the range beyond 25 cm is scored in ~6 cm windows
   (residual energy over still-room energy), worst window wins, divided by
   the typical still score, so a still room reads about 1.
8. **Where.** The movement's distance is the **nearest** window that is above
   the bar and within 20 dB of the strongest change. Moving things also
   change echoes further out (they shadow walls, and bounce paths via them
   arrive later), and the filter leaks faint copies of a strong change to
   nearby distances; neither can arrive before the mover's own echo.

## The apps

- **`sonar`**: grey = echo profile (dB below the direct path), orange = bins
  whose change beats 3x their own still-room RMS, white arrow and `near` =
  the nearest change. Keys: `-`/`=` volume, `[`/`]` mic gain (3 dB steps),
  `b` band, `d` dump one raw frame over USB, del back.
- **`alarm`**: calibrates (keep still ~1.5 s), arms, and sounds a 3 s
  880/1320 Hz siren when the score stays above the threshold for 3 pings
  (150 ms), showing "movement at X m". Then 0.5 s of silence and it
  calibrates again. Keys `1`-`9` set sensitivity (9 = most sensitive,
  threshold 2.5; 1 = 40; default 8 = 3.5). While armed, the baseline adapts
  slowly (alpha 0.1 per ping) only while the score is under the threshold, so
  very slow movement can sneak past.

## Hardware findings (2026-12-05)

- The lock holds at one lag for minutes; frames arrive at 20/s.
- Both I2S slots carry the mic.
- The speaker is ~12 dB stronger at 11-16 kHz than at 16-19.5 kHz.
- At 0 dB mic gain the direct path returns ~0.7% of the played amplitude.
  Defaults are therefore 80% volume and +24 dB gain (input ~20-30%, no
  clipping).
- Room echoes sit 25-45 dB below the direct path.
- A still room scores ~0.1-1.2. Before averaging and the windowed score, a
  waving hand reached only 2-8x; the current build (averaging, windows,
  Hann taper, higher volume) has not been tried on hardware yet.
- Waving a hand lights several orange segments: at the hand, and further
  out (shadowing and bounce paths). Hence "nearest change" for distance.

## Debugging on the device

- While `sonar` or `alarm` runs, the firmware logs one line a second over
  USB: lock, input peak, direct-path level, score, the peak score in that
  second and its nearest distance, loop time, settings and alarm state.
- Opening the USB serial port resets the board (macOS toggles the lines), so
  open the port first, then start the app. A small pyserial reader that sets
  `dtr = rts = False` before `open()` works; `make monitor` also works but
  resets on start.
- `d` on the sonar screen prints one raw 2,400-sample frame between
  `SONAR_DUMP_BEGIN` and `SONAR_DUMP_END` for offline analysis.

## Ideas not done yet

- **Breathing rate**: track the phase of the strongest changing bin over
  time (0.1-0.5 Hz). Chest movement is several millimetres, a strong signal.
- **Heart rate**: the same at 0.8-2 Hz, but chest movement is ~0.1-0.5 mm
  under breathing ~20x bigger. Possible close up and very still; uncertain.
- Use the BMI270 to ignore bumps to the table (or make them part of the game).
