#!/usr/bin/env bash
# Tests for scripts/package.sh and scripts/verify_package.sh (NOC-REL-003).
# Works in a temporary folder only.
#   tests/scripts/test_package.sh [<artefact dir>]   (default: small signed fake bundles)
# With a real artefact dir, the good-path checks run on the real build; the
# tamper checks always use fake bundles so they stay fast.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/nocturne-package-test.XXXXXX")"
trap 'chmod -R u+w "$WORK" 2>/dev/null; rm -rf "$WORK"' EXIT
fails=0; checks=0
ok() { checks=$((checks + 1)); if eval "$1"; then :; else fails=$((fails + 1)); printf 'FAIL: %s  [%s]\n' "$2" "$1"; fi; }
source "$ROOT/tests/scripts/fake_bundles.sh"   # make_bundle, make_artefacts

pkg()    { "$ROOT/scripts/package.sh" --from "$1" --out "$2" >"$WORK/out" 2>&1; }
verify() { "$ROOT/scripts/verify_package.sh" "$@" >"$WORK/out" 2>&1; }
says()   { grep -q "$1" "$WORK/out"; }
resum()  { (cd "$1" && shasum -a 256 Nocturne-macOS-arm64-{VST3,AU,Standalone}.zip BUILD_REPORT.md SBOM.spdx.json LICENSE THIRD_PARTY_NOTICES.md $(find licenses -name OFL.txt 2>/dev/null | sort) > SHA256SUMS); }
VER="$(sed -n 's/^project(Nocturne VERSION \([0-9][0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
# Rebuild one zip from a folder that is laid out like the real one: tamper with $T, then call rezip.
unpack() { # dist format -> sets T to the extracted top folder
  rm -rf "$WORK/x"; mkdir -p "$WORK/x"; ditto -x -k "$1/Nocturne-macOS-arm64-$2.zip" "$WORK/x"
  T="$WORK/x/Nocturne-$VER-macOS-arm64-$2"
}
rezip() { # dist format
  rm -f "$1/Nocturne-macOS-arm64-$2.zip"; ditto -c -k --norsrc --keepParent "$T" "$1/Nocturne-macOS-arm64-$2.zip"; resum "$1"
}
fresh() { rm -rf "$1"; cp -R "$GOOD" "$1"; }

FAKE="$WORK/fake"; make_artefacts "$FAKE" arm64 fake
if [ $# -ge 1 ]; then SRC="$1"; else SRC="$FAKE"; fi

# 1. Good path.
D="$WORK/dist"
ok 'pkg "$SRC" "$D"' "package succeeds"
cp "$WORK/out" "$WORK/package.log"
ok 'says "Package verified"' "package runs the verifier on its own output"
for f in VST3 AU Standalone; do ok '[ -f "$D/Nocturne-macOS-arm64-$f.zip" ]' "$f zip written"; done
ok '(cd "$D" && shasum -a 256 -c SHA256SUMS >/dev/null)' "SHA256SUMS matches"
ok '[ "$(wc -l < "$D/SHA256SUMS" | tr -d " ")" = 7 ]' "SHA256SUMS covers 3 zips + 4 documents"
ok 'verify "$D"' "verify_package passes on a fresh package"
ok '[ "$(grep -c "bundle version $VER matches $VER" "$WORK/out")" = 3 ]' "bundle version checked for all 3 bundles"
ok '! says FAIL' "no failed checks reported"
ok 'grep -q "lipo -archs.: arm64" "$D/BUILD_REPORT.md"' "build report records lipo arm64 for the bundles"
ok '[ "$(grep -c "Signature=adhoc" "$D/BUILD_REPORT.md")" = 3 ]' "build report records 3 ad-hoc signatures"
ok 'grep -q "Not notarized" "$D/BUILD_REPORT.md" && ! grep -qi "developer id signed\|is notarized" "$D/BUILD_REPORT.md"' "build report makes no signing claims beyond ad-hoc"
ok '[ "$(plutil -extract packages.1.name raw -o - "$D/SBOM.spdx.json")" = JUCE ]' "SBOM lists JUCE"
ok '[ "$(plutil -extract packages.3.checksums.0.checksumValue raw -o - "$D/SBOM.spdx.json")" = "$(shasum -a 256 "$D/Nocturne-macOS-arm64-VST3.zip" | cut -d" " -f1)" ]' "SBOM archive checksum matches the VST3 zip"
unpack "$D" AU
ok '[ -f "$T/README.txt" ] && grep -q "NOT notarized" "$T/README.txt" && grep -q "ad-hoc signed only" "$T/README.txt"' "zip README states ad-hoc / not notarized"
ok 'cmp -s "$ROOT/LICENSE" "$T/LICENSE"' "zip carries the AGPL LICENSE"
ok 'grep -q "^Requirements: macOS 12.0 or newer" "$T/README.txt"' "README states the CMake deployment target (macOS 12.0)"

# 2. Repackaging into the same folder is clean and other files there are kept.
echo keep > "$D/unrelated.txt"
ok 'pkg "$SRC" "$D" && verify "$D"' "packaging again into the same folder verifies"
ok '[ "$(cat "$D/unrelated.txt")" = keep ]' "unrelated files in the output folder are kept"
rm -f "$D/unrelated.txt"

# 3. The packaged bundles install with the existing install tests (scripts/install.sh).
E="$WORK/extracted"
ok 'verify "$D" --extract-to "$E"' "verify --extract-to succeeds"
ok '[ -d "$E/VST3/Nocturne.vst3" ] && [ -d "$E/AU/Nocturne.component" ] && [ -d "$E/Standalone/Nocturne.app" ]' "extracted in install.sh layout"
ok '"$ROOT/tests/scripts/test_install.sh" "$E" >"$WORK/out" 2>&1' "test_install.sh passes on the packaged bundles"
tail -1 "$WORK/out"

# 4. Bad sources: nothing packaged.
make_artefacts "$WORK/x86" x86_64 x86
ok '! pkg "$WORK/x86" "$WORK/d-x86" && says "not an arm64-only binary"' "x86_64 build refused"
make_artefacts "$WORK/uni" "arm64 x86_64" uni
ok '! pkg "$WORK/uni" "$WORK/d-uni" && says "not an arm64-only binary"' "universal (arm64 + x86_64) build refused"
ok '[ ! -e "$WORK/d-uni/Nocturne-macOS-arm64-VST3.zip" ]' "refused build writes no zip"
ok '! pkg "$WORK/nowhere" "$WORK/d-none"' "missing artefact dir refused"
cp -R "$FAKE" "$WORK/noexe"; rm "$WORK/noexe/AU/Nocturne.component/Contents/MacOS/Nocturne"
ok '! pkg "$WORK/noexe" "$WORK/d-noexe" && says "missing executable"' "bundle without executable refused"

# 5. A source bundle whose signature does not verify is refused, unless --resign-adhoc
#    is given: then it is ad-hoc signed in staging and the source is left untouched.
cp -R "$FAKE" "$WORK/badsig"; echo extra > "$WORK/badsig/AU/Nocturne.component/Contents/Resources/added.txt"
ok '! codesign --verify --deep --strict "$WORK/badsig/AU/Nocturne.component" 2>/dev/null' "test setup: source signature broken"
ok '! pkg "$WORK/badsig" "$WORK/d-badsig0" && says "AU/Nocturne.component: signature does not verify"' "broken source signature refused by default"
ok '[ ! -e "$WORK/d-badsig0/Nocturne-macOS-arm64-AU.zip" ]' "refused signature writes no AU zip"
ok '"$ROOT/scripts/package.sh" --from "$WORK/badsig" --out "$WORK/d-badsig" --resign-adhoc >"$WORK/out" 2>&1 && says "Ad-hoc signed staged AU"' "--resign-adhoc re-signs a broken source signature while packaging"
ok '! codesign --verify --deep --strict "$WORK/badsig/AU/Nocturne.component" 2>/dev/null' "source bundle left unchanged"
ok 'grep -q "Re-signed ad-hoc while packaging.*: AU\." "$WORK/d-badsig/BUILD_REPORT.md"' "build report names the re-signed bundle"

# 6. The verifier catches tampering (fake bundles, so this stays quick).
GOOD="$WORK/good"; pkg "$FAKE" "$GOOD" || { echo "cannot make the fake package"; cat "$WORK/out"; exit 1; }
V="$WORK/v"
fresh "$V"; printf 'x' >> "$V/Nocturne-macOS-arm64-VST3.zip"
ok '! verify "$V" && says "checksums match"' "modified zip fails the checksum check"
fresh "$V"; grep -v "SBOM" "$GOOD/SHA256SUMS" > "$V/SHA256SUMS"
ok '! verify "$V" && says "FAIL: SHA256SUMS lists SBOM.spdx.json"' "file missing from SHA256SUMS detected"
fresh "$V"; rm "$V/Nocturne-macOS-arm64-AU.zip"
ok '! verify "$V" && says "FAIL: Nocturne-macOS-arm64-AU.zip present"' "missing zip detected"
fresh "$V"; unpack "$V" VST3; make_bundle "$T/Nocturne.vst3" x86_64 evil BNDL; rezip "$V" VST3
ok '! verify "$V" && says "FAIL: VST3: lipo -archs = arm64" && says "FAIL: VST3: file ="' "x86_64 binary inside a re-checksummed zip detected (lipo and file)"
fresh "$V"; unpack "$V" Standalone; make_bundle "$T/Nocturne.app" "arm64 x86_64" evil APPL; rezip "$V" Standalone
ok '! verify "$V" && says "FAIL: Standalone: lipo -archs = arm64"' "universal binary inside a zip detected"
fresh "$V"; unpack "$V" VST3; FAKE_MINOS=26.0 make_bundle "$T/Nocturne.vst3" arm64 newer BNDL; rezip "$V" VST3
ok '! verify "$V" && says "FAIL: VST3: binary minimum macOS 26.0 = README.s 12.0"' "binary needing a newer macOS than the README states detected"
fresh "$V"; unpack "$V" AU; rm "$T/Nocturne.component/Contents/Info.plist"; rezip "$V" AU
ok '! verify "$V" && says "FAIL: AU: Info.plist is valid"' "missing Info.plist detected"
fresh "$V"; unpack "$V" AU; make_bundle "$T/Nocturne.component" arm64 noau BNDL 0; rezip "$V" AU
ok '! verify "$V" && says "FAIL: AU: Info.plist declares AudioComponents"' "AU without AudioComponents detected"
fresh "$V"; unpack "$V" Standalone; plutil -replace CFBundlePackageType -string BNDL "$T/Nocturne.app/Contents/Info.plist"; codesign --force --sign - "$T/Nocturne.app" >/dev/null 2>&1; rezip "$V" Standalone
ok '! verify "$V" && says "FAIL: Standalone: package type APPL"' "wrong package type detected"
fresh "$V"; unpack "$V" VST3; echo junk > "$T/Nocturne.vst3/Contents/Resources/added.txt"; rezip "$V" VST3
ok '! verify "$V" && says "FAIL: VST3: codesign"' "broken signature inside a zip detected"
fresh "$V"; unpack "$V" VST3; codesign --remove-signature "$T/Nocturne.vst3/Contents/MacOS/Nocturne"; rm -rf "$T/Nocturne.vst3/Contents/_CodeSignature"; rezip "$V" VST3
ok '! verify "$V" && says "FAIL: VST3: signature is ad-hoc"' "unsigned bundle fails the ad-hoc signature check"
fresh "$V"; unpack "$V" AU; plutil -remove CFBundleShortVersionString "$T/Nocturne.component/Contents/Info.plist"; codesign --force --sign - "$T/Nocturne.component" >/dev/null 2>&1; rezip "$V" AU
ok '! verify "$V" && says "FAIL: AU: Info.plist has CFBundleShortVersionString"' "missing bundle version detected"
fresh "$V"; unpack "$V" AU; plutil -replace CFBundleShortVersionString -string 9.9.9 "$T/Nocturne.component/Contents/Info.plist"; codesign --force --sign - "$T/Nocturne.component" >/dev/null 2>&1; rezip "$V" AU
ok '! verify "$V" && says "FAIL: AU: bundle version 9.9.9 matches"' "wrong bundle version detected"
fresh "$V"; unpack "$V" Standalone; plutil -remove CFBundleIdentifier "$T/Nocturne.app/Contents/Info.plist"; codesign --force --sign - "$T/Nocturne.app" >/dev/null 2>&1; rezip "$V" Standalone
ok '! verify "$V" && says "FAIL: Standalone: has a bundle identifier"' "missing bundle identifier detected"
fresh "$V"; unpack "$V" VST3; sed -i '' 's/NOT notarized/notarized/' "$T/README.txt"; rezip "$V" VST3
ok '! verify "$V" && says "FAIL: VST3: README says"' "README without the not-notarized statement detected"
fresh "$V"; unpack "$V" VST3; rm "$T/LICENSE"; rezip "$V" VST3
ok '! verify "$V" && says "FAIL: VST3: LICENSE included"' "zip without LICENSE detected"
fresh "$V"; unpack "$V" AU; echo x > "$T/._Nocturne.component"; rezip "$V" AU
ok '! verify "$V" && says "FAIL: AU: no AppleDouble"' "AppleDouble junk in a zip detected"
fresh "$V"; unpack "$V" AU; mv "$T" "$WORK/x/Nocturne-0.0.0-macOS-arm64-AU"; T="$WORK/x/Nocturne-0.0.0-macOS-arm64-AU"; rezip "$V" AU
ok '! verify "$V" && says "FAIL: AU: archive holds only"' "archive for another version detected"
fresh "$V"; echo '{ "spdxVersion": ' > "$V/SBOM.spdx.json"; resum "$V"
ok '! verify "$V" && says "FAIL: SBOM is valid JSON"' "broken SBOM JSON detected"
ok 'verify "$GOOD"' "untampered copy still verifies (tamper cases did not touch it)"

# 7. macOS 15 plutil prints -extract errors on stdout (macOS 26 uses stderr). Emulate it
#    with a shim so the verifier is checked against both behaviours on any host.
PSHIM="$WORK/plutilshim"; mkdir -p "$PSHIM"
cat > "$PSHIM/plutil" <<'SH'
#!/bin/bash
out="$(/usr/bin/plutil "$@" 2>&1)"; rc=$?
printf '%s\n' "$out"; exit $rc
SH
chmod +x "$PSHIM/plutil"
ok 'PATH="$PSHIM:$PATH" verify "$GOOD"' "macOS 15 plutil behaviour: good package still verifies"
fresh "$V"; unpack "$V" Standalone; plutil -remove CFBundleIdentifier "$T/Nocturne.app/Contents/Info.plist"; codesign --force --sign - "$T/Nocturne.app" >/dev/null 2>&1; rezip "$V" Standalone
ok '! PATH="$PSHIM:$PATH" verify "$V" && says "FAIL: Standalone: has a bundle identifier"' "macOS 15 plutil behaviour: missing identifier still detected"
fresh "$V"; unpack "$V" AU; plutil -remove CFBundleShortVersionString "$T/Nocturne.component/Contents/Info.plist"; codesign --force --sign - "$T/Nocturne.component" >/dev/null 2>&1; rezip "$V" AU
ok '! PATH="$PSHIM:$PATH" verify "$V" && says "FAIL: AU: Info.plist has CFBundleShortVersionString"' "macOS 15 plutil behaviour: missing version still detected"

# 8. Embedded OFL fonts (GUI, #50): each family's OFL.txt ships in the folder and in
#    every zip. NOCTURNE_FONTS_DIR points both scripts at a fake fonts folder.
FD="$WORK/fonts"; mkdir -p "$FD/Alpha" "$FD/Beta"
for fam in Alpha Beta; do printf 'SIL Open Font License 1.1 (test copy for %s)\n' "$fam" > "$FD/$fam/OFL.txt"; echo ttf > "$FD/$fam/$fam-Regular.ttf"; done
echo 'fonts readme' > "$FD/README.md"
F="$WORK/d-fonts"
ok 'NOCTURNE_FONTS_DIR="$FD" pkg "$FAKE" "$F"' "package with fonts succeeds (and verifies itself)"
ok 'cmp -s "$F/licenses/fonts/Alpha/OFL.txt" "$FD/Alpha/OFL.txt" && cmp -s "$F/licenses/fonts/Beta/OFL.txt" "$FD/Beta/OFL.txt"' "dist carries both OFL.txt files"
ok '[ "$(wc -l < "$F/SHA256SUMS" | tr -d " ")" = 9 ] && (cd "$F" && shasum -a 256 -c SHA256SUMS >/dev/null)' "SHA256SUMS also covers the 2 font licences"
for fmt in VST3 AU Standalone; do
  unpack "$F" "$fmt"
  ok 'cmp -s "$T/licenses/fonts/Alpha/OFL.txt" "$FD/Alpha/OFL.txt" && cmp -s "$T/licenses/fonts/Beta/OFL.txt" "$FD/Beta/OFL.txt"' "$fmt zip carries both OFL.txt files"
  ok 'grep -q "SIL Open Font License" "$T/README.txt"' "$fmt README names the font licence"
done
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$GOOD" && says "FAIL: licenses/fonts/Alpha/OFL.txt present"' "package without the font licences fails once fonts exist"
GOODF="$WORK/goodf"; cp -R "$F" "$GOODF"
rm -rf "$V"; cp -R "$GOODF" "$V"; unpack "$V" AU; rm "$T/licenses/fonts/Beta/OFL.txt"; rezip "$V" AU
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$V" && says "FAIL: AU: licenses/fonts/Beta/OFL.txt included"' "zip without a font licence detected"
rm -rf "$V"; cp -R "$GOODF" "$V"; echo changed > "$V/licenses/fonts/Alpha/OFL.txt"; resum "$V"
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$V" && says "FAIL: licenses/fonts/Alpha/OFL.txt present and equal"' "altered font licence detected"
rm -rf "$V"; cp -R "$GOODF" "$V"; grep -v "Beta/OFL" "$GOODF/SHA256SUMS" > "$V/SHA256SUMS"
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$V" && says "FAIL: SHA256SUMS lists licenses/fonts/Beta/OFL.txt"' "font licence missing from SHA256SUMS detected"
ok 'NOCTURNE_FONTS_DIR="$FD" verify "$GOODF"' "untampered font package still verifies"
mkdir -p "$FD/Gamma"; echo ttf > "$FD/Gamma/Gamma-Regular.otf"
ok '! NOCTURNE_FONTS_DIR="$FD" pkg "$FAKE" "$WORK/d-nolic" && says "font family Gamma has font files but no OFL.txt"' "font family without OFL.txt refused"
ok '[ ! -e "$WORK/d-nolic/Nocturne-macOS-arm64-VST3.zip" ]' "refused font family writes no zip"

echo "$checks checks, $fails failed"
[ "$fails" -eq 0 ]
