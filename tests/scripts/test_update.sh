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

echo "$checks checks, $fails failed"
[ "$fails" -eq 0 ]
