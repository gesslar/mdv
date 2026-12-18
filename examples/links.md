# Links

Rest the pointer on a link and mdv says where it goes, before you follow it.
This page has one of each kind to try.

## Links that leave mdv

A link to the web opens in your browser. Its tooltip starts with a small box
and arrow, the mark of a link that goes outside mdv, and then the address.

- A plain one: [the CommonMark site](https://commonmark.org/)
- One with a path: [the CommonMark specification](https://spec.commonmark.org/0.31.2/#links)
- A bare address is a link too: https://github.github.com/gfm/
- Mail: [write to someone](mailto:someone@example.com)
- One whose author gave it a title, which shows over the address, in italics:
  [a link with a title](https://example.com/ "An example site, which goes nowhere")

### A long address

The start of an address, up to the first `/`, says whose site it is, and is
always shown whole. When an address is too long for one line, folders are left
out of its middle:

[a long address](https://docs.example.com/library/guides/operating-systems/linux/fedora/workstation/installing/signal-desktop/from-the-official-repository/install-signal-desktop.html?edition=workstation&release=45#add-the-repository)

Make the window narrow and look again.

### An address that isn't what it says

The text of a link is whatever its author typed. The tooltip is where it goes.

- The text is one site and the link another:
  [https://www.example.com/sign-in](https://example.net/sign-in)
- The real site's name is there, but only as the start of a longer one:
  [your account](https://example.com.account.sign-in.example.net/verify)
- The real site's name is before an `@`. What is before the `@` is not where
  a link goes, and the tooltip leaves it out:
  [your account](https://example.com@example.net/verify)
- A letter is borrowed from another alphabet. The "а" in this one is Cyrillic,
  and looks the same as the Latin "a". The tooltip shows the name encoded,
  starting `xn--`, which looks like nothing else:
  [exаmple.com](https://exаmple.com/)

A name that is simply in another script reads as itself:
[bücher.example](https://bücher.example/) and
[日本語.jp](https://日本語.jp/).

## Links to a place on this page

The tooltip is a bookmark, and the heading a link goes to.

- [Up to "A long address"](#a-long-address)
- [Down to "Links to other files"](#links-to-other-files)
- [To a place that isn't here](#no-such-heading), which goes nowhere: its
  tooltip is the bookmark and the name it asks for, struck through.

## Links to other files

A link to another Markdown file opens it in a new tab. The tooltip is a page,
and the file's whole path, however the link was written.

- Beside this one: [elements.md](elements.md)
- With a place in it: [front-matter.md](front-matter.md#lists)
- Up a folder: [the project's README](../README.md)
- With dots to work out: [syntax-highlighting.md](./../examples/syntax-highlighting.md)

### A file on another computer

A link can name a file on another computer on the network. Opening one means
calling on that computer, so its tooltip has the same mark as a link to the
web, and the computer's name is always shown whole.

- Written with slashes: [notes on a server](//server/share/notes.md)
- As a `file:` address: [notes on a server](file://server/share/team/notes.md)
- With backslashes, as Windows writes it, each one doubled for Markdown:
  [notes on a server](\\\\server\\share\\notes.md)

## A picture that is a link

[![the mdv logo](mdv-logo.png)](https://example.com/logo)
