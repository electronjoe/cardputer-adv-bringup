# CLAUDE.md

Guidance for AI agents (and people) working in this repo. Read it fully before changing code.

## What this is

A bring-up template for the **M5Stack Cardputer ADV** (ESP32-S3, 240x135 ST7789V2, TCA8418 keyboard).

The same portable app runs in two places:
- on the device: an ESP-IDF build in `firmware/`
- in a headless host simulator, which writes the screen out as PNG files

Most work should be done and checked in the simulator, which takes seconds. Hardware is only for checking the parts the simulator can't model.

**Hardware status:** the firmware has run on a real Cardputer ADV (first on 2026-12-05). The display, the image hash, most of the keyboard, the IR LED (it works a Samsung TV), the microphone and full-duplex audio (the sonar locks and holds) are confirmed. Other parts are still unchecked: see the open questions at the bottom of `resources/HARDWARE.md`. Don't describe any hardware behaviour as working unless it has been checked on a device and recorded there with status **hw**.

## Commands

| Command | What | When |
|---|---|---|
| `make check-fast` | boundary lint, clang-format check, host build with sanitizers, unit + e2e tests | **before saying any change is done** |
| `make e2e` | only the e2e scenario tests | while iterating on the UI |
| `make check` | `check-fast` + firmware build | before committing anything that touches `src/` or `firmware/` |
| `make snapshot` | render every scenario to `out/*.png` and `out/*@4x.png` | to see the screen |
| `make goldens` | accept the current renders as the golden images | only after looking at them (see below) |
| `make format` | apply clang-format | after editing C++ |
| `make fw` / `make flash` / `make monitor` | firmware build, flash, serial monitor | when hardware is plugged in |
| `make fw-clean` / `make flash-clean` | the same from an empty build dir (~1 min): nothing stale | when a device result looks wrong, before trusting a hardware observation |
| `make sonar-record NAME=x` / `make sonar-analyze NAME=x` | record raw sonar frames from the device over USB (guided), then plot them | to see what a real room does (docs/SONAR.md) |
| `make idf-setup` | install the pinned ESP-IDF (`.idf-version`) | once per machine, and after `nix flake update` |
| `scripts/fetch-resources.sh` | download datasheets into `resources/vendor/` | once per checkout |

**The host build is Bazel.** The `make` host targets wrap it. Inside the dev shell you can call it directly: `bazel test //...` (= `make check-fast`), `bazel test //test/e2e:<scenario>`, `bazel run //test/e2e:snapshot`, `bazel run //test/e2e:update_goldens` (= `make goldens`, same rules apply). The firmware stays on ESP-IDF; `bazel run //firmware:build` / `:build_clean` / `:flash` / `:flash_clean` / `:monitor` just run the matching `make` targets (args after `--` go to make, e.g. `-- PORT=...`). An optional plan for a Bazel-managed firmware build is in `bazel/FIRMWARE.md`. Toolchain notes are in `bazel/TOOLCHAIN.md`; how the build is laid out and why is in `bazel/README.md`.

`make` runs host tools inside the Nix dev shell (`flake.nix`) automatically. It does the same for firmware targets, because ESP-IDF 6 expects cmake and ninja on PATH.

## Layout

```
src/hal/hal.hpp       HAL interfaces: Clock, Keyboard, Power, IrTransmitter, Microphone, AudioDuplex, WifiPing (the only door to hardware)
src/app/              portable app + keymap (compiled into both host and firmware builds)
src/drivers/          pure hardware logic with no I/O (e.g. TCA8418 event decoding), host-tested
src/sim/              host HAL fakes (incl. fake_duplex.hpp: a simulated sonar room), PNG writer/reader, scenario runner, cardputer-sim CLI
firmware/             ESP-IDF project: real HAL implementations + app_main
bazel/                Bazel helpers (host tools, copts), toolchain notes
test/unit/            test_*.cpp (tiny built-in harness, test/unit/check.hpp)
test/e2e/             *.scenario scripts + goldens/*.png
resources/            HARDWARE.md (facts with sources), INDEX.md, manifest.tsv
docs/                 SONAR.md: how the sonar/alarm work, hardware findings, on-device debugging
third_party/          M5GFX, M5Unified as pinned git submodules (do not edit)
```

## Rules

1. **Portable code stays portable.** `src/app` and `src/drivers` may include only `hal/hal.hpp`, `<M5GFX.h>` and the standard library.
   - No `esp_*`, FreeRTOS, `driver/`, Arduino, M5Unified or SDL.
   - No direct `millis()`, `rand()`, `time()` or delays. Time comes from `hal::Clock`.
   - `make boundaries` enforces this.
2. **Hardware facts come from `resources/HARDWARE.md`.** Before hard-coding a pin, address or register, find it there.
   - If it isn't there, find it in `resources/vendor/*.txt` or `third_party/`, add a row with its source, then use it.
   - Never guess a pin.
3. **Look at the screen.** You can read PNG files.
   - After a UI change, run `make snapshot` and view `out/<name>@4x.png`.
   - When an e2e test fails, view the `.diff.png` it names (magenta = changed pixels).
   - Run `make goldens` only once the new render is what you intended, and say so in the commit message.
4. **New behaviour gets a test.** Logic goes in a unit test. Anything visible gets a scenario in `test/e2e/` with a golden image.
5. **Don't edit `third_party/`.** Bump a submodule deliberately: check out a tag, then run `make check`.
6. **Firmware changes must still build.** Run `make fw` if ESP-IDF is installed. Never flash without the user's say-so.

## Scenario script format (`test/e2e/*.scenario`)

```
battery 87          # set fake battery %
build 65bd27c-dirty 1a2b3c4d   # firmware version + image hash (top-right)
tone 1000 8000      # add a sine tone to the fake mic (Hz, amplitude 0-32767)
silence             # remove all tones
person 1500         # sonar room: move the "person" to 1500 mm (0 removes them)
wifi_ssid MyWiFi    # set fake WiFi SSID (or wifi_unconfigured for empty SSID)
wifi_connect 10.0.0.2 -58   # transition fake WiFi to connected with IP and RSSI dBm
wifi_fail no AP     # transition fake WiFi to failed with reason text
ping 24 116         # push a fake ICMP reply (RTT ms, optional TTL)
ping_timeout        # push a fake ICMP timeout
wait 1000           # advance virtual time (16 ms frames)
type Hello ADV!     # type text (shift handled automatically)
key backspace       # one key: a character, or space/enter/backspace/tab
snapshot name       # render -> name.png, compared to test/e2e/goldens/name.png
```

## Gotchas

- **ASan on macOS:** ASan from Nix's LLVM deadlocks at startup on macOS 26. macOS host builds therefore use UBSan only, and Linux CI runs ASan + UBSan.
- **M5GFX on desktop:** it needs a platform backend to compile. Linux uses its framebuffer backend; macOS uses SDL2. Nix's SDL2 is sdl2-compat, which aborts at startup on Linux when SDL3 can't load. Tests only draw into an `M5Canvas` and never open a window or device. M5GFX is built without sanitizers because it does intentional misaligned stores.
- **The M5GFX display class isn't in the host build.** `third_party/M5GFX/src/M5GFX.cpp` (the `M5GFX` class, i.e. `M5.Display`) is left out of the host build. App code draws only into the `lgfx::LGFX_Sprite&` it is given, and only `firmware/` touches the real display.
- **Golden images are byte-exact.** Our PNG writer is deterministic, so any pixel change fails the test. Renders are identical on macOS (clang) and Linux (gcc). If a golden fails only in CI, download the `screens` artifact and compare.
- **ESP-IDF's Python follows the dev shell.** `make idf-setup` builds ESP-IDF's Python environment from the dev shell's Python. If `make fw` says the Python environment is missing (for example after `nix flake update`), re-run `make idf-setup`.
- **Bazel e2e output paths.** On a failed e2e test the FAIL message prints a sandbox path that is gone once the test ends. The renders and `.diff.png` files are in `bazel-testlogs/test/e2e/<scenario>/test.outputs/`.
- **Bazel only sees declared files.** Each directory of code has a `BUILD.bazel`. A target can only include headers from the targets it depends on. `//scripts:check_boundaries` and `//scripts:check_format` cover the `.cpp`/`.hpp` files in the `cc_files` filegroups listed in `scripts/BUILD.bazel`. A new source directory needs a BUILD file and an entry there.
- **Extra warnings.** Bazel's toolchain adds `-Wthread-safety`, `-Wself-assign` and `-Wunused-but-set-parameter` on top of our `-Wall -Wextra -Werror`. Fix them; don't silence them.
- **No compile_commands.json.** The CMake build exported one for clangd; Bazel doesn't by default (hedron_compile_commands could add it).
- **Shell scripts under `bazel test` see symlinks.** Runfiles are symlinks, which `grep -r` silently skips. Use `find -L` to list the files (see `scripts/check-boundaries.sh`).
- **Two places pin ESP-IDF.** `.idf-version` and the CI container tag in `.github/workflows/ci.yml` must match.
- **What is the device running?** The screen shows the git version and `img <8 hex digits>`, the start of the ELF's SHA-256. `make fw` and `make flash` print the same `image hash:`. The hash identifies the exact image; same tree, same hash, clean or incremental. `make` passes `git describe --dirty` as the version on every build (ESP-IDF on its own only reads it at configure time, so it would lag), which costs a CMake reconfigure only when the version changes.
- **sdkconfig.defaults edits.** ESP-IDF applies `firmware/sdkconfig.defaults` only when it creates `build/firmware/sdkconfig`, so an edit is otherwise silently ignored. `make fw` / `make flash` delete the generated sdkconfig when the defaults are newer. `idf.py menuconfig` edits to `build/firmware/sdkconfig` are lost then; put lasting settings in `sdkconfig.defaults`.
- **Recovering a device:** if a bad firmware breaks USB, enter download mode. Power switch OFF, hold G0, plug in USB-C, then release.
