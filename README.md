# mdv

A fast, minimal desktop Markdown viewer built with Qt 6 and C++.

## Install

All latest and previous versions can be found on the
**[Releases](https://github.com/gesslar/mdv/releases/)** page.

### Windows

- **[Microsoft Store](https://apps.microsoft.com/detail/9mzc59706nbn)**: installs and
  updates through the Store.

### macOS

- **Disk image** (Apple Silicon, macOS 13 or newer). Download
`mdv-<version>-macos-arm64.dmg` from the
[latest release](https://github.com/gesslar/mdv/releases/latest/), open it and drag
mdv to Applications. It's signed with an Apple Developer ID and notarized, so it
opens like any other app.

### Linux

- **AppImage** (any x86_64 distribution: it carries its own libraries,
glibc included). Download
`mdv-<version>-x86_64.AppImage` from the
[latest release](https://github.com/gesslar/mdv/releases/latest/), make it executable
(`chmod +x`) and run it.

- **Flatpak** (any distribution).

  ```sh
  flatpak install https://fp.gesslar.dev/dev.gesslar.mdv.flatpakref
  ```

- **Fedora** (`.rpm`). Add the repository once, then install.

  ```sh
  curl -fsSL https://rpm.gesslar.dev/yes-daddy | sudo bash
  sudo dnf install -y mdv
  ```

- **Debian and Ubuntu** (`.deb`; Ubuntu 26.04+ or Debian testing). Add the repository
  once, then install.

  ```sh
  curl -fsSL https://deb.gesslar.dev/yes-daddy | sudo bash
  sudo apt install -y mdv
  ```


The packages and repositories are signed with the key published at
[gesslar/Maint](https://github.com/gesslar/Maint/blob/main/keys/gesslar.dev.asc)
(fingerprint `CB2E 0395 9ADC 73D7 54EB A1E4 50B7 A915 731D 8FD4`).

## Features

- **Markdown rendering** — CommonMark + GitHub-flavored (tables, task lists,
  strikethrough, autolinks) via [md4c](https://github.com/mity/md4c)
- **Automatic syntax highlighting** for fenced code blocks via
  [KSyntaxHighlighting](https://invent.kde.org/frameworks/syntax-highlighting),
  colored from the active theme
- **Copy button on code blocks** — hover a code block and click the button at
  its top-right corner to copy the code
- **Inline images** from local files — `![alt](path.png)` resolves relative to
  the document (absolute paths work too); remote URLs aren't fetched, in keeping
  with offline-only viewing
- **Content themes** — swappable color/spacing themes for the rendered
  document; six bundled as three dark/light pairs, plus follow-the-system
  light/dark switching, and you can author your own
  (see [THEMING.md](docs/THEMING.md))
- **Tabs and splits** — open documents in tabs, split a group right or down,
  drag tabs between groups
- **Drag-and-drop** — drop markdown files onto the window to open them
- **Recent files** — with reopen-last-closed and reopen-all
- **Familiar shortcuts** — `Ctrl+W` close, `Ctrl+Shift+T` reopen,
  `Ctrl+Shift+O` reopen all recent, `Ctrl+\` split, `Ctrl+PgUp`/`PgDn` to cycle
  tabs, `Ctrl+Home`/`End` to jump to the top or bottom, and more
- **Preferences** — pick or import content themes (or follow the system
  light/dark scheme), set the prose/monospace fonts
- **Zoom** — `Ctrl`+scroll, `Ctrl`+`+`/`-` (`Ctrl`+`0` resets), or the zoom
  buttons at the right of the status bar, which show the current percentage
- **CLI** — pass one or more file paths: `mdv a.md b.md`

## Building

See **[DEVELOPMENT.md](DEVELOPMENT.md)** for prerequisites (Qt 6, CMake,
Ninja; KSyntaxHighlighting on Linux — fetched in-tree on Windows and macOS).
Then:

```bash
make            # dev build → build/mdv
make run        # build, then launch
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
```

Or drag a markdown file onto the window.

## Theming

Content themes control the **colors and spacing** of the rendered document
(fonts come from Preferences, so a theme is portable across font choices).
Six themes ship with mdv as three dark/light pairs (Blackboard/Whiteboard,
Corporate/Sky diving, Bubblegum Goth/Cherry adjacent), and Preferences can
follow the system light/dark scheme; authoring your own is a small JSON
file — see **[THEMING.md](docs/THEMING.md)**.

## License

`mdv` is released under the [0BSD](LICENSE.txt) license.

It builds on these components, under their own licenses:

| Dependency | License |
| --- | --- |
| [Qt 6](https://www.qt.io/) (Widgets) | LGPL-3.0 |
| [md4c](https://github.com/mity/md4c) | MIT |
| [KSyntaxHighlighting](https://invent.kde.org/frameworks/syntax-highlighting) | MIT |
| [QWindowKit](https://github.com/stdware/qwindowkit) (custom title bar / frameless window) | Apache-2.0 |
| [Codicons](https://github.com/microsoft/vscode-codicons) (bundled UI icons) | MIT |
