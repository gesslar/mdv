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
# The catalog is the installed metainfo wrapped in a <components> collection,
# with the icon named by its theme name (a "stock" icon) so nothing has to be
# rendered: rendering the icon is the part of compose that fails in CI.
set -eu

prefix=${1:-/app}
id=dev.gesslar.mdv
metainfo="$prefix/share/metainfo/$id.metainfo.xml"
out="$prefix/share/app-info/xmls/$id.xml.gz"

[ -f "$metainfo" ] || { echo "no $metainfo" >&2; exit 1; }
mkdir -p "$(dirname "$out")"

{
  echo '<?xml version="1.0" encoding="UTF-8"?>'
  echo '<components version="0.16" origin="flatpak">'
  sed -e '/^<?xml/d' \
      -e "s|^</component>|  <icon type=\"stock\">$id</icon>\n</component>|" \
      "$metainfo"
  echo '</components>'
} | gzip -9n > "$out"

echo "wrote $out"
