#!/bin/bash
# Exercises the production NUS transport (src/nus/nus_net.cpp) against the live NUS CDN.
#
#   tools/nus_probe/net_test.sh
#
# A tiny local 302 server is started for the redirect checks (tools/nus_probe/redirect_server.py);
# it forwards to the real CDN, so following it proves the transport, not a mock.
set -u
cd "$(dirname "$0")/../.." || exit 1
CXX=${CXX:-clang++}
PORT=${NUS_REDIRECT_PORT:-18080}
mkdir -p /tmp/nus_probe_build || exit 1
$CXX -std=c++20 -O2 -Wall -Wextra -I. -Isrc -Isrc/nus \
  -o /tmp/nus_probe_build/net_test tools/nus_probe/net_test.cpp src/nus/nus_net.cpp || exit 1

python3 tools/nus_probe/redirect_server.py "$PORT" &
SERVER_PID=$!
trap 'kill $SERVER_PID 2>/dev/null' EXIT
for _ in $(seq 1 50); do
  curl -s -o /dev/null --max-time 2 "http://127.0.0.1:$PORT/loop" && break
  sleep 0.1
done

NUS_REDIRECT_BASE="http://127.0.0.1:$PORT" /tmp/nus_probe_build/net_test
rc=$?
kill $SERVER_PID 2>/dev/null
trap - EXIT
exit $rc
