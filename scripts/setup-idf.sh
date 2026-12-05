#!/usr/bin/env bash
# Install the pinned ESP-IDF (see .idf-version) with Espressif's own installer.
#
#   make idf-setup     # preferred: runs this inside the Nix dev shell
#
# ESP-IDF lands in $ESP_ROOT/esp-idf-<version> (default ~/esp), tools in
# $IDF_TOOLS_PATH (default ~/.espressif). Re-running is safe and quick.
# The ESP-IDF install brings its own cmake/ninja/python venv; it does not need
# the Nix dev shell.
set -euo pipefail

repo_root="$(cd "$(dirname "$0")/.." && pwd)"
version="$(tr -d '[:space:]' < "$repo_root/.idf-version")"
esp_root="${ESP_ROOT:-$HOME/esp}"
idf_dir="$esp_root/esp-idf-$version"

if [ ! -d "$idf_dir/.git" ]; then
  mkdir -p "$esp_root"
  echo "Cloning ESP-IDF $version into $idf_dir"
  git clone --quiet --depth 1 --branch "$version" --recursive --shallow-submodules \
    https://github.com/espressif/esp-idf.git "$idf_dir"
fi

# install.sh builds its Python venv from the first python3 on PATH (needs >= 3.10).
# Run this via `make idf-setup` so that is the Nix dev shell's Python, the same
# one `make fw` uses. If that Python changes (flake update), re-run it.
python3 -c 'import sys; sys.exit(sys.version_info < (3, 10))' || {
  echo "ESP-IDF needs python3 >= 3.10 on PATH (found $(python3 --version 2>&1))" >&2
  exit 1
}
"$idf_dir/install.sh" esp32s3

echo
echo "ESP-IDF $version ready at $idf_dir"
echo "The Makefile finds it automatically; for a manual shell: . $idf_dir/export.sh"
