# Packaging and release (NOC-REL-003)

Nocturne ships for **macOS on Apple silicon (arm64) only**: VST3 first, plus AU and
Standalone from the same build.

## Signing: ad-hoc only

Release bundles carry an **ad-hoc** code signature (made by the build, NOC-INFRA-005,
or by `package.sh --resign-adhoc` if a bundle's signature does not verify). They are **not** signed
with an Apple Developer ID and they are **not notarized**. Both need the owner's paid
Apple Developer account; this is recorded as an owner item, not worked around.

What that means for users: after downloading, macOS may refuse to open the bundles
("cannot verify the developer"). Each zip's README gives the exact commands: copy the
bundle into the user's own Library with `ditto`, then remove the quarantine attribute
from that one bundle only (`xattr -dr com.apple.quarantine …/Nocturne.vst3`). From a
source checkout, `scripts/install.sh` installs all three formats. On macOS 15 and
newer, right-click → Open no longer bypasses the warning for the Standalone app; the
README points to System Settings → Privacy & Security → "Open Anyway". Never turn
Gatekeeper off system-wide. Each zip's `README.txt` says the same, and `verify_package.sh` fails
if it does not, or if a bundle's signature is anything other than ad-hoc.

## Files

| File | What it is |
|---|---|
| `Nocturne-macOS-arm64-VST3.zip` | `Nocturne-<version>-macOS-arm64-VST3/` with `Nocturne.vst3`, `README.txt`, `LICENSE`, `THIRD_PARTY_NOTICES.md` |
| `Nocturne-macOS-arm64-AU.zip` | the same with `Nocturne.component` |
| `Nocturne-macOS-arm64-Standalone.zip` | the same with `Nocturne.app` |
| `BUILD_REPORT.md` | version, git commit, uncommitted-changes flag, host, Xcode, compiler, CMake, SDK, JUCE pin; per bundle: identifier, version, `lipo -archs`, `file`, minimum macOS, executable SHA-256, signature |
| `SBOM.spdx.json` | SPDX 2.3: Nocturne (AGPL-3.0-only), JUCE (used under AGPL-3.0-only), VST3 SDK (MIT, bundled with JUCE), the three zips with their SHA-256, and one OFL-1.1 package per embedded font family (Nocturne `CONTAINS` it) |
| `LICENSE`, `THIRD_PARTY_NOTICES.md` | copies from the repository |
| `OFL-<Family>.txt` | one per embedded font family in `assets/fonts/<Family>/` (SIL OFL 1.1). Inside every zip the same file is `licenses/fonts/<Family>/OFL.txt`, and the zip README names the licence. None until the GUI fonts (#50/#177) land |
| `SHA256SUMS` | SHA-256 of every file above (`shasum -a 256 -c SHA256SUMS`). Every listed name is a plain top-level file: the release uploads exactly these files, flat, so the check works on the downloaded assets |

Zips are made with `ditto -c -k --norsrc --keepParent`, which keeps the bundle
structure and its signature and writes no AppleDouble (`._*`) files.

Not produced yet (other issues): RELEASE_NOTES, FEATURE_PARITY_REPORT,
AUDIO_VALIDATION_REPORT and PERFORMANCE_REPORT as release assets (MASTER_PLAN §15),
and `scripts/update.sh`.

## Scripts

```bash
./scripts/package.sh                       # build release, then package into build/dist
./scripts/package.sh --from <artefacts>    # package an existing build (…/Nocturne_artefacts/Release)
./scripts/verify_package.sh build/dist     # re-check a package folder
./scripts/verify_package.sh build/dist --extract-to /tmp/x   # also lay bundles out for install.sh --from
tests/scripts/test_package.sh [<artefacts>]                  # tests (fake bundles, or the real build)
```

`package.sh` refuses a bundle that is missing, has no executable, is not
**arm64-only** (`lipo -archs` must print exactly `arm64`; universal binaries are
refused too), whose signature does not verify (it may have changed after the
build), a font family in `assets/fonts/` that has font files (`.ttf`, `.otf`, `.ttc`,
`.woff`, `.woff2`, any case) but no `OFL.txt`, font files loose in `assets/fonts/`, and
an `--out` that is the repository root folder (its `LICENSE` would be replaced; compared
with `-ef`, so a path spelled in another case on a case-insensitive volume is caught too).
Relative `--from`/`--out` paths are taken from the directory the script is run in.
`--resign-adhoc` ad-hoc signs such a bundle in a staging copy instead;
`release.yml` never passes it. It finishes by running `verify_package.sh` on its own output.

`verify_package.sh` checks, and reports every failure:

- every release file exists, is listed in `SHA256SUMS` under a unique top-level name,
  and every checksum matches; `LICENSE` is the repository's AGPL text;
- the SBOM is valid SPDX-2.3 JSON naming Nocturne (AGPL-3.0-only) and the version, with
  an OFL-1.1 package, contained in Nocturne, for each font family;
- each README removes the quarantine from its one bundle only and never mentions
  `spctl` or `--master-disable`;
- each zip holds only `Nocturne-<version>-macOS-arm64-<format>/`, with no `._*`,
  `__MACOSX` or `.DS_Store` entries, and includes README, LICENSE and notices;
- each bundle: valid `Info.plist`, `CFBundleExecutable` = `Nocturne` present and
  executable, package type `BNDL` (VST3, AU) or `APPL` (app), a bundle identifier,
  `AudioComponents` for the AU, bundle version equal to the release version;
- each executable is arm64-only by `lipo -archs` and by `file`;
- each executable's minimum macOS (`LC_BUILD_VERSION` `minos`) equals the one the
  README states, which `package.sh` takes from `CMAKE_OSX_DEPLOYMENT_TARGET` (12.0).
  This check found that the target had been ignored: it was set after `project()`,
  so the binaries needed macOS 26. The fix sets it before `project()`;
- each bundle passes `codesign --verify --deep --strict`, with `Signature=adhoc` and
  no team identifier;
- every `assets/fonts/<Family>/OFL.txt` of the checkout is in the folder as
  `OFL-<Family>.txt` (listed in `SHA256SUMS`) and in each zip under
  `licenses/fonts/<Family>/`, unchanged.

`TeamIdentifier=not set` is checked too, but the tests can only produce ad-hoc
signatures, so only the `Signature=adhoc` half is exercised by a tamper case.

`Info.plist` and SBOM values are read with `plutil -extract` and judged by its exit
status only: on macOS 15, `plutil` prints its "Could not extract" error on stdout, so
an output-based test would accept a missing key (the CI failure in #131).

`tests/scripts/test_package.sh` packages and verifies, installs the packaged bundles
with the existing `tests/scripts/test_install.sh` (temporary HOME), and checks that
the verifier fails on: a modified zip, a file missing from `SHA256SUMS`, a missing
zip, an x86_64 or universal binary inside a re-checksummed zip, a missing
`Info.plist`, a binary needing a newer macOS than the README says, an AU without `AudioComponents`, a wrong package type, a broken
signature, a README without the not-notarized statement, a zip without LICENSE,
AppleDouble junk, a zip for another version, broken SBOM JSON, an unsigned bundle
(ad-hoc check), a missing or wrong bundle version, a missing bundle identifier, and
missing, altered or unlisted font licences, a nested path in `SHA256SUMS`, an SBOM
without a font package or with a wrong font licence, an altered LICENSE (in a zip or at
the top), and a README that suggests `spctl --master-disable` or removes the quarantine
from a whole folder. It simulates the flat release download and runs `shasum -c`
there, with no fonts and with two fake families shaped like #177's. It repeats the key plist cases with a `plutil` shim
that prints errors on stdout like macOS 15. Packaging must refuse x86_64, universal,
missing and executable-less sources, a source whose signature does not verify (unless
`--resign-adhoc`), a font family without `OFL.txt`, loose font files, and an `--out`
that is the repository root (tested on a scratch copy of the scripts).

## CI

- **Pull requests / main** (`ci.yml`, job *Plug-in build*): after the release build,
  `tests/scripts/test_package.sh` runs on the real artefacts — a packaging dry run.
  No tag is needed and nothing is published.
- **Release** (`release.yml`): runs **only on a pushed `v*` tag**, on `macos-15`
  (arm64). It checks the runner is arm64 and that the tag equals `v` + the version in
  `CMakeLists.txt`, runs the unit tests, builds and packages, runs pluginval
  (strictness 10) and the plug-in integration tests, verifies and test-installs the
  package, uploads it as a workflow artifact, and creates a **draft** GitHub release
  with exactly the files `SHA256SUMS` lists, plus `SHA256SUMS`. The owner writes the notes and publishes the draft.

## Making a release (owner)

1. Set `project(Nocturne VERSION x.y.z)` in `CMakeLists.txt` on main.
2. `git tag vx.y.z && git push origin vx.y.z`.
3. Review the draft release, write notes, publish.
