#!/usr/bin/env bash
# Bazel e2e test: run one scenario and compare its snapshots with the goldens.
#   run_scenario.sh <cardputer-sim> <scenario> <golden dir>
# Renders (and .diff.png on failure) go to Bazel's undeclared test outputs.
set -euo pipefail
sim="$1" scenario="$2" goldens="$3"
out="${TEST_UNDECLARED_OUTPUTS_DIR:?run me with bazel test}"
exec "$sim" "$scenario" --out "$out" --golden "$goldens" --scale 4
