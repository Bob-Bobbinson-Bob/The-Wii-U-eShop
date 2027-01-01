#!/bin/bash
# Compares the compiled title-key table with NUSspli's generated src/gtitles.c.
#
#   tools/nus_probe/keys_check.sh            # build + run + self-check
#   tools/nus_probe/keys_check.sh <gtitles.c>  # also diff against a downloaded database file
set -u
cd "$(dirname "$0")/../.." || exit 1
CXX=${CXX:-clang++}
mkdir -p /tmp/nus_probe_build || exit 1
$CXX -std=c++20 -O2 -Wall -Wextra -I. -Isrc -Isrc/nus \
  -o /tmp/nus_probe_build/keys_check tools/nus_probe/keys_check.cpp src/nus/nus_gtitles.cpp || exit 1
/tmp/nus_probe_build/keys_check > /tmp/nus_keys_table.txt || exit 1
echo "compiled table: $(wc -l < /tmp/nus_keys_table.txt) entries"

if [ $# -ge 1 ] && [ -f "$1" ]; then
  python3 - "$1" > /tmp/nus_keys_source.txt <<'PY'
import re, sys
src = open(sys.argv[1], encoding='utf-8', errors='replace').read()
tids = {}
for t, r, k in re.findall(r'\.tid=0x([0-9A-Fa-f]+),\.region=(\d+),\.key=(\d+)', src):
    tids.setdefault(int(t, 16), int(k))
for tid in sorted(t for t, k in tids.items() if k != 0):
    print("%016x %u" % (tid, tids[tid]))
PY
  if diff -u /tmp/nus_keys_source.txt /tmp/nus_keys_table.txt; then
    echo "table matches the source database"
  else
    echo "TABLE DIFFERS FROM SOURCE"
    exit 1
  fi
fi
