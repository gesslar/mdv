#!/bin/bash
# Take the screenshots in screenshots/ from this checkout's build: the same
# four views in each of the two default themes, or in any bundled theme.
#
#   shots.sh OUT [THEME... | all]
#
# Writes OUT/<theme>/<view>.png for each view, a contact sheet per theme,
# OUT/<theme>/sheet.png, and one of every theme's first view, OUT/sheet.png.
# THEME is a bundled theme's id. With none given, the two defaults are taken,
# suit-and-tie and tuxedo, which are the ones kept in screenshots/; "all" takes
# every theme in resources/themes. Several run at a time. The binary is
# build/mdv (run `make build` first), or $MDV. Nothing here touches your own
# settings, session or display: mdv runs on its own X display, in a sandbox
# whose home is a temporary folder.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
repo=$(git -C "$here" rev-parse --show-toplevel)
[ $# -ge 1 ] || { sed -n '5p' "$0"; exit 2; }
mkdir -p "$1"
out=$(cd "$1" && pwd)
shift
mdv=$(realpath "${MDV:-$repo/build/mdv}")
[ -x "$mdv" ] || { echo "No mdv at $mdv: run make build"; exit 1; }

themes=("$@")
[ ${#themes[@]} -gt 0 ] || themes=(suit-and-tie tuxedo)
if [ "${themes[*]}" = all ]; then
  themes=()
  for file in "$repo"/resources/themes/*.content.json; do
    themes+=("$(basename "$file" .content.json)")
  done
fi
for theme in "${themes[@]}"; do
  [ -f "$repo/resources/themes/$theme.content.json" ] || { echo "No bundled theme called $theme"; exit 1; }
done

for tool in xvfb-run bwrap xdotool import magick montage; do
  command -v $tool >/dev/null || { echo "Missing: $tool"; exit 1; }
done
[ -n "$(fc-list Comfortaa)" ] || { echo "Missing: the Comfortaa font"; exit 1; }
for scheme in BreezeDark BreezeLight; do
  [ -f /usr/share/color-schemes/$scheme.colors ] || { echo "Missing: the Breeze colour schemes"; exit 1; }
done

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# "light" or "dark", from the theme's own file.
kind_of() { sed -n 's/^ *"type": *"\(.*\)",*$/\1/p' "$repo/resources/themes/$1.content.json"; }

# The theme each one is paired with in Preferences, where one is shown for
# light and one for dark. A theme that isn't listed here is paired with the
# default of the other kind.
partner_of() {
  case $1 in
    suit-and-tie) echo tuxedo;; tuxedo) echo suit-and-tie;;
    whiteboard) echo blackboard;; blackboard) echo whiteboard;;
    sky-diving) echo corporate;; corporate) echo sky-diving;;
    cherry-adjacent) echo bubblegum-goth;; bubblegum-goth) echo cherry-adjacent;;
    *) [ "$(kind_of "$1")" = light ] && echo tuxedo || echo suit-and-tie;;
  esac
}

# The real /tmp stays visible (read-only) inside the sandbox: xvfb-run keeps the
# display's cookie there, and Debian's Xvfb refuses clients without it. mdv
# gets its own runtime and temp folders in the throwaway home instead.
#
# shot THEME NAME WIDTH HEIGHT CONF FILES [key | @x,y | wait | center]...
# mdv runs at 2x as a user called ada, with the examples in ~/examples, opening
# FILES (space-separated, relative to ~/examples; empty for none). CONF is
# extra mdv.conf content. The desktop's colours are Breeze Light for a light
# THEME and Breeze Dark for a dark one, so the window around the page matches
# it. The X display is the first free one from $display up. After the window
# opens, each key is pressed and each
# @x,y clicked, in turn; "wait" pauses a second, and "center" moves the newest
# window (a dialog) to the middle of the screen, since there is no window
# manager to place it.
shot() {
  local theme=$1 name=$2 w=$3 h=$4 conf=$5 files=$6; shift 6
  local home="$work/$theme/home" raw="$work/$theme/raw" scheme=BreezeDark
  [ "$(kind_of "$theme")" = light ] && scheme=BreezeLight
  rm -rf "$home"; mkdir -p "$home/.config/gesslar" "$home/.tmp" "$raw" "$out/$theme"
  mkdir -m 700 "$home/.run"
  cp -r "$repo/examples" "$home/examples"
  cp /usr/share/color-schemes/$scheme.colors "$home/.config/kdeglobals"
  cat > "$home/.config/gesslar/mdv.conf" <<CONF
[fonts]
prose=Comfortaa
prose.size=12
$conf
CONF
  timeout -k 5 60 xvfb-run -a -n "$display" -s "-screen 0 ${w}x${h}x24" \
    bwrap --ro-bind / / --dev-bind /dev /dev --proc /proc --tmpfs /home \
    --bind "$home" /home/ada --bind "$raw" /home/raw --ro-bind "$mdv" /home/mdv \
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
    { echo "Failed to take $theme/$name: mdv's window didn't open, or didn't respond"; exit 1; }
  magick "$raw/$name.png" -alpha off -strip -define png:compression-level=9 "$out/$theme/$name.png"
  echo "$theme/$name.png"
}

# The four views, in one theme.
views() {
  local theme=$1 light dark
  local picked="[theme]
followSystem=false
content=$theme"
  if [ "$(kind_of "$theme")" = light ]; then
    light=$theme dark=$(partner_of "$theme")
  else
    dark=$theme light=$(partner_of "$theme")
  fi

  # The default screenshot: code in every colour, with the outline beside it.
  shot "$theme" syntax-highlighting 1800 1400 "$picked
[outline]
showByDefault=true
width=240" "syntax-highlighting.md elements.md" ctrl+Prior @150,456

  # Tables, quotes and code, from the outline. (The outline stays open: hiding
  # it rewraps the page, and mdv doesn't keep the place when it does.)
  shot "$theme" elements 1800 1400 "$picked
[outline]
showByDefault=true
width=240" "syntax-highlighting.md elements.md" @120,876

  # The window with nothing open.
  shot "$theme" empty 1540 1080 "$picked" ""

  # Preferences over an empty window, following the system's light/dark
  # setting, with the theme and its partner as the pair.
  shot "$theme" preferences 1540 1080 "[theme]
followSystem=true
light=$light
dark=$dark" "" ctrl+comma wait center

  montage "$out/$theme"/{syntax-highlighting,elements,preferences,empty}.png \
    -tile 2x2 -geometry 800x+6+6 "$out/$theme/sheet.png"
}

# Four themes at a time: each view has its own display and its own home. Each
# theme looks for a free display in a range of its own, since two xvfb-runs
# that look at the same moment can settle on the same number. Each batch is
# waited for by process id, so none is missed or counted twice.
failed=0
display=200
pids=()
finish_batch() {
  local pid
  for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
  pids=()
}
for theme in "${themes[@]}"; do
  display=$((display + 10))
  views "$theme" &
  pids+=($!)
  [ ${#pids[@]} -lt 4 ] || finish_batch
done
finish_batch
[ $failed -eq 0 ] || { echo "Some views failed; see above"; exit 1; }

first=()
for theme in "${themes[@]}"; do first+=("$out/$theme/syntax-highlighting.png"); done
montage "${first[@]}" -tile 2x -geometry 800x+6+6 "$out/sheet.png"
echo "Contact sheets: $out/sheet.png and $out/<theme>/sheet.png"
