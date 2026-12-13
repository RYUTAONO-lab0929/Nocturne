#!/usr/bin/env bash
# Update the installed Nocturne (no sudo). NOC-REL-002.
#
#   scripts/update.sh [--version X.Y.Z]                  verified GitHub release (default: latest)
#   scripts/update.sh --from-source [--version X.Y.Z]    build from git (tag vX.Y.Z, or main)
#   scripts/update.sh --install-hook | --remove-hook     opt-in git post-merge notice
#
# Release mode downloads SHA256SUMS and Nocturne-macOS-arm64-{VST3,AU,Standalone}.zip
# from the release (published releases only; drafts are not visible), then, before
# anything installed is touched: checks every zip's SHA-256 against SHA256SUMS, checks
# each zip holds only Nocturne-<version>-macOS-arm64-<format>/, and checks each bundle:
# arm64-only executable on an arm64 Mac, bundle version = release version, signature
# verifies (`codesign --verify --deep --strict`). Any failure (failed download, missing
# SHA256SUMS or entry, mismatch, wrong arch) aborts with a non-zero exit and changes
# nothing. Only then does scripts/install.sh install the three bundles, transactionally,
# keeping the previous version in ~/Library/Application Support/Nocturne/backups/.
#
# --from-source: refuses a working tree with uncommitted changes, runs
# `git fetch --tags origin`, checks out tag vX.Y.Z (detached) or main (fast-forward
# to origin/main only), builds with scripts/build.sh release and installs that build.
#
# --install-hook adds a git post-merge hook that only prints a reminder to run this
# script (it never downloads or builds by itself). An existing post-merge hook is kept
# as post-merge.nocturne-saved and still runs first. --remove-hook puts it back. Both
# are idempotent.
#
# Signing: releases are ad-hoc signed only, not Developer ID, not notarized; this script
# says so and never changes Gatekeeper. curl does not set the download quarantine
# attribute, so there is none to remove.
# NOCTURNE_UPDATE_URL (tests only): base URL (e.g. file:///dir) holding releases/latest
# (JSON with tag_name) and releases/download/<tag>/<asset> instead of GitHub.
source "$(dirname "$0")/lib.sh"

REPO="RYUTAONO-lab0929/Nocturne"
FORMATS=(VST3 AU Standalone)
BUNDLES=(Nocturne.vst3 Nocturne.component Nocturne.app)
HOOK_MARK="nocturne-update-hook"

usage() { sed -n '2,30p' "$0"; }

# --- git hook -------------------------------------------------------------------
hooks_dir() {
  local d
  d="$(git -C "$NOCTURNE_ROOT" rev-parse --git-path hooks 2>/dev/null)" || die "$NOCTURNE_ROOT is not a git checkout"
  case "$d" in /*) ;; *) d="$NOCTURNE_ROOT/$d" ;; esac
  printf '%s\n' "$d"
}
is_ours() { [ -f "$1" ] && grep -q "$HOOK_MARK" "$1" 2>/dev/null; }

install_hook() {
  local dir hook saved
  dir="$(hooks_dir)"; hook="$dir/post-merge"; saved="$dir/post-merge.nocturne-saved"
  if is_ours "$hook"; then info "Nocturne post-merge hook already installed ($hook)"; return 0; fi
  mkdir -p "$dir" || die "cannot create $dir"
  if [ -e "$hook" ] || [ -L "$hook" ]; then
    [ ! -e "$saved" ] && [ ! -L "$saved" ] \
      || die "$saved already exists; not touching your hooks (move one of them away first)"
    mv "$hook" "$saved" || die "cannot keep your existing hook as $saved"
    info "Your existing post-merge hook is kept as $saved and still runs first"
  fi
  cat > "$hook.tmp.$$" <<'HOOK'
#!/bin/sh
# nocturne-update-hook: installed by scripts/update.sh --install-hook.
# Remove with scripts/update.sh --remove-hook. It only prints a reminder.
status=0
saved="$(dirname "$0")/post-merge.nocturne-saved"
if [ -x "$saved" ]; then "$saved" "$@" || status=$?; fi
echo "Nocturne: sources updated. To update the installed plug-in, run scripts/update.sh (verified release) or scripts/update.sh --from-source."
exit $status
HOOK
  if ! { chmod +x "$hook.tmp.$$" && mv "$hook.tmp.$$" "$hook"; }; then
    rm -f "$hook.tmp.$$"
    if [ -e "$saved" ] || [ -L "$saved" ]; then mv "$saved" "$hook"; fi
    die "cannot write $hook (your hooks were left as they were)"
  fi
  info "Installed post-merge hook $hook (prints a reminder after git pull/merge)"
}

remove_hook() {
  local dir hook saved
  dir="$(hooks_dir)"; hook="$dir/post-merge"; saved="$dir/post-merge.nocturne-saved"
  if ! is_ours "$hook"; then
    if [ -e "$hook" ] || [ -L "$hook" ]; then
      info "$hook was not installed by update.sh; left alone"
    else
      info "No Nocturne post-merge hook installed; nothing to do"
    fi
    return 0
  fi
  rm -f "$hook" || die "cannot remove $hook"
  if [ -e "$saved" ] || [ -L "$saved" ]; then
    mv "$saved" "$hook" || die "cannot restore your hook from $saved"
    info "Removed the Nocturne hook; your previous post-merge hook is back"
  else
    info "Removed the Nocturne post-merge hook"
  fi
}

# --- from source -----------------------------------------------------------------
from_source() { # version (may be empty)
  local g=(git -C "$NOCTURNE_ROOT")
  "${g[@]}" rev-parse --git-dir >/dev/null 2>&1 || die "$NOCTURNE_ROOT is not a git checkout"
  [ -z "$("${g[@]}" status --porcelain --untracked-files=no)" ] \
    || die "uncommitted changes in $NOCTURNE_ROOT; commit or stash them first (nothing was changed)"
  info "Fetching from origin"
  "${g[@]}" fetch --tags origin || die "git fetch failed; nothing was changed"
  if [ -n "$1" ]; then
    "${g[@]}" rev-parse -q --verify "refs/tags/v$1^{commit}" >/dev/null || die "no tag v$1 in origin; nothing was changed"
    "${g[@]}" checkout -q --detach "v$1" || die "cannot check out v$1"
    info "Checked out v$1 (detached HEAD; 'git checkout main' goes back)"
  else
    "${g[@]}" checkout -q main || die "cannot check out main"
    "${g[@]}" merge -q --ff-only origin/main || die "main has local commits not on origin/main; not merging (nothing installed)"
    info "Checked out main at $("${g[@]}" rev-parse --short HEAD)"
  fi
  "$NOCTURNE_ROOT/scripts/build.sh" release || die "build failed; the installed version was not changed (the checkout stays at $("${g[@]}" rev-parse --short HEAD))"
  "$NOCTURNE_ROOT/scripts/install.sh" || die "install failed (see above)"
  info "Local build: ad-hoc signed on this Mac, not Developer ID, not notarized."
}

# --- release ---------------------------------------------------------------------
from_release() { # version (may be empty = latest)
  local api dl protos tag ver work i f b z
  for t in curl shasum plutil lipo codesign ditto zipinfo; do need "$t" "It ships with macOS / the Xcode command line tools."; done
  local machine; machine="$(uname -m)"
  [ "$machine" = arm64 ] || die "this Mac reports '$machine'; Nocturne releases are arm64 only (Apple silicon, run natively, not under Rosetta)"
  if [ -n "${NOCTURNE_UPDATE_URL:-}" ]; then
    api="$NOCTURNE_UPDATE_URL"; dl="$NOCTURNE_UPDATE_URL/releases/download"; protos="=https,file"
    info "Using test release source $NOCTURNE_UPDATE_URL"
  else
    api="https://api.github.com/repos/$REPO"; dl="https://github.com/$REPO/releases/download"; protos="=https"
  fi
  work="$(mktemp -d "${TMPDIR:-/tmp}/nocturne-update.XXXXXX")" || die "cannot create a temporary folder"
  # shellcheck disable=SC2064   # expand now: $work is local
  trap "rm -rf '$work'" EXIT
  fetch() { # url dest
    curl -fsSL --proto "$protos" --proto-redir "$protos" --retry 2 --connect-timeout 20 -o "$2" "$1"
  }

  if [ -n "$1" ]; then
    tag="v$1"
  else
    fetch "$api/releases/latest" "$work/latest.json" || die "cannot find the latest release ($api/releases/latest); nothing was changed"
    tag="$(plutil -extract tag_name raw -o - "$work/latest.json" 2>/dev/null)" || die "latest release has no tag_name; nothing was changed"
  fi
  [[ "$tag" =~ ^v[0-9]+\.[0-9]+\.[0-9]+([-+][0-9A-Za-z.-]+)?$ ]] || die "unexpected release tag '$tag'; nothing was changed"
  ver="${tag#v}"
  info "Release $tag"

  # 1. Download. SHA256SUMS first: without it nothing can be checked.
  fetch "$dl/$tag/SHA256SUMS" "$work/SHA256SUMS" || die "cannot download SHA256SUMS for $tag (missing checksum file, or the release does not exist); nothing was changed"
  for f in "${FORMATS[@]}"; do
    z="Nocturne-macOS-arm64-$f.zip"
    info "Downloading $z"
    fetch "$dl/$tag/$z" "$work/$z" || die "download of $z failed; nothing was changed"
  done

  # 2. Checksums, all of them, before looking inside any zip.
  for f in "${FORMATS[@]}"; do
    z="Nocturne-macOS-arm64-$f.zip"
    local want got
    want="$(awk -v n="$z" '{f=$2; sub(/^\*/, "", f); if (f == n) print $1}' "$work/SHA256SUMS")"
    [ -n "$want" ] || die "SHA256SUMS has no checksum for $z; refusing to install (nothing was changed)"
    [ "$(printf '%s\n' "$want" | wc -l | tr -d ' ')" = 1 ] && [[ "$want" =~ ^[0-9a-fA-F]{64}$ ]] \
      || die "SHA256SUMS entry for $z is not one SHA-256; refusing to install (nothing was changed)"
    got="$(shasum -a 256 "$work/$z" | awk '{print $1}')"
    [ "$(tr 'A-F' 'a-f' <<<"$want")" = "$got" ] \
      || die "CHECKSUM MISMATCH for $z (expected $want, got $got); the download is damaged or was altered. Nothing was changed"
    info "SHA-256 ok: $z"
  done

  # 3. Contents: layout, architecture, version, signature.
  mkdir -p "$work/layout"
  for i in 0 1 2; do
    f="${FORMATS[$i]}"; b="${BUNDLES[$i]}"; z="$work/Nocturne-macOS-arm64-$f.zip"
    local top="Nocturne-$ver-macOS-arm64-$f" listing exe archs bv
    listing="$(zipinfo -1 "$z" 2>/dev/null)" || die "$f: not a readable zip; nothing was changed"
    [ -z "$(grep -v "^$top/" <<<"$listing")" ] && ! grep -Eq '(^|/)\.\.(/|$)' <<<"$listing" \
      || die "$f: zip holds files outside $top/; refusing (nothing was changed)"
    mkdir -p "$work/x$i"
    ditto -x -k "$z" "$work/x$i" || die "$f: cannot extract; nothing was changed"
    [ -d "$work/x$i/$top/$b" ] || die "$f: $top/$b missing from the zip; nothing was changed"
    exe="$work/x$i/$top/$b/Contents/MacOS/Nocturne"
    [ -f "$exe" ] || die "$f: no executable in $b; nothing was changed"
    archs="$(lipo -archs "$exe" 2>/dev/null || true)"
    [ "$archs" = "$machine" ] \
      || die "ARCHITECTURE MISMATCH: $f executable is '${archs:-unknown}', this Mac needs '$machine' only; nothing was changed"
    bv="$(plutil -extract CFBundleShortVersionString raw -o - "$work/x$i/$top/$b/Contents/Info.plist" 2>/dev/null)" || bv="(none)"
    [ "$bv" = "$ver" ] || die "$f: bundle version $bv is not the release version $ver; nothing was changed"
    codesign --verify --deep --strict "$work/x$i/$top/$b" 2>/dev/null \
      || die "$f: code signature does not verify (altered after signing?); nothing was changed"
    mkdir -p "$work/layout/$f"
    mv "$work/x$i/$top/$b" "$work/layout/$f/$b" || die "cannot stage $f"
  done
  info "All checks passed for $tag (checksums, arm64, version $ver, signatures verify)"
  local sig; sig="$(codesign -dv "$work/layout/VST3/Nocturne.vst3" 2>&1 || true)"   # captured: grep -q in a pipe trips pipefail
  if grep -qx "Signature=adhoc" <<<"$sig"; then
    info "This release is ad-hoc signed only: not Developer ID signed, not notarized."
  else
    info "This release carries a non-ad-hoc signature; update.sh does not check notarization."
  fi

  # 4. Install (transactional; the previous version goes to the backup set).
  "$NOCTURNE_ROOT/scripts/install.sh" --from "$work/layout" || die "install failed (see above)"
  info "Updated to Nocturne $ver. To go back, see 'Updating' in docs/release/PACKAGING.md."
}

main() {
  local version="" mode=release hook=""
  while [ $# -gt 0 ]; do
    case "$1" in
      --version) [ $# -ge 2 ] || die "--version needs a value"; version="${2#v}"; shift 2 ;;
      --from-source) mode=source; shift ;;
      --install-hook) [ -z "$hook" ] || die "use only one of --install-hook / --remove-hook"; hook=install; shift ;;
      --remove-hook)  [ -z "$hook" ] || die "use only one of --install-hook / --remove-hook"; hook=remove; shift ;;
      -h|--help) usage; exit 0 ;;
      *) die "unknown option '$1' (see --help)" ;;
    esac
  done
  if [ -n "$version" ]; then
    [[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+([-+][0-9A-Za-z.-]+)?$ ]] || die "bad version '$version' (expected X.Y.Z)"
  fi
  if [ -n "$hook" ]; then
    [ "$mode" = release ] && [ -z "$version" ] || die "--install-hook / --remove-hook take no other options"
    "${hook}_hook"; return
  fi
  [ "$(id -u)" -ne 0 ] || die "do not run as root: Nocturne installs into your own Library only"
  [ -n "${HOME:-}" ] && [ -d "$HOME" ] || die "HOME is not set to an existing directory"
  if [ "$mode" = source ]; then from_source "$version"; else from_release "$version"; fi
}

# Everything runs from main(): bash has read the whole function before it starts, so a
# --from-source checkout that changes this file cannot affect the running update.
main "$@"; exit $?
