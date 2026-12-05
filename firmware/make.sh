#!/usr/bin/env bash
# `bazel run //firmware:<build|flash|monitor> [-- <make targets/vars>]`: run the
# firmware make targets in the source tree. Each target's BUILD `args` supply
# the make target; anything after `--` is appended. See firmware/BUILD.bazel.
set -euo pipefail
cd "${BUILD_WORKSPACE_DIRECTORY:?run me with bazel run}"
exec make "${@:-fw}"
