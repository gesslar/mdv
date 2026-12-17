# Third-party components

`mdv` itself is released under the [0BSD](LICENSE.txt) license. It is built on
the work of others, listed here with the license each one comes under.

## In every package

| Component | What mdv uses it for | License | Copyright |
| --- | --- | --- | --- |
| [Qt 6](https://www.qt.io/) | The user interface and the rendering of documents | [LGPL-3.0](https://www.gnu.org/licenses/lgpl-3.0.html) | The Qt Company Ltd. and contributors |
| [md4c](https://github.com/mity/md4c) | Parsing Markdown | [MIT](https://github.com/mity/md4c/blob/master/LICENSE.md) | © 2016–2026 Martin Mitáš |
| [rapidyaml](https://github.com/biojppm/rapidyaml), with [c4core](https://github.com/biojppm/c4core) | Reading front matter | [MIT](third_party/rapidyaml/LICENSE.txt) | © 2018 Joao Paulo Magalhaes |
| [fast_float](https://github.com/fastfloat/fast_float), inside rapidyaml | Reading numbers in front matter | [MIT](https://github.com/fastfloat/fast_float/blob/main/LICENSE-MIT) | © 2021 The fast_float authors |
| [debugbreak](https://github.com/scottt/debugbreak), inside rapidyaml | Nothing at run time; rapidyaml's debug builds | [BSD-2-Clause](https://github.com/scottt/debugbreak/blob/master/COPYING) | © 2011–2021 Scott Tsai |
| [KSyntaxHighlighting](https://invent.kde.org/frameworks/syntax-highlighting) | Coloring code blocks | [MIT](https://invent.kde.org/frameworks/syntax-highlighting/-/tree/master/LICENSES); some of its language definitions are under other licenses, named in each file | © 2016 Volker Krause and contributors |
| [Codicons](https://github.com/microsoft/vscode-codicons) | The icons on buttons and tabs | [CC BY 4.0](https://github.com/microsoft/vscode-codicons/blob/main/LICENSE) | Microsoft Corporation |

Qt is linked dynamically on every platform. md4c and rapidyaml are compiled
into mdv, and on
Windows and macOS so is KSyntaxHighlighting. The `.deb`, the `.rpm` and the
Flatpak use the copies of Qt and KSyntaxHighlighting that come with your
distribution or with the KDE runtime.

## In some packages

| Component | Where | License | Copyright |
| --- | --- | --- | --- |
| [Twemoji](https://github.com/jdecked/twemoji) | Windows and Linux: emoji. Converted to a font for mdv by `scripts/make-emoji-font.sh` | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | © Twitter, Inc and other contributors |
| [GCC](https://gcc.gnu.org/) and [MinGW-w64](https://www.mingw-w64.org/) runtime libraries | Windows | [GPL-3.0 with the GCC Runtime Library Exception](https://www.gnu.org/licenses/gcc-exception-3.1.html); MinGW-w64's [own terms](https://github.com/mingw-w64/mingw-w64/blob/master/COPYING.MinGW-w64-runtime/COPYING.MinGW-w64-runtime.txt) | Free Software Foundation, the MinGW-w64 project |
| The system libraries mdv and Qt depend on, the C library included | AppImage, copied unmodified from Fedora | Each library's own | Their authors |

## In the source only

These help build and package mdv. They are not part of the app.

| Component | Where | License |
| --- | --- | --- |
| [extra-cmake-modules](https://invent.kde.org/frameworks/extra-cmake-modules) | Downloaded to build KSyntaxHighlighting on Windows and macOS | [BSD-3-Clause](https://invent.kde.org/frameworks/extra-cmake-modules/-/tree/master/LICENSES) |
| [nanoemoji](https://github.com/googlefonts/nanoemoji) | Run by `scripts/make-emoji-font.sh` to build the emoji font | [Apache-2.0](https://github.com/googlefonts/nanoemoji/blob/main/LICENSE) |
| [pkg2appimage](https://github.com/AppImageCommunity/pkg2appimage) | `scripts/appdir-lint.sh` and `scripts/excludelist` | [MIT](https://github.com/AppImageCommunity/pkg2appimage/blob/master/LICENSE) |
