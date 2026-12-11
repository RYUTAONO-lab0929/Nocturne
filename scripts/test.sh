#!/usr/bin/env bash
# Run unit tests. usage: scripts/test.sh [--asan]
source "$(dirname "$0")/lib.sh"
cd "$NOCTURNE_ROOT"
presets=(dsp-only); [ "${1:-}" = "--asan" ] && presets+=(asan)
for p in "${presets[@]}"; do
  info "Tests: $p"
  cmake --preset "$p" >/dev/null
  cmake --build --preset "$p"
  ctest --preset "$p" --no-tests=error || die "tests failed ($p)"
done
