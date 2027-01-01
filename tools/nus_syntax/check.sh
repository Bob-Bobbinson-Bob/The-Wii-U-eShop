#!/bin/bash
# Type/syntax check of the NUS backend on the host.
#
# The plugin itself needs devkitPPC + wut + WUPS, which this machine does not have. This
# compiles every src/nus translation unit against stub declarations of the console APIs it
# uses (tools/nus_syntax/stub), so a typo, a wrong signature or a missing include in the new
# backend is caught. It is NOT a substitute for building wiiu-eshop.wps.
set -u
cd "$(dirname "$0")/../.." || exit 1

CXX=${CXX:-clang++}
FLAGS="-std=c++20 -fno-exceptions -fno-rtti -Wall -Wextra -Wno-unused-parameter -fsyntax-only"
INC="-Itools/nus_syntax/stub -Isrc -Isrc/nus"

fail=0
for f in src/nus/*.cpp; do
  if $CXX $FLAGS $INC "$f" 2>"/tmp/nus_syntax.$$.log"; then
    echo "ok    $f"
  else
    echo "FAIL  $f"
    sed -e 's/^/      /' "/tmp/nus_syntax.$$.log"
    fail=1
  fi
done
rm -f "/tmp/nus_syntax.$$.log"
exit $fail
