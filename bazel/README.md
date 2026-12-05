# Bazel build: notes and findings

The host build (`MODULE.bazel`, `BUILD.bazel` files, `.bazelrc`) replaced a
CMake build. The two ran side by side in CI until both were green on macOS and
Linux, then the CMake one was removed. The firmware stays on ESP-IDF. This page
records how the port matched CMake and what it turned up. For the toolchain
and its options, see [TOOLCHAIN.md](TOOLCHAIN.md).

## Targets

| Bazel | Was (CMake / make, before the switch) |
|---|---|
| `@m5gfx` (from `third_party/m5gfx.BUILD`) | `m5gfx` static library |
| `//src/hal`, `//src/drivers`, `//src/app`, `//src/sim` | `app`, `sim` (hal and drivers were header-only via `-Isrc`) |
| `//src/sim:cardputer-sim` | `cardputer-sim` |
| `//test/unit:test_*` | `unit.test_*` |
| `//test/e2e:<scenario>` | `e2e.<scenario>` |
| `//scripts:check_boundaries`, `//scripts:check_format` | `make boundaries`, `make format-check` |
| `bazel run //test/e2e:update_goldens` / `:snapshot` | `make goldens` / `make snapshot` |
| `bazel run //firmware:build` / `:flash` / `:monitor` | `make fw` / `make flash` / `make monitor` (wrappers; still idf.py, see [FIRMWARE.md](FIRMWARE.md)) |
| `make check-fast`, `make e2e`, `make snapshot`, `make goldens` | same names, now wrapping Bazel |
| `@host_sdl2`, `@host_tools` (`bazel/host.bzl`) | `pkg_check_modules(SDL2)`, clang-format on PATH |

## What matched

- The same compiler on each OS (the dev shell's), `-std=gnu++17`, a debug
  build, and `-Wall -Wextra -Werror` on our code.
- Sanitizers: UBSan on macOS, ASan + UBSan on Linux, with `-fno-sanitize-recover=all`.
- M5GFX gets the same sources (all of `src/`, minus `M5GFX.cpp`), the same
  platform defines (`LGFX_SDL` / `LGFX_LINUX_FB`), `-w -fno-sanitize=all`, and
  `-isystem` headers.
- The golden PNGs stayed byte-identical. `update_goldens` rewrote them with the
  same bytes, and the e2e tests passed on macOS (clang) and Linux CI (gcc).

## What changed

- **Stricter dependencies.** Each library declares its dependencies, and
  actions run in a sandbox, so a file can only include headers from targets it
  depends on. `src/app` can't reach `src/sim`, for example.
- **Extra warnings.** Bazel's toolchain adds `-Wthread-safety`,
  `-Wself-assign`, `-Wunused-but-set-parameter`, `-fstack-protector` and
  `-U_FORTIFY_SOURCE`. Combined with our `-Werror`, that means more checks.
  The code is clean under them.
- **E2E outputs.** Renders and `.diff.png` files go to
  `bazel-testlogs/test/e2e/<scenario>/test.outputs/`. The FAIL message prints
  a sandbox path, which is gone once the test ends.
- **Lint coverage.** The format and boundary tests see only `.cpp`/`.hpp`
  files in directories that have a BUILD file. `make` used `find` over whole
  directories.
- **macOS deployment target.** `.bazelrc` hard-codes 14.0, the dev shell's
  `MACOSX_DEPLOYMENT_TARGET`. CMake followed the shell automatically.
- **Test timeout.** Tests are `size = "small"` (60 s); CTest used 20 s.
- **No switch to turn sanitizers off.** CMake had `-DSANITIZE=`.
- **No `compile_commands.json`.** CMake exported one for clangd. Bazel can do
  the same with hedron_compile_commands, which isn't set up yet.
- **The first run is slower:** about 45 s to fetch Bazel and its rules. After
  that it is about as fast as CMake, and it caches more.

## Findings from the port

- **The boundary check was blind under Bazel.** In runfiles every file is a
  symlink, and `grep -r` skips symlinked files (GNU and BSD alike), so the
  check passed with a planted `rand()`. `scripts/check-boundaries.sh` now
  lists files with `find -L`. Every Bazel test was checked to fail on a
  planted violation.
- **Bazel 9 macOS defaults.** Bazel 9 no longer auto-configures a Unix C++
  toolchain on macOS (`BAZEL_USE_LEGACY_MACOS_TOOLCHAIN=1` turns it back on).
  The legacy toolchain also passes `-mmacosx-version-min=10.11`, which
  current libc++ rejects. Nix's clang wrapper reads `SDKROOT`,
  `DEVELOPER_DIR` and `MACOSX_DEPLOYMENT_TARGET`, which Bazel strips from
  actions unless they're passed through.
- **`includes` means `-I`, not `-isystem`,** with this toolchain. Our
  `-Werror` then failed on M5GFX's headers. Making M5GFX an external repo
  (`new_local_repository`) and enabling `external_include_paths` restores
  CMake's `SYSTEM` behaviour. It also makes a later move to `http_archive` a
  one-rule swap.
- **M5GFX `#include`s one of its own `.c` files** (`lgfx_miniz.h` includes
  `lgfx_miniz.c`), so `.c` files are also listed as `textual_hdrs`.
- **CMake's `CXX_STANDARD 17` is really `gnu++17`,** because CMake's
  `CXX_EXTENSIONS` defaults to on. Bazel passes `-std=gnu++17` to match.
