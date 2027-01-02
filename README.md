# mdv

A fast, minimal desktop Markdown viewer built with Qt 6 and C++.

## Install

mdv is available for Windows, Linux, and macOS. For installation instructions,
see the [mdv website](https://m-d-v.app) or download from the
[latest release](https://github.com/gesslar/mdv/releases/latest/).

### Authentic

The packages and repositories are signed with the key published at
[gesslar/Maint](https://github.com/gesslar/Maint/blob/main/keys/gesslar.dev.asc)
(fingerprint `CB2E 0395 9ADC 73D7 54EB A1E4 50B7 A915 731D 8FD4`).

## Features

- **Markdown rendering** — CommonMark + GitHub-flavored (tables, task lists,
  strikethrough, autolinks) via [md4c](https://github.com/mity/md4c)
- **Automatic syntax highlighting** for fenced code blocks via
  [KSyntaxHighlighting](https://invent.kde.org/frameworks/syntax-highlighting),
  colored from the active theme. Add languages it doesn't know with TextMate
  grammars (see [GRAMMARS.md](docs/GRAMMARS.md))
- **Copy button on code blocks** — hover a code block and click the button at
  its top-right corner to copy the code
- **Inline images** from local files — `![alt](path.png)` resolves relative to
  the document (absolute paths work too); remote URLs aren't fetched, in keeping
  with offline-only viewing
- **Front matter** — the `---` block of metadata some documents open with shows
  as a Properties panel above the text: a single line you can expand, or hide
  from the View menu, with its own row in the outline. Nested objects and lists
  of them open as a tree
- **Content themes** — swappable color/spacing themes for the rendered
  document; eight bundled as four light/dark pairs, following the system's
  light or dark setting by default, and you can author your own
  (see [THEMING.md](docs/THEMING.md))
- **Tabs and splits** — open documents in tabs, split a group right or down,
  drag tabs between groups. One document on its own shows without a tab
- **Live updates** — an open file that changes on disk is shown again by itself.
  A tab's name turns green when its file was updated while you were on another
  tab, and red when the file was deleted. The path at the bottom of the window
  turns red too
- **Outline** — the document's headings in a side panel; click one to go there
- **Find** — with match case, whole word and regular expressions
- **Drag-and-drop** — drop markdown files onto the window to open them
- **Recent files** — with reopen-last-closed and reopen-all
- **Open in Editor** — `Ctrl+Shift+E`, or a middle click on the page, opens the
  document in your system's editor for Markdown or plain text, or in one you
  name in Preferences; mdv shows each save as you make it (not in the Flatpak
  version, which can't start other programs)
- **Familiar shortcuts** — `Ctrl+W` close (mdv stays open when the
  last document closes), `Ctrl+Alt+Shift+W` close all, `Ctrl+T`
  reopen, `Ctrl+Shift+T` reopen all recent, `Ctrl+\` split, `Ctrl+PgUp`/`PgDn`
  to cycle tabs, `F8` to pin one, `F9` for the outline, `Ctrl+Home`/`End` to jump
  to the top or bottom, and more
- **Preferences** — pick or import content themes (or follow the system
  light/dark scheme), set the prose/monospace fonts, import languages for code
  blocks, and choose whether the outline and properties start shown
- **Smooth jumping** — going somewhere else in a document (from the outline, a
  link, Find, Page Up/Down or a click in the scrollbar) glides there; switch it
  off in Preferences
- **Zoom** — `Ctrl`+scroll, `Ctrl`+`+`/`-` (`Ctrl`+`0` resets), or the zoom
  buttons at the right of the status bar, which show the current percentage
- **Full screen** — `F11` fills the screen with the page and nothing else; `Esc`
  or `F11` leaves it
- **Help** — press `F1` for a guide to everything above, itself a Markdown file
- **CLI** — pass one or more file paths: `mdv a.md b.md`. With
  `--fullscreen`, the last one opens in full screen

## Building

See **[DEVELOPMENT.md](DEVELOPMENT.md)** for prerequisites (Qt 6, CMake,
Ninja; KSyntaxHighlighting on Linux — fetched in-tree on Windows and macOS).
Then:

```bash
make            # dev build → build/mdv
make run        # build, then launch
make test       # build, then run the tests
make memcheck   # run the tests while watching every use of memory
make benchmark  # time opening, reloading, zooming and more
make dist       # OS-native installer → dist/
                #   Linux:   .deb + .rpm via CPack
                #   Windows: NSIS .exe with per-user / per-machine choice
                #   macOS:   .dmg holding mdv.app
```

## Usage

```bash
mdv                      # empty window
mdv README.md            # open a file
mdv ~/Documents/*.md     # one tab per file
mdv notes.md#next-steps  # open a file at one of its headings
```

Or drag a markdown file onto the window.

## Theming

Content themes control the **colors and spacing** of the rendered document
(fonts come from Preferences, so a theme is portable across font choices).
Eight themes ship with mdv as four light/dark pairs (Suit and Tie/Tuxedo,
Whiteboard/Blackboard, Sky diving/Corporate, Cherry adjacent/Bubblegum Goth).
Out of the box mdv follows the system's light or dark setting, with Suit and
Tie for light and Tuxedo for dark; Preferences changes either, or sets one
theme for both. Authoring your own is a small JSON file — see
**[THEMING.md](docs/THEMING.md)**.

## License

`mdv` is released under the [0BSD](LICENSE.txt) license.

It builds on Qt, md4c, rapidyaml, KSyntaxHighlighting, Codicons and Twemoji.
**[THIRDPARTY.md](THIRDPARTY.md)** lists every component and its license.
