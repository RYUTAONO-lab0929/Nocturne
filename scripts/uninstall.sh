#!/usr/bin/env bash
# Remove Nocturne from the current user's Library (no sudo). NOC-REL-001.
#
#   scripts/uninstall.sh
#
# The installed bundles are moved into a backup set
# (~/Library/Application Support/Nocturne/backups/<time>/), not deleted, so the
# step can be undone by moving them back (install.sh never prunes these sets).
# User presets and settings are kept.
# Running it again when nothing is installed is not an error.
source "$(dirname "$0")/lib.sh"
case "${1:-}" in -h|--help) sed -n '2,9p' "$0"; exit 0 ;; "") ;; *) die "unknown option '$1'" ;; esac

[ "$(id -u)" -ne 0 ] || die "do not run as root"
[ -n "${HOME:-}" ] && [ -d "$HOME" ] || die "HOME is not set to an existing directory"

dests=("$HOME/Library/Audio/Plug-Ins/VST3/Nocturne.vst3"
       "$HOME/Library/Audio/Plug-Ins/Components/Nocturne.component"
       "$HOME/Applications/Nocturne.app")
backup="$HOME/Library/Application Support/Nocturne/backups/$(date -u +%Y%m%dT%H%M%SZ)-$(printf '%010d' $$)-uninstall"

moved=0
for i in 0 1 2; do
  d="${dests[$i]}"
  [ -e "$d" ] || [ -L "$d" ] || continue
  mkdir -p "$backup" || die "cannot create $backup"
  mv "$d" "$backup/$i" || die "cannot remove $d (left in place)"
  info "Removed $d"
  moved=$((moved + 1))
done
if [ "$moved" -eq 0 ]; then
  info "Nocturne is not installed; nothing to do"
else
  info "Removed bundles kept in $backup (delete that folder to free the space)"
fi
