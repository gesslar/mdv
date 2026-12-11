#!/usr/bin/env bash
# Pack the macOS release build into a disk image.
#
#   scripts/macos-dmg.sh [build-dir] [out-dir]     # defaults: build-release dist
#
# Copies <build-dir>/mdv.app (so the build tree is left as it was), bundles
# Qt's frameworks and plugins into the copy with macdeployqt, signs it, and
# writes <out-dir>/mdv-<version>-macos-<arch>.dmg holding mdv.app and a link
# to /Applications to drag it onto.
#
# Signing depends on the environment:
#
#   MDV_SIGN_IDENTITY  a Developer ID Application identity in a keychain
#                      codesign can reach (its SHA-1 hash or name). Signs
#                      every framework, plugin and the app with the hardened
#                      runtime and a secure timestamp, then signs the .dmg.
#   MDV_NOTARY_KEY     path to an App Store Connect API key (.p8); with
#   MDV_NOTARY_KEY_ID  these two, the signed .dmg is sent to Apple's notary
#   MDV_NOTARY_ISSUER  service and the ticket is stapled to it.
#
# Without MDV_SIGN_IDENTITY the app is signed ad hoc (codesign -s -), which
# needs no Apple account. Apple Silicon refuses unsigned code, so that much
# is required, but an ad hoc app is not "identified": Gatekeeper blocks its
# first launch until the user clears the quarantine flag. The release
# workflow supplies all five; local builds normally get the ad hoc path.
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

IDENTITY=${MDV_SIGN_IDENTITY:-}
if [ -z "$IDENTITY" ]; then
  echo "==> no MDV_SIGN_IDENTITY: signing ad hoc"
  codesign --force --deep --sign - "$STAGE/mdv.app"
  codesign --verify --deep --strict "$STAGE/mdv.app"
else
  # Sign from the inside out, so each seal covers code already signed:
  # loose libraries and plugins, then the frameworks, then the app. --deep
  # would do it in one go, but Apple advises against it for signing, since
  # it applies one set of options to everything it finds.
  sign() { codesign --force --options runtime --timestamp --sign "$IDENTITY" "$@"; }
  contents="$STAGE/mdv.app/Contents"
  echo "==> signing libraries and plugins"
  while IFS= read -r -d '' f; do
    file -b "$f" | grep -q Mach-O || continue
    sign "$f"
  done < <(find "$contents/Frameworks" "$contents/PlugIns" -type f \
             ! -path '*.framework/*' -print0 2>/dev/null)
  echo "==> signing frameworks"
  while IFS= read -r -d '' fw; do sign "$fw"; done \
    < <(find "$contents/Frameworks" -type d -name '*.framework' -prune -print0)
  echo "==> signing mdv.app"
  sign "$STAGE/mdv.app"
  codesign --verify --deep --strict "$STAGE/mdv.app"
fi

ln -s /Applications "$STAGE/Applications"
mkdir -p "$OUT"
rm -f "$DMG"
hdiutil create -volname "mdv $VERSION" -srcfolder "$STAGE" -format UDZO "$DMG"

if [ -n "$IDENTITY" ]; then
  echo "==> signing the disk image"
  codesign --force --timestamp --sign "$IDENTITY" "$DMG"
  codesign --verify --strict "$DMG"

  if [ -n "${MDV_NOTARY_KEY:-}" ]; then
    notary=(--key "$MDV_NOTARY_KEY" --key-id "${MDV_NOTARY_KEY_ID:?}" --issuer "${MDV_NOTARY_ISSUER:?}")
    echo "==> notarizing (usually a few minutes)"
    result=$(xcrun notarytool submit "$DMG" "${notary[@]}" --wait --output-format json) || true
    id=$(plutil -extract id raw -o - - <<<"$result" 2>/dev/null || true)
    status=$(plutil -extract status raw -o - - <<<"$result" 2>/dev/null || true)
    echo "notary submission ${id:-?}: ${status:-no status}"
    if [ "$status" != Accepted ]; then
      [ -n "$id" ] && xcrun notarytool log "$id" "${notary[@]}" || echo "$result"
      echo "notarization failed" >&2
      exit 1
    fi
    xcrun stapler staple "$DMG"
    xcrun stapler validate "$DMG"
    # Gatekeeper's own verdict on the image, as a downloaded file would get.
    spctl --assess --type open --context context:primary-signature --verbose "$DMG"
  else
    echo "==> no MDV_NOTARY_KEY: signed but not notarized"
  fi
fi
echo "==> $DMG"
