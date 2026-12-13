#!/usr/bin/env bash
# Check that the app bundle in a macOS disk image can run on its own.
#
#   scripts/check-macos-app.sh dist/mdv-<version>-macos-<arch>.dmg
#
# On a user's Mac there is no Qt installed to fall back on, so every library
# that mdv, Qt's frameworks and the plugins load has to be inside the bundle
# or part of macOS. One that is linked but not bundled otherwise builds and
# packs cleanly and then fails on launch.
#
# Checks, on the image's own copy of the app:
#   1. Read each binary's load commands (otool -L) and find every library it
#      names inside the bundle or under /usr/lib and /System.
#   2. Start it with --version, then open a document in it and check it is
#      still running. Hide the build machine's Qt first (the release workflow
#      does), or the binary could quietly load Qt from there instead.
#   3. Open a document the way Finder does (check-macos-open.sh).
#   4. If it carries a Developer ID signature, ask Gatekeeper (spctl) whether
#      it would let the app run, as on a user's Mac.
set -euo pipefail

dmg=${1:?usage: check-macos-app.sh <disk image>}
mnt=$(mktemp -d)
hdiutil attach -nobrowse -readonly -mountpoint "$mnt" "$dmg" >/dev/null
trap 'hdiutil detach -quiet "$mnt" || true' EXIT

app="$mnt/mdv.app"
contents="$app/Contents"
[ -x "$contents/MacOS/mdv" ] || { echo "no mdv.app/Contents/MacOS/mdv in $dmg" >&2; exit 2; }

missing=0
while IFS= read -r -d '' file; do
  file -b "$file" | grep -q Mach-O || continue
  # A library's own name is listed among what it loads, but it never loads
  # itself through it; macdeployqt leaves that name pointing at the folder
  # it worked in, which ends in this same path inside mdv.app. Skip it.
  rel=${file#"$app"/}
  # otool -L prints a header line ending in ":" (the file's path) before the
  # libraries a file loads, and one per architecture for a universal binary;
  # the rest are the libraries it loads.
  while read -r dep _; do
    [[ $dep == */mdv.app/"$rel" ]] && continue
    case "$dep" in
      /usr/lib/*|/System/*) continue ;;
      @rpath/*)           path="$contents/Frameworks/${dep#@rpath/}" ;;
      @executable_path/*) path="$contents/MacOS/${dep#@executable_path/}" ;;
      @loader_path/*)     path="$(dirname "$file")/${dep#@loader_path/}" ;;
      *)                  path="" ;;
    esac
    [ -n "$path" ] && [ -e "$path" ] && continue
    echo "MISSING: $dep (loaded by ${file#"$app"/})"
    missing=1
  done < <(otool -L "$file" | grep -v ':$')
done < <(find "$app" -type f -print0)
[ "$missing" -eq 0 ] || { echo "the app bundle is not self-contained" >&2; exit 1; }
echo "every library mdv loads is in the bundle or part of macOS"

# perl's alarm stands in for timeout(1), which macOS doesn't ship.
out=$(perl -e 'alarm 30; exec @ARGV' "$contents/MacOS/mdv" --version 2>&1) || {
  echo "mdv --version failed: $out" >&2; exit 1; }
echo "mdv --version: $out"

# --version exits before any window exists. Open a document for real, on the
# real display, and check mdv is still running a few seconds later. With a
# Developer ID signature this runs under the hardened runtime, as users get.
doc=$(mktemp -d)/check.md
printf '# check\n\n```sh\necho hi\n```\n' > "$doc"
"$contents/MacOS/mdv" "$doc" > /dev/null 2>&1 &
pid=$!
sleep 8
if kill -0 "$pid" 2>/dev/null; then
  kill "$pid"
  echo "mdv opened a document and was still running after 8 seconds"
else
  rc=0; wait "$pid" || rc=$?
  echo "mdv exited (status $rc) within 8 seconds of opening a document" >&2
  exit 1
fi

# From a copy where apps are installed: macOS doesn't offer one that is in a
# temporary folder, where the image is mounted.
mkdir -p "$HOME/Applications"
installed=$(mktemp -d "$HOME/Applications/mdv-check.XXXXXX")
trap 'rm -rf "$installed"; hdiutil detach -quiet "$mnt" || true' EXIT
cp -R "$app" "$installed/mdv.app"
"$(dirname "$0")/check-macos-open.sh" "$installed/mdv.app"

# An ad hoc build has nothing for Gatekeeper to accept. Only the verdict and
# its source are printed (--verbose=1): higher levels name the certificate's
# owner.
if codesign -d --verbose=2 "$app" 2>&1 | grep -q '^Authority=Developer ID Application'; then
  spctl --assess --type execute --verbose "$app"
else
  echo "ad hoc signature: Gatekeeper check skipped"
fi
