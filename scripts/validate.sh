#!/usr/bin/env bash
# Validate the release VST3 with pluginval (strictness 10).
# usage: scripts/validate.sh [path/to/Nocturne.vst3] [--skip-gui]
source "$(dirname "$0")/lib.sh"
cd "$NOCTURNE_ROOT"
PV_VERSION=v1.0.4
plugin="${1:-build/release/Nocturne_artefacts/Release/VST3/Nocturne.vst3}"
[ -d "$plugin" ] || die "plug-in not found: $plugin (run ./scripts/build.sh release)"
pv_dir="build/tools/pluginval-$PV_VERSION"
pv="$pv_dir/pluginval.app/Contents/MacOS/pluginval"
if [ ! -x "$pv" ]; then
  need gh "pluginval is fetched from the Tracktion/pluginval GitHub release via the gh CLI"
  info "Downloading pluginval $PV_VERSION"
  mkdir -p "$pv_dir"
  gh release download "$PV_VERSION" --repo Tracktion/pluginval -p pluginval_macOS.zip -D "$pv_dir" --clobber
  (cd "$pv_dir" && unzip -oq pluginval_macOS.zip)
fi
args=(--strictness-level 10 --timeout-ms 300000 --validate-in-process)
[[ " $* " == *" --skip-gui "* ]] && args+=(--skip-gui-tests)
info "pluginval ${args[*]} $plugin"
"$pv" "${args[@]}" "$plugin" | tail -5
