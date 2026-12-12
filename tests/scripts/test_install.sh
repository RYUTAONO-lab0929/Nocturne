#!/usr/bin/env bash
# Tests for scripts/install.sh and scripts/uninstall.sh (NOC-REL-001).
# Runs against a temporary HOME only; never touches the real user Library.
#   tests/scripts/test_install.sh [<artefact dir>]   (default: small signed fake bundles)
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/nocturne-install-test.XXXXXX")"
trap 'chmod -R u+w "$WORK" 2>/dev/null; rm -rf "$WORK"' EXIT
fails=0; checks=0
ok() { checks=$((checks + 1)); if eval "$1"; then :; else fails=$((fails + 1)); printf 'FAIL: %s  [%s]\n' "$2" "$1"; fi; }

make_bundle() { # dir arch marker
  mkdir -p "$1/Contents/MacOS" "$1/Contents/Resources"
  printf '<?xml version="1.0" encoding="UTF-8"?>\n<plist version="1.0"><dict><key>CFBundleExecutable</key><string>Nocturne</string><key>CFBundleIdentifier</key><string>org.nocturne.test</string><key>CFBundlePackageType</key><string>BNDL</string></dict></plist>\n' > "$1/Contents/Info.plist"
  printf 'int main(void){return 0;}\n' > "$WORK/stub.c"
  cc -arch "$2" -o "$1/Contents/MacOS/Nocturne" "$WORK/stub.c" || exit 2
  printf '%s\n' "$3" > "$1/Contents/Resources/marker.txt"
  codesign --force --sign - "$1" >/dev/null 2>&1 || exit 2
}
make_artefacts() { # dir arch marker
  make_bundle "$1/VST3/Nocturne.vst3" "$2" "$3"
  make_bundle "$1/AU/Nocturne.component" "$2" "$3"
  make_bundle "$1/Standalone/Nocturne.app" "$2" "$3"
}

if [ $# -ge 1 ]; then V1="$1"; REAL=1; else V1="$WORK/v1"; make_artefacts "$V1" arm64 v1; REAL=0; fi
V2="$WORK/v2"; make_artefacts "$V2" arm64 v2
H="$WORK/home"; mkdir -p "$H"
VST="$H/Library/Audio/Plug-Ins/VST3/Nocturne.vst3"
AU="$H/Library/Audio/Plug-Ins/Components/Nocturne.component"
APP="$H/Applications/Nocturne.app"
BK="$H/Library/Application Support/Nocturne/backups"
inst()   { HOME="$H" "$ROOT/scripts/install.sh" --from "$1" >"$WORK/out" 2>&1; }
uninst() { HOME="$H" "$ROOT/scripts/uninstall.sh" >"$WORK/out" 2>&1; }
# Same build installed: identical executable, Info.plist and resources, and a valid
# signature (it may have been added locally, so _CodeSignature is not compared).
sig()   { codesign --verify --deep --strict "$1" 2>/dev/null; }
sections() { # code and constant data of a Mach-O, without the file-name header lines
  { otool -t "$1"; otool -s __TEXT __const "$1"; otool -s __TEXT __cstring "$1"; otool -s __DATA_CONST __const "$1"; } 2>/dev/null | grep -v "^/" | shasum; }
samecode() { # same machine code and constants; the signature (and its header flag) may differ
  [ -n "$(otool -t "$1" 2>/dev/null | sed -n 3p)" ] && [ "$(sections "$1")" = "$(sections "$2")" ]; }
same1() { samecode "$1/Contents/MacOS/Nocturne" "$2/Contents/MacOS/Nocturne" && cmp -s "$1/Contents/Info.plist" "$2/Contents/Info.plist" \
          && { [ ! -d "$1/Contents/Resources" ] || diff -r "$1/Contents/Resources" "$2/Contents/Resources" >/dev/null 2>&1; } && sig "$2"; }
same()  { same1 "$1/VST3/Nocturne.vst3" "$VST" && same1 "$1/AU/Nocturne.component" "$AU" && same1 "$1/Standalone/Nocturne.app" "$APP"; }
nostaging() { ! ls -d "$H/Library/Application Support/Nocturne"/staging-* >/dev/null 2>&1; }
sets()  { ls -1 "$BK" 2>/dev/null | wc -l | tr -d ' '; }

# User data that must survive everything.
mkdir -p "$H/Library/Audio/Presets/Nocturne" "$H/Library/Audio/Plug-Ins/VST3/Other.vst3"
echo mine > "$H/Library/Audio/Presets/Nocturne/My Patch.nocturne"
echo other > "$H/Library/Audio/Plug-Ins/VST3/Other.vst3/file"
userdata() { [ "$(cat "$H/Library/Audio/Presets/Nocturne/My Patch.nocturne")" = mine ] && [ "$(cat "$H/Library/Audio/Plug-Ins/VST3/Other.vst3/file")" = other ]; }

# 1. Fresh install.
ok 'inst "$V1"' "fresh install succeeds"
ok 'same "$V1"' "installed bundles match the sources and verify"
ok '[ "$(sets)" = 0 ]' "no backup on a fresh install"
ok 'nostaging' "no staging left"

# 2. Install the same build again: idempotent.
ok 'inst "$V1"' "second install succeeds"
ok 'same "$V1"' "still identical after reinstall"
ok '[ "$(sets)" = 1 ]' "reinstall keeps the previous copy as one backup set"
ok 'nostaging' "no staging left after reinstall"

# 3. Upgrade to v2.
ok 'inst "$V2"' "upgrade succeeds"
ok 'same "$V2"' "upgrade installed v2"
ok 'userdata' "presets and other plug-ins untouched"

# 4. Failure part-way (Components folder read-only): VST3 was already swapped,
#    then the AU swap fails -> everything back to v2, non-zero exit.
chmod a-w "$H/Library/Audio/Plug-Ins/Components"
ok '! inst "$V1"' "install fails when a destination is not writable"
chmod u+w "$H/Library/Audio/Plug-Ins/Components"
ok 'same "$V2"' "rollback restored the previous installation exactly"
ok 'grep -q "previous installation restored" "$WORK/out"' "failure message says it rolled back"
ok 'nostaging' "no staging left after rollback"
ok 'userdata' "user data untouched by a failed install"

# 5. Failure on the last bundle of a fresh install leaves nothing behind.
H2="$WORK/home2"; mkdir -p "$H2/Applications"; chmod a-w "$H2/Applications"
ok '! HOME="$H2" "$ROOT/scripts/install.sh" --from "$V1" >"$WORK/out" 2>&1' "fresh install fails when Applications is read-only"
ok '[ ! -e "$H2/Library/Audio/Plug-Ins/VST3/Nocturne.vst3" ] && [ ! -e "$H2/Library/Audio/Plug-Ins/Components/Nocturne.component" ]' "fresh-install rollback removed the bundles already placed"
chmod u+w "$H2/Applications"

# 6. Bad sources change nothing.
ok '! inst "$WORK/nowhere"' "missing artefacts rejected"
ok 'same "$V2"' "missing artefacts changed nothing"
X86="$WORK/x86"; make_artefacts "$X86" x86_64 x86
ok '! inst "$X86"' "non-arm64 build rejected"
ok 'grep -q "not an arm64 binary" "$WORK/out"' "arch error is explained"
ok 'same "$V2"' "wrong arch changed nothing"

# 7. A bundle whose signature no longer verifies (like JUCE's AU/app output) is
#    ad-hoc signed during install; the source is left as it was.
BAD="$WORK/bad"; make_artefacts "$BAD" arm64 bad; echo extra > "$BAD/AU/Nocturne.component/Contents/Resources/added.txt"
ok '! sig "$BAD/AU/Nocturne.component"' "test setup: source signature broken"
ok 'inst "$BAD" && sig "$AU"' "install signs a bundle with a broken signature"
ok '[ "$(cat "$AU/Contents/Resources/added.txt")" = extra ]' "re-signed bundle keeps its contents"
ok '! sig "$BAD/AU/Nocturne.component"' "source bundle not modified"
ok 'grep -q "Ad-hoc signed AU/Nocturne.component" "$WORK/out" && ! grep -q "Ad-hoc signed VST3" "$WORK/out"' "only the bundle that needed it was re-signed"
ok 'inst "$V2" && same "$V2"' "back to v2"

# 8. Backups are capped at 3 sets.
for n in 1 2 3 4; do inst "$V2" || true; done
ok '[ "$(sets)" = 3 ]' "only the newest 3 backup sets kept"

# 9. Uninstall moves bundles to a backup, keeps user data, and can run twice.
ok 'uninst' "uninstall succeeds"
ok '[ ! -e "$VST" ] && [ ! -e "$AU" ] && [ ! -e "$APP" ]' "bundles removed"
UB() { ls -d "$BK"/*-uninstall | head -1; }
ok 'same1 "$V2/VST3/Nocturne.vst3" "$(UB)/0" && same1 "$V2/AU/Nocturne.component" "$(UB)/1" && same1 "$V2/Standalone/Nocturne.app" "$(UB)/2"' "removed bundles kept intact in a backup set"
ok 'userdata' "uninstall keeps presets and other plug-ins"
ok 'uninst' "second uninstall is not an error"
ok 'grep -q "not installed" "$WORK/out"' "second uninstall says nothing to do"

[ "$REAL" = 1 ] && echo "(v1 = real build artefacts: $V1)"
echo "$checks checks, $fails failed"
[ "$fails" -eq 0 ]
