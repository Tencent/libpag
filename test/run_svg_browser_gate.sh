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

exec node "$ROOT/test/svg_browser_gate.js" --pagx-bin "$PAGX_BIN" --out "$OUT_DIR" "${ARGS[@]}"
