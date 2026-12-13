#!/usr/bin/env bash
# Run unit tests. usage: scripts/test.sh [--asan]
# Tests run in parallel, one ctest job per CPU (override with NOCTURNE_TEST_JOBS).
# Every test is its own process with no shared files, ports or env, so they are
# parallel-safe; the CPU guard is RUN_SERIAL in CMakeLists.txt.
source "$(dirname "$0")/lib.sh"
cd "$NOCTURNE_ROOT"
presets=(dsp-only); [ "${1:-}" = "--asan" ] && presets+=(asan)
jobs="${NOCTURNE_TEST_JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || nproc)}"
for p in "${presets[@]}"; do
  info "Tests: $p ($jobs jobs)"
  cmake --preset "$p" >/dev/null
  cmake --build --preset "$p"
  ctest --preset "$p" --no-tests=error --parallel "$jobs" || die "tests failed ($p)"
done
