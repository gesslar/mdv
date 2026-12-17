# Third-party components

`mdv` itself is released under the [0BSD](https://github.com/gesslar/mdv/blob/main/LICENSE.txt) license. It is built on
the work of others, listed here with the license each one comes under.

## In every package

| Component | What mdv uses it for | License | Copyright |
| --- | --- | --- | --- |
| [Qt 6](https://www.qt.io/) | The user interface and the rendering of documents | [LGPL-3.0](https://www.gnu.org/licenses/lgpl-3.0.html) | The Qt Company Ltd. and contributors |
| [md4c](https://github.com/mity/md4c) | Parsing Markdown | [MIT](#md4c) | © 2016–2026 Martin Mitáš |
| [rapidyaml](https://github.com/biojppm/rapidyaml), with [c4core](https://github.com/biojppm/c4core) | Reading front matter | [MIT](#rapidyaml-and-c4core) | © 2018 Joao Paulo Magalhaes |
| [fast_float](https://github.com/fastfloat/fast_float), inside rapidyaml | Reading numbers in front matter | [MIT](#fast_float) | © 2021 The fast_float authors |
| [debugbreak](https://github.com/scottt/debugbreak), inside rapidyaml | Nothing at run time; rapidyaml's debug builds | [BSD-2-Clause](#debugbreak) | © 2011–2021 Scott Tsai |
| [KSyntaxHighlighting](https://invent.kde.org/frameworks/syntax-highlighting) | Coloring code blocks | [MIT](#ksyntaxhighlighting); some of its language definitions are under other licenses, named in each file | © 2016 Volker Krause and contributors |
| [Codicons](https://github.com/microsoft/vscode-codicons) | The icons on buttons and tabs | [CC BY 4.0](https://github.com/microsoft/vscode-codicons/blob/main/LICENSE) | Microsoft Corporation |

Qt is linked dynamically on every platform. md4c and rapidyaml are compiled
into mdv, and on Windows and macOS so is KSyntaxHighlighting. The `.deb`, the
`.rpm` and the Flatpak use the copies of Qt and KSyntaxHighlighting that come
with your distribution or with the KDE runtime.

The licenses of the components compiled into mdv are given in full under
[License texts](#license-texts). This page is also inside every copy of mdv:
**Help → About mdv → Third-party notices**.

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

## License texts

The components compiled into mdv, each under the license it asks to be
passed on with every copy.

### md4c

```text
Copyright © 2016-2026 Martin Mitáš

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the “Software”),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included
in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
IN THE SOFTWARE.
```

### rapidyaml and c4core

```text
Copyright (c) 2018, Joao Paulo Magalhaes <dev@jpmag.me>

Permission is hereby granted, free of charge, to any person obtaining
a copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included
in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
```

### fast_float

```text
Copyright (c) 2021 The fast_float authors

Permission is hereby granted, free of charge, to any
person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the
Software without restriction, including without
limitation the rights to use, copy, modify, merge,
publish, distribute, sublicense, and/or sell copies of
the Software, and to permit persons to whom the Software
is furnished to do so, subject to the following
conditions:

The above copyright notice and this permission notice
shall be included in all copies or substantial portions
of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF
ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED
TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT
SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR
IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
```

### debugbreak

```text
Copyright (c) 2011-2021, Scott Tsai

All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

### KSyntaxHighlighting

Compiled into mdv on Windows and macOS.

```text
Copyright (c) 2016 Volker Krause <vkrause@kde.org> and contributors

Permission is hereby granted, free of charge, to any person obtaining
a copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included
in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
```
