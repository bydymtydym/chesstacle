#!/usr/bin/env bash
# Compare search variants of our own engine against each other.
set -u
cd "$(dirname "$0")/.."
run() {
  local a="$1" b="$2" opt_a="$3" opt_b="$4" out="$5" games="${6:-24}"
  .venv/bin/python tools/match.py \
    --engine build/chesstacle --engine-name "$a" --engine-option "$opt_a" \
    --opponent build/chesstacle --opponent-name "$b" --opponent-option "$opt_b" \
    --games "$games" --concurrency 8 --movetime 100 --openings 16 \
    --json-out "$out" 2>&1 | tail -3
}
run PVS MTDF "Variant=pvs,Book=false" "Variant=mtdf,Book=false" /tmp/var_pvs_mtdf.json 24
run PVS CLASSIC "Variant=pvs,Book=false" "Variant=classic,Book=false" /tmp/var_pvs_classic.json 24
run PVS NOLMR "Variant=pvs,Book=false" "Variant=classic,Book=false" /tmp/var_pvs_classic2.json 24
