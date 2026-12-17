#!/usr/bin/env python3
"""Check mdv theme colours against WCAG 2 contrast ratios.

Usage: theme-contrast.py <theme.json>...

Every element is measured in the colours it actually renders with: its
foreground on its own background (blockquotes, table headers, inline code
and code blocks have one; everything else sits on text.background).
Translucent colours are blended over what is under them first.

A foreground the theme leaves out renders as body text, so an element with
its own background is still checked, in body colour. Unset syntax colours
fall back to colours that are checked already and are skipped, and so do
unset callout colours, which fall back to the blockquote's.

Exit status: 0 if every colour reaches AA (4.5:1), 1 if any falls short,
2 if a theme file can't be read.
"""

import json
import sys

AA = 4.5

# Elements and the colours they render with, per the stylesheet template
# (resources/content/content.qss.template). A foreground the theme leaves out
# renders as body text (the template emits `color: ;`, so the element
# inherits); a background it leaves out is the page. Each entry is
# (label, foreground key, background key or None for the page).
ELEMENTS = [
    ("Body text", "text.foreground", None),
    ("Headings", "heading.foreground", None),
    ("Headings in quotes", "heading.foreground", "blockquote.background"),
    ("Links", "link.foreground", None),
    ("Inline code", "code.foreground", "code.inline.background"),
    ("Blockquote text", "blockquote.foreground", "blockquote.background"),
    ("Links in quotes", "link.foreground", "blockquote.background"),
    ("Table header", "table.header.foreground", "table.header.background"),
    ("Links in table headers", "link.foreground", "table.header.background"),
    ("Code block text", "text.foreground", "code.background"),
]

# GitHub alerts ("> [!NOTE]"): each kind's title, on the blockquote background.
# A kind the theme leaves out uses the blockquote's own text colour, which is
# checked already.
CALLOUTS = ["note", "tip", "important", "warning", "caution"]

def parse(hex_colour, base=None):
    h = hex_colour.lstrip("#")
    if len(h) == 3:  # #RGB, which THEMING.md allows
        h = "".join(c * 2 for c in h)
    rgb = [int(h[i:i + 2], 16) for i in (0, 2, 4)]
    if len(h) == 8 and base is not None:
        a = int(h[6:8], 16) / 255
        rgb = [round(a * c + (1 - a) * b) for c, b in zip(rgb, base)]
    return rgb


def luminance(rgb):
    def channel(v):
        v /= 255
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4

    r, g, b = map(channel, rgb)
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def ratio(a, b):
    hi, lo = sorted([luminance(a), luminance(b)], reverse=True)
    return (hi + 0.05) / (lo + 0.05)


def grade(r):
    if r >= 7:
        return "AAA"
    if r >= AA:
        return "AA"
    if r >= 3:
        return "AA-large"
    return "FAIL"


def check(path):
    """Print a report for one theme and return the number of failures."""
    with open(path) as f:
        theme = json.load(f)

    colours = theme["colors"]
    page = parse(colours["text.background"])

    def bg(key):
        return parse(colours[key], page) if key in colours else page

    # (label, colour as authored, effective foreground, background)
    rows = []
    for label, fg_key, bg_key in ELEMENTS:
        fg_set = fg_key in colours
        bg_set = bg_key is not None and bg_key in colours
        # On the page, an unset foreground is just body text again; on its own
        # background it still needs checking, as body text on that background.
        if not fg_set and not bg_set:
            continue
        key = fg_key if fg_set else "text.foreground"
        if not fg_set:
            label += " (body colour)"
        back = bg(bg_key) if bg_key else page
        rows.append((label, colours[key], parse(colours[key], back), back))

    quote = bg("blockquote.background")
    for kind in CALLOUTS:
        k = f"callout.{kind}"
        if k in colours:
            rows.append((f"Callout: {kind}", colours[k], parse(colours[k], quote),
                         quote))

    # Syntax colours sit on code blocks. Unset ones fall back to another syntax
    # key (Highlighter.cpp) or to code block text, which are checked already.
    code = bg("code.background")
    for k in colours:
        if k.startswith("syntax.") and not k.endswith(".style"):
            rows.append((f"Code: {k[7:]}", colours[k], parse(colours[k], code),
                         code))

    print(f"== {theme.get('name', path)} ({path})")
    failures = 0
    for label, authored, fore, back in rows:
        r = ratio(fore, back)
        mark = "  "
        if r < AA:
            failures += 1
            mark = "✗ "
        print(f"  {mark}{label:36} {authored:10} {r:5.2f}  {grade(r)}")
    print()
    return failures


def main(paths):
    if not paths:
        print(__doc__.strip(), file=sys.stderr)
        return 2

    failures = 0
    for path in paths:
        try:
            failures += check(path)
        except (OSError, ValueError, KeyError) as e:
            print(f"{path}: cannot check theme: {e}", file=sys.stderr)
            return 2

    if failures:
        print(f"{failures} colour(s) below AA ({AA}:1)")
        return 1
    print(f"All colours meet AA ({AA}:1)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
