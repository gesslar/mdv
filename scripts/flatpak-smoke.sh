#!/usr/bin/env bash
#
# flatpak-smoke.sh — install a .flatpak bundle and start it under Xvfb, failing
# if mdv exits early or never maps a window. Needs flatpak, Xvfb and xwininfo
# on the host. From the repo root:
#
#   FLATPAK_USER_DIR=~/.cache/mdv-flatpak scripts/flatpak-smoke.sh dist/mdv-<version>-x86_64.flatpak
#
# FLATPAK_USER_DIR picks the Flatpak installation to use. Point it at the
# runtime cache docker/dist.sh builds with (~/.cache/mdv-flatpak) so the KDE
# runtime is already there; unset, a throwaway installation is used and the
# runtime is downloaded from Flathub, and the whole installation is deleted
# afterwards. Either way the app is removed afterwards, and it runs with its own
# home folder, so your Flatpak installation and mdv's settings and recent files
# are never touched.
set -euo pipefail

BUNDLE="$(readlink -f "$1")"
[ -f "$BUNDLE" ] || { echo "flatpak-smoke.sh: $1 not found" >&2; exit 1; }
APP=dev.gesslar.mdv

THROWAWAY=
if [ -z "${FLATPAK_USER_DIR:-}" ]; then
  FLATPAK_USER_DIR="$(mktemp -d)"
  THROWAWAY=$FLATPAK_USER_DIR
  echo "using a throwaway Flatpak installation; the KDE runtime is downloaded"
fi
export FLATPAK_USER_DIR

# The app's home: Flatpak keeps an app's settings and data under
# $HOME/.var/app/<id>, so a separate HOME keeps the test away from yours.
TESTHOME="$(mktemp -d)"
LOG="$(mktemp)"
XVFB=
cleanup() {
  set +e # every step runs, even when an earlier one fails
  [ -n "$XVFB" ] && kill "$XVFB" 2>/dev/null
  flatpak --user uninstall -y --noninteractive "$APP" >/dev/null 2>&1
  rm -rf "$TESTHOME" "$LOG"
  [ -n "$THROWAWAY" ] && rm -rf "$THROWAWAY"
  return 0
}
trap cleanup EXIT

flatpak --user remote-add --if-not-exists flathub https://flathub.org/repo/flathub.flatpakrepo
flatpak --user install -y --noninteractive "$BUNDLE" >/dev/null
echo "installed $(flatpak --user info "$APP" | sed -nE 's/^ *(Version|Runtime): */\1 /p' | tr '\n' ' ')"

Xvfb :98 -screen 0 1000x700x24 >/dev/null 2>&1 &
XVFB=$!
sleep 2
# Only the virtual X display: with a Wayland session in the environment, the
# sandbox would open mdv there instead (the manifest prefers Wayland).
unset WAYLAND_DISPLAY WAYLAND_SOCKET
export DISPLAY=:98 XDG_SESSION_TYPE=x11

HOME="$TESTHOME" flatpak --user run "$APP" "$PWD/README.md" >"$LOG" 2>&1 &
PID=$!
sleep 15

if ! kill -0 "$PID" 2>/dev/null; then
  rc=0; wait "$PID" || rc=$?
  echo "flatpak-smoke.sh: mdv exited early (status $rc). Its output:" >&2
  head -40 "$LOG" >&2
  exit 1
fi
if ! xwininfo -root -tree | grep -q '("mdv" '; then
  echo "flatpak-smoke.sh: mdv is running but has no window. Its output:" >&2
  head -40 "$LOG" >&2
  exit 1
fi
HOME="$TESTHOME" flatpak kill "$APP" 2>/dev/null || kill "$PID"
echo "mdv started and opened its window"
