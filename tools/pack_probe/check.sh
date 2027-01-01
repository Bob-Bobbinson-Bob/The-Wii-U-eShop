#!/usr/bin/env bash
# Host checks for the two indexed store packs (no Wii U needed).
#   tools/pack_probe/check.sh
# Builds tools/pack_probe/check.cpp with the plugin's own pack parser/validator/lookup/resume
# code, feeds it every asset path from shop/ninja/store, and verifies corruption, missing
# paths, cross-pack isolation and manifest resume.
set -euo pipefail
cd "$(dirname "$0")/../.."

python3 tools/pack_store.py --check
mkdir -p obj
CXX="${CXX:-c++}"
"$CXX" -std=c++17 -O2 -Wall -Isrc -o obj/pack_probe tools/pack_probe/check.cpp src/store_pack_format.cpp src/sha256.cpp

python3 - <<'PY' | ./obj/pack_probe
import sys
sys.path.insert(0, "tools")
import pack_store
core, art = pack_store.collect()
for rel, _, _ in core:
    print("C " + rel)
for rel, _, _ in art:
    print("A " + rel)
PY
