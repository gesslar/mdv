# Markdown Elements

This document shows every Markdown element mdv styles. Use it to check a theme
end to end.

## Headings

# Heading 1
## Heading 2
### Heading 3
#### Heading 4
##### Heading 5
###### Heading 6

## Text emphasis

Regular paragraph text with **bold**, *italic*, ***bold italic***, and
~~strikethrough~~. Inline `code spans` sit inline with surrounding prose, and a
[link to somewhere](https://example.com) carries the link styling. A bare
autolink: <https://example.com>.

A second paragraph follows the first to show paragraph spacing. Lorem ipsum
dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt
ut labore et dolore magna aliqua.

## Images

A local image, resolved relative to this document's folder:

![The mdv logo](mdv-logo.png)

An image inside a link (click-through to a target), and an inline image ![the
mdv logo](mdv-logo.png) sitting within a line of prose:

[![The mdv logo, linked](mdv-logo.png)](https://example.com)

## Lists

Unordered, with nesting:

- First item
- Second item
  - Nested item
  - Another nested item
    - Deeper still
- Third item

Ordered:

1. First step
2. Second step
   1. Sub-step a
   2. Sub-step b
3. Third step

Task list:

- [x] Completed task
- [ ] Pending task
- [ ] Another pending task

## Tables

| Option        | Description                  | [Default](https://example.com) |
| ------------- | ---------------------------- | ------- |
| `--name`      | Package name (required)      | —       |
| `--version`   | Package version              | `1.0.0` |
| `--release`   | Release number               | `1`     |
| `--verbose`   | Print extra diagnostics      | `false` |

## Blockquotes

> A single-level blockquote. It should pick up the blockquote border, background
> and foreground from the active theme, and [a link](https://example.com) in it
> keeps the link color.
>
> > A nested blockquote, one level deeper, with a bar and inset of its own.
> >
> > > And a third level, the way a reply quoting a reply looks.
> >
> > Back at the second level.
>
> Back at the first level. A code block inside a quote keeps its own frame:
>
> ```c
> printf("quoted\n");
> ```

- A quote can sit in a list item too:

  > Quoted inside the list.

## Admonitions

A quote whose first line is a marker alone is a GitHub alert, drawn as a
callout: the marker becomes a title with an icon, and the bar and title take the
kind's colour from the theme (`callout.*`).

> [!NOTE]
> Useful information that users should know, even when skimming.

> [!TIP]
> Helpful advice for doing things better or more easily.

> [!IMPORTANT]
> Key information users need to know to achieve their goal.

> [!WARNING]
> Urgent information that needs immediate attention to avoid problems.

> [!CAUTION]
> Advises about risks or negative outcomes of certain actions.

An unknown marker, or a marker with text after it on the same line, is a plain
quote:

> [!FOO]
> Not a kind GitHub knows.

> [!NOTE] Text on the marker's own line.

## Inline vs block code

Inline code like `printf("%d\n", n)` is styled distinctly from a fenced block:

```c
#include <stdio.h>

int main(void) {
  printf("Hello, world!\n");
  return 0;
}
```

## Footnotes

A sentence can carry a note,[^note] and so can another.[^second] The same note
can be marked more than once.[^note]

The notes are at the end of the page, behind the **Footnotes** bar. Click a
number to go to its note, and the note's arrow to come back.

[^note]: The note itself, with *emphasis* and a [link](https://commonmark.org).
[^second]: A second note. They are numbered in the order the text marks them.

## Horizontal rule

Above the rule.

---

Below the rule.
