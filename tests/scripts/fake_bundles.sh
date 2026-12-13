# shellcheck shell=bash
# Small signed stand-ins for the Nocturne VST3/AU/Standalone bundles, shared by the
# script tests (test_install.sh, test_package.sh). Source, do not execute.
# Needs $WORK (a scratch directory) and $ROOT (the repository) set by the caller.

make_bundle() { # dir arch marker [package type: BNDL|APPL] [AU: 1 adds AudioComponents]
  local type="${4:-BNDL}" au="" ver
  # Same version as the real build (CMakeLists.txt); FAKE_VERSION overrides it.
  ver="${FAKE_VERSION:-$(sed -n 's/^project(Nocturne VERSION \([0-9][0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")}"
  [ "${5:-0}" = 1 ] && au='<key>AudioComponents</key><array><dict><key>name</key><string>Nocturne</string></dict></array>'
  mkdir -p "$1/Contents/MacOS" "$1/Contents/Resources"
  printf '<?xml version="1.0" encoding="UTF-8"?>\n<plist version="1.0"><dict><key>CFBundleExecutable</key><string>Nocturne</string><key>CFBundleIdentifier</key><string>org.nocturne.test</string><key>CFBundlePackageType</key><string>%s</string><key>CFBundleShortVersionString</key><string>%s</string>%s</dict></plist>\n' "$type" "$ver" "$au" > "$1/Contents/Info.plist"
  printf 'int main(void){return 0;}\n' > "$WORK/stub.c"
  # arch may be "arm64" or e.g. "arm64 x86_64" for a universal binary.
  local a archflags=()
  for a in $2; do archflags+=(-arch "$a"); done
  # Same minimum macOS as the real build (CMakeLists.txt); FAKE_MINOS overrides it.
  cc "${archflags[@]}" -mmacosx-version-min="${FAKE_MINOS:-12.0}" -o "$1/Contents/MacOS/Nocturne" "$WORK/stub.c" || exit 2
  printf '%s\n' "$3" > "$1/Contents/Resources/marker.txt"
  codesign --force --sign - "$1" >/dev/null 2>&1 || exit 2
}
make_artefacts() { # dir arch marker
  make_bundle "$1/VST3/Nocturne.vst3" "$2" "$3" BNDL
  make_bundle "$1/AU/Nocturne.component" "$2" "$3" BNDL 1
  make_bundle "$1/Standalone/Nocturne.app" "$2" "$3" APPL
}
