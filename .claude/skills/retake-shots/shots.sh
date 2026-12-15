#!/bin/bash
# Take the AppStream screenshots in screenshots/ from this checkout's build.
#
#   shots.sh OUT [MDV]
#
# Writes OUT/<view>.png for each view and a contact sheet, OUT/sheet.png. MDV
# is the binary to run, build/mdv by default (run `make build` first). Nothing
# here touches your own settings, session or display: mdv runs on its own X
# display, in a sandbox whose home is a temporary folder.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
repo=$(git -C "$here" rev-parse --show-toplevel)
[ $# -ge 1 ] || { sed -n '4p' "$0"; exit 2; }
mkdir -p "$1"
out=$(cd "$1" && pwd)
mdv=$(realpath "${2:-$repo/build/mdv}")
[ -x "$mdv" ] || { echo "No mdv at $mdv: run make build"; exit 1; }

for tool in xvfb-run bwrap xdotool import magick montage; do
  command -v $tool >/dev/null || { echo "Missing: $tool"; exit 1; }
done
[ -n "$(fc-list Comfortaa)" ] || { echo "Missing: the Comfortaa font"; exit 1; }
[ -f /usr/share/color-schemes/BreezeDark.colors ] || { echo "Missing: the Breeze colour schemes"; exit 1; }

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work"/{home,raw}

# The real /tmp stays visible (read-only) inside the sandbox: xvfb-run keeps the
# display's cookie there, and Debian's Xvfb refuses clients without it. mdv
# gets its own runtime and temp folders in the throwaway home instead.
#
# shot NAME WIDTH HEIGHT CONF FILES [key | @x,y | wait | center]...
# mdv runs at 2x as a user called ada, with the examples in ~/examples, opening
# FILES (space-separated, relative to ~/examples; empty for none). CONF is
# extra mdv.conf content. After the window opens, each key is pressed and each
# @x,y clicked, in turn; "wait" pauses a second, and "center" moves the newest
# window (a dialog) to the middle of the screen, since there is no window
# manager to place it.
shot() {
  local name=$1 w=$2 h=$3 conf=$4 files=$5; shift 5
  rm -rf "$work/home"; mkdir -p "$work/home/.config/gesslar" "$work/home/.tmp"
  mkdir -m 700 "$work/home/.run"
  cp -r "$repo/examples" "$work/home/examples"
  cp /usr/share/color-schemes/BreezeDark.colors "$work/home/.config/kdeglobals"
  cat > "$work/home/.config/gesslar/mdv.conf" <<CONF
[fonts]
prose=Comfortaa
prose.size=12
$conf
CONF
  timeout -k 5 60 xvfb-run -a -s "-screen 0 ${w}x${h}x24" \
    bwrap --ro-bind / / --dev-bind /dev /dev --proc /proc --tmpfs /home \
    --bind "$work/home" /home/ada --bind "$work/raw" /home/raw --ro-bind "$mdv" /home/mdv \
    --setenv HOME /home/ada --setenv XDG_CONFIG_HOME /home/ada/.config \
    --setenv XDG_DATA_HOME /home/ada/.local/share --setenv XDG_CACHE_HOME /home/ada/.cache \
    --setenv XDG_RUNTIME_DIR /home/ada/.run --setenv TMPDIR /home/ada/.tmp \
    --unsetenv WAYLAND_DISPLAY --unsetenv DBUS_SESSION_BUS_ADDRESS \
    --setenv QT_QPA_PLATFORM xcb --setenv QT_QPA_PLATFORMTHEME kde --setenv QT_SCALE_FACTOR 2 \
    --setenv XDG_CURRENT_DESKTOP KDE --setenv KDE_SESSION_VERSION 6 --chdir /home/ada/examples \
    /bin/bash -c '
      set -eo pipefail
      name=$1 w=$2 h=$3 files=$4; shift 4
      /home/mdv $files & mdv=$!
      trap "kill $mdv" EXIT
      # Waits for the window. The 60-second limit above covers it never opening.
      xdotool search --sync --onlyvisible --name mdv >/dev/null; sleep 2
      win=$(xdotool search --onlyvisible --name mdv | tail -1)
      xdotool windowmove $win 0 0 windowsize $win $w $h; sleep .5
      xdotool getwindowgeometry $win | grep -q "Geometry: ${w}x$h\$"
      xdotool windowfocus $win; xdotool mousemove $((w / 2)) $((h - 10))
      for step; do
        case $step in
          wait) sleep 1;;
          center)
            top=$(xdotool search --onlyvisible --name . | tail -1)
            eval "$(xdotool getwindowgeometry --shell $top)"
            xdotool windowmove $top $(((w - WIDTH) / 2)) $(((h - HEIGHT) / 2));;
          @*) at=${step#@}; xdotool mousemove ${at%,*} ${at#*,} click 1;;
          *) xdotool key $step;;
        esac
        sleep .6
      done
      sleep 1
      import -window root /home/raw/$name.png' _ "$name" "$w" "$h" "$files" "$@" </dev/null ||
    { echo "Failed to take $name: mdv's window didn't open, or didn't respond"; exit 1; }
  magick "$work/raw/$name.png" -alpha off -strip -define png:compression-level=9 "$out/$name.png"
  echo "$name.png"
}

dark='[theme]
followSystem=false
content=blackboard'

# The default screenshot: code in every colour, with the outline beside it.
shot syntax-highlighting 1800 1400 "$dark
[outline]
showByDefault=true
width=240" "syntax-highlighting.md elements.md" ctrl+Prior @150,456

# Tables, quotes and code, from the outline. (The outline stays open: hiding
# it rewraps the page, and mdv doesn't keep the place when it does.)
shot elements 1800 1400 "$dark
[outline]
showByDefault=true
width=240" "syntax-highlighting.md elements.md" @120,876

# The window with nothing open.
shot empty 1540 1080 "$dark" ""

# Preferences over an empty window, following the system's light/dark setting.
shot preferences 1540 1080 '[theme]
followSystem=true
light=cherry-adjacent
dark=blackboard' "" ctrl+comma wait center

montage "$out"/{syntax-highlighting,elements,preferences,empty}.png -tile 2x2 -geometry 800x+6+6 "$out/sheet.png"
echo "Contact sheet: $out/sheet.png"
