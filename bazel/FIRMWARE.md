# Firmware under Bazel: today, and an optional next step

## Today

`//firmware:build`, `//firmware:flash` and `//firmware:monitor` are
`sh_binary` wrappers around `make fw` / `make flash` / `make monitor`
(see `firmware/BUILD.bazel`). Bazel knows nothing about the firmware's inputs or
outputs. It does not cache the build, and ESP-IDF comes from `make idf-setup`
(`~/esp`, `~/.espressif`), outside Bazel. That keeps idf.py's incremental
rebuilds, which take seconds while iterating on device code.

Guards against stale builds without Bazel:

- `//firmware:build_clean` / `:flash_clean` (`make fw-clean` / `flash-clean`)
  delete the build dir first. A clean build takes about a minute.
- The device shows `img <hash>` (the start of the ELF's SHA-256), and
  `make fw` / `make flash` print the same `image hash:`. Matching digits mean
  the device runs exactly the image just built. Same sources give the same
  hash whether the build was clean or incremental.
- `make` passes `git describe --dirty` as the firmware version on every build,
  so the version on screen can't lag the tree as ESP-IDF's configure-time
  lookup would.
- `make fw` / `make flash` regenerate `build/firmware/sdkconfig` when
  `firmware/sdkconfig.defaults` is newer; ESP-IDF otherwise ignores the edit.

## TODO (optional): let Bazel run the firmware build and own ESP-IDF

Not scheduled. Do it if repeatable builds and dropping `make idf-setup` come to
matter more than fast incremental rebuilds.

- **ESP-IDF as a Bazel repo.** A module extension downloads the pinned ESP-IDF
  release (the `esp-idf-vX.Y.Z.zip` that ships its submodules) with a checksum,
  then installs the esp32s3 tools into the repo with `idf_tools.py` (or fetches
  each tool from `tools/tools.json` with `http_archive`). `MODULE.bazel` then
  replaces `.idf-version` as the pin.
- **`//firmware:image`, a real action.** It runs `idf.py build` with declared
  inputs: `firmware/main/**`, `sdkconfig.defaults`, `partitions.csv` and the
  M5GFX/M5Unified submodules. Its declared outputs are the app, bootloader and
  partition-table `.bin` files and `flasher_args.json`. Bazel caches it and
  rebuilds only when an input changes.
- **`//firmware:flash` and `:monitor` depend on the image.** They run
  `esptool` with `flasher_args.json` and `idf.py monitor`, so
  `bazel run //firmware:flash` builds only if needed, then flashes.
- **CI.** The firmware job could use Bazel instead of the `espressif/idf`
  container, which removes the second ESP-IDF pin (see CLAUDE.md, "Two places
  pin ESP-IDF").

Costs and open questions:

- **No incremental builds.** Every input change rebuilds all of ESP-IDF in a
  clean scratch directory. Keeping the build directory between runs (a
  `no-sandbox` action writing outside the output tree) restores the speed but
  breaks Bazel's caching guarantees. A likely split is a hermetic
  `//firmware:image` for CI and releases, with `make fw` kept as the fast
  local path.
- **Python.** ESP-IDF's Python venv still needs an interpreter: the dev
  shell's, or a hermetic one from `rules_python`.
- **Size.** ESP-IDF and its toolchain are about 2 GB in Bazel's repository
  cache.

Not recommended: compiling ESP-IDF with Bazel's own C++ rules and an Xtensa
toolchain. ESP-IDF's CMake does code generation, Kconfig and linker-script
assembly that would all have to be reimplemented and maintained.
