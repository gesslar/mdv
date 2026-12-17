// Markdown → HTML rendering and the heading outline (src/Markdown.*).
//
// What the renderer promises: GitHub-flavored markdown in; an HTML fragment
// out whose headings carry unique GitHub-style ids, plus an outline whose ids
// match those in the HTML exactly. Code blocks come out wrapped in, and
// blockquotes turned into, single-cell tables, because that is the only box
// Qt's document engine will paint a border and padding on.

#include <QRegularExpression>
#include <QSet>
#include <QTextDocument>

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
    row("colon in the value", "title: Lights: a guide", "title",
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
    row("inline list over lines", "tags: [\n  a,\n  b\n]", "tags", "a, b");
    row("empty inline list", "tags: []", "tags", "");
    row("list", "tags:\n  - a\n  - 'b'\n", "tags", "a, b");
    row("list at the margin", "tags:\n- a\n- b", "tags", "a, b");
    row("literal text", "d: |\n  one\n  two\n", "d", "one\ntwo");
    row("folded text", "d: >-\n  one\n  two\n", "d", "one two");
    // Not flattened: shown as it was written.
    row("nested map", "loc:\n    lat: 1\n    lon: 2", "loc", "lat: 1\nlon: 2",
        true);
    row("list of maps", "by:\n  - name: A\n  - name: B", "by",
        "- name: A\n- name: B", true);
    row("labelled list", "tags: &t\n- a\n- b", "tags", "&t\n- a\n- b", true);
    row("nested inline", "x: [a, [b]]", "x", "[a, [b]]", true);
    row("inline map", "x: {a: 1}", "x", "{a: 1}", true);
    row("unclosed quote", "x: \"abc", "x", "\"abc", true);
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
  }

  void otherMarkersStayPlainQuotes() {
    QFETCH(QString, markdown);
    QFETCH(QString, kept);
    const RenderResult r = renderMarkdown(markdown);
    QCOMPARE(countOf(r.html, QStringLiteral("<table class=\"blockquote\"")), 1);
    QVERIFY(!r.html.contains(QLatin1String("callout")));
    QVERIFY(r.html.contains(kept));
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

  // Text that only looks like a tag isn't counted: in a comment, in an
  // attribute's value, in a script or a style. Each row has two quotes that
  // md4c made, with such text in or before the first; both must come out as
  // whole tables at the top level, and what follows them outside. Raised in
  // review on #206, for a <div> in a comment.
  void tagsThatAreOnlyTextDoNotUnbalanceQuotes_data() {
    QTest::addColumn<QString>("markdown");
    const auto row = [](const char *name, const char *lead) {
      QTest::newRow(name) << QString::fromUtf8(lead) +
                                 QStringLiteral(
                                     "\n\nafter\n\n> second\n\nend\n");
    };
    row("a div in a comment in a quote", "> before\n>\n> <!-- <div> -->");
    row("a closing div in a comment in a callout",
        "> [!NOTE]\n> before\n>\n> <!-- </div> -->");
    row("a quote in a comment in a quote",
        "> before\n>\n> <!-- <blockquote> -->");
    row("a closing quote in a comment in a quote",
        "> before\n>\n> <!-- </blockquote> -->");
    row("a comment over several lines",
        "<!--\n<div>\n<blockquote>\n-->\n\n> first");
    row("a comment in a paragraph", "text <!-- <div> --> more\n\n> first");
    row("a closing quote in an attribute",
        "> <span title=\"</blockquote>\">x</span> tail");
    row("a div in an attribute",
        "> <span title='<div>'>x</span> <a href=\"#\" title=\"<div>\">y</a>");
    row("a quote in an image's text", "![<blockquote>](x.png)\n\n> first");
    row("a div in a script",
        "<script>\nvar s = \"<div><blockquote>\";\n</script>\n\n> first");
    row("a div in a style", "<style>\n/* <div> */\n</style>\n\n> first");
    row("a tag that only starts like div",
        "<divider>\n\n> first\n\n</divider>");
    row("a div closed in capitals", "<div>\n\n> first\n\n</DIV>");
    row("a div that closes itself", "<div class=\"rule\"/>\n\n> first");
  }
  void tagsThatAreOnlyTextDoNotUnbalanceQuotes() {
    QFETCH(QString, markdown);
    const QString html = renderMarkdown(markdown).html;
    const int opened =
        countOf(html, QStringLiteral("<table class=\"blockquote"));
    QCOMPARE(opened, 2);
    QCOMPARE(countOf(html, QStringLiteral("</td></tr></table>")), opened);
    QVERIFY2(!html.contains(QLatin1String(" nested\"")), qPrintable(html));
    // Each quote closes before the paragraph after it.
    const qsizetype firstEnd =
        html.indexOf(QStringLiteral("</td></tr></table>"));
    const qsizetype after = html.indexOf(QStringLiteral("<p>after</p>"));
    const qsizetype second = html.indexOf(QStringLiteral("second"));
    const qsizetype secondEnd =
        html.lastIndexOf(QStringLiteral("</td></tr></table>"));
    const qsizetype end = html.indexOf(QStringLiteral("<p>end</p>"));
    QVERIFY2(firstEnd >= 0 && firstEnd < after && after < second &&
                 second < secondEnd && secondEnd < end,
             qPrintable(html));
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
