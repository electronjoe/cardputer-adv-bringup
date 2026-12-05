# Cardputer ADV bring-up

A template for new [M5Stack Cardputer ADV](https://docs.m5stack.com/en/core/Cardputer-Adv) projects. It's built for fast, offline iteration, by people and by AI agents.

- **Portable app, two targets.** The same C++ app runs on the device (ESP-IDF) and in a headless host simulator.
- **Screens as PNG files.** Scenario scripts drive the simulator with virtual time and scripted keys. Each snapshot is compared byte-for-byte with a golden image, and a magenta diff image is written on failure.
- **Fast.** Host build and every test finish in a few seconds, with no emulator and no hardware.
- **Agent-ready docs.** `resources/HARDWARE.md` lists every pin and address with its source. Datasheets can be fetched and grepped, and `CLAUDE.md` gives agents their rules.
- **Few dependencies.**
  - Required: M5GFX and M5Unified (pinned submodules), plus ESP-IDF at a pinned version.
  - Host build only: SDL2 on macOS, because M5GFX needs a desktop backend. Linux needs nothing extra.
  - No test framework, PNG library or Arduino.

![hello screen](test/e2e/goldens/hello_boot.png)

## Status

- **Simulator and tests:** pass on macOS and Linux. The golden images are byte-identical on both.
- **Firmware:** builds cleanly in CI and locally.
- **Hardware:** the firmware has **not yet run on a real Cardputer ADV**. The pins and keyboard decoding come from M5Stack's docs and library source. What still needs confirming on a device is the checklist at the bottom of [resources/HARDWARE.md](resources/HARDWARE.md).

## Prerequisites

- **[Nix](https://nixos.org) with flakes enabled.** It provides cmake, ninja, clang-format, Python, pdftotext and bazelisk (plus SDL2 on macOS). `make` enters the dev shell by itself.
  - Optional: with [direnv](https://direnv.net) and nix-direnv, run `direnv allow` once. The shell then loads when you `cd` in, after a slow first load that builds a cache.
  - Without Nix: install cmake, ninja, pkg-config, clang-format and Python ≥ 3.10 yourself (plus SDL2 on macOS). `make` uses whatever is on your PATH.
- **Disk:** about 2 GB for ESP-IDF, in `~/esp` and `~/.espressif`. Only needed for firmware builds.

## Quick start

```sh
git clone --recursive https://github.com/electronjoe/cardputer-adv-bringup
cd cardputer-adv-bringup

make check-fast     # host build + unit and e2e tests
make snapshot       # writes out/*.png and out/*@4x.png

make idf-setup      # once: installs the ESP-IDF version in .idf-version
make fw             # build firmware
make flash monitor  # with the Cardputer plugged in
```

Run `make help` to list every target. If you cloned without `--recursive`, run `git submodule update --init` first.

## Bazel build (being evaluated)

The host build and every check also run under Bazel, side by side with CMake:

```sh
nix develop                              # or direnv; Bazel needs the dev shell
bazel test //...                         # = make check-fast
bazel run //test/e2e:snapshot            # = make snapshot
bazel run //test/e2e:update_goldens      # = make goldens
bazel run //firmware                     # = make fw (still ESP-IDF; just a wrapper)
```

- **Toolchain:** Bazel's auto-configured C++ toolchain, fed by the dev shell's compiler (Nix clang on macOS, Nix gcc on Linux), so both builds use the same compiler. It isn't hermetic. [bazel/TOOLCHAIN.md](bazel/TOOLCHAIN.md) covers the details and the hermetic options.
- **Findings so far:** [bazel/README.md](bazel/README.md) lists what matches CMake, what differs, and what the port turned up.

## Starting a new project from this template

1. On GitHub, click **Use this template**, then clone the new repo with `--recursive`.
2. Rename the project in `firmware/CMakeLists.txt` (`project(...)`). Update this README and the copyright line in `LICENSE`.
3. Replace the hello app in `src/app/`, plus its scenarios and goldens in `test/e2e/`. Keep `make check-fast` green as you go.

## Updating pinned versions

| What | Where it's pinned | How to bump |
|---|---|---|
| ESP-IDF | `.idf-version` **and** the `espressif/idf:` image tag in `.github/workflows/ci.yml` | change both, then run `make idf-setup && make check` |
| M5GFX / M5Unified | git submodules in `third_party/` | `git -C third_party/M5GFX checkout <tag>` (same for M5Unified), then `make check` |
| Bazel | `.bazelversion`; rules in `MODULE.bazel` (resolved versions in `MODULE.bazel.lock`) | edit, then `bazel test //...` and `make check` |
| Host tools | `flake.lock` | `nix flake update`, then `make idf-setup` (ESP-IDF's Python environment follows the dev shell's Python), then `make check` and `bazel test //...` (check the macOS deployment target in `.bazelrc` still matches the dev shell's) |
| Datasheets | checksums in `resources/manifest.tsv` | `scripts/fetch-resources.sh` warns on upstream changes; review them, then run it with `--pin` |

## CI

Every push runs three jobs in `.github/workflows/ci.yml`:
- **Host build and tests on Linux,** under ASan and UBSan. It uploads the rendered screens as the `screens` artifact.
- **The same checks through Bazel** (`bazel test //...`), also under ASan and UBSan. It runs alongside the CMake job while the Bazel build is being evaluated, and uploads its renders as `bazel-screens`.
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
- **Download mode:** power switch OFF, hold **G0**, plug in USB-C, then release.

## License

MIT. M5GFX is MIT and M5Unified is MIT. M5GFX bundles LovyanGFX, which is FreeBSD-licensed.
