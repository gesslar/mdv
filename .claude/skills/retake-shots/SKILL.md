---
name: retake-shots
description: Retake mdv's screenshots in screenshots/, which Linux software centres show through the AppStream metainfo. Use when a release changes how the app looks, a bundled theme changes, or a screenshot should show something new.
---

# Retake the screenshots

`resources/dev.gesslar.mdv.metainfo.xml.in` points software centres (Flathub,
GNOME Software, Discover) at `screenshots/*.png` **on the release tag**, so new
screenshots go into the release PR, before the tag exists. They are taken from
this checkout's build, not a released package.

| View                  | Pixels      | Shows                                                                   |
| --------------------- | ----------- | ----------------------------------------------------------------------- |
| `syntax-highlighting` | 1800 × 1400 | `examples/syntax-highlighting.md` at JavaScript, outline open (default) |
| `elements`            | 1800 × 1400 | `examples/elements.md` at Tables, picked in the outline                 |
| `preferences`         | 1540 × 1080 | Preferences over an empty window, following the system light/dark      |
| `empty`               | 1540 × 1080 | The window with nothing open                                            |

All four are Blackboard, Breeze Dark, Comfortaa for prose at 12 pt and the
default mono font, at 2× scale. `empty.png` isn't in the metainfo today.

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
   .claude/skills/retake-shots/shots.sh OUT
   ```

   About a minute. Each view runs on its own Xvfb display, in a bubblewrap
   sandbox whose home is a temporary folder, so your settings, session and
   display are never touched (see the "Isolate private desktop sessions" note
   in your global CLAUDE.md). The status bar shows `/home/ada/examples/...`.

3. Look at the contact sheet, `OUT/sheet.png`, then at each image full size.
   Check that the right tab is active, the outline row is selected, the
   Preferences dialog sits in the middle, and nothing is cut off.

4. Show the user before copying anything: these are public. Then copy the
   views that changed into `screenshots/` and commit them in the release PR.

5. If a picture now shows something different, update its `<caption>` in
   `resources/dev.gesslar.mdv.metainfo.xml.in`.

## Good to know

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
  view by adding a `shot` line; the comment above `shot()` describes it.
- m-d-v.app has its own `retake-shots` skill for the site's images, in every
  theme on Linux and Windows. This one is only the four AppStream images.
