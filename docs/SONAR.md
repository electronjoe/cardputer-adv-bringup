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
   nearby distances (its range sidelobes: about -34 dB within 36 cm, -51 dB
   further, for a perfect speaker).
   **This rule is only right in a room that stops ringing within one ping
   period.** A real room rings for a few hundred ms, so each 50 ms frame also
   holds the tail of earlier pings, and a moving hand changes that tail too.
   The change then lands at every distance, nearer than the hand included.
   The simulator reproduces it (`set_reverb`, test
   `reverb_from_earlier_pings_puts_change_nearer_than_the_hand`): with
   RT60 0.35 s, a hand waving at 0.6 m drags the marker in to ~0.26 m; with
   no reverb it stays at 0.51-0.54 m. See "Next steps".
9. **Ping rate.** At 11-16 kHz a 1.3 cm change in the round trip is a whole
   turn of phase. A hand moving at 0.5 m/s changes it by 5 cm per ping, so
   successive pings see its echo at unrelated phases: this detects change,
   it can't follow a hand's phase. The 4-ping average also spans ~10 cm of
   such a movement.

## The apps

- **`sonar`**: three views, cycled with `v`:
  - **echoes**: grey = echo profile (dB below the direct path), orange = bins
    whose change beats 3x their own still-room RMS, white arrow and `near` =
    the nearest change.
  - **vs room**: a waterfall, one row per ping (newest at the top, 3.6 s
    shown), distance across. Colour = how far each distance differs from
    the learned still room, from 10 dB over its still-room noise (dark red)
    in 3 dB steps to 37 dB+ (white). Something that moved and stopped stays
    lit; a hand moving towards the device draws a slanted line.
  - **vs ping**: the same, against the previous ping: only what is moving
    right now.

  The waterfalls use every ping's own echo profile (no 4-ping average). The
  baseline (the learned room) stops adapting while the motion score is
  above 3, so a waving hand is no longer soaked into it; if something moves
  and stays (you sit down), press `c` to relearn. Keys: `-`/`=` volume,
  `[`/`]` mic gain (3 dB steps), `b` band, `v` view, `c` relearn the room,
  `r` record (stream frames over USB, shows red `REC`), `d` dump one raw
  frame over USB, del back.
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

## Recording and analysing a room

The simulator can only show what it models, so measure the real room:

1. `make flash`, then on the device open `sonar`.
2. `make sonar-record NAME=desk` (opens the port without resetting the
   board), then press `r` on the device. The script guides you for ~40 s:
   sit still, hold a hand at ~40 cm, wiggle it, lower it, push a hand in
   from arm's length. It tags each frame with the step, then stops; press
   `r` again to stop streaming. `ARGS=--free` records until Ctrl-C instead
   (Enter adds a mark). Frames go to `out/sonar/NAME.npz`.
3. `make sonar-analyze NAME=desk` writes `out/sonar/desk/`: the whole
   50 ms period's echo profile with a fitted room decay (RT60), waterfalls
   (against the still room, and ping to ping) out to 3 m, a per-step plot of
   change against distance, and `summary.txt`.

What to look for: in `hand40_wave`, does change start at ~0.4 m, or nearer?
How much of it is there beyond 2.5 m (only earlier pings' tails can put it
there)? Compare the tail level with the hand's change.

Each frame is one line, `SR <seq> <lag> <band> <volume> <gain step>
<base64 int16 x 2400>` (~130 kB/s). `seq` counts the frames the device
recorded, so gaps show frames the app missed; while recording, the main
loop idles 2 ms instead of 16 ms to keep up. The Python tools run in their
own Nix shell (`nix develop .#sonar`: numpy, matplotlib, pyserial).

## The simulated room

`src/sim/fake_duplex.hpp`. By default four point echoes (direct path, desk
0.40 m, wall 2.6 m, a person at 1.5 m) and white noise: enough to test the
lock, the range scale, the phase sensitivity and the screens, and it's what
the e2e goldens use. Unit tests can add:

- `set_reverb(rt60, critical_m)`: a 400-reflection tail from 3 ms to RT60,
  decaying 60 dB. Every path feeds it, weighted by its distance (a far
  source excites as much reverb as a near one but is heard more faintly),
  so at `critical_m` a source's reverb carries as much energy as its own
  echo. Defaults 0.5 m.
- `add_scatterer` / `move_scatterer`: extra moving points (torso, hand).

Still missing: the speaker's and mic's frequency response (which on
hardware raises the range sidelobes above the ideal figures in step 8),
case vibration, real background noise, and replaying recorded frames as
test input.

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

## Next steps (in order)

1. Record a room (above) and check the reverb explanation against it.
2. If earlier pings' tails dominate: ping less often (a 4-frame loop, one
   chirp per 200 ms: the tail is 34 dB lower by then at RT60 0.35 s), and/or
   use a different chirp each ping (up/down, or coded) so the matched filter
   rejects the previous pings' tails. Either needs `Sonar::process` to
   correlate across two consecutive frames instead of wrapping one, since
   echoes that run past a frame's end then land in the next frame, not
   back at its start.
3. Sharper range: matched-filter against the measured direct path (which
   includes the speaker's and mic's response) instead of the ideal chirp.
4. Faster pings, to follow a hand's phase from ping to ping: the round trip
   may change by at most half a wavelength (~1.3 cm) between pings, so a
   hand at 0.5 m/s needs a ping every ~13 ms (with coded chirps, step 2).

## Ideas not done yet

- **Breathing rate**: track the phase of the strongest changing bin over
  time (0.1-0.5 Hz). Chest movement is several millimetres, a strong signal.
- **Heart rate**: the same at 0.8-2 Hz, but chest movement is ~0.1-0.5 mm
  under breathing ~20x bigger. Possible close up and very still; uncertain.
- Use the BMI270 to ignore bumps to the table (or make them part of the game).
