#!/usr/bin/env bash
# Check a folder made by scripts/package.sh. NOC-REL-003.
#
#   scripts/verify_package.sh <dist dir> [--extract-to <dir>]
#
# Checks, reporting every failure (exit 1 if any):
#   - SHA256SUMS lists every release file, only plain top-level names (the release
#     assets are uploaded flat), and every checksum matches;
#   - LICENSE is the repository's AGPL text;
#   - SBOM.spdx.json is valid JSON (SPDX-2.3), names the version, declares Nocturne
#     AGPL-3.0-only, and has an OFL-1.1 package contained in Nocturne per font family;
#   - each zip holds exactly Nocturne-<version>-macOS-arm64-<format>/ with the bundle,
#     README.txt, LICENSE and THIRD_PARTY_NOTICES.md, and no AppleDouble/__MACOSX junk;
#   - each bundle has a valid Info.plist (executable name, package type BNDL/APPL,
#     AudioComponents for the AU), its executable is arm64-only (lipo and file);
#   - each bundle passes `codesign --verify --deep --strict`, its signature is ad-hoc
#     with no team, and the README says so (ad-hoc, not notarized), keeps the
#     quarantine removal to the one bundle and never mentions spctl/master-disable;
#   - every embedded font family's OFL.txt (assets/fonts/<Family>/ in this checkout)
#     ships unchanged as OFL-<Family>.txt in the folder and as
#     licenses/fonts/<Family>/OFL.txt in each zip.
# --extract-to lays the bundles out as <dir>/{VST3,AU,Standalone}/..., the layout
# scripts/install.sh --from and tests/scripts/test_install.sh take.
source "$(dirname "$0")/lib.sh"

dist=""; extract=""
while [ $# -gt 0 ]; do
  case "$1" in
    --extract-to) [ $# -ge 2 ] || die "--extract-to needs a directory"; extract="$2"; shift 2 ;;
    -h|--help) sed -n '2,23p' "$0"; exit 0 ;;
    -*) die "unknown option '$1' (see --help)" ;;
    *) [ -z "$dist" ] || die "only one dist dir"; dist="$1"; shift ;;
  esac
done
[ -n "$dist" ] || die "usage: scripts/verify_package.sh <dist dir> [--extract-to <dir>]"
[ -d "$dist" ] || die "not a directory: $dist"
dist="$(cd "$dist" && pwd)"
for t in plutil shasum zipinfo ditto lipo file otool codesign cmp; do need "$t" "It ships with macOS / the Xcode command line tools."; done

fails=0
pass() { printf 'ok:   %s\n' "$1"; }
bad()  { printf 'FAIL: %s\n' "$1" >&2; fails=$((fails + 1)); }
check() { if eval "$1"; then pass "$2"; else bad "$2"; fi; }   # condition description
# Read one plist/JSON value; fails (non-zero) when the key is missing. Decide by the exit
# status only: on macOS 15, plutil -extract prints its error text on stdout.
pval() { plutil -extract "$1" raw -o - "$2" 2>/dev/null; }   # key file
# shellcheck disable=SC2088   # literal ~: the README shows these paths to the user
readme_dest() { case "$1" in VST3) echo '~/Library/Audio/Plug-Ins/VST3' ;; AU) echo '~/Library/Audio/Plug-Ins/Components' ;; *) echo '~/Applications' ;; esac; }

formats=(VST3 AU Standalone)
bundles=(Nocturne.vst3 Nocturne.component Nocturne.app)
types=(BNDL BNDL APPL)
names=(); for f in "${formats[@]}"; do names+=("Nocturne-macOS-arm64-$f.zip"); done
docs=(BUILD_REPORT.md SBOM.spdx.json LICENSE THIRD_PARTY_NOTICES.md)
# Font licences the release must carry: one per family in this checkout's assets/fonts
# (NOCTURNE_FONTS_DIR overrides it, tests only).
fonts_dir="${NOCTURNE_FONTS_DIR:-$NOCTURNE_ROOT/assets/fonts}"
fams=(); font_lics=()
for l in "$fonts_dir"/*/OFL.txt; do
  [ -f "$l" ] || continue
  fam="$(basename "$(dirname "$l")")"; fams+=("$fam"); font_lics+=("OFL-$fam.txt")
done

# 1. Checksums.
for n in "${names[@]}" "${docs[@]}" SHA256SUMS; do
  check '[ -f "$dist/$n" ]' "$n present"
done
[ -f "$dist/LICENSE" ] && check 'cmp -s "$dist/LICENSE" "$NOCTURNE_ROOT/LICENSE"' "LICENSE is the repository's AGPL text"
for fam in ${fams[@]+"${fams[@]}"}; do
  check 'cmp -s "$dist/OFL-$fam.txt" "$fonts_dir/$fam/OFL.txt"' "OFL-$fam.txt present and equal to $fam's OFL.txt"
done
if [ -f "$dist/SHA256SUMS" ]; then
  for n in "${names[@]}" "${docs[@]}" ${font_lics[@]+"${font_lics[@]}"}; do
    check 'awk "{print \$2}" "$dist/SHA256SUMS" | sed "s/^\*//" | grep -xF "$n" >/dev/null' "SHA256SUMS lists $n"
  done
  # The release uploads exactly these names, flat: no folders, no duplicates.
  listed="$(awk '{print $2}' "$dist/SHA256SUMS" | sed 's/^\*//')"
  check '! grep -q / <<<"$listed" && [ -z "$(sort <<<"$listed" | uniq -d)" ]' "SHA256SUMS names are unique top-level files"
  check '(cd "$dist" && shasum -a 256 -c SHA256SUMS >/dev/null 2>&1)' "all SHA256SUMS checksums match"
fi

# 2. SBOM.
sbom="$dist/SBOM.spdx.json"
version=""
if [ -f "$sbom" ] && plutil -convert xml1 -o /dev/null "$sbom" 2>/dev/null; then
  pass "SBOM is valid JSON"
  check 'v="$(pval spdxVersion "$sbom")" && [ "$v" = SPDX-2.3 ]' "SBOM is SPDX-2.3"
  version="$(pval packages.0.versionInfo "$sbom")" || version=""
  check 'v="$(pval packages.0.name "$sbom")" && [ "$v" = Nocturne ] && [ -n "$version" ]' "SBOM names Nocturne $version"
  check 'v="$(pval packages.0.licenseDeclared "$sbom")" && [ "$v" = AGPL-3.0-only ]' "SBOM declares Nocturne AGPL-3.0-only"
  spdx_pkgs=""; i=0   # lines "SPDXID licenseDeclared"
  while [ "$i" -lt 100 ] && id="$(pval "packages.$i.SPDXID" "$sbom")"; do   # bounded: a broken pval must not hang
    spdx_pkgs+="$id $(pval "packages.$i.licenseDeclared" "$sbom" || true)"$'\n'; i=$((i + 1))
  done
  spdx_rels=""; i=0   # lines "element type related"
  while [ "$i" -lt 100 ] && e="$(pval "relationships.$i.spdxElementId" "$sbom")"; do
    spdx_rels+="$e $(pval "relationships.$i.relationshipType" "$sbom" || true) $(pval "relationships.$i.relatedSpdxElement" "$sbom" || true)"$'\n'; i=$((i + 1))
  done
  for fam in ${fams[@]+"${fams[@]}"}; do
    check 'grep -qxF "SPDXRef-Font-$fam OFL-1.1" <<<"$spdx_pkgs" && grep -qxF "SPDXRef-Nocturne CONTAINS SPDXRef-Font-$fam" <<<"$spdx_rels"' "SBOM lists font $fam (OFL-1.1, contained in Nocturne)"
  done
else
  bad "SBOM is valid JSON"
fi
[ -f "$dist/BUILD_REPORT.md" ] && check 'grep -q "Not notarized" "$dist/BUILD_REPORT.md"' "build report states the signing status"

# 3. Each archive.
work="$(mktemp -d "${TMPDIR:-/tmp}/nocturne-verify.XXXXXX")"
trap 'rm -rf "$work"' EXIT
[ -z "$extract" ] || mkdir -p "$extract" || die "cannot create $extract"
for i in 0 1 2; do
  f="${formats[$i]}"; b="${bundles[$i]}"; z="$dist/${names[$i]}"
  [ -f "$z" ] || continue
  top="Nocturne-$version-macOS-arm64-$f"
  # Read the raw listing: ditto -x would fold ._* entries back into attributes.
  # (Listing captured first: with pipefail, grep -q closing the pipe early would hide a match.)
  listing="$(zipinfo -1 "$z" 2>/dev/null || true)"
  check '! grep -Eq "(^|/)(\._|__MACOSX/|\.DS_Store$)" <<<"$listing"' "$f: no AppleDouble/__MACOSX/.DS_Store files"
  check '[ -z "$(grep -v "^$top/" <<<"$listing")" ]' "$f: archive holds only $top/"
  x="$work/$f"; mkdir -p "$x"
  if ! ditto -x -k "$z" "$x" 2>/dev/null; then bad "$f: archive extracts"; continue; fi
  t="$x/$top"; bd="$t/$b"
  for d in README.txt LICENSE THIRD_PARTY_NOTICES.md; do check '[ -f "$t/$d" ]' "$f: $d included"; done
  check 'grep -q "ad-hoc signed only" "$t/README.txt" && grep -q "NOT notarized" "$t/README.txt"' "$f: README says ad-hoc signed and not notarized"
  check 'cmp -s "$t/LICENSE" "$dist/LICENSE"' "$f: LICENSE matches the release LICENSE"
  for fam in ${fams[@]+"${fams[@]}"}; do
    check 'cmp -s "$t/licenses/fonts/$fam/OFL.txt" "$fonts_dir/$fam/OFL.txt"' "$f: licenses/fonts/$fam/OFL.txt included"
  done
  check '! grep -Eqi "spctl|master-disable" "$t/README.txt"' "$f: README never suggests turning Gatekeeper off"
  check 'grep -qxF "  xattr -dr com.apple.quarantine $(readme_dest "$f")/$b" "$t/README.txt" && [ "$(grep -c xattr "$t/README.txt")" = 1 ]' "$f: README removes quarantine from the one bundle only"
  [ ${#fams[@]} -eq 0 ] || check 'grep -q "SIL Open Font License" "$t/README.txt"' "$f: README names the font licence"
  pl="$bd/Contents/Info.plist"; exe="$bd/Contents/MacOS/Nocturne"
  check 'plutil -lint -s "$pl" 2>/dev/null' "$f: Info.plist is valid"
  check 'v="$(pval CFBundleExecutable "$pl")" && [ "$v" = Nocturne ] && [ -f "$exe" ] && [ -x "$exe" ]' "$f: executable Contents/MacOS/Nocturne"
  check 'v="$(pval CFBundlePackageType "$pl")" && [ "$v" = "${types[$i]}" ]' "$f: package type ${types[$i]}"
  check 'v="$(pval CFBundleIdentifier "$pl")" && [ -n "$v" ]' "$f: has a bundle identifier"
  [ "$f" = AU ] && check 'plutil -extract AudioComponents xml1 -o /dev/null "$pl" 2>/dev/null' "$f: Info.plist declares AudioComponents"
  if bv="$(pval CFBundleShortVersionString "$pl")"; then
    check '[ "$bv" = "$version" ]' "$f: bundle version $bv matches $version"
  else
    bad "$f: Info.plist has CFBundleShortVersionString"
  fi
  check '[ "$(lipo -archs "$exe" 2>/dev/null)" = arm64 ]' "$f: lipo -archs = arm64 ($(lipo -archs "$exe" 2>&1))"
  desc="$(file -b "$exe" 2>&1 || true)"
  check 'grep -q arm64 <<<"$desc" && ! grep -q x86_64 <<<"$desc"' "$f: file = $desc"
  # The README's minimum macOS must be what the binary really needs (LC_BUILD_VERSION minos).
  want="$(sed -n 's/^Requirements: macOS \([0-9][0-9.]*\) or newer.*/\1/p' "$t/README.txt" 2>/dev/null || true)"
  minos="$(otool -l "$exe" 2>/dev/null | awk '/^ *minos /{print $2; exit}' || true)"
  check '[ -n "$want" ] && [ "$minos" = "$want" ]' "$f: binary minimum macOS ${minos:-?} = README's ${want:-?}"
  check 'codesign --verify --deep --strict "$bd" 2>/dev/null' "$f: codesign --verify --deep --strict"
  sig="$(codesign -dv "$bd" 2>&1 || true)"
  # TeamIdentifier is only set by a Developer ID (or other certificate) signature. The
  # tests sign ad-hoc only, so "Signature=adhoc" is what they can exercise here.
  check 'grep -qx "Signature=adhoc" <<<"$sig" && grep -qx "TeamIdentifier=not set" <<<"$sig"' "$f: signature is ad-hoc (no Developer ID team)"
  if [ -n "$extract" ]; then
    rm -rf "${extract:?}/$f"; mkdir -p "$extract/$f"
    ditto "$bd" "$extract/$f/$b" || bad "$f: copy to $extract"
  fi
done

if [ "$fails" -eq 0 ]; then info "Package verified: $dist"; else die "$fails check(s) failed for $dist"; fi
