#include "Markdown.h"

#include <md4c-html.h>

#include <algorithm>
#include <array>

#include <QByteArray>
#include <QChar>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSet>

#include "CodiconFont.h"
#include "Highlighter.h"
#include "UserGrammars.h"

namespace mdv {

namespace {

Q_LOGGING_CATEGORY(lcMarkdown, "mdv.markdown")

// Put in front of the tags md4c itself writes for a quote and an alert, so
// that wrapBlockquotes() can tell them from the same tags written as raw HTML
// in the document: text never holds it, since it is taken out of everything
// else on its way through here.
constexpr char kOwnTag = '\x01';

// md4c hands over its own tags whole, each in a call of its own, and raw HTML
// from the document a line's text at a time, without the line's end. So a
// piece that is exactly one of these, line end and all, is md4c's own.
void appendChunk(const MD_CHAR *text, MD_SIZE size, void *userData) {
  auto *out = static_cast<QByteArray *>(userData);
  const QByteArrayView piece(text, static_cast<qsizetype>(size));
  static constexpr std::array<QByteArrayView, 5> own = {
      QByteArrayView("<blockquote>\n"), QByteArrayView("</blockquote>\n"),
      QByteArrayView("<div class=\"admonition-"), QByteArrayView("</div>\n"),
      QByteArrayView("<section class=\"footnotes\">\n<ol>\n")};
  if(std::ranges::find(own, piece) != own.cend()) {
    out->append(kOwnTag);
    out->append(piece);
    return;
  }
  const qsizetype from = out->size();
  out->append(piece);
  if(piece.contains(kOwnTag)) {
    QByteArray rest = out->sliced(from);
    rest.replace(kOwnTag, "");
    out->truncate(from);
    out->append(rest);
  }
}

// Reverse md4c's HTML escaping of code-block content so we can re-tokenize it.
// &amp; must come last so an already-decoded "&" isn't re-interpreted.
QString unescapeHtml(QString s) {
  s.replace(QLatin1String("&lt;"), QLatin1String("<"));
  s.replace(QLatin1String("&gt;"), QLatin1String(">"));
  s.replace(QLatin1String("&quot;"), QLatin1String("\""));
  s.replace(QLatin1String("&#39;"), QLatin1String("'"));
  // md4c after 0.6.0 escapes the apostrophe too, in this spelling.
  s.replace(QLatin1String("&#x27;"), QLatin1String("'"));
  s.replace(QLatin1String("&amp;"), QLatin1String("&"));
  return s;
}

// Run each fenced code block that carries a language through the syntax
// highlighter. Blocks without a language are left exactly as md4c emitted them
// (KSyntaxHighlighting has no content-based auto-detection like highlight.js).
QString highlightCodeBlocks(const QString &html) {
  UserGrammars::refresh();
  static const QRegularExpression re(
      QStringLiteral(
          "<pre><code(?: class=\"language-([^\"]*)\")?>(.*?)</code></pre>"),
      QRegularExpression::DotMatchesEverythingOption);

  QString out;
  out.reserve(html.size());
  qsizetype last = 0;
  QRegularExpressionMatchIterator it = re.globalMatch(html);
  while(it.hasNext()) {
    const QRegularExpressionMatch m = it.next();
    out.append(QStringView(html).sliced(last, m.capturedStart() - last));
    last = m.capturedEnd();

    // md4c terminates code-block content with a newline, which renders as a
    // trailing blank line inside the <pre>; drop exactly one.
    QString inner = m.captured(2);
    if(inner.endsWith(QLatin1Char('\n'))) inner.chop(1);

    // md4c puts the whole info string in the class; the language is its first
    // whitespace-delimited token.
    const QString lang =
        m.captured(1).split(QLatin1Char(' '), Qt::SkipEmptyParts).value(0);
    // Wrap each block in a single-cell table. Qt's QTextDocument only renders
    // the CSS box model (border + padding) on table cells, never on block
    // elements like <pre>, so the cell is what carries the frame and the inset.
    // It also fills the background as one rectangle instead of the per-line
    // fill a <pre> background does — which is what caused the seam artifacts.
    if(lang.isEmpty()) {
      // Unlabeled / unknown blocks aren't highlighted; re-emit the already-
      // escaped content with the trailing newline trimmed.
      out.append(QStringLiteral(
          "<table class=\"codeblock\" width=\"100%\"><tr><td><pre><code>"));
      out.append(inner);
      out.append(QStringLiteral("</code></pre></td></tr></table>"));
      continue;
    }

    out.append(QStringLiteral("<table class=\"codeblock\" width=\"100%\">"
                              "<tr><td><pre><code class=\"language-%1\">")
                   .arg(lang.toHtmlEscaped()));
    out.append(highlightCode(unescapeHtml(inner), lang));
    out.append(QStringLiteral("</code></pre></td></tr></table>"));
  }
  out.append(QStringView(html).sliced(last));
  return out;
}

// The title of a callout of <kind>, with its icon when the icon font is there.
// Empty for a kind md4c doesn't make.
QString calloutTitle(QStringView kind) {
  struct Kind {
    QLatin1String name;
    QLatin1String title;
    char16_t icon;  // the Codicon GitHub's octicon is closest to
  };
  static const std::array<Kind, 5> kinds = {{
      {.name = QLatin1String("note"),
       .title = QLatin1String("Note"),
       .icon = 0xEA74},  // info
      {.name = QLatin1String("tip"),
       .title = QLatin1String("Tip"),
       .icon = 0xEA61},  // lightbulb
      {.name = QLatin1String("important"),
       .title = QLatin1String("Important"),
       .icon = 0xEB42},  // report
      {.name = QLatin1String("warning"),
       .title = QLatin1String("Warning"),
       .icon = 0xEA6C},  // warning
      {.name = QLatin1String("caution"),
       .title = QLatin1String("Caution"),
       .icon = 0xEBA5},  // stop-circle
  }};
  // An array's iterator is a pointer here and a class of its own on Windows.
  // NOLINTNEXTLINE(readability-qualified-auto)
  const auto it = std::ranges::find_if(kinds, [&](const Kind &k) {
    return kind == k.name;
  });
  if(it == kinds.cend()) return {};
  QString icon;
  if(const QString family = Codicon::family(); !family.isEmpty()) {
    icon = QStringLiteral("<span style=\"font-family:'%1'\">%2</span>&nbsp;")
               .arg(family, QChar(it->icon));
  }
  return QStringLiteral("<p class=\"callout-title %1\">").arg(it->name) + icon +
         it->title + QStringLiteral("</p>");
}

// Turn each quote into a single-cell table, mirroring the code block
// treatment: Qt only renders the CSS box model (border, padding) on table
// cells, never on block elements, so the cell is what carries the quote's
// bar, fill and inset. The <blockquote> tags themselves are dropped: inside
// the cell, the element would only add a block of its own, which Qt draws as
// an empty line above a code block or nested quote that opens the quote; the
// cell's style gives the text its colour instead. Every level gets its own
// table, so a quote inside a quote has a bar and inset of its own; the inner
// ones are also marked "nested", which the stylesheet uses to drop their
// margins.
//
// A GitHub alert ("> [!NOTE]") comes from md4c as
// <div class="admonition-note"> with a title paragraph. It becomes the same
// table, marked "callout" and with its kind, which the stylesheet colours, and
// a title with an icon in place of md4c's.
//
// The cell has a class of its own, "quote" and a callout's kind, and the
// stylesheet's rules name the cell. A rule naming the table would reach every
// cell inside it: a code block's, a table's, or another quote's or callout's.
//
// Only the tags md4c wrote are read, which appendChunk() marked. They are
// always in pairs and properly inside each other, which a document's own HTML
// need not be: a <blockquote> or <div> written there, closed or not, in a
// comment or in an attribute, is left exactly as it is, and can't open or
// close a quote. A raw <blockquote> is therefore drawn by Qt as it stands,
// in the quote's text colour (the stylesheet's `blockquote` rule), without
// the bar and fill.
QString wrapBlockquotes(const QString &html) {
  static const QRegularExpression tag(
      QStringLiteral("\\x01(?:<blockquote>|</blockquote>|</div>"
                     "|<div class=\"admonition-([a-z]+)\">"
                     "(?:<p class=\"admonition-title\">[^<]*</p>)?)"));
  // An alert of a kind there is no title for stays the div md4c made.
  enum Open { Table, Div };

  QString out;
  out.reserve(html.size() + 64);
  QList<Open> open;
  int tables = 0;        // quotes and callouts open
  qsizetype copied = 0;  // everything before this index is already in `out`
  const auto upTo = [&](const QRegularExpressionMatch &m) {
    out.append(QStringView(html).sliced(copied, m.capturedStart() - copied));
    copied = m.capturedEnd();
  };
  // `kind` is a callout's, empty for a plain quote.
  const auto table = [&](const QString &kind) {
    out.append(
        QStringLiteral("<table class=\"blockquote%1%2\" width=\"100%\"><tr>"
                       "<td class=\"quote%3\">")
            .arg(kind.isEmpty() ? QString()
                                : QStringLiteral(" callout ") + kind,
                 tables > 0 ? QStringLiteral(" nested") : QString(),
                 kind.isEmpty() ? QString() : u' ' + kind));
    open << Table;
    ++tables;
  };

  for(auto it = tag.globalMatch(html); it.hasNext();) {
    const QRegularExpressionMatch m = it.next();
    const QStringView found = m.capturedView().sliced(1);  // past the mark
    upTo(m);
    if(found.startsWith(u"<blockquote>")) {
      table(QString());
    } else if(found.startsWith(u"<div")) {
      const QString title = calloutTitle(m.capturedView(1));
      if(title.isEmpty() || !found.endsWith(u"</p>")) {
        out.append(found);
        open << Div;
      } else {
        table(m.captured(1));
        out.append(title);
      }
    } else if(!open.isEmpty() && open.takeLast() == Table) {
      out.append(QStringLiteral("</td></tr></table>"));
      --tables;
    } else {
      // A div's own closing tag. (Or nothing was open, which can't happen:
      // md4c closes only what it opened.)
      out.append(found);
    }
  }
  out.append(QStringView(html).sliced(copied));
  return out;
}

// Strip HTML tags from a heading's inner markup so the outline label and the
// slug are computed from the plain text (md4c renders inline `**`, `code`,
// links etc. as nested tags inside the <hN>).
QString stripTags(QString s) {
  static const QRegularExpression tag(QStringLiteral("<[^>]*>"));
  return s.remove(tag);
}

// GitHub-flavored heading slug, so an anchor generated here matches the one
// GitHub renders for the same heading (the app already parses GFM): lowercase;
// letters, digits, underscores and existing hyphens are kept; each whitespace
// char becomes a hyphen; every other character is dropped. Deliberately does
// *not* collapse the resulting hyphens — "FAQ & Troubleshooting" slugs to
// "faq--troubleshooting" on GitHub, and we mirror that so cross-referenced
// links resolve identically in both places.
QString slugify(const QString &text) {
  QString out;
  out.reserve(text.size());
  for(const QChar ch : text) {
    if(ch.isLetterOrNumber()) out.append(ch.toLower());
    else if(ch == u'_' || ch == u'-') out.append(ch);
    else if(ch.isSpace()) out.append(u'-');
    // else: dropped
  }
  return out;
}

// Inject a unique `id` onto every <h1>..<h6> md4c emitted and collect the
// heading outline in document order. Single source of truth: the id written
// into the HTML is the same id recorded in the Heading, so a TOC click and an
// in-document #anchor link resolve identically. Duplicate slugs get a -1, -2,
// … suffix (GitHub semantics).
QString injectHeadingIds(const QString &html, QList<Heading> &headings) {
  static const QRegularExpression re(
      QStringLiteral("<h([1-6])>(.*?)</h\\1>"),
      QRegularExpression::DotMatchesEverythingOption);

  QString out;
  out.reserve(html.size() + 64);
  qsizetype last = 0;
  QSet<QString> used;

  QRegularExpressionMatchIterator it = re.globalMatch(html);
  while(it.hasNext()) {
    const QRegularExpressionMatch m = it.next();
    out.append(QStringView(html).sliced(last, m.capturedStart() - last));
    last = m.capturedEnd();

    const int level = m.captured(1).toInt();
    const QString inner = m.captured(2);
    const QString text = unescapeHtml(stripTags(inner)).trimmed();

    QString base = slugify(text);
    if(base.isEmpty()) base = QStringLiteral("section");
    QString id = base;
    for(int n = 1; used.contains(id); ++n)
      id = base + QLatin1Char('-') + QString::number(n);
    used.insert(id);

    headings.append({.level = level, .text = text, .id = id});
    out.append(QStringLiteral("<h%1 id=\"%2\">%3</h%1>")
                   .arg(QString::number(level), id.toHtmlEscaped(), inner));
  }
  out.append(QStringView(html).sliced(last));
  return out;
}

// Task lists. md4c renders `- [x] item` as
//   <li class="task-list-item"><input type="checkbox" ... disabled checked>item
// but Qt's rich text has no <input>, so the checkbox was silently dropped and
// a done item looked exactly like a pending one. Qt does have checkable list
// markers, spelled <li class="checked"> / <li class="unchecked">: rewrite to
// that and the box is drawn where the bullet would be.
// md4c writes strikethrough (~~text~~) as <del>. Qt's rich-text importer only
// learned that tag in 6.11; on 6.10 (the Windows and Flatpak builds, Ubuntu
// 26.04) it is dropped and the text shows unstruck. <s> means the same and
// every Qt 6 understands it. Code is HTML-escaped by this point, so a literal
// "<del>" inside a code block is "&lt;del&gt;" and is left alone.
QString strikeDeletedText(const QString &html) {
  static const QRegularExpression open(QStringLiteral("<del(\\s[^>]*)?>"));
  QString out = html;
  out.replace(open, QStringLiteral("<s\\1>"));  // keep any attributes
  out.replace(QLatin1String("</del>"), QLatin1String("</s>"));
  return out;
}

// Footnotes. md4c writes the marks where they are, as
//   <sup><a href="#fn-1" id="fnref-1-1">1</a></sup>
// and the notes after everything else, as
//   <section class="footnotes"><ol><li id="fn-1">
//   the note<a href="#fnref-1-1" class="footnote-backref">&#8617;</a>
//   </li></ol></section>
// Qt's rich text has no <section>, and the notes are not part of the text:
// they are taken out of <html> here and handed back as a list, for the view
// to show as it likes. Only the section md4c wrote is taken, which
// appendChunk() marked: one of that name the document wrote itself, in HTML
// of its own, is the document's text however much like md4c's it is made,
// and stays on the page.
QList<Footnote> takeFootnotes(QString &html) {
  static const QLatin1String open("\x01<section class=\"footnotes\">\n<ol>\n");
  static const QLatin1String close("</ol>\n</section>\n");
  const qsizetype start = html.lastIndexOf(open);
  if(start < 0) return {};
  // Whatever comes of it, the mark has done its work.
  const auto unmarked = [&html, start] {
    html.remove(start, 1);
    return QList<Footnote>();
  };
  if(!html.endsWith(close)) return unmarked();

  static const QRegularExpression item(
      QStringLiteral("<li id=\"fn-(\\d+)\">\\n(.*?)\\n</li>\\n"),
      QRegularExpression::DotMatchesEverythingOption);
  static const QRegularExpression back(QStringLiteral(
      " ?<a href=\"#(fnref-\\d+-\\d+)\" class=\"footnote-backref\">"
      "&#8617;</a>"));
  const QStringView notes = QStringView(html).sliced(
      start + open.size(), html.size() - close.size() - start - open.size());
  QList<Footnote> footnotes;
  qsizetype read = 0;
  QRegularExpressionMatchIterator it = item.globalMatchView(notes);
  while(it.hasNext()) {
    const QRegularExpressionMatch m = it.next();
    if(m.capturedStart() != read) return unmarked();  // not a note
    read = m.capturedEnd();
    Footnote note{.number = m.capturedView(1).toInt(),
                  .id = QStringLiteral("fn-") + m.capturedView(1),
                  .html = m.captured(2),
                  .marks = {}};
    QRegularExpressionMatchIterator marks = back.globalMatch(note.html);
    while(marks.hasNext()) note.marks.append(marks.next().captured(1));
    note.html.remove(back);
    footnotes.append(note);
  }
  if(read != notes.size() || footnotes.isEmpty()) return unmarked();
  html.truncate(start);
  return footnotes;
}

QString markTaskListItems(const QString &html) {
  static const QRegularExpression re(QStringLiteral(
      "<li class=\"task-list-item\">\\s*<input type=\"checkbox\"[^>]*>"));
  QString out;
  out.reserve(html.size());
  qsizetype last = 0;
  QRegularExpressionMatchIterator it = re.globalMatch(html);
  while(it.hasNext()) {
    const QRegularExpressionMatch m = it.next();
    out.append(QStringView(html).sliced(last, m.capturedStart() - last));
    last = m.capturedEnd();
    // `checked` only ever appears as the bare attribute at the end of the tag.
    const bool checked = m.capturedView().endsWith(QLatin1String(" checked>"));
    out.append(checked ? QStringLiteral("<li class=\"checked\">")
                       : QStringLiteral("<li class=\"unchecked\">"));
  }
  out.append(QStringView(html).sliced(last));
  return out;
}

}  // namespace

RenderResult renderMarkdown(const QString &markdown) {
  const FrontMatter front = parseFrontMatter(markdown);
  const QString body = markdown.sliced(front.bodyStart);
  const QByteArray utf8 = body.toUtf8();

  // GFM dialect — tables, task lists, strikethrough, autolinks — matches
  // what Qt's setMarkdown was doing.
  constexpr unsigned parserFlags = MD_DIALECT_GITHUB;
  // No special render flags — we want a clean HTML fragment.
  constexpr unsigned rendererFlags = 0;

  QByteArray html;
  html.reserve(utf8.size() * 2);

  const int rc = md_html(utf8.constData(), static_cast<MD_SIZE>(utf8.size()),
                         appendChunk, &html, parserFlags, rendererFlags);

  // md_html returns 0 on success, -1 on failure. On failure the output
  // is incomplete or empty, which would let DocumentView push a blank
  // setHtml and show nothing. Fall back to a plain-text rendering of the
  // raw markdown so the user at least sees the content (and the warning
  // tells them something went wrong).
  if(rc != 0) {
    qCWarning(lcMarkdown) << "md4c parse failed (rc=" << rc
                          << "), falling back to plain-text rendering";
    return {.html = QStringLiteral("<pre>%1</pre>").arg(body.toHtmlEscaped()),
            .headings = {},
            .properties = front.properties,
            .footnotes = {}};
  }

  // Heading ids are injected first, on the clean md4c output, so the same
  // <hN> text the outline reads is what carries the slug. Blockquotes are
  // wrapped next, going by the tags md4c marked as its own; code-block
  // highlighting runs last and still finds any <pre><code> nested inside a
  // wrapped quote.
  RenderResult result;
  result.properties = front.properties;
  QString whole = QString::fromUtf8(html);
  result.footnotes = takeFootnotes(whole);
  for(Footnote &note : result.footnotes)
    note.html = strikeDeletedText(note.html);
  const QString withIds = injectHeadingIds(whole, result.headings);
  result.html = highlightCodeBlocks(
      wrapBlockquotes(markTaskListItems(strikeDeletedText(withIds))));
  return result;
}

}  // namespace mdv
