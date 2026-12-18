// Markdown → HTML rendering and the heading outline (src/Markdown.*).
//
// What the renderer promises: GitHub-flavored markdown in; an HTML fragment
// out whose headings carry unique GitHub-style ids, plus an outline whose ids
// match those in the HTML exactly. Code blocks come out wrapped in, and
// blockquotes turned into, single-cell tables, because that is the only box
// Qt's document engine will paint a border and padding on.

#include <array>
#include <functional>

#include <QRegularExpression>
#include <QSet>
#include <QTextDocument>

#include "CodiconFont.h"
#include "Markdown.h"
#include "TestSupport.h"

using mdv::Heading;
using mdv::renderMarkdown;
using mdv::RenderResult;

namespace {

int countOf(const QString &haystack, const QString &needle) {
  return static_cast<int>(haystack.count(needle));
}

}  // namespace

class TestMarkdown : public QObject {
  Q_OBJECT

private slots:
  // --- Footnotes -------------------------------------------------------

  // The notes are taken out of the page and handed back as a list; the marks
  // stay in the text, as links to them.
  void footnotesAreTakenOutOfThePage() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("Tea.[^1] Coffee,[^venice] and tea again.[^1]\n\n"
                       "[^1]: A short note.\n"
                       "[^venice]: With **bold** and ~~struck~~.\n\n"
                       "After the notes.\n"));
    QVERIFY(!r.html.contains(QLatin1String("section")));
    QVERIFY(!r.html.contains(QLatin1String("A short note")));
    QVERIFY(r.html.contains(QLatin1String("After the notes.")));
    QVERIFY(r.html.contains(
        QLatin1String("<sup><a href=\"#fn-1\" id=\"fnref-1-1\">1</a></sup>")));
    QVERIFY(r.html.contains(
        QLatin1String("<sup><a href=\"#fn-1\" id=\"fnref-1-2\">1</a></sup>")));

    QCOMPARE(r.footnotes.size(), 2);
    QCOMPARE(r.footnotes.at(0).number, 1);
    QCOMPARE(r.footnotes.at(0).id, QStringLiteral("fn-1"));
    QCOMPARE(r.footnotes.at(0).html, QStringLiteral("A short note."));
    // Marked twice, so there are two ways back.
    QCOMPARE(r.footnotes.at(0).marks,
             QStringList(
                 {QStringLiteral("fnref-1-1"), QStringLiteral("fnref-1-2")}));
    QCOMPARE(r.footnotes.at(1).number, 2);
    QCOMPARE(r.footnotes.at(1).id, QStringLiteral("fn-2"));
    QCOMPARE(r.footnotes.at(1).html,
             QStringLiteral("With <strong>bold</strong> and <s>struck</s>."));
    QCOMPARE(r.footnotes.at(1).marks,
             QStringList({QStringLiteral("fnref-2-1")}));
  }

  // Numbered as the text first marks them, whatever order they are written
  // in. A note nothing marks is left out, and a mark with no note is text.
  void footnotesAreNumberedAsTheTextMarksThem() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("One[^b] two[^a] and none[^nope].\n\n"
                                      "[^unused]: Never marked.\n"
                                      "[^a]: Note A.\n"
                                      "[^b]: Note B.\n"));
    QCOMPARE(r.footnotes.size(), 2);
    QCOMPARE(r.footnotes.at(0).html, QStringLiteral("Note B."));
    QCOMPARE(r.footnotes.at(1).html, QStringLiteral("Note A."));
    QVERIFY(r.html.contains(QLatin1String("[^nope]")));
  }

  void aPageWithoutFootnotesHasNone() {
    QVERIFY(renderMarkdown(QStringLiteral("Just text.\n")).footnotes.isEmpty());
    // A reference-style link's definition is not a footnote.
    QVERIFY(
        renderMarkdown(QStringLiteral("[a][1]\n\n[1]: https://example.com\n"))
            .footnotes.isEmpty());
  }

  // A section of that name in the document's own HTML is the document's,
  // however much like md4c's it is made: it stays on the page, and is not
  // put away behind the bar.
  void aSectionTheDocumentWroteIsLeftAlone_data() {
    QTest::addColumn<QString>("markdown");
    QTest::newRow("a list of its own")
        << QStringLiteral("Text.\n\n<section class=\"footnotes\">\n<ol>\n"
                          "<li>mine</li>\n</ol>\n</section>\n");
    QTest::newRow("made exactly like md4c's")
        << QStringLiteral("Text.\n\n<section class=\"footnotes\">\n<ol>\n"
                          "<li id=\"fn-1\">\nmine\n</li>\n</ol>\n"
                          "</section>\n");
    QTest::newRow("on one line")
        << QStringLiteral("Text.\n\n<section class=\"footnotes\"><ol>"
                          "<li id=\"fn-1\">mine</li></ol></section>\n");
  }
  void aSectionTheDocumentWroteIsLeftAlone() {
    QFETCH(QString, markdown);
    const RenderResult r = renderMarkdown(markdown);
    QVERIFY(r.footnotes.isEmpty());
    QVERIFY(r.html.contains(QLatin1String("mine")));
    QVERIFY(r.html.contains(QLatin1String("<section class=\"footnotes\">")));
    QVERIFY(!r.html.contains(QChar(0x01)));
  }

  // The same in a document that has footnotes of its own as well: md4c's
  // section is taken, and the document's is not.
  void aSectionTheDocumentWroteIsNotTakenWithTheNotes() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("Text.[^a]\n\n[^a]: A real note.\n\n"
                       "<section class=\"footnotes\">\n<ol>\n"
                       "<li id=\"fn-9\">\nmine\n</li>\n</ol>\n</section>\n"));
    QCOMPARE(r.footnotes.size(), 1);
    QCOMPARE(r.footnotes.at(0).html, QStringLiteral("A real note."));
    QVERIFY(r.html.contains(QLatin1String("mine")));
    QVERIFY(!r.html.contains(QLatin1String("A real note.")));
    QVERIFY(!r.html.contains(QChar(0x01)));
  }

  // No page is left with the renderer's own mark in it.
  void noMarkIsLeftInAPageWithFootnotes() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("> Quoted.[^a]\n\nText.\n\n[^a]: Note.\n"));
    QCOMPARE(r.footnotes.size(), 1);
    QVERIFY(!r.html.contains(QChar(0x01)));
    QVERIFY(!r.footnotes.at(0).html.contains(QChar(0x01)));
  }

  // --- Outline ---------------------------------------------------------

  void emptyInputRendersNothing() {
    const RenderResult r = renderMarkdown(QString());
    QVERIFY(r.html.trimmed().isEmpty());
    QVERIFY(r.headings.isEmpty());
  }

  void outlineListsHeadingsInDocumentOrder() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("# One\n\ntext\n\n### Three\n\n## Two\n\n###### Six\n"));
    QCOMPARE(r.headings.size(), 4);
    QCOMPARE(r.headings[0].level, 1);
    QCOMPARE(r.headings[0].text, QStringLiteral("One"));
    QCOMPARE(r.headings[1].level, 3);
    QCOMPARE(r.headings[1].text, QStringLiteral("Three"));
    QCOMPARE(r.headings[2].level, 2);
    QCOMPARE(r.headings[2].text, QStringLiteral("Two"));
    QCOMPARE(r.headings[3].level, 6);
    QCOMPARE(r.headings[3].text, QStringLiteral("Six"));
  }

  void setextHeadingsCount() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("Title\n=====\n\nSub\n---\n"));
    QCOMPARE(r.headings.size(), 2);
    QCOMPARE(r.headings[0].level, 1);
    QCOMPARE(r.headings[1].level, 2);
  }

  // Every outline id must be the id on the matching <hN> tag: the outline
  // jumps by scrolling to that anchor, so a mismatch is a dead outline row.
  void outlineIdsAreTheIdsInTheHtml() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("# Alpha\n\n## Beta **bold**\n\n### "
                                      "Gamma `code`\n\n## Beta **bold**\n"));
    QCOMPARE(r.headings.size(), 4);
    for(const Heading &h : r.headings) {
      const QString open =
          QStringLiteral("<h%1 id=\"%2\">").arg(h.level).arg(h.id);
      QVERIFY2(r.html.contains(open), qPrintable(open));
    }
    // And no heading is left without an id.
    static const QRegularExpression bare(QStringLiteral("<h[1-6]>"));
    QVERIFY(!r.html.contains(bare));
  }

  void slugs_data() {
    QTest::addColumn<QString>("heading");
    QTest::addColumn<QString>("slug");

    // These mirror what GitHub generates for the same heading, so a link
    // written for GitHub resolves the same way here.
    QTest::newRow("words") << "Hello World" << "hello-world";
    QTest::newRow("case") << "MiXeD CaSe" << "mixed-case";
    QTest::newRow("punctuation dropped, hyphens not collapsed")
        << "FAQ & Troubleshooting" << "faq--troubleshooting";
    QTest::newRow("underscore and hyphen kept")
        << "snake_case-and-kebab" << "snake_case-and-kebab";
    QTest::newRow("digits and dots") << "Version 2.0" << "version-20";
    QTest::newRow("symbols") << "C++ / Rust" << "c--rust";
    QTest::newRow("non-ascii letters kept") << "Café Münster"
                                            << "café-münster";
    QTest::newRow("emoji dropped, spaces kept")
        << QString::fromUtf8("🇨🇦 Cautionary 🇨🇦") << "-cautionary-";
    QTest::newRow("inline code") << "`code` in heading" << "code-in-heading";
    QTest::newRow("bold and link")
        << "**Bold** and [link](http://example.com)" << "bold-and-link";
    QTest::newRow("nothing sluggable") << "!!!" << "section";
  }

  void slugs() {
    QFETCH(QString, heading);
    QFETCH(QString, slug);
    const RenderResult r = renderMarkdown(QStringLiteral("# ") + heading);
    QCOMPARE(r.headings.size(), 1);
    QCOMPARE(r.headings[0].id, slug);
  }

  void duplicateHeadingsGetNumberedSuffixes() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("# A\n\n# A\n\n# A\n"));
    QCOMPARE(r.headings.size(), 3);
    QCOMPARE(r.headings[0].id, QStringLiteral("a"));
    QCOMPARE(r.headings[1].id, QStringLiteral("a-1"));
    QCOMPARE(r.headings[2].id, QStringLiteral("a-2"));
  }

  // A real heading that happens to spell a generated suffix must not end up
  // sharing an id with it.
  void idsStayUniqueWhenAHeadingCollidesWithASuffix() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("# A\n\n# A\n\n# A-1\n\n# A 1\n\n#\n\n#\n"));
    QSet<QString> seen;
    for(const Heading &h : r.headings) {
      QVERIFY2(!h.id.isEmpty(), "every heading needs an id");
      QVERIFY2(!seen.contains(h.id), qPrintable(h.id));
      seen.insert(h.id);
    }
    QCOMPARE(seen.size(), r.headings.size());
  }

  void emptyHeadingStillGetsAnId() {
    const RenderResult r = renderMarkdown(QStringLiteral("#\n"));
    QCOMPARE(r.headings.size(), 1);
    QCOMPARE(r.headings[0].text, QString());
    QCOMPARE(r.headings[0].id, QStringLiteral("section"));
  }

  // The outline label is the heading as a reader sees it: markup gone,
  // entities turned back into the characters they stand for.
  void outlineTextIsPlainText_data() {
    QTest::addColumn<QString>("markdown");
    QTest::addColumn<QString>("text");

    QTest::newRow("inline markup")
        << "## **Bold** *em* `code` [link](http://example.com)"
        << "Bold em code link";
    QTest::newRow("ampersand") << "# Tom & Jerry" << "Tom & Jerry";
    QTest::newRow("angle brackets") << "# 5 < 6 > 4" << "5 < 6 > 4";
    QTest::newRow("quotes") << "# Say \"hi\" & 'bye'" << "Say \"hi\" & 'bye'";
    QTest::newRow("entity in source") << "# AT&amp;T" << "AT&T";
    QTest::newRow("tag inside code span") << "# Use `<div>` here"
                                          << "Use <div> here";
    QTest::newRow("literal entity inside code span") << "# Type `&amp;`"
                                                     << "Type &amp;";
    QTest::newRow("surrounding space") << "#    Padded    " << "Padded";
    QTest::newRow("strikethrough") << "# ~~old~~ new" << "old new";
  }

  void outlineTextIsPlainText() {
    QFETCH(QString, markdown);
    QFETCH(QString, text);
    const RenderResult r = renderMarkdown(markdown);
    QCOMPARE(r.headings.size(), 1);
    QCOMPARE(r.headings[0].text, text);
  }

  void headingsInsideContainersAreInTheOutline() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("> # Quoted\n\n- item\n\n  ## In a list\n"));
    QCOMPARE(r.headings.size(), 2);
    QCOMPARE(r.headings[0].text, QStringLiteral("Quoted"));
    QCOMPARE(r.headings[1].text, QStringLiteral("In a list"));
  }

  // Things that look like headings but are code must not reach the outline.
  void codeIsNeverMistakenForAHeading() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("```\n# not a heading\n<h1>nor this</h1>\n```\n\n"
                       "    # indented code\n\n"
                       "Inline `<h2>x</h2>` too.\n\n#NoSpaceIsNotAHeading\n"));
    QVERIFY2(r.headings.isEmpty(),
             qPrintable(r.headings.isEmpty() ? QString() : r.headings[0].text));
  }

  // --- Front matter ------------------------------------------------------

  void frontMatterValuesReadAsAReaderSeesThem_data() {
    QTest::addColumn<QString>("yaml");
    QTest::addColumn<QString>("key");
    QTest::addColumn<QString>("value");
    QTest::addColumn<bool>("raw");
    const auto row = [](const char *name, const char *yaml, const char *key,
                        const char *value, bool raw = false) {
      QTest::newRow(name) << QString::fromUtf8(yaml) << QString::fromUtf8(key)
                          << QString::fromUtf8(value) << raw;
    };
    row("plain", "title: Harbour Lights", "title", "Harbour Lights");
    row("colon in the value, quoted", "title: 'Lights: a guide'", "title",
        "Lights: a guide");
    row("url", "link: https://example.com/a#b", "link",
        "https://example.com/a#b");
    row("colon in the key", "og:title: Lights", "og:title", "Lights");
    row("spaces in the key", "date created: 2026", "date created", "2026");
    row("quoted key", "\"my key\": x", "my key", "x");
    row("no value", "subtitle:", "subtitle", "");
    row("comment", "draft: false  # for now", "draft", "false");
    row("double quotes", "t: \"a \\\"b\\\" # c\"", "t", "a \"b\" # c");
    row("single quotes", "t: 'it''s'  # yes", "t", "it's");
    row("inline list", "tags: [a, \"b, c\", 'd']", "tags", "a, b, c, d");
    row("inline list over lines", "tags: [\n  a,\n  b\n  ]", "tags", "a, b");
    row("empty inline list", "tags: []", "tags", "");
    row("list", "tags:\n  - a\n  - 'b'\n", "tags", "a, b");
    row("list at the margin", "tags:\n- a\n- b", "tags", "a, b");
    row("literal text", "d: |\n  one\n  two\n", "d", "one\ntwo");
    row("folded text", "d: >-\n  one\n  two\n", "d", "one two");
    row("labelled list", "tags: &t\n- a\n- b", "tags", "a, b");
    row("a tag", "n: !!str 12", "n", "12");
    // A tab where a space would do, as some editors put after the colon.
    row("a tab after the colon", "title:\tHello", "title", "Hello");
    row("tabs before items", "tags:\n  -\ta\n  -\tb", "tags", "a, b");
    // Values people write that YAML reads differently, kept an eye on: each
    // is what the parser makes of it, and a change here on a new rapidyaml
    // should be seen.
    row("a percent sign", "a: 100%", "a", "100%");
    row("a comma", "title: Hello, world", "title", "Hello, world");
    row("a bar", "a: x | y", "a", "x | y");
    row("an HTML entity is an anchor's name", "a: &copy; 2024", "a", "2024");
    row("a bang is a tag", "a: !important", "a", "");
    row("a hash starts a comment", "a: #tag", "a", "");
    row("keys that are numbers", "1: one", "1", "one");
    row("a key that is a tilde", "~: v", "~", "v");
    row("an empty key", "'': v", "", "v");
    row("Windows line ends in block text", "d: |\r\n  one\r\n  two\r", "d",
        "one\ntwo");
    // Not readable as YAML, and shown as written.
    row("a star", "a: *bold*", "", "a: *bold*", true);
    row("an at sign", "c: @handle", "", "c: @handle", true);
    row("brackets, then more", "a: [draft] title", "", "a: [draft] title",
        true);
    row("a Windows path in quotes", "q: \"C:\\Users\\x\"", "",
        "q: \"C:\\Users\\x\"", true);
    // What rapidyaml refuses through each of its three ways of saying so.
    row("an alias of nothing", "a: *nope", "", "a: *nope", true);
    row("an alias of itself", "a: &a [*a]", "", "a: &a [*a]", true);
    row("two anchors of one name", "a: &x 1\nb: &x 2\nc: *x", "",
        "a: &x 1\nb: &x 2\nc: *x", true);
    row("a merge of something that isn't an object", "a: &a 1\nb:\n  <<: *a",
        "", "a: &a 1\nb:\n  <<: *a", true);
    // What isn't YAML but is shaped like keys, by each of the shapes.
    row("an inline object closed at the margin", "x: {\n  a: 1\n}", "",
        "x: {\n  a: 1\n}", true);
    row("a list under a key, then a bad line", "tags:\n- a\ntitle: x: y", "",
        "tags:\n- a\ntitle: x: y", true);
    row("comments and empty lines in it", "# c\n\ntitle: x: y", "",
        "# c\n\ntitle: x: y", true);
    // Tagged as text, so it is the word and not "no value".
    row("null tagged as text", "n: !!str null", "n", "null");
    row("a tilde tagged as text", "n: !!str ~", "n", "~");
    row("null tagged as text in a list", "n: [!!str null, a, ~]", "n",
        "null, a");
    // YAML that doesn't read: the whole block, as written, with no key. These
    // read in the parser before rapidyaml, which was more lenient.
    row("a colon in a plain value", "title: Lights: a guide", "",
        "title: Lights: a guide", true);
    row("an inline list closed at the margin", "tags: [\n  a,\n  b\n]", "",
        "tags: [\n  a,\n  b\n]", true);
    row("unclosed quote", "x: \"abc", "", "x: \"abc", true);
  }
  void frontMatterValuesReadAsAReaderSeesThem() {
    QFETCH(QString, yaml);
    const RenderResult r = renderMarkdown(QStringLiteral("---\n") + yaml +
                                          QStringLiteral("\n---\n\n# Body\n"));
    QCOMPARE(r.properties.size(), 1);
    QTEST(r.properties[0].key, "key");
    QTEST(r.properties[0].value, "value");
    QTEST(r.properties[0].raw, "raw");
    // And none of it is left in the document or its outline.
    QCOMPARE(r.headings.size(), 1);
    QVERIFY2(r.html.trimmed().startsWith(QLatin1String("<h1")),
             qPrintable(r.html));
  }

  // Nested objects and lists of objects become trees. Written here as
  // key=value for a plain value, key{...} for an object, key[...] for a list
  // of items, an item with no key.
  void frontMatterReadsNestedDataAsATree_data() {
    QTest::addColumn<QString>("yaml");
    QTest::addColumn<QString>("tree");
    const auto row = [](const char *name, const char *yaml, const char *tree) {
      QTest::newRow(name) << QString::fromUtf8(yaml) << QString::fromUtf8(tree);
    };
    row("an object", "loc:\n    lat: 1\n    lon: 2", "loc{lat=1, lon=2}");
    // The example in #203.
    row("an object after plain values",
        "title: Data Types\nsidebar:\n  order: 3",
        "title=Data Types, sidebar{order=3}");
    row("objects in objects",
        "a:\n  b:\n    c: 1\n  d: [x, y]\n  e: |\n    one\n    two",
        "a{b{c=1}, d=x, y, e=one\ntwo}");
    row("a list of objects", "by:\n  - name: A\n    url: u\n  - name: B",
        "by[{name=A, url=u}, {name=B}]");
    row("a list of objects at the margin", "by:\n- name: A\n- name: B",
        "by[{name=A}, {name=B}]");
    row("plain items among objects", "x:\n  - one\n  - k: v", "x[=one, {k=v}]");
    row("an object in a list item", "x:\n  - a:\n      b: 1", "x[{a{b=1}}]");
    row("an inline object", "x: {a: 1, 'b': \"c, d\"}", "x{a=1, b=c, d}");
    row("an empty inline object", "x: {}", "x=");
    // A list of plain values is one line, joined by commas, wherever it is.
    row("a list in an inline list", "x: [a, [b, c]]", "x[=a, =b, c]");
    row("an inline object in one", "x: {a: {b: 1}}", "x{a{b=1}}");
    row("a list in a list", "x:\n  - - a\n  - b: 1", "x[=a, {b=1}]");
    row("an alias", "a: &v one\nb: *v", "a=one, b=one");
    row("an alias of an object", "a: &o {k: v}\nb: *o", "a{k=v}, b{k=v}");
    // Merge keys and anchors.
    row("a merge", "base: &b {x: 1, y: 2}\nd:\n  <<: *b\n  z: 3",
        "base{x=1, y=2}, d{x=1, y=2, z=3}");
    row("a merge of two", "a: &a {x: 1}\nb: &b {y: 2}\nc:\n  <<: [*a, *b]",
        "a{x=1}, b{y=2}, c{x=1, y=2}");
    row("an anchor never used", "a: &unused {x: 1}", "a{x=1}");
    row("the same key twice", "a: 1\na: 2", "a=1, a=2");
    row("the whole block as an inline object", "{a: 1, b: [x, {c: 2}]}",
        "a=1, b[=x, {c=2}]");
    // Raised in review on #205: these lost text or made up a key.
    row("a # line in an item's text",
        "x:\n  - bio: |\n      # Heading\n      Keep me",
        "x[{bio=# Heading\nKeep me}]");
    row("a comment after a comma in an inline object",
        "x: {a: 1, # note, units: cm\n  b: 2}", "x{a=1, b=2}");
  }

  void frontMatterReadsNestedDataAsATree() {
    QFETCH(QString, yaml);
    QFETCH(QString, tree);
    const std::function<QString(const QList<mdv::Property> &)> show =
        [&show](const QList<mdv::Property> &properties) {
          QStringList out;
          for(const mdv::Property &p : properties) {
            if(p.raw) out << p.key + QStringLiteral("(raw)");
            else if(p.list) out << p.key + u'[' + show(p.children) + u']';
            else if(!p.children.isEmpty())
              out << p.key + u'{' + show(p.children) + u'}';
            else out << p.key + u'=' + p.value;
          }
          return out.join(QStringLiteral(", "));
        };
    const mdv::FrontMatter fm = mdv::parseFrontMatter(
        QStringLiteral("---\n") + yaml + QStringLiteral("\n---\n# Body\n"));
    QVERIFY(fm.bodyStart > 0);
    QString shown = show(fm.properties);
    // An item has no key, which the list shows as a bare "=" or "{".
    QCOMPARE(shown, tree);
  }

  // Nesting far deeper than any tree shown, as brackets on one line or as
  // indented keys, must neither close mdv nor take long: it is shown as
  // written. Raised in review on #205.
  void frontMatterNestedTooDeepIsShownAsWritten_data() {
    QTest::addColumn<QString>("yaml");
    const int deep = 200000;
    QTest::newRow("inline lists")
        << QStringLiteral("x: ") + QString(deep, u'[') + QString(deep, u']');
    QTest::newRow("inline objects")
        << QStringLiteral("x: ") + QStringLiteral("{a: ").repeated(deep) +
               QStringLiteral("1") + QString(deep, u'}');
    QTest::newRow("inline lists, never closed")
        << QStringLiteral("x: ") + QString(deep, u'[');
    QString keys;
    for(int i = 0; i < 2000; ++i)
      keys += QString(i, u' ') + QStringLiteral("k:\n");
    keys += QString(2000, u' ') + QStringLiteral("k: 1");
    QTest::newRow("indented keys") << keys;
    QString items = QStringLiteral("x:\n");
    for(int i = 1; i <= 2000; ++i)
      items += QString(i, u' ') + QStringLiteral("-\n");
    items += QString(2001, u' ') + QStringLiteral("- 1");
    QTest::newRow("indented lists") << items;

    // Aliases, each nested and naming the one before: no line is deep, and
    // the depth is only there once they stand for what they name. 400 of
    // them overran a small stack in resolve(), with the depth check passed.
    const auto chain = [](int links, int deep) {
      QString yaml = QStringLiteral("a0: &a0 ") + QString(deep, u'[') +
                     QStringLiteral("x") + QString(deep, u']');
      for(int i = 1; i <= links; ++i)
        yaml += QStringLiteral("\na%1: &a%1 ").arg(i) + QString(deep, u'[') +
                QStringLiteral("*a%1").arg(i - 1) + QString(deep, u']');
      return yaml;
    };
    QTest::newRow("aliases of aliases, each nested") << chain(400, 60);
    QTest::newRow("a few aliases, together too deep") << chain(3, 40);
    QTest::newRow("two aliases, together just too deep") << chain(1, 33);
    // Aliases of aliases, nine of each: a few lines that ask for millions of
    // values.
    QString laughs = QStringLiteral("a0: &a0 [x, x, x, x, x, x, x, x, x]");
    for(int i = 1; i <= 8; ++i) {
      QStringList nine;
      for(int j = 0; j < 9; ++j) nine << QStringLiteral("*a%1").arg(i - 1);
      laughs += QStringLiteral("\na%1: &a%1 [%2]").arg(i).arg(nine.join(u','));
    }
    QTest::newRow("aliases that multiply") << laughs;
    // One large branch, named many times.
    QString large = QStringLiteral("big: &big\n");
    for(int i = 0; i < 5000; ++i) large += QStringLiteral("  k%1: v\n").arg(i);
    for(int i = 0; i < 30; ++i) large += QStringLiteral("c%1: *big\n").arg(i);
    QTest::newRow("a large branch named many times") << large.trimmed();
    // One long value, named many times: few values, and each a copy of the
    // text. A megabyte and 50,000 aliases would be 100 GB of it.
    QString longText = QStringLiteral("big: &big ") + QString(1 << 20, u'x');
    for(int i = 0; i < 50000; ++i)
      longText += QStringLiteral("\nc%1: *big").arg(i);
    QTest::newRow("a long value named many times") << longText;
    // The same through a list, and through an alias of an alias.
    QString longInList = QStringLiteral("big: &big ") + QString(1 << 20, u'x') +
                         QStringLiteral("\nall: &all [");
    for(int i = 0; i < 20; ++i) longInList += QStringLiteral("*big, ");
    longInList += QStringLiteral("*big]\nmore: [*all, *all, *all]");
    QTest::newRow("a long value under aliases of aliases") << longInList;
  }
  void frontMatterNestedTooDeepIsShownAsWritten() {
    QFETCH(QString, yaml);
    const mdv::FrontMatter fm = mdv::parseFrontMatter(
        QStringLiteral("---\n") + yaml + QStringLiteral("\n---\n# Body\n"));
    QVERIFY(fm.bodyStart > 0);
    QCOMPARE(fm.properties.size(), 1);
    QVERIFY(fm.properties[0].raw);
    QVERIFY(fm.properties[0].key.isEmpty());
    QCOMPARE(fm.properties[0].value, yaml);
  }

  // Past what is read at all, but nowhere near enough to run out of stack:
  // the limit is a depth, not a crash avoided by luck.
  void frontMatterJustTooDeepIsShownAsWritten() {
    const QString yaml = QStringLiteral("x: ") + QString(80, u'[') +
                         QStringLiteral("a") + QString(80, u']');
    const mdv::FrontMatter fm = mdv::parseFrontMatter(
        QStringLiteral("---\n") + yaml + QStringLiteral("\n---\n# Body\n"));
    QCOMPARE(fm.properties.size(), 1);
    QVERIFY(fm.properties[0].raw);
    QCOMPARE(fm.properties[0].value, yaml);
  }

  // Between the depth the tree shows and the depth that is read: the top of
  // it is a tree, and the branch below is shown as written.
  void frontMatterDeeperThanTheTreeShowsItsLowerPartAsWritten() {
    const mdv::FrontMatter fm = mdv::parseFrontMatter(
        QStringLiteral("---\ntitle: T\nx: ") +
        QStringLiteral("{a: ").repeated(30) + QStringLiteral("1") +
        QString(30, u'}') + QStringLiteral("\n---\n# Body\n"));
    QCOMPARE(fm.properties.size(), 2);
    QCOMPARE(fm.properties[0].value, QStringLiteral("T"));
    const mdv::Property *p = &fm.properties[1];
    int levels = 0;
    while(!p->children.isEmpty()) {
      p = p->children.data();
      ++levels;
    }
    QVERIFY(levels > 0);
    QVERIFY(p->raw);
    QVERIFY2(p->value.contains(QLatin1String("a:")), qPrintable(p->value));
  }

  // Where the limits are, to the level: what is read whole, what has its
  // lower part as written, and what is all as written.
  void frontMatterDepthLimitsAreWhereTheyAreMeantToBe_data() {
    QTest::addColumn<bool>("onOneLine");
    QTest::addColumn<int>("levels");
    QTest::addColumn<QString>("reads");  // "tree", "part" or "written"
    const auto at = std::to_array<std::pair<int, const char *>>(
        {{16, "tree"}, {17, "part"}, {63, "part"}, {64, "written"}});
    for(const auto &[levels, reads] : at) {
      QTest::addRow("on one line, %d deep", levels)
          << true << levels << QString::fromLatin1(reads);
      QTest::addRow("indented, %d deep", levels)
          << false << levels << QString::fromLatin1(reads);
    }
  }
  void frontMatterDepthLimitsAreWhereTheyAreMeantToBe() {
    QFETCH(bool, onOneLine);
    QFETCH(int, levels);
    QFETCH(QString, reads);
    QString yaml = QStringLiteral("x: ");
    if(onOneLine) {
      yaml += QStringLiteral("{a: ").repeated(levels) + QStringLiteral("1") +
              QString(levels, u'}');
    } else {
      for(int i = 1; i <= levels; ++i)
        yaml += u'\n' + QString(i, u' ') + QStringLiteral("a:");
      yaml += QStringLiteral(" 1");
    }
    const mdv::FrontMatter fm = mdv::parseFrontMatter(
        QStringLiteral("---\n") + yaml + QStringLiteral("\n---\n# Body\n"));
    QCOMPARE(fm.properties.size(), 1);
    const mdv::Property *p = fm.properties.data();
    const bool written = p->raw && p->key.isEmpty();
    int shown = 0;
    while(!p->children.isEmpty()) {
      p = p->children.data();
      ++shown;
    }
    QString got = QStringLiteral("tree");
    if(written) got = QStringLiteral("written");
    else if(p->raw) got = QStringLiteral("part");
    QVERIFY2(
        got == reads,
        qPrintable(
            QStringLiteral("%1, with %2 levels shown").arg(got).arg(shown)));
    // The part as written is the YAML of the branch, all of it: from its own
    // key, so that is there once more, down to the last.
    if(got == QLatin1String("part"))
      QCOMPARE(p->value.count(QLatin1String("a:")), levels - shown + 1);
  }

  // Aliases that stay within the limits are still read.
  void frontMatterWithManyAliasesWithinTheLimitsStillReads() {
    QString yaml = QStringLiteral("base: &base {x: 1, y: [a, {z: 2}]}\n");
    for(int i = 0; i < 300; ++i) yaml += QStringLiteral("c%1: *base\n").arg(i);
    const mdv::FrontMatter fm = mdv::parseFrontMatter(
        QStringLiteral("---\n") + yaml + QStringLiteral("---\n# Body\n"));
    QCOMPARE(fm.properties.size(), 301);
    QVERIFY(!fm.properties[300].raw);
    QCOMPARE(fm.properties[300].children.size(), 2);
    QCOMPARE(fm.properties[300].children[0].value, QStringLiteral("1"));
  }

  // A long key can be named as well, and is counted the same. Its first line
  // isn't shaped like a key, so the block isn't taken for front matter; what
  // matters is that it isn't read into twenty copies of the key.
  void frontMatterWithALongKeyNamedManyTimesIsNotRead() {
    QString yaml =
        QStringLiteral("&k ") + QString(1 << 20, u'k') + QStringLiteral(": 1");
    for(int i = 0; i < 20; ++i)
      yaml += QStringLiteral("\nc%1: {*k : 1}").arg(i);
    const mdv::FrontMatter fm = mdv::parseFrontMatter(
        QStringLiteral("---\n") + yaml + QStringLiteral("\n---\n# Body\n"));
    QCOMPARE(fm.bodyStart, 0);
    QVERIFY(fm.properties.isEmpty());
    // Named twice, it is within the limit and read.
    const mdv::FrontMatter few = mdv::parseFrontMatter(
        QStringLiteral("---\n&k ") + QString(1 << 20, u'k') +
        QStringLiteral(": 1\na: {*k : 1}\nb: {*k : 2}\n---\n# Body\n"));
    QCOMPARE(few.properties.size(), 3);
    QCOMPARE(few.properties[2].children.size(), 1);
    QCOMPARE(few.properties[2].children[0].key.size(), 1 << 20);
  }

  // A long value named a few times is still read: it is the total that counts.
  void frontMatterWithALongValueNamedAFewTimesStillReads() {
    const mdv::FrontMatter fm = mdv::parseFrontMatter(
        QStringLiteral("---\nbig: &big ") + QString(1 << 20, u'x') +
        QStringLiteral("\na: *big\nb: *big\n---\n# Body\n"));
    QCOMPARE(fm.properties.size(), 3);
    QCOMPARE(fm.properties[2].value.size(), 1 << 20);
  }

  // Thousands of plain keys are only a long list.
  void frontMatterWithThousandsOfKeysStillReads() {
    QString yaml;
    for(int i = 0; i < 20000; ++i) yaml += QStringLiteral("k%1: v\n").arg(i);
    const mdv::FrontMatter fm = mdv::parseFrontMatter(
        QStringLiteral("---\n") + yaml + QStringLiteral("---\n# Body\n"));
    QCOMPARE(fm.properties.size(), 20000);
  }

  // Text that isn't valid UTF-8, or has a NUL in it, is still read.
  void frontMatterWithBytesThatAreNotTextStillReads() {
    const RenderResult bad = renderMarkdown(QString::fromUtf8(
        QByteArray("---\ntitle: caf\xE9 here\n---\n# Body\n")));
    QCOMPARE(bad.properties.size(), 1);
    QVERIFY(bad.properties[0].value.startsWith(QLatin1String("caf")));
    QVERIFY(bad.properties[0].value.endsWith(QLatin1String(" here")));
    const RenderResult nul =
        renderMarkdown(QStringLiteral("---\ntitle: a") + QChar(0) +
                       QStringLiteral("b\n---\n# Body\n"));
    QCOMPARE(nul.properties.size(), 1);
    QCOMPARE(nul.headings.size(), 1);
  }

  // Up to the depth the tree shows, nesting still reads.
  void frontMatterNestedAsDeepAsTheTreeGoesStillReads() {
    const mdv::FrontMatter fm = mdv::parseFrontMatter(
        QStringLiteral("---\nx: ") + QString(12, u'[') + QStringLiteral("a") +
        QString(12, u']') + QStringLiteral("\n---\n# Body\n"));
    QCOMPARE(fm.properties.size(), 1);
    QVERIFY(!fm.properties[0].raw);
    QCOMPARE(fm.properties[0].key, QStringLiteral("x"));
  }

  void frontMatterKeepsItsOrder() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("---\nb: 1\n# note\n\na:\n  - x\nc: 3\n...\ntext\n"));
    QCOMPARE(r.properties.size(), 3);
    QCOMPARE(r.properties[0].key, QStringLiteral("b"));
    QCOMPARE(r.properties[1].value, QStringLiteral("x"));
    QCOMPARE(r.properties[2].key, QStringLiteral("c"));
    QVERIFY(r.html.contains(QLatin1String("<p>text</p>")));
  }

  void windowsLineEndingsAndAByteOrderMarkAreFrontMatterToo() {
    const RenderResult r = renderMarkdown(
        QChar(0xFEFF) + QStringLiteral("---\r\na: 1\r\n---\r\ntext\r\n"));
    QCOMPARE(r.properties.size(), 1);
    QCOMPARE(r.properties[0].value, QStringLiteral("1"));
  }

  // A document that only looks a little like it must render untouched.
  void otherDocumentsAreNotMistakenForFrontMatter_data() {
    QTest::addColumn<QString>("markdown");
    QTest::newRow("empty") << QString();
    QTest::newRow("rule, then prose") << "---\n\nNote: hello\n\n---\n";
    QTest::newRow("prose between rules") << "---\njust some words\n---\n";
    QTest::newRow("a list between rules") << "---\n- a: 1\n---\n";
    QTest::newRow("a list after a sentence")
        << "---\nNote: hello\n- first point\n---\n";
    QTest::newRow("a stray bracket") << "---\na: 1\n]\n---\n";
    QTest::newRow("never closed") << "---\ntitle: x\n";
    QTest::newRow("nothing in it") << "---\n---\n";
    QTest::newRow("only a comment") << "---\n# Title\n---\n";
    QTest::newRow("not on the first line") << "\n---\na: 1\n---\n";
    QTest::newRow("a longer rule") << "----\na: 1\n----\n";
    QTest::newRow("prose after a key") << "---\na: 1\nwords\n---\n";
    // A line of an inline object at the margin isn't YAML, comment or not
    // (rapidyaml's author on its issue 739; some parsers let it pass), and a
    // line that starts with a comma isn't shaped like a key.
    QTest::newRow("an inline object's comma at the margin")
        << "---\nx: {a: 1\n, b: 2}\n---\n";
    QTest::newRow("the same after a comment")
        << "---\nx: {a: 1 # note, units: cm\n, b: 2}\n---\n";
    // YAML that reads, but not as keys at the top.
    QTest::newRow("a list at the top") << "---\n[a, b]\n---\n";
    QTest::newRow("a key that is a list") << "---\n[k]: 1\n---\n";
    QTest::newRow("a key written with ?") << "---\n? [a, b]\n: v\n---\n";
    QTest::newRow("an empty object") << "---\n{}\n---\n";
    QTest::newRow("TOML") << "---\ntitle = \"x\"\n---\n";
    // Lines YAML can't start a key with, and that don't read.
    QTest::newRow("a percent key") << "---\n%k: 1\n---\n";
    QTest::newRow("an at key") << "---\n@k: 1\n---\n";
    QTest::newRow("only indented lines") << "---\n  a: b: c\n---\n";
  }
  void otherDocumentsAreNotMistakenForFrontMatter() {
    QFETCH(QString, markdown);
    QVERIFY(renderMarkdown(markdown).properties.isEmpty());
    QCOMPARE(mdv::parseFrontMatter(markdown).bodyStart, 0);
  }

  // --- GitHub-flavored features the README promises ----------------------

  void gfmTableRenders() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("| a | b |\n|---|---|\n| 1 | 2 |\n"));
    QVERIFY(r.html.contains(QStringLiteral("<table>")));
    QVERIFY(r.html.contains(QStringLiteral("<th>a</th>")));
    QVERIFY(r.html.contains(QStringLiteral("<td>2</td>")));
  }

  void gfmStrikethroughRenders() {
    const RenderResult r = renderMarkdown(QStringLiteral("~~gone~~"));
    QVERIFY(r.html.contains(QStringLiteral("<s>gone</s>")));
  }

  // Raw <del> written in the document keeps its attributes when the tag is
  // renamed for Qt 6.10.
  void rawDelKeepsItsAttributes() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("a <del style=\"color: red\">old</del> b\n"));
    QVERIFY2(r.html.contains(QStringLiteral("<s style=\"color: red\">old</s>")),
             qPrintable(r.html));
  }

  void gfmTaskListRenders() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("- [x] done\n- [ ] todo\n"));
    // Qt's rich text has no <input>; a task item is a list item whose marker
    // is a checked or unchecked box instead of a bullet.
    QCOMPARE(countOf(r.html, QStringLiteral("<li class=\"checked\">")), 1);
    QCOMPARE(countOf(r.html, QStringLiteral("<li class=\"unchecked\">")), 1);
    QCOMPARE(countOf(r.html, QStringLiteral("<input")), 0);
    QVERIFY(r.html.contains(QStringLiteral("<li class=\"checked\">done")));
  }

  // An ordinary list item is left alone, including one that merely talks
  // about checkboxes.
  void plainListItemsAreNotTaskItems() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("- plain\n- has `[x]` in code\n- [x] real\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("<li>")), 2);
    QCOMPARE(countOf(r.html, QStringLiteral("<li class=\"checked\">")), 1);
    QCOMPARE(countOf(r.html, QStringLiteral("<li class=\"unchecked\">")), 0);
  }

  void gfmAutolinkRenders() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("see https://example.com/page now"));
    QVERIFY(r.html.contains(
        QStringLiteral("<a href=\"https://example.com/page\">")));
  }

  // --- Code blocks -----------------------------------------------------

  void fencedCodeIsWrappedInACodeblockTable() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("```js\nlet x = 1;\n```\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"codeblock\"")), 1);
    QVERIFY(
        r.html.contains(QStringLiteral("<pre><code class=\"language-js\">")));
    QVERIFY(r.html.contains(QStringLiteral("</code></pre></td></tr></table>")));
  }

  void unlabeledAndIndentedCodeAreWrappedToo() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("```\nplain\n```\n\npara\n\n    indented\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"codeblock\"")), 2);
  }

  void inlineCodeIsNotWrapped() {
    const RenderResult r = renderMarkdown(QStringLiteral("some `inline` code"));
    QVERIFY(!r.html.contains(QStringLiteral("codeblock")));
    QVERIFY(r.html.contains(QStringLiteral("<code>inline</code>")));
  }

  // md4c ends a block's content with a newline; left in, it would show as a
  // blank last line inside the block.
  void trailingNewlineOfABlockIsDropped() {
    const RenderResult plain =
        renderMarkdown(QStringLiteral("```\nlast\n```\n"));
    QVERIFY(plain.html.contains(QStringLiteral("last</code></pre>")));
    const RenderResult lang =
        renderMarkdown(QStringLiteral("```nosuchlanguage\nlast\n```\n"));
    QVERIFY(lang.html.contains(QStringLiteral("last</code></pre>")));
  }

  // ...but only that one: blank lines the author put at the end are content.
  void authoredBlankLinesAtTheEndAreKept() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("```\nlast\n\n\n```\n"));
    QVERIFY(r.html.contains(QStringLiteral("last\n\n</code></pre>")));
  }

  void languageIsTheFirstWordOfTheInfoString() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("```python title=\"x.py\" {1,3}\nx = 1\n```\n"));
    QVERIFY2(r.html.contains(QStringLiteral("class=\"language-python\"")),
             qPrintable(r.html));
  }

  // Code must reach the page escaped exactly once, labeled or not, so that
  // `<`, `&` and quotes display as typed.
  void codeIsEscapedExactlyOnce_data() {
    QTest::addColumn<QString>("fence");
    QTest::newRow("no language") << "```";
    QTest::newRow("unknown language") << "```nosuchlanguage";
  }

  void codeIsEscapedExactlyOnce() {
    QFETCH(QString, fence);
    const RenderResult r = renderMarkdown(
        fence + QStringLiteral("\nif (a < b && c > d) s = \"&amp;\";\n```\n"));
    QVERIFY2(
        r.html.contains(QStringLiteral(
            "if (a &lt; b &amp;&amp; c &gt; d) s = &quot;&amp;amp;&quot;;")),
        qPrintable(r.html));
  }

  // An apostrophe in highlighted code comes out as an apostrophe, however
  // the parser chose to escape it on the way.
  void apostrophesInHighlightedCodeAreNotLeftEscaped() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("```sh\necho 'it works'\n```\n"));
    // What the reader sees: the HTML laid out the way the document view does
    // it, read back as text. The code has to be there, apostrophes and all —
    // not merely free of escape sequences, which an empty render also is.
    QTextDocument shown;
    shown.setHtml(r.html);
    QVERIFY2(shown.toPlainText().contains(QStringLiteral("echo 'it works'")),
             qPrintable(r.html));
    QVERIFY2(!r.html.contains(QStringLiteral("&amp;#")), qPrintable(r.html));
  }

  // Tabs are content: a Makefile recipe pasted with spaces doesn't run.
  void tabsInCodeArePreserved() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("```\nall:\n\techo hi\n\t\tdeeper\na\tb\n```\n"));
    QVERIFY(r.html.contains(QStringLiteral("a\tb")));  // mid-line tabs survive
    QVERIFY2(r.html.contains(QStringLiteral("\techo hi")), qPrintable(r.html));
    QVERIFY2(r.html.contains(QStringLiteral("\t\tdeeper")), qPrintable(r.html));
  }

  // The same holds wherever the block sits: the tabs that are part of the
  // code survive, the indentation that only places the block does not.
  void tabsSurviveInNestedAndIndentedCode() {
    const RenderResult inList = renderMarkdown(
        QStringLiteral("- item\n\n  ```make\n  all:\n  \techo hi\n  ```\n"));
    QVERIFY2(inList.html.contains(QStringLiteral("all:\n\techo hi")),
             qPrintable(inList.html));
    const RenderResult inQuote = renderMarkdown(
        QStringLiteral("> ```make\n> all:\n> \techo hi\n> ```\n"));
    QVERIFY2(inQuote.html.contains(QStringLiteral("all:\n\techo hi")),
             qPrintable(inQuote.html));
    const RenderResult indented =
        renderMarkdown(QStringLiteral("para\n\n\tall:\n\t\techo hi\n"));
    QVERIFY2(indented.html.contains(QStringLiteral("all:\n\techo hi")),
             qPrintable(indented.html));
  }

  // --- Blockquotes -----------------------------------------------------
  //
  // A quote becomes a single-cell table and its <blockquote> tags are dropped:
  // the element would only add an empty line of its own inside the cell.

  void blockquoteBecomesOneTable() {
    const RenderResult r = renderMarkdown(QStringLiteral("> quoted\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"blockquote\"")), 1);
    QCOMPARE(countOf(r.html, QStringLiteral("blockquote>")), 0);
    const qsizetype open =
        r.html.indexOf(QStringLiteral("<tr><td class=\"quote\">"));
    const qsizetype text = r.html.indexOf(QStringLiteral("quoted"));
    const qsizetype end = r.html.indexOf(QStringLiteral("</td></tr></table>"));
    QVERIFY(open >= 0 && open < text && text < end);
  }

  // Each level has a table of its own, so each draws its own bar; the inner
  // ones are marked nested.
  void nestedBlockquotesEachGetATable() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("> outer\n> > inner\n> > > deep\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("blockquote>")), 0);
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"blockquote\"")), 1);
    QCOMPARE(
        countOf(r.html, QStringLiteral("<table class=\"blockquote nested\"")),
        2);
    QCOMPARE(countOf(r.html, QStringLiteral("</td></tr></table>")), 3);
    // Each level sits inside the one around it.
    const qsizetype outer = r.html.indexOf(QStringLiteral("outer"));
    const qsizetype inner = r.html.indexOf(QStringLiteral("inner"));
    const qsizetype deep = r.html.indexOf(QStringLiteral("deep"));
    const qsizetype second =
        r.html.indexOf(QStringLiteral("<table class=\"blockquote nested\""));
    const qsizetype third = r.html.indexOf(
        QStringLiteral("<table class=\"blockquote nested\""), second + 1);
    QVERIFY(outer < second && second < inner && inner < third && third < deep);
  }

  // Text after an inner quote ends is back in the outer quote: after the inner
  // table closes, before the outer one does.
  void outerQuoteResumesAfterANestedOne() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("> outer\n>\n> > inner\n>\n> back out\n"));
    const qsizetype inner = r.html.indexOf(QStringLiteral("inner"));
    const qsizetype innerEnd =
        r.html.indexOf(QStringLiteral("</td></tr></table>"));
    const qsizetype back = r.html.indexOf(QStringLiteral("back out"));
    const qsizetype outerEnd =
        r.html.lastIndexOf(QStringLiteral("</td></tr></table>"));
    QVERIFY(inner < innerEnd && innerEnd < back && back < outerEnd);
    QCOMPARE(
        countOf(r.html, QStringLiteral("<table class=\"blockquote nested\"")),
        1);
  }

  void separateBlockquotesEachGetATable() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("> one\n\npara\n\n> two\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"blockquote\"")), 2);
    // The prose between them stays between them.
    const qsizetype first = r.html.indexOf(QStringLiteral("one"));
    const qsizetype para = r.html.indexOf(QStringLiteral("para"));
    const qsizetype second = r.html.indexOf(QStringLiteral("two"));
    QVERIFY(first < para && para < second);
    const qsizetype closeFirst = r.html.indexOf(QStringLiteral("</table>"));
    QVERIFY(closeFirst < para);
  }

  void codeInsideABlockquoteKeepsBothTables() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("> text\n>\n> ```js\n> let x;\n> ```\n"));
    const qsizetype quote =
        r.html.indexOf(QStringLiteral("<table class=\"blockquote\""));
    const qsizetype code =
        r.html.indexOf(QStringLiteral("<table class=\"codeblock\""));
    const qsizetype quoteEnd =
        r.html.lastIndexOf(QStringLiteral("</td></tr></table>"));
    QVERIFY(quote >= 0 && code > quote && quoteEnd > code);
  }

  void codeInsideANestedBlockquoteKeepsEveryTable() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("> outer\n>\n> > ```js\n> > let x;\n> > ```\n"));
    const qsizetype outer =
        r.html.indexOf(QStringLiteral("<table class=\"blockquote\""));
    const qsizetype inner =
        r.html.indexOf(QStringLiteral("<table class=\"blockquote nested\""));
    const qsizetype code =
        r.html.indexOf(QStringLiteral("<table class=\"codeblock\""));
    QVERIFY(outer >= 0 && inner > outer && code > inner);
    QCOMPARE(countOf(r.html, QStringLiteral("blockquote>")), 0);
  }

  // A quote in a list item is still a top-level table (nothing marks it
  // nested), and one inside it is nested.
  void quotesInsideAListItem() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("- item\n\n  > quoted\n  > > deeper\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"blockquote\"")), 1);
    QCOMPARE(
        countOf(r.html, QStringLiteral("<table class=\"blockquote nested\"")),
        1);
    QVERIFY(r.html.indexOf(QStringLiteral("<li>")) <
            r.html.indexOf(QStringLiteral("<table class=\"blockquote\"")));
  }

  // --- Admonitions (GitHub alerts) ---------------------------------------
  //
  // md4c reads "> [!NOTE]" and makes a div; it becomes a quote's table,
  // marked callout and with its kind, and a title in place of the marker.

  void alertsBecomeCallouts_data() {
    QTest::addColumn<QString>("marker");
    QTest::addColumn<QString>("kind");
    QTest::addColumn<QString>("title");
    QTest::newRow("note") << "[!NOTE]" << "note" << "Note";
    QTest::newRow("tip") << "[!TIP]" << "tip" << "Tip";
    QTest::newRow("important") << "[!IMPORTANT]" << "important"
                               << "Important";
    QTest::newRow("warning") << "[!WARNING]" << "warning" << "Warning";
    QTest::newRow("caution") << "[!CAUTION]" << "caution" << "Caution";
    QTest::newRow("any case") << "[!Note]" << "note" << "Note";
    QTest::newRow("mixed case") << "[!wArNiNg]" << "warning" << "Warning";
    // Spaces after the marker, two of which would be a hard break.
    QTest::newRow("spaces after it") << "[!NOTE]   " << "note" << "Note";
    QTest::newRow("a tab after it") << "[!IMPORTANT]\t" << "important"
                                    << "Important";
    QTest::newRow("spaces before it") << "   [!NOTE]" << "note" << "Note";
  }

  void alertsBecomeCallouts() {
    QFETCH(QString, marker);
    QFETCH(QString, kind);
    QFETCH(QString, title);
    const RenderResult r =
        renderMarkdown(QStringLiteral("> ") + marker +
                       QStringLiteral("\n> Mind the gap.\n\nafter\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"blockquote "
                                            "callout %1\"")
                                 .arg(kind)),
             1);
    // The cell and the title carry the kind too: the stylesheet names them.
    QCOMPARE(
        countOf(r.html, QStringLiteral("<td class=\"quote %1\">").arg(kind)),
        1);
    QCOMPARE(
        countOf(r.html,
                QStringLiteral("<p class=\"callout-title %1\">").arg(kind)),
        1);
    QVERIFY(!r.html.contains(QLatin1String("[!")));
    QVERIFY(!r.html.contains(QLatin1String("admonition")));
    // Its own icon, in the icon font, before the title.
    if(const QString family = Codicon::family(); !family.isEmpty()) {
      const QHash<QString, char16_t> icons = {{"note", 0xEA74},
                                              {"tip", 0xEA61},
                                              {"important", 0xEB42},
                                              {"warning", 0xEA6C},
                                              {"caution", 0xEBA5}};
      QVERIFY2(r.html.contains(
                   QStringLiteral("<span style=\"font-family:'%1'\">%2</span>")
                       .arg(family, QChar(icons.value(kind)))),
               qPrintable(r.html));
    }
    // The title, then the text, inside the table; what follows is outside.
    const qsizetype head = r.html.indexOf(QStringLiteral("callout-title"));
    const qsizetype named = r.html.indexOf(title + QStringLiteral("</p>"));
    const qsizetype text = r.html.indexOf(QStringLiteral("Mind the gap."));
    const qsizetype end = r.html.indexOf(QStringLiteral("</td></tr></table>"));
    const qsizetype after = r.html.indexOf(QStringLiteral("after"));
    QVERIFY(head >= 0 && head < named && named < text && text < end &&
            end < after);
  }

  // As on GitHub, anything but a known marker alone on the first line is a
  // plain quote, its text untouched.
  void otherMarkersStayPlainQuotes_data() {
    QTest::addColumn<QString>("markdown");
    QTest::addColumn<QString>("kept");
    QTest::newRow("unknown") << "> [!FOO]\n> x\n" << "[!FOO]";
    QTest::newRow("text after it") << "> [!NOTE] x\n" << "[!NOTE] x";
    QTest::newRow("not the first line") << "> x\n> [!NOTE]\n" << "[!NOTE]";
    QTest::newRow("a space inside, before") << "> [! NOTE]\n> x\n"
                                            << "[! NOTE]";
    QTest::newRow("a space inside, after") << "> [!NOTE ]\n> x\n"
                                           << "[!NOTE ]";
    QTest::newRow("a backslash after it") << "> [!NOTE]\\\n> x\n"
                                          << "[!NOTE]";
    QTest::newRow("in bold") << "> **[!NOTE]**\n> x\n" << "[!NOTE]";
    QTest::newRow("escaped") << "> \\[!NOTE]\n> x\n" << "[!NOTE]";
    QTest::newRow("in the second paragraph") << "> first\n>\n> [!NOTE]\n> x\n"
                                             << "[!NOTE]";
    QTest::newRow("in a list item in the quote") << "> - [!NOTE]\n>   x\n"
                                                 << "[!NOTE]";
  }

  void otherMarkersStayPlainQuotes() {
    QFETCH(QString, markdown);
    QFETCH(QString, kept);
    const RenderResult r = renderMarkdown(markdown);
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"blockquote\"")), 1);
    QVERIFY(!r.html.contains(QLatin1String("callout")));
    QVERIFY(r.html.contains(kept));
  }

  // How the marker line can be written and still be one. Each is a note with
  // "text" in it, and "after" outside.
  void anAlertIsReadHoweverItsLinesAreWritten_data() {
    QTest::addColumn<QString>("markdown");
    QTest::newRow("no space after >") << ">[!NOTE]\n>text\n\nafter\n";
    QTest::newRow("a tab after >") << ">\t[!NOTE]\n> text\n\nafter\n";
    QTest::newRow("the quote indented") << "   > [!NOTE]\n   > text\n\nafter\n";
    QTest::newRow("an empty line after the marker")
        << "> [!NOTE]\n>\n> text\n\nafter\n";
    QTest::newRow("Windows line ends")
        << "> [!NOTE]\r\n> text\r\n\r\nafter\r\n";
    QTest::newRow("a link reference of the same name")
        << "[!NOTE]: http://example.com\n\n> [!NOTE]\n> text\n\nafter\n";
    QTest::newRow("in a list item")
        << "- item\n\n  > [!NOTE]\n  > text\n\nafter\n";
    QTest::newRow("as a list item") << "- > [!NOTE]\n  > text\n\nafter\n";
    QTest::newRow("after another callout")
        << "> [!TIP]\n> first\n\n> [!NOTE]\n> text\n\nafter\n";
    QTest::newRow("after a quote") << "> first\n\n> [!NOTE]\n> text\n\nafter\n";
  }
  void anAlertIsReadHoweverItsLinesAreWritten() {
    QFETCH(QString, markdown);
    const QString html = renderMarkdown(markdown).html;
    const QString open =
        QStringLiteral("<table class=\"blockquote callout note\"");
    QCOMPARE(countOf(html, open), 1);
    QVERIFY2(!html.contains(QLatin1String(" nested\"")), qPrintable(html));
    QVERIFY2(!html.contains(QLatin1String("[!NOTE]</")) &&
                 !html.contains(QLatin1String("<p>[!NOTE]")),
             qPrintable(html));
    const qsizetype at = html.indexOf(open);
    const qsizetype text = html.indexOf(QStringLiteral("text"), at);
    const qsizetype end =
        html.indexOf(QStringLiteral("</td></tr></table>"), at);
    const qsizetype after = html.indexOf(QStringLiteral("after"));
    QVERIFY2(at >= 0 && at < text && text < end && end < after,
             qPrintable(html));
  }

  // A callout with nothing in it is its title alone, and closed. A line with
  // no ">" after the marker isn't carried into it, as it would be into a
  // quote: md4c ends the alert at its marker.
  void anEmptyCalloutIsItsTitle() {
    for(const char *markdown :
        {"> [!NOTE]\n", "> [!NOTE]\n\nafter\n", "> [!NOTE]\nafter\n"}) {
      const QString html = renderMarkdown(QLatin1String(markdown)).html;
      QCOMPARE(countOf(html, QStringLiteral("callout-title note")), 1);
      QCOMPARE(countOf(html, QStringLiteral("</td></tr></table>")), 1);
      const qsizetype after = html.indexOf(QStringLiteral("after"));
      QVERIFY2(after < 0 ||
                   after > html.indexOf(QStringLiteral("</td></tr></table>")),
               markdown);
    }
  }

  // A second marker in the same quote is text: one quote is one callout.
  void aSecondMarkerInTheSameQuoteIsText() {
    const QString html =
        renderMarkdown(QStringLiteral("> [!NOTE]\n> a\n> [!TIP]\n> b\n")).html;
    QCOMPARE(countOf(html, QStringLiteral("<table class=\"blockquote")), 1);
    QCOMPARE(countOf(html, QStringLiteral("callout note")), 1);
    QVERIFY(html.contains(QLatin1String("[!TIP]")));
  }

  // Everything a quote can hold, in a callout: all of it inside the one
  // table, a heading in it in the outline, and the title not.
  void aCalloutHoldsWhatAQuoteCan() {
    const RenderResult r = renderMarkdown(QStringLiteral(
        "# Note\n\n> [!NOTE]\n> - a\n> - [x] done\n>\n> ```cpp\n> int x;\n"
        "> ```\n>\n> | a | b |\n> |---|---|\n> | 1 | 2 |\n>\n> ## Head\n>\n"
        "> ![alt](i.png)\n>\n> ```html\n> </div><div><blockquote>\n> ```\n>\n"
        "> tail\n\nafter\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"blockquote")), 1);
    const qsizetype end =
        r.html.lastIndexOf(QStringLiteral("</td></tr></table>"));
    for(const char *part :
        {"<li class=\"checked\">", "<table class=\"codeblock\"", "<th>",
         "<h2 id=\"head\">", "<img ", "tail"}) {
      const qsizetype at = r.html.indexOf(QLatin1String(part));
      QVERIFY2(at >= 0 && at < end, part);
    }
    QVERIFY(end < r.html.indexOf(QStringLiteral("after")));
    QCOMPARE(r.headings.size(), 2);  // "Note" the heading, and "Head"
    QCOMPARE(r.headings[1].text, QStringLiteral("Head"));
  }

  // Callouts and quotes inside each other, and back out again.
  void calloutsAndQuotesNestAndComeBackOut() {
    const QString html =
        renderMarkdown(QStringLiteral("> [!WARNING]\n> outer\n>\n> > plain\n>\n"
                                      "> > [!NOTE]\n> > inner\n>\n> back\n\n"
                                      "> > [!TIP]\n> > deep\n\n> last\n"))
            .html;
    const QStringList opened = {
        QStringLiteral("<table class=\"blockquote callout warning\""),
        QStringLiteral("<table class=\"blockquote nested\""),
        QStringLiteral("<table class=\"blockquote callout note nested\""),
        QStringLiteral("<table class=\"blockquote\""),
        QStringLiteral("<table class=\"blockquote callout tip nested\""),
        QStringLiteral("<table class=\"blockquote\"")};
    qsizetype from = 0;
    for(const QString &tag : opened) {
      from = html.indexOf(tag, from);
      QVERIFY2(from >= 0, qPrintable(tag + u'\n' + html));
      ++from;
    }
    QCOMPARE(countOf(html, QStringLiteral("<table class=\"blockquote")), 6);
    QCOMPARE(countOf(html, QStringLiteral("</td></tr></table>")), 6);
    // "back" is in the warning, after the note inside it has closed.
    const qsizetype back = html.indexOf(QStringLiteral("back"));
    QCOMPARE(countOf(html.left(back), QStringLiteral("</td></tr></table>")), 2);
  }

  // One in a quote is nested, like any quote in a quote.
  void aCalloutInAQuoteIsNested() {
    const RenderResult r =
        renderMarkdown(QStringLiteral("> outer\n>\n> > [!TIP]\n> > inner\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"blockquote\"")), 1);
    QCOMPARE(
        countOf(r.html, QStringLiteral("<table class=\"blockquote callout tip "
                                       "nested\"")),
        1);
    QCOMPARE(countOf(r.html, QStringLiteral("</td></tr></table>")), 2);
  }

  // A raw <div> around one keeps its own closing tag.
  void aDivAroundACalloutKeepsItsClosingTag() {
    const RenderResult r = renderMarkdown(QStringLiteral(
        "<div class=\"box\">\n\n> [!NOTE]\n> a\n\n</div>\n\nafter\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("<div class=\"box\">")), 1);
    QCOMPARE(countOf(r.html, QStringLiteral("</div>")), 1);
    QVERIFY(r.html.indexOf(QStringLiteral("</td></tr></table>")) <
            r.html.indexOf(QStringLiteral("</div>")));
    QVERIFY(r.html.indexOf(QStringLiteral("</div>")) <
            r.html.indexOf(QStringLiteral("after")));
  }

  // Only the quotes and alerts md4c made become tables. HTML written in the
  // document itself can neither open nor close one, whatever it holds and
  // wherever it is: closed or not, in a comment, in an attribute. Each row is
  // followed by a paragraph and a second quote; every quote must come out as
  // one whole table at the top level, with <inside> in the first and the
  // paragraph outside. Raised in review on #206 for a <div> in a comment; the
  // rest is what the same fault could have been.
  void theDocumentsOwnHtmlNeverOpensOrClosesAQuote_data() {
    QTest::addColumn<QString>("markdown");
    QTest::addColumn<int>("quotes");      // in the row itself
    QTest::addColumn<QString>("inside");  // text the first quote must hold
    const auto row = [](const char *name, const char *lead, int quotes = 1,
                        const char *inside = "") {
      QTest::newRow(name) << QString::fromUtf8(lead) << quotes
                          << QString::fromUtf8(inside);
    };
    // Comments.
    row("a div in a comment in a quote", "> before\n>\n> <!-- <div> -->");
    row("a closing div in a comment in a callout",
        "> [!NOTE]\n> before\n>\n> <!-- </div> -->\n>\n> tail", 1, "tail");
    row("a quote in a comment in a quote",
        "> before\n>\n> <!-- <blockquote> -->");
    row("a closing quote in a comment in a quote",
        "> before\n>\n> <!-- </blockquote> -->\n>\n> tail", 1, "tail");
    row("a comment over several lines",
        "<!--\n<div>\n<blockquote>\n-->\n\n> first");
    row("a comment in a paragraph", "text <!-- <div> --> more\n\n> first");
    row("a comment never closed, before the quotes", "> first\n\ntext <!-- x");
    // Attributes, scripts, styles, image text.
    row("a closing quote in an attribute",
        "> <span title=\"</blockquote>\">x</span> tail", 1, "tail");
    row("a div in an attribute",
        "> <span title='<div>'>x</span> <a href=\"#\" title=\"<div>\">y</a>");
    row("a quote in an image's text", "![<blockquote>](x.png)\n\n> first");
    row("a div in a script",
        "<script>\nvar s = \"<div><blockquote>\";\n</script>\n\n> first");
    row("a div in a style", "<style>\n/* <div> */\n</style>\n\n> first");
    // Divs left open, closed twice, or closed in another case.
    row("a div left open in a quote's text", "> a <div> b\n>\n> tail", 1,
        "tail");
    row("a div left open on its own line in a quote", "> <div>\n> x");
    row("a div that closes itself in a quote", "> x <div/> y");
    row("a div left open in a heading in a quote", "> # h <div>");
    row("a tag that only starts like div", "> a <div-x>b</div-x> c <divider>");
    row("a div left open before the quotes", "<div>\n\n> first");
    row("a closing div with nothing open", "</div>\n\n> first");
    row("a closing div on its own line with nothing open, in a quote",
        "> a\n>\n> </div>\n>\n> tail", 1, "tail");
    row("a stray closing div in a callout",
        "> [!NOTE]\n> a </div> b\n>\n> tail", 1, "tail");
    row("a stray closing div on its own line in a callout",
        "> [!NOTE]\n> a\n>\n> </div>\n>\n> tail", 1, "tail");
    row("a div opened in capitals and closed in small letters, in a callout",
        "> [!NOTE]\n> a <DIV>b</div> c\n>\n> tail", 1, "tail");
    row("a div around a callout",
        "<div class=\"box\">\n\n> [!TIP]\n> in\n\n</div>");
    row("a div with its content in a callout",
        "> [!NOTE]\n> <div align=\"center\">\n> hi\n> </div>\n>\n> tail", 1,
        "tail");
    row("a div in a quote around a callout",
        "> <div>\n>\n> > [!TIP]\n> > in\n>\n> </div>\n>\n> tail", 2, "tail");
    // Quotes written as HTML.
    row("a quote tag in a sentence", "Use the <blockquote> tag for quotes.", 0);
    row("a quote tag in a heading", "# The <blockquote> tag", 0);
    row("a quote written as HTML", "<blockquote>\n\nraw\n\n</blockquote>", 0);
    row("a quote written as HTML on one line",
        "<blockquote>raw <b>one</b></blockquote>", 0);
    row("a quote written as HTML in capitals",
        "<BLOCKQUOTE>\n\nshout\n\n</BLOCKQUOTE>", 0);
    row("a quote written as HTML and never closed", "<blockquote>\nunclosed",
        0);
    row("a closing quote tag with nothing open", "</blockquote>\n\n> first");
    row("a closing quote tag on its own line in a quote",
        "> a\n>\n> </blockquote>\n>\n> tail", 1, "tail");
    row("a quote with attributes inside a quote",
        "> <blockquote cite=\"x\">inner</blockquote>\n>\n> tail", 1, "tail");
    row("a quote written as HTML inside a callout",
        "> [!NOTE]\n> <blockquote>raw</blockquote>\n>\n> tail", 1, "tail");
    row("a quote written as HTML around a quote",
        "<blockquote cite=\"x\">\n\n> inner\n\n</blockquote>");
    // An alert's div written by hand is a div.
    row("an alert's div written as HTML",
        "<div class=\"admonition-note\"><p class=\"admonition-title\">note"
        "</p>hi</div>",
        0);
    row("an alert's div written as HTML in a quote",
        "> <div class=\"admonition-note\"><p class=\"admonition-title\">"
        "note</p>hi</div>\n>\n> tail",
        1, "tail");
    // The mark md4c's own tags carry, typed into the document.
    row("the mark itself before a closing tag",
        "> a \x01</blockquote> b \x01</div> c\n>\n> tail", 1, "tail");
    row("the mark itself before an opening tag",
        "\x01<blockquote>\n\n\x01<div class=\"admonition-note\">", 0);
  }
  void theDocumentsOwnHtmlNeverOpensOrClosesAQuote() {
    QFETCH(QString, markdown);
    QFETCH(int, quotes);
    QFETCH(QString, inside);
    const QString html =
        renderMarkdown(markdown +
                       QStringLiteral("\n\nafter\n\n> second\n\nend\n"))
            .html;
    const QString close = QStringLiteral("</td></tr></table>");
    QCOMPARE(countOf(html, QStringLiteral("<table class=\"blockquote")),
             quotes + 1);
    QCOMPARE(countOf(html, close), quotes + 1);
    // Only the callout in a quote, in the one row that has one, is nested.
    QCOMPARE(countOf(html, QStringLiteral(" nested\"")), quotes == 2 ? 1 : 0);
    QVERIFY2(!html.contains(QChar(1)), qPrintable(html));
    // The paragraph is outside every table, and the second quote is whole.
    const qsizetype after = html.indexOf(QStringLiteral("<p>after</p>"));
    const qsizetype second = html.indexOf(QStringLiteral("second"));
    const qsizetype secondOpen =
        html.lastIndexOf(QStringLiteral("<table class=\"blockquote\""), second);
    const qsizetype end = html.indexOf(QStringLiteral("<p>end</p>"));
    QVERIFY2(after >= 0 && after < secondOpen && secondOpen < second &&
                 second < html.lastIndexOf(close) &&
                 html.lastIndexOf(close) < end,
             qPrintable(html));
    QCOMPARE(
        countOf(html.left(after), QStringLiteral("<table class=\"blockquote")),
        quotes);
    QCOMPARE(countOf(html.left(after), close), quotes);
    if(!inside.isEmpty()) {
      // In the first quote: before the table that opened first is closed.
      const qsizetype at = html.indexOf(inside);
      QVERIFY2(at >= 0 && at < html.left(after).lastIndexOf(close),
               qPrintable(html));
    }
  }

  // A comment that is never closed runs to the end, as in a browser; the scan
  // must come back from it.
  void anUnclosedCommentDoesNotStallTheScan() {
    const QString html =
        renderMarkdown(QStringLiteral("> first\n\n<!-- <div>\n\n") +
                       QStringLiteral("<a title=\"x\n").repeated(20000))
            .html;
    QCOMPARE(countOf(html, QStringLiteral("<table class=\"blockquote\"")), 1);
    QCOMPARE(countOf(html, QStringLiteral("</td></tr></table>")), 1);
  }

  // --- True-up after #201 ----------------------------------------------
  //
  // #201 was written without a machine to run on; these go through what its
  // own tests left out. Each row is how many quotes are at the top level and
  // how many are inside another; every one is closed.
  void quotesAreCountedRightHoweverTheyAreArranged_data() {
    QTest::addColumn<QString>("markdown");
    QTest::addColumn<int>("top");
    QTest::addColumn<int>("nested");
    const auto row = [](const char *name, const char *markdown, int top,
                        int nested) {
      QTest::newRow(name) << QString::fromUtf8(markdown) << top << nested;
    };
    // After a nested quote, the next one starts from the top again.
    row("two nested quotes, one after the other", "> > one\n\n> > two\n", 2, 2);
    row("two nested quotes in one quote", "> > one\n>\n> text\n>\n> > two\n", 1,
        2);
    row("six deep", "> > > > > > six\n", 1, 5);
    row("six deep, then a plain one", "> > > > > > six\n\n> plain\n", 2, 5);
    row("three deep and back out one at a time",
        "> a\n>\n> > b\n> >\n> > > c\n> >\n> > b2\n>\n> a2\n\n> next\n", 2, 2);
    // Quotes with nothing in them.
    row("an empty quote", ">\n\nafter\n", 1, 0);
    row("an empty quote in an empty quote", "> >\n", 1, 1);
    // The tag as text, inside a quote: in code it is escaped, not a tag.
    row("the tag in a code block in a quote",
        "> ```html\n> <blockquote>x</blockquote>\n> ```\n", 1, 0);
    row("the tag in inline code in a quote", "> use `<blockquote>` here\n", 1,
        0);
    row("the tag escaped, before a quote", "\\<blockquote>\n\n> real\n", 1, 0);
    row("the tag in indented code, before a quote",
        "    <blockquote>\n\n> real\n", 1, 0);
    // Lists.
    row("a quote in a list in a quote", "> - a\n> - b\n>\n>   > deep\n", 1, 1);
    row("quotes in two list items", "- a\n\n  > one\n\n- b\n\n  > two\n", 2, 0);
    row("a quote as a list item", "- > one\n- > two\n", 2, 0);
    // Lines carried on without their ">", and Windows line ends.
    row("lines carried on", "> a\nb\n> > c\nd\n", 1, 1);
    row("Windows line ends", "> a\r\n>\r\n> > b\r\n\r\nafter\r\n", 1, 1);
  }
  void quotesAreCountedRightHoweverTheyAreArranged() {
    QFETCH(QString, markdown);
    QFETCH(int, top);
    QFETCH(int, nested);
    const QString html = renderMarkdown(markdown).html;
    QCOMPARE(countOf(html, QStringLiteral("<table class=\"blockquote\"")), top);
    QCOMPARE(
        countOf(html, QStringLiteral("<table class=\"blockquote nested\"")),
        nested);
    QCOMPARE(countOf(html, QStringLiteral("</td></tr></table>")) -
                 countOf(html, QStringLiteral("<table class=\"codeblock\"")),
             top + nested);
    QVERIFY2(!html.contains(QLatin1String("blockquote>")), qPrintable(html));
  }

  // What else is done to the page still happens inside a quote: headings get
  // their ids and are in the outline, task items are marked, struck text is
  // struck.
  void theRestOfThePageIsWorkedOnInsideAQuote() {
    const RenderResult r = renderMarkdown(QStringLiteral(
        "> # Title\n>\n> > ## Title\n> >\n> > - [x] done\n> > - [ ] todo\n"
        "> >\n> > ~~gone~~\n"));
    QCOMPARE(r.headings.size(), 2);
    QCOMPARE(r.headings[0].id, QStringLiteral("title"));
    QCOMPARE(r.headings[1].id, QStringLiteral("title-1"));
    QVERIFY(r.html.contains(QLatin1String("<h1 id=\"title\">")));
    QVERIFY(r.html.contains(QLatin1String("<h2 id=\"title-1\">")));
    QVERIFY(r.html.contains(QLatin1String("<li class=\"checked\">")));
    QVERIFY(r.html.contains(QLatin1String("<li class=\"unchecked\">")));
    QVERIFY(r.html.contains(QLatin1String("<s>gone</s>")));
    // All of it in the nested quote, which is in the outer one.
    const qsizetype inner =
        r.html.indexOf(QStringLiteral("<table class=\"blockquote nested\""));
    QVERIFY(inner > r.html.indexOf(QStringLiteral("<h1 ")));
    QVERIFY(inner < r.html.indexOf(QStringLiteral("<h2 ")));
    QVERIFY(r.html.indexOf(QStringLiteral("<s>gone</s>")) <
            r.html.indexOf(QStringLiteral("</td></tr></table>")));
  }

  // The word "<blockquote>" as *text* (in code) is not a blockquote.
  void blockquoteTagAsCodeTextIsLeftAlone() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("```\n<blockquote>not a quote</blockquote>\n```\n\n"
                       "and `<blockquote>` inline\n"));
    QCOMPARE(countOf(r.html, QStringLiteral("class=\"blockquote\"")), 0);
  }

  // Unbalanced raw HTML must not swallow what follows it.
  void strayClosingBlockquoteLosesNoContent() {
    const RenderResult r = renderMarkdown(
        QStringLiteral("before\n\n</blockquote>\n\nafter\n\n> real\n"));
    QVERIFY(r.html.contains(QStringLiteral("before")));
    QVERIFY(r.html.contains(QStringLiteral("after")));
    QVERIFY(r.html.contains(QStringLiteral("real")));
  }
};

MDV_TEST_MAIN(TestMarkdown)
#include "tst_markdown.moc"
