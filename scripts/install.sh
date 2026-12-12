#!/usr/bin/env bash
# Install Nocturne into the current user's Library (no sudo). NOC-REL-001.
#
#   scripts/install.sh [--from <artefact dir>]
#
# Default source: build/release/Nocturne_artefacts/Release (run scripts/build.sh first).
# Installs
#   ~/Library/Audio/Plug-Ins/VST3/Nocturne.vst3
#   ~/Library/Audio/Plug-Ins/Components/Nocturne.component
#   ~/Applications/Nocturne.app
# Transaction: every bundle is first copied to a staging folder; then each one is
# swapped in, the previous version moving to a backup set. If any step fails, the
# bundles already swapped are taken out again and the previous versions restored.
# Backups: ~/Library/Application Support/Nocturne/backups/<time>/ (newest 3 kept).
# User presets and settings are never touched. A staged bundle whose own signature
# does not verify (JUCE's AU and app bundles come out of the build with only the
# linker's signature) is ad-hoc signed locally, then verified. A valid signature,
# e.g. a future Developer ID one, is kept as is. Nothing claims Developer ID or
# notarization, and Gatekeeper settings are not changed.
source "$(dirname "$0")/lib.sh"

src="$NOCTURNE_ROOT/build/release/Nocturne_artefacts/Release"
while [ $# -gt 0 ]; do
  case "$1" in
    --from) [ $# -ge 2 ] || die "--from needs a directory"; src="$2"; shift 2 ;;
    -h|--help) sed -n '2,19p' "$0"; exit 0 ;;
    *) die "unknown option '$1' (see --help)" ;;
  esac
done

[ "$(id -u)" -ne 0 ] || die "do not run as root: Nocturne installs into your own Library only"
[ -n "${HOME:-}" ] && [ -d "$HOME" ] || die "HOME is not set to an existing directory"

names=(VST3/Nocturne.vst3 AU/Nocturne.component Standalone/Nocturne.app)
dests=("$HOME/Library/Audio/Plug-Ins/VST3/Nocturne.vst3"
       "$HOME/Library/Audio/Plug-Ins/Components/Nocturne.component"
       "$HOME/Applications/Nocturne.app")
support="$HOME/Library/Application Support/Nocturne"
stamp="$(date +%Y%m%d-%H%M%S)-$$"
staging="$support/staging-$stamp"
backup="$support/backups/$stamp"

# 1. Check every source before changing anything.
for i in 0 1 2; do
  b="$src/${names[$i]}"
  [ -d "$b" ] || die "missing $b — build first (scripts/build.sh release) or pass --from"
  exe="$b/Contents/MacOS/Nocturne"
  [ -f "$exe" ] || die "missing executable $exe"
  lipo -archs "$exe" 2>/dev/null | tr ' ' '\n' | grep -qx arm64 || die "$exe is not an arm64 binary"
done

# 2. Stage copies (nothing installed is touched yet).
mkdir -p "$staging" || die "cannot create $staging"
cleanup_staging() { rm -rf "$staging"; }
for i in 0 1 2; do
  if ! ditto "$src/${names[$i]}" "$staging/$i"; then
    cleanup_staging; die "copy of ${names[$i]} failed; nothing was changed"
  fi
  if ! codesign --verify --deep --strict "$staging/$i" 2>/dev/null; then
    codesign --force --deep --sign - "$staging/$i" >/dev/null 2>&1 \
      && codesign --verify --deep --strict "$staging/$i" 2>/dev/null \
      || { cleanup_staging; die "could not ad-hoc sign ${names[$i]}; nothing was changed"; }
    info "Ad-hoc signed ${names[$i]} (local signature)"
  fi
done

# 3. Swap in, recording what moved, and roll back on the first failure.
swapped=()   # indices placed
backedup=()  # indices whose previous version is in $backup
rollback() {
  info "Rolling back"
  local i
  for i in "${swapped[@]+"${swapped[@]}"}"; do rm -rf "${dests[$i]}"; done
  for i in "${backedup[@]+"${backedup[@]}"}"; do mv "$backup/$i" "${dests[$i]}" || printf 'could not restore %s (copy is in %s)\n' "${dests[$i]}" "$backup/$i" >&2; done
  cleanup_staging
  rmdir "$backup" 2>/dev/null || true
}
for i in 0 1 2; do
  d="${dests[$i]}"
  if ! mkdir -p "$(dirname "$d")"; then rollback; die "cannot create $(dirname "$d"); previous installation restored"; fi
  if [ -e "$d" ]; then
    mkdir -p "$backup" && mv "$d" "$backup/$i" || { rollback; die "cannot move the existing $d aside; previous installation restored"; }
    backedup+=("$i")
  fi
  if ! mv "$staging/$i" "$d"; then rollback; die "cannot install $d; previous installation restored"; fi
  swapped+=("$i")
done
cleanup_staging

# 4. Keep the newest 3 backup sets.
if [ -d "$support/backups" ]; then
  ls -1 "$support/backups" | sort -r | tail -n +4 | while read -r old; do rm -rf "$support/backups/$old"; done
fi

for d in "${dests[@]}"; do info "Installed $d"; done
[ -d "$backup" ] && info "Previous version kept in $backup"
info "Ad-hoc signed local build (not notarized). Restart your DAW and rescan plug-ins."
