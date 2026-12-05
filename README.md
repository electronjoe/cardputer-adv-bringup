# Cardputer ADV bring-up

A template for new [M5Stack Cardputer ADV](https://docs.m5stack.com/en/core/Cardputer-Adv) projects. It's built for fast, offline iteration, by people and by AI agents.

- **Portable app, two targets.** The same C++ app runs on the device (ESP-IDF) and in a headless host simulator.
- **Screens as PNG files.** Scenario scripts drive the simulator with virtual time and scripted keys. Each snapshot is compared byte-for-byte with a golden image, and a magenta diff image is written on failure.
- **Fast.** Host build and every test finish in a few seconds, with no emulator and no hardware.
- **Agent-ready docs.** `resources/HARDWARE.md` lists every pin and address with its source. Datasheets can be fetched and grepped, and `CLAUDE.md` gives agents their rules.
- **Few dependencies.**
  - Required: M5GFX and M5Unified (pinned submodules), plus ESP-IDF at a pinned version.
  - Host build only: Bazel (fetched by bazelisk), plus SDL2 on macOS because M5GFX needs a desktop backend. Linux needs nothing extra.
  - No test framework, PNG library or Arduino.

![hello screen](test/e2e/goldens/hello_boot.png)

## Status

- **Simulator and tests:** pass on macOS and Linux. The golden images are byte-identical on both.
- **Firmware:** builds cleanly in CI and locally.
- **Hardware:** first run on a real Cardputer ADV on 2026-12-05: the firmware flashes and boots, the on-screen image hash matches the build, the display offset is correct, letters, numbers, symbols, Shift, Backspace and Enter type correctly, the IR remote works a Samsung TV, the microphone spectrum responds to sound, and the full-duplex sonar locks and holds. What still needs confirming on a device is the checklist at the bottom of [resources/HARDWARE.md](resources/HARDWARE.md).

## Demo apps

The firmware boots into a hello screen with a line you can type on. Type one of these and press Enter (del goes back):

| Command | What it does |
|---|---|
| `ir` | Samsung TV remote over the IR LED: `1`/`0` power on/off, `p` toggle, `=`/`-` volume, `m` mute, `s` source. Worked a real TV. |
| `mic` | Live microphone energy spectrum: 256-point FFT, 28 bands from 62.5 Hz to 8 kHz. |
| `sonar` | Acoustic sonar scope: chirps out, echoes in, echo profile from 0 to 2.5 m, with movement in orange. |
| `alarm` | Sonar motion alarm: arms, sounds a 3 s siren on movement and shows how far away it was. `1`-`9` set sensitivity. |
| `ping` | Joins WiFi and runs live ICMP pings to `8.8.8.8` with a rolling RTT chart, RSSI, min/avg/max, jitter, and loss %. `r` resets stats (or retries on failure). |

**WiFi credentials (`ping`):** copy `firmware/wifi_config.hpp.example` to `firmware/wifi_config.local.hpp` (gitignored) and set `kSsid` (and `kPassword`, or leave empty for open networks) before running `make fw` / `make flash`. Building without it prints a CMake warning and leaves WiFi unconfigured.

How the sonar works, what the hardware showed, and how to debug it on the device: [docs/SONAR.md](docs/SONAR.md).

## Prerequisites

- **[Nix](https://nixos.org) with flakes enabled.** It provides bazelisk, a C++ compiler, clang-format, pkg-config, Python and pdftotext (plus SDL2 on macOS), and cmake and ninja for ESP-IDF. `make` enters the dev shell by itself.
  - Optional: with [direnv](https://direnv.net) and nix-direnv, run `direnv allow` once. The shell then loads when you `cd` in, after a slow first load that builds a cache.
  - Without Nix: install bazelisk (as `bazel`), pkg-config, clang-format, Python ≥ 3.10, and cmake and ninja for firmware, yourself (plus SDL2 on macOS). `make` uses whatever is on your PATH. On macOS, `.bazelrc` passes through the Nix SDK variables, so expect to adjust it.
- **Disk:** about 2 GB for ESP-IDF, in `~/esp` and `~/.espressif`. Only needed for firmware builds.

## Quick start

```sh
git clone --recursive https://github.com/electronjoe/cardputer-adv-bringup
cd cardputer-adv-bringup

make check-fast     # host build + unit and e2e tests (bazel test //...)
make snapshot       # writes out/*.png and out/*@4x.png

make idf-setup      # once: installs the ESP-IDF version in .idf-version
make fw             # build firmware
make flash monitor  # with the Cardputer plugged in
```

Run `make help` to list every target. If you cloned without `--recursive`, run `git submodule update --init` first.

## Build system

The host build (simulator, tests and lint checks) uses **Bazel**. The firmware is ESP-IDF's own CMake build, driven by `idf.py`. The `make` targets wrap both, so day to day you don't need to call Bazel yourself. Inside the dev shell you can:

```sh
bazel test //...                         # = make check-fast
bazel test //test/e2e:typing             # one scenario
bazel run //test/e2e:snapshot            # = make snapshot
bazel run //test/e2e:update_goldens      # = make goldens
bazel run //firmware:build               # = make fw (a wrapper around idf.py)
bazel run //firmware:flash               # = make flash; add `-- monitor` or `-- PORT=...`
bazel run //firmware:flash_clean         # = make flash-clean: empty build dir, nothing stale
bazel run //firmware:monitor             # = make monitor
```

- **Toolchain:** Bazel's auto-configured C++ toolchain, fed by the dev shell's compiler: Nix clang on macOS, Nix gcc on Linux. It isn't hermetic. [bazel/TOOLCHAIN.md](bazel/TOOLCHAIN.md) covers the details, the hermetic options and a recommendation.
- **E2E failures:** renders and `.diff.png` files land in `bazel-testlogs/test/e2e/<scenario>/test.outputs/`.
- **Firmware:** the `//firmware:*` targets only wrap `make`; Bazel doesn't cache or track the ESP-IDF build. [bazel/FIRMWARE.md](bazel/FIRMWARE.md) sketches an optional move to a Bazel-managed ESP-IDF and firmware image.
- **History:** Bazel replaced a CMake host build after the two ran side by side in CI. [bazel/README.md](bazel/README.md) records what changed and what the port turned up, including stricter dependency checks and extra warnings.

## Starting a new project from this template

1. On GitHub, click **Use this template**, then clone the new repo with `--recursive`.
2. Rename the project in `firmware/CMakeLists.txt` (`project(...)`). Update this README and the copyright line in `LICENSE`.
3. Replace the hello app in `src/app/`, plus its scenarios and goldens in `test/e2e/`. Keep `make check-fast` green as you go.

## Updating pinned versions

| What | Where it's pinned | How to bump |
|---|---|---|
| ESP-IDF | `.idf-version` **and** the `espressif/idf:` image tag in `.github/workflows/ci.yml` | change both, then run `make idf-setup && make check` |
| M5GFX / M5Unified | git submodules in `third_party/` | `git -C third_party/M5GFX checkout <tag>` (same for M5Unified), then `make check` |
| Bazel | `.bazelversion`; rules in `MODULE.bazel` (resolved versions in `MODULE.bazel.lock`) | edit, then `make check` |
| Host tools | `flake.lock` | `nix flake update`, then `make idf-setup` (ESP-IDF's Python environment follows the dev shell's Python), then `make check` (and check that the macOS deployment target in `.bazelrc` still matches the dev shell's) |
| Datasheets | checksums in `resources/manifest.tsv` | `scripts/fetch-resources.sh` warns on upstream changes; review them, then run it with `--pin` |

## CI

Every push runs two jobs in `.github/workflows/ci.yml`:
- **Host build and tests on Linux** (`make check-fast`, i.e. `bazel test //...`), under ASan and UBSan. It uploads the rendered screens as the `screens` artifact.
- **Firmware build** in Espressif's Docker image. It uploads the `.bin` files and `flasher_args.json` as the `firmware` artifact.

## Layout

See [CLAUDE.md](CLAUDE.md) for the layout, the rules and the scenario format, and [resources/INDEX.md](resources/INDEX.md) for reference material.

## Hardware notes

- **Board:** Stamp-S3A (ESP32-S3FN8) with 8 MB flash and no PSRAM.
- **Flash layout:**
  - factory app: 3 MB
  - core dump: 64 KB
  - LittleFS: about 4.9 MB
- **Flashing:** USB-C uses the S3's built-in USB Serial/JTAG, so no driver is needed.
- **What's running:** the screen shows the git version and `img <hash>`. `make fw` / `make flash` print the matching `image hash:`. `make flash-clean` rebuilds from scratch before flashing.
- **USB log:** the sonar and alarm log a status line every second. Opening the serial port resets the board, so open it before starting the app (see [docs/SONAR.md](docs/SONAR.md)).
- **Download mode:** power switch OFF, hold **G0**, plug in USB-C, then release. On macOS, click **Allow** when asked to let the accessory connect. If the screen stays blank after flashing, the chip is still in download mode: unplug USB with the power switch OFF and plug it back in without holding G0.

## License

MIT. M5GFX is MIT and M5Unified is MIT. M5GFX bundles LovyanGFX, which is FreeBSD-licensed.
