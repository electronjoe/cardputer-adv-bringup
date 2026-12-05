#!/usr/bin/env bash
# Portable code (src/app, src/drivers) must not reach the platform directly,
# and must take time/randomness from the HAL so the simulator stays
# deterministic. See src/hal/hal.hpp.
set -euo pipefail
cd "$(dirname "$0")/.."

portable=(src/app src/drivers)
fail=0

# List files with `find -L` rather than `grep -r`: under `bazel test` they are
# runfiles symlinks, which grep's recursion skips (GNU and BSD alike).
files=()
while IFS= read -r f; do files+=("$f"); done < <(find -L "${portable[@]}" -type f | sort)

if grep -HnE '#include *[<"](esp_|freertos/|driver/|soc/|hal/[a-z0-9_]+_ll|Arduino|M5Unified|SDL)' "${files[@]}"; then
  echo "^ platform header in portable code (only hal/hal.hpp and <M5GFX.h> are allowed)" >&2
  fail=1
fi

if grep -HnE '(^|[^.>:_[:alnum:]]|::)(millis|micros|esp_timer_get_time|rand|srand|time|clock|vTaskDelay|delay)[[:space:]]*\(' "${files[@]}"; then
  echo "^ direct time/random/delay call in portable code (use hal::Clock)" >&2
  fail=1
fi

[ "$fail" = 0 ] && echo "boundaries ok"
exit "$fail"
