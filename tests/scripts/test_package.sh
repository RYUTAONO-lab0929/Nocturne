#!/usr/bin/env bash
# Tests for scripts/package.sh and scripts/verify_package.sh (NOC-REL-003).
# Works in a temporary folder only.
#   tests/scripts/test_package.sh [<artefact dir>]   (default: small signed fake bundles)
# With a real artefact dir, the good-path checks run on the real build; the
# tamper checks always use fake bundles so they stay fast.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/nocturne-package-test.XXXXXX")" || exit 2
trap 'chmod -R u+w "$WORK" 2>/dev/null; rm -rf "$WORK"' EXIT
fails=0; checks=0
ok() { checks=$((checks + 1)); if eval "$1"; then :; else fails=$((fails + 1)); printf 'FAIL: %s  [%s]\n' "$2" "$1"; fi; }
source "$ROOT/tests/scripts/fake_bundles.sh"   # make_bundle, make_artefacts

pkg()    { "$ROOT/scripts/package.sh" --from "$1" --out "$2" >"$WORK/out" 2>&1; }
verify() { "$ROOT/scripts/verify_package.sh" "$@" >"$WORK/out" 2>&1; }
says()   { grep -q "$1" "$WORK/out"; }
# The release uploads the files SHA256SUMS lists, flat (release.yml). Copy them the same
# way into a fresh folder and run the user's checksum command there.
flat_download() { # dist
  local R="$WORK/download" n; rm -rf "$R"; mkdir -p "$R"
  cp "$1/SHA256SUMS" "$R/" || return 1
  while read -r _ n; do cp "$1/${n#\*}" "$R/${n#\*}" || return 1; done < "$1/SHA256SUMS"
  (cd "$R" && shasum -a 256 -c SHA256SUMS >/dev/null 2>&1)
}
resum()  { (cd "$1" && shasum -a 256 Nocturne-macOS-arm64-{VST3,AU,Standalone}.zip BUILD_REPORT.md SBOM.spdx.json LICENSE THIRD_PARTY_NOTICES.md $(ls OFL-*.txt 2>/dev/null) > SHA256SUMS); }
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
# 3 zips + 4 documents + one OFL-<Family>.txt per font family in this checkout.
NFONTS="$(find "$ROOT/assets/fonts" -mindepth 2 -maxdepth 2 -name OFL.txt 2>/dev/null | wc -l | tr -d " ")"
ok '[ "$(wc -l < "$D/SHA256SUMS" | tr -d " ")" = $((7 + NFONTS)) ]' "SHA256SUMS covers 3 zips + 4 documents + $NFONTS font licence(s)"
ok 'flat_download "$D"' "flat release download passes shasum -c SHA256SUMS"
ok 'verify "$D"' "verify_package passes on a fresh package"
ok '[ "$(grep -c "bundle version $VER matches $VER" "$WORK/out")" = 3 ]' "bundle version checked for all 3 bundles"
ok '! says FAIL' "no failed checks reported"
ok 'grep -q "lipo -archs.: arm64" "$D/BUILD_REPORT.md"' "build report records lipo arm64 for the bundles"
ok '[ "$(grep -c "Signature=adhoc" "$D/BUILD_REPORT.md")" = 3 ]' "build report records 3 ad-hoc signatures"
ok 'grep -q "Not notarized" "$D/BUILD_REPORT.md" && ! grep -qi "developer id signed\|is notarized" "$D/BUILD_REPORT.md"' "build report makes no signing claims beyond ad-hoc"
ok '[ "$(plutil -extract packages.1.name raw -o - "$D/SBOM.spdx.json")" = JUCE ]' "SBOM lists JUCE"
ok '[ "$(plutil -extract packages.0.licenseDeclared raw -o - "$D/SBOM.spdx.json")" = AGPL-3.0-only ]' "SBOM: Nocturne is AGPL-3.0-only"
ok '[ "$(plutil -extract packages.1.licenseDeclared raw -o - "$D/SBOM.spdx.json")" = "AGPL-3.0-only OR LicenseRef-JUCE-Commercial" ] && [ "$(plutil -extract packages.1.licenseConcluded raw -o - "$D/SBOM.spdx.json")" = AGPL-3.0-only ]' "SBOM: JUCE declared AGPL-3.0-only OR commercial, concluded AGPL-3.0-only"
ok '[ "$(plutil -extract packages.3.checksums.0.checksumValue raw -o - "$D/SBOM.spdx.json")" = "$(shasum -a 256 "$D/Nocturne-macOS-arm64-VST3.zip" | cut -d" " -f1)" ]' "SBOM archive checksum matches the VST3 zip"
unpack "$D" AU
ok '[ -f "$T/README.txt" ] && grep -q "NOT notarized" "$T/README.txt" && grep -q "ad-hoc signed only" "$T/README.txt"' "zip README states ad-hoc / not notarized"
ok 'cmp -s "$ROOT/LICENSE" "$T/LICENSE"' "zip carries the AGPL LICENSE"
ok 'grep -q "^Requirements: macOS 12.0 or newer" "$T/README.txt"' "README states the CMake deployment target (macOS 12.0)"
ok 'grep -qxF "  xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/Nocturne.component" "$T/README.txt"' "README removes quarantine from the one AU bundle"
ok '[ "$(grep -c xattr "$T/README.txt")" = 1 ] && ! grep -Eqi "spctl|master-disable" "$T/README.txt"' "README has no other xattr and never mentions spctl/master-disable"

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
fresh "$V"; unpack "$V" VST3; echo "extra clause" >> "$T/LICENSE"; rezip "$V" VST3
ok '! verify "$V" && says "FAIL: VST3: LICENSE matches the release LICENSE"' "altered LICENSE inside a zip detected"
fresh "$V"; echo "extra clause" >> "$V/LICENSE"; resum "$V"
ok '! verify "$V" && says "FAIL: LICENSE is the repository.s AGPL text"' "altered top-level LICENSE detected"
fresh "$V"; unpack "$V" AU; printf 'Or run: sudo spctl --master-disable\n' >> "$T/README.txt"; rezip "$V" AU
ok '! verify "$V" && says "FAIL: AU: README never suggests turning Gatekeeper off"' "README suggesting spctl --master-disable detected"
fresh "$V"; unpack "$V" Standalone; sed -i '' 's#xattr -dr com.apple.quarantine .*#xattr -dr com.apple.quarantine ~/Applications#' "$T/README.txt"; rezip "$V" Standalone
ok '! verify "$V" && says "FAIL: Standalone: README removes quarantine from the one bundle only"' "README removing quarantine from a whole folder detected"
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

# 8. Embedded OFL fonts (GUI, #50 / #177). Each family's OFL.txt ships as OFL-<Family>.txt
#    in the folder (release assets are flat) and as licenses/fonts/<Family>/OFL.txt in
#    every zip. NOCTURNE_FONTS_DIR points both scripts at a fake fonts folder shaped like
#    the one #177 adds; an empty folder gives the no-fonts state.
NOF="$WORK/nofonts"; mkdir -p "$NOF"; N="$WORK/d-nofonts"
ok 'NOCTURNE_FONTS_DIR="$NOF" pkg "$FAKE" "$N"' "package without fonts succeeds"
ok '[ "$(wc -l < "$N/SHA256SUMS" | tr -d " ")" = 7 ] && [ -z "$(ls "$N" | grep OFL)" ] && flat_download "$N"' "no fonts: 7 checksummed assets, no OFL files, flat download checks"
FD="$WORK/fonts"; mkdir -p "$FD/PinyonScript" "$FD/TenorSans"
for fam in PinyonScript TenorSans; do printf 'SIL Open Font License 1.1 (test copy for %s)\n' "$fam" > "$FD/$fam/OFL.txt"; echo ttf > "$FD/$fam/$fam-Regular.ttf"; done
echo 'fonts readme' > "$FD/README.md"
F="$WORK/d-fonts"
ok 'NOCTURNE_FONTS_DIR="$FD" pkg "$FAKE" "$F"' "package with fonts succeeds (and verifies itself)"
ok 'cmp -s "$F/OFL-PinyonScript.txt" "$FD/PinyonScript/OFL.txt" && cmp -s "$F/OFL-TenorSans.txt" "$FD/TenorSans/OFL.txt"' "dist carries both licences as flat OFL-<Family>.txt"
ok '[ ! -e "$F/licenses" ]' "dist has no licenses/ folder (not uploadable)"
ok '[ "$(wc -l < "$F/SHA256SUMS" | tr -d " ")" = 9 ] && ! awk "{print \$2}" "$F/SHA256SUMS" | grep -q /' "SHA256SUMS: 9 flat names"
ok 'flat_download "$F"' "fonts: flat release download passes shasum -c SHA256SUMS"
SB="$F/SBOM.spdx.json"
ok '[ "$(plutil -extract packages.6.SPDXID raw -o - "$SB")" = SPDXRef-Font-PinyonScript ] && [ "$(plutil -extract packages.6.licenseDeclared raw -o - "$SB")" = OFL-1.1 ] && [ "$(plutil -extract packages.7.SPDXID raw -o - "$SB")" = SPDXRef-Font-TenorSans ] && [ "$(plutil -extract packages.7.licenseConcluded raw -o - "$SB")" = OFL-1.1 ]' "SBOM: one OFL-1.1 package per font family"
ok '[ "$(plutil -extract relationships.3.relationshipType raw -o - "$SB")" = CONTAINS ] && [ "$(plutil -extract relationships.3.relatedSpdxElement raw -o - "$SB")" = SPDXRef-Font-PinyonScript ] && [ "$(plutil -extract relationships.4.relatedSpdxElement raw -o - "$SB")" = SPDXRef-Font-TenorSans ]' "SBOM: Nocturne CONTAINS each font"
ok '[ "$(plutil -extract packages.0.licenseDeclared raw -o - "$SB")" = AGPL-3.0-only ]' "SBOM with fonts: Nocturne still AGPL-3.0-only"
for fmt in VST3 AU Standalone; do
  unpack "$F" "$fmt"
  ok 'cmp -s "$T/licenses/fonts/PinyonScript/OFL.txt" "$FD/PinyonScript/OFL.txt" && cmp -s "$T/licenses/fonts/TenorSans/OFL.txt" "$FD/TenorSans/OFL.txt"' "$fmt zip carries both OFL.txt files"
  ok 'grep -q "SIL Open Font License" "$T/README.txt"' "$fmt README names the font licence"
done
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$N" && says "FAIL: OFL-PinyonScript.txt present"' "package without the font licences fails once fonts exist"
GOODF="$WORK/goodf"; cp -R "$F" "$GOODF"
rm -rf "$V"; cp -R "$GOODF" "$V"; unpack "$V" AU; rm "$T/licenses/fonts/TenorSans/OFL.txt"; rezip "$V" AU
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$V" && says "FAIL: AU: licenses/fonts/TenorSans/OFL.txt included"' "zip without a font licence detected"
rm -rf "$V"; cp -R "$GOODF" "$V"; echo changed > "$V/OFL-PinyonScript.txt"; resum "$V"
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$V" && says "FAIL: OFL-PinyonScript.txt present and equal"' "altered font licence detected"
rm -rf "$V"; cp -R "$GOODF" "$V"; grep -v "OFL-TenorSans" "$GOODF/SHA256SUMS" > "$V/SHA256SUMS"
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$V" && says "FAIL: SHA256SUMS lists OFL-TenorSans.txt"' "font licence missing from SHA256SUMS detected"
rm -rf "$V"; cp -R "$GOODF" "$V"; mkdir -p "$V/licenses/fonts/X"; echo x > "$V/licenses/fonts/X/OFL.txt"; (cd "$V" && shasum -a 256 licenses/fonts/X/OFL.txt >> SHA256SUMS)
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$V" && says "FAIL: SHA256SUMS names are unique top-level files"' "nested path in SHA256SUMS (not a flat asset) detected"
rm -rf "$V"; cp -R "$GOODF" "$V"; plutil -remove packages.7 "$V/SBOM.spdx.json"; resum "$V"
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$V" && says "FAIL: SBOM lists font TenorSans"' "SBOM without a font package detected"
rm -rf "$V"; cp -R "$GOODF" "$V"; plutil -replace packages.6.licenseDeclared -string MIT "$V/SBOM.spdx.json"; resum "$V"
ok '! NOCTURNE_FONTS_DIR="$FD" verify "$V" && says "FAIL: SBOM lists font PinyonScript"' "SBOM with a wrong font licence detected"
ok 'NOCTURNE_FONTS_DIR="$FD" verify "$GOODF"' "untampered font package still verifies"
for bad in "Gamma/Gamma-Regular.otf" "Delta/Delta-Bold.TTF" "Eps/Eps.woff2" "Zeta/Zeta.ttc"; do
  FB="$WORK/fonts-bad"; rm -rf "$FB"; cp -R "$FD" "$FB"; mkdir -p "$FB/$(dirname "$bad")"; echo font > "$FB/$bad"
  ok '! NOCTURNE_FONTS_DIR="$FB" pkg "$FAKE" "$WORK/d-nolic" && says "has font files but no OFL.txt"' "font family without OFL.txt refused ($bad)"
done
ok '[ ! -e "$WORK/d-nolic/Nocturne-macOS-arm64-VST3.zip" ]' "refused font family writes no zip"
FB="$WORK/fonts-bad"; rm -rf "$FB"; cp -R "$FD" "$FB"; echo font > "$FB/Loose-Regular.OTF"
ok '! NOCTURNE_FONTS_DIR="$FB" pkg "$FAKE" "$WORK/d-loose" && says "font files directly in"' "loose font file in the fonts folder refused"

# 9. --out must not be the repository root (it would replace the tracked LICENSE). Run a
#    copy of the scripts in a scratch "repository" so a broken guard cannot harm this one.
RR="$WORK/repo"; mkdir -p "$RR"; cp -R "$ROOT/scripts" "$RR/"; cp "$ROOT/LICENSE" "$ROOT/THIRD_PARTY_NOTICES.md" "$ROOT/CMakeLists.txt" "$RR/"
ln -s "$RR" "$WORK/repo-link"
for o in "$RR" "$RR/scripts/.." "$WORK/repo-link"; do
  ok '! (cd "$WORK" && "$RR/scripts/package.sh" --from "$FAKE" --out "$o" >"$WORK/out" 2>&1) && says "is the repository root"' "--out $(basename "$o") (repository root) refused"
done
ok 'cmp -s "$RR/LICENSE" "$ROOT/LICENSE" && cmp -s "$RR/THIRD_PARTY_NOTICES.md" "$ROOT/THIRD_PARTY_NOTICES.md" && [ ! -e "$RR/SHA256SUMS" ]' "repository LICENSE and notices untouched, nothing written"
ok '(cd "$WORK" && "$RR/scripts/package.sh" --from "$FAKE" --out "$RR/dist" >"$WORK/out" 2>&1)' "the same copy packages into a subfolder"
# The same folder spelled in another case (APFS is case-insensitive by default).
if [ "$WORK/REPO" -ef "$RR" ]; then
  ok '! (cd "$WORK" && "$RR/scripts/package.sh" --from "$FAKE" --out "$WORK/REPO" >"$WORK/out" 2>&1) && says "is the repository root"' "--out REPO (case variant of the repository root) refused"
  ok 'cmp -s "$RR/LICENSE" "$ROOT/LICENSE" && cmp -s "$RR/THIRD_PARTY_NOTICES.md" "$ROOT/THIRD_PARTY_NOTICES.md"' "case variant: LICENSE and notices untouched"
else
  echo "note: case-sensitive volume, case-variant --out test skipped"
fi
# Relative --from/--out are taken from the caller's directory, not the repository root.
mkdir -p "$WORK/caller"; cp -R "$FAKE" "$WORK/caller/fake-rel"
ok '(cd "$WORK/caller" && "$RR/scripts/package.sh" --from fake-rel --out rel-out >"$WORK/out" 2>&1)' "relative --from/--out work from the caller's directory"
ok '[ -f "$WORK/caller/rel-out/SHA256SUMS" ] && [ ! -e "$RR/rel-out" ]' "relative --out written under the caller's directory, not the repository"
# A repository with no commits still gives a valid SBOM (commit recorded as unknown).
GR="$WORK/repo-git"; cp -R "$RR" "$GR"; rm -rf "$GR/dist" "$GR/rel-out"; git -C "$GR" init -q
ok '(cd "$WORK" && "$GR/scripts/package.sh" --from "$FAKE" --out "$GR/dist" >"$WORK/out" 2>&1) && plutil -convert xml1 -o /dev/null "$GR/dist/SBOM.spdx.json" && grep -q "Git commit | unknown" "$GR/dist/BUILD_REPORT.md"' "repository without commits: valid SBOM, commit unknown"

echo "$checks checks, $fails failed"
[ "$fails" -eq 0 ]
