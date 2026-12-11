#!/usr/bin/env bash
# Pack the macOS release build into a disk image.
#
#   scripts/macos-dmg.sh [build-dir] [out-dir]     # defaults: build-release dist
#
# Copies <build-dir>/mdv.app (so the build tree is left as it was), bundles
# Qt's frameworks and plugins into the copy with macdeployqt, signs it ad hoc,
# and writes <out-dir>/mdv-<version>-macos-<arch>.dmg holding mdv.app and a
# link to /Applications to drag it onto.
#
# The ad hoc signature (codesign -s -) needs no Apple account. Apple Silicon
# refuses unsigned code, so it is required, but it does not make the app
# "identified": Gatekeeper still blocks the first launch until the user clears
# the quarantine flag. A Developer ID signature plus notarization would remove
# that step; it would go here, in place of the ad hoc signature.
set -euo pipefail

BUILD=${1:-build-release}
OUT=${2:-dist}
APP="$BUILD/mdv.app"
[ -d "$APP" ] || { echo "no $APP: run \`make release\` first" >&2; exit 1; }
command -v macdeployqt >/dev/null || { echo "macdeployqt not on PATH (it is in Qt's bin)" >&2; exit 1; }

VERSION=$(/usr/libexec/PlistBuddy -c 'Print CFBundleShortVersionString' "$APP/Contents/Info.plist")
ARCH=$(lipo -archs "$APP/Contents/MacOS/mdv" | tr ' ' '-')
DMG="$OUT/mdv-$VERSION-macos-$ARCH.dmg"

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
cp -R "$APP" "$STAGE/mdv.app"

macdeployqt "$STAGE/mdv.app" -always-overwrite
codesign --force --deep --sign - "$STAGE/mdv.app"
codesign --verify --deep --strict "$STAGE/mdv.app"

ln -s /Applications "$STAGE/Applications"
mkdir -p "$OUT"
rm -f "$DMG"
hdiutil create -volname "mdv $VERSION" -srcfolder "$STAGE" -format UDZO "$DMG"
echo "==> $DMG"
