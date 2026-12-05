#!/usr/bin/env bash
# clang-format check (what `make format-check` does). Used by Bazel's
# //scripts:check_format, which passes the files and CLANG_FORMAT.
#   scripts/check-format.sh [files...]   (default: C++ under src, test, firmware/main)
set -euo pipefail
cd "$(dirname "$0")/.."
if [ $# -eq 0 ]; then
  set -- $(find src test firmware/main -name '*.cpp' -o -name '*.hpp')
fi
"${CLANG_FORMAT:-clang-format}" --dry-run --Werror "$@"
echo "format ok ($# files)"
