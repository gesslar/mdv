#!/usr/bin/env bash
# Screenshot mdv from a macOS disk image, as a user would first see it.
#
#   scripts/macos-screenshots.sh dist/mdv-<version>-macos-<arch>.dmg [out-dir]
#
# Opens examples/elements.md in the image's copy of mdv and saves two
# screenshots of the whole screen to <out-dir> (default: screenshots-macos):
#   normal.png     — the window as it opens
#   maximised.png  — after pressing the window's green button (full screen)
#
# For seeing mdv's own window chrome on a Mac without having one: the release
# workflow runs this on its macOS runner and keeps the pictures as a run
# artifact. Pressing the button goes through System Events, which needs
# accessibility permission; where that fails, only normal.png is written.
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

# Press the window's green button, as a user would. On a native macOS window
# that is "Enter Full Screen". It goes through System Events, so it needs
# accessibility permission; osascript's own message says why it failed.
err=$(osascript -e 'tell application "System Events" to tell (first process whose unix id is '"$pid"') to perform action "AXPress" of (first button of window 1 whose subrole is "AXFullScreenButton" or subrole is "AXZoomButton")' 2>&1 >/dev/null) && ok=1 || ok=0
if [ "$ok" = 1 ]; then
  sleep 4   # the full-screen animation
  screencapture -x "$out/maximised.png"
  echo "==> $out/maximised.png"
else
  echo "::warning title=No maximised screenshot::System Events could not press the green button: $err"
fi
