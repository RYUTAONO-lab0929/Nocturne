#!/usr/bin/env bash
# Build Nocturne. usage: scripts/build.sh [release|debug|dsp-only|asan]  (default: release)
source "$(dirname "$0")/lib.sh"
cd "$NOCTURNE_ROOT"
preset="${1:-release}"
case "$preset" in release|debug|dsp-only|asan) ;; *) die "unknown preset '$preset'";; esac
[ -f external/JUCE/CMakeLists.txt ] || die "JUCE submodule missing. Run ./scripts/bootstrap.sh"
info "Configuring ($preset)"; cmake --preset "$preset" >/dev/null
info "Building ($preset)";    cmake --build --preset "$preset"
if [ "$preset" = release ] || [ "$preset" = debug ]; then
  cfg=$([ "$preset" = release ] && echo Release || echo Debug)
  bin="build/$preset/Nocturne_artefacts/$cfg/VST3/Nocturne.vst3/Contents/MacOS/Nocturne"
  [ -f "$bin" ] || die "VST3 binary not produced at $bin"
  info "Built: $(file -b "$bin")"
fi
