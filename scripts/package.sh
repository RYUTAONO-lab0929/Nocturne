#!/usr/bin/env bash
# Build the macOS arm64 release packages. NOC-REL-003.
#
#   scripts/package.sh [--from <artefact dir>] [--out <dir>] [--version <x.y.z>] [--resign-adhoc]
#
# Without --from, builds first (scripts/build.sh release) and packages
# build/release/Nocturne_artefacts/Release. Writes into --out (default build/dist):
#   Nocturne-macOS-arm64-VST3.zip         Nocturne.vst3 + README.txt + LICENSE + notices
#   Nocturne-macOS-arm64-AU.zip           Nocturne.component + the same documents
#   Nocturne-macOS-arm64-Standalone.zip   Nocturne.app + the same documents
#   BUILD_REPORT.md   toolchain, commit, per-binary arch / signature / checksums
#   SBOM.spdx.json    SPDX 2.3 bill of materials (Nocturne, JUCE, VST3 SDK)
#   LICENSE, THIRD_PARTY_NOTICES.md
#   OFL-<Family>.txt  one per embedded font family (assets/fonts/<Family>/OFL.txt); inside
#                     every zip as licenses/fonts/<Family>/OFL.txt. Font files without an
#                     OFL.txt in their family folder are refused.
#   SHA256SUMS        checksums of every file above (all top-level: the release assets)
# Relative --from/--out paths are taken from the directory you run the script in.
# --out must not be the repository root (LICENSE there would be overwritten).
# Every bundle must be an arm64-only binary whose signature verifies (the build signs
# ad-hoc). A bundle that does not verify is refused, since it may have changed after
# the build; with --resign-adhoc it is ad-hoc signed in a staging copy instead (the
# source is not changed). Nothing is Developer ID signed and nothing is notarized.
# The result is checked with scripts/verify_package.sh before the script succeeds.
source "$(dirname "$0")/lib.sh"
caller="$PWD"
abspath() { case "$1" in /*) printf '%s\n' "$1" ;; *) printf '%s\n' "$caller/$1" ;; esac; }
cd "$NOCTURNE_ROOT"

src=""; out="$NOCTURNE_ROOT/build/dist"; resign=0
version="$(sed -n 's/^project(Nocturne VERSION \([0-9][0-9.]*\).*/\1/p' CMakeLists.txt)"
while [ $# -gt 0 ]; do
  case "$1" in
    --from)    [ $# -ge 2 ] || die "--from needs a directory"; src="$(abspath "$2")"; shift 2 ;;
    --out)     [ $# -ge 2 ] || die "--out needs a directory"; out="$(abspath "$2")"; shift 2 ;;
    --version) [ $# -ge 2 ] || die "--version needs a value"; version="$2"; shift 2 ;;
    --resign-adhoc) resign=1; shift ;;
    -h|--help) sed -n '2,24p' "$0"; exit 0 ;;
    *) die "unknown option '$1' (see --help)" ;;
  esac
done
min_macos="$(sed -n 's/.*CMAKE_OSX_DEPLOYMENT_TARGET "\([0-9][0-9.]*\)".*/\1/p' CMakeLists.txt)"
[ -n "$min_macos" ] || die "cannot read CMAKE_OSX_DEPLOYMENT_TARGET from CMakeLists.txt"
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+([-+][0-9A-Za-z.-]+)?$ ]] || die "bad version '$version'"
for t in ditto lipo file codesign shasum plutil otool; do need "$t" "It ships with macOS / the Xcode command line tools."; done

# Embedded fonts (OFL): every family folder must carry its licence, which ships with
# the release. NOCTURNE_FONTS_DIR overrides the folder (tests only).
fonts_dir="${NOCTURNE_FONTS_DIR:-assets/fonts}"
fams=()   # family folder names that carry an OFL.txt
font_files() { # dir: font files directly in it (any case)
  find "$1" -maxdepth 1 -type f \( -iname '*.ttf' -o -iname '*.otf' -o -iname '*.ttc' \
    -o -iname '*.woff' -o -iname '*.woff2' \) 2>/dev/null
}
if [ -d "$fonts_dir" ]; then
  [ -z "$(font_files "$fonts_dir")" ] \
    || die "font files directly in $fonts_dir; put each family in its own folder with its OFL.txt"
  for fam in "$fonts_dir"/*/; do
    [ -d "$fam" ] || continue
    fam="$(basename "$fam")"
    if [ -f "$fonts_dir/$fam/OFL.txt" ]; then
      # The name becomes a file name and an SPDX identifier.
      [[ "$fam" =~ ^[A-Za-z0-9][A-Za-z0-9.-]*$ ]] || die "font family folder '$fam': use letters, digits, '.' and '-' only"
      fams+=("$fam")
    elif [ -n "$(font_files "$fonts_dir/$fam")" ]; then
      die "font family $fam has font files but no OFL.txt in $fonts_dir/$fam"
    fi
  done
fi
font_lics=(); for fam in ${fams[@]+"${fams[@]}"}; do font_lics+=("OFL-$fam.txt"); done

if [ -z "$src" ]; then
  "$NOCTURNE_ROOT/scripts/build.sh" release
  src="build/release/Nocturne_artefacts/Release"
fi
src="$(cd "$src" 2>/dev/null && pwd)" || die "artefact directory not found"

formats=(VST3 AU Standalone)
bundles=(Nocturne.vst3 Nocturne.component Nocturne.app)

# 1. Check every source before writing anything.
for i in 0 1 2; do
  b="$src/${formats[$i]}/${bundles[$i]}"
  [ -d "$b" ] || die "missing $b — build first (scripts/build.sh release) or pass --from"
  exe="$b/Contents/MacOS/Nocturne"
  [ -f "$exe" ] || die "missing executable $exe"
  [ "$(lipo -archs "$exe" 2>/dev/null)" = arm64 ] || die "$exe is not an arm64-only binary (lipo: $(lipo -archs "$exe" 2>&1))"
done

# 2. Stage. Only the files this script writes are replaced in the output folder.
mkdir -p "$out" || die "cannot create $out"
out="$(cd "$out" && pwd -P)"
# -ef compares the folders themselves (a path spelled in another case is the same
# folder on a case-insensitive volume).
[ ! "$out" -ef "$NOCTURNE_ROOT" ] \
  || die "--out is the repository root; its LICENSE and THIRD_PARTY_NOTICES.md would be replaced. Use e.g. build/dist"
work="$(mktemp -d "${TMPDIR:-/tmp}/nocturne-package.XXXXXX")"
trap 'rm -rf "$work"' EXIT
names=(); for f in "${formats[@]}"; do names+=("Nocturne-macOS-arm64-$f.zip"); done
docs=(BUILD_REPORT.md SBOM.spdx.json LICENSE THIRD_PARTY_NOTICES.md)
for n in "${names[@]}" "${docs[@]}" SHA256SUMS; do rm -f "$out/$n"; done
rm -f "$out"/OFL-*.txt

readme() { # format bundle
  local dest   # literal ~ on purpose: these lines are shown to the user in README.txt
  # shellcheck disable=SC2088
  case "$1" in
    VST3)       dest='~/Library/Audio/Plug-Ins/VST3' ;;
    AU)         dest='~/Library/Audio/Plug-Ins/Components' ;;
    Standalone) dest='~/Applications' ;;
  esac
  local fontnote=""
  [ ${#fams[@]} -eq 0 ] || fontnote="
Embedded fonts are under the SIL Open Font License 1.1: licenses/fonts/."
  cat <<EOF
Nocturne $version — $1 for macOS on Apple silicon (arm64)

Contents: $2, this README, LICENSE (GNU AGPL v3) and THIRD_PARTY_NOTICES.md.$fontnote
Source code: https://github.com/RYUTAONO-lab0929/Nocturne

SIGNING: this build is ad-hoc signed only. It is NOT signed with an Apple
Developer ID and it is NOT notarized by Apple. macOS may therefore refuse to open
it after download ("cannot be opened" / "cannot verify the developer").

To install, open Terminal in this unzipped folder and copy the bundle into your
own Library (no administrator rights needed), then remove the download
quarantine from that one bundle only:
  mkdir -p $dest
  ditto $2 $dest/$2
  xattr -dr com.apple.quarantine $dest/$2
(From a source checkout, scripts/install.sh installs all three formats.)
Standalone app on macOS 15 or newer: right-click > Open no longer bypasses the
warning. Try to open it once, then choose "Open Anyway" in System Settings >
Privacy & Security.
Do not turn Gatekeeper off system-wide.

Install locations (your user account only, no sudo):
  VST3:       ~/Library/Audio/Plug-Ins/VST3/Nocturne.vst3
  AU:         ~/Library/Audio/Plug-Ins/Components/Nocturne.component
  Standalone: ~/Applications/Nocturne.app
Restart your DAW and rescan plug-ins afterwards.

Requirements: macOS $min_macos or newer on an Apple silicon Mac. Intel Macs are not
supported by this package.

Nocturne is an independent software synthesizer. It is not affiliated with or
endorsed by Sequential or any other manufacturer; product names are trademarks of
their owners.
EOF
}

resigned=()
for i in 0 1 2; do
  f="${formats[$i]}"; b="${bundles[$i]}"
  top="$work/Nocturne-$version-macOS-arm64-$f"
  mkdir -p "$top"
  ditto "$src/$f/$b" "$top/$b" || die "copy of $f/$b failed"
  if ! codesign --verify --deep --strict "$top/$b" 2>/dev/null; then
    [ "$resign" = 1 ] || die "$f/$b: signature does not verify (changed since the build?); rebuild, or pass --resign-adhoc to ad-hoc sign it"
    codesign --force --deep --sign - "$top/$b" >/dev/null 2>&1 \
      && codesign --verify --deep --strict "$top/$b" 2>/dev/null \
      || die "could not ad-hoc sign $f/$b"
    info "Ad-hoc signed staged $f/$b (source signature did not verify)"
    resigned+=("$f")
  fi
  readme "$f" "$b" > "$top/README.txt"
  cp LICENSE "$top/LICENSE"
  cp THIRD_PARTY_NOTICES.md "$top/THIRD_PARTY_NOTICES.md"
  for fam in ${fams[@]+"${fams[@]}"}; do
    mkdir -p "$top/licenses/fonts/$fam"; cp "$fonts_dir/$fam/OFL.txt" "$top/licenses/fonts/$fam/OFL.txt"
  done
  # --norsrc: no AppleDouble (._*) files; bundle signatures live in the bundle itself.
  ditto -c -k --norsrc --keepParent "$top" "$out/${names[$i]}" || die "zip of $f failed"
  info "Packaged ${names[$i]}"
done
cp LICENSE THIRD_PARTY_NOTICES.md "$out/"
# Release assets are uploaded flat, so the top-level copies get unique names.
for fam in ${fams[@]+"${fams[@]}"}; do cp "$fonts_dir/$fam/OFL.txt" "$out/OFL-$fam.txt"; done

# 3. Provenance.
commit="$(git rev-parse --verify -q HEAD 2>/dev/null || echo unknown)"
dirty="unknown"
if [ "$commit" != unknown ]; then
  if [ -z "$(git status --porcelain --untracked-files=no 2>/dev/null)" ]; then dirty=no; else dirty=yes; fi
fi
juce_commit="$( { git ls-tree HEAD external/JUCE 2>/dev/null || true; } | awk '{print $3}')"
[ -n "$juce_commit" ] || juce_commit="$(git -C external/JUCE rev-parse HEAD 2>/dev/null || true)"
juce_version="$(sed -n 's/^project(JUCE VERSION \([0-9.]*\).*/\1/p' external/JUCE/CMakeLists.txt 2>/dev/null || true)"
now="$(date -u +%Y-%m-%dT%H:%M:%SZ)"
sha() { shasum -a 256 "$1" | awk '{print $1}'; }
plist() { # bundle key; decided by exit status (macOS 15 plutil prints errors on stdout)
  local v
  if v="$(plutil -extract "$2" raw -o - "$1/Contents/Info.plist" 2>/dev/null)"; then echo "$v"; else echo "(none)"; fi
}

{
  echo "# Nocturne $version — build report"
  echo
  echo "| Item | Value |"
  echo "|---|---|"
  echo "| Version | $version |"
  echo "| Git commit | $commit |"
  echo "| Uncommitted changes | $dirty |"
  echo "| Packaged (UTC) | $now |"
  echo "| Host | $(sw_vers -productName 2>/dev/null) $(sw_vers -productVersion 2>/dev/null) ($(uname -m)) |"
  echo "| Xcode | $(xcodebuild -version 2>/dev/null | tr '\n' ' ' || echo unknown) |"
  echo "| Compiler | $(cc --version 2>/dev/null | head -1) |"
  echo "| CMake | $(cmake --version 2>/dev/null | head -1) |"
  echo "| macOS SDK | $(xcrun --show-sdk-version 2>/dev/null || echo unknown) |"
  echo "| JUCE | ${juce_version:-unknown} (${juce_commit:-unknown}) |"
  echo
  echo "## Signing"
  echo
  echo "Ad-hoc signature only. Not signed with an Apple Developer ID. Not notarized."
  if [ ${#resigned[@]} -gt 0 ]; then
    echo "Re-signed ad-hoc while packaging (source signature did not verify): ${resigned[*]}."
  else
    echo "Every bundle kept the ad-hoc signature it was built with."
  fi
  echo
  echo "## Bundles"
  for i in 0 1 2; do
    f="${formats[$i]}"; b="${bundles[$i]}"
    top="$work/Nocturne-$version-macOS-arm64-$f"
    exe="$top/$b/Contents/MacOS/Nocturne"
    echo
    echo "### $f — $b"
    echo
    echo "- Archive: \`${names[$i]}\` (SHA-256 \`$(sha "$out/${names[$i]}")\`)"
    echo "- Bundle identifier: $(plist "$top/$b" CFBundleIdentifier); version: $(plist "$top/$b" CFBundleShortVersionString); package type: $(plist "$top/$b" CFBundlePackageType)"
    echo "- \`lipo -archs\`: $(lipo -archs "$exe")"
    echo "- \`file\`: $(file -b "$exe")"
    echo "- Minimum macOS: $(otool -l "$exe" 2>/dev/null | awk '/minos/{print $2; exit}')"
    echo "- Executable SHA-256: \`$(sha "$exe")\`"
    echo "- Signature: $(codesign -dv "$top/$b" 2>&1 | grep -E '^(Signature|TeamIdentifier)=' | tr '\n' ' ')"
  done
} > "$out/BUILD_REPORT.md"

# SPDX 2.3 (JSON). Every value written here is a version, hash, date or fixed text.
nocturne_dl="NOASSERTION"
[ "$commit" != unknown ] && nocturne_dl="git+https://github.com/RYUTAONO-lab0929/Nocturne.git@$commit"
juce_dl="NOASSERTION"
[ -n "$juce_commit" ] && juce_dl="git+https://github.com/juce-framework/JUCE.git@$juce_commit"
{
  cat <<EOF
{
  "spdxVersion": "SPDX-2.3",
  "dataLicense": "CC0-1.0",
  "SPDXID": "SPDXRef-DOCUMENT",
  "name": "Nocturne-$version-macOS-arm64",
  "documentNamespace": "https://github.com/RYUTAONO-lab0929/Nocturne/spdx/$version-$commit",
  "creationInfo": { "created": "$now", "creators": ["Tool: scripts/package.sh"] },
  "documentDescribes": ["SPDXRef-Nocturne"],
  "hasExtractedLicensingInfos": [
    { "licenseId": "LicenseRef-JUCE-Commercial", "name": "JUCE commercial licence",
      "extractedText": "JUCE is also offered under a commercial licence; Nocturne uses JUCE under AGPL-3.0-only." }
  ],
  "packages": [
    { "SPDXID": "SPDXRef-Nocturne", "name": "Nocturne", "versionInfo": "$version",
      "downloadLocation": "$nocturne_dl", "filesAnalyzed": false,
      "licenseConcluded": "AGPL-3.0-only", "licenseDeclared": "AGPL-3.0-only",
      "copyrightText": "NOASSERTION", "primaryPackagePurpose": "APPLICATION" },
    { "SPDXID": "SPDXRef-JUCE", "name": "JUCE", "versionInfo": "${juce_version:-NOASSERTION}",
      "downloadLocation": "$juce_dl", "filesAnalyzed": false,
      "licenseConcluded": "AGPL-3.0-only", "licenseDeclared": "AGPL-3.0-only OR LicenseRef-JUCE-Commercial",
      "copyrightText": "NOASSERTION", "primaryPackagePurpose": "FRAMEWORK" },
    { "SPDXID": "SPDXRef-VST3-SDK", "name": "VST3 SDK (as bundled with JUCE)", "versionInfo": "NOASSERTION",
      "downloadLocation": "$juce_dl", "filesAnalyzed": false,
      "licenseConcluded": "MIT", "licenseDeclared": "MIT",
      "copyrightText": "NOASSERTION", "primaryPackagePurpose": "LIBRARY" }
EOF
  for i in 0 1 2; do
    printf '    ,{ "SPDXID": "SPDXRef-Archive-%s", "name": "%s", "versionInfo": "%s",\n' "${formats[$i]}" "${names[$i]}" "$version"
    printf '      "downloadLocation": "NOASSERTION", "filesAnalyzed": false, "packageFileName": "%s",\n' "${names[$i]}"
    printf '      "checksums": [{ "algorithm": "SHA256", "checksumValue": "%s" }],\n' "$(sha "$out/${names[$i]}")"
    printf '      "licenseConcluded": "AGPL-3.0-only", "licenseDeclared": "AGPL-3.0-only",\n'
    printf '      "copyrightText": "NOASSERTION", "primaryPackagePurpose": "ARCHIVE" }\n'
  done
  for fam in ${fams[@]+"${fams[@]}"}; do
    printf '    ,{ "SPDXID": "SPDXRef-Font-%s", "name": "%s (font)", "versionInfo": "NOASSERTION",\n' "$fam" "$fam"
    printf '      "downloadLocation": "NOASSERTION", "filesAnalyzed": false,\n'
    printf '      "licenseConcluded": "OFL-1.1", "licenseDeclared": "OFL-1.1",\n'
    printf '      "copyrightText": "NOASSERTION", "primaryPackagePurpose": "OTHER" }\n'
  done
  echo '  ],'
  echo '  "relationships": ['
  echo '    { "spdxElementId": "SPDXRef-DOCUMENT", "relationshipType": "DESCRIBES", "relatedSpdxElement": "SPDXRef-Nocturne" },'
  echo '    { "spdxElementId": "SPDXRef-Nocturne", "relationshipType": "STATIC_LINK", "relatedSpdxElement": "SPDXRef-JUCE" },'
  echo '    { "spdxElementId": "SPDXRef-JUCE", "relationshipType": "CONTAINS", "relatedSpdxElement": "SPDXRef-VST3-SDK" },'
  for fam in ${fams[@]+"${fams[@]}"}; do
    printf '    { "spdxElementId": "SPDXRef-Nocturne", "relationshipType": "CONTAINS", "relatedSpdxElement": "SPDXRef-Font-%s" },\n' "$fam"
  done
  for i in 0 1 2; do
    sep=","; [ "$i" = 2 ] && sep=""
    printf '    { "spdxElementId": "SPDXRef-Archive-%s", "relationshipType": "GENERATED_FROM", "relatedSpdxElement": "SPDXRef-Nocturne" }%s\n' "${formats[$i]}" "$sep"
  done
  echo '  ]'
  echo '}'
} > "$out/SBOM.spdx.json"
plutil -convert xml1 -o /dev/null "$out/SBOM.spdx.json" || die "generated SBOM is not valid JSON"

# 4. Checksums, then check the whole result.
(cd "$out" && shasum -a 256 "${names[@]}" "${docs[@]}" ${font_lics[@]+"${font_lics[@]}"} > SHA256SUMS)
"$NOCTURNE_ROOT/scripts/verify_package.sh" "$out" || die "the package failed verification"
info "Release files in $out (ad-hoc signed, not notarized)"
