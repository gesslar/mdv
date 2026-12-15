---
name: retake-shots
description: Retake mdv's screenshots in screenshots/, the same four views in every bundled theme. Linux software centres show four of them through the AppStream metainfo. Use when a release changes how the app looks, a bundled theme is added or changes, or a screenshot should show something new.
---

# Retake the screenshots

`screenshots/` holds the same four views of mdv in every bundled theme, one
folder per theme, named by the theme's id:

```
screenshots/suit-and-tie/syntax-highlighting.png
screenshots/suit-and-tie/elements.png
screenshots/suit-and-tie/preferences.png
screenshots/suit-and-tie/empty.png
screenshots/tuxedo/...
```

They are taken from this checkout's build, not a released package.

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
the theme and its partner as the light/dark pair (Suit and Tie with Tuxedo,
Whiteboard with Blackboard, Sky diving with Corporate, Cherry adjacent with
Bubblegum Goth). `preferences` and `empty` have no document in them, so between
themes of one kind they differ little or not at all.

## The four the software centres show

`resources/dev.gesslar.mdv.metainfo.xml.in` points software centres (Flathub,
GNOME Software, Discover) at the four images directly in `screenshots/`
(`screenshots/syntax-highlighting.png` and so on) **on the release tag**, so
new ones go into the release PR, before the tag exists. They are the same four
views in one theme, Blackboard today, as taken for the last release that
changed them. `empty.png` isn't in the metainfo today.

To refresh them, or to have the software centres show another theme, copy that
theme's four over them. Which theme it is, is the owner's choice: ask before
changing it.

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
   .claude/skills/retake-shots/shots.sh OUT              # every bundled theme
   .claude/skills/retake-shots/shots.sh OUT tuxedo       # only the ones named
   ```

   A minute or two for all of them, four themes at a time. Each view runs on
   its own Xvfb display, in a bubblewrap sandbox whose home is a temporary
   folder, so your settings, session and display are never touched (see the
   "Isolate private desktop sessions" note in your global CLAUDE.md). The
   status bar shows `/home/ada/examples/...`. `MDV=/path/to/mdv` runs another
   binary.

3. Look at `OUT/sheet.png`, which has the first view of every theme, then at
   each theme's own `OUT/<theme>/sheet.png`, then at each image full size.
   Check that the right tab is active, the outline row is selected, the
   Preferences dialog sits in the middle and names the right pair, and nothing
   is cut off.

4. Show the user before copying anything: these are public. Then copy the
   theme folders that changed into `screenshots/` (the images, not the
   `sheet.png` files), and the four for the software centres if their theme
   changed, and commit.

5. If a software-centre picture now shows something different, update its
   `<caption>` in `resources/dev.gesslar.mdv.metainfo.xml.in`.

## Good to know

- The themes come from `resources/themes/*.content.json`, so a new bundled
  theme is taken without touching the script. Give it a partner in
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
