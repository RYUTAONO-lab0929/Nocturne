#!/usr/bin/env bash
# Validate the release VST3 with pluginval (strictness 10).
# usage: scripts/validate.sh [--skip-gui] [path/to/Nocturne.vst3]
# Without --skip-gui, pluginval opens the editor (needs a window server, which the
# macos-15 runner of ci.yml and release.yml has) and this script fails unless pluginval's log shows that the
# editor really was opened: an environment that silently skips the GUI tests
# (for example SKIP_GUI_TESTS=1) must not pass as a GUI run (#181).
source "$(dirname "$0")/lib.sh"
cd "$NOCTURNE_ROOT"
PV_VERSION=v1.0.4
PV_SHA256=3c4c533bda0c5059eea3ddaea752d757ee2025041f0f47e6bcb0e87f6082b29f
plugin=build/release/Nocturne_artefacts/Release/VST3/Nocturne.vst3
skip_gui=0
for a in "$@"; do
  case "$a" in
    --skip-gui) skip_gui=1 ;;
    -*) die "unknown option '$a'" ;;
    *) plugin="$a" ;;
  esac
done
[ -d "$plugin" ] || die "plug-in not found: $plugin (run ./scripts/build.sh release)"
pv_dir="build/tools/pluginval-$PV_VERSION"
pv="$pv_dir/pluginval.app/Contents/MacOS/pluginval"
if [ ! -x "$pv" ]; then
  need gh "pluginval is fetched from the Tracktion/pluginval GitHub release via the gh CLI"
  info "Downloading pluginval $PV_VERSION"
  mkdir -p "$pv_dir"
  gh release download "$PV_VERSION" --repo Tracktion/pluginval -p pluginval_macOS.zip -D "$pv_dir" --clobber
  echo "$PV_SHA256  $pv_dir/pluginval_macOS.zip" | shasum -a 256 -c - >/dev/null \
    || { rm -f "$pv_dir/pluginval_macOS.zip"; die "pluginval checksum mismatch"; }
  (cd "$pv_dir" && unzip -oq pluginval_macOS.zip)
fi
args=(--strictness-level 10 --timeout-ms 300000 --validate-in-process)
# --verbose makes pluginval log "Time taken to open editor (cold|warm)", the proof below.
if [ "$skip_gui" = 1 ]; then args+=(--skip-gui-tests); else args+=(--verbose); fi
log=build/pluginval.log
info "pluginval ${args[*]} $plugin (full log: $log)"
"$pv" "${args[@]}" "$plugin" > "$log" 2>&1 || { cat "$log"; die "pluginval failed"; }
if [ "$skip_gui" = 0 ]; then
  for t in cold warm; do
    grep -qF "Time taken to open editor ($t)" "$log" \
      || { cat "$log"; die "pluginval passed but never opened the editor ($t): GUI tests did not run"; }
  done
  info "Editor opened by pluginval:"
  grep -E "Starting tests in: pluginval / (Editor|Open editor)|Time taken to open editor" "$log"
fi
tail -3 "$log"
