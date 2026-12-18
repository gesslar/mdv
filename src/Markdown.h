#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include "FrontMatter.h"

// Markdown → HTML rendering helpers built on md4c-html.
//
// We don't use QTextDocument::setMarkdown because Qt's importer bakes
// explicit QTextCharFormat values into the document that override any
// CSS supplied via setDefaultStyleSheet (so prose / heading / code
// theming would silently no-op). Rendering markdown to clean HTML
// externally and then calling setHtml lets the document's stylesheet
// actually take effect.

namespace mdv {

// One heading in the document, in document order. Feeds both the outline
// panel and in-document anchor navigation; `id` is the slug injected onto
// the rendered <hN> tag, so a TOC click and a hand-written [x](#id) link
// resolve to the same anchor.
struct Heading {
  int level;     // 1..6
  QString text;  // plain-text label (inline markup stripped)
  QString id;    // slug, unique within the document
};

// One footnote: `[^name]: the note`, which the text marks with `[^name]`.
// Numbered in the order the text first marks them; one that is never marked
// is left out, and so is not here.
struct Footnote {
  int number;         // 1, 2, 3…, as the marks in the text show it
  QString id;         // the place a mark's link goes to: "fn-1"
  QString html;       // the note itself, inline HTML
  QStringList marks;  // the places it is marked, in order: "fnref-1-1", …
};

struct RenderResult {
  QString html;             // fragment suitable for QTextDocument::setHtml
  QList<Heading> headings;  // document order
  // The document's front matter, which `html` leaves out. Empty if none.
  QList<Property> properties;
  // The document's footnotes, which `html` leaves out too: the marks are in
  // it, as links to each note's `id`, and the notes are here.
  QList<Footnote> footnotes;
};

// Convert GFM-flavored markdown to HTML and extract the heading outline.
// Headings in the returned HTML carry a unique `id` matching the
// corresponding Heading::id. Front matter is split off into `properties`.
RenderResult renderMarkdown(const QString &markdown);

}  // namespace mdv
