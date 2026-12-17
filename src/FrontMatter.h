#pragma once

#include <QList>
#include <QString>

// Front matter: the block of `key: value` metadata many Markdown files open
// with, between two `---` lines. It isn't Markdown, so it is taken off the
// document before rendering and shown as the Properties panel instead.

namespace mdv {

struct Property {
  QString key;       // empty for an item of a list
  QString value;     // as a reader sees it: unquoted, lists joined by commas
  bool raw = false;  // value is YAML source we couldn't read, as written
  // A nested object's own properties, or a list's items when any of them is
  // an object. Each item has no key, and is an object (its properties here in
  // turn) or a plain value.
  QList<Property> children;
  bool list = false;  // children are a list's items rather than keys
};

struct FrontMatter {
  QList<Property> properties;  // empty: the document has no front matter
  // Where the Markdown starts: just past the closing line, or 0 if there is
  // no front matter.
  qsizetype bodyStart = 0;
};

// Recognise front matter at the very start of `text`. Deliberately strict, so
// that a document which merely opens with a horizontal rule is left alone:
// the first line must be `---`, the next must not be blank, and everything up
// to the closing `---` (or `...`) has to read as top-level YAML keys.
FrontMatter parseFrontMatter(const QString &text);

}  // namespace mdv
