#!/usr/bin/env bash
#
# appimage-smoke.sh — start a packaged AppImage on a clean system and fail if
# it exits early. Run it inside a container, from the repo root:
#
#   docker run --rm -v "$PWD:/w" -w /w ubuntu:22.04 \
#     bash scripts/appimage-smoke.sh dist/mdv-<version>-x86_64.AppImage
#
# The release workflow runs it twice: on Ubuntu 22.04 (older than the build
# container, so AppRun uses the bundled glibc; AppImageHub tests there too) and
# on the Fedora release it was built on (AppRun uses the host's glibc). Works
# with apt or dnf.
#
# It opens README.md under Xvfb and checks that mdv is still running after
# 10 seconds and has mapped a window.
set -euo pipefail

APPIMAGE="$(readlink -f "$1")"
[ -f "$APPIMAGE" ] || { echo "appimage-smoke.sh: $1 not found" >&2; exit 1; }

if command -v apt-get >/dev/null; then
  export DEBIAN_FRONTEND=noninteractive
  apt-get update -qq >/dev/null
  apt-get install -y -qq xvfb x11-utils >/dev/null
else
  dnf install -y -q --setopt=install_weak_deps=False xorg-x11-server-Xvfb xwininfo >/dev/null 2>&1
fi
echo "host $(getconf GNU_LIBC_VERSION)"

Xvfb :99 -screen 0 1000x700x24 >/dev/null 2>&1 &
sleep 2
export DISPLAY=:99 APPIMAGE_EXTRACT_AND_RUN=1

LOG="$(mktemp)"
"$APPIMAGE" README.md >"$LOG" 2>&1 &
PID=$!
sleep 10

if ! kill -0 "$PID" 2>/dev/null; then
  rc=0; wait "$PID" || rc=$?
  echo "appimage-smoke.sh: mdv exited early (status $rc). Its output:" >&2
  grep -v '^Fontconfig warning' "$LOG" | head -40 >&2
  exit 1
fi
if ! xwininfo -root -tree | grep -q '("mdv" "mdv")'; then
  echo "appimage-smoke.sh: mdv is running but has no window" >&2
  exit 1
fi
kill "$PID"
echo "mdv started and opened its window"
