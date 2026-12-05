#!/usr/bin/env bash
# Portable code (src/app, src/drivers) must not reach the platform directly,
# and must take time/randomness from the HAL so the simulator stays
# deterministic. See src/hal/hal.hpp.
set -euo pipefail
cd "$(dirname "$0")/.."

portable=(src/app src/drivers)
fail=0

if grep -rnE '#include *[<"](esp_|freertos/|driver/|soc/|hal/[a-z0-9_]+_ll|Arduino|M5Unified|SDL)' "${portable[@]}"; then
  echo "^ platform header in portable code (only hal/hal.hpp and <M5GFX.h> are allowed)" >&2
  fail=1
fi

if grep -rnE '(^|[^.>:_[:alnum:]]|::)(millis|micros|esp_timer_get_time|rand|srand|time|clock|vTaskDelay|delay)[[:space:]]*\(' "${portable[@]}"; then
  echo "^ direct time/random/delay call in portable code (use hal::Clock)" >&2
  fail=1
fi

[ "$fail" = 0 ] && echo "boundaries ok"
exit "$fail"
