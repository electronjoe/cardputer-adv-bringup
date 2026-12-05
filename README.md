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

## Quick start

```sh
git clone --recursive https://github.com/electronjoe/cardputer-adv-bringup
cd cardputer-adv-bringup

make check-fast     # host build + unit and e2e tests (uses the Nix dev shell)
make snapshot       # writes out/*.png and out/*@4x.png

make idf-setup         # once: installs the ESP-IDF version in .idf-version
make fw                # build firmware
make flash monitor     # with the Cardputer plugged in
```

**Without Nix:** install cmake, ninja, pkg-config, clang-format (and SDL2 on macOS) yourself. `make` uses them from your PATH.

## Starting a new project from this template

1. On GitHub, click **Use this template**, then clone the new repo with `--recursive`.
2. Rename the project in `firmware/CMakeLists.txt` (`project(...)`) and update this README.
3. Replace the hello app in `src/app/`. Keep `make check-fast` green as you go.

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
