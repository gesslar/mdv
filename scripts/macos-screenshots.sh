#!/usr/bin/env bash
# Screenshot mdv from a macOS disk image, as a user would first see it.
#
#   scripts/macos-screenshots.sh dist/mdv-<version>-macos-<arch>.dmg [out-dir]
#
# Opens examples/elements.md in the image's copy of mdv and saves two
# screenshots of the whole screen to <out-dir> (default: screenshots-macos):
#   normal.png     — the window as it opens
#   maximised.png  — after macOS zooms it (the green button's "maximise")
#
# For seeing mdv's own window chrome on a Mac without having one: the release
# workflow runs this on its macOS runner and keeps the pictures as a run
# artifact. Zooming goes through System Events, which needs accessibility
# permission; where that is refused, only normal.png is written.
set -euo pipefail

dmg=${1:?usage: macos-screenshots.sh <disk image> [out-dir]}
out=${2:-screenshots-macos}
doc="$(cd "$(dirname "$0")/.." && pwd)/examples/elements.md"
mkdir -p "$out"

mnt=$(mktemp -d)
hdiutil attach -nobrowse -readonly -mountpoint "$mnt" "$dmg" >/dev/null
pid=
cleanup() {
  [ -n "$pid" ] && kill "$pid" 2>/dev/null || true
  hdiutil detach -quiet "$mnt" || true
}
trap cleanup EXIT

"$mnt/mdv.app/Contents/MacOS/mdv" "$doc" > /dev/null 2>&1 &
pid=$!
sleep 8
kill -0 "$pid" 2>/dev/null || { echo "mdv exited before the screenshot" >&2; exit 1; }

screencapture -x "$out/normal.png"
echo "==> $out/normal.png"

if osascript -e 'tell application "System Events" to tell (first process whose unix id is '"$pid"') to set value of attribute "AXZoomed" of window 1 to true' >/dev/null 2>&1; then
  sleep 3
  screencapture -x "$out/maximised.png"
  echo "==> $out/maximised.png"
else
  echo "::warning title=No maximised screenshot::System Events could not zoom the window (accessibility permission?)"
fi
