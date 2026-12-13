#!/usr/bin/env bash
# Tests for scripts/update.sh (NOC-REL-002).
# No network: releases are fake folders built with scripts/package.sh from small signed
# fake bundles and served through file:// URLs (NOCTURNE_UPDATE_URL, test-only).
# Runs against a temporary HOME only; never touches the real user Library or this
# checkout's git hooks (hook and --from-source cases use scratch git repositories).
#   tests/scripts/test_update.sh
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/nocturne-update-test.XXXXXX")"
trap 'chmod -R u+w "$WORK" 2>/dev/null; rm -rf "$WORK"' EXIT
fails=0; checks=0
ok() { checks=$((checks + 1)); if eval "$1"; then :; else fails=$((fails + 1)); printf 'FAIL: %s  [%s]\n' "$2" "$1"; fi; }
source "$ROOT/tests/scripts/fake_bundles.sh"   # make_bundle, make_artefacts
says() { grep -q "$1" "$WORK/out"; }

H="$WORK/home"; mkdir -p "$H"
T="$WORK/tmp"; mkdir -p "$T"   # TMPDIR for update.sh: must be empty again after every run
VST="$H/Library/Audio/Plug-Ins/VST3/Nocturne.vst3"
AU="$H/Library/Audio/Plug-Ins/Components/Nocturne.component"
APP="$H/Applications/Nocturne.app"
BK="$H/Library/Application Support/Nocturne/backups"
mkdir -p "$H/Library/Audio/Presets/Nocturne"; echo mine > "$H/Library/Audio/Presets/Nocturne/My Patch.nocturne"
userdata() { [ "$(cat "$H/Library/Audio/Presets/Nocturne/My Patch.nocturne")" = mine ]; }

# Fake releases: <root>/releases/latest (JSON) and <root>/releases/download/<tag>/<assets>.
make_release() { # root version marker [arch]
  local a="$WORK/art-$3"
  FAKE_VERSION="$2" make_artefacts "$a" "${4:-arm64}" "$3"
  mkdir -p "$1/releases/download"
  "$ROOT/scripts/package.sh" --from "$a" --out "$1/releases/download/v$2" --version "$2" >"$WORK/pkg.log" 2>&1 \
    || { cat "$WORK/pkg.log"; echo "test setup: packaging failed"; exit 2; }
  rm -rf "$a"
}
set_latest() { printf '{"tag_name": "v%s", "draft": false}\n' "$2" > "$1/releases/latest"; }
REL="$WORK/rel"
make_release "$REL" 0.1.0 r010
make_release "$REL" 0.2.0 r020
set_latest "$REL" 0.2.0

upd() { # root args...: run update.sh against a fake release root
  local r="$1"; shift
  HOME="$H" TMPDIR="$T" NOCTURNE_UPDATE_URL="file://$r" "$ROOT/scripts/update.sh" "$@" >"$WORK/out" 2>&1
}
marker() { cat "$1/Contents/Resources/marker.txt" 2>/dev/null; }
installed() { # marker: all three bundles carry it and verify
  [ "$(marker "$VST")" = "$1" ] && [ "$(marker "$AU")" = "$1" ] && [ "$(marker "$APP")" = "$1" ] \
    && codesign --verify --deep --strict "$VST" 2>/dev/null && codesign --verify --deep --strict "$AU" 2>/dev/null \
    && codesign --verify --deep --strict "$APP" 2>/dev/null
}
clean() { [ -z "$(ls -A "$T")" ] && ! ls -d "$H/Library/Application Support/Nocturne"/staging-* >/dev/null 2>&1; }
sets() { ls -1 "$BK" 2>/dev/null | wc -l | tr -d ' '; }
VER="0.2.0"
# A copy of the good release root to tamper with (same tag v0.2.0).
variant() { rm -rf "${WORK:?}/var"; cp -R "$REL" "$WORK/var"; V="$WORK/var/releases/download/v0.2.0"; }
resum() { # rewrite SHA256SUMS for the files it lists
  (cd "$V" && awk '{print $2}' SHA256SUMS | sed 's/^\*//' | while IFS= read -r n; do shasum -a 256 "$n"; done > SHA256SUMS.new && mv SHA256SUMS.new SHA256SUMS)
}
replace_bundle() { # format bundle arch: rebuild one zip with another binary, checksums updated
  local top="Nocturne-$VER-macOS-arm64-$1" x="$WORK/x"
  rm -rf "$x"; mkdir -p "$x"; ditto -x -k "$V/Nocturne-macOS-arm64-$1.zip" "$x"
  rm -rf "${x:?}/$top/$2"; FAKE_VERSION="$VER" make_bundle "$x/$top/$2" "$3" r020 BNDL
  rm -f "$V/Nocturne-macOS-arm64-$1.zip"; ditto -c -k --norsrc --keepParent "$x/$top" "$V/Nocturne-macOS-arm64-$1.zip"
  resum
}
back_to_010() { upd "$REL" --version 0.1.0 && installed r010; }

# 1. --version selection and a good update.
ok 'upd "$REL" --version 0.1.0' "update --version 0.1.0 succeeds (fresh install)"
ok 'installed r010' "0.1.0 installed and verifies"
ok 'says "Release v0.1.0" && ! says "Release v0.2.0"' "--version picks that release, not the latest"
ok 'clean' "no temporary files or staging left"
ok 'upd "$REL"' "update to latest succeeds"
ok 'installed r020' "latest (0.2.0) installed"
ok 'says "Release v0.2.0" && says "SHA-256 ok: Nocturne-macOS-arm64-AU.zip"' "latest resolved via releases/latest and checksums reported"
ok 'says "ad-hoc signed only: not Developer ID signed, not notarized" && ! grep -i notariz "$WORK/out" | grep -vqi "not notarized"' "signing status stated honestly"
ok '[ "$(sets)" = 1 ] && [ "$(marker "$BK/$(ls "$BK" | head -1)/0")" = r010 ]' "previous version kept in a backup set (rollback possible)"
ok 'says "Previous version kept in"' "backup location reported"
ok 'clean && userdata' "clean afterwards, presets untouched"
ok 'upd "$REL" --version v0.1.0 && installed r010' "--version accepts a leading v"
ok '! upd "$REL" --version 9.9.9 && says "cannot download SHA256SUMS" && installed r010' "unknown version fails and changes nothing"
ok '! xattr "$VST" 2>/dev/null | grep -q com.apple.quarantine' "no quarantine attribute on installed bundles"

# 2. Checksum mismatch (acceptance criterion): abort, old install intact.
variant; printf 'x' >> "$V/Nocturne-macOS-arm64-AU.zip"
ok '! upd "$WORK/var"' "checksum mismatch aborts with a non-zero exit"
ok 'says "CHECKSUM MISMATCH for Nocturne-macOS-arm64-AU.zip"' "checksum mismatch explained"
ok 'installed r010 && [ "$(sets)" -le 3 ] && clean && userdata' "checksum mismatch: old install intact, nothing left behind"
ok '! says "Installed "' "checksum mismatch: install.sh never ran"
variant; awk 'NR == 1 {$1 = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"} {print}' "$V/SHA256SUMS" > "$V/s" && mv "$V/s" "$V/SHA256SUMS"   # first zip's hash altered
ok '! upd "$WORK/var" && says "CHECKSUM MISMATCH" && installed r010 && clean' "altered SHA256SUMS entry aborts, old install intact"

# 3. Missing checksum file / entry / malformed entry.
variant; rm "$V/SHA256SUMS"
ok '! upd "$WORK/var" && says "missing checksum file" && installed r010 && clean' "missing SHA256SUMS aborts, old install intact"
variant; grep -v "Standalone.zip" "$V/SHA256SUMS" > "$V/s" && mv "$V/s" "$V/SHA256SUMS"
ok '! upd "$WORK/var" && says "no checksum for Nocturne-macOS-arm64-Standalone.zip" && installed r010 && clean' "zip without a checksum entry aborts"
variant; grep "VST3.zip" "$V/SHA256SUMS" >> "$V/SHA256SUMS"
ok '! upd "$WORK/var" && says "not one SHA-256" && installed r010' "duplicate checksum entry aborts"

# 4. Architecture: universal and x86_64 bundles (valid checksums), and a non-arm64 Mac.
variant; replace_bundle AU Nocturne.component "arm64 x86_64"
ok '! upd "$WORK/var" && says "ARCHITECTURE MISMATCH: AU executable is .x86_64 arm64." && installed r010 && clean' "universal binary refused (arm64-only), old install intact"
variant; replace_bundle VST3 Nocturne.vst3 x86_64
ok '! upd "$WORK/var" && says "ARCHITECTURE MISMATCH: VST3" && installed r010 && clean' "x86_64 binary refused, old install intact"
UNAME="$WORK/uname-shim"; mkdir -p "$UNAME"
printf '#!/bin/bash\n[ "$1" = -m ] && { echo x86_64; exit 0; }; exec /usr/bin/uname "$@"\n' > "$UNAME/uname"; chmod +x "$UNAME/uname"
ok '! PATH="$UNAME:$PATH" upd "$REL" && says "Nocturne releases are arm64 only" && installed r010' "non-arm64 Mac (or Rosetta) refused"

# 5. Other content checks.
variant; replace_bundle AU Nocturne.component arm64   # leaves the extracted zip in $WORK/x
x="$WORK/x/Nocturne-$VER-macOS-arm64-AU"; echo extra >> "$x/Nocturne.component/Contents/Resources/marker.txt"
rm -f "$V/Nocturne-macOS-arm64-AU.zip"; ditto -c -k --norsrc --keepParent "$x" "$V/Nocturne-macOS-arm64-AU.zip"; resum
ok '! upd "$WORK/var" && says "AU: code signature does not verify" && installed r010 && clean' "bundle altered after signing refused"
# A v0.3.0 release whose zips are laid out for 0.3.0 but hold 0.2.0 bundles.
variant; set_latest "$WORK/var" 0.3.0; mv "$V" "$WORK/var/releases/download/v0.3.0"; V="$WORK/var/releases/download/v0.3.0"
for f in VST3 AU Standalone; do
  x="$WORK/x"; rm -rf "$x"; mkdir -p "$x"; ditto -x -k "$V/Nocturne-macOS-arm64-$f.zip" "$x"
  mv "$x/Nocturne-$VER-macOS-arm64-$f" "$x/Nocturne-0.3.0-macOS-arm64-$f"
  rm -f "$V/Nocturne-macOS-arm64-$f.zip"; ditto -c -k --norsrc --keepParent "$x/Nocturne-0.3.0-macOS-arm64-$f" "$V/Nocturne-macOS-arm64-$f.zip"
done; resum
ok '! upd "$WORK/var" && says "bundle version 0.2.0 is not the release version 0.3.0" && installed r010' "bundle version must match the release"
variant; x="$WORK/x"; rm -rf "$x"; mkdir -p "$x"; ditto -x -k "$V/Nocturne-macOS-arm64-VST3.zip" "$x"
echo evil > "$x/evil.txt"; rm -f "$V/Nocturne-macOS-arm64-VST3.zip"; (cd "$x" && zip -qr "$V/Nocturne-macOS-arm64-VST3.zip" .); resum
ok '! upd "$WORK/var" && says "zip holds files outside" && installed r010 && clean' "zip with files outside its top folder refused"

# 6. Download failures.
variant; rm "$V/Nocturne-macOS-arm64-Standalone.zip"
ok '! upd "$WORK/var" && says "download of Nocturne-macOS-arm64-Standalone.zip failed" && installed r010 && clean' "missing zip (failed download) aborts, old install intact"
ok '! upd "$WORK/nowhere" && says "cannot find the latest release" && installed r010 && clean' "unreachable release source aborts"
variant; echo '{}' > "$WORK/var/releases/latest"
ok '! upd "$WORK/var" && says "no tag_name" && installed r010' "latest metadata without a tag aborts"
variant; echo '{"tag_name": "v1.0.0/../../x"}' > "$WORK/var/releases/latest"
ok '! upd "$WORK/var" && says "unexpected release tag" && installed r010' "malformed tag refused"

# 7. Argument errors (nothing changes, no network needed).
arg() { HOME="$H" TMPDIR="$T" NOCTURNE_UPDATE_URL="file://$WORK/nowhere" "$ROOT/scripts/update.sh" "$@" >"$WORK/out" 2>&1; }
ok '! arg --bogus && says "unknown option"' "unknown option rejected"
ok '! arg --version && says "needs a value"' "--version without a value rejected"
ok '! arg --version 1.2 && says "bad version"' "malformed version rejected"
ok '! arg --version "1.2.3;rm" && says "bad version"' "version with shell characters rejected"
ok '! arg --install-hook --remove-hook && says "only one of"' "both hook options rejected"
ok '! arg --install-hook --from-source && says "take no other options"' "hook option with --from-source rejected"
ok '! arg --remove-hook --version 1.2.3 && says "take no other options"' "hook option with --version rejected"
ok 'arg --help && says "from-source" && says "install-hook"' "--help documents the modes"
ROOTSHIM="$WORK/rootshim"; mkdir -p "$ROOTSHIM"
printf '#!/bin/bash\n[ "$1" = "-u" ] && { echo 0; exit 0; }; exec /usr/bin/id "$@"\n' > "$ROOTSHIM/id"; chmod +x "$ROOTSHIM/id"
ok '! PATH="$ROOTSHIM:$PATH" upd "$REL" && says "do not run as root"' "refuses root"
ok 'installed r010 && clean' "argument errors changed nothing"

# 8. Scratch git checkouts: an "origin" with tag v0.3.0 and a newer main, a clone of
#    it holding the scripts under test and a stub build.sh (no JUCE build).
export REAL_ROOT="$ROOT"
SEED="$WORK/seed"; ORIGIN="$WORK/origin.git"; U="$WORK/user"
mkdir -p "$SEED/scripts"; cp "$ROOT"/scripts/{lib.sh,install.sh,update.sh} "$SEED/scripts/"
cat > "$SEED/scripts/build.sh" <<'SH'
#!/usr/bin/env bash
# Stub for tests: makes signed fake bundles named after VERSION.
set -e
[ -z "${STUB_BUILD_FAIL:-}" ] || { echo "stub build failed" >&2; exit 1; }
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; WORK="$ROOT/build/tmp"; mkdir -p "$WORK"
v="$(cat "$ROOT/VERSION")"
source "$REAL_ROOT/tests/scripts/fake_bundles.sh"
FAKE_VERSION="$v" make_artefacts "$ROOT/build/release/Nocturne_artefacts/Release" arm64 "src-$v"
echo "$1" > "$ROOT/build/preset"
SH
chmod +x "$SEED/scripts/build.sh"
echo build/ > "$SEED/.gitignore"; echo 0.3.0 > "$SEED/VERSION"
g() { git -c user.name=t -c user.email=t@example.invalid -c init.defaultBranch=main -c advice.detachedHead=false "$@" >/dev/null 2>&1; }
g -C "$SEED" init && g -C "$SEED" add -A && g -C "$SEED" commit -m one && g -C "$SEED" tag v0.3.0
g init --bare "$ORIGIN" && g -C "$SEED" push "$ORIGIN" main --tags
g clone "$ORIGIN" "$U"
echo 0.4.0 > "$SEED/VERSION"; g -C "$SEED" commit -am two; g -C "$SEED" push "$ORIGIN" main   # origin moves on after the clone
src() { HOME="$H" TMPDIR="$T" "$U/scripts/update.sh" "$@" >"$WORK/out" 2>&1; }

ok 'src --from-source --version 0.3.0' "--from-source --version 0.3.0 succeeds"
ok 'installed src-0.3.0 && [ "$(cat "$U/build/preset")" = release ]' "tag v0.3.0 built (release preset) and installed"
ok '[ "$(git -C "$U" rev-parse HEAD)" = "$(git -C "$U" rev-parse "v0.3.0^{commit}")" ]' "tag checked out"
ok 'src --from-source' "--from-source (main) succeeds"
ok 'installed src-0.4.0' "main fetched (origin moved on) and its build installed"
ok '[ "$(git -C "$U" rev-parse --abbrev-ref HEAD)" = main ] && [ "$(git -C "$U" rev-parse HEAD)" = "$(git -C "$ORIGIN" rev-parse main)" ]' "main fast-forwarded to origin/main"
ok 'says "not notarized"' "--from-source states the signing status"
echo local >> "$U/VERSION"
ok '! src --from-source --version 0.3.0 && says "uncommitted changes" && installed src-0.4.0' "dirty working tree refused, nothing changed"
ok '[ "$(git -C "$U" rev-parse --abbrev-ref HEAD)" = main ] && grep -q local "$U/VERSION"' "dirty tree: no checkout, local change kept"
git -C "$U" checkout -q -- VERSION
ok '! STUB_BUILD_FAIL=1 src --from-source --version 0.3.0 && says "build failed" && installed src-0.4.0' "failed build aborts, installed version unchanged"
ok '! src --from-source --version 0.9.0 && says "no tag v0.9.0" && installed src-0.4.0' "unknown tag refused"
ok 'clean' "--from-source leaves no temporary files"
git -C "$U" checkout -q main   # the failed build above left the tag checked out

# 9. Opt-in git hook (in the scratch clone).
HK="$U/.git/hooks"; HOOK="$HK/post-merge"; SAVED="$HK/post-merge.nocturne-saved"
ok '[ ! -e "$HOOK" ]' "no hook before opting in"
ok 'src --install-hook && [ -x "$HOOK" ] && grep -q nocturne-update-hook "$HOOK"' "--install-hook adds an executable post-merge hook"
cp "$HOOK" "$WORK/hook1"
ok 'src --install-hook && says "already installed" && cmp -s "$HOOK" "$WORK/hook1" && [ ! -e "$SAVED" ]' "--install-hook is idempotent"
ok '(cd "$U" && .git/hooks/post-merge) | grep -q "run scripts/update.sh"' "hook prints the reminder"
ok '! grep -Eq "curl|install.sh|build.sh" "$HOOK"' "hook never downloads, builds or installs by itself"
echo 0.5.0 > "$SEED/VERSION"; g -C "$SEED" commit -am three; g -C "$SEED" push "$ORIGIN" main
ok 'git -C "$U" pull -q --ff-only 2>&1 | grep -q "run scripts/update.sh"' "git pull runs the hook (reminder shown)"
ok 'installed src-0.4.0' "the hook did not install anything"
ok 'src --remove-hook && [ ! -e "$HOOK" ] && [ ! -e "$SAVED" ]' "--remove-hook removes it"
ok 'src --remove-hook && says "nothing to do"' "--remove-hook is idempotent"
# An existing user hook is kept and still runs (with its exit status).
printf '#!/bin/sh\necho user-hook-ran >> "%s"\nexit 3\n' "$WORK/userhook.log" > "$HOOK"; chmod +x "$HOOK"; cp "$HOOK" "$WORK/userhook"
ok 'src --install-hook && says "kept as"' "--install-hook with an existing user hook succeeds"
ok 'cmp -s "$SAVED" "$WORK/userhook" && [ -x "$SAVED" ] && grep -q nocturne-update-hook "$HOOK"' "user hook kept unchanged (and executable)"
ok 'src --install-hook && cmp -s "$SAVED" "$WORK/userhook" && grep -q nocturne-update-hook "$HOOK"' "re-install keeps the user hook (idempotent)"
rm -f "$WORK/userhook.log"; (cd "$U" && .git/hooks/post-merge >"$WORK/hook.out" 2>&1); echo $? > "$WORK/hook.rc"
ok '[ "$(cat "$WORK/hook.rc")" = 3 ] && [ "$(cat "$WORK/userhook.log")" = user-hook-ran ] && grep -q "run scripts/update.sh" "$WORK/hook.out"' "user hook still runs first and its exit status is kept"
ok 'src --remove-hook && cmp -s "$HOOK" "$WORK/userhook" && [ -x "$HOOK" ] && [ ! -e "$SAVED" ]' "--remove-hook restores the user hook exactly"
ok 'src --remove-hook && says "not installed by update.sh" && cmp -s "$HOOK" "$WORK/userhook"' "--remove-hook leaves a foreign hook alone"
echo other > "$SAVED"
ok '! src --install-hook && says "already exists" && cmp -s "$HOOK" "$WORK/userhook" && [ "$(cat "$SAVED")" = other ]' "refuses when the save slot is taken; both hooks untouched"
rm -f "$SAVED" "$HOOK"

echo "$checks checks, $fails failed"
[ "$fails" -eq 0 ]
