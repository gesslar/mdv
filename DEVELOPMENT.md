# Development

## Prerequisites

- **Qt 6.10 or newer** (Widgets module)
- **KSyntaxHighlighting** (KDE Frameworks 6) — code-block syntax highlighting
- **CMake 3.21 or newer**
- **Ninja** (the build generator used here)
- A C++20 compiler — GCC 11+, Clang 14+, MSVC 2022

> **KSyntaxHighlighting** comes from the system package manager wherever it
> has it. On Linux that's the commands below. On Windows it isn't packaged, so
> CMake fetches and builds it in-tree (plus extra-cmake-modules) — nothing to
> install beyond Qt + a C++ toolchain. The per-platform steps are below.
>
> **md4c** (the CommonMark + GFM markdown parser) is not installed at all:
> CMake downloads a pinned commit of it at configure time and compiles it into
> mdv, on every platform. It is pinned because the fix that keeps tabs in code
> blocks isn't in a release yet (see the comment in `CMakeLists.txt`). The first
> configure therefore needs `git` and network.
>
> **rapidyaml** (the YAML parser that reads front matter) is vendored in
> `third_party/rapidyaml` in its single-header form, pinned to commit
> `788786b` (2026-12-16) and compiled into mdv on every platform; nothing is
> downloaded for it. `third_party/rapidyaml/README.md` says how to move the
> pin. Front matter that rapidyaml can't read is shown as written, as plain
> text, in the Properties panel.
>
> One known gap, to come back to: in an inline object over several lines,
> rapidyaml takes a comment that comes before an indented comma on the next
> line as part of the value. `x: {a: 1 # note` followed by ` , b: 2}` gives
> `a` the value `1 # note`. It is reported upstream as
> [biojppm/rapidyaml#739](https://github.com/biojppm/rapidyaml/issues/739),
> where its author confirmed it and has a fix on the way. Once that is merged,
> move the pin past it and add the input to the front matter tests in
> `tests/tst_markdown.cpp`.
>
> The same with the comma at the margin (`, b: 2}` with no space before it)
> is not a gap: a line of an inline object has to be indented further than
> the key it belongs to, so that isn't YAML. Some parsers let it pass, and
> rapidyaml did until recently. mdv doesn't take that block for front matter
> at all, since a line starting with a comma isn't shaped like a key.

## Installing dependencies

### Fedora

```bash
sudo dnf install qt6-qtbase-devel kf6-syntax-highlighting-devel cmake ninja-build gcc-c++
```

Add `qt-creator gdb clang-tools-extra` if you want the IDE and debugger.

### Debian / Ubuntu

```bash
sudo apt install qt6-base-dev libkf6syntaxhighlighting-dev cmake ninja-build g++
# Optional IDE:
sudo apt install qtcreator
```

Older releases don't have these yet: Ubuntu 24.04, for one, has Qt 6.4 and no
KF6 SyntaxHighlighting. For those, see
[A distro without Qt 6.10 or KF6](#a-distro-without-qt-610-or-kf6).

### Arch

```bash
sudo pacman -S qt6-base syntax-highlighting cmake ninja gcc qtcreator
```

### A distro without Qt 6.10 or KF6

Where the package manager is behind, bring both yourself and point the build at
them. Install your distro's compiler, CMake, Ninja, Perl, OpenGL headers and
Python virtual environments first (on Debian / Ubuntu: `g++ cmake ninja-build
perl libgl-dev libxkbcommon-dev python3-venv`).

The two tools that come from Python go in a virtual environment of their own,
since distros such as Ubuntu 24.04 refuse a plain `pip install` into the
system Python: [aqtinstall](https://github.com/miurahr/aqtinstall), which
fetches Qt, and a current CMake, because KSyntaxHighlighting needs 3.29 or
newer (Ubuntu 24.04 has 3.28). While the environment is active, its `aqt` and
`cmake` come first on `PATH`; run `deactivate` to leave it, and activate it
again in a new shell.

```bash
python3 -m venv ~/mdv-tools
. ~/mdv-tools/bin/activate
pip install aqtinstall cmake
```

Qt, from Qt's own servers (6.11.3 is the version the Windows and macOS builds
use):

```bash
aqt install-qt linux desktop 6.11.3 linux_gcc_64 -O ~/Qt
```

KSyntaxHighlighting 6.26.0, and the extra-cmake-modules it builds with,
installed into a prefix of your own (`~/kf6` here), with the environment still
active:

```bash
git clone --depth 1 --branch v6.26.0 https://invent.kde.org/frameworks/extra-cmake-modules.git
cmake -S extra-cmake-modules -B extra-cmake-modules/build -DCMAKE_INSTALL_PREFIX=~/kf6 -DBUILD_TESTING=OFF
cmake --install extra-cmake-modules/build

git clone --depth 1 --branch v6.26.0 https://invent.kde.org/frameworks/syntax-highlighting.git
cmake -S syntax-highlighting -B syntax-highlighting/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.3/gcc_64;$HOME/kf6" -DCMAKE_INSTALL_PREFIX=~/kf6 \
    -DBUILD_TESTING=OFF -DBUILD_QCH=OFF
cmake --build syntax-highlighting/build
cmake --install syntax-highlighting/build
```

Then hand both prefixes to the build through `PREFIX_PATH`, separated with `;`
and quoted so the shell keeps them together:

```bash
make PREFIX_PATH="$HOME/Qt/6.11.3/gcc_64;$HOME/kf6" build
```

CMake remembers the prefixes in each build directory, so pass `PREFIX_PATH`
once for each one (`build`, `build-release`, …) and again after a
`make distclean`; plain `make`, `make test` and the rest keep using them.
Without the `make` wrapper, it's
`-DCMAKE_PREFIX_PATH="$HOME/Qt/6.11.3/gcc_64;$HOME/kf6"` on the `cmake`
configure line.

### macOS

Install Xcode's command line tools (`xcode-select --install`), then Qt 6.10+ for
macOS from the **[Qt online installer](https://www.qt.io/download-qt-installer)**,
and CMake and Ninja (`brew install cmake ninja`). Put Qt's `bin` on `PATH` so
`macdeployqt` is found by `make macos`.

KSyntaxHighlighting is fetched and built in-tree, as on Windows (see below);
macOS already has the `git` and `perl` it needs. The dev build is an app
bundle: `make run` launches `build/mdv.app/Contents/MacOS/mdv`.

File and View are in the menu bar at the top of the screen, and Preferences,
About and Quit move to the app menu.

### Windows

Install the official **[Qt online installer](https://www.qt.io/download-qt-installer)** and select Qt 6.10+ with **MinGW 64-bit** (the version this project was developed against; MSVC 2022 64-bit also works). Include **Qt Linguist / qttools** in the install — KSyntaxHighlighting's translation step needs `lrelease` on `PATH`. The Qt installer also bundles CMake, Ninja, and Qt Creator.

Two extra prereqs that the Qt installer doesn't provide:

- **Git for Windows** — `git` is needed at *configure* time (CMake clones extra-cmake-modules from invent.kde.org) and Git for Windows also ships a Perl at `C:\Program Files\Git\usr\bin\perl.exe`, which is what KSyntaxHighlighting needs to generate its data tables. CMakeLists auto-detects this Perl when one isn't already on `PATH`. If you'd rather use Strawberry Perl: `choco install strawberryperl`.
- **NSIS 3.x** (`makensis.exe`) — only needed for `make windows` (building the installer). `choco install nsis`, or download from <https://nsis.sourceforge.io/> and add `NSIS\Bin` to `PATH`.

#### Alternative: MSYS2

If you'd rather not use the Qt installer, everything can come from
[MSYS2](https://www.msys2.org/) instead — one compiler, one package manager:

```
pacman -S make perl git \
  mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja \
  mingw-w64-x86_64-qt6-base mingw-w64-x86_64-qt6-tools \
  mingw-w64-x86_64-qt6-declarative mingw-w64-x86_64-nsis
```

- `qt6-tools` provides `lrelease`; `nsis` is only needed for `make windows`.
- `qt6-declarative` (Qt's QML module) isn't used by mdv, but without it
  KSyntaxHighlighting's CMake prints two "Qt6 not found" warnings on every
  configure.
- Build from the **MINGW64** shell, or put the two MSYS2 folders on your
  Windows `PATH`: `C:\msys64\mingw64\bin` **first**, `C:\msys64\usr\bin`
  last. `mingw64\bin` has to come before any `PATH` entry that is a junction
  (nvm's `nodejs` link is a common one) — otherwise `g++` fails with an
  "untrusted mount point" error. `usr\bin` goes last because it carries Unix
  tools (`find`, `sort`, `link`) that would shadow the Windows ones.

**KSyntaxHighlighting** has no Windows package, so CMake fetches and builds it in-tree on Windows (and on macOS) (along with extra-cmake-modules, which KSH needs). Nothing extra to install for it — `cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release` and `cmake --build build-release` is enough on a clean machine that has Qt + a compiler + Git.

The first configure also clones and locally installs **extra-cmake-modules** into `build-release/_ecm-prefix/` (a build-tree-only install — nothing leaks into the system). That step is cached, so reconfigures don't re-clone.

## Building

The repo ships a `Makefile` that wraps CMake (Ninja generator):

```bash
make               # dev build (Debug) → build/mdv
make run           # build, then launch
make release       # optimized build → build-release/mdv
make install       # install the release build to ~/.local
make clean         # remove dev build artifacts, keeping the CMake configuration
make distclean     # remove build directories and packaging output
make clear-ccache  # clear only the mdv namespace in ccache
```

Ninja parallelizes automatically, and the dev build emits
`build/compile_commands.json` for clangd / Qt Creator. Debug and Release use
separate directories because the build type is fixed at configure time.

When ccache is installed, the default Debug and Release builds share the
`mdv` namespace. `make clear-ccache` requires ccache and leaves other
namespaces and older unnamespaced entries untouched. Clearing the cache
alone leaves Ninja's up-to-date build outputs in place.

To time a full dev rebuild with a cold compiler cache while keeping the
current CMake configuration, run this in Bash.

```bash
make clean && make clear-ccache && time make
```

Run the binary directly:

```bash
./build/mdv                   # empty window
./build/mdv README.md         # opens a markdown file
./build/mdv ~/Documents/*.md  # multiple files, one tab each
```

To drive CMake without the Makefile:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

## Testing

```sh
make test
```

That builds, then runs every test in `tests/`. It is headless (no windows
appear) and sandboxed: settings, recent files and imported themes all live in a
throwaway folder, so a run never touches your real ones. A full run takes two to
three minutes and ends with `100% tests passed`.

When something fails, the output names the test and the line, with what was
expected and what happened:

```
FAIL!  : TestMarkdown::slugs(words) Compared values are not the same
   Actual   (r.headings[0].id): "hello_world"
   Expected (slug)            : "hello-world"
   Loc: [tests/tst_markdown.cpp(104)]
```

Test names are sentences describing what mdv should do, so the failing name is
usually the whole story. `make test V=1` lists every case as it runs. To run one
file, or one case in it:

```sh
QT_QPA_PLATFORM=offscreen build/tests/tst_markdown
QT_QPA_PLATFORM=offscreen build/tests/tst_markdown slugs
```

| File | Covers |
| --- | --- |
| `tst_markdown` | Markdown → HTML, heading ids, the outline list, front matter |
| `tst_linemap` | Following a place in the text through an edit |
| `tst_pagepatch` | Changing only part of a page, checked against drawing it afresh |
| `tst_highlighter` | Syntax highlighting of code blocks, built in and from TextMate grammars |
| `tst_contenttheme` | Themes: loading, colour rules, import/remove |
| `tst_documentview` | One open document: rendering, links, properties panel, smooth jumping, find, zoom, hot reload, copy button |
| `tst_editor` | Tabs, pinning, splits, dragging tabs between groups |
| `tst_mainwindow` | Title/status bar, zoom buttons, recent files, menus, shortcuts |
| `tst_memory` | Doing the same thing hundreds of times: memory must not pile up |
| `tst_preferences` | The Preferences dialog |
| `tst_externaleditor` | Open in Editor: the command typed in Preferences, and finding the system's editor on Linux |
| `tst_emoji` | The bundled emoji font (not built on macOS) |

**Fixtures.** Most tests write their Markdown inline. Documents whose shape
matters, or that are worth opening by hand, live in `tests/fixtures/` and are
opened with `fixture("name.md")`; its README lists each one and what it is for.
`build/mdv tests/fixtures/long-code-tail.md` shows one in the app.

**Known bugs.** A test that pins down a bug nobody has fixed yet is marked
`QEXPECT_FAIL("", "KNOWN BUG: …")`. It shows as `XFAIL` in verbose output and
does not fail the run. `rg "KNOWN BUG" tests/` lists them all. When you fix one,
the run fails with `XPASS` ("passed unexpectedly") until you delete that
`QEXPECT_FAIL` line — that is the reminder to remove it, and from then on the
test guards the fix.

**Memory.** After every test in `tst_documentview`, `tst_editor` and
`tst_mainwindow`, `cleanup()` checks what is still in memory: one page per open
document, every document in a tab, and nothing left once the window is gone. A
test that did everything it meant to can still fail there, with a message such
as `doc.md holds 2 pages`. That means something was replaced or closed without
being deleted. The checks are in `tests/DocumentHarness.h`; a new file that opens
documents should call them from its own `cleanup()`.

**Adding a test.** Add a `private slots:` function to the matching file; any
function there is a test. A new file needs one line in `tests/CMakeLists.txt`
(`mdv_add_test(tst_name)`) and should end with `MDV_TEST_MAIN(ClassName)` so it
gets the sandbox. The suite uses Qt Test, which ships with Qt (MSYS2:
`qt6-base`; Fedora: `qt6-qtbase-devel`).

Tests build with the dev build only; release builds skip them. Pass
`-DMDV_BUILD_TESTS=ON` or `OFF` to CMake to override.

## Checking memory

```sh
make memcheck
```

That runs the same tests in a build that watches every use of memory, and stops
at the first wrong one: memory used after it was freed, read past its end, never
freed, or anything else C++ leaves undefined. It builds into `build-memcheck/`,
takes about twice as long as `make test`, and runs on every pull request. Run it
after changing anything that creates, replaces or deletes documents, tabs or
widgets.

When it finds something, the output says what, where, and where that memory came
from. For memory never freed it starts like this:

```
==1234==ERROR: LeakSanitizer: detected memory leaks
Direct leak of 48 byte(s) in 1 object(s) allocated from:
```

Read down from there to the first line that names a file in `src/` or `tests/`.

Memory can also pile up while something still holds it, and be freed only when
mdv closes. No checker reports that, so `tst_memory` reloads, restyles, zooms,
searches, and opens and closes tabs hundreds of times, and fails if each time
adds a little: `65545 bytes more each time`. It is part of `make test` too. To
see the number for every case, set `MDV_SHOW_MEMORY`:

```sh
MDV_SHOW_MEMORY=1 QT_QPA_PLATFORM=offscreen build/tests/tst_memory
```

It needs clang. On Fedora that is `sudo dnf install clang compiler-rt`, on
Ubuntu `sudo apt install clang`, and on macOS Xcode's is used.

On Windows it needs MSYS2's clang, which comes with its own Qt and stays apart
from what mdv is normally built with. In PowerShell, on one line:

```
C:\msys64\usr\bin\pacman.exe -S mingw-w64-clang-x86_64-clang mingw-w64-clang-x86_64-compiler-rt mingw-w64-clang-x86_64-cmake mingw-w64-clang-x86_64-ninja mingw-w64-clang-x86_64-qt6-base mingw-w64-clang-x86_64-qt6-tools mingw-w64-clang-x86_64-qt6-declarative
```

If MSYS2 isn't in `C:\msys64`, add `CLANG64=D:/msys64/clang64` to the command.
Memory that is never freed is found on Linux only: clang can't look for it on
Windows, nor Apple's on macOS.

## Benchmarking

```sh
make benchmark
```

That builds mdv optimized, in `build-benchmark/`, and times what a reader waits
for: starting mdv, then opening, reloading, restyling, zooming and closing three
documents. It also has a program write a file ten times a second while someone
is reading it, and measures memory. It takes about a minute, opens no windows,
and leaves your settings alone. The machine, Qt and build are listed at the top,
because the numbers mean little without them.

It needs Qt Test, like the tests. `make test` builds it, to see that it still
compiles, but doesn't run it. No number makes it fail: speed depends on the
machine. It does fail if something it timed didn't happen.

**Comparing two versions.** Keep the numbers from one, switch, and run it again:

```sh
git switch main
make benchmark SAVE=main.txt
git switch my-branch
make benchmark COMPARE=main.txt
```

Each line then shows both, with how much faster or slower the second is. It
refuses if the machine, power setting or build type differ. A power setting shown
as `unknown` couldn't be read, so check that one yourself.

Close other programs first, and leave them closed. Each time is the fastest of
seven, and two runs of the same version still differ by up to a tenth, so treat
smaller changes as none.

| Line | What it measures |
| --- | --- |
| memory for one open document | What opening a tab adds |
| memory gained over 100 reloads | Should stay near 0. If it grows, something is kept on every reload |
| start mdv, show a 10 KB file, and quit | The whole life of the program, as when a file is double-clicked |
| open, until the first screen shows | When reading can begin |
| open, until the whole page is ready | When the scrollbar and outline are right too |
| of which Markdown to HTML | mdv's own share; the rest is Qt building the page and laying it out |
| reload | From a changed file to a finished page, without the wait for the save to settle |
| file written 40 times: updates seen | How many versions the reader got to see. Not all 40: quick changes are shown together |
| file written 40 times: longest wait | The longest a change went unseen, that wait included |
| file written 40 times: page moved by | How far the line being read moved. Should be 0 |

The code is in `tests/benchmark.cpp`. When a change there makes a number mean
something else, raise `kVersion`, so that old runs aren't compared with new ones.

## Packaging (Linux)

`.deb` and `.rpm` are built with CPack from the same `install()` rules `make
install` uses (binary + `.desktop` + icon). The targets live in
`Makefile.dist.linux` — the top-level Makefile pulls in the per-OS dist include
for the host automatically. Package metadata (dependencies, license, sections)
lives in `cmake/Packaging.cmake`.

```bash
make deb     # → dist/mdv_<version>_<arch>.deb
make rpm     # → dist/mdv-<version>-<dist>-<arch>.rpm   (e.g. …-fc45-x86_64.rpm)
make dist    # both
```

Each builds the release binary first, then runs `cpack`; artifacts land in
`dist/`.

**Packaging tooling** (not build deps — only needed to produce the packages):

- Fedora: `sudo dnf install rpm-build dpkg`
- Debian/Ubuntu: `sudo apt install dpkg-dev rpm`

The Debian `Depends:` list is hand-maintained in `cmake/Packaging.cmake` — we
don't run `dpkg-shlibdeps`, since on a non-Debian host it resolves this distro's
soname packages, which are the wrong names for a `.deb`. Keep it in step with
the link line if you add a library. RPM `Requires:` are auto-detected by
`rpmbuild`.

A `.deb` only runs on systems whose Qt is at least as new as the one it was
built against, so *where* it is built matters: `make deb` on your own machine
gives a package for that machine's generation of libraries. The release `.deb`
is built on Ubuntu 26.04 LTS — see `make linux` below.

### Flatpak

A single-file `.flatpak` is built with `flatpak-builder` against the KDE runtime
(`org.kde.Platform` 6.11), which already ships Qt 6 and KSyntaxHighlighting — so
the only external is md4c, compiled into mdv. The manifest
`dev.gesslar.mdv.yml` builds straight from this checkout (no pushed tag required).

```bash
make flatpak   # → dist/mdv-<version>-<arch>.flatpak
```

**Tooling** (packaging dep, not a build dep): `flatpak` + `flatpak-builder`, with
the flathub remote configured:

- Fedora: `sudo dnf install flatpak flatpak-builder`
- Debian/Ubuntu: `sudo apt install flatpak flatpak-builder`
- `flatpak remote-add --if-not-exists --user flathub https://flathub.org/repo/flathub.flatpakrepo`

The first `make flatpak` pulls `org.kde.Platform` / `org.kde.Sdk` 6.11 (a large
one-time download). Install and run the bundle with:

```bash
flatpak install --user dist/mdv-*.flatpak   # e.g. mdv-2.0.0-x86_64.flatpak
flatpak run dev.gesslar.mdv                 # run/install are by app-id, not filename
```

For a Flathub submission, repoint the `mdv` module source from this local
checkout to a pinned remote (url + tag + commit).

> **Why md4c needs special handling in the manifest.** mdv pulls md4c via CMake
> `FetchContent`, which clones from GitHub *at configure time*. That's fine for
> the `.deb`/`.rpm`/`.AppImage` builds, but flatpak-builder runs its build in a
> **network-isolated sandbox** — the clone dies with `Could not resolve host:
> github.com`. So the manifest pre-fetches md4c as a `git` source during
> flatpak-builder's network-enabled download phase and points
> `FETCHCONTENT_SOURCE_DIR_MD4C` at that checkout so the in-sandbox configure
> skips the clone.

### AppImage

A single-file `.AppImage` is built with `appimagetool`, but the dependency
deploy is **hand-rolled** (`scripts/appimage.sh`) rather than via linuxdeploy.
The reason: patchelf — which linuxdeploy uses to stamp each bundled library with
an `$ORIGIN` RUNPATH — corrupts libraries carrying RELR relocations
(`.relr.dyn`, which Fedora's toolchain emits by default), so a random lib
segfaults in `_dl_init` before `main()`. Instead we copy the dependency closure
**byte-pristine** and resolve it at runtime with a wrapper `AppRun` — no ELF is
ever rewritten.

The AppImage is self-contained: it bundles the whole library closure, glibc and
its loader included, so it runs on distributions older than the Fedora build
container; AppImageHub tests on the oldest supported Ubuntu LTS. Because the
bundled glibc can't load the host's libraries, nothing is excluded.

`AppRun` picks the C library at start, and runs mdv through a loader with
`--library-path` (`ld-linux-x86-64.so.2 --library-path … usr/bin/mdv`):

- **Host glibc at least as new as the bundled one:** the host's loader, glibc
  and fontconfig. Fontconfig reads the host's `/etc/fonts`, and an older bundled
  copy prints warnings about config it doesn't understand. A host without
  fontconfig gets the bundled one.
- **Older host, or no glibc:** the bundled loader, glibc and fontconfig, from
  `usr/lib/glibc` and `usr/lib/fontconfig`.

`MDV_APPIMAGE_LIBC=host` or `=bundled` forces one mode. The release workflow
starts the AppImage in both modes (`scripts/appimage-smoke.sh`, on Ubuntu 22.04
and on the base Fedora release).

```bash
make appimage   # → dist/mdv-<version>-<arch>.AppImage
```

**Tooling** (packaging dep, not a build dep): `appimagetool` on `PATH`.
`scripts/appdir-lint.sh` (straight from the AppImage project, with its
`scripts/excludelist`) validates the AppDir against AppImageHub's rules. Its
"Blacklisted file" warnings are expected: that list assumes the host's glibc,
and this AppImage brings its own.

### All formats in a container (`make linux`)

`make linux` builds **every** format above — `.deb`, `.rpm`, `.AppImage`, and
`.flatpak` — inside pinned containers (Fedora from `docker/Dockerfile`, plus
Ubuntu from `docker/Dockerfile.deb` for the `.deb`), so a release is
reproducible and CI is trivial: one command. The image is the
toolchain only; your checkout is mounted at run time and the build just calls the
same `make` targets above, so it can't drift from the documented build.

```bash
make linux   # → dist/ : the .deb, .rpm(s), .AppImage and .flatpak, all at once
```

**Fedora releases.** The `.rpm` is built once per supported Fedora release —
currently 44 and 45 — each in its own image, and carries the release in its
name (`mdv-<version>-fc45-x86_64.rpm`) and metadata (`Release: 1.fc45`). The
AppImage and Flatpak are built once, on the base release. Both lists are
variables in `docker/dist.sh`:

```bash
RPM_RELEASES="44 45" BASE_RELEASE=44 make linux   # the defaults, spelled out
RPM_RELEASES=45 docker/dist.sh rpm                # just the Fedora 45 .rpm
```

To add a release, add its number to `RPM_RELEASES` in `docker/dist.sh`; the
`Dockerfile` takes the release as a build argument, so nothing else changes.

**The `.deb`** is built in its own Ubuntu image (`docker/Dockerfile.deb`,
currently Ubuntu 26.04 LTS; `DEB_RELEASE` in `docker/dist.sh`). It links the
system Qt, so it is built on the oldest release we support and runs there and
on anything newer — later Ubuntu releases and Debian testing. Debian 13 is out
of reach: its Qt is older than mdv's minimum.

**Tooling**: Docker — nothing else; the image carries the full toolchain. Docker
is the most widely available engine, and since Docker Desktop runs Linux
containers on Windows too, a dev on either OS can produce the Linux
artifacts — a Windows dev builds the native installer (`make windows`) **and** all
four Linux formats (`make linux`) from one box. `docker/dist.sh` runs the
container as your uid/gid (`--user`, plus a read-only `/etc/passwd` mount so
flatpak-builder can resolve the user), so the artifacts are yours, not root.
flatpak-builder inside a container needs sandbox escape hatches (`--privileged`,
`/dev/fuse`, `seccomp=unconfined`, `XDG_RUNTIME_DIR`) plus `--disable-rofiles-fuse`;
the script handles all of it and caches the `org.kde.Platform` runtime under
`~/.cache/mdv-flatpak`, so the ~1.5 GB pull happens only on the first run.

> The AppImage bundles its own glibc, so the Fedora base sets no floor for it.
> It stays patchelf-free in the container too.

## Packaging (macOS)

```bash
make macos      # → dist/mdv-<version>-macos-<arch>.dmg (also `make dist`)
```

The release build is already an app bundle, `build-release/mdv.app`; CMake
writes its `Info.plist` (identifier `dev.gesslar.mdv`, version, icon) and
copies in `resources/icons/mdv.icns`. `scripts/macos-dmg.sh` then works on a
copy of it:

1. `macdeployqt` bundles Qt's frameworks and plugins into the app.
2. It signs the app (see below).
3. `hdiutil` packs the app and a link to `/Applications` into the `.dmg`.

How it signs depends on the environment:

- **Locally**, with nothing set, it signs ad hoc (`codesign --sign -`). Apple
  Silicon refuses unsigned code, so this is required, but it needs no Apple
  account. Gatekeeper still blocks a copy downloaded from elsewhere until its
  quarantine flag is cleared (`xattr -dr com.apple.quarantine mdv.app`).
- **In the release workflow**, `MDV_SIGN_IDENTITY` names a Developer ID
  Application identity. The script signs the plugins and libraries, then the
  Qt frameworks, then the app, each with the hardened runtime and a secure
  timestamp, then signs the `.dmg`. With `MDV_NOTARY_KEY`, `MDV_NOTARY_KEY_ID`
  and `MDV_NOTARY_ISSUER` (an App Store Connect API key) it also sends the
  `.dmg` to Apple's notary service (`xcrun notarytool submit --wait`), prints
  Apple's log if it is rejected, staples the ticket and checks the result
  with `stapler validate` and `spctl`.

The same variables work locally, with the identity in your login keychain.

`scripts/check-macos-app.sh <dmg>` checks the image's copy of the app: every
library it loads must be inside the bundle or part of macOS, it must start
(`--version`) and stay running with a document open, and a Developer ID
build must pass Gatekeeper (`spctl`). The release workflow runs it with its
own Qt moved out of the way, so the app can't quietly load Qt from there.

Clicking a Markdown file in Finder works through two pieces: the file types in
`resources/Info.plist.in` put mdv on the list of apps for it, and `main.cpp`
opens the file macOS then sends as an event, since it isn't on the command line.
`scripts/check-macos-open.sh <mdv.app>` tries both. It runs on every pull
request, and on the finished `.dmg`.

The `.dmg` is arm64 only (the release workflow builds on Apple Silicon), and
runs on macOS 13 or newer (`CMAKE_OSX_DEPLOYMENT_TARGET` in CMakeLists.txt).

The Developer ID certificate lasts a year and has to be renewed by hand on
Apple's site. The **Certificate reminder** workflow opens an issue 30 days
before it expires; RELEASE.md has the details.

## Packaging (Windows)

The Windows installer is an NSIS `.exe` built by a custom `makensis` target
(not CPack — see `cmake/Packaging.cmake`) from the same `install()` rules
`cmake --install` uses (the binary, the icon, and a
windeployqt step that pulls in Qt + plugins + translations + the mingw
runtime DLLs). The target lives in `Makefile.dist.windows` — the top-level
Makefile pulls in the per-OS dist include for the host automatically.
Installer metadata (file associations, shortcuts, icons) lives in
`cmake/Packaging.cmake`.

```powershell
make windows   # → dist\mdv-<version>-win64.exe
make dist      # same (alias, parallel to Linux's `make dist`)
```

`make windows` builds the release binary first, then drives the custom
`package_nsis` target (`cmake --install` + `makensis`); the artifact lands in
`dist\`. **Packaging tooling**: NSIS 3.x must be
installed and `makensis.exe` on `PATH` (see the Windows install section
above).

The resulting installer:

- Starts **unprivileged** (manifest `requestedExecutionLevel="asInvoker"`).
  No UAC prompt appears on launch.
- Shows a custom "Choose Installation Type" page after the licence with two
  radio buttons:
  - **Install for me only** (default) → installs to `%LOCALAPPDATA%\Programs\mdv\`,
    HKCU. No elevation needed.
  - **Install for all users** → installs to `Program Files\mdv\`, HKLM. If
    the user isn't already an admin, the installer **relaunches itself with
    `runas`** at this point, which is what finally triggers the UAC prompt.
    The elevated instance picks up a `/AllUsers` flag and skips the choice
    page so the user isn't asked twice.
- The next page lets the user override the install directory.
- Lays down `bin\mdv.exe` + Qt DLLs + plugins + translations + `mdv.ico`,
  matching the windeployqt layout (`qt.conf` in `bin\` points the runtime at
  `..\plugins` and `..\translations`).
- Creates Start Menu and Desktop shortcuts. NSIS resolves `$SMPROGRAMS` /
  `$DESKTOP` against the chosen install scope — per-user installs target
  the user's own shell folders (including OneDrive-synced Desktops);
  per-machine installs target the All Users folders.
- Registers file associations for `.md` / `.markdown` / `.mkd` against an
  `mdv.markdown` ProgID under `SHCTX\Software\Classes` (= `HKCU` per-user,
  `HKLM` per-machine). The uninstaller removes them.
- Writes an Add/Remove Programs entry under the same hive so the install
  shows up in Apps & Features with publisher, version, homepage, and a
  scope-aware uninstall command (`/CurrentUser` or `/AllUsers`).

Two NSIS-related notes for anyone editing `cmake/mdv.nsi.in`:

- **We don't use CPack's bundled NSIS template** — it hard-codes
  `RequestExecutionLevel admin`, which forces UAC at launch even on per-user
  installs. The custom `.nsi.in` is driven by a `package_nsis` CMake target.
  Linux's CPack path for `.deb` / `.rpm` is unaffected.
- **We don't use NSIS's `MultiUser.nsh` either** — its `Highest` execution
  level also triggers UAC at launch (before the choice page), and `Standard`
  never elevates at all. Neither matches "elevate only if the user picks
  per-machine". We hand-roll the elevation dance in ~50 lines using
  `nsDialogs` + `ExecShell "runas"`.

### Microsoft Store package (`make msix`)

```sh
make msix   # → dist\mdv-<version>-x64.msix
```

This packs the same staged files as the installer straight into an `.msix`
with the Windows SDK's `makeappx`; it does not run or wrap the NSIS installer.
It needs the Windows SDK (`winget install Microsoft.WindowsSDK.10.0.26100`),
which GitHub's Windows runners already have.

- `scripts/msix/AppxManifest.xml.in` is the manifest. The identity in it must
  match the Store listing (`scripts/msix/identity.txt`); the version comes from
  `CMakeLists.txt`, with `.0` appended because the Store requires it.
- `scripts/msix/Assets/` holds the logo images, generated from
  `resources/icons/mdv.svg` by `scripts/msix/make-assets.sh`. Rerun that only
  when the icon changes, after `scripts/make-icons.sh`, which regenerates
  `mdv.png` and `mdv.ico` from the same SVG.
- The package is unsigned. The Store signs it when you upload it to Partner
  Center, so it is not attached to GitHub Releases; the release workflow leaves
  it as a run artifact named `store-msix`.

To try a package on your own machine, turn on Developer Mode and run
`scripts\msix\try-locally.ps1` after `make msix`. It registers the package
under a separate test name, alongside any Store-installed mdv, and `-Remove`
takes it away again.

To run the checks the Store runs during certification, use
`scripts\msix\appcert.ps1` after `make msix`, from an elevated prompt. It runs
the Windows App Certification Kit (part of the Windows SDK), lists every test
that did not pass, and fails only when a required one failed. The release
workflow runs it on every Store package before anything is tagged.

A package built with **MSYS2's Qt will not start.** A packaged app loads DLLs
only from its own package, never from `PATH`, and MSYS2's deployment leaves out
the compiler runtime and the many DLLs its Qt depends on (`make msix` warns
when it sees that). The package for the Store comes from the release workflow,
which uses the official Qt build and stages everything. To test the packaging
itself from an MSYS2 machine, pack an officially built tree instead: unpack a
released installer with 7-Zip and pass its `bin`, `plugins` and `translations`
folders to `cmake/MakeMsix.cmake` as `STAGE_DIR`.

## Using Qt Creator

1. `File → Open File or Project`
2. Pick `CMakeLists.txt` at the root
3. Pick a kit (Qt 6.x + your compiler)
4. Build / Run from the toolbar

## Using Claude Code

The repo carries a project settings file, `.claude/settings.json`, that enables
the `clangd-lsp` plugin for Claude Code. With it, Claude Code gets C/C++ code
intelligence and diagnostics from clangd rather than relying on text search
alone.

The plugin only talks to clangd; it doesn't ship it. Install `clangd` and make
sure it's on `PATH`:

- Fedora: `sudo dnf install clang-tools-extra`
- Debian/Ubuntu: `sudo apt install clangd`
- Arch: `sudo pacman -S clang`
- Windows: `winget install LLVM.LLVM`

clangd reads the `build/compile_commands.json` that `make build` emits, so run
a dev build once first. None of this affects the build itself or anyone not
using Claude Code.

## Project layout

```
src/                        # the app
  main.cpp                  # entry point, QApplication, CLI args
  MainWindow.{h,cpp}        # top-level window, menus, shortcuts
  WindowsChrome.{h,cpp}     # Windows-only window frame tweaks
  EditorArea.{h,cpp}        # splitter tree, active-group tracking, file routing
  EditorGroup.{h,cpp}       # one tabbed editor group (QTabWidget subclass)
  TabBar.{h,cpp}            # QTabBar with cross-group drag support
  DocumentView.{h,cpp}      # one tab: a QTextBrowser, its file, hot reload
  JumpScrollBar.{h,cpp}     # the document scrollbar, which glides on jumps
  FindBar.{h,cpp}           # find-in-document bar
  OutlinePanel.{h,cpp}      # heading outline
  Watermark.{h,cpp}         # logo and shortcuts shown by an empty group
  FrontMatter.{h,cpp}       # splits off and reads a document's front matter
  Markdown.{h,cpp}          # md4c → HTML, with code-block post-processing
  Highlighter.{h,cpp}       # a code block → themed inline-styled spans, through
                            # KSyntaxHighlighting or a grammar the user added
  UserGrammars.{h,cpp}      # the TextMate grammars in the user's content folder
  TextMateGrammar.{h,cpp}   # reads a TextMate grammar and colors code with it
  TextMateRegex.{h,cpp}     # Oniguruma expressions, rewritten for Qt's engine
  ContentTheme.{h,cpp}      # loads a bundled/imported theme JSON, resolves QSS
  UserContent.{h,cpp}       # the folder holding what the user adds to mdv
  Theme.{h,cpp}             # app (chrome) palette
  CodiconFont.{h,cpp}       # bundled icon font
  EmojiFont.{h,cpp}         # bundled emoji font (Windows and Linux)
  PreferencesDialog.{h,cpp} # theme picker/import + follow-system + font settings
  ExternalEditor.{h,cpp}    # finds the system's editor, or the one named in
                            # Preferences, and opens a document in it
tests/                      # Qt Test suite (`make test`)
resources/
  content/content.qss.template  # structural CSS for rendered markdown
  help/help.md                  # the page Help > mdv Help opens
  themes/*.content.json         # bundled content themes (3 dark/light pairs)
  icons/, fonts/                # app icon (mdv.svg is the source; scripts/make-icons.sh
                                # renders mdv.png, mdv.ico, mdv.icns and the
                                # Flatpak catalog icons in catalog/, and
                                # mdv-watermark.svg to .png), icon font,
                                # emoji font (from scripts/make-emoji-font.sh)
  branding/                     # GitHub social preview card
  *.desktop, *.metainfo.xml.in  # Linux desktop entry and AppStream metadata
  mdv.rc                        # Windows exe icon and version resource
  Info.plist.in                 # macOS app bundle: identity and file types
cmake/                 # packaging (CPack, NSIS template, MSIX), uninstall
scripts/               # AppImage build + lint, AppImage and Flatpak smoke tests, MSIX manifest and logos,
                       # Windows stage check, macOS .dmg and its check
docker/                # build images and dist.sh for the Linux packages
dev.gesslar.mdv.yml    # Flatpak manifest
examples/              # showcase docs (markdown elements, syntax highlighting)
screenshots/           # shown by software centres via the AppStream metadata
docs/
  THEMING.md     # how to author content themes
  templating.md  # the content-stylesheet templating internals
CMakeLists.txt
Makefile               # build shortcuts (wraps CMake + Ninja)
Makefile.dist.linux    # packaging targets, included by Makefile per OS
Makefile.dist.macos
Makefile.dist.windows
```

## Settings & state

Preferences (theme selection, follow-system toggle, prose/mono fonts, outline
and properties defaults, smooth jumping, the external editor) and recent files
persist via `QSettings`:

- **Linux**: `~/.config/gesslar/mdv.conf`
- **Windows**: `HKEY_CURRENT_USER\Software\gesslar\mdv`

Imported content themes are stored separately under the data location
(`QStandardPaths::AppDataLocation`), created on first import:

- **Linux**: `~/.local/share/gesslar/mdv/themes/`
- **Windows**: `%LOCALAPPDATA%\gesslar\mdv\themes\`

(Organisation/application names are set in `main.cpp`.)
