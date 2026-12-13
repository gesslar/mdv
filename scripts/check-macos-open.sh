#!/usr/bin/env bash
# Check that clicking a Markdown file on a Mac can open it in mdv.
#
#   scripts/check-macos-open.sh build/mdv.app
#
# Finder doesn't pass the file on the command line. It asks macOS which apps
# take the file, from their Info.plist, starts the one chosen, and sends it the
# file as a message. So this:
#   1. asks macOS for the apps that open each kind of Markdown file, and looks
#      for this mdv among them;
#   2. opens a file with mdv closed, and another with it running, through
#      macOS's own `open`, and waits for each to turn up in mdv's recent files,
#      where only a document that really opened is listed.
#
# Keep the app out of temporary folders: macOS never offers one from there.
#
# macOS lists only one copy of an app, so any other mdv it knows of is taken off
# its list for the check.
#
# mdv has to be closed first. That list, and your own recent files and
# preferences, are put back at the end.
set -euo pipefail

app=${1:?usage: check-macos-open.sh <mdv.app>}
app=$(cd "$app" && pwd -P)
binary="$app/Contents/MacOS/mdv"
[ -x "$binary" ] || { echo "no Contents/MacOS/mdv in $app" >&2; exit 2; }

# One already running would be sent the first file too, and the check with mdv
# closed would prove nothing.
if pgrep -x mdv >/dev/null; then
  echo "mdv is running: close it and try again" >&2
  exit 2
fi

lsregister=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
settings=com.gesslar.mdv  # where QSettings keeps them on macOS
docs=$(cd "$(mktemp -d)" && pwd -P)
had_settings=no  # if mdv has never run here
if defaults read "$settings" >/dev/null 2>&1; then
  had_settings=yes
  defaults export "$settings" "$docs/settings.plist"
fi
restore() {
  if pkill -f "$binary"; then sleep 1; fi
  defaults delete "$settings" 2>/dev/null || true
  if [ "$had_settings" = yes ]; then
    defaults import "$settings" "$docs/settings.plist"
  fi
  while IFS= read -r copy; do "$lsregister" -f "$copy" || true; done < "$docs/copies"
  rm -rf "$docs"
}
: > "$docs/copies"
trap restore EXIT

apps_for() {  # <file>: the apps macOS offers for it, one path per line
  osascript -l JavaScript -e '
    ObjC.import("AppKit");
    function run(argv) {
      const found = $.NSWorkspace.sharedWorkspace.URLsForApplicationsToOpenURL(
        $.NSURL.fileURLWithPath(argv[0]));
      const paths = [];
      for (let i = 0; i < found.count; i++)
        paths.push(ObjC.unwrap(found.objectAtIndex(i).path));
      return paths.join("\n");
    }' "$1"
}

# What Finder does by itself when an app is copied to Applications.
"$lsregister" -f "$app"

for ext in md markdown mkd; do
  echo '# check' > "$docs/type.$ext"
  # Each copy taken off the list can bring up the next.
  for _ in 1 2 3 4 5; do
    apps=$(apps_for "$docs/type.$ext")
    others=$(grep '/mdv\.app$' <<<"$apps" | grep -Fxv "$app" || true)
    [ -n "$others" ] || break
    while IFS= read -r copy; do
      echo "(leaving out another copy: $copy)"
      echo "$copy" >> "$docs/copies"
      "$lsregister" -u "$copy" || true
    done <<<"$others"
    "$lsregister" -f "$app"
  done
  grep -Fxq "$app" <<<"$apps" || {
    echo "macOS does not offer $app for .$ext files. It offers:" >&2
    echo "${apps:-(nothing)}" >&2
    exit 1
  }
  echo "macOS offers mdv for .$ext files"
done

opens() {  # <file name> <what is being checked>
  echo '# check' > "$docs/$1"
  open -a "$app" "$docs/$1"
  for _ in $(seq 1 30); do
    if defaults read "$settings" 2>/dev/null | grep -Fq "$1"; then
      echo "opened a file $2"
      return
    fi
    sleep 1
  done
  echo "mdv did not open a file $2" >&2
  exit 1
}
opens "mdv-check-$$-cold.md" "with mdv closed"
opens "mdv-check-$$-running.md" "with mdv already running"
