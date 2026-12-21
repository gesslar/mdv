#!/usr/bin/env bash
# Rebuild the emoji font mdv ships on Windows and Linux from Twemoji's artwork.
#
#   scripts/make-emoji-font.sh        # needs git, and podman or docker
#
# Writes resources/fonts/twemoji.ttf. Rerun it when Twemoji updates (about once
# a year, after a new Emoji version): set TWEMOJI below to the new release.
#
# The font is COLRv0 on purpose. Qt (6.12, FreeType) draws the layered glyphs of
# the newer COLRv1, which is what flags are in Noto Color Emoji, without the
# display's scale, so on a scaled display they come out too small. COLRv0 has
# no such layers. Reported to Qt as QTBUG-153364
# (https://qt-project.atlassian.net/browse/QTBUG-153364); it is the only reason
# Linux ships this font, so Linux can go back to the system's emoji once every
# Qt that mdv builds against there has the fix.
#
# The compiler is Google's nanoemoji, run in a container so that nothing has to
# be installed and everyone gets the same versions.
set -euo pipefail
cd "$(dirname "$0")/.."

TWEMOJI=v17.0.3
# python:3.12. The packages are pinned in scripts/make-emoji-font.requirements.txt.
IMAGE=docker.io/library/python@sha256:b6c8b3cdda79aab46623f5a2c4a2262cc0f01d430dd5aab7f704c6f39d4bb1ba
OUT=resources/fonts/twemoji.ttf

ENGINE=$(command -v podman || command -v docker) ||
  { echo "make-emoji-font.sh: needs podman or docker" >&2; exit 1; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

git -c advice.detachedHead=false clone -q --depth 1 --branch "$TWEMOJI" \
  https://github.com/jdecked/twemoji.git "$TMP/twemoji"

cat > "$TMP/finish.py" <<'PY'
import sys
from fontTools.ttLib import TTFont
from fontTools.ttLib.tables.otTables import Ligature

source, target, version = sys.argv[1:]
font = TTFont(source)

# An emoji made of several characters is a ligature, and many of those spell
# out the invisible "show as emoji" mark (U+FE0F), as in white flag + FE0F +
# joiner + rainbow. Qt takes the mark out before it looks for ligatures, so
# each one needs a twin without it or it falls apart into its pieces.
mark = font.getBestCmap()[0xFE0F]
added = 0
for lookup in font["GSUB"].table.LookupList.Lookup:
    for table in lookup.SubTable:
        table = getattr(table, "ExtSubTable", table)
        for ligatures in getattr(table, "ligatures", {}).values():
            known = {tuple(l.Component) for l in ligatures}
            for ligature in list(ligatures):
                rest = tuple(c for c in ligature.Component if c != mark)
                if not rest or rest in known:
                    continue
                twin = Ligature()
                twin.Component = list(rest)
                twin.CompCount = len(rest) + 1
                twin.LigGlyph = ligature.LigGlyph
                ligatures.append(twin)
                known.add(rest)
                added += 1
            # The first match wins, so the longest has to come first.
            ligatures.sort(key=lambda l: -len(l.Component))

names = font["name"]
for name_id, text in {
    0: "Twemoji graphics (c) Twitter, Inc and other contributors",
    5: f"Version {version.lstrip('v')}; built for mdv",
    13: "Graphics licensed under CC BY 4.0. Converted to a font for mdv.",
    14: "https://creativecommons.org/licenses/by/4.0/",
}.items():
    names.setName(text, name_id, 3, 1, 0x409)
font.save(target)
print(f"{added} ligatures added")
PY

cp scripts/make-emoji-font.requirements.txt "$TMP/requirements.txt"

# SOURCE_DATE_EPOCH keeps the build date out of the font: the same input gives
# the same file.
EPOCH=$(git -C "$TMP/twemoji" log -1 --format=%ct)
"$ENGINE" run --rm -v "$TMP:/work:Z" -e SOURCE_DATE_EPOCH="$EPOCH" "$IMAGE" sh -euc "
  pip install -q --root-user-action=ignore --disable-pip-version-check \
    --no-deps -r /work/requirements.txt
  nanoemoji --color_format=glyf_colr_0 --family='Twemoji mdv' \
    --build_dir=/tmp/build --output_file=raw.ttf \
    /work/twemoji/assets/svg/*.svg > /work/build.log 2>&1 ||
    { tail -n 40 /work/build.log >&2; exit 1; }
  python /work/finish.py /tmp/build/raw.ttf /work/twemoji.ttf $TWEMOJI
"
cp "$TMP/twemoji.ttf" "$OUT"
echo "==> $OUT (Twemoji $TWEMOJI, $(wc -c < "$OUT") bytes)"
