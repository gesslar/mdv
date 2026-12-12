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
# Self-contained: the AppImage carries its own glibc and loader, and AppRun
# starts mdv through that loader. Nothing is taken from the host, so it runs
# on distributions older than the build container (AppImageHub tests on the
# oldest supported Ubuntu LTS). Everything the bundled glibc loads must come
# from the bundle too, so no library is excluded.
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
LOADER="$(ldd "$APPDIR/usr/bin/mdv" | awk '$1 ~ /^\// {print $1; exit}')"
[ -n "$LOADER" ] || { echo "appimage.sh: mdv has no program interpreter" >&2; exit 1; }
cp -L "$LOADER" "$APPDIR/usr/lib/$(basename "$LOADER")"
echo "    bundled $(ls "$APPDIR/usr/lib" | wc -l) libs (pristine, glibc included)"

# 4. Wrapper AppRun: runs mdv through the bundled loader, with the bundled libs
#    as its only library path. No per-lib RUNPATH, so no ELF was rewritten and
#    nothing is corrupted. --library-path applies to this process only, so
#    programs mdv starts (a browser for a link) get the host's own libraries.
cat > "$APPDIR/AppRun" <<EOF
#!/bin/sh
HERE="\$(dirname "\$(readlink -f "\$0")")"
export QT_PLUGIN_PATH="\$HERE/usr/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="\$HERE/usr/plugins/platforms"
exec "\$HERE/usr/lib/$(basename "$LOADER")" --library-path "\$HERE/usr/lib" "\$HERE/usr/bin/mdv" "\$@"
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
