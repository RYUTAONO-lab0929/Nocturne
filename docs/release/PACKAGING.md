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
AUDIO_VALIDATION_REPORT and PERFORMANCE_REPORT as release assets (MASTER_PLAN §15).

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

## Updating

`scripts/update.sh` (NOC-REL-002) updates the installed plug-in in your own Library,
without sudo.

```bash
./scripts/update.sh                      # latest published release
./scripts/update.sh --version 0.2.0      # a given release (tag v0.2.0)
./scripts/update.sh --force              # reinstall even if that version is installed
./scripts/update.sh --rollback           # put back what the last install/update replaced
./scripts/update.sh --from-source        # git fetch, main (fast-forward only), build, install
./scripts/update.sh --from-source --version 0.2.0   # build tag v0.2.0 instead
./scripts/update.sh --install-hook       # opt-in reminder after git pull (--remove-hook undoes it)
```

Release mode finds the tag through the GitHub API (`releases/latest`, which never
returns drafts or pre-releases). **Already current:** if the installed VST3, AU and app
all have that release's version (`CFBundleShortVersionString`, compared as an exact
string: `0.10.0` is not `0.1.0`, and there is no "newer than" logic, so `--version`
can also go back), it says so, exits 0 and changes nothing: no download, no backup set,
the bundles are not touched. If one bundle is missing or they differ, it updates as
usual. `--force` reinstalls anyway. A local `--from-source` build carries the same
version number as the release it was built for, so a release update right after it is
skipped; use `--force` to replace the local build with the release. Otherwise it
downloads `SHA256SUMS` and the three zips with `curl` (HTTPS only). Before anything
installed is touched it checks, and aborts with a non-zero exit and "nothing was changed" on any failure:

- every zip's SHA-256 equals its single `SHA256SUMS` entry (a failed download, a missing
  `SHA256SUMS`, a missing or duplicated entry, or a mismatch all abort);
- each zip holds only `Nocturne-<version>-macOS-arm64-<format>/` (no `..` paths);
- this Mac is arm64 (`uname -m`; a shell under Rosetta is refused) and each executable is
  arm64-only (`lipo -archs`; universal and x86_64 binaries are refused);
- each bundle's version equals the release version, and its signature verifies
  (`codesign --verify --deep --strict`).

Only then does it run `scripts/install.sh --no-resign --from` on the verified bundles,
which swaps them in transactionally: a failure part-way restores the previous
installation. `--no-resign` makes install.sh refuse, rather than ad-hoc sign, a bundle
whose signature does not verify, so a downloaded bundle is never re-signed (install.sh's
default, used for local builds, is unchanged).

**What the checks do and do not protect against.** `SHA256SUMS` is downloaded from the
same release, over the same HTTPS connection to GitHub, as the zips. It therefore
proves *integrity* (the zips arrived complete and unchanged in transit, and match what
was uploaded next to them), **not authenticity**: whoever can replace the release's
assets (a compromised GitHub account or workflow) can replace `SHA256SUMS` too, and
the ad-hoc signatures carry no identity either. What protects you is HTTPS
(certificate-checked, HTTPS-only also after GitHub's redirect to its download CDN) and
the access control of the GitHub repository. A Developer ID signature, notarization or
a separately published signing key would add authenticity; none exists yet (owner
item).

**Rolling back.** install.sh keeps the version it replaced in
`~/Library/Application Support/Nocturne/backups/<time>/` (`0` = VST3, `1` = AU,
`2` = Standalone app; an install or update keeps its own set plus the 2 newest older
install sets; folders not named like a set are never pruned) and prints the folder. `./scripts/update.sh --rollback` puts that version back:

- It takes the **install backup set made last**. install.sh records it in
  `backups/.latest` after every run that made a set (line 1: that set; then the names
  of all install sets present). A run that makes no set but prunes (a fresh install
  after `uninstall.sh`) renews the list of a valid record and keeps its line 1, or
  removes the record if that set is gone. The record is written through a temporary
  file in the same folder, never through a symlink or into a folder; if writing fails
  or is interrupted, the record is removed and install.sh says so. Names
  (`<UTC time>-<pid>`) alone do not order sets made in the same second once the pid
  has wrapped, nor sets made after the clock moved back; the record does, so whenever
  the record is valid a second `--rollback` undoes the first. The record is used only
  if it is a regular file (not a symlink), line 1 is a set name (no `..`, no CR) naming
  a real set folder (not a symlink), and its list matches the install sets present.
  Otherwise (an older install.sh made a set, e.g. one checked out by `--from-source
  --version <old>`; a set made or removed by hand; a damaged record) update.sh says the
  record "is out of date or unreadable", and with no record at all (backups from before
  this change) it says nothing; either way it takes the **newest set by name**
  instead. Sets from `uninstall.sh`, named `…-uninstall`, are never used. With no
  such set it stops with "no backup to roll back to" and changes nothing. A set that
  lacks one of the three slots is refused (restore its slots by hand, below). So is a
  slot that is a symbolic link (install.sh backs up a symlinked install as the link,
  which would now restore whatever it points to), in update.sh and in install.sh.
- If every slot of that set has the version that is installed now (after a reinstall
  or `--force`), it refuses, because nothing would change and each rollback would use
  up a set; use `--version <old>` or restore an older set by hand.
  `--rollback --force` restores it anyway (for example to replace damaged bundles).
  The message names the set and its version (all three slots are read; "mixed" when
  they differ).
- It runs `scripts/install.sh --no-resign --from-backup <set>`, the same transaction as
  an install: the three bundles are **copied** to staging (the set itself is not moved),
  their signatures must verify with `codesign --verify --deep --strict` and are never
  re-signed, then each is swapped in; a failure or Ctrl-C/TERM/HUP part-way puts the
  previous bundles back.
- The bundles it replaces go into a new backup set (found by comparing the folder
  before and after, not by name order, and recorded in `backups/.latest`), so a second
  `--rollback` undoes the first.
  **Rollback alternates between the last two states**: repeated `--rollback` switches
  back and forth, it does not walk further back in history. After `uninstall.sh`
  nothing is replaced, so no new set is made.
- A rollback **never prunes**: install.sh skips pruning on `--from-backup` runs, so
  rolling back and forth never deletes an older version's set (the next normal install
  or update prunes as usual).
- No download, no network, no `--version` or `--from-source` with it. There is no
  `--dry-run` (update.sh has none).

*Why in update.sh:* rollback is a "change the installed version" command, like the
release and source updates, and update.sh already tells you how to go back; the swap
itself is install.sh's existing transaction, given a backup set as its source
(`--from-backup`), so there is one swap and rollback implementation, not two.
uninstall.sh stays a plain remove.

By hand (fallback; replace `<time>` with the folder; skip a slot that does not exist):

```bash
B="$HOME/Library/Application Support/Nocturne/backups/<time>"
mv "$B/0" "$HOME/Library/Audio/Plug-Ins/VST3/Nocturne.vst3"
mv "$B/1" "$HOME/Library/Audio/Plug-Ins/Components/Nocturne.component"
mv "$B/2" "$HOME/Applications/Nocturne.app"
```

(move or delete the installed bundles first). Or install the older release again with
`./scripts/update.sh --version <old>`.

**Signing.** Releases are ad-hoc signed only, not Developer ID, not notarized, and
update.sh says so. `curl` does not set the `com.apple.quarantine` attribute (only
browsers and other quarantine-aware apps do), so update.sh has none to remove; it never
changes Gatekeeper settings. A future Developer ID signature would be kept as is, but
update.sh does not check notarization.

**From source.** `--from-source` refuses a working tree with uncommitted changes, runs
`git fetch --tags origin`, then checks out `v<version>` (detached HEAD) or `main`
(fast-forwarded to `origin/main`; local commits make it stop). It then runs
`git submodule update --init --depth 1` (non-recursive, as `bootstrap.sh` does), so a
release that moves the JUCE or Catch2 pin is built against the new pin, and refuses to
go on if `git submodule status` still shows a submodule off its pin. Because of
`--init`, a submodule you removed with `git submodule deinit` (for example Catch2) is
initialised and checked out again. A submodule you configured with
`submodule.<name>.update = none` is skipped by git, so it stays off its pin and the
update stops with a message naming it; check it out yourself
(`git submodule update --init --checkout <path>`) or remove that setting, then retry. Then
`scripts/build.sh release` and `scripts/install.sh`. A failure after the checkout
(submodules, build, install) changes nothing installed and prints the command that
returns to the previous branch or commit
(`git checkout <previous> && git submodule update --init --depth 1`). The script runs
from one function, so the checkout replacing `update.sh` itself does not disturb the
running update.

**Git hook (opt-in).** `--install-hook` writes `.git/hooks/post-merge` (or the folder
`core.hooksPath` names) that only prints a reminder to run `update.sh` after
`git pull`/`git merge`; it never downloads, builds or installs by itself. An existing
`post-merge` hook is kept as `post-merge.nocturne-saved` and still runs first, with its
exit status kept. Installing twice changes nothing; if `post-merge.nocturne-saved`
already exists, it refuses. `--remove-hook` deletes only a hook it installed and puts
the saved one back. From a linked worktree the hook goes into the repository's shared
hooks folder, as git uses it. A hooks folder outside the repository's git directory
(for example a global `core.hooksPath` such as `~/.githooks`, shared by all your repos)
is refused, by both options, unless `--force-shared-hooks` is given. A `core.hooksPath` with
`..` in a part that does not exist yet is refused outright (it could point anywhere).

`NOCTURNE_UPDATE_URL` is **for tests only** and is refused unless `NOCTURNE_TESTING=1`
is also set; update.sh then prints a TEST MODE warning. It is a base URL
(`file:///dir`, or `https://`; plain `http://` is refused) with `releases/latest` and
`releases/download/<tag>/<asset>`, used instead of GitHub.

**Not yet tested against real GitHub.** No release has been published yet, so the
real path is untested: the `api.github.com` JSON for `releases/latest`, the redirect from
`github.com/…/releases/download/` to the download CDN under `--proto =https`, and
GitHub's unauthenticated API rate limit (60 requests an hour per IP; `--version` skips
the API call). **Pending (manual, #196 item 3):** after the first tagged release, run
`./scripts/update.sh` against it once (with an older or no Nocturne installed), then
run it again to see the "already installed" skip, then `--rollback`, and record the
date, release and output here. This has not been done yet.
The release workflow's pluginval step has not run yet either: since #240 it opens the
editor (the same `scripts/validate.sh` GUI run as `ci.yml`, on the same `macos-15`
runner), and the first `v*` tag will be its first run. Only the `ci.yml` run of that gate
has passed so far.
`tests/scripts/test_update.sh` builds fake releases with `package.sh` from small signed
fake bundles and serves them this way (no network, temporary HOME). It covers good
updates, `--version`, checksum mismatches (the old install must stay intact), a missing
`SHA256SUMS` or entry, universal / x86_64 bundles and a non-arm64 Mac, an altered
bundle, a wrong bundle version, a zip with stray or `..` paths, failed downloads, an
`http://` source, test mode without `NOCTURNE_TESTING`, bad metadata,
`install.sh --no-resign` (and that update.sh passes it), skip-if-current (no download,
no change in inode/mtime/ctime or backup sets; mixed or missing bundles and
`0.1.0`/`0.10.0`/`0.2.0`/`0.2.0-rc.1` are not skipped) and `--force`, `--rollback`
(byte-identical restore, the source set left intact, rollback after rollback, no backup
set, uninstall sets ignored, an incomplete, symlinked, mixed or altered set refused,
Ctrl-C while staging, right after a move-aside and right after the last bundle was
placed, a future-named source set and a second rollback past it, a set made in the
same second with a wrapped pid (date shimmed), a stale, CRLF, `..`, symlinked or dangling `backups/.latest`, the record renewed when a
fresh install prunes, a record write that fails or is interrupted, pruning only by set names and never on rollback, the
installed version refused without `--force`, after `uninstall.sh`),
`--from-source` (in a scratch
clone with a stub `build.sh` and a submodule whose pin moves: tag, main, dirty tree,
failed build with the way back, unknown tag, submodule drift via a no-op
`submodule update` and via `update = none`, a deinit'ed submodule), the hook (install, idempotence, reminder on `git pull`, keeping and
restoring an existing hook, a taken save slot, a shared `core.hooksPath`, one with `..`, a
linked worktree) and argument errors. Its git commands ignore your own git configuration.

## CI

- **Pull requests / main** (`ci.yml`, job *Plug-in build*): after the release build,
  `tests/scripts/test_package.sh` runs on the real artefacts — a packaging dry run.
  No tag is needed and nothing is published. `tests/scripts/test_update.sh` runs next
  to the install tests (fake releases over `file://`, no network).
- **Release** (`release.yml`): runs **only on a pushed `v*` tag**, on `macos-15`
  (arm64). It checks the runner is arm64 and that the tag equals `v` + the version in
  `CMakeLists.txt`, runs the unit tests, builds and packages, runs pluginval
  (strictness 10, editor opened, the same `scripts/validate.sh` run as `ci.yml`; not exercised in release.yml until
  the first `v*` tag, #240) and the plug-in integration tests, verifies and test-installs the
  package, uploads it as a workflow artifact, and creates a **draft** GitHub release
  with exactly the files `SHA256SUMS` lists, plus `SHA256SUMS`. The owner writes the notes and publishes the draft.

## Making a release (owner)

1. Set `project(Nocturne VERSION x.y.z)` in `CMakeLists.txt` on main.
2. `git tag vx.y.z && git push origin vx.y.z`.
3. Review the draft release, write notes, publish.
4. If the package job fails on a GUI flake (for example in the pluginval editor tests),
   use "Re-run failed jobs" on the tag's workflow run. Do not delete or re-tag: nothing
   is published until you publish the draft.
