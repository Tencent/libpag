#!/usr/bin/env bash
# Metadata batches and legacy path.pagx@seconds cases share the same strict Node runner.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PAGX_BIN="${PAGX_BIN:-$ROOT/cmake-build-debug/pagx}"
OUT_DIR="${SVG_BROWSER_OUT:-$ROOT/test/out/svg-browser-gate}"
ARGS=("$@")
if [ ${#ARGS[@]} -eq 0 ]; then
  if [ -n "${SVG_BROWSER_CASE_METADATA:-}" ]; then
    ARGS=(--cases "$SVG_BROWSER_CASE_METADATA")
  elif [ -n "${SVG_BROWSER_CASES:-}" ]; then
    read -r -a ARGS <<< "$SVG_BROWSER_CASES"
  else
    ARGS=(--pagx "$ROOT/resources/layout/constraint_textbox.pagx")
  fi
fi

VALIDATE_ONLY=false
for arg in "${ARGS[@]}"; do
  if [ "$arg" = "--validate-cases" ] || [ "$arg" = "--help" ]; then
    VALIDATE_ONLY=true
  fi
done
if [ "$VALIDATE_ONLY" = false ] && [ ! -f "$ROOT/tools/html-snapshot/dist/lib/page-loader.js" ]; then
  printf '%s\n' 'SVG gate dependencies are not built; run npm ci and npm run build in tools/html-snapshot.' >&2
  exit 2
fi

exec node "$ROOT/test/svg_browser_gate.js" --pagx-bin "$PAGX_BIN" --out "$OUT_DIR" "${ARGS[@]}"
