#!/usr/bin/env bash
# `bazel run //firmware [-- <make targets>]`: run the firmware make targets
# (default: fw) in the source tree. See firmware/BUILD.bazel.
set -euo pipefail
cd "${BUILD_WORKSPACE_DIRECTORY:?run me with bazel run}"
exec make "${@:-fw}"
