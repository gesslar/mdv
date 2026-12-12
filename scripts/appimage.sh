#!/usr/bin/env bash
#
# appimage.sh — assemble + package mdv as an AppImage, PATCHELF-FREE.
#
# Why patchelf-free: the usual tools (linuxdeploy) stamp every bundled library
# with a `$ORIGIN` RUNPATH via patchelf. But patchelf — every version tested,
# 0.15 through 0.18 — corrupts libraries that carry RELR relocations
# (`.relr.dyn`), which Fedora's toolchain emits by default. A corrupted lib
# segfaults in its constructor (`_dl_init`) before main() runs, and *which* lib
# dies is random per build. So we never rewrite a single ELF: copy the dependency
# closure byte-pristine and resolve it at runtime via a wrapper AppRun that sets
# LD_LIBRARY_PATH. (See git history / DEVELOPMENT.md for the full diagnosis.)
#
# Self-contained: the AppImage carries its own glibc and loader, so it runs on
# distributions older than the build container (AppImageHub tests on the
# oldest supported Ubuntu LTS). Everything the bundled glibc loads must come
# from the bundle too, so no library is excluded.
#
# AppRun picks the C library at start: on a host whose glibc is at least as new
# as the bundled one it uses the host's glibc and fontconfig (fontconfig reads
# the host's /etc/fonts, and an older bundled copy warns about config it does
# not understand); on an older host it uses the bundled ones. They are kept in
# usr/lib/glibc and usr/lib/fontconfig, apart from the rest, so the host mode
# can leave them out (it still uses the bundled fontconfig on a host that has
# none).
#
# Run from the repo root after `make release`. Needs: appimagetool on PATH and
# qmake6 (for the Qt plugin dir).
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO"

VERSION="$(sed -nE 's/^[[:space:]]*VERSION[[:space:]]+([0-9.]+).*/\1/p' CMakeLists.txt | head -1)"
[ -n "$VERSION" ] || { echo "appimage.sh: could not parse VERSION from CMakeLists.txt (need a 'VERSION x.y.z' line)" >&2; exit 1; }
ARCH="$(uname -m)"
RELEASE_DIR="${RELEASE_DIR:-build-release}"
DIST_DIR="${DIST_DIR:-dist}"
APPDIR="$RELEASE_DIR/AppDir"
QT_PLUGINS="$(qmake6 -query QT_INSTALL_PLUGINS)"

echo "==> AppImage: mdv $VERSION ($ARCH) — patchelf-free"
rm -rf "$APPDIR"; mkdir -p "$APPDIR/usr/lib" "$APPDIR/usr/plugins" "$DIST_DIR"

# 1. Install mdv via the same install() rules as `make install` (binary,
#    .desktop, AppStream metainfo, icon).
cmake --install "$RELEASE_DIR" --prefix "$APPDIR/usr" >/dev/null

# 2. Bundle the Qt plugins a GUI viewer needs (platform, image, icons, style).
for cat in platforms imageformats iconengines styles platformthemes generic; do
  [ -d "$QT_PLUGINS/$cat" ] && cp -rL "$QT_PLUGINS/$cat" "$APPDIR/usr/plugins/"
done

# 3. Copy the whole shared-library closure PRISTINE (recursive ldd), glibc
#    included, plus the program interpreter (the loader) that AppRun runs.
collect() {
  ldd "$1" 2>/dev/null | awk '/=> \// {print $3}' | while read -r so; do
    b="$(basename "$so")"
    [ -e "$APPDIR/usr/lib/$b" ] && continue
    cp -L "$so" "$APPDIR/usr/lib/$b" && echo "$APPDIR/usr/lib/$b"
  done
}
queue="$APPDIR/usr/bin/mdv $(find "$APPDIR/usr/plugins" -name '*.so')"
while [ -n "$queue" ]; do
  next=""
  for f in $queue; do next="$next $(collect "$f")"; done
  queue="$next"
done
# awk reads to the end rather than exiting at the match: ldd still has lines to
# write, and cut off it fails, which under pipefail ends this script silently.
LOADER="$(ldd "$APPDIR/usr/bin/mdv" | awk '$1 ~ /^\// && !seen++ {print $1}')"
[ -n "$LOADER" ] || { echo "appimage.sh: mdv has no program interpreter" >&2; exit 1; }
cp -L "$LOADER" "$APPDIR/usr/lib/$(basename "$LOADER")"
# glibc's libraries go to usr/lib/glibc and fontconfig to usr/lib/fontconfig:
# AppRun adds those directories only when it needs the bundled copies.
mkdir -p "$APPDIR/usr/lib/glibc" "$APPDIR/usr/lib/fontconfig"
for b in "$(basename "$LOADER")" libc.so.6 libm.so.6 libmvec.so.1 libresolv.so.2 \
         libpthread.so.0 libdl.so.2 librt.so.1 libutil.so.1 libanl.so.1; do
  if [ -e "$APPDIR/usr/lib/$b" ]; then mv "$APPDIR/usr/lib/$b" "$APPDIR/usr/lib/glibc/"; fi
done
mv "$APPDIR/usr/lib/libfontconfig.so.1" "$APPDIR/usr/lib/fontconfig/"
BUNDLED_GLIBC="$(getconf GNU_LIBC_VERSION | sed -n 's/^glibc //p')"
[ -n "$BUNDLED_GLIBC" ] || { echo "appimage.sh: could not read the glibc version" >&2; exit 1; }
echo "    bundled $(find "$APPDIR/usr/lib" -type f | wc -l) libs (pristine, glibc $BUNDLED_GLIBC included)"

# 4. Wrapper AppRun: runs mdv through a loader, with the bundled libs as its
#    library path. No per-lib RUNPATH, so no ELF was rewritten and nothing is
#    corrupted. --library-path applies to this process only, so programs mdv
#    starts (a browser for a link) get the host's own libraries.
#    The loader and glibc are the host's when its glibc is at least as new as
#    the bundled one, and the bundled ones otherwise (or when getconf can't
#    tell, as on a non-glibc host). MDV_APPIMAGE_LIBC=host|bundled forces one.
#    With the host's glibc, fontconfig is the host's too, if it has one.
cat > "$APPDIR/AppRun" <<EOF
#!/bin/sh
HERE="\$(dirname "\$(readlink -f "\$0")")"
export QT_PLUGIN_PATH="\$HERE/usr/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="\$HERE/usr/plugins/platforms"

BUNDLED=$BUNDLED_GLIBC
HOST="\$(getconf GNU_LIBC_VERSION 2>/dev/null | sed -n 's/^glibc //p')"
newer_or_same() { # \$1 >= \$2, comparing major.minor
  a1=\${1%%.*}; a2=\${1#*.}; a2=\${a2%%.*}
  b1=\${2%%.*}; b2=\${2#*.}; b2=\${b2%%.*}
  case "\$a1\$a2\$b1\$b2" in *[!0-9]*|'') return 1 ;; esac
  [ "\$a1" -gt "\$b1" ] || { [ "\$a1" -eq "\$b1" ] && [ "\$a2" -ge "\$b2" ]; }
}
LIBC=bundled
[ -n "\$HOST" ] && [ -e $LOADER ] && newer_or_same "\$HOST" "\$BUNDLED" && LIBC=host
case "\${MDV_APPIMAGE_LIBC:-}" in host|bundled) LIBC=\$MDV_APPIMAGE_LIBC ;; esac

if [ "\$LIBC" = host ]; then
  LIBS="\$HERE/usr/lib"
  FC=
  for d in /usr/lib64 /lib64 /usr/lib/x86_64-linux-gnu /lib/x86_64-linux-gnu /usr/lib; do
    [ -e "\$d/libfontconfig.so.1" ] && FC=\$d && break
  done
  [ -n "\$FC" ] || LIBS="\$LIBS:\$HERE/usr/lib/fontconfig"
  exec $LOADER --library-path "\$LIBS" "\$HERE/usr/bin/mdv" "\$@"
fi
exec "\$HERE/usr/lib/glibc/$(basename "$LOADER")" \\
  --library-path "\$HERE/usr/lib/glibc:\$HERE/usr/lib/fontconfig:\$HERE/usr/lib" \\
  "\$HERE/usr/bin/mdv" "\$@"
EOF
chmod +x "$APPDIR/AppRun"

# 5. Top-level icon, .DirIcon, and .desktop — appimagetool wants them at the root.
cp "$APPDIR/usr/share/icons/hicolor/512x512/apps/dev.gesslar.mdv.png" "$APPDIR/dev.gesslar.mdv.png"
ln -sf dev.gesslar.mdv.png "$APPDIR/.DirIcon"
cp "$APPDIR/usr/share/applications/dev.gesslar.mdv.desktop" "$APPDIR/"

# 6. Validate the AppDir against AppImage's own lint (advisory).
[ -x scripts/appdir-lint.sh ] && scripts/appdir-lint.sh "$APPDIR" || true

# 7. Package, with update information: AppImage updaters (Gear Lever,
#    AppImageUpdate, AppImageLauncher) read it to find the newest GitHub
#    Release, then fetch only the changed blocks using the .zsync file
#    appimagetool writes beside the AppImage. The Release must carry that
#    .zsync too. UPDATE_INFO="" builds without it.
#    With MDV_SIGN_KEY set (the release workflow; docker/dist.sh unlocks the
#    key in gpg-agent), the AppImage is also signed with that key, which
#    updaters can check an update against.
OUT="$DIST_DIR/mdv-$VERSION-$ARCH.AppImage"
UPDATE_INFO="${UPDATE_INFO-gh-releases-zsync|gesslar|mdv|latest|mdv-*-$ARCH.AppImage.zsync}"
rm -f "$OUT" "$OUT.zsync"
ARCH="$ARCH" appimagetool ${UPDATE_INFO:+-u "$UPDATE_INFO"} \
  ${MDV_SIGN_KEY:+--sign --sign-key "$MDV_SIGN_KEY"} "$APPDIR" "$OUT"
# appimagetool writes the .zsync into the current directory; keep it with
# the AppImage.
if [ -f "$(basename "$OUT").zsync" ]; then
  mv "$(basename "$OUT").zsync" "$OUT.zsync"
fi
echo "==> $OUT"
if [ -f "$OUT.zsync" ]; then
  echo "==> $OUT.zsync"
fi
