#!/usr/bin/env bash
# Fetch pinned dependencies and check the toolchain. Idempotent, no sudo.
source "$(dirname "$0")/lib.sh"
cd "$NOCTURNE_ROOT"
need git "Install Xcode Command Line Tools: xcode-select --install"
need cmake "Install CMake (e.g. brew install cmake)"
need ninja "Install Ninja (e.g. brew install ninja)"
need clang++ "Install Xcode Command Line Tools: xcode-select --install"
info "Initialising pinned submodules (JUCE, Catch2)"
git submodule update --init --depth 1
info "Bootstrap complete. Next: ./scripts/build.sh"
