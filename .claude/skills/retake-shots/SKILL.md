---
name: retake-shots
description: Retake mdv's screenshots in screenshots/, which Linux software centres show through the AppStream metainfo: the same four views in each of the two default themes. Use when a release changes how the app looks, a default theme changes, or a screenshot should show something new.
---

# Retake the screenshots

`screenshots/` holds the same four views of mdv in each of the two default
themes, Suit and Tie (light) and Tuxedo (dark), one folder per theme, named by
the theme's id:

```
screenshots/suit-and-tie/syntax-highlighting.png
screenshots/suit-and-tie/elements.png
screenshots/suit-and-tie/preferences.png
screenshots/suit-and-tie/empty.png
screenshots/tuxedo/...
```

`resources/dev.gesslar.mdv.metainfo.xml.in` points software centres (Flathub,
GNOME Software, Discover) at them **on the release tag**, so new screenshots go
into the release PR, before the tag exists. Each view is listed twice, Suit and
Tie first; the default picture is `suit-and-tie/syntax-highlighting.png`.
`empty.png` isn't in the metainfo today. They are taken from this checkout's
build, not a released package.

| View                  | Pixels      | Shows                                                                 |
| --------------------- | ----------- | --------------------------------------------------------------------- |
| `syntax-highlighting` | 1800 × 1400 | `examples/syntax-highlighting.md` at JavaScript, outline open         |
| `elements`            | 1800 × 1400 | `examples/elements.md` at Tables, picked in the outline               |
| `preferences`         | 1540 × 1080 | Preferences over an empty window, following the system light/dark    |
| `empty`               | 1540 × 1080 | The window with nothing open                                          |

Every view uses Comfortaa for prose at 12 pt and the default mono font, at 2×
scale. The desktop's colours are Breeze Light for a light theme and Breeze Dark
for a dark one, so the window around the page matches it.

In the first two views the theme is the one picked by hand. `preferences` shows
the theme and its partner as the light/dark pair, which for the two defaults is
each other. `preferences` and `empty` have no document in them.

The script can take any bundled theme, or all of them, but only the two
defaults are kept in the repository. Which themes the software centres show is
the owner's choice: ask before changing it.

## What the machine needs

Fedora with KDE Plasma (for the Breeze style and colour schemes), a built mdv,
and:

```sh
sudo dnf install xorg-x11-server-Xvfb bubblewrap xdotool ImageMagick aajohan-comfortaa-fonts
```

`shots.sh` names anything missing and stops.

## Steps

1. `make build`, so `build/mdv` is the code being released.

2. Take the shots into a scratch folder:

   ```sh
   .claude/skills/retake-shots/shots.sh OUT              # the two defaults
   .claude/skills/retake-shots/shots.sh OUT blackboard   # only the ones named
   .claude/skills/retake-shots/shots.sh OUT all          # every bundled theme
   ```

   About a minute for the two, a few for all, four themes at a time. Each
   view runs on its own Xvfb display, in a bubblewrap sandbox whose home is a
   temporary folder, so your settings, session and display are never touched
   (see the
   "Isolate private desktop sessions" note in your global CLAUDE.md). The
   status bar shows `/home/ada/examples/...`. `MDV=/path/to/mdv` runs another
   binary.

3. Look at `OUT/sheet.png`, which has the first view of every theme, then at
   each theme's own `OUT/<theme>/sheet.png`, then at each image full size.
   Check that the right tab is active, the outline row is selected, the
   Preferences dialog sits in the middle and names the right pair, and nothing
   is cut off.

4. Show the user before copying anything: these are public. Then copy the
   two default themes' images into `screenshots/` (not the `sheet.png` files)
   and commit.

5. If a picture now shows something different, update its `<caption>` in
   `resources/dev.gesslar.mdv.metainfo.xml.in`. If the default themes
   themselves change, the folder names in the metainfo and in `shots.sh`
   change with them.

## Good to know

- `all` takes the themes in `resources/themes/*.content.json`, so a new
  bundled theme is taken without touching the script. Give it a partner in
  `partner_of()`; without one it is paired with the default of the other kind.
- There is no window manager, so no title bar: shots start at the menu bar,
  like the ones on m-d-v.app. The Preferences dialog is moved to the middle by
  the script's `center` step, since nothing else places it.
- The views click outline rows at fixed positions (`@x,y` steps): JavaScript in
  the first, Tables in the second. If the examples gain or lose headings above
  those, or the outline's row height changes, move the click.
- `elements` keeps the outline open. Hiding it rewraps the page and mdv doesn't
  keep the reading position when that happens (full screen does), so the view
  drifts past the heading.
- Steps run in order after the window opens: a key name (`ctrl+Prior`, `F9`),
  `@x,y` to click, `wait` for a second, `center` for the newest window. Add a
  view by adding a `shot` line in `views()`; the comment above `shot()`
  describes it.
- m-d-v.app has its own `retake-shots` skill for the site's images, on Linux
  and Windows.
