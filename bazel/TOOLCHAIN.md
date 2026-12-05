# C++ toolchain for the Bazel build

## What we use today

Bazel's **auto-configured** C++ toolchain (`@local_config_cc`, registered by
`rules_cc`), run **inside the Nix dev shell**. It wraps whatever `CC` the shell
sets: Nix clang 21 on macOS and Nix gcc on Linux. That is the compiler the old
CMake build used, which made the two builds easy to compare while both
existed.

How it is wired:

- `.bazelrc` sets `BAZEL_USE_LEGACY_MACOS_TOOLCHAIN=1`. Since Bazel 9, macOS
  only auto-configures this Unix toolchain when asked. Otherwise it expects
  `apple_support`'s Xcode toolchain, which would mean Apple clang instead of
  Nix clang.
- On macOS, `SDKROOT`, `DEVELOPER_DIR` and `MACOSX_DEPLOYMENT_TARGET` are
  passed through to actions, because Nix's clang wrapper reads them.
  `--macos_minimum_os=14.0` overrides the toolchain's built-in
  `-mmacosx-version-min=10.11`, which current libc++ rejects.
- `bazel/host.bzl` exposes two more things from the shell: SDL2 (through
  `pkg-config`, macOS only) and `clang-format`.

### What is not hermetic

- **The compiler path is captured when Bazel fetches the repo,** from `CC` and
  `PATH`. Run Bazel outside the dev shell and you get whatever compiler is on
  the host, or a fetch error. After `nix flake update`, Bazel re-detects the
  toolchain because `CC`/`PATH` changed. If it ever doesn't, run
  `bazel fetch --force @local_config_cc`.
- **Cache keys only partly track the toolchain.** Nix store paths appear in
  the generated toolchain config, so a new compiler usually changes the keys.
  But nothing hashes the compiler binary itself. A shared remote cache between
  machines with different shells could serve wrong objects.
- **The Bazel binary comes from bazelisk,** which downloads the release pinned
  in `.bazelversion` from GitHub. It is not Nix-built, and NixOS can't run it
  without `nix-ld` or an FHS environment.
- **SDL2 and clang-format** come from the shell, as they did for CMake.

This is fine for local development and for CI that runs `nix develop`. It is
not fine for a shared remote cache or for remote execution.

## Options

### 1. `rules_nixpkgs` (tweag)

Bazel calls Nix to build the toolchain, SDL2 and clang-format from a pinned
nixpkgs, which can be the revision in `flake.lock`.

- **Pros:** one pin (`flake.lock`) drives both the dev shell and Bazel.
  Compilers are byte-identical to today's. `host.bzl` would go away. Store
  paths are content-addressed, so cache keys are honest.
- **Cons:** Bazel then needs Nix on every machine that builds, remote
  executors included. Its bzlmod support has lagged behind its WORKSPACE
  support, especially for the C++ toolchain, so check the current state before
  adopting. On macOS it still relies on Nix's apple-sdk and clang wrapper,
  which is where today's quirks come from (the deployment target, and ASan
  deadlocking at startup).

### 2. `toolchains_llvm` (bazel-contrib)

Downloads a pinned upstream LLVM release, with a checksum. Linux can add a
pinned sysroot to be fully hermetic. macOS uses the system SDK (Command Line
Tools or Xcode).

- **Pros:** the most common choice, with mature bzlmod support. It needs no
  Nix inside Bazel, so it works with remote caching and execution. It uses the
  same clang on macOS and Linux, which removes the clang/gcc split (the goldens
  are already identical across the two). Upstream LLVM's ASan might work on
  macOS 26, where Nix's deadlocks. That is unverified.
- **Cons:** a second LLVM pin to keep next to nixpkgs'. Keep the major
  versions equal, or `make format` and Bazel's format check may disagree. Each
  LLVM download is several hundred MB, though it is cached. Linux CI would
  switch from gcc to clang. The goldens should still match, since they
  already match across clang and gcc.

### 3. Others, not recommended

- **`apple_support` (Xcode toolchain):** Bazel 9's macOS default. It brings
  Apple clang and the Xcode SDK: no more hermetic than today, and it diverges
  from the dev shell's compiler.
- **`hermetic_cc_toolchain` (zig cc):** hermetic and good for cross-compiling.
  But sanitizer support is uneven, especially on macOS, and it changes the
  C++ standard library.

## Recommendation

The auto-configured toolchain was the right choice while CMake and Bazel ran
side by side, because it guaranteed both used the same compiler. With CMake
retired, the next step is to **adopt `toolchains_llvm`**:

- pin the same LLVM major as nixpkgs' `clang-tools`
- take `clang-format` from that LLVM release, so the format check is pinned too
- try ASan on macOS again with upstream LLVM

Choose `rules_nixpkgs` instead only if `flake.lock` must stay the single
version pin and every Bazel machine is guaranteed to have Nix.
