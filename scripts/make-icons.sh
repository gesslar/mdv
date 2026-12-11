#!/usr/bin/env bash
# Regenerate the raster app icons from resources/icons/mdv.svg.
#
#   scripts/make-icons.sh        # needs ImageMagick 7 (`magick`) with librsvg
#
# Writes resources/icons/mdv.png (512×512, used by the Linux packages and the
# window icon) and resources/icons/mdv.ico (16 to 256 px, the Windows exe and
# installer icon), plus resources/icons/catalog/{64x64,128x128}/mdv.png, the
# icons the Flatpak's AppStream catalog carries so app stores can show mdv
# before it is installed (scripts/flatpak-catalog.sh). Each size is downscaled from one 2048 px render, so small
# sizes stay sharp. Run scripts/msix/make-assets.sh afterwards for the Store
# logos.
set -euo pipefail
cd "$(dirname "$0")/.."

SRC=resources/icons/mdv.svg
DIR=resources/icons
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# 512 px at 96 dpi; ×4 density gives a 2048 px master.
magick -background none -density 384 "$SRC" -strip "PNG32:$TMP/master.png"

magick "$TMP/master.png" -filter Lanczos -resize 512x512 -strip "PNG32:$DIR/mdv.png"

sizes=(16 24 32 48 64 128 256)
for s in "${sizes[@]}"; do
  magick "$TMP/master.png" -filter Lanczos -resize "${s}x${s}" -strip "PNG32:$TMP/$s.png"
done
pngs=()
for s in "${sizes[@]}"; do pngs+=("$TMP/$s.png"); done
magick "${pngs[@]}" "$DIR/mdv.ico"

for s in 64 128; do
  mkdir -p "$DIR/catalog/${s}x${s}"
  cp "$TMP/$s.png" "$DIR/catalog/${s}x${s}/mdv.png"
done

echo "==> $DIR/mdv.png"
echo "==> $DIR/mdv.ico (${sizes[*]})"
echo "==> $DIR/catalog/{64x64,128x128}/mdv.png"
