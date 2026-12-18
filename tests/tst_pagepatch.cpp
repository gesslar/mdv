// Changing part of a page in place (src/PagePatch.*). Whatever the edit, the
// page has to end up as if the new text had been opened afresh.

#include <QAbstractTextDocumentLayout>
#include <QRandomGenerator>
#include <QTextBlock>
#include <QTextDocument>
#include <array>

#include "ContentTheme.h"
#include "Markdown.h"
#include "PagePatch.h"
#include "TestSupport.h"

namespace {

std::unique_ptr<QTextDocument> import(const QString &html) {
  auto doc = std::make_unique<QTextDocument>();
  doc->setUndoRedoEnabled(false);
  doc->setDefaultStyleSheet(ContentTheme::active().qss());
  doc->setHtml(html);
  return doc;
}

QString htmlOf(const QString &markdown) {
  return mdv::renderMarkdown(markdown).html;
}

// Everything that shows: the text, its formats and where each line of it is.
QStringList looks(QTextDocument *doc) {
  doc->setTextWidth(500);
  QStringList out = doc->toHtml().split(u'\n');
  for(QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
    const QRectF r = doc->documentLayout()->blockBoundingRect(b);
    out << QStringLiteral("%1 at %2,%3 %4x%5")
               .arg(b.text())
               .arg(r.x())
               .arg(r.y())
               .arg(r.width())
               .arg(r.height());
  }
  return out;
}

// Empty if the two look the same, else the first difference.
QString difference(QTextDocument *a, QTextDocument *b) {
  const QStringList x = looks(a);
  const QStringList y = looks(b);
  for(qsizetype i = 0; i < qMax(x.size(), y.size()); ++i)
    if(x.value(i) != y.value(i))
      return QStringLiteral("\n  patched: %1\n  fresh:   %2")
          .arg(x.value(i), y.value(i));
  return {};
}

// A document with every kind of thing in it, and nothing said twice.
QStringList everything(int rounds) {
  QStringList blocks;
  for(int i = 0; i < rounds; ++i) {
    const QString n = QString::number(i);
    blocks
        << QStringLiteral("## Section %1").arg(n)
        << QStringLiteral("Paragraph %1 with **bold**, `code` and a "
                          "[link](https://example.com/%1).")
               .arg(n)
        << QStringLiteral("- one %1\n- two %1\n  - deeper %1\n- three %1")
               .arg(n)
        << QStringLiteral("Between %1.").arg(n)
        << QStringLiteral("```cpp\nint a%1 = 1;\n\nreturn a%1;\n```").arg(n)
        << QStringLiteral("| a%1 | b |\n| --- | --- |\n| 1 | %1 |").arg(n)
        << QStringLiteral("> Quote %1\n>\n> goes on").arg(n)
        << QStringLiteral("1. first %1\n\n   more of it\n\n2. second %1").arg(n)
        << QStringLiteral("After %1.").arg(n) << QStringLiteral("---");
  }
  return blocks;
}

QString text(const QStringList &blocks) {
  return blocks.join(QStringLiteral("\n\n")) + u'\n';
}

}  // namespace

class TestPagePatch : public QObject {
  Q_OBJECT

private slots:
  // Edits that are to be made in place: `blocks` from `at` on are replaced.
  void editsAreMadeInPlace_data() {
    QTest::addColumn<int>("at");
    QTest::addColumn<int>("removed");
    QTest::addColumn<QStringList>("added");
    const auto row = [](const char *name, int at, int removed,
                        const QStringList &added) {
      QTest::newRow(name) << at << removed << added;
    };
    // Blocks come in tens; see everything().
    row("a paragraph changed", 31, 1, {QStringLiteral("Now *different*.")});
    row("a paragraph added", 31, 0, {QStringLiteral("New here.")});
    row("a paragraph removed", 33, 1, {});
    row("a heading changed", 30, 1, {QStringLiteral("## Renamed")});
    row("a list item changed", 32, 1,
        {QStringLiteral("- one 3\n- 2\n  - deeper 3\n- three 3")});
    row("a list item added", 32, 1,
        {QStringLiteral("- one 3\n- two 3\n  - deeper 3\n- three 3\n- four")});
    row("a loose list changed", 37, 1,
        {QStringLiteral("1. first 3\n\n   other\n\n2. second 3")});
    row("a code block changed", 34, 1, {QStringLiteral("```cpp\nint x;\n```")});
    row("a code block added", 34, 0, {QStringLiteral("```\nplain\n```")});
    row("a code block removed", 34, 1, {});
    row("a table changed", 35, 1,
        {QStringLiteral("| a3 | b |\n| --- | --- |\n| 1 | 3 |\n| 2 | 4 |")});
    row("a quote changed", 36, 1, {QStringLiteral("> Other")});
    row("a rule removed", 39, 1, {});
    row("the first block changed", 0, 1, {QStringLiteral("# Title")});
    row("text added on top", 0, 0, {QStringLiteral("On top.")});
    row("a table added on top", 0, 0, {QStringLiteral("```\non top\n```")});
    row("text added at the end", 60, 0, {QStringLiteral("The end.")});
    row("a list added at the end", 60, 0, {QStringLiteral("- a\n- b")});
    row("a code block added at the end", 60, 0,
        {QStringLiteral("```\nz\n```")});
    row("the end removed", 58, 2, {});
    row("several blocks changed", 31, 4,
        {QStringLiteral("One."), QStringLiteral("- x\n- y"),
         QStringLiteral("```\nz\n```")});
  }

  void editsAreMadeInPlace() {
    QFETCH(int, at);
    QFETCH(int, removed);
    QFETCH(QStringList, added);
    const QStringList before = everything(6);
    const QStringList after =
        before.mid(0, at) + added + before.mid(at + removed);
    const QString from = htmlOf(text(before));
    const QString to = htmlOf(text(after));
    const auto page = import(from);
    QVERIFY(mdv::patchPage(page.get(), from, to, import));
    const QString wrong = difference(page.get(), import(to).get());
    QVERIFY2(wrong.isEmpty(), qPrintable(wrong));
  }

  // Quotes and callouts are tables in tables; a change to one, or to what is
  // inside it, is made in place and leaves the page as a fresh one would be.
  // A callout's kind shows only in its colours, so the page is compared with
  // those.
  void quotesAndCalloutsAreEditedInPlace_data() {
    QTest::addColumn<QString>("was");
    QTest::addColumn<QString>("is");
    const auto row = [](const char *name, const char *was, const char *is) {
      QTest::newRow(name) << QString::fromUtf8(was) << QString::fromUtf8(is);
    };
    const char *note = "> [!NOTE]\n> Mind the gap.";
    row("a callout's text changed", note, "> [!NOTE]\n> Mind the step.");
    row("a callout's kind changed", note, "> [!WARNING]\n> Mind the gap.");
    row("a quote became a callout", "> Mind the gap.", note);
    row("a callout became a quote", note, "> Mind the gap.");
    row("a callout added", "", note);
    row("a callout removed", note, "");
    row("a callout emptied", note, "> [!NOTE]");
    row("code in a callout changed", "> [!TIP]\n> ```c\n> x;\n> ```",
        "> [!TIP]\n> ```c\n> y;\n> ```");
    row("a callout in a callout changed",
        "> [!WARNING]\n> outer\n>\n> > [!NOTE]\n> > inner",
        "> [!WARNING]\n> outer\n>\n> > [!TIP]\n> > inner");
    row("a nested quote changed", "> outer\n>\n> > inner\n>\n> back",
        "> outer\n>\n> > other\n>\n> back");
    row("a nested quote added", "> outer\n>\n> back",
        "> outer\n>\n> > inner\n>\n> back");
    row("code in a nested quote changed",
        "> outer\n>\n> > ```c\n> > x;\n> > ```",
        "> outer\n>\n> > ```c\n> > y;\n> > ```");
    row("a table in a quote changed", "> | a | b |\n> |---|---|\n> | 1 | 2 |",
        "> | a | b |\n> |---|---|\n> | 1 | 3 |");
  }

  void quotesAndCalloutsAreEditedInPlace() {
    QFETCH(QString, was);
    QFETCH(QString, is);
    const auto text = [](const QString &block) {
      QStringList blocks = everything(3);
      if(!block.isEmpty()) blocks << block;
      blocks << everything(6).mid(30);
      return htmlOf(::text(blocks));
    };
    const QString from = text(was);
    const QString to = text(is);
    const auto page = import(from);
    QVERIFY(mdv::patchPage(page.get(), from, to, import));
    const QString wrong = difference(page.get(), import(to).get());
    QVERIFY2(wrong.isEmpty(), qPrintable(wrong));
  }

  // The surroundings of a change are imported with it, to find the place on
  // the page by. Here they draw nothing, so there is nothing to find it by,
  // and the change must not be taken for part of them.
  void surroundingsThatDrawNothing_data() {
    QTest::addColumn<QString>("nothing");
    QTest::addColumn<bool>("before");
    QTest::addColumn<bool>("after");
    const auto kinds = std::to_array<std::pair<const char *, const char *>>({
        {"anchors", "<a name=\"%1\"></a>"},
        {"divs", "<div id=\"%1\"></div>"},
        {"comments", "<!-- %1 -->"},
    });
    for(const auto &[name, html] : kinds) {
      const QString nothing = QString::fromLatin1(html);
      QTest::addRow("%s before", name) << nothing << true << false;
      QTest::addRow("%s after", name) << nothing << false << true;
      QTest::addRow("%s on both sides", name) << nothing << true << true;
    }
  }

  void surroundingsThatDrawNothing() {
    QFETCH(QString, nothing);
    QFETCH(bool, before);
    QFETCH(bool, after);
    const auto text = [&](const QString &paragraph) {
      QStringList blocks = everything(3);
      if(before) blocks << nothing.arg(u'a') << nothing.arg(u'b');
      blocks << paragraph;
      if(after) blocks << nothing.arg(u'c') << nothing.arg(u'd');
      blocks << everything(6).mid(30);
      return htmlOf(::text(blocks));
    };
    const QString from = text(QStringLiteral("The word as it was."));
    const QString to = text(QStringLiteral("The word as it is now."));
    const auto page = import(from);
    const auto fresh = import(to);
    // In place or not, as long as it says which.
    if(!mdv::patchPage(page.get(), from, to, import)) return;
    const QString wrong = difference(page.get(), fresh.get());
    QVERIFY2(wrong.isEmpty(), qPrintable(wrong));
  }

  // HTML that doesn't nest can change how all that follows looks.
  void brokenHtmlIsLeftAlone_data() {
    QTest::addColumn<QString>("html");
    QTest::newRow("closed but never opened") << QStringLiteral("</div>");
    QTest::newRow("styles") << QStringLiteral("<style>p{color:red}</style>");
  }

  void brokenHtmlIsLeftAlone() {
    QFETCH(QString, html);
    QStringList blocks = everything(6);
    const QString from = htmlOf(text(blocks));
    blocks[31] = html;
    const QString to = htmlOf(text(blocks));
    QVERIFY(!mdv::patchPage(import(from).get(), from, to, import));
    QVERIFY(!mdv::patchPage(import(to).get(), to, from, import));
  }

  // One edit after another on the same page, anywhere and of any kind. Those
  // that can't be made in place are fine, as long as it says so.
  void anyEditGivesTheFreshPage() {
    QRandomGenerator random(20261213);
    const auto upTo = [&](qsizetype n) {
      return random.bounded(static_cast<int>(n));
    };
    QStringList blocks = everything(8);
    const QStringList spare = everything(40).mid(80) +
                              QStringList{QStringLiteral("Same."),
                                          QStringLiteral("Same."),
                                          QStringLiteral("- same"),
                                          QStringLiteral("<div>raw</div>"),
                                          QStringLiteral("- a\n\n\n1. b"),
                                          QStringLiteral("    indented"),
                                          QStringLiteral("- [x] done"),
                                          QStringLiteral("<a name=\"n\"></a>"),
                                          QStringLiteral("<div></div>")};
    QString from = htmlOf(text(blocks));
    auto page = import(from);
    int inPlace = 0;
    const int edits = 1500;
    for(int i = 0; i < edits; ++i) {
      for(int n = 1 + upTo(2); n > 0; --n) {
        const int at = upTo(blocks.size());
        switch(upTo(4)) {
        case 0:
          blocks.insert(upTo(blocks.size() + 1), spare[upTo(spare.size())]);
          break;
        case 1:
          if(blocks.size() > 60) blocks.removeAt(at);
          break;
        case 2:
          blocks[at] = spare[upTo(spare.size())];
          break;
        default:
          blocks[at].insert(upTo(blocks[at].size() + 1), QStringLiteral("z"));
        }
      }
      while(blocks.size() > 100) blocks.removeAt(upTo(blocks.size()));
      const QString to = htmlOf(text(blocks));
      auto fresh = import(to);
      if(mdv::patchPage(page.get(), from, to, import)) {
        ++inPlace;
        const QString wrong = difference(page.get(), fresh.get());
        QVERIFY2(wrong.isEmpty(),
                 qPrintable(QStringLiteral("edit %1:%2").arg(i).arg(wrong)));
      } else {
        page = std::move(fresh);
      }
      from = to;
    }
    qInfo("%d of %d edits made in place", inPlace, edits);
    QVERIFY(inPlace > edits / 2);
  }
};

MDV_TEST_MAIN(TestPagePatch)
#include "tst_pagepatch.moc"
