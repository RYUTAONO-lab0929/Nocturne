#!/usr/bin/env bash
# Tests for scripts/update.sh (NOC-REL-002).
# No network: releases are fake folders built with scripts/package.sh from small signed
# fake bundles and served through file:// URLs (NOCTURNE_UPDATE_URL, test-only).
# Runs against a temporary HOME only; never touches the real user Library or this
# checkout's git hooks (hook and --from-source cases use scratch git repositories).
#   tests/scripts/test_update.sh
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/nocturne-update-test.XXXXXX")" || exit 2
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
  HOME="$H" TMPDIR="$T" NOCTURNE_TESTING=1 NOCTURNE_UPDATE_URL="file://$r" "$ROOT/scripts/update.sh" "$@" >"$WORK/out" 2>&1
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
ok 'says "TEST MODE: using release source file://"' "test release source announced loudly"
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
# An entry under the right prefix that climbs out of it with "..".
variant; python3 -I - "$V/Nocturne-macOS-arm64-VST3.zip" "Nocturne-$VER-macOS-arm64-VST3/../evil" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "a") as z: z.writestr(sys.argv[2], "evil\n")
PY
resum
ok '! upd "$WORK/var" && says "zip holds files outside" && installed r010 && clean && [ ! -e "$T/evil" ]' "zip entry with .. under the top folder refused"

# 6. Download failures.
variant; rm "$V/Nocturne-macOS-arm64-Standalone.zip"
ok '! upd "$WORK/var" && says "download of Nocturne-macOS-arm64-Standalone.zip failed" && installed r010 && clean' "missing zip (failed download) aborts, old install intact"
ok '! upd "$WORK/nowhere" && says "cannot find the latest release" && installed r010 && clean' "unreachable release source aborts"
# Plain HTTP is refused by curl before connecting (port 9 = discard; no network used).
http() { HOME="$H" TMPDIR="$T" NOCTURNE_TESTING=1 NOCTURNE_UPDATE_URL="http://127.0.0.1:9" "$ROOT/scripts/update.sh" "$@" >"$WORK/out" 2>&1; }
ok '! http && says "Protocol \"http\"" && says "cannot find the latest release" && installed r010' "http:// release source refused (HTTPS only)"
ok '! http --version 0.2.0 && says "Protocol \"http\"" && installed r010 && clean' "http:// asset download refused (HTTPS only)"
ok '! HOME="$H" TMPDIR="$T" NOCTURNE_UPDATE_URL="file://$REL" "$ROOT/scripts/update.sh" >"$WORK/out" 2>&1 && says "for tests only" && installed r010' "NOCTURNE_UPDATE_URL refused without NOCTURNE_TESTING=1"
variant; echo '{}' > "$WORK/var/releases/latest"
ok '! upd "$WORK/var" && says "no tag_name" && installed r010' "latest metadata without a tag aborts"
variant; echo '{"tag_name": "v1.0.0/../../x"}' > "$WORK/var/releases/latest"
ok '! upd "$WORK/var" && says "unexpected release tag" && installed r010' "malformed tag refused"

# 7. Argument errors (nothing changes, no network needed).
arg() { HOME="$H" TMPDIR="$T" NOCTURNE_TESTING=1 NOCTURNE_UPDATE_URL="file://$WORK/nowhere" "$ROOT/scripts/update.sh" "$@" >"$WORK/out" 2>&1; }
ok '! arg --bogus && says "unknown option"' "unknown option rejected"
ok '! arg --version && says "needs a value"' "--version without a value rejected"
ok '! arg --version 1.2 && says "bad version"' "malformed version rejected"
ok '! arg --version "1.2.3;rm" && says "bad version"' "version with shell characters rejected"
ok '! arg --install-hook --remove-hook && says "only one of"' "both hook options rejected"
ok '! arg --install-hook --from-source && says "take no other options"' "hook option with --from-source rejected"
ok '! arg --remove-hook --version 1.2.3 && says "take no other options"' "hook option with --version rejected"
ok '! arg --force-shared-hooks && says "goes with --install-hook"' "--force-shared-hooks alone rejected"
ok 'arg --help && says "from-source" && says "install-hook"' "--help documents the modes"
# --help prints the whole header comment and stops at the first code line.
ok 'arg --help && [ "$(head -n 1 "$WORK/out")" = "# Update the installed Nocturne (no sudo). NOC-REL-002." ] && [ "$(tail -n 1 "$WORK/out")" = "# releases/download/<tag>/<asset> instead of GitHub." ]' "update.sh --help: whole header, nothing after it"
ok '"$ROOT/scripts/install.sh" --help >"$WORK/out" 2>&1 && [ "$(head -n 1 "$WORK/out")" = "# Install Nocturne into the current user'"'"'s Library (no sudo). NOC-REL-001." ] && [ "$(tail -n 1 "$WORK/out")" = "# backups/.latest records the set a run made last (see step 5), for update.sh --rollback." ]' "install.sh --help: whole header, nothing after it"
ROOTSHIM="$WORK/rootshim"; mkdir -p "$ROOTSHIM"
printf '#!/bin/bash\n[ "$1" = "-u" ] && { echo 0; exit 0; }; exec /usr/bin/id "$@"\n' > "$ROOTSHIM/id"; chmod +x "$ROOTSHIM/id"
ok '! PATH="$ROOTSHIM:$PATH" upd "$REL" && says "do not run as root"' "refuses root"
ok 'installed r010 && clean' "argument errors changed nothing"

# install.sh --no-resign (what update.sh passes): a bundle whose signature does not
# verify is refused instead of being ad-hoc signed.
BADS="$WORK/badsig"; FAKE_VERSION=0.2.0 make_artefacts "$BADS" arm64 bad
echo extra >> "$BADS/AU/Nocturne.component/Contents/Resources/marker.txt"
ok '! HOME="$H" "$ROOT/scripts/install.sh" --no-resign --from "$BADS" >"$WORK/out" 2>&1 && says "signature does not verify and --no-resign" && installed r010' "install.sh --no-resign refuses a bundle it would have to re-sign"
ok 'clean' "--no-resign refusal leaves no staging"
# update.sh must pass --no-resign: run a scratch copy whose install.sh only records its arguments.
RECD="$WORK/rec"; mkdir -p "$RECD/scripts"; cp "$ROOT"/scripts/{lib.sh,update.sh} "$RECD/scripts/"
printf '#!/bin/bash\nprintf "%%s\\n" "$@" > "%s"\n' "$WORK/install.args" > "$RECD/scripts/install.sh"; chmod +x "$RECD/scripts/install.sh"
ok 'HOME="$H" TMPDIR="$T" NOCTURNE_TESTING=1 NOCTURNE_UPDATE_URL="file://$REL" "$RECD/scripts/update.sh" >"$WORK/out" 2>&1' "update with a recording install.sh"
ok 'grep -qx -- --no-resign "$WORK/install.args" && grep -qx -- --from "$WORK/install.args"' "update.sh calls install.sh --no-resign --from <verified bundles>"
ok 'installed r010 && clean' "recording run changed nothing installed"

# 8. Scratch git checkouts: an "origin" with tag v0.3.0 and a newer main, a clone of
#    it holding the scripts under test and a stub build.sh (no JUCE build).
export REAL_ROOT="$ROOT"
# Ignore the developer's own git configuration (e.g. a global core.hooksPath), and let
# the scratch submodule be cloned from a local path.
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=protocol.file.allow GIT_CONFIG_VALUE_0=always
SEED="$WORK/seed"; ORIGIN="$WORK/origin.git"; U="$WORK/user"; SUB="$WORK/sub"
mkdir -p "$SEED/scripts"; cp "$ROOT"/scripts/{lib.sh,install.sh,update.sh} "$SEED/scripts/"
cat > "$SEED/scripts/build.sh" <<'SH'
#!/usr/bin/env bash
# Stub for tests: makes signed fake bundles named after VERSION and the pinned
# submodule's PIN file (standing in for JUCE), which must be checked out.
set -e
[ -z "${STUB_BUILD_FAIL:-}" ] || { echo "stub build failed" >&2; exit 1; }
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; WORK="$ROOT/build/tmp"; mkdir -p "$WORK"
v="$(cat "$ROOT/VERSION")"
pin="$(cat "$ROOT/external/Sub/PIN")" || { echo "stub build: submodule missing" >&2; exit 1; }
source "$REAL_ROOT/tests/scripts/fake_bundles.sh"
FAKE_VERSION="$v" make_artefacts "$ROOT/build/release/Nocturne_artefacts/Release" arm64 "src-$v-$pin"
echo "$1" > "$ROOT/build/preset"
SH
chmod +x "$SEED/scripts/build.sh"
echo build/ > "$SEED/.gitignore"; echo 0.3.0 > "$SEED/VERSION"
g() { git -c user.name=t -c user.email=t@example.invalid -c init.defaultBranch=main -c advice.detachedHead=false "$@" >/dev/null 2>&1; }
# The submodule (stand-in for JUCE): pin A at v0.3.0, pin B on the newer main.
mkdir -p "$SUB"; echo A > "$SUB/PIN"
g -C "$SUB" init && g -C "$SUB" add -A && g -C "$SUB" commit -m A && g -C "$SUB" config uploadpack.allowReachableSHA1InWant true
g -C "$SEED" init && g -C "$SEED" submodule add "$SUB" external/Sub
g -C "$SEED" add -A && g -C "$SEED" commit -m one && g -C "$SEED" tag v0.3.0
g init --bare "$ORIGIN" && g -C "$SEED" push "$ORIGIN" main --tags
g clone "$ORIGIN" "$U"   # submodule not initialised, as after a plain clone
echo B > "$SUB/PIN"; g -C "$SUB" commit -am B
g -C "$SEED/external/Sub" pull -q origin main
echo 0.4.0 > "$SEED/VERSION"; g -C "$SEED" commit -am two; g -C "$SEED" push "$ORIGIN" main   # origin moves on after the clone
pin() { git -C "$ORIGIN" ls-tree "$1" external/Sub | awk '{print $3}'; }
ok '[ -n "$(pin main)" ] && [ "$(pin main)" != "$(pin v0.3.0)" ]' "test setup: main moves the submodule pin"
src() { HOME="$H" TMPDIR="$T" "$U/scripts/update.sh" "$@" >"$WORK/out" 2>&1; }

ok 'src --from-source --version 0.3.0' "--from-source --version 0.3.0 succeeds"
ok 'installed src-0.3.0-A && [ "$(cat "$U/build/preset")" = release ]' "tag v0.3.0 built (release preset) and installed"
ok '[ "$(git -C "$U" rev-parse HEAD)" = "$(git -C "$U" rev-parse "v0.3.0^{commit}")" ]' "tag checked out"
ok 'src --from-source' "--from-source (main) succeeds"
ok 'installed src-0.4.0-B' "main fetched (origin moved on) and its build installed"
ok '[ "$(git -C "$U" rev-parse --abbrev-ref HEAD)" = main ] && [ "$(git -C "$U" rev-parse HEAD)" = "$(git -C "$ORIGIN" rev-parse main)" ]' "main fast-forwarded to origin/main"
ok 'says "not notarized"' "--from-source states the signing status"
ok '[ "$(git -C "$U" submodule status | cut -c1)" = " " ] && [ "$(cat "$U/external/Sub/PIN")" = B ]' "submodule moved to main's pin (no drift)"
echo local >> "$U/VERSION"
ok '! src --from-source --version 0.3.0 && says "uncommitted changes" && installed src-0.4.0-B' "dirty working tree refused, nothing changed"
ok '[ "$(git -C "$U" rev-parse --abbrev-ref HEAD)" = main ] && grep -q local "$U/VERSION"' "dirty tree: no checkout, local change kept"
git -C "$U" checkout -q -- VERSION
ok '! STUB_BUILD_FAIL=1 src --from-source --version 0.3.0 && says "build failed" && installed src-0.4.0-B' "failed build aborts, installed version unchanged"
ok 'says "to go back: git checkout main && git submodule update"' "failure says how to return to the previous branch"
ok '[ "$(cat "$U/external/Sub/PIN")" = A ]' "submodule followed the tag back to its older pin"
ok '! src --from-source --version 0.9.0 && says "no tag v0.9.0 here, even after fetching" && installed src-0.4.0-B' "unknown tag refused"
ok 'clean' "--from-source leaves no temporary files"
git -C "$U" checkout -q main && git -C "$U" submodule -q update   # the failed build above left the tag checked out
# Submodule drift after the update step: a git whose "submodule update" does nothing
# leaves pin B checked out while v0.3.0 pins A.
REALGIT="$(command -v git)"; GSHIM="$WORK/gitshim"; mkdir -p "$GSHIM"
cat > "$GSHIM/git" <<SH
#!/bin/bash
for a in "\$@"; do [ "\$a" = submodule ] && { for b in "\$@"; do [ "\$b" = update ] && exit 0; done; }; done
exec "$REALGIT" "\$@"
SH
chmod +x "$GSHIM/git"
ok '! PATH="$GSHIM:$PATH" src --from-source --version 0.3.0 && says "submodules do not match the pinned commits" && installed src-0.4.0-B' "submodule drift after the update refused, nothing installed"
ok 'says "to go back: git checkout main"' "drift failure says how to go back"
git -C "$U" checkout -q main && git -C "$U" submodule -q update
# update = none: git skips that submodule, so it is refused as drift, with a hint.
git -C "$U" config submodule.external/Sub.update none
ok '! src --from-source --version 0.3.0 && says "submodules do not match" && says "update = none" && installed src-0.4.0-B' "submodule with update = none refused as drift, with an explanation"
git -C "$U" config --unset submodule.external/Sub.update
git -C "$U" checkout -q main && git -C "$U" submodule -q update
# A submodule the user deinit'ed is initialised again.
git -C "$U" submodule -q deinit -f external/Sub
ok '[ ! -f "$U/external/Sub/PIN" ]' "test setup: submodule deinit'ed"
ok 'src --from-source && installed src-0.4.0-B && [ "$(cat "$U/external/Sub/PIN")" = B ]' "--from-source re-initialises a deinit'ed submodule"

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
ok 'installed src-0.4.0-B' "the hook did not install anything"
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

# A hooks folder shared with other repositories (global core.hooksPath) is refused
# unless --force-shared-hooks; a linked worktree uses the repository's own hooks.
GH="$WORK/globalhooks"; mkdir -p "$GH"; printf '#!/bin/sh\necho global\n' > "$GH/post-merge"; chmod +x "$GH/post-merge"; cp "$GH/post-merge" "$WORK/globalhook"
git -C "$U" config core.hooksPath "$GH"
ok '! src --install-hook && says "outside this repository" && says "force-shared-hooks"' "shared core.hooksPath refused"
ok 'cmp -s "$GH/post-merge" "$WORK/globalhook" && [ ! -e "$GH/post-merge.nocturne-saved" ] && [ ! -e "$HOOK" ]' "shared hooks folder untouched"
ok '! src --remove-hook && says "outside this repository"' "--remove-hook refuses a shared folder too"
ok 'src --install-hook --force-shared-hooks && grep -q nocturne-update-hook "$GH/post-merge" && cmp -s "$GH/post-merge.nocturne-saved" "$WORK/globalhook"' "--force-shared-hooks installs there, keeping the global hook"
ok 'src --remove-hook --force-shared-hooks && cmp -s "$GH/post-merge" "$WORK/globalhook" && [ ! -e "$GH/post-merge.nocturne-saved" ]' "--force-shared-hooks remove restores the global hook"
git -C "$U" config --unset core.hooksPath
# A relative core.hooksPath that climbs out with ".." through folders that do not exist yet.
git -C "$U" config core.hooksPath .git/nope/../../../outside
ok '! src --install-hook && says "does not exist yet; refusing"' "hooksPath with .. in a not-yet-existing part refused"
ok '[ ! -e "$U/.git/nope" ] && [ ! -e "$WORK/outside" ] && [ ! -e "$HOOK" ]' "nothing created inside or outside the repository"
git -C "$U" config --unset core.hooksPath
WT="$WORK/wt"; git -C "$U" worktree add -q --detach "$WT" >/dev/null 2>&1
ok '[ -x "$WT/scripts/update.sh" ]' "test setup: linked worktree"
ok 'HOME="$H" "$WT/scripts/update.sh" --install-hook >"$WORK/out" 2>&1 && grep -q nocturne-update-hook "$HOOK"' "--install-hook from a linked worktree uses the repository's hooks folder"
ok 'HOME="$H" "$WT/scripts/update.sh" --remove-hook >"$WORK/out" 2>&1 && [ ! -e "$HOOK" ]' "--remove-hook from a linked worktree"

# 10. Skip when already current, --force, and --rollback (#196), in a fresh HOME.
H="$WORK/home-rb"; mkdir -p "$H"
VST="$H/Library/Audio/Plug-Ins/VST3/Nocturne.vst3"
AU="$H/Library/Audio/Plug-Ins/Components/Nocturne.component"
APP="$H/Applications/Nocturne.app"
BK="$H/Library/Application Support/Nocturne/backups"
mkdir -p "$H/Library/Audio/Presets/Nocturne"; echo mine > "$H/Library/Audio/Presets/Nocturne/My Patch.nocturne"
make_release "$REL" 0.10.0 r0100
make_release "$REL" 0.2.0-rc.1 rrc
tick() { sleep 1; }   # backup sets are named by UTC second; keep their order unambiguous
# Inode, mtime and ctime of each bundle, its plist and executable, plus the backup list:
# any reinstall, move or rewrite changes it.
snap() { local b; for b in "$VST" "$AU" "$APP"; do stat -f '%i %m %c %N' "$b" "$b/Contents/Info.plist" "$b/Contents/MacOS/Nocturne" 2>&1; done; ls -1 "$BK" 2>/dev/null; }
save() { rm -rf "$1"; mkdir -p "$1" && ditto "$VST" "$1/0" && ditto "$AU" "$1/1" && ditto "$APP" "$1/2"; }
is_state() { # saved dir: installed bundles byte-identical to it (signatures included)
  [ -d "$VST" ] && [ -d "$AU" ] && [ -d "$APP" ] \
    && diff -r "$1/0" "$VST" >/dev/null 2>&1 && diff -r "$1/1" "$AU" >/dev/null 2>&1 && diff -r "$1/2" "$APP" >/dev/null 2>&1; }
same_set() { diff -r "$1" "$2" >/dev/null 2>&1; }
set_names() { find "$BK" -mindepth 1 -maxdepth 1 -type d -exec basename {} \; 2>/dev/null | grep -E '^[0-9]{8}T[0-9]{6}Z-[0-9]{10}$' | sort; }
newest_set() { set_names | tail -1; }

# Rollback with no backup: clear error, nothing created or changed.
ok '! upd "$REL" --rollback && says "no backup to roll back to"' "--rollback with no backup set fails"
ok '[ ! -e "$VST" ] && [ ! -e "$AU" ] && [ ! -e "$APP" ] && [ ! -e "$BK" ] && clean' "--rollback with no backup changed nothing"
ok 'upd "$REL" --version 0.1.0 && installed r010' "fresh install of 0.1.0"
save "$WORK/s010"; S0="$(snap)"
ok '! upd "$REL" --rollback && says "no backup to roll back to" && [ "$(snap)" = "$S0" ]' "--rollback after a fresh install (no backup set) fails and changes nothing"
mkdir -p "$BK/20000101T000000Z-0000000009-uninstall"; ditto "$WORK/s010" "$BK/20000101T000000Z-0000000009-uninstall"; S0="$(snap)"
ok '! upd "$REL" --rollback && says "no backup to roll back to" && [ "$(snap)" = "$S0" ]' "uninstall sets are not rollback sources"
rm -rf "$BK"; S0="$(snap)"

# Skip when already current.
ok 'upd "$REL" --version 0.1.0 && says "already installed" && says "Use --force"' "same version: exits 0 with a message"
ok '[ "$(snap)" = "$S0" ] && ! says "Downloading" && clean' "same version: nothing downloaded, moved or rewritten"
tick
ok 'upd "$REL" && installed r020 && ! says "already installed"' "update 0.1.0 -> 0.2.0 (latest) not skipped"
save "$WORK/s020"; S0="$(snap)"
ok 'upd "$REL" && says "Nocturne 0.2.0 is already installed" && [ "$(snap)" = "$S0" ] && clean' "latest already installed: skipped, nothing changed"
ok 'upd "$REL" --version 0.2.0 && says "already installed" && [ "$(snap)" = "$S0" ]' "--version of the installed release: skipped"
tick
ok 'upd "$REL" --force && says "reinstalling it (--force)" && says "SHA-256 ok: Nocturne-macOS-arm64-VST3.zip"' "--force reinstalls the same version"
ok 'installed r020 && [ "$(snap)" != "$S0" ] && [ "$(stat -f %i "$VST")" != "$(echo "$S0" | awk "NR==1{print \$1}")" ] && is_state "$WORK/s020" && clean' "--force put new copies in place (new inodes, same bytes)"
ok 'same_set "$WORK/s020" "$BK/$(newest_set)"' "--force kept the replaced copy as a backup set"
# Not one version installed: never skipped.
rm -rf "$AU"; ditto "$WORK/s010/1" "$AU"
ok 'upd "$REL" && ! says "already installed" && installed r020' "mixed versions (AU 0.1.0): not skipped, updated"
rm -rf "$APP"
ok 'upd "$REL" && ! says "already installed" && installed r020' "a missing bundle: not skipped, updated"
# Version strings are compared exactly (no prefix, numeric order or "newer" logic).
tick
ok 'upd "$REL" --version 0.1.0 && installed r010 && upd "$REL" --version 0.10.0 && ! says "already installed" && installed r0100' "0.1.0 installed, target 0.10.0: installed"
ok 'upd "$REL" --version 0.10.0 && says "already installed"' "0.10.0 installed, target 0.10.0: skipped"
ok 'upd "$REL" --version 0.1.0 && ! says "already installed" && installed r010' "0.10.0 installed, target 0.1.0: installed (downgrade by --version)"
ok 'upd "$REL" --version 0.10.0 && installed r0100 && upd "$REL" --version 0.2.0 && ! says "already installed" && installed r020' "0.10.0 installed, target 0.2.0: installed (not treated as older/newer)"
ok 'upd "$REL" --version 0.2.0-rc.1 && ! says "already installed" && installed rrc' "0.2.0 installed, target 0.2.0-rc.1: installed (no prefix match)"
ok 'upd "$REL" --version 0.2.0-rc.1 && says "already installed" && upd "$REL" --version 0.2.0 && ! says "already installed" && installed r020' "0.2.0-rc.1 installed: same skipped, 0.2.0 installed"

# Rollback: exact previous bundles, undoable, rollback after rollback.
rm -rf "$BK"
tick; ok 'upd "$REL" --version 0.1.0 && installed r010' "rollback setup: 0.1.0"
save "$WORK/s010"
tick; ok 'upd "$REL" --version 0.2.0 && installed r020 && says "To go back: scripts/update.sh --rollback"' "rollback setup: 0.2.0 over 0.1.0 (way back printed)"
save "$WORK/s020"; SRC="$(newest_set)"
tick
ok 'upd "$REL" --rollback && says "Rolling back to Nocturne 0.1.0"' "--rollback succeeds"
ok 'is_state "$WORK/s010" && installed r010' "rollback restored the exact previous bundles (byte compare) and they verify"
ok 'same_set "$WORK/s010" "$BK/$SRC"' "the restored-from backup set is left intact"
ok '[ "$(newest_set)" != "$SRC" ] && same_set "$WORK/s020" "$BK/$(newest_set)" && says "run --rollback again"' "the bundles it replaced went to a new backup set"
ok 'clean && userdata && ! says "Downloading" && ! says "TEST MODE"' "rollback: no download, no staging, presets untouched"
tick
ok 'upd "$REL" --rollback && is_state "$WORK/s020" && installed r020' "rollback after rollback returns to 0.2.0 exactly"
tick
ok 'upd "$REL" --rollback && is_state "$WORK/s010" && installed r010' "and a third rollback back to 0.1.0"
ok '[ "$(sets)" = 5 ] && [ -d "$BK/$SRC" ] && clean' "rollbacks prune nothing: 2 install sets + 3 rollback sets kept"

# A backup set that is incomplete or no longer verifies is refused; nothing changes.
F="$BK/20991231T000000Z-0000000001"
mkdir -p "$F"; ditto "$WORK/s020/0" "$F/0"; S0="$(snap)"
ok '! upd "$REL" --rollback && says "is incomplete (missing slot 1 (AU) 2 (Standalone))" && [ "$(snap)" = "$S0" ] && clean' "incomplete newest set refused, nothing changed"
# A symlinked slot (install.sh backs up a symlinked install as the link) would restore
# whatever the link points to now: refused by update.sh and by install.sh itself.
ditto "$WORK/s020/1" "$F/1"; ditto "$WORK/s020/2" "$F/2"; rm -rf "$F/0"; ln -s "$WORK/s020/0" "$F/0"; S0="$(snap)"
ok '! upd "$REL" --rollback && says "symbolic link instead of a bundle in slot 0 (VST3)" && [ "$(snap)" = "$S0" ] && clean' "symlinked slot refused by --rollback, nothing changed"
ok '! HOME="$H" "$ROOT/scripts/install.sh" --no-resign --from-backup "$F" >"$WORK/out" 2>&1 && says "is a symbolic link, not a bundle" && [ "$(snap)" = "$S0" ] && clean' "install.sh --from-backup refuses a symlinked slot too"
rm "$F/0"; ditto "$WORK/s010/0" "$F/0"   # slot 0 from 0.1.0: the set is mixed
echo extra >> "$F/1/Contents/Resources/marker.txt"; ditto "$F" "$WORK/sbad"; S0="$(snap)"
ok '! upd "$REL" --rollback && says "signature does not verify and --no-resign" && [ "$(snap)" = "$S0" ] && clean' "altered bundle in the set refused (not re-signed), nothing changed"
ok 'says "Rolling back to Nocturne mixed (0.1.0/0.2.0/0.2.0)"' "rollback message reads all three slots (mixed set)"
ok 'same_set "$WORK/sbad" "$F"' "refused set left as it was"
rm -rf "$F"

# Interrupted rollback: Ctrl-C while staging, right after a move-aside, and right after
# the last bundle was placed. Always the complete old state, never a mix.
SHIM2="$WORK/shim2"; mkdir -p "$SHIM2"
cat > "$SHIM2/mv" <<'SH'
#!/bin/bash
src="${@: -2:1}"; dst="${@: -1}"
/bin/mv "$@"; rc=$?
if [ -n "${MV_INT:-}" ] && [[ "$src" == *"$MV_INT" ]] && [[ "$dst" == *"/backups/"* ]]; then kill -INT "$PPID"; fi
if [ -n "${MV_INT_PLACED:-}" ] && [[ "$src" == *"/staging-"*"/$MV_INT_PLACED" ]]; then kill -INT "$PPID"; fi
exit $rc
SH
cat > "$SHIM2/ditto" <<'SH'
#!/bin/bash
/usr/bin/ditto "$@"; rc=$?
if [ -n "${DITTO_INT:-}" ] && [[ "${@: -1}" == *"/staging-"*"/$DITTO_INT" ]]; then kill -INT "$PPID"; fi
exit $rc
SH
chmod +x "$SHIM2/mv" "$SHIM2/ditto"
irb() { PATH="$SHIM2:$PATH" upd "$REL" --rollback; }
# These checks need SIGINT not ignored at entry: run as a background job of a
# non-interactive shell (e.g. `sh -c '... &'`), bash starts with INT ignored, the traps
# never fire and they fail. Run the script in the foreground (as CI does).
SRC="$(newest_set)"; save "$WORK/before"; ditto "$BK/$SRC" "$WORK/srccopy"; N0="$(sets)"
tick
ok '! DITTO_INT=1 irb && says "interrupted; nothing was changed" && says "rollback failed"' "rollback interrupted while staging stops"
ok 'is_state "$WORK/before" && installed r010 && same_set "$WORK/srccopy" "$BK/$SRC" && [ "$(sets)" = "$N0" ] && clean' "interrupted while staging: old state, source set intact"
tick
ok '! MV_INT="Components/Nocturne.component" irb && says "interrupted; previous installation restored"' "rollback interrupted after a move-aside stops"
ok 'is_state "$WORK/before" && installed r010 && same_set "$WORK/srccopy" "$BK/$SRC" && [ "$(sets)" = "$N0" ] && clean' "interrupted mid-swap: old state exactly, source set intact"
tick
ok '! MV_INT_PLACED=2 irb && says "interrupted; previous installation restored"' "rollback interrupted after the last bundle was placed stops"
ok 'is_state "$WORK/before" && installed r010 && same_set "$WORK/srccopy" "$BK/$SRC" && [ "$(sets)" = "$N0" ] && clean' "interrupted at the end: old state exactly, source set intact"
tick
ok 'upd "$REL" --rollback && is_state "$WORK/srccopy" && installed r020' "after the interrupts a plain rollback still works"

# The new set is found by comparing listings, not by taking the newest name: restoring
# from a future-named set (clock moved back) still reports the set just made.
FUT="$BK/20991231T000000Z-0000000002"; ditto "$WORK/s010" "$FUT"; save "$WORK/before2"
tick
ok 'upd "$REL" --rollback && is_state "$WORK/s010" && says "run --rollback again"' "rollback from a set that sorts after the new one"
# shellcheck disable=SC2034  # NEW is read inside ok's eval string
NEW="$(grep -o "replaced is in .*; run" "$WORK/out" | sed "s/replaced is in //; s/; run$//")"
ok '[ -n "$NEW" ] && [ "$NEW" != "$FUT" ] && same_set "$WORK/before2" "$NEW"' "the reported new set is the one just made, holding the replaced bundles"
# The source is the set install.sh recorded as made last (backups/.latest), not the
# newest name: a second rollback undoes the first although the future-named set sorts last.
ok '[ "$(head -n 1 "$BK/.latest")" = "$(basename "$NEW")" ] && [ "$(tail -n +2 "$BK/.latest")" = "$(set_names)" ]' "install.sh recorded the new set and the set list in backups/.latest"
tick
ok 'upd "$REL" --rollback && is_state "$WORK/before2" && installed r020' "second rollback undoes the first, past a future-named set"
# A set made without updating the record (an older install.sh, or by hand) voids it:
# the newest set by name is used again. Here that set holds the installed version, so
# the rollback is refused, where the stale record would have restored 0.1.0.
STALE="$BK/20991231T000000Z-0000000003"; ditto "$WORK/before2" "$STALE"; S0="$(snap)"
ok '! upd "$REL" --rollback && says "is out of date or unreadable" && says "holds Nocturne 0.2.0, the version already installed" && [ "$(snap)" = "$S0" ] && clean' "stale backups/.latest ignored: newest set by name used"
rm -rf "$STALE"
tick
ok 'upd "$REL" --rollback && is_state "$WORK/s010" && ! says "out of date"' "record valid again once the set list matches"
rm -rf "$FUT"

# Pruning (normal installs): only folders named like a set count; others are never
# deleted and never take one of the kept places. Rollback runs never prune.
mkdir -p "$BK/zzz-1" "$BK/zzz-2" "$BK/zzz-3"
stamps() { set_names | grep -c .; }
ok '[ "$(stamps)" -ge 4 ]' "test setup: at least 4 install sets"
tick
ok 'upd "$REL" --version 0.10.0 && installed r0100 && [ "$(stamps)" = 3 ] && [ -d "$BK/zzz-1" ] && [ -d "$BK/zzz-2" ] && [ -d "$BK/zzz-3" ]' "install prunes to 3 install sets and leaves other folders alone"
ok '[ "$(head -n 1 "$BK/.latest")" = "$(newest_set)" ] && [ "$(tail -n +2 "$BK/.latest")" = "$(set_names)" ]' "a normal install records its set and the list after pruning"
rm -rf "$BK"/zzz-*

# After uninstall.sh (docs/validation/ABLETON.md): --rollback puts back the newest
# install set; with nothing installed no new set is made.
SRC="$(newest_set)"; ditto "$BK/$SRC" "$WORK/srccopy3"
# shellcheck disable=SC2034  # N0 is read inside ok's eval string
N0="$(sets)"
ok 'HOME="$H" "$ROOT/scripts/uninstall.sh" >"$WORK/out" 2>&1 && [ ! -e "$VST" ]' "uninstall before rollback"
tick
ok 'upd "$REL" --rollback && is_state "$WORK/srccopy3" && says "no new backup set was made" && [ "$(sets)" = "$((N0 + 1))" ] && [ "$(newest_set)" = "$SRC" ]' "--rollback after uninstall restores the newest install set (only the uninstall set is new)"

# Option combinations.
ok '! arg --rollback --version 0.1.0 && says "takes no --version"' "--rollback with --version rejected"
ok '! arg --rollback --from-source && says "only one of --from-source / --rollback"' "--rollback with --from-source rejected"
ok '! arg --from-source --force && says "release mode or --rollback only"' "--from-source with --force rejected"
ok '! arg --install-hook --force && says "take no other options"' "hook option with --force rejected"
ok 'arg --help && grep -q -- "--rollback \[--force\]" "$WORK/out" && grep -q -- "--force" "$WORK/out"' "--help documents --rollback [--force]"
# Retention: after a same-version reinstall the newest set holds the installed version;
# --rollback refuses it (no churn) and, with --force, prunes nothing, so the older
# version's set survives any number of rollbacks.
rm -rf "$BK"
tick; ok 'upd "$REL" --version 0.1.0 && tick && upd "$REL" --version 0.2.0 && installed r020' "retention setup: 0.1.0 then 0.2.0"
OLD="$(newest_set)"; ditto "$BK/$OLD" "$WORK/oldcopy"
tick; ok 'upd "$REL" --force && installed r020' "retention setup: 0.2.0 reinstalled (--force)"
# shellcheck disable=SC2034  # S0 is read inside ok's eval string
S0="$(snap)"
ok '! upd "$REL" --rollback && says "holds Nocturne 0.2.0, the version already installed" && [ "$(snap)" = "$S0" ] && clean' "--rollback to the installed version refused, nothing changed"
tick
ok 'upd "$REL" --rollback --force && says "restoring it anyway (--force)" && installed r020' "--rollback --force restores it anyway"
tick; ok 'upd "$REL" --rollback --force && installed r020' "and again"
ok '[ "$(sets)" = 4 ] && same_set "$WORK/oldcopy" "$BK/$OLD"' "no set pruned: the 0.1.0 set is still there, intact"

# Same second, wrapped pid: the source set is named <t>-9999999999 and the rollback runs
# in that same second (date shimmed), so the set it makes sorts before its source. A
# second rollback must still undo the first (the record, not name order, decides).
rm -rf "$BK"; WRAP="$BK/20300101T000000Z-9999999999"; mkdir -p "$BK"; ditto "$WORK/s010" "$WRAP"
DSHIM="$WORK/dshim"; mkdir -p "$DSHIM"
printf '#!/bin/bash\n[ "$*" = "-u +%%Y%%m%%dT%%H%%M%%SZ" ] && { echo 20300101T000000Z; exit 0; }; exec /bin/date "$@"\n' > "$DSHIM/date"; chmod +x "$DSHIM/date"
srb() { PATH="$DSHIM:$PATH" upd "$REL" --rollback; }
ok 'is_state "$WORK/s020"' "same-second setup: 0.2.0 installed"
ok 'srb && is_state "$WORK/s010" && installed r010' "same second: rollback from the pid-9999999999 set"
ok '[ "$(set_names | head -n 1)" != "${WRAP##*/}" ] && [ "$(newest_set)" = "${WRAP##*/}" ] && [ "$(set_names | head -n 1 | cut -c1-16)" = 20300101T000000Z ]' "same-second setup: the new set sorts before its source"
ok 'srb && is_state "$WORK/s020" && installed r020' "second rollback in the same second (pid wrapped) undoes the first"
ok 'srb && is_state "$WORK/s010" && installed r010' "and a third one returns again"

# The record is checked before it is trusted. Set A holds 0.1.0, set B (newer name)
# holds the installed 0.2.0: a record naming A restores 0.1.0; any bad record is
# ignored, so B is taken by name and refused as the installed version.
ok 'upd "$REL" --version 0.2.0 && is_state "$WORK/s020"' "record checks setup: 0.2.0 installed"
rm -rf "$BK"; RA=20100101T000000Z-0000000001; RB=20100101T000000Z-0000000002
mkdir -p "$BK"; ditto "$WORK/s010" "$BK/$RA"; ditto "$WORK/s020" "$BK/$RB"
rec() { printf '%s\n' "$1" "$RA" "$RB" > "$BK/.latest"; }   # line 1, then the matching list
by_name() { ! upd "$REL" --rollback && says "is out of date or unreadable" && says "holds Nocturne 0.2.0, the version already installed" && is_state "$WORK/s020" && clean; }
printf '%s\r\n' "$RA" "$RA" "$RB" > "$BK/.latest"
ok 'by_name' "record with CRLF line ends ignored"
rec "../backups/$RA"
ok 'by_name' "record whose line 1 has .. ignored"
rec "20100101T000000Z-0000000009"
ok 'by_name' "record naming a set that does not exist (list matching) ignored"
ln -s "$BK/$RA" "$BK/20100101T000000Z-0000000003"; rec "20100101T000000Z-0000000003"
ok 'by_name' "record naming a symlinked set ignored"
rm "$BK/20100101T000000Z-0000000003"
rm -f "$BK/.latest"; printf '%s\n' "$RA" "$RA" "$RB" > "$WORK/rec-outside"; ln -s "$WORK/rec-outside" "$BK/.latest"
ok 'by_name' "symlinked backups/.latest ignored"
rm -f "$BK/.latest"; rec "$RA"
tick
ok 'upd "$REL" --rollback && is_state "$WORK/s010" && ! says "out of date"' "a valid record is used (control)"

# install.sh keeps its record valid across pruning when it makes no set (fresh install
# after uninstall.sh with 3 sets present): the list is renewed, line 1 kept.
rm -rf "$BK"
tick; ok 'upd "$REL" --version 0.2.0 && tick && upd "$REL" --version 0.10.0 && tick && upd "$REL" --version 0.1.0 && [ "$(stamps)" = 3 ]' "prune-record setup: 3 install sets"
# shellcheck disable=SC2034  # P3 is read inside ok's eval string
P3="$(newest_set)"
ok 'HOME="$H" "$ROOT/scripts/uninstall.sh" >"$WORK/out" 2>&1 && [ ! -e "$VST" ]' "prune-record setup: uninstall"
tick
ok 'upd "$REL" --version 0.2.0 && installed r020 && [ "$(stamps)" = 2 ] && [ "$(head -n 1 "$BK/.latest")" = "$P3" ] && [ "$(tail -n +2 "$BK/.latest")" = "$(set_names)" ]' "fresh install that pruned a set renews the record (line 1 kept)"
tick
ok 'upd "$REL" --rollback && installed r0100 && ! says "out of date"' "the next --rollback uses the record, no out-of-date notice"

# Writing the record: never through a symlink, never into a folder, no temporary file
# left on failure or Ctrl-C, and a failed write removes the old record.
tmps() { find "$BK" -maxdepth 1 -name '.latest.*' | grep -c .; }
rm -f "$BK/.latest"; echo keep > "$WORK/outside-rec"; ln -s "$WORK/outside-rec" "$BK/.latest"
tick
ok 'upd "$REL" --version 0.2.0 && installed r020 && [ "$(cat "$WORK/outside-rec")" = keep ] && [ -f "$BK/.latest" ] && [ ! -L "$BK/.latest" ] && [ "$(head -n 1 "$BK/.latest")" = "$(newest_set)" ]' "symlinked .latest (to a file) replaced by a file, its target untouched"
rm -f "$BK/.latest"; mkdir -p "$WORK/outside-dir"; ln -s "$WORK/outside-dir" "$BK/.latest"
tick
ok 'upd "$REL" --version 0.10.0 && installed r0100 && [ -z "$(ls -A "$WORK/outside-dir")" ] && [ -f "$BK/.latest" ] && [ ! -L "$BK/.latest" ] && [ "$(head -n 1 "$BK/.latest")" = "$(newest_set)" ]' "symlinked .latest (to a folder) replaced by a file, nothing written into the folder"
rm -f "$BK/.latest"; mkdir "$BK/.latest"; echo x > "$BK/.latest/x"
tick
ok 'upd "$REL" --version 0.1.0 && installed r010 && says "could not write" && [ -f "$BK/.latest/x" ] && [ "$(tmps)" = 0 ]' "a folder named .latest is left alone (note printed, no temp file)"
rm -rf "$BK/.latest"
tick; ok 'upd "$REL" --version 0.10.0 && [ -f "$BK/.latest" ]' "record written again"
MVF="$WORK/mvfail"; mkdir -p "$MVF"
cat > "$MVF/mv" <<'SH'
#!/bin/bash
case "${@: -1}" in
  */backups/.latest)
    [ -n "${MV_REC_INT:-}" ] && { kill -INT "$PPID"; sleep 1; }
    exit 1 ;;
esac
exec /bin/mv "$@"
SH
chmod +x "$MVF/mv"
tick
ok 'PATH="$MVF:$PATH" upd "$REL" --version 0.2.0 && installed r020 && says "could not write" && [ ! -e "$BK/.latest" ] && [ "$(tmps)" = 0 ]' "failed record write: old record removed, no temp file, note printed"
tick; ok 'upd "$REL" --version 0.10.0 && [ -f "$BK/.latest" ]' "record written again"
tick
ok '! MV_REC_INT=1 PATH="$MVF:$PATH" upd "$REL" --version 0.2.0 && says "interrupted while writing" && [ ! -e "$BK/.latest" ] && [ "$(tmps)" = 0 ] && installed r020' "Ctrl-C while writing the record: temp file and record removed"
# A run that makes no set never revives a record that was already out of date: it is
# removed instead (here line 1 names a real set, but the list lacks the others).
X="$(newest_set)"; printf '%s\n' "$X" "$X" > "$BK/.latest"
ok '[ "$(stamps)" -ge 2 ] && HOME="$H" "$ROOT/scripts/uninstall.sh" >"$WORK/out" 2>&1 && [ ! -e "$VST" ]' "stale-record setup: uninstall with 2+ sets"
tick
ok 'upd "$REL" --version 0.2.0 && installed r020 && [ ! -e "$BK/.latest" ] && ! says "could not write"' "fresh install removes an out-of-date record instead of renewing it"
ok 'userdata' "presets untouched by the rollback tests"

echo "$checks checks, $fails failed"
[ "$fails" -eq 0 ]
