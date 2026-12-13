#!/usr/bin/env bash
# Install Nocturne into the current user's Library (no sudo). NOC-REL-001.
#
#   scripts/install.sh [--from <artefact dir> | --from-backup <backup set>] [--no-resign]
#
# Default source: build/release/Nocturne_artefacts/Release (run scripts/build.sh first).
# Installs
#   ~/Library/Audio/Plug-Ins/VST3/Nocturne.vst3
#   ~/Library/Audio/Plug-Ins/Components/Nocturne.component
#   ~/Applications/Nocturne.app
# Transaction: every bundle is first copied to a staging folder; then each one is
# swapped in, the previous version moving to a backup set. If any step fails, the
# bundles already swapped are taken out again and the previous versions restored.
# Backups: ~/Library/Application Support/Nocturne/backups/<UTC time>-<pid>/; the set
# made by this run is always kept, plus the 2 newest older install sets. Sets made
# by uninstall.sh, and folders not named like a set, are never pruned. Ctrl-C / TERM / HUP during the swap roll back too.
# User presets and settings are never touched. A staged bundle whose own signature
# does not verify (JUCE's AU and app bundles come out of the build with only the
# linker's signature) is ad-hoc signed locally, then verified. A valid signature,
# e.g. a future Developer ID one, is kept as is. Nothing claims Developer ID or
# notarization, and Gatekeeper settings are not changed. --no-resign (used by
# scripts/update.sh for downloaded releases) refuses such a bundle instead of signing it.
# --from-backup takes the bundles from a backup set's slots 0/1/2 (used by
# scripts/update.sh --rollback); a slot that is a symlink is refused. The set is only
# copied, never moved, and such a run prunes no backup sets.
# backups/.latest records the set a run made last (see step 5), for update.sh --rollback.
source "$(dirname "$0")/lib.sh"

src="$NOCTURNE_ROOT/build/release/Nocturne_artefacts/Release"
resign_ok=1
from_backup=""
while [ $# -gt 0 ]; do
  case "$1" in
    --from) [ $# -ge 2 ] || die "--from needs a directory"; src="$2"; shift 2 ;;
    --from-backup) [ $# -ge 2 ] || die "--from-backup needs a backup set"; from_backup="$2"; shift 2 ;;
    --no-resign) resign_ok=0; shift ;;
    -h|--help) sed -n '2,26p' "$0"; exit 0 ;;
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
stamp="$(date -u +%Y%m%dT%H%M%SZ)-$(printf '%010d' $$)"
staging="$support/staging-$stamp"
backup="$support/backups/$stamp"

srcs=()
for i in 0 1 2; do
  if [ -n "$from_backup" ]; then srcs+=("$from_backup/$i"); else srcs+=("$src/${names[$i]}"); fi
done

# 1. Check every source before changing anything.
for i in 0 1 2; do
  b="${srcs[$i]}"
  if [ -n "$from_backup" ]; then
    [ ! -L "$b" ] || die "$b (slot $i of the backup set) is a symbolic link, not a bundle; refusing to restore whatever it points to. Nothing was changed; restore by hand"
    [ -d "$b" ] || die "missing $b (slot $i of the backup set); nothing was changed"
  fi
  [ -d "$b" ] || die "missing $b — build first (scripts/build.sh release) or pass --from"
  exe="$b/Contents/MacOS/Nocturne"
  [ -f "$exe" ] || die "missing executable $exe"
  lipo -archs "$exe" 2>/dev/null | tr ' ' '\n' | grep -qx arm64 || die "$exe is not an arm64 binary"
done

# 2. Stage copies (nothing installed is touched yet).
resigned=0
mkdir -p "$staging" || die "cannot create $staging"
cleanup_staging() { rm -rf "$staging"; }
trap 'cleanup_staging; die "interrupted; nothing was changed"' INT TERM HUP
for i in 0 1 2; do
  if ! ditto "${srcs[$i]}" "$staging/$i"; then
    cleanup_staging; die "copy of ${names[$i]} failed; nothing was changed"
  fi
  if ! codesign --verify --deep --strict "$staging/$i" 2>/dev/null; then
    [ "$resign_ok" = 1 ] || { cleanup_staging; die "${names[$i]}: signature does not verify and --no-resign was given; nothing was changed"; }
    codesign --force --deep --sign - "$staging/$i" >/dev/null 2>&1 \
      && codesign --verify --deep --strict "$staging/$i" 2>/dev/null \
      || { cleanup_staging; die "could not ad-hoc sign ${names[$i]}; nothing was changed"; }
    info "Ad-hoc signed ${names[$i]} (local signature)"
    resigned=1
  fi
done

# 3. Swap in, recording what moved, and roll back on the first failure or signal.
swapped=()   # indices placed
placing=""   # index being placed (a failed move may leave a partial copy)
rollback() {
  set +e      # undo as much as possible (also implied: rollback runs as an if condition)
  trap '' INT TERM HUP
  info "Rolling back"
  local i bad=0
  for i in "${swapped[@]+"${swapped[@]}"}" $placing; do
    rm -rf "${dests[$i]}" || bad=1
  done
  # Restore from what is actually in the backup set: a signal can arrive after a
  # move-aside finished but before it was recorded.
  for i in 0 1 2; do
    [ -e "$backup/$i" ] || [ -L "$backup/$i" ] || continue
    if [ -e "${dests[$i]}" ] || ! mv "$backup/$i" "${dests[$i]}"; then
      printf 'could not restore %s (previous version is in %s)\n' "${dests[$i]}" "$backup/$i" >&2; bad=1
    fi
  done
  cleanup_staging
  rmdir "$backup" 2>/dev/null
  return $bad
}
fail() { # message
  if rollback; then die "$1; previous installation restored"; else die "$1; ROLLBACK INCOMPLETE, see messages above"; fi
}
trap 'fail "interrupted"' INT TERM HUP
for i in 0 1 2; do
  d="${dests[$i]}"
  mkdir -p "$(dirname "$d")" || fail "cannot create $(dirname "$d")"
  if [ -e "$d" ] || [ -L "$d" ]; then
    mkdir -p "$backup" || fail "cannot create $backup"
    if ! mv "$d" "$backup/$i"; then
      [ -e "$backup/$i" ] && printf 'note: a partial copy of %s may be in %s\n' "$d" "$backup/$i" >&2
      fail "cannot move the existing $d aside"
    fi
  fi
  placing="$i"
  mv "$staging/$i" "$d" || fail "cannot install $d"
  swapped+=("$i")   # record before clearing, so a signal in between is covered
  placing=""
done
trap - INT TERM HUP
cleanup_staging

# 4. Prune install backup sets: keep this run's set and the 2 newest others (names
#    <UTC>-<pid> sort by time; uninstall sets and other folders are never touched).
#    A --from-backup run (update.sh --rollback) prunes nothing, so rolling back and
#    forth never deletes an older version.
if [ -z "$from_backup" ] && [ -d "$support/backups" ]; then
  find "$support/backups" -mindepth 1 -maxdepth 1 -type d ! -name "$stamp" -exec basename {} \; \
    | { grep -E '^[0-9]{8}T[0-9]{6}Z-[0-9]{10}$' || true; } \
    | sort -r | tail -n +3 | while IFS= read -r old; do rm -rf "${support:?}/backups/$old"; done
fi

# 5. Record the set this run made in backups/.latest: line 1 is its name, the other
#    lines are all install set names now present (sorted). update.sh --rollback trusts
#    line 1 only while that list still matches, so the rollback source never depends
#    on names sorting in time order (same second and a wrapped pid, clock moved back).
#    Written last, only after a completed swap that made a set.
if [ -d "$backup" ]; then
  m="$support/backups/.latest"
  { { printf '%s\n' "$stamp"
      find "$support/backups" -mindepth 1 -maxdepth 1 -type d -exec basename {} \; \
        | { grep -E '^[0-9]{8}T[0-9]{6}Z-[0-9]{10}$' || true; } | sort
    } > "$m.tmp.$$" && mv -f "$m.tmp.$$" "$m"; } 2>/dev/null \
    || { rm -f "$m.tmp.$$" "$m" 2>/dev/null || true
         info "note: could not write $m; update.sh --rollback will pick the newest set by name"; }
fi

for d in "${dests[@]}"; do info "Installed $d"; done
[ -d "$backup" ] && info "Previous version kept in $backup"
if [ "$resigned" = 1 ]; then
  info "Local ad-hoc signature (not Developer ID, not notarized): runs on this Mac."
else
  info "Bundles kept their own signature."
fi
info "Restart your DAW and rescan plug-ins."
