#!/usr/bin/env bash
# Download reference PDFs listed in resources/manifest.tsv into resources/vendor/
# (gitignored: datasheets are copyrighted) and extract greppable .txt copies.
#
#   scripts/fetch-resources.sh         # fetch missing files, verify checksums
#   scripts/fetch-resources.sh --pin   # (re)record checksums in the manifest
#
# Needs curl, shasum and pdftotext (in the Nix dev shell).
set -euo pipefail
cd "$(dirname "$0")/.."

manifest=resources/manifest.tsv
vendor=resources/vendor
pin=false
[ "${1:-}" = "--pin" ] && pin=true
mkdir -p "$vendor"

tmp="$(mktemp)"
status=0
while IFS=$'\t' read -r name url sha || [ -n "${name:-}" ]; do
  if [ -z "${name:-}" ] || [ "${name:0:1}" = "#" ]; then
    printf '%s\t%s\t%s\n' "$name" "${url:-}" "${sha:-}" >> "$tmp"
    continue
  fi
  pdf="$vendor/$name.pdf"
  if [ ! -s "$pdf" ]; then
    echo "fetch  $name"
    curl -fsSL --max-time 300 -A 'Mozilla/5.0' -o "$pdf" "$url" || { echo "  FAILED: $url" >&2; status=1; rm -f "$pdf"; }
  fi
  actual=""
  [ -s "$pdf" ] && actual="$(shasum -a 256 "$pdf" | cut -d' ' -f1)"
  if $pin; then
    sha="$actual"
  elif [ -n "${sha:-}" ] && [ -n "$actual" ] && [ "$sha" != "$actual" ]; then
    echo "  WARNING: $name changed upstream (sha256 $actual, pinned $sha); review, then --pin" >&2
  fi
  if [ -s "$pdf" ] && [ ! -s "$vendor/$name.txt" ]; then
    pdftotext -layout "$pdf" "$vendor/$name.txt" 2>/dev/null || echo "  (pdftotext failed for $name)" >&2
  fi
  printf '%s\t%s\t%s\n' "$name" "$url" "${sha:-}" >> "$tmp"
done < "$manifest"

if $pin; then mv "$tmp" "$manifest"; echo "checksums pinned in $manifest"; else rm -f "$tmp"; fi
exit "$status"
