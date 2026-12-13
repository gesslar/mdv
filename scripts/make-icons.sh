#!/usr/bin/env bash
# Regenerate the raster app icons from resources/icons/mdv.svg.
#
#   scripts/make-icons.sh        # needs ImageMagick 7 (`magick`) with librsvg
#
# Writes resources/icons/mdv.png (512×512, used by the Linux packages and the
# window icon) and resources/icons/mdv.ico (16 to 256 px, the Windows exe and
# installer icon), plus resources/icons/catalog/{64x64,128x128}/mdv.png, the
# icons the Flatpak's AppStream catalog carries so app stores can show mdv
# before it is installed (scripts/flatpak-catalog.sh), and resources/icons/mdv.icns,
# the macOS app bundle icon, and resources/icons/mdv-watermark.png, the shape an
# empty window shows (from mdv-watermark.svg). Each size is downscaled from one 2048 px render,
# so small sizes stay sharp. Run scripts/msix/make-assets.sh afterwards for the
# Store logos.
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

# macOS: an .icns of PNG entries, 16 to 1024 px. macOS icons leave a margin
# round the artwork (824 of 1024 px on Apple's grid), so mdv's circle is
# drawn at that size, centred, rather than filling the canvas: full-bleed it
# would look larger than every other icon in the Dock. The file is packed
# here rather than with macOS's iconutil so it can be made on any system.
icns=()
for s in 16 32 64 128 256 512 1024; do
  art=$(( (s * 824 + 512) / 1024 ))
  magick "$TMP/master.png" -filter Lanczos -resize "${art}x${art}" \
    -background none -gravity center -extent "${s}x${s}" -strip "PNG32:$TMP/icns-$s.png"
  icns+=("$TMP/icns-$s.png")
done
python3 - "$DIR/mdv.icns" "${icns[@]}" <<'PY'
import struct, sys
out, files = sys.argv[1], sys.argv[2:]
png = {int(f.rsplit("-", 1)[1][:-4]): open(f, "rb").read() for f in files}
# Each type code names a pixel size; the @2x codes reuse the larger PNGs.
types = [("icp4", 16), ("icp5", 32), ("icp6", 64), ("ic07", 128),
         ("ic08", 256), ("ic09", 512), ("ic10", 1024), ("ic11", 32),
         ("ic12", 64), ("ic13", 256), ("ic14", 512)]
body = b"".join(t.encode() + struct.pack(">I", len(png[s]) + 8) + png[s]
                for t, s in types)
open(out, "wb").write(b"icns" + struct.pack(">I", len(body) + 8) + body)
PY

# 800 px: mdv draws it up to 200 px wide, so it stays sharp at 400% scaling.
magick -background none -density 384 "$DIR/mdv-watermark.svg" \
  -filter Lanczos -resize 800x800 -strip "PNG32:$DIR/mdv-watermark.png"

echo "==> $DIR/mdv-watermark.png"
echo "==> $DIR/mdv.png"
echo "==> $DIR/mdv.ico (${sizes[*]})"
echo "==> $DIR/catalog/{64x64,128x128}/mdv.png"
echo "==> $DIR/mdv.icns (16 to 1024)"
