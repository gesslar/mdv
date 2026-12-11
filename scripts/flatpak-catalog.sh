#!/bin/sh
# Write the AppStream catalog for the Flatpak build, in place of
# flatpak-builder's compose step (which the manifest turns off; see the
# appstream-compose note in dev.gesslar.mdv.yml and RELEASE.md).
#
#   scripts/flatpak-catalog.sh [prefix]      # prefix defaults to /app
#
# Flatpak reads an installed app's name, summary, version and licence from this
# catalog (<prefix>/share/app-info/xmls/<id>.xml.gz) when it deploys the app.
# Without it, `flatpak list` and app managers show no version or description.
#
# The catalog is the installed metainfo wrapped in a <components> collection.
# It names the icon two ways: as a "stock" theme icon, which app managers use
# once mdv is installed, and as "cached" 64 and 128 px PNGs, which
# `flatpak build-update-repo` copies into the repository's AppStream data so
# app stores can show the icon before mdv is installed. Those PNGs are
# pre-rendered by scripts/make-icons.sh, because rendering the icon is the
# part of compose that fails in CI.
set -eu

prefix=${1:-/app}
id=dev.gesslar.mdv
metainfo="$prefix/share/metainfo/$id.metainfo.xml"
out="$prefix/share/app-info/xmls/$id.xml.gz"
icons="$prefix/share/app-info/icons/flatpak"
src="$(dirname "$0")/../resources/icons/catalog"

[ -f "$metainfo" ] || { echo "no $metainfo" >&2; exit 1; }
mkdir -p "$(dirname "$out")"
for s in 64 128; do
  [ -f "$src/${s}x${s}/mdv.png" ] || { echo "no $src/${s}x${s}/mdv.png" >&2; exit 1; }
  mkdir -p "$icons/${s}x${s}"
  cp "$src/${s}x${s}/mdv.png" "$icons/${s}x${s}/$id.png"
done

{
  echo '<?xml version="1.0" encoding="UTF-8"?>'
  echo '<components version="0.16" origin="flatpak">'
  sed -e '/^<?xml/d' \
      -e "s|^</component>|  <icon type=\"stock\">$id</icon>\n  <icon type=\"cached\" width=\"64\" height=\"64\">$id.png</icon>\n  <icon type=\"cached\" width=\"128\" height=\"128\">$id.png</icon>\n</component>|" \
      "$metainfo"
  echo '</components>'
} | gzip -9n > "$out"

echo "wrote $out"
