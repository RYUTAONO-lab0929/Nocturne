#!/usr/bin/env bash
# Update the installed Nocturne (no sudo). NOC-REL-002.
#
#   scripts/update.sh [--version X.Y.Z] [--force]        verified GitHub release (default: latest)
#   scripts/update.sh --from-source [--version X.Y.Z]    build from git (tag vX.Y.Z, or main)
#   scripts/update.sh --rollback [--force]               restore the last install backup set
#   scripts/update.sh --install-hook | --remove-hook     opt-in git post-merge notice
#                     [--force-shared-hooks]             (allow a hooks folder outside this repo)
#
# Release mode first compares versions: if VST3, AU and app are all installed with the
# release's version (CFBundleShortVersionString, exact string match), it says so, exits
# 0 and changes nothing (no download). --force reinstalls anyway.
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
# SHA256SUMS comes from the same release as the zips, so it detects damaged downloads,
# not a release whose assets were replaced: authenticity rests on HTTPS and GitHub.
#
# --rollback puts back the bundles that the last install/update replaced: the install
# backup set made last, as recorded in backups/.latest by install.sh (used only while
# the list of install sets recorded there still matches; else, or with no record, the
# newest set by name, i.e. UTC time; uninstall sets are skipped). It must hold all
# three slots as real folders (a symlink is refused). It runs scripts/install.sh
# --no-resign --from-backup <set>: copied to staging, signatures verified (never
# re-signed), swapped in as one transaction, and the bundles it replaces go to a new
# backup set, so a second --rollback undoes the first; it never prunes. No backup set:
# error, nothing changed. A set holding the installed version is refused unless --force.
#
# --from-source: refuses a working tree with uncommitted changes, runs
# `git fetch --tags origin`, checks out tag vX.Y.Z (detached) or main (fast-forward
# to origin/main only), updates the submodules (JUCE, Catch2) to that commit's pins,
# builds with scripts/build.sh release and installs that build. On a failure after the
# checkout it prints the command that returns to the previous commit.
#
# --install-hook adds a git post-merge hook that only prints a reminder to run this
# script (it never downloads or builds by itself). An existing post-merge hook is kept
# as post-merge.nocturne-saved and still runs first. --remove-hook puts it back. Both
# are idempotent. A hooks folder outside this repository's git directory (a global
# core.hooksPath shared by all your repos) is refused unless --force-shared-hooks.
#
# Signing: releases are ad-hoc signed only, not Developer ID, not notarized; this script
# says so and never changes Gatekeeper. curl does not set the download quarantine
# attribute, so there is none to remove.
# NOCTURNE_UPDATE_URL (tests only, needs NOCTURNE_TESTING=1): base URL (file:// or
# https://) holding releases/latest (JSON with tag_name) and
# releases/download/<tag>/<asset> instead of GitHub.
source "$(dirname "$0")/lib.sh"

REPO="RYUTAONO-lab0929/Nocturne"
FORMATS=(VST3 AU Standalone)
BUNDLES=(Nocturne.vst3 Nocturne.component Nocturne.app)
HOOK_MARK="nocturne-update-hook"

usage() { sed -n '2,53p' "$0"; }

# --- git hook -------------------------------------------------------------------
canon() { # path (may not exist yet): absolute, symlinks of the existing part resolved
  # The part that does not exist yet is kept as written, so it must not climb with "..".
  local p="$1" rest="" part
  while [ ! -d "$p" ]; do
    part="$(basename "$p")"
    case "$part" in ..|.) die "hooks path $1 has '$part' in a part that does not exist yet; refusing (nothing was changed)" ;; esac
    rest="/$part$rest"; p="$(dirname "$p")"
  done
  printf '%s%s\n' "$(cd "$p" && pwd -P)" "$rest"
}
hooks_dir() { # sets HOOKS_DIR; refuses a folder outside this repository's git directory
  local d common
  d="$(git -C "$NOCTURNE_ROOT" rev-parse --git-path hooks 2>/dev/null)" \
    && common="$(git -C "$NOCTURNE_ROOT" rev-parse --git-common-dir 2>/dev/null)" \
    || die "$NOCTURNE_ROOT is not a git checkout"
  case "$d" in /*) ;; *) d="$NOCTURNE_ROOT/$d" ;; esac
  case "$common" in /*) ;; *) common="$NOCTURNE_ROOT/$common" ;; esac
  d="$(canon "$d")" || exit 1; common="$(canon "$common")" || exit 1
  case "$d/" in
    "$common"/*) ;;
    *) [ "$FORCE_SHARED" = 1 ] \
         || die "the hooks folder $d is outside this repository ($common), e.g. a global core.hooksPath shared by other repos; nothing was changed. Pass --force-shared-hooks to use it anyway" ;;
  esac
  HOOKS_DIR="$d"
}
is_ours() { [ -f "$1" ] && grep -q "$HOOK_MARK" "$1" 2>/dev/null; }

install_hook() {
  local dir hook saved
  hooks_dir; dir="$HOOKS_DIR"; hook="$dir/post-merge"; saved="$dir/post-merge.nocturne-saved"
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
  hooks_dir; dir="$HOOKS_DIR"; hook="$dir/post-merge"; saved="$dir/post-merge.nocturne-saved"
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
  local g=(git -C "$NOCTURNE_ROOT") orig drift
  "${g[@]}" rev-parse --git-dir >/dev/null 2>&1 || die "$NOCTURNE_ROOT is not a git checkout"
  [ -z "$("${g[@]}" status --porcelain --untracked-files=no)" ] \
    || die "uncommitted changes in $NOCTURNE_ROOT; commit or stash them first (nothing was changed)"
  # Where to go back to: the branch name, or the commit when HEAD is detached.
  orig="$("${g[@]}" symbolic-ref -q --short HEAD || "${g[@]}" rev-parse HEAD)"
  back() { # message: fail after the checkout moved, saying how to return
    die "$1; the installed version was not changed. The checkout is now at $("${g[@]}" rev-parse --short HEAD); to go back: git checkout $orig && git submodule update --init --depth 1"
  }
  info "Fetching from origin"
  "${g[@]}" fetch --tags origin || die "git fetch failed; nothing was changed"
  if [ -n "$1" ]; then
    "${g[@]}" rev-parse -q --verify "refs/tags/v$1^{commit}" >/dev/null \
      || die "no tag v$1 here, even after fetching from origin; nothing was changed"
    "${g[@]}" checkout -q --detach "v$1" || back "cannot check out v$1"
    info "Checked out v$1 (detached HEAD; 'git checkout $orig' goes back)"
  else
    "${g[@]}" checkout -q main || back "cannot check out main"
    "${g[@]}" merge -q --ff-only origin/main || back "main has local commits not on origin/main; not merging"
    info "Checked out main at $("${g[@]}" rev-parse --short HEAD)"
  fi
  # The checkout may move the pinned JUCE/Catch2 commits: fetch exactly those pins
  # (as scripts/bootstrap.sh does), then make sure nothing is left out of step.
  info "Updating submodules to the pinned commits"
  "${g[@]}" submodule update --init --depth 1 || back "git submodule update failed"
  # Not --recursive, like the update above and scripts/bootstrap.sh.
  drift="$("${g[@]}" submodule status | grep -v '^ ' || true)"
  [ -z "$drift" ] || back "submodules do not match the pinned commits (${drift//$'\n'/; }). A submodule set to 'update = none' or changed by hand is not updated by this script; run 'git submodule update --init --checkout <path>' or fix it yourself, then retry"
  "$NOCTURNE_ROOT/scripts/build.sh" release || back "build failed"
  "$NOCTURNE_ROOT/scripts/install.sh" || back "install failed (see above)"
  info "Local build: ad-hoc signed on this Mac, not Developer ID, not notarized."
}

# --- installed version / rollback --------------------------------------------------
installed_version() { # the version all three installed bundles share, or nothing
  local d v first=""
  for d in "$HOME/Library/Audio/Plug-Ins/VST3/Nocturne.vst3" \
           "$HOME/Library/Audio/Plug-Ins/Components/Nocturne.component" \
           "$HOME/Applications/Nocturne.app"; do
    v="$(plutil -extract CFBundleShortVersionString raw -o - "$d/Contents/Info.plist" 2>/dev/null)" || return 0
    [ -n "$v" ] || return 0
    if [ -z "$first" ]; then first="$v"; elif [ "$v" != "$first" ]; then return 0; fi
  done
  printf '%s\n' "$first"
}

SET_RE='^[0-9]{8}T[0-9]{6}Z-[0-9]{10}$'   # install.sh's <UTC>-<pid> backup set names
install_sets() { # backups dir: install set names, sorted (oldest first)
  [ -d "$1" ] || return 0
  find "$1" -mindepth 1 -maxdepth 1 -type d -exec basename {} \; | grep -E "$SET_RE" | sort || true
}

recorded_set() { # backups dir: the set install.sh recorded as made last, if still valid
  # backups/.latest: line 1 = that set, then all install set names when it was written.
  # Names alone cannot order sets made in the same second (the pid may have wrapped) or
  # after the clock moved back; the record can. It is trusted only while the recorded
  # list matches the sets now present: a set made or removed without updating it (an
  # older install.sh, e.g. from an old tag via --from-source, or by hand) voids it.
  local m="$1/.latest" s
  [ -f "$m" ] && [ ! -L "$m" ] || return 0
  s="$(head -n 1 "$m" 2>/dev/null)" || return 0
  [[ "$s" =~ $SET_RE ]] && [ -d "$1/$s" ] && [ ! -L "$1/$s" ] || return 0
  [ "$(tail -n +2 "$m" 2>/dev/null)" = "$(install_sets "$1")" ] || return 0
  printf '%s\n' "$s"
}

rollback() {
  need plutil "It ships with macOS."
  local bk="$HOME/Library/Application Support/Nocturne/backups" set before after i v vs="" first="" same=1 cur missing="" links=""
  set="$(recorded_set "$bk")"
  if [ -z "$set" ]; then
    if [ -e "$bk/.latest" ] || [ -L "$bk/.latest" ]; then
      info "$bk/.latest does not match the backup sets there (a set was made or removed without it); using the newest set by name"
    fi
    set="$(install_sets "$bk" | tail -n 1)"
  fi
  [ -n "$set" ] || die "no backup to roll back to: there is no install backup set in $bk (install.sh and update.sh make one when they replace an installed version; uninstall sets are not used). Nothing was changed"
  for i in 0 1 2; do
    if [ -L "$bk/$set/$i" ]; then links="$links $i (${FORMATS[$i]})"
    elif [ ! -d "$bk/$set/$i" ]; then missing="$missing $i (${FORMATS[$i]})"; fi
  done
  [ -z "$links" ] || die "the last backup set $bk/$set holds a symbolic link instead of a bundle in slot$links (a symlinked install was backed up as the link); it would restore whatever the link points to now, so it is refused. Nothing was changed; restore by hand (see 'Updating' in docs/release/PACKAGING.md)"
  [ -z "$missing" ] || die "the last backup set $bk/$set is incomplete (missing slot$missing), so it cannot be restored as a whole. Nothing was changed; move the slots it has back by hand (see 'Updating' in docs/release/PACKAGING.md)"
  cur="$(installed_version)"
  for i in 0 1 2; do
    v="$(plutil -extract CFBundleShortVersionString raw -o - "$bk/$set/$i/Contents/Info.plist" 2>/dev/null)" || v="unknown"
    vs="$vs${vs:+/}$v"
    [ -n "$first" ] || first="$v"
    [ "$v" = "$first" ] || same=0
  done
  [ "$same" = 1 ] && v="$first" || v="mixed ($vs)"
  if [ "$same" = 1 ] && [ -n "$cur" ] && [ "$v" = "$cur" ]; then
    [ "$FORCE" = 1 ] || die "the last backup set $bk/$set holds Nocturne $v, the version already installed (e.g. after a reinstall or --force), so --rollback would not change the version. Nothing was changed. To go to an older version use --version <old>, or restore an older set by hand (see 'Updating' in docs/release/PACKAGING.md); --rollback --force restores this set anyway"
    info "The last backup set holds the installed version $v; restoring it anyway (--force)"
  fi
  info "Rolling back to Nocturne $v from $bk/$set (installed now: ${cur:-none, or not one version})"
  before="$(install_sets "$bk")"
  # install.sh copies the set to staging before anything is swapped, verifies the
  # signatures without re-signing, keeps what it replaces in a new backup set, and does
  # not prune on --from-backup runs.
  "$NOCTURNE_ROOT/scripts/install.sh" --no-resign --from-backup "$bk/$set" || die "rollback failed (see above)"
  # The new set is the one that was not there before (names within one second sort by
  # pid, which is not time order).
  after="$(comm -13 <(printf '%s\n' "$before") <(install_sets "$bk") | grep -v '^$' || true)"
  if [ -n "$after" ]; then
    info "Rolled back to Nocturne $v. The version it replaced is in $bk/$after; run --rollback again to return to it."
  else
    info "Rolled back to Nocturne $v (nothing was installed before, so no new backup set was made)."
  fi
}

# --- release ---------------------------------------------------------------------
from_release() { # version (may be empty = latest)
  local api dl protos tag ver work i f b z
  for t in curl shasum plutil lipo codesign ditto zipinfo; do need "$t" "It ships with macOS / the Xcode command line tools."; done
  local machine; machine="$(uname -m)"
  [ "$machine" = arm64 ] || die "this Mac reports '$machine'; Nocturne releases are arm64 only (Apple silicon, run natively, not under Rosetta)"
  # Only HTTPS, also after redirects (GitHub sends release assets to its CDN);
  # file:// is added for the test-only release source.
  protos="=https"
  api="https://api.github.com/repos/$REPO"; dl="https://github.com/$REPO/releases/download"
  if [ -n "${NOCTURNE_UPDATE_URL:-}" ]; then
    [ "${NOCTURNE_TESTING:-}" = 1 ] \
      || die "NOCTURNE_UPDATE_URL is set, but it is for tests only (needs NOCTURNE_TESTING=1); unset it to update from GitHub"
    api="$NOCTURNE_UPDATE_URL"; dl="$NOCTURNE_UPDATE_URL/releases/download"; protos="$protos,file"
    printf '\033[31mWARNING:\033[0m TEST MODE: using release source %s instead of GitHub\n' "$NOCTURNE_UPDATE_URL" >&2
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
  local cur; cur="$(installed_version)"
  if [ "$cur" = "$ver" ]; then
    if [ "$FORCE" = 0 ]; then
      info "Nocturne $ver is already installed (VST3, AU and app); nothing to do. Use --force to reinstall it."
      return 0
    fi
    info "Nocturne $ver is already installed; reinstalling it (--force)"
  fi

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
      || die "CHECKSUM MISMATCH for $z (expected $want, got $got): the download is incomplete or corrupted, or the release changed while downloading. Nothing was changed"
    info "SHA-256 ok: $z"
  done

  # 3. Contents: layout, architecture, version, signature.
  mkdir -p "$work/layout"
  for i in 0 1 2; do
    f="${FORMATS[$i]}"; b="${BUNDLES[$i]}"; z="$work/Nocturne-macOS-arm64-$f.zip"
    local top="Nocturne-$ver-macOS-arm64-$f" listing exe archs bv
    listing="$(zipinfo -1 "$z" 2>/dev/null)" || die "$f: not a readable zip; nothing was changed"
    # Prefix test (no regex built from the version), and no ".." path components.
    [ -z "$(awk -v p="$top/" 'index($0, p) != 1' <<<"$listing")" ] && ! grep -Eq '(^|/)\.\.(/|$)' <<<"$listing" \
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
  # --no-resign: a downloaded bundle is installed with its own signature or not at all.
  "$NOCTURNE_ROOT/scripts/install.sh" --no-resign --from "$work/layout" || die "install failed (see above)"
  info "Updated to Nocturne $ver. To go back: scripts/update.sh --rollback"
}

main() {
  local version="" mode=release hook=""
  FORCE_SHARED=0; FORCE=0
  while [ $# -gt 0 ]; do
    case "$1" in
      --version) [ $# -ge 2 ] || die "--version needs a value"; version="${2#v}"; shift 2 ;;
      --from-source) [ "$mode" = release ] || die "use only one of --from-source / --rollback"; mode=source; shift ;;
      --rollback) [ "$mode" = release ] || die "use only one of --from-source / --rollback"; mode=rollback; shift ;;
      --force) FORCE=1; shift ;;
      --force-shared-hooks) FORCE_SHARED=1; shift ;;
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
    [ "$mode" = release ] && [ -z "$version" ] && [ "$FORCE" = 0 ] || die "--install-hook / --remove-hook take no other options"
    "${hook}_hook"; return
  fi
  [ "$FORCE_SHARED" = 0 ] || die "--force-shared-hooks goes with --install-hook / --remove-hook only"
  [ "$FORCE" = 0 ] || [ "$mode" != source ] || die "--force goes with release mode or --rollback only (not --from-source)"
  [ "$mode" != rollback ] || [ -z "$version" ] || die "--rollback takes no --version: it restores the last backup set"
  [ "$(id -u)" -ne 0 ] || die "do not run as root: Nocturne installs into your own Library only"
  [ -n "${HOME:-}" ] && [ -d "$HOME" ] || die "HOME is not set to an existing directory"
  case "$mode" in
    source) from_source "$version" ;;
    rollback) rollback ;;
    *) from_release "$version" ;;
  esac
}

# Everything runs from main(): bash has read the whole function before it starts, so a
# --from-source checkout that changes this file cannot affect the running update.
main "$@"; exit $?
