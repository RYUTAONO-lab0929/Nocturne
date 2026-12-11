#!/usr/bin/env bash
# Report environment health. Never modifies anything.
source "$(dirname "$0")/lib.sh"
set +e
cd "$NOCTURNE_ROOT"
echo "OS:     $(sw_vers -productVersion 2>/dev/null) $(uname -m)"
echo "Disk:   $(df -h "$NOCTURNE_ROOT" | awk 'NR==2{print $4" free"}')"
for t in git cmake ninja clang++ python3 gh; do
  printf '%-7s %s\n' "$t:" "$(command -v $t >/dev/null && $t --version 2>&1 | head -1 || echo MISSING)"
done
for s in external/JUCE external/Catch2; do
  printf '%-16s %s\n' "$s:" "$([ -f $s/CMakeLists.txt ] && git -C $s describe --tags 2>/dev/null || echo 'not initialised (run scripts/bootstrap.sh)')"
done
for p in "$HOME/Library/Audio/Plug-Ins/VST3/Nocturne.vst3" "$HOME/Library/Audio/Plug-Ins/Components/Nocturne.component" "$HOME/Applications/Nocturne.app"; do
  printf 'installed: %-5s %s\n' "$([ -e "$p" ] && echo yes || echo no)" "$p"
done
