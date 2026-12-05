#!/usr/bin/env bash
# `bazel run` helper that writes into the source tree.
#   render.sh update   <cardputer-sim> <scenario>...  # rewrite test/e2e/goldens/*.png
#   render.sh snapshot <cardputer-sim> <scenario>...  # render to out/ (1x and 4x)
set -euo pipefail
mode="$1" sim="$2"
shift 2
ws="${BUILD_WORKSPACE_DIRECTORY:?run me with bazel run}"
case "$mode" in
  update)
    out="$(mktemp -d)"
    trap 'rm -rf "$out"' EXIT
    for s in "$@"; do "$sim" "$s" --out "$out" --golden "$ws/test/e2e/goldens" --update; done
    ;;
  snapshot)
    mkdir -p "$ws/out"
    for s in "$@"; do "$sim" "$s" --out "$ws/out" --scale 4; done
    ls "$ws"/out/*.png
    ;;
  *)
    echo "unknown mode: $mode" >&2
    exit 2
    ;;
esac
