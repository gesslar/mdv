#!/usr/bin/env bash
# Regenerate the MSIX logo images in scripts/msix/Assets/ from the app icon
# (resources/icons/mdv.svg, rendered at 4× and downscaled).
#
#   scripts/msix/make-assets.sh            # needs ImageMagick 7 (`magick`)
#
# The images are checked in, so this only needs running when the icon changes.
# Every tile is the icon centred on a transparent canvas; Windows picks the
# variant that matches the display scale (scale-NNN) or the pixel size it
# needs (targetsize-NN), and scripts/msix's resources.pri — built by makepri at
# package time — is what maps "Assets\Square44x44Logo.png" in the manifest to
# those files.
set -euo pipefail
cd "$(dirname "$0")/../.."

SRC=resources/icons/mdv.svg
OUT=scripts/msix/Assets
rm -rf "$OUT"
mkdir -p "$OUT"

# tile <name> <width> <height> <icon size as % of the shorter side>
tile() {
  local name=$1 w=$2 h=$3 pct=$4 icon
  icon=$(( (w < h ? w : h) * pct / 100 ))
  magick -background none -density 384 "$SRC" -filter Lanczos -resize "${icon}x${icon}" \
    -gravity center -extent "${w}x${h}" -strip "PNG32:$OUT/$name.png"
}

# scaled <base name> <base width> <base height> <icon %> <scales...>
scaled() {
  local name=$1 w=$2 h=$3 pct=$4 s
  shift 4
  for s in "$@"; do
    # +50 rounds to the nearest pixel (125% of 71 is 88.75 → 89).
    tile "$name.scale-$s" $(( (w * s + 50) / 100 )) $(( (h * s + 50) / 100 )) "$pct"
  done
}

scaled StoreLogo          50  50 100 100 125 150 200 400
scaled Square44x44Logo    44  44 100 100 125 150 200 400
scaled Square71x71Logo    71  71  66 100 125 150 200 400
scaled Square150x150Logo 150 150  50 100 125 150 200 400
scaled Wide310x150Logo   310 150  60 100 125 150 200 400
scaled Square310x310Logo 310 310  45 100 125 150 200

# The icon of .md files, and the badge on their thumbnails. Explorer asks for
# exact pixel sizes here. Given only scales, it puts the 44-pixel image in the
# middle of an empty box at the larger sizes.
for size in 16 20 24 32 40 48 64 96 128 256; do
  tile "FileLogo.targetsize-$size" "$size" "$size" 100
done

# Taskbar / Start list / Alt-Tab ask for exact pixel sizes. "unplated" is the
# variant drawn without a backing plate — ours is transparent either way.
for size in 16 24 32 48 256; do
  tile "Square44x44Logo.targetsize-$size" "$size" "$size" 100
  cp "$OUT/Square44x44Logo.targetsize-$size.png" \
     "$OUT/Square44x44Logo.targetsize-${size}_altform-unplated.png"
done

echo "$(ls "$OUT" | wc -l) images in $OUT ($(du -sh "$OUT" | cut -f1))"
