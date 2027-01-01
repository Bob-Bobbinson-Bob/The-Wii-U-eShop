#!/bin/bash
# Builds the host NUS probe against the real backend modules and runs it against the live CDN.
#   tools/nus_probe/run.sh                                  # metadata only
#   tools/nus_probe/run.sh 000500101000400a --content 0     # + download a whole content
set -u
cd "$(dirname "$0")/../.." || exit 1
CXX=${CXX:-clang++}
mkdir -p /tmp/nus_probe_build || exit 1
$CXX -std=c++20 -O2 -Wall -Wextra -Itools/nus_syntax/stub -Isrc -Isrc/nus \
  -o /tmp/nus_probe_build/nus_probe tools/nus_probe/nus_probe.cpp src/nus/nus_tmd.cpp src/sha256.cpp || exit 1
exec /tmp/nus_probe_build/nus_probe "$@"
