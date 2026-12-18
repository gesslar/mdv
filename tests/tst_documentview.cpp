// One open document (src/DocumentView.*): loading a file, what the rendered
// page contains, the outline and scroll-spy, links, scroll anchors, zoom, hot
// reload, find, and the code-block copy button.

#include <algorithm>
#include <array>
#include <functional>

#include <QClipboard>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QFontInfo>
#include <QHelpEvent>
#include <QImage>
#include <QMenu>
#include <QMessageBox>
#include <QSaveFile>
#include <QSignalSpy>
#include <QStyleOptionSlider>
#include <QTextDocumentFragment>
#include <QTextFragment>
#include <QTextList>
#include <QTextObjectInterface>
#include <QTimer>
#include <QToolTip>
#include <QUrl>

#include <QTreeWidgetItemIterator>
#include <utility>

#include "CodiconFont.h"
#include "DocumentHarness.h"
#include "TestSupport.h"

using namespace mdvtest;

namespace {

// Stands in for the system browser so link tests never launch anything.
class UrlCatcher : public QObject {
  Q_OBJECT
public:
  QList<QUrl> urls;
public slots:
  void open(const QUrl &url) { urls.append(url); }
};

qreal headingPointSize(QTextDocument *doc, int level) {
  for(QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
    if(b.blockFormat().headingLevel() != level) continue;
    for(auto it = b.begin(); !it.atEnd(); ++it)
      if(it.fragment().isValid())
        return it.fragment().charFormat().fontPointSize();
  }
  return -1;
}

}  // namespace

class TestDocumentView : public QObject {
  Q_OBJECT

  QString m_dir;
  int m_serial = 0;

  // What is selected in a view, counted. With nothing selected every count
  // is -1, which no test expects.
  static mdv::TextCount selected(const DocumentView *view) {
    return view->selectionCount().value_or(
        mdv::TextCount{.words = -1, .characters = -1, .codePoints = -1});
  }

  // A fresh directory per test case, so files never leak between cases.
  QString dir() const { return m_dir; }

  DocumentView *open(const QByteArray &markdown,
                     const QString &name = QStringLiteral("doc.md"),
                     int width = 900, int height = 600) {
    auto *view = new DocumentView;
    m_views.append(view);
    view->resize(width, height);
    view->show();
    if(!QTest::qWaitForWindowExposed(view)) qFatal("view never exposed");
    if(!view->loadFile(writeFile(dir(), name, markdown)))
      qFatal("test document failed to load");
    QTest::qWait(60);  // let the first layout pass settle
    return view;
  }

  QList<DocumentView *> m_views;

private slots:
  void init() {
    resetState();
    m_dir = sandbox().path() + QStringLiteral("/case%1").arg(++m_serial);
    QDir().mkpath(m_dir);
  }

  void cleanup() {
    if(const QString wrong = pagesLeftOver(); !wrong.isEmpty())
      QTest::qFail(qPrintable(wrong), __FILE__, __LINE__);
    qDeleteAll(m_views);
    m_views.clear();
    if(const QString wrong = documentsLeftOver(); !wrong.isEmpty())
      QTest::qFail(qPrintable(wrong), __FILE__, __LINE__);
  }

  // === Loading ===========================================================

  void loadingReportsWhatWasLoaded() {
    auto *view = new DocumentView;
    m_views.append(view);
    QSignalSpy loaded(view, &DocumentView::fileLoaded);
    QSignalSpy headings(view, &DocumentView::headingsChanged);
    const QString path = writeFile(dir(), QStringLiteral("notes.md"),
                                   "# Title\n\nbody\n\n## Part\n");
    QVERIFY(view->loadFile(path));

    QCOMPARE(view->filePath(), QFileInfo(path).canonicalFilePath());
    QCOMPARE(view->displayName(), QStringLiteral("notes.md"));
    QCOMPARE(loaded.count(), 1);
    QCOMPARE(loaded[0][0].toString(), view->filePath());
    QCOMPARE(headings.count(), 1);
    QCOMPARE(view->headings().size(), 2);
    QCOMPARE(view->headings()[1].id, QStringLiteral("part"));
    QVERIFY(browserOf(view)->toPlainText().contains(QStringLiteral("body")));
  }

  void anEmptyViewIsUntitledAndHarmless() {
    auto *view = new DocumentView;
    m_views.append(view);
    QCOMPARE(view->filePath(), QString());
    QCOMPARE(view->displayName(), QStringLiteral("(untitled)"));
    QVERIFY(view->headings().isEmpty());
    QCOMPARE(view->currentHeadingId(), QString());
    view->refresh();  // must not crash or invent a file
    view->scrollToHeading(QStringLiteral("anything"));
    QCOMPARE(view->filePath(), QString());
  }

  void aMissingFileFailsWithAMessage() {
    auto *view = new DocumentView;
    m_views.append(view);
    QSignalSpy loaded(view, &DocumentView::fileLoaded);
    bool warned = false;
    QString text;
    answerNextMessageBox(QMessageBox::Ok, &warned, &text);
    QVERIFY(!view->loadFile(dir() + QStringLiteral("/not-there.md")));
    QVERIFY2(warned, "the user should be told the file could not be opened");
    QVERIFY(text.contains(QStringLiteral("not-there.md")));
    QCOMPARE(loaded.count(), 0);
    QCOMPARE(view->filePath(), QString());
  }

  void aSymlinkResolvesToTheRealFile() {
#ifdef Q_OS_WIN
    QSKIP("symlinks need elevated rights on Windows");
#else
    const QString real =
        writeFile(dir(), QStringLiteral("real.md"), "# Real\n");
    const QString link = dir() + QStringLiteral("/alias.md");
    QVERIFY(QFile::link(real, link));
    auto *view = new DocumentView;
    m_views.append(view);
    QVERIFY(view->loadFile(link));
    QCOMPARE(view->filePath(), QFileInfo(real).canonicalFilePath());
    QCOMPARE(view->displayName(), QStringLiteral("real.md"));
#endif
  }

  void aLoadedDocumentOpensAtTheTop() {
    DocumentView *view = open(longDocument());
    QVERIFY(vbarOf(view)->maximum() > 0);
    QCOMPARE(vbarOf(view)->value(), 0);
    QCOMPARE(topBlockText(view), QStringLiteral("Section 1"));
  }

  void loadingASecondFileReplacesTheFirst() {
    DocumentView *view = open(longDocument());
    vbarOf(view)->setValue(vbarOf(view)->maximum());
    const QString other =
        writeFile(dir(), QStringLiteral("other.md"), "# Other\n\nfresh\n");
    QVERIFY(view->loadFile(other));
    QTest::qWait(60);
    QCOMPARE(view->displayName(), QStringLiteral("other.md"));
    QCOMPARE(view->headings().size(), 1);
    QCOMPARE(vbarOf(view)->value(), 0);
    QVERIFY(!browserOf(view)->toPlainText().contains(QStringLiteral("lorem")));
  }

  // A UTF-8 byte-order mark is invisible to the author; it must not turn the
  // first line into plain text.
  void aUtf8ByteOrderMarkIsIgnored() {
    DocumentView *view = open(QByteArray("\xEF\xBB\xBF") + "# Title\n\nbody\n");
    QCOMPARE(view->headings().size(), 1);
    QCOMPARE(view->headings()[0].text, QStringLiteral("Title"));
  }

  void windowsLineEndingsRenderTheSame() {
    DocumentView *view =
        open("# A\r\n\r\npara one\r\n\r\n```\r\nx = 1\r\ny = 2\r\n```\r\n");
    QCOMPARE(view->headings().size(), 1);
    QVERIFY(!browserOf(view)->toPlainText().contains(QLatin1Char('\r')));
    QCOMPARE(copyCodeBlock(view), QStringLiteral("x = 1\ny = 2"));
  }

  void nonAsciiTextSurvivesLoading() {
    DocumentView *view = open(
        QString::fromUtf8("# Café 🇨🇦\n\nnaïve — “quoted” 日本語\n").toUtf8());
    QCOMPARE(view->headings()[0].text, QString::fromUtf8("Café 🇨🇦"));
    QVERIFY(browserOf(view)->toPlainText().contains(
        QString::fromUtf8("naïve — “quoted” 日本語")));
  }

  // === Images ============================================================

  // ![alt](pic.png) is resolved against the document's own folder.
  void relativeImagesResolveAgainstTheDocumentFolder() {
    QImage img(8, 6, QImage::Format_RGB32);
    img.fill(Qt::red);
    QDir().mkpath(dir() + QStringLiteral("/img"));
    QVERIFY(img.save(dir() + QStringLiteral("/pic.png")));
    QVERIFY(img.save(dir() + QStringLiteral("/img/nested.png")));

    // Loading a picture is an everyday thing: Qt must have nothing to say.
    QTest::failOnWarning(QRegularExpression(QStringLiteral("QUrl")));
    DocumentView *view = open("![a](pic.png)\n\n![b](img/nested.png)\n");
    QTextBrowser *b = browserOf(view);
    for(const char *src : {"pic.png", "img/nested.png"}) {
      const QVariant res = b->loadResource(QTextDocument::ImageResource,
                                           QUrl(QString::fromLatin1(src)));
      QVERIFY2(res.isValid(), src);
      const QImage loaded = res.userType() == QMetaType::QByteArray
                                ? QImage::fromData(res.toByteArray())
                                : res.value<QImage>();
      QVERIFY2(!loaded.isNull(), src);
      QCOMPARE(loaded.size(), QSize(8, 6));
    }
  }

  void imagesStillResolveAfterAnotherFileIsLoaded() {
    QImage img(4, 4, QImage::Format_RGB32);
    img.fill(Qt::blue);
    QDir().mkpath(dir() + QStringLiteral("/b"));
    QVERIFY(img.save(dir() + QStringLiteral("/b/only-in-b.png")));
    DocumentView *view = open("# A\n");
    QVERIFY(view->loadFile(writeFile(dir() + QStringLiteral("/b"),
                                     QStringLiteral("b.md"),
                                     "![x](only-in-b.png)\n")));
    QVERIFY(browserOf(view)
                ->loadResource(QTextDocument::ImageResource,
                               QUrl(QStringLiteral("only-in-b.png")))
                .isValid());
  }

  // How much room the page makes for each of its images, in order. None for
  // one that isn't shown.
  static QList<QSize> imageSizes(DocumentView *view) {
    QTextDocument *doc = browserOf(view)->document();
    QTextObjectInterface *images =
        doc->documentLayout()->handlerForObject(QTextFormat::ImageObject);
    QList<QSize> sizes;
    for(QTextBlock b = doc->begin(); b.isValid(); b = b.next())
      for(auto it = b.begin(); !it.atEnd(); ++it) {
        const QTextFragment part = it.fragment();
        if(!part.charFormat().isImageFormat()) continue;
        sizes << images->intrinsicSize(doc, part.position(), part.charFormat())
                     .toSize();
      }
    return sizes;
  }

  // A source that names another machine is not fetched: on Windows, showing
  // it would connect to that machine and offer it the user's sign-in. The
  // sources here are spelled as a share on the network, and on Linux and
  // macOS most are also a way to spell a real file, so a fetch would succeed.
  void imagesOnAnotherMachineAreNotFetched() {
    QImage img(4, 4, QImage::Format_RGB32);
    img.fill(Qt::green);
    const QString pic = dir() + QStringLiteral("/pic.png");
    QVERIFY(img.save(pic));
    QVERIFY(pic.startsWith(QLatin1Char('/')) || pic.at(1) == QLatin1Char(':'));
    // "/tmp/x/pic.png" as "tmp/x/pic.png", "C:/x/pic.png" as "C$/x/pic.png".
    QString share = pic.mid(pic.startsWith(QLatin1Char('/')) ? 1 : 0);
    share.replace(QLatin1Char(':'), QLatin1Char('$'));
    QString backslashed = share;
    backslashed.replace(QLatin1Char('/'), QLatin1Char('\\'));

    const QStringList refused = {
        QStringLiteral("//") + share,
        QStringLiteral("\\\\") + backslashed,
        QStringLiteral("file:////") + share,
        QStringLiteral("file://127.0.0.1/") + share,
        QStringLiteral("file://localhost/") + share,
        QStringLiteral("//127.0.0.1/") + share,
        QStringLiteral("http://127.0.0.1/") + share,
    };
    // Every spelling of a file on this computer still shows.
    const QStringList shown = {QStringLiteral("pic.png"),
                               QStringLiteral("./pic.png"), pic,
                               QUrl::fromLocalFile(pic).toString()};

    // In the text, as HTML and as Markdown.
    for(const bool html : {true, false}) {
      QByteArray text;
      for(QString src : refused + shown) {
        // Markdown takes two backslashes for one.
        if(!html) src.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        text += (html ? QStringLiteral("<img src=\"%1\">\n\n")
                      : QStringLiteral("![x](<%1>)\n\n"))
                    .arg(src)
                    .toUtf8();
      }
      DocumentView *view = open(text);
      const QList<QSize> sizes = imageSizes(view);
      QCOMPARE(sizes.size(), refused.size() + shown.size());
      for(qsizetype i = 0; i < sizes.size(); ++i)
        QVERIFY2(sizes[i] == (i < refused.size() ? QSize(0, 0) : QSize(4, 4)),
                 qPrintable(QStringLiteral("%1: %2 as %3x%4")
                                .arg(html ? "html" : "markdown",
                                     (refused + shown).at(i))
                                .arg(sizes[i].width())
                                .arg(sizes[i].height())));
    }

    // And asked for by a stylesheet, which goes through the browser.
    QTextBrowser *b = browserOf(open("![a](pic.png)\n"));
    for(const QString &src : refused)
      QVERIFY2(
          !b->loadResource(QTextDocument::ImageResource, QUrl(src)).isValid(),
          qPrintable(src));
  }

  // === What the rendered page contains ===================================

  void gfmTablesBecomeRealTables() {
    DocumentView *view = open("| a | b |\n|---|---|\n| 1 | 2 |\n| 3 | 4 |\n");
    QTextTable *table = nullptr;
    for(QTextFrame *f : browserOf(view)->document()->rootFrame()->childFrames())
      if(auto *found = qobject_cast<QTextTable *>(f)) {
        table = found;
        break;
      }
    if(table == nullptr) QFAIL("the page has no table");
    QCOMPARE(table->rows(), 3);
    QCOMPARE(table->columns(), 2);
    QCOMPARE(table->cellAt(2, 1).firstCursorPosition().block().text(),
             QStringLiteral("4"));
  }

  void strikethroughIsStruckThrough() {
    DocumentView *view =
        open("keep ~~gone~~ keep\n\n```\n<del>code</del>\n```\n");
    QTextCursor c(browserOf(view)->document());
    c.setPosition(positionOf(view, QStringLiteral("gone")) + 2);
    QVERIFY2(c.charFormat().fontStrikeOut(),
             "~~text~~ should render with a line through it");
    // A literal <del> in a code block is code: shown as typed, not struck.
    QVERIFY(browserOf(view)->toPlainText().contains(
        QStringLiteral("<del>code</del>")));
    c.setPosition(positionOf(view, QStringLiteral("keep")) + 2);
    QVERIFY(!c.charFormat().fontStrikeOut());
  }

  // A task list has to show which items are done.
  void taskListsShowTheirCheckedState() {
    DocumentView *view = open("- [x] finished\n- [ ] pending\n");
    QTextDocument *doc = browserOf(view)->document();
    auto stateOf = [&](const QString &label) {
      const QTextBlock b = doc->findBlock(positionOf(view, label));
      const QString text = b.text();
      const auto marker = b.blockFormat().marker();
      if(marker == QTextBlockFormat::MarkerType::Checked) return 1;
      if(marker == QTextBlockFormat::MarkerType::Unchecked) return 0;
      if(text.contains(QChar(0x2611)) || text.contains(QChar(0x2713)) ||
         text.contains(QChar(0x2714)) || text.contains(QStringLiteral("[x]")))
        return 1;
      if(text.contains(QChar(0x2610)) || text.contains(QStringLiteral("[ ]")))
        return 0;
      return -1;  // no visible indication either way
    };
    QCOMPARE(stateOf(QStringLiteral("finished")), 1);
    QCOMPARE(stateOf(QStringLiteral("pending")), 0);
  }

  void linksCarryTheirTarget() {
    DocumentView *view = open(
        "go to [the site](https://example.com/x) or https://auto.example\n");
    QTextCursor c(browserOf(view)->document());
    c.setPosition(positionOf(view, QStringLiteral("the site")) + 2);
    QCOMPARE(c.charFormat().anchorHref(),
             QStringLiteral("https://example.com/x"));
    c.setPosition(positionOf(view, QStringLiteral("auto.example")) + 2);
    QCOMPARE(c.charFormat().anchorHref(),
             QStringLiteral("https://auto.example"));
  }

  // Headings step down in size from h1 to h6 (Qt's own import makes h5
  // smaller than h6), scaled from the prose font.
  void headingSizesDescendFromH1ToH6() {
    DocumentView *view =
        open("# 1\n\n## 2\n\n### 3\n\n#### 4\n\n##### 5\n\n###### 6\n\nbody\n");
    QTextDocument *doc = browserOf(view)->document();
    const qreal base = doc->defaultFont().pointSizeF();
    qreal previous = 1e9;
    for(int level = 1; level <= 6; ++level) {
      const qreal size = headingPointSize(doc, level);
      QVERIFY2(size > 0, qPrintable(QString::number(level)));
      QVERIFY2(size < previous,
               qPrintable(QStringLiteral("h%1 (%2pt) is not smaller than h%3")
                              .arg(level)
                              .arg(size)
                              .arg(level - 1)));
      previous = size;
    }
    QVERIFY(headingPointSize(doc, 1) > base * 1.5);
    QVERIFY(headingPointSize(doc, 3) > base);
  }

  void inlineMarkupInsideAHeadingIsSizedWithIt() {
    DocumentView *view = open("## plain **bold** `code` [link](http://x.y)\n");
    QTextDocument *doc = browserOf(view)->document();
    const QTextBlock b = doc->begin();
    QCOMPARE(b.blockFormat().headingLevel(), 2);
    qreal size = -1;
    for(auto it = b.begin(); !it.atEnd(); ++it) {
      const qreal s = it.fragment().charFormat().fontPointSize();
      if(size < 0) size = s;
      QCOMPARE(s, size);
    }
    QVERIFY(size > doc->defaultFont().pointSizeF());
    // ...and the inline attributes survive the resize.
    QTextCursor c(doc);
    c.setPosition(positionOf(view, QStringLiteral("bold")) + 2);
    QVERIFY(c.charFormat().fontWeight() >= QFont::Bold);
    c.setPosition(positionOf(view, QStringLiteral("link")) + 2);
    QCOMPARE(c.charFormat().anchorHref(), QStringLiteral("http://x.y"));
  }

  // A heading's first character must stay in one piece. (Qt tags a heading's
  // anchor onto its first UTF-16 unit, which used to cut a leading emoji in
  // half — a flag rendered as two letters.)
  void aHeadingsLeadingEmojiIsNotSplit_data() {
    QTest::addColumn<QString>("lead");
    QTest::newRow("flag (two regional indicators)") << QString::fromUtf8("🇨🇦");
    QTest::newRow("surrogate pair") << QString::fromUtf8("😀");
    QTest::newRow("zwj family") << QString::fromUtf8("👨‍👩‍👧");
    QTest::newRow("keycap") << QString::fromUtf8("1️⃣");
    QTest::newRow("skin tone") << QString::fromUtf8("👍🏽");
    QTest::newRow("plain letter") << QStringLiteral("A");
  }

  void aHeadingsLeadingEmojiIsNotSplit() {
    QFETCH(QString, lead);
    DocumentView *view =
        open((QStringLiteral("## ") + lead + QStringLiteral(" Title\n\nbody\n"))
                 .toUtf8());
    const QTextBlock b = browserOf(view)->document()->begin();
    QCOMPARE(b.blockFormat().headingLevel(), 2);
    const QTextFragment first = b.begin().fragment();
    QVERIFY(first.isValid());
    QVERIFY2(first.text().startsWith(lead),
             qPrintable(QStringLiteral("first fragment is only %1 UTF-16 "
                                       "unit(s) of the %2-unit lead")
                            .arg(first.length())
                            .arg(lead.size())));
    // The heading is still a working anchor.
    QCOMPARE(view->headings().size(), 1);
    QCOMPARE(view->currentHeadingId(), view->headings()[0].id);
  }

  // === Selecting with the mouse ==========================================

  // Double-click a word, hold, and drag: the selection grows a word at a time,
  // and takes in whatever else the pointer passes. Punctuation at the end of a
  // line belongs to no word, and Qt on its own leaves it out.
  void doubleClickDragSelectsWhatItPasses_data() {
    QTest::addColumn<QByteArray>("markdown");
    QTest::addColumn<QString>("word");  // double-clicked
    QTest::addColumn<int>("to");        // dragged to this position...
    QTest::addColumn<int>("dx");        // ...and this many pixels further
    QTest::addColumn<QString>("selected");
    const QByteArray heading = "# Self-Hosted Repository (Debian/Ubuntu)\n";
    const int end = 38;
    QTest::newRow("past a closing paren at the line's end")
        << heading << "Self" << end << 40
        << "Self-Hosted Repository (Debian/Ubuntu)";
    QTest::newRow("past a full stop")
        << QByteArray("One two three.\n") << "two" << 14 << 40 << "two three.";
    QTest::newRow("past a last word without punctuation")
        << QByteArray("One two three\n") << "two" << 13 << 40 << "two three";
    QTest::newRow("back past an opening paren")
        << QByteArray("(One) two three\n") << "two" << 0 << -2 << "(One) two";
    QTest::newRow("into a word takes all of it")
        << heading << "Self" << 19 << 0 << "Self-Hosted Repository";
    QTest::newRow("within the word keeps the word")
        << heading << "Self" << 2 << 0 << "Self";
  }

  void doubleClickDragSelectsWhatItPasses() {
    QFETCH(QByteArray, markdown);
    QFETCH(QString, word);
    QFETCH(int, to);
    QFETCH(int, dx);
    QFETCH(QString, selected);
    // Qt's importer leaves a space at the end of a document's last block, so
    // keep the line under test from being the last.
    DocumentView *view = open(markdown + "\nmore\n");
    QTextBrowser *b = browserOf(view);
    QWidget *vp = b->viewport();
    const auto pointAt = [b](int position) {
      QTextCursor c(b->document());
      c.setPosition(position);
      return b->cursorRect(c).center();
    };
    const int lineEnd = b->document()->begin().length() - 1;
    const QPoint from = pointAt(positionOf(view, word) + 1);
    const QPoint target = pointAt(qMin(to, lineEnd)) + QPoint(dx, 0);
    QTest::mouseDClick(vp, Qt::LeftButton, {}, from);
    QCOMPARE(b->textCursor().selectedText(), word);
    const auto dragTo = [vp](const QPoint &pos) {
      QMouseEvent move(QEvent::MouseMove, QPointF(pos),
                       QPointF(vp->mapToGlobal(pos)), Qt::NoButton,
                       Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(vp, &move);
    };
    dragTo((from + target) / 2);
    dragTo(target);
    QCOMPARE(b->textCursor().selectedText(), selected);
    QTest::mouseRelease(vp, Qt::LeftButton, {}, target);
    QCOMPARE(b->textCursor().selectedText(), selected);
    if(QGuiApplication::clipboard()->supportsSelection())
      QCOMPARE(QGuiApplication::clipboard()->text(QClipboard::Selection),
               selected);

    // The next plain drag is by character again.
    QTest::qWait(QApplication::doubleClickInterval() + 50);
    const int start = positionOf(view, word);
    QTest::mousePress(vp, Qt::LeftButton, {}, pointAt(lineEnd));
    QTest::mouseRelease(vp, Qt::LeftButton, {}, pointAt(lineEnd));
    QTest::qWait(QApplication::doubleClickInterval() + 50);
    QTest::mousePress(vp, Qt::LeftButton, {}, pointAt(start));
    dragTo(pointAt(start + 2));
    QCOMPARE(b->textCursor().selectedText(), word.left(2));
    QTest::mouseRelease(vp, Qt::LeftButton, {}, pointAt(start + 2));
  }

  // Setting the selection must not pull the page along while the pointer is
  // over the text; holding it past the edge is what scrolls, and the selection
  // keeps growing as it does.
  void doubleClickDragScrollsOnlyPastTheEdge() {
    QByteArray md;
    for(int i = 0; i < 200; ++i) md += "One two three.\n\n";
    DocumentView *view = open(md);
    QTextBrowser *b = browserOf(view);
    QWidget *vp = b->viewport();
    QScrollBar *bar = vbarOf(view);
    const auto dragTo = [vp](const QPoint &pos) {
      QMouseEvent move(QEvent::MouseMove, QPointF(pos),
                       QPointF(vp->mapToGlobal(pos)), Qt::NoButton,
                       Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(vp, &move);
    };

    // Scroll until a line is cut off by the bottom edge, so that bringing the
    // cursor into view would have to move the page.
    QTextBlock cut;
    const auto rectOf = [b](const QTextBlock &block) {
      return b->cursorRect(QTextCursor(block));
    };
    for(int y = 100; y < 200 && !cut.isValid(); ++y) {
      bar->setValue(y);
      const QTextBlock last =
          b->cursorForPosition(QPoint(5, vp->height() - 3)).block();
      const QRect r = rectOf(last);
      if(r.top() < vp->height() - 4 && r.bottom() > vp->height() + 4)
        cut = last;
    }
    QVERIFY(cut.isValid());

    QTextCursor word = b->cursorForPosition(QPoint(5, vp->height() / 2));
    word.setPosition(word.block().position() + 5);
    const int anchor = word.block().position() + 4;  // "two"
    const int before = bar->value();
    QTest::mouseDClick(vp, Qt::LeftButton, {}, b->cursorRect(word).center());
    QCOMPARE(b->textCursor().selectedText(), QStringLiteral("two"));

    dragTo(QPoint(vp->width() / 2, vp->height() - 3));
    const int lineEnd = cut.position() + cut.length() - 1;
    QCOMPARE(b->textCursor().anchor(), anchor);
    QCOMPARE(b->textCursor().position(), lineEnd);
    QCOMPARE(bar->value(), before);

    // Qt's auto-scroll reads the real pointer, so move that too.
    const QPoint below(vp->width() / 2, vp->height() + 40);
    QCursor::setPos(vp->mapToGlobal(below));
    dragTo(below);
    QTRY_VERIFY(bar->value() > before + 100);
    QTRY_VERIFY(b->textCursor().position() > lineEnd);
    QCOMPARE(b->textCursor().anchor(), anchor);
    QTest::mouseRelease(vp, Qt::LeftButton, {}, below);
  }

  // === Outline and scroll-spy ============================================

  void theOutlinePanelListsTheHeadingsAsATree() {
    DocumentView *view =
        open("# A\n\n## A1\n\n### A1a\n\n## A2\n\n# B\n\n### B-deep\n");
    QTreeWidget *tree = outlineTreeOf(view);
    QCOMPARE(tree->topLevelItemCount(), 2);
    QTreeWidgetItem *a = tree->topLevelItem(0);
    QCOMPARE(a->text(0), QStringLiteral("A"));
    QCOMPARE(a->childCount(), 2);
    QCOMPARE(a->child(0)->text(0), QStringLiteral("A1"));
    QCOMPARE(a->child(0)->child(0)->text(0), QStringLiteral("A1a"));
    QCOMPARE(a->child(1)->text(0), QStringLiteral("A2"));
    // A skipped level hangs off the nearest shallower heading.
    QCOMPARE(tree->topLevelItem(1)->child(0)->text(0),
             QStringLiteral("B-deep"));
  }

  // Jumping to a heading must land *in* that heading's section: the outline
  // row you clicked is the row that ends up highlighted.
  void jumpingToAHeadingMakesItTheCurrentSection() {
    DocumentView *view = open(longDocument(10, 8));
    QVERIFY(view->headings().size() == 10);
    // Leave out the last sections: the page can't scroll far enough to bring
    // them to the top.
    for(int i = 0; i < 7; ++i) {
      const QString id = view->headings()[i].id;
      view->scrollToHeading(id);
      QTest::qWait(20);
      QCOMPARE(view->currentHeadingId(), id);
      QCOMPARE(topBlockText(view), view->headings()[i].text);
    }
  }

  void clickingAnOutlineRowJumpsThere() {
    DocumentView *view = open(longDocument(10, 8));
    QTreeWidget *tree = outlineTreeOf(view);
    QTreeWidgetItem *row = tree->topLevelItem(4);
    QCOMPARE(row->text(0), QStringLiteral("Section 5"));
    emit tree->itemClicked(row, 0);
    QTest::qWait(20);
    QCOMPARE(topBlockText(view), QStringLiteral("Section 5"));
    QCOMPARE(view->currentHeadingId(), QStringLiteral("section-5"));
  }

  // Moving through the outline with the keys takes the page along, row by row.
  void arrowKeysInTheOutlineScrollThePage() {
    DocumentView *view = open(longDocument(10, 8));
    view->setOutlineVisible(true);
    QTest::qWait(60);
    QTreeWidget *tree = outlineTreeOf(view);
    tree->setFocus();
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Section 1"));

    for(const char *section : {"Section 2", "Section 3", "Section 4"}) {
      QTest::keyClick(tree, Qt::Key_Down);
      QCOMPARE(tree->currentItem()->text(0), QLatin1String(section));
      QCOMPARE(topBlockText(view), QLatin1String(section));
    }
    QTest::keyClick(tree, Qt::Key_Up);
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Section 3"));
    QCOMPARE(topBlockText(view), QStringLiteral("Section 3"));

    // Enter goes back to the heading after scrolling within its section.
    vbarOf(view)->setValue(vbarOf(view)->value() + 60);
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Section 3"));
    QTest::keyClick(tree, Qt::Key_Return);
    QCOMPARE(topBlockText(view), QStringLiteral("Section 3"));
  }

  // Every other way of moving through the outline by key does the same.
  void theOtherOutlineKeysScrollThePageToo() {
    const QStringList names = {"Apple", "Birch",  "Cedar", "Dahlia", "Elm",
                               "Fern",  "Gorse",  "Hazel", "Iris",   "Juniper",
                               "Kale",  "Larch",  "Maple", "Nettle", "Oak",
                               "Poppy", "Quince", "Rowan", "Sorrel", "Thyme"};
    QByteArray md;
    for(const QString &name : names) {
      md += "## " + name.toUtf8() + "\n\n";
      for(int i = 0; i < 25; ++i) md += "Some words.\n\n";
    }
    // Short enough that the outline itself has to scroll.
    DocumentView *view = open(md, QStringLiteral("doc.md"), 900, 300);
    view->setOutlineVisible(true);
    QTest::qWait(60);
    QTreeWidget *tree = outlineTreeOf(view);
    QVERIFY(tree->verticalScrollBar()->maximum() > 0);
    tree->setFocus();
    const auto current = [tree] {
      return tree->currentItem()->text(0);
    };

    QTest::keyClick(tree, Qt::Key_End);
    QCOMPARE(current(), names.last());
    QCOMPARE(topBlockText(view), names.last());
    QTest::keyClick(tree, Qt::Key_Home);
    QCOMPARE(current(), names.first());
    QCOMPARE(topBlockText(view), names.first());

    // How far a page goes depends on the row height; that the page follows
    // doesn't.
    QTest::keyClick(tree, Qt::Key_PageDown);
    const QString paged = current();
    QVERIFY(names.indexOf(paged) > 1);
    QCOMPARE(topBlockText(view), paged);
    QTest::keyClick(tree, Qt::Key_PageUp);
    QVERIFY(names.indexOf(current()) < names.indexOf(paged));
    QCOMPARE(topBlockText(view), current());

    QTest::keyClicks(tree, QStringLiteral("ma"));
    QCOMPARE(current(), QStringLiteral("Maple"));
    QCOMPARE(topBlockText(view), QStringLiteral("Maple"));
  }

  // Rows the page can't scroll to the top are still reached one at a time:
  // the scroll-spy must not pull the highlight elsewhere between keys.
  void arrowKeysReachEveryRowAtTheEndOfThePage() {
    QByteArray md = longDocument(3, 12);
    for(const char *name : {"One", "Two", "Three", "Four"})
      md += QByteArray("## ") + name + "\n\nShort.\n\n";
    DocumentView *view = open(md);
    view->setOutlineVisible(true);
    QTest::qWait(60);
    QTreeWidget *tree = outlineTreeOf(view);
    tree->setFocus();
    const int rows = tree->topLevelItemCount();
    QCOMPARE(rows, 7);
    for(int i = 1; i < rows; ++i) {
      QTest::keyClick(tree, Qt::Key_Down);
      QTest::qWait(20);
      QCOMPARE(tree->indexOfTopLevelItem(tree->currentItem()), i);
    }
    for(int i = rows - 2; i >= 0; --i) {
      QTest::keyClick(tree, Qt::Key_Up);
      QTest::qWait(20);
      QCOMPARE(tree->indexOfTopLevelItem(tree->currentItem()), i);
    }
  }

  // Scrolling the page moves the highlight, and must not move the page back.
  void scrollingThePageIsNotTakenForOutlineNavigation() {
    DocumentView *view = open(longDocument(10, 8));
    view->setOutlineVisible(true);
    QTest::qWait(60);
    QSignalSpy activated(outlineOf(view), &OutlinePanel::headingActivated);
    vbarOf(view)->setValue(vbarOf(view)->maximum() / 2);
    QTest::qWait(20);
    QVERIFY(outlineTreeOf(view)->currentItem()->text(0) !=
            QLatin1String("Section 1"));
    QCOMPARE(activated.count(), 0);
    QCOMPARE(vbarOf(view)->value(), vbarOf(view)->maximum() / 2);
  }

  // Shaped like README's tail: long Usage and Theming sections, then a short
  // last section that can never scroll up to the top of the window.
  static QByteArray shortLastSection() {
    QByteArray md = "# Title\n\nIntro.\n\n";
    for(const char *name : {"Usage", "Theming"}) {
      md += QByteArray("## ") + name + "\n\n";
      for(int i = 0; i < 40; ++i)
        md += "Paragraph " + QByteArray::number(i) + " of " + name + ".\n\n";
    }
    md += "## License\n\nShort.\n";
    return md;
  }

  // At the very top, the first heading is current even when the next one
  // follows it closely (README: the title, one line, then "Install").
  void atTheTopTheFirstHeadingIsCurrent() {
    QByteArray md = "# Title\n\nOne line.\n\n## Install\n\n";
    for(int i = 0; i < 60; ++i)
      md += "Paragraph " + QByteArray::number(i) + ".\n\n";
    DocumentView *view = open(md);
    QCOMPARE(vbarOf(view)->value(), 0);
    QCOMPARE(view->currentHeadingId(), QStringLiteral("title"));
    QCOMPARE(outlineTreeOf(view)->currentItem()->text(0),
             QStringLiteral("Title"));
  }

  // A document that overflows the window by only a little still starts on its
  // first heading, and ends on its last.
  void aSlightlyOverflowingDocumentStartsOnItsFirstHeading() {
    QByteArray md = "# Title\n\n";
    for(int i = 0; i < 12; ++i) {
      if(i == 6) md += "## Middle\n\n";
      md += "Paragraph " + QByteArray::number(i) + ".\n\n";
    }
    md += "## Last\n\nEnd.\n";
    DocumentView *view = open(md);
    QTextBrowser *b = browserOf(view);
    const int docHeight =
        qCeil(b->document()->documentLayout()->documentSize().height());
    // Size the view so the page overflows by about 50 pixels.
    view->resize(view->width(),
                 view->height() + (docHeight - b->viewport()->height()) - 50);
    QTest::qWait(60);
    QScrollBar *v = vbarOf(view);
    QVERIFY(v->maximum() > 0);
    QVERIFY(v->maximum() < b->viewport()->height());
    v->setValue(0);
    QTest::qWait(20);
    QCOMPARE(view->currentHeadingId(), QStringLiteral("title"));
    v->setValue(v->maximum());
    QTest::qWait(20);
    QCOMPARE(view->currentHeadingId(), QStringLiteral("last"));
  }

  // Several short sections at the end: at the bottom, clicking the one above
  // the last can't scroll, but it becomes the highlighted row, and a small
  // scroll up afterwards moves the highlight on from it (here, back to the
  // last section, which is still above the reading line).
  void clickingAShortNextToLastSectionThenScrollingMovesTheHighlight() {
    QByteArray md = "# Title\n\n";
    for(int i = 0; i < 60; ++i)
      md += "Paragraph " + QByteArray::number(i) + ".\n\n";
    md += "## Credits\n\nShort.\n\n## License\n\nShort.\n";
    DocumentView *view = open(md);
    QScrollBar *v = vbarOf(view);
    QTreeWidget *tree = outlineTreeOf(view);
    v->setValue(v->maximum());
    QTest::qWait(20);
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("License"));
    QTreeWidgetItem *credits = nullptr;
    for(QTreeWidgetItemIterator it(tree); *it; ++it)
      if((*it)->text(0) == QLatin1String("Credits")) credits = *it;
    QVERIFY(credits);
    view->setOutlineVisible(true);
    QTest::qWait(20);
    tree->scrollToItem(credits);
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {},
                      tree->visualItemRect(credits).center());
    QTest::qWait(20);
    QCOMPARE(v->value(), v->maximum());  // nothing to scroll
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Credits"));
    v->setValue(v->maximum() - 5);
    QTest::qWait(20);
    QCOMPARE(view->currentHeadingId(), QStringLiteral("license"));
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("License"));
  }

  // The reading line depends on the window's height, so a height-only resize
  // can move a heading across it; the highlight follows without a scroll.
  void resizingTheWindowUpdatesTheHighlight() {
    // Long enough that the taller window is still clear of the end, where the
    // reading line slides down, even in a small or narrow font.
    DocumentView *view =
        open(longDocument(20, 8), QStringLiteral("doc.md"), 900, 600);
    QScrollBar *v = vbarOf(view);
    QTreeWidget *tree = outlineTreeOf(view);
    view->scrollToHeading(QStringLiteral("section-5"));
    QTest::qWait(20);
    // Section 5's heading 200px down: below a 600px window's quarter line.
    v->setValue(v->value() - 200);
    QTest::qWait(20);
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Section 4"));
    // Taller window: the quarter line drops below the heading.
    view->resize(900, 1400);
    QTRY_COMPARE(tree->currentItem()->text(0), QStringLiteral("Section 5"));
  }

  // A heading is current once it passes a reading line a quarter of the way
  // down the window, not only once it reaches the very top.
  void aHeadingNearTheTopIsCurrentBeforeItReachesTheEdge() {
    DocumentView *view = open(longDocument(10, 8));
    QScrollBar *v = vbarOf(view);
    view->scrollToHeading(QStringLiteral("section-5"));
    QTest::qWait(20);
    const int atHeading = v->value();
    const int height = browserOf(view)->viewport()->height();
    // Section 5's heading 10% of the way down: above the line, so current.
    v->setValue(atHeading - height / 10);
    QTest::qWait(20);
    QCOMPARE(view->currentHeadingId(), QStringLiteral("section-5"));
    // 40% of the way down: below the line, so section 4 is still current.
    v->setValue(atHeading - height * 2 / 5);
    QTest::qWait(20);
    QCOMPARE(view->currentHeadingId(), QStringLiteral("section-4"));
  }

  // At the very bottom, the last heading on screen is current, even when its
  // section is too short to reach the top of the window.
  void atTheBottomTheLastVisibleHeadingIsCurrent() {
    DocumentView *view = open(shortLastSection());
    QScrollBar *v = vbarOf(view);
    v->setValue(v->maximum());
    QTest::qWait(20);
    QCOMPARE(view->currentHeadingId(), QStringLiteral("license"));
    QCOMPARE(outlineTreeOf(view)->currentItem()->text(0),
             QStringLiteral("License"));
  }

  // Clicking an outline row the page can't scroll to still makes it the
  // highlighted row, and scrolling afterwards moves the highlight on from it.
  void theHighlightFollowsScrollingAfterAnOutlineClick() {
    DocumentView *view = open(shortLastSection());
    QScrollBar *v = vbarOf(view);
    QTreeWidget *tree = outlineTreeOf(view);
    v->setValue(v->maximum());
    QTest::qWait(20);
    QTreeWidgetItem *theming = nullptr;
    for(QTreeWidgetItemIterator it(tree); *it; ++it)
      if((*it)->text(0) == QLatin1String("Theming")) theming = *it;
    QVERIFY(theming);
    // Click Theming: the page is already as far down as it goes.
    emit tree->itemClicked(theming, 0);
    QTest::qWait(20);
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Theming"));

    // Scroll up a little, back into the middle of Theming's section; then far
    // enough that Usage is at the top. The highlight follows each time.
    v->setValue(v->maximum() - 50);
    QTest::qWait(20);
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Theming"));
    view->scrollToHeading(QStringLiteral("usage"));
    QTest::qWait(20);
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Usage"));

    // Back at the bottom, License; click License; scroll up into Theming.
    v->setValue(v->maximum());
    QTest::qWait(20);
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("License"));
    emit tree->itemClicked(tree->currentItem(), 0);
    QTest::qWait(20);
    v->setValue(v->maximum() - 50);
    QTest::qWait(20);
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Theming"));
  }

  void aDocumentStartingWithAHeadingIsInThatSectionAtTheTop() {
    DocumentView *view = open(longDocument());
    QCOMPARE(vbarOf(view)->value(), 0);
    QCOMPARE(view->currentHeadingId(), QStringLiteral("section-1"));
  }

  void textAboveTheFirstHeadingBelongsToNoSection() {
    QByteArray md;
    for(int i = 0; i < 6; ++i)
      md += "Intro paragraph with enough words to take up a line or two.\n\n";
    md += longDocument();
    DocumentView *view = open(md);
    QCOMPARE(view->currentHeadingId(), QString());
  }

  void scrollingReportsEachSectionChangeOnce() {
    DocumentView *view = open(longDocument(10, 8));
    QSignalSpy spy(view, &DocumentView::currentHeadingChanged);
    QScrollBar *bar = vbarOf(view);
    for(int v = 0; v <= bar->maximum(); v += 15) bar->setValue(v);
    QVERIFY(spy.count() >= 5);
    // Only transitions are reported: no two consecutive reports are the same.
    QString last = QStringLiteral("<none yet>");
    for(const QList<QVariant> &args : spy) {
      QVERIFY2(args[0].toString() != last, qPrintable(last));
      last = args[0].toString();
    }
    QCOMPARE(last, view->currentHeadingId());
  }

  // The outline shows where you are from the moment the document opens,
  // without waiting for the first scroll.
  void theOutlineHighlightsTheFirstSectionOnOpen() {
    QSettings().setValue(QStringLiteral("outline/showByDefault"), true);
    DocumentView *view = open(longDocument(10, 8));
    QCOMPARE(view->currentHeadingId(), QStringLiteral("section-1"));
    QTreeWidget *tree = outlineTreeOf(view);
    QVERIFY2(tree->currentItem(), "no outline row is highlighted");
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Section 1"));
  }

  void theOutlineHighlightFollowsScrolling() {
    DocumentView *view = open(longDocument(10, 8));
    view->setOutlineVisible(true);
    view->scrollToHeading(QStringLiteral("section-4"));
    QTest::qWait(30);
    QTreeWidget *tree = outlineTreeOf(view);
    QVERIFY(tree->currentItem());
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Section 4"));
  }

  void anUnknownHeadingIdLeavesTheScrollAlone() {
    DocumentView *view = open(longDocument());
    vbarOf(view)->setValue(200);
    view->scrollToHeading(QString());
    QCOMPARE(vbarOf(view)->value(), 200);
    view->scrollToHeading(QStringLiteral("no-such-heading"));
    QCOMPARE(vbarOf(view)->value(), 200);
  }

  void outlineVisibilityFollowsThePreferenceAndTheToggle() {
    DocumentView *hidden = open("# A\n");
    QVERIFY(!hidden->outlineVisible());
    QVERIFY(!outlineOf(hidden)->isVisible());

    QSignalSpy spy(hidden, &DocumentView::outlineVisibilityChanged);
    hidden->toggleOutline();
    QVERIFY(hidden->outlineVisible());
    QVERIFY(outlineOf(hidden)->isVisible());
    hidden->setOutlineVisible(true);  // no change, no signal
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy[0][0].toBool(), true);
    // Toggling one document doesn't change the default for new ones.
    QVERIFY(!QSettings()
                 .value(QStringLiteral("outline/showByDefault"), false)
                 .toBool());

    QSettings().setValue(QStringLiteral("outline/showByDefault"), true);
    DocumentView *shown = open("# B\n", QStringLiteral("b.md"));
    QVERIFY(shown->outlineVisible());
    QVERIFY(outlineOf(shown)->isVisible());
  }

  void theOutlineDocksOnTheRememberedSide() {
    QSettings().setValue(QStringLiteral("outline/showByDefault"), true);
    DocumentView *left = open("# A\n");
    QVERIFY(outlineOf(left)->mapTo(left, QPoint(0, 0)).x() <
            browserOf(left)->mapTo(left, QPoint(0, 0)).x());

    QSettings().setValue(QStringLiteral("outline/side"), 1);
    DocumentView *right = open("# B\n", QStringLiteral("b.md"));
    QVERIFY(outlineOf(right)->mapTo(right, QPoint(0, 0)).x() >
            browserOf(right)->mapTo(right, QPoint(0, 0)).x());
  }

  void aDocumentWithoutHeadingsSaysSoInTheOutline() {
    QSettings().setValue(QStringLiteral("outline/showByDefault"), true);
    DocumentView *view = open("just a paragraph\n");
    auto *placeholder = outlineOf(view)->findChild<QLabel *>(
        QStringLiteral("outlinePlaceholder"));
    QVERIFY(placeholder);
    QVERIFY(placeholder->isVisible());
    QVERIFY(!outlineTreeOf(view)->isVisible());

    // Headings arriving by hot reload replace the placeholder.
    QTest::qWait(50);
    writeFile(dir(), QStringLiteral("doc.md"), "# Now there is one\n");
    QTRY_VERIFY_WITH_TIMEOUT(outlineTreeOf(view)->isVisible(), 3000);
    QVERIFY(!placeholder->isVisible());
    QCOMPARE(outlineTreeOf(view)->topLevelItemCount(), 1);
  }

  void theOutlinesOwnButtonHidesIt() {
    QSettings().setValue(QStringLiteral("outline/showByDefault"), true);
    DocumentView *view = open("# A\n");
    QToolButton *hide = nullptr;
    for(QToolButton *b : outlineOf(view)->findChildren<QToolButton *>())
      if(b->toolTip() == QLatin1String("Hide outline")) hide = b;
    QVERIFY(hide);
    QSignalSpy spy(view, &DocumentView::outlineVisibilityChanged);
    hide->click();
    QVERIFY(!view->outlineVisible());
    QVERIFY(!outlineOf(view)->isVisible());
    QCOMPARE(spy.count(), 1);
  }

  // Moving the outline to the other side is remembered for the next document.
  void movingTheOutlineIsRemembered() {
    QSettings().setValue(QStringLiteral("outline/showByDefault"), true);
    DocumentView *view = open("# A\n");
    auto outlineIsLeft = [](DocumentView *v) {
      return outlineOf(v)->mapTo(v, QPoint(0, 0)).x() <
             browserOf(v)->mapTo(v, QPoint(0, 0)).x();
    };
    QVERIFY(outlineIsLeft(view));
    emit outlineOf(view)->moveToOtherSideRequested();
    QTest::qWait(30);
    QVERIFY(!outlineIsLeft(view));
    QVERIFY(view->outlineVisible());

    DocumentView *next = open("# B\n", QStringLiteral("b.md"));
    QVERIFY(!outlineIsLeft(next));
    emit outlineOf(next)->moveToOtherSideRequested();
    QTest::qWait(30);
    QVERIFY(outlineIsLeft(next));
  }

  // The outline's width is the reader's choice; it survives hide/show.
  void theOutlineKeepsItsWidthAcrossHideAndShow() {
    QSettings().setValue(QStringLiteral("outline/showByDefault"), true);
    DocumentView *view = open(longDocument());
    const int width = outlineOf(view)->width();
    QVERIFY(width > 100 && width < view->width() / 2);
    view->setOutlineVisible(false);
    view->setOutlineVisible(true);
    QTest::qWait(30);
    QVERIFY(qAbs(outlineOf(view)->width() - width) <= 2);
  }

  // === Links ==============================================================

  void webLinksGoToTheSystemBrowser() {
    UrlCatcher catcher;
    QDesktopServices::setUrlHandler(QStringLiteral("https"), &catcher, "open");
    QDesktopServices::setUrlHandler(QStringLiteral("mailto"), &catcher, "open");
    DocumentView *view = open("see [the site](https://example.com/page?q=1) "
                              "or [mail me](mailto:someone@example.com)\n");
    QSignalSpy files(view, &DocumentView::openFileRequested);
    const QString before = browserOf(view)->toPlainText();

    QVERIFY(clickText(view, QStringLiteral("the site")));
    QVERIFY(clickText(view, QStringLiteral("mail me")));
    QDesktopServices::unsetUrlHandler(QStringLiteral("https"));
    QDesktopServices::unsetUrlHandler(QStringLiteral("mailto"));

    QCOMPARE(catcher.urls.size(), 2);
    QCOMPARE(catcher.urls[0],
             QUrl(QStringLiteral("https://example.com/page?q=1")));
    QCOMPARE(catcher.urls[1],
             QUrl(QStringLiteral("mailto:someone@example.com")));
    QCOMPARE(files.count(), 0);
    // The view never navigates away from the document.
    QCOMPARE(browserOf(view)->toPlainText(), before);
  }

  void anchorLinksJumpWithinTheDocument() {
    QByteArray md = "[jump](#section-6)\n\n" + longDocument(10, 8);
    DocumentView *view = open(md);
    QSignalSpy files(view, &DocumentView::openFileRequested);
    QVERIFY(clickText(view, QStringLiteral("jump")));
    QTest::qWait(30);
    QCOMPARE(topBlockText(view), QStringLiteral("Section 6"));
    QCOMPARE(view->currentHeadingId(), QStringLiteral("section-6"));
    QCOMPARE(files.count(), 0);
  }

  // A link to another local file asks the window to open it in a tab; the
  // path is resolved against this document's folder.
  void fileLinksAskToOpenTheResolvedPath_data() {
    QTest::addColumn<QString>("href");
    QTest::addColumn<QString>("relativeResult");  // relative to the doc folder
    QTest::newRow("sibling") << "other.md" << "other.md";
    QTest::newRow("dot slash") << "./other.md" << "other.md";
    QTest::newRow("subfolder") << "sub/deep.md" << "sub/deep.md";
    QTest::newRow("parent") << "../up.md" << "../up.md";
    QTest::newRow("fragment dropped") << "other.md#part" << "other.md";
    QTest::newRow("encoded space") << "my%20notes.md" << "my notes.md";
    QTest::newRow("non-markdown") << "data.txt" << "data.txt";
  }

  void fileLinksAskToOpenTheResolvedPath() {
    QFETCH(QString, href);
    QFETCH(QString, relativeResult);
    DocumentView *view =
        open(("[target](" + href.toUtf8() + ")\n"), QStringLiteral("doc.md"));
    QSignalSpy files(view, &DocumentView::openFileRequested);
    const QString before = browserOf(view)->toPlainText();
    QVERIFY(clickText(view, QStringLiteral("target")));
    QCOMPARE(files.count(), 1);
    const QString base = QFileInfo(view->filePath()).absolutePath();
    QCOMPARE(files[0][0].toString(),
             QDir::cleanPath(base + QLatin1Char('/') + relativeResult));
    QCOMPARE(browserOf(view)->toPlainText(), before);
  }

  void absoluteFileLinksAreUsedAsTheyAre() {
    const QString target = QDir::cleanPath(dir() + QStringLiteral("/abs.md"));
    DocumentView *view =
        open(("[plain](" + target.toUtf8() + ")\n\n[url](" +
              QUrl::fromLocalFile(target).toString().toUtf8() + ")\n"));
    QSignalSpy files(view, &DocumentView::openFileRequested);
    QVERIFY(clickText(view, QStringLiteral("plain")));
    QVERIFY(clickText(view, QStringLiteral("url")));
    QCOMPARE(files.count(), 2);
    QCOMPARE(files[0][0].toString(), target);
    QCOMPARE(files[1][0].toString(), target);
  }

  // === Scroll anchors (used by split, refresh and hot reload) =============

  void theTopAnchorTracksWhatIsAtTheTop() {
    DocumentView *view = open(longDocument());
    const int atTop = view->topAnchor();
    QVERIFY(atTop >= 0 && atTop < 20);
    vbarOf(view)->setValue(vbarOf(view)->maximum() / 2);
    QVERIFY(view->topAnchor() > atTop);
  }

  void scrollingToAnAnchorPutsItsBlockAtTheTop() {
    DocumentView *view = open(longDocument(10, 8));
    const int pos = positionOf(view, QStringLiteral("Paragraph 4.3"));
    QVERIFY(pos > 0);
    view->scrollToAnchor(pos + 5);
    QTest::qWait(400);  // the re-apply window closes
    QVERIFY2(topBlockText(view).startsWith(QStringLiteral("Paragraph 4.3")),
             qPrintable(topBlockText(view)));
  }

  // Restoring the position you are already at must not move the page.
  void restoringTheCurrentAnchorDoesNotDrift() {
    DocumentView *view = open(longDocument(10, 8));
    view->scrollToAnchor(positionOf(view, QStringLiteral("Paragraph 5.2")));
    QTest::qWait(400);
    const int settled = vbarOf(view)->value();
    for(int i = 0; i < 3; ++i) {
      view->scrollToAnchor(view->topAnchor());
      QTest::qWait(350);
      QCOMPARE(vbarOf(view)->value(), settled);
    }
  }

  void anAnchorPastTheEndIsClampedNotFatal() {
    DocumentView *view = open(longDocument());
    view->scrollToAnchor(100000000);
    QTest::qWait(400);
    QVERIFY(vbarOf(view)->value() > 0);
    view->scrollToAnchor(0);
    QTest::qWait(400);
    QCOMPARE(vbarOf(view)->value(), 0);
  }

  // The point of a character anchor: the same text is at the top after the
  // view changes width and everything reflows.
  void anAnchorSurvivesAReflow() {
    DocumentView *view = open(longDocument(10, 8));
    view->scrollToAnchor(positionOf(view, QStringLiteral("Paragraph 6.1")));
    QTest::qWait(400);
    const int anchor = view->topAnchor();
    QVERIFY(topBlockText(view).startsWith(QStringLiteral("Paragraph 6.1")));

    view->resize(420, 600);
    QTest::qWait(60);
    view->scrollToAnchor(anchor);
    QTest::qWait(400);
    QVERIFY2(topBlockText(view).startsWith(QStringLiteral("Paragraph 6.1")),
             qPrintable(topBlockText(view)));
  }

  // === Keyboard scrolling =================================================

  // Home/End and Ctrl+Home/Ctrl+End jump to the top and bottom; the read-only
  // text view only does the unmodified pair on its own.
  void homeAndEndJumpWithOrWithoutCtrl() {
    QByteArray md = "# Long\n\n";
    for(int i = 0; i < 200; ++i) md += "Line " + QByteArray::number(i) + "\n\n";
    DocumentView *view = open(md);
    QTextBrowser *b = browserOf(view);
    QScrollBar *v = b->verticalScrollBar();
    QVERIFY(v->maximum() > 0);
    for(Qt::KeyboardModifiers mods :
        {Qt::KeyboardModifiers(Qt::NoModifier),
         Qt::KeyboardModifiers(Qt::ControlModifier)}) {
      v->setValue(0);
      QTest::keyClick(b, Qt::Key_End, mods);
      QCOMPARE(v->value(), v->maximum());
      QTest::keyClick(b, Qt::Key_Home, mods);
      QCOMPARE(v->value(), 0);
    }
  }

  // === Zoom ===============================================================

  // Fast Ctrl+wheel moves (several notches in one event) reach the same zoom
  // limits as single steps, rather than stopping short of them.
  void multiNotchWheelZoomReachesTheLimits() {
    DocumentView *view = open("# Big\n\nbody text\n");
    for(int i = 0; i < 300; ++i) view->zoomIn();
    const int top = view->zoomPercent();
    for(int i = 0; i < 600; ++i) view->zoomOut();
    const int bottom = view->zoomPercent();
    QVERIFY(top <= 999);
    QVERIFY(bottom > 0);

    view->resetZoom();
    for(int i = 0; i < 200; ++i) wheel(view, 3 * 120, Qt::ControlModifier);
    QCOMPARE(view->zoomPercent(), top);
    for(int i = 0; i < 200; ++i) wheel(view, -3 * 120, Qt::ControlModifier);
    QCOMPARE(view->zoomPercent(), bottom);
  }

  void ctrlWheelZoomsTheTextAndTheHeadingsWithIt() {
    DocumentView *view = open("# Big\n\nbody text\n");
    QTextDocument *doc = browserOf(view)->document();
    const qreal base = doc->defaultFont().pointSizeF();
    const qreal ratio = headingPointSize(doc, 1) / base;

    wheel(view, 120, Qt::ControlModifier);
    wheel(view, 120, Qt::ControlModifier);
    const qreal zoomed = doc->defaultFont().pointSizeF();
    QCOMPARE(zoomed, base + 2);
    QVERIFY(qAbs(headingPointSize(doc, 1) / zoomed - ratio) < 0.01);

    wheel(view, -120, Qt::ControlModifier);
    wheel(view, -120, Qt::ControlModifier);
    wheel(view, -120, Qt::ControlModifier);
    QCOMPARE(doc->defaultFont().pointSizeF(), base - 1);
    QVERIFY(qAbs(headingPointSize(doc, 1) / (base - 1) - ratio) < 0.01);
  }

  // Trackpads send many small deltas; they add up to whole steps.
  void smallWheelDeltasAccumulate() {
    DocumentView *view = open("# Big\n\nbody text\n");
    QTextDocument *doc = browserOf(view)->document();
    const qreal base = doc->defaultFont().pointSizeF();
    wheel(view, 50, Qt::ControlModifier);
    wheel(view, 50, Qt::ControlModifier);
    QCOMPARE(doc->defaultFont().pointSizeF(), base);
    wheel(view, 50, Qt::ControlModifier);  // 150 banked → one step
    // (How far a step moves the text is covered by the zoom test above; here
    // it only matters that the third small delta is the one that acts.)
    QVERIFY(doc->defaultFont().pointSizeF() != base);
    const qreal afterOne = doc->defaultFont().pointSizeF();
    wheel(view, 100, Qt::ControlModifier);  // 30 + 100 → another
    QCOMPARE(doc->defaultFont().pointSizeF(), afterOne + 1);
    wheel(view, 100, Qt::ControlModifier);  // 10 + 100 → not yet
    QCOMPARE(doc->defaultFont().pointSizeF(), afterOne + 1);
  }

  void zoomKeepsTheProseFontFamily() {
    QSettings().setValue(QStringLiteral("fonts/prose"),
                         QStringLiteral("DejaVu Serif"));
    DocumentView *view = open("# Big\n\nbody text\n");
    QTextDocument *doc = browserOf(view)->document();
    QCOMPARE(doc->defaultFont().family(), QStringLiteral("DejaVu Serif"));
    wheel(view, 120, Qt::ControlModifier);
    QCOMPARE(doc->defaultFont().family(), QStringLiteral("DejaVu Serif"));
  }

  void aPlainWheelScrollsWithoutZooming() {
    DocumentView *view = open(longDocument());
    const qreal base = browserOf(view)->document()->defaultFont().pointSizeF();
    wheel(view, -120, Qt::NoModifier);
    QCOMPARE(browserOf(view)->document()->defaultFont().pointSizeF(), base);
    QVERIFY(vbarOf(view)->value() > 0);
  }

  void ctrlWheelDoesNotScroll() {
    DocumentView *view = open(longDocument());
    vbarOf(view)->setValue(100);
    wheel(view, -120, Qt::ControlModifier);
    QTest::qWait(20);
    // The same text stays at the top (the scroll value itself may change,
    // because smaller text moves everything up).
    QVERIFY(topBlockText(view).startsWith(QStringLiteral("Paragraph 1.")) ||
            topBlockText(view) == QStringLiteral("Section 1"));
  }

  void theProseFontComesFromPreferences() {
    QSettings s;
    s.setValue(QStringLiteral("fonts/prose.size"), 21);
    DocumentView *view = open("# A\n\nbody\n");
    QCOMPARE(browserOf(view)->document()->defaultFont().pointSize(), 21);
    s.setValue(QStringLiteral("fonts/prose.size"), 11);
    view->refresh();
    QCOMPARE(browserOf(view)->document()->defaultFont().pointSize(), 11);
  }

  // === Theme ==============================================================

  void thePageTakesItsColoursFromTheTheme() {
    DocumentView *view = open(longDocument());
    QCOMPARE(browserOf(view)->palette().color(QPalette::Base),
             QColor(ContentTheme::active().color(
                 QStringLiteral("text.background"))));

    vbarOf(view)->setValue(vbarOf(view)->maximum() / 2);
    const QString top = topBlockText(view);
    QVERIFY(browserOf(view)->palette().color(QPalette::Base).lightness() > 128);
    QSettings().setValue(QStringLiteral("theme/followSystem"), false);
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("blackboard"));
    ContentTheme::active().reload();
    view->refresh();
    QTest::qWait(400);

    QCOMPARE(browserOf(view)->palette().color(QPalette::Base),
             QColor(ContentTheme::active().color(
                 QStringLiteral("text.background"))));
    QVERIFY(browserOf(view)->palette().color(QPalette::Base).lightness() < 128);
    // Re-theming keeps the reader's place.
    QCOMPARE(topBlockText(view), top);
  }

  // New settings are a redraw of the same text, to the pixel where it was.
  void changingTheThemeDoesNotMoveTheText() {
    const QByteArray text = longDocument(10, 8);
    DocumentView *view = open(text);
    const QString reading = QStringLiteral("Paragraph 5.4");
    readAt(view, reading, -20);
    if(QTest::currentTestFailed()) return;
    const QColor before = browserOf(view)->palette().color(QPalette::Base);
    QSettings().setValue(QStringLiteral("theme/followSystem"), false);
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("blackboard"));
    ContentTheme::active().reload();
    view->refresh();
    QTest::qWait(450);
    QVERIFY(browserOf(view)->palette().color(QPalette::Base) != before);
    compareY(view, reading, -20);
    QSettings().setValue(QStringLiteral("fonts/prose.size"), 20);
    view->refresh();
    QTest::qWait(450);
    compareY(view, reading, -20);
  }

  // The file isn't read for it: a deleted one takes the new look without a
  // word, and an unwatched one doesn't pick up changes by the way.
  void newSettingsDoNotReadTheFile_data() {
    QTest::addColumn<bool>("deleted");
    QTest::newRow("deleted") << true;
    QTest::newRow("unwatched") << false;
  }

  void newSettingsDoNotReadTheFile() {
    QFETCH(bool, deleted);
    DocumentView *view = open("# Old\n\nbody\n");
    view->setWatching(false);
    if(deleted) QVERIFY(QFile::remove(view->filePath()));
    else writeFile(dir(), QStringLiteral("doc.md"), "# New\n");
    bool warned = false;
    QTimer::singleShot(200, view, [&] {
      if(auto *box =
             qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
        warned = true;
        box->reject();
      }
    });
    QSettings().setValue(QStringLiteral("fonts/prose.size"), 21);
    view->refresh();
    QTest::qWait(300);
    QVERIFY(!warned);
    QVERIFY(browserOf(view)->toPlainText().contains(QLatin1String("Old")));
    QCOMPARE(browserOf(view)->document()->defaultFont().pointSize(), 21);
  }

  // === Pin / watch flags ==================================================

  void pinningIsReportedOncePerChange() {
    DocumentView *view = open("# A\n");
    QSignalSpy spy(view, &DocumentView::pinnedChanged);
    QVERIFY(!view->isPinned());
    view->setPinned(true);
    view->setPinned(true);
    QVERIFY(view->isPinned());
    view->setPinned(false);
    QCOMPARE(spy.count(), 2);
    QCOMPARE(spy[0][0].toBool(), true);
    QCOMPARE(spy[1][0].toBool(), false);
  }

  // === Smooth jumping ====================================================

  // Every position the page was shown at, from now on.
  static QList<int> *trackScroll(DocumentView *view, QObject *context) {
    auto *seen = new QList<int>;
    connect(vbarOf(view), &QAbstractSlider::valueChanged, context,
            [seen](int v) {
              *seen << v;
            });
    return seen;
  }

  void jumpsGlideToExactlyWhereTheyWouldHaveLanded_data() {
    using Jump = std::function<void(DocumentView *)>;
    QTest::addColumn<Jump>("jump");
    const auto key = [](Qt::Key k, Qt::KeyboardModifiers m = {}) {
      return Jump([=](DocumentView *v) {
        QTest::keyClick(browserOf(v), k, m);
      });
    };
    QTest::newRow("outline click") << Jump([](DocumentView *v) {
      QTreeWidget *tree = outlineTreeOf(v);
      emit tree->itemClicked(tree->topLevelItem(7), 0);
    });
    QTest::newRow("outline key") << Jump([](DocumentView *v) {
      QTest::keyClick(outlineTreeOf(v), Qt::Key_Down);
    });
    QTest::newRow("link") << Jump([](DocumentView *v) {
      emit browserOf(v)->anchorClicked(QUrl(QStringLiteral("#section-9")));
    });
    QTest::newRow("find") << Jump([](DocumentView *v) {
      v->showFindBar();
      findInputOf(v)->setText(QStringLiteral("Paragraph 9.2"));
    });
    QTest::newRow("page down") << key(Qt::Key_PageDown);
    QTest::newRow("page up") << key(Qt::Key_PageUp);
    QTest::newRow("home") << key(Qt::Key_Home);
    QTest::newRow("ctrl+end") << key(Qt::Key_End, Qt::ControlModifier);
    for(const bool there : {false, true})
      QTest::newRow(there ? "track click, to the spot" : "track click, by page")
          << Jump([there](DocumentView *v) {
               TestStyle::trackClicksGoThere = there;
               clickTrack(v, 0.9);
             });
  }
  void jumpsGlideToExactlyWhereTheyWouldHaveLanded() {
    using Jump = std::function<void(DocumentView *)>;
    QFETCH(Jump, jump);
    // Once with animations off, to see where it lands...
    const auto ready = [this] {
      DocumentView *view = open(longDocument(12, 8));
      view->setOutlineVisible(true);
      QTest::qWait(60);
      vbarOf(view)->setValue(2000);
      return view;
    };
    DocumentView *instant = ready();
    jump(instant);
    const int landed = vbarOf(instant)->value();
    QVERIFY(landed != 2000);

    // ...then gliding there.
    setAnimations(true);
    // A machine that stalls for the length of a glide sees only its end, so
    // give it a few tries to see the way there.
    qsizetype steps = 0;
    for(int attempt = 0; attempt < 5 && steps <= 2; ++attempt) {
      DocumentView *view = ready();
      QObject context;
      const QScopedPointer<QList<int>> seen(trackScroll(view, &context));
      jump(view);
      QCOMPARE(vbarOf(view)->value(), 2000);  // not there yet
      QTRY_COMPARE(vbarOf(view)->value(), landed);
      QTest::qWait(50);
      QCOMPARE(vbarOf(view)->value(), landed);
      QVERIFY(landed > 2000 ? std::is_sorted(seen->begin(), seen->end())
                            : std::is_sorted(seen->rbegin(), seen->rend()));
      steps = seen->size();
    }
    QVERIFY2(steps > 2, "went there in one step");
  }

  // Press and release in the groove, `share` of the way down the track.
  static void clickTrack(DocumentView *view, qreal share) {
    QScrollBar *bar = vbarOf(view);
    QTest::mouseClick(bar, Qt::LeftButton, Qt::NoModifier,
                      QPoint(bar->width() / 2, qRound(bar->height() * share)));
  }

  void switchedOffJumpsAreImmediate() {
    setAnimations(true);
    QSettings().setValue(QStringLiteral("view/smoothJumping"), false);
    DocumentView *view = open(longDocument());
    QTest::keyClick(browserOf(view), Qt::Key_End, Qt::ControlModifier);
    QCOMPARE(vbarOf(view)->value(), vbarOf(view)->maximum());

    // Applying the preference reaches a document that is already open.
    QSettings().setValue(QStringLiteral("view/smoothJumping"), true);
    view->refresh();
    QTest::qWait(400);
    QTest::keyClick(browserOf(view), Qt::Key_Home, Qt::ControlModifier);
    QVERIFY(vbarOf(view)->value() > 0);
    QTRY_COMPARE(vbarOf(view)->value(), 0);
  }

  // The outline marks the destination at once and stays on it.
  void theOutlineDoesNotFlickerThroughTheHeadingsOnTheWay() {
    setAnimations(true);
    DocumentView *view = open(longDocument(12, 8));
    view->setOutlineVisible(true);
    QTest::qWait(60);
    QSignalSpy headings(view, &DocumentView::currentHeadingChanged);
    emit browserOf(view)->anchorClicked(QUrl(QStringLiteral("#section-9")));
    QCOMPARE(outlineTreeOf(view)->currentItem()->text(0),
             QStringLiteral("Section 9"));
    QTRY_COMPARE(topBlockText(view), QStringLiteral("Section 9"));
    QTest::qWait(50);
    QCOMPARE(headings.count(), 1);

    // A row the page can't bring to the top keeps the mark it was given.
    QTreeWidget *tree = outlineTreeOf(view);
    vbarOf(view)->setValue(vbarOf(view)->maximum());
    tree->setFocus();
    emit tree->itemClicked(tree->topLevelItem(10), 0);
    QTest::qWait(300);
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Section 11"));
  }

  // Pages pressed in quick succession add up.
  void quickPagePressesAddUp() {
    setAnimations(true);
    DocumentView *view = open(longDocument());
    for(int i = 0; i < 3; ++i)
      QTest::keyClick(browserOf(view), Qt::Key_PageDown);
    QTRY_COMPARE(vbarOf(view)->value(), 3 * vbarOf(view)->pageStep());
  }

  // Where the handle is drawn right now, for grabbing it.
  static QPoint handleCenter(QScrollBar *bar) {
    QStyleOptionSlider option;
    option.initFrom(bar);
    option.orientation = bar->orientation();
    option.minimum = bar->minimum();
    option.maximum = bar->maximum();
    option.sliderPosition = bar->value();
    option.sliderValue = bar->value();
    option.singleStep = bar->singleStep();
    option.pageStep = bar->pageStep();
    option.subControls = QStyle::SC_All;
    return bar->style()
        ->subControlRect(QStyle::CC_ScrollBar, &option,
                         QStyle::SC_ScrollBarSlider, bar)
        .center();
  }

  static void dragTo(QScrollBar *bar, const QPoint &pos) {
    QMouseEvent move(QEvent::MouseMove, QPointF(pos),
                     bar->mapToGlobal(QPointF(pos)), Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(bar, &move);
  }

  // The reader always wins: scrolling by hand acts at once, without a glide of
  // its own, and one that is under way stops where they put the page.
  void scrollingByHandIsDirectAndTakesOverFromAJump_data() {
    using Input = std::function<void(DocumentView *)>;
    QTest::addColumn<Input>("input");
    QTest::newRow("wheel") << Input([](DocumentView *v) {
      wheel(v, 120, Qt::NoModifier);
    });
    QTest::newRow("arrow key") << Input([](DocumentView *v) {
      QTest::keyClick(browserOf(v), Qt::Key_Up);
    });
    QTest::newRow("handle") << Input([](DocumentView *v) {
      QScrollBar *bar = vbarOf(v);
      const QPoint at = handleCenter(bar);
      QTest::mousePress(bar, Qt::LeftButton, Qt::NoModifier, at);
      dragTo(bar, at - QPoint(0, 20));
      QTest::mouseRelease(bar, Qt::LeftButton, Qt::NoModifier,
                          at - QPoint(0, 20));
    });
  }
  void scrollingByHandIsDirectAndTakesOverFromAJump() {
    using Input = std::function<void(DocumentView *)>;
    QFETCH(Input, input);
    setAnimations(true);
    DocumentView *view = open(longDocument());
    QScrollBar *bar = vbarOf(view);
    for(const bool midJump : {false, true}) {
      bar->setValue(bar->maximum() / 2);
      if(midJump) {
        QTest::keyClick(browserOf(view), Qt::Key_End, Qt::ControlModifier);
        QTRY_VERIFY(bar->value() > bar->maximum() / 2);
      }
      const int before = bar->value();
      input(view);
      const int here = bar->value();
      QVERIFY2(here < before,
               qPrintable(QStringLiteral("%1 → %2").arg(before).arg(here)));
      QTest::qWait(300);
      QCOMPARE(bar->value(), here);
    }
    QCOMPARE(outlineTreeOf(view)->currentItem()->data(0, Qt::UserRole),
             QVariant(view->currentHeadingId()));
  }

  // Taking hold of the handle is enough to stop it, before any dragging.
  void pressingTheHandleStopsAJump() {
    setAnimations(true);
    DocumentView *view = open(longDocument());
    QScrollBar *bar = vbarOf(view);
    QTest::keyClick(browserOf(view), Qt::Key_End, Qt::ControlModifier);
    QTRY_VERIFY(bar->value() > 0);
    const QPoint at = handleCenter(bar);
    const int here = bar->value();
    QTest::mousePress(bar, Qt::LeftButton, Qt::NoModifier, at);
    QTest::qWait(300);
    QCOMPARE(bar->value(), here);
    QTest::mouseRelease(bar, Qt::LeftButton, Qt::NoModifier, at);
    QCOMPARE(bar->value(), here);
  }

  // A click that goes to a spot also takes hold of the handle, as before.
  void aTrackClickCanStillBecomeADrag() {
    setAnimations(true);
    TestStyle::trackClicksGoThere = true;
    DocumentView *view = open(longDocument());
    QScrollBar *bar = vbarOf(view);
    const int x = bar->width() / 2;
    QTest::mousePress(bar, Qt::LeftButton, Qt::NoModifier,
                      QPoint(x, bar->height() / 2));
    QVERIFY(bar->isSliderDown());
    QTest::qWait(300);
    const int middle = bar->value();
    QVERIFY(middle > 0);
    dragTo(bar, QPoint(x, qRound(bar->height() * 0.7)));
    const int dragged = bar->value();
    QVERIFY(dragged > middle);
    QTest::mouseRelease(bar, Qt::LeftButton, Qt::NoModifier,
                        QPoint(x, qRound(bar->height() * 0.7)));
    QTest::qWait(250);
    QCOMPARE(bar->value(), dragged);
  }

  // Holding the button down in the track pages along, and stops at the
  // pointer like an ordinary scrollbar.
  void holdingATrackClickStopsWhereAnOrdinaryScrollbarDoes() {
    QList<int> stops;
    for(const bool animated : {false, true}) {
      setAnimations(animated);
      DocumentView *view = open(longDocument(30, 8));
      QScrollBar *bar = vbarOf(view);
      const QPoint at(bar->width() / 2, bar->height() / 2);
      QTest::mousePress(bar, Qt::LeftButton, Qt::NoModifier, at);
      QTest::qWait(1800);
      QTest::mouseRelease(bar, Qt::LeftButton, Qt::NoModifier, at);
      QTest::qWait(300);
      stops << bar->value();
      QVERIFY(bar->value() > 0);
    }
    QVERIFY2(
        qAbs(stops[0] - stops[1]) <= 2 * 600,
        qPrintable(QStringLiteral("%1 vs %2").arg(stops[0]).arg(stops[1])));
  }

  // === Properties panel ==================================================

  static QByteArray withFrontMatter(const QByteArray &body) {
    return "---\ntitle: Harbour <Lights>\ntags: [a, b]\n---\n" + body;
  }

  // A bar at the top of the page; clicking it lists the properties, and
  // clicking again puts them away.
  void clickingThePropertiesBarExpandsAndCollapsesIt() {
    DocumentView *view = open(withFrontMatter("# Title\n\nbody\n"));
    const auto text = [&] {
      return browserOf(view)->toPlainText();
    };
    QVERIFY(view->hasProperties());
    QVERIFY(text().contains(QLatin1String("Properties (2)")));
    QVERIFY(!text().contains(QLatin1String("Harbour")));

    QVERIFY(clickText(view, QStringLiteral("Properties (2)")));
    QVERIFY(view->propertiesExpanded());
    QVERIFY(text().contains(QLatin1String("Harbour <Lights>")));
    QVERIFY(text().contains(QLatin1String("a, b")));

    QVERIFY(clickText(view, QStringLiteral("Properties (2)")));
    QVERIFY(!view->propertiesExpanded());
    QVERIFY(!text().contains(QLatin1String("Harbour")));
    QVERIFY(text().contains(QLatin1String("body")));
  }

  // The bar works from edge to edge of what is painted, not only on its text.
  void theWholePropertiesBarIsClickable() {
    DocumentView *view = open(withFrontMatter("# Title\n\nbody\n"));
    QWidget *page = browserOf(view)->viewport();
    const QColor blank = browserOf(view)->palette().color(QPalette::Base);
    const auto isBar = [&](const QImage &image, int x, int y) {
      const qreal dpr = image.devicePixelRatio();
      return image.pixelColor(qRound(x * dpr), qRound(y * dpr)) != blank;
    };
    const auto hand = [&] {
      return page->cursor().shape() == Qt::PointingHandCursor;
    };

    for(const bool expanded : {false, true}) {
      QCOMPARE(view->propertiesExpanded(), expanded);
      // Find the painted bar, left of its text and near its right edge.
      const QImage image = page->grab().toImage();
      const int right = page->width() - 20;
      int top = 0;
      while(top < page->height() && !isBar(image, right, top)) ++top;
      int bottom = top;
      while(bottom + 1 < page->height() && isBar(image, right, bottom + 1))
        ++bottom;
      QVERIFY(bottom - top > 10 && bottom - top < 80);
      int left = 0;
      while(left < right && !isBar(image, left, top + 2)) ++left;

      for(const QPoint spot :
          {QPoint(right, top + 1), QPoint(right, bottom - 1),
           QPoint(left + 1, (top + bottom) / 2),
           QPoint(page->width() / 2, (top + bottom) / 2)}) {
        hover(view, QPoint(page->width() / 2, page->height() - 10));
        QVERIFY(!hand());
        hover(view, spot);
        QVERIFY(hand());
        QTest::mouseClick(page, Qt::LeftButton, Qt::NoModifier, spot);
        QCOMPARE(view->propertiesExpanded(), !expanded);
        QTest::mouseClick(page, Qt::LeftButton, Qt::NoModifier, spot);
        QCOMPARE(view->propertiesExpanded(), expanded);
      }
      // Just outside it is not the bar.
      for(const QPoint spot : {QPoint(right, bottom + 3)}) {
        hover(view, spot);
        QVERIFY(!hand());
        QTest::mouseClick(page, Qt::LeftButton, Qt::NoModifier, spot);
        QCOMPARE(view->propertiesExpanded(), expanded);
      }
      view->setPropertiesExpanded(true);
    }
  }

  // The hand stays through the click, without the pointer having to move, and
  // goes once it leaves.
  void theHandStaysOnThePropertiesBarAfterAClick() {
    DocumentView *view = open(withFrontMatter("# Title\n\nbody\n"));
    QWidget *page = browserOf(view)->viewport();
    QTextCursor c =
        browserOf(view)->document()->find(QStringLiteral("Properties"));
    const QPoint spot = browserOf(view)->cursorRect(c).center();
    hover(view, spot);
    QCOMPARE(page->cursor().shape(), Qt::PointingHandCursor);
    for(int i = 0; i < 3; ++i) {
      QTest::mouseClick(page, Qt::LeftButton, Qt::NoModifier, spot);
      QCOMPARE(page->cursor().shape(), Qt::PointingHandCursor);
    }
    hover(view, spot + QPoint(1, 0));
    QCOMPARE(page->cursor().shape(), Qt::PointingHandCursor);
    hover(view, QPoint(page->width() / 2, page->height() - 10));
    QVERIFY(page->cursor().shape() != Qt::PointingHandCursor);
  }

  // Pressing on the bar and letting go elsewhere changes nothing.
  void slidingOffThePropertiesBarCancelsTheClick() {
    DocumentView *view = open(withFrontMatter("# Title\n\nbody\n"));
    QWidget *page = browserOf(view)->viewport();
    const QPoint spot = browserOf(view)
                            ->cursorRect(browserOf(view)->document()->find(
                                QStringLiteral("Properties")))
                            .center();
    QTest::mousePress(page, Qt::LeftButton, Qt::NoModifier, spot);
    QTest::mouseRelease(page, Qt::LeftButton, Qt::NoModifier,
                        QPoint(spot.x(), page->height() - 10));
    QVERIFY(!view->propertiesExpanded());
  }

  // Dragging from the bar down over the text selects nothing, and leaves what
  // was selected alone.
  void draggingFromThePropertiesBarSelectsNothing() {
    DocumentView *view = open(withFrontMatter("# Title\n\nbody text\n"));
    QTextBrowser *b = browserOf(view);
    QWidget *page = b->viewport();
    const QPoint spot =
        b->cursorRect(b->document()->find(QStringLiteral("Properties")))
            .center();
    const QPoint text =
        b->cursorRect(b->document()->find(QStringLiteral("text"))).center();
    const auto drag = [&] {
      QTest::mousePress(page, Qt::LeftButton, Qt::NoModifier, spot);
      for(const QPoint &pos : {spot + QPoint(40, 0), (spot + text) / 2, text}) {
        QMouseEvent move(QEvent::MouseMove, QPointF(pos),
                         QPointF(page->mapToGlobal(pos)), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(page, &move);
      }
      QTest::mouseRelease(page, Qt::LeftButton, Qt::NoModifier, text);
    };
    drag();
    QVERIFY(!b->textCursor().hasSelection());
    b->setTextCursor(b->document()->find(QStringLiteral("body")));
    drag();
    QCOMPARE(b->textCursor().selectedText(), QStringLiteral("body"));
    QVERIFY(!view->propertiesExpanded());
  }

  // A double-click arrives as press, release, double-click, release: both
  // releases count, and no word is selected.
  void doubleClickingThePropertiesBarTogglesTwice() {
    DocumentView *view = open(withFrontMatter("# Title\n\nbody\n"));
    QTextBrowser *b = browserOf(view);
    const QPoint spot =
        b->cursorRect(b->document()->find(QStringLiteral("Properties")))
            .center();
    const auto send = [&](QEvent::Type type) {
      const bool down = type != QEvent::MouseButtonRelease;
      QMouseEvent e(type, QPointF(spot),
                    QPointF(b->viewport()->mapToGlobal(spot)), Qt::LeftButton,
                    down ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
      QApplication::sendEvent(b->viewport(), &e);
    };
    send(QEvent::MouseButtonPress);
    send(QEvent::MouseButtonRelease);
    QVERIFY(view->propertiesExpanded());
    send(QEvent::MouseButtonDblClick);
    send(QEvent::MouseButtonRelease);
    QVERIFY(!view->propertiesExpanded());
    QVERIFY(!b->textCursor().hasSelection());
  }

  // Hidden means gone: no bar, and no raw metadata on the page either.
  // A nested object is a closed branch with its count; clicking opens it to
  // its values and any objects inside it, which open the same way. Each item
  // of a list of objects is a branch of its own, named by its first value.
  // What is open stays open when the file is read again.
  void nestedPropertiesOpenAndCloseLikeATree() {
    const QByteArray yaml = "---\ntitle: T\nsidebar:\n  order: 3\n"
                            "  badge:\n    text: New\nauthors:\n"
                            "  - name: Ada\n    url: u\n  - name: Grace\n---\n";
    DocumentView *view = open(yaml + "\n# Body\n");
    const auto text = [&] {
      return browserOf(view)->toPlainText();
    };
    view->setPropertiesExpanded(true);
    QVERIFY(text().contains(QLatin1String("Properties (3)")));
    QVERIFY(text().contains(QLatin1String("sidebar (2)")));
    QVERIFY(!text().contains(QLatin1String("order: 3")));

    QVERIFY(clickText(view, QStringLiteral("sidebar (2)")));
    QVERIFY(text().contains(QLatin1String("order: 3")));
    QVERIFY(text().contains(QLatin1String("badge (1)")));
    QVERIFY(!text().contains(QLatin1String("text: New")));
    QVERIFY(clickText(view, QStringLiteral("badge (1)")));
    QVERIFY(text().contains(QLatin1String("text: New")));

    QVERIFY(clickText(view, QStringLiteral("authors (2)")));
    QVERIFY(text().contains(QLatin1String("name: Ada (2)")));
    QVERIFY(text().contains(QLatin1String("name: Grace (1)")));
    QVERIFY(!text().contains(QLatin1String("url: u")));
    QVERIFY(clickText(view, QStringLiteral("name: Ada (2)")));
    QVERIFY(text().contains(QLatin1String("url: u")));

    // Changed on disk and read again: what was open still is.
    writeFile(dir(), QStringLiteral("doc.md"), yaml + "\n# Body, again\n");
    view->reload();
    QTRY_VERIFY(text().contains(QLatin1String("Body, again")));
    QVERIFY(text().contains(QLatin1String("text: New")));
    QVERIFY(text().contains(QLatin1String("url: u")));

    // Closing a branch hides what is inside it, open or not.
    QVERIFY(clickText(view, QStringLiteral("sidebar (2)")));
    QVERIFY(!text().contains(QLatin1String("order: 3")));
    QVERIFY(!text().contains(QLatin1String("text: New")));
    QVERIFY(text().contains(QLatin1String("url: u")));
  }

  // A branch opens whatever its key is made of. The link behind it carries
  // the path of keys, which has to come back as it went: before, a key not
  // in ASCII came back as question marks and its branch never opened.
  void aBranchOpensWhateverItsKeyIs_data() {
    QTest::addColumn<QString>("key");
    for(const char *key :
        {"作者", "émoji", "🎉", "a/b", "a%2Fb", "50%", "a&b=c", "what?", "#tag",
         "a+b", "two words", "<b>k</b>", "it's \"q\"", "%1 %2"})
      QTest::newRow(key) << QString::fromUtf8(key);
  }
  void aBranchOpensWhateverItsKeyIs() {
    QFETCH(QString, key);
    // Two levels of it, so the key is in the path twice.
    QString quoted = key;
    quoted = u'"' +
             quoted.replace(u'\\', QLatin1String("\\\\"))
                 .replace(u'"', QLatin1String("\\\"")) +
             u'"';
    DocumentView *view =
        open(QStringLiteral("---\n%1:\n  %1:\n    inner: found\n  other: 1\n"
                            "---\n\n# Body\n")
                 .arg(quoted)
                 .toUtf8());
    const auto text = [&] {
      return browserOf(view)->toPlainText();
    };
    view->setPropertiesExpanded(true);
    QVERIFY2(text().contains(key + QStringLiteral(" (2)")), qPrintable(text()));
    QVERIFY(clickText(view, key + QStringLiteral(" (2)")));
    QVERIFY2(text().contains(QLatin1String("other: 1")), qPrintable(text()));
    QVERIFY(clickText(view, key + QStringLiteral(" (1)")));
    QVERIFY2(text().contains(QLatin1String("inner: found")),
             qPrintable(text()));
    // And closes again.
    QVERIFY(clickText(view, key + QStringLiteral(" (2)")));
    QVERIFY(!text().contains(QLatin1String("other: 1")));
  }

  // Keys and values are shown as they are written, HTML and all.
  void theTreeShowsKeysAndValuesAsWritten() {
    DocumentView *view =
        open("---\nx:\n  \"<b>k</b>\": \"a & <i>b</i> \\\"q\\\"\"\n"
             "  list:\n    - name: \"<u>n</u>\"\n      v: 1\n---\n\n# Body\n");
    const auto text = [&] {
      return browserOf(view)->toPlainText();
    };
    view->setPropertiesExpanded(true);
    QVERIFY(clickText(view, QStringLiteral("x (2)")));
    QVERIFY2(text().contains(QLatin1String("<b>k</b>: a & <i>b</i> \"q\"")),
             qPrintable(text()));
    QVERIFY(clickText(view, QStringLiteral("list (1)")));
    QVERIFY2(text().contains(QLatin1String("name: <u>n</u> (2)")),
             qPrintable(text()));
  }

  // A list in a list is named by its first value, with no stray ": ".
  void aListInAListIsNamedByItsFirstValue() {
    DocumentView *view =
        open("---\nx:\n  - - a\n    - k: v\n  - - b: 1\n---\n\n# Body\n");
    const auto text = [&] {
      return browserOf(view)->toPlainText();
    };
    view->setPropertiesExpanded(true);
    QVERIFY(clickText(view, QStringLiteral("x (2)")));
    QVERIFY2(text().contains(QLatin1String("a (2)")), qPrintable(text()));
    QVERIFY2(!text().contains(QLatin1String(": a (2)")), qPrintable(text()));
  }

  // What is open is the file's: another file in the same view starts closed,
  // even with the same keys, and a branch that is gone after a reload is
  // forgotten without harm.
  void openBranchesBelongToTheFile() {
    const QByteArray yaml = "---\nsidebar:\n  order: 3\nmore:\n  k: v\n---\n";
    DocumentView *view = open(yaml + "\n# Body\n");
    const auto text = [&] {
      return browserOf(view)->toPlainText();
    };
    view->setPropertiesExpanded(true);
    QVERIFY(clickText(view, QStringLiteral("sidebar (1)")));
    QVERIFY(clickText(view, QStringLiteral("more (1)")));
    QVERIFY(text().contains(QLatin1String("order: 3")));

    // The branch is renamed on disk; the other one stays open.
    writeFile(dir(), QStringLiteral("doc.md"),
              "---\nsidebars:\n  order: 4\nmore:\n  k: v\n---\n\n# Body\n");
    view->reload();
    QTRY_VERIFY(text().contains(QLatin1String("sidebars (1)")));
    QVERIFY(!text().contains(QLatin1String("order: 4")));
    QVERIFY(text().contains(QLatin1String("k: v")));
    QVERIFY(clickText(view, QStringLiteral("sidebars (1)")));
    QVERIFY(text().contains(QLatin1String("order: 4")));

    // Another file with the same keys.
    const QString other =
        writeFile(dir(), QStringLiteral("other.md"), yaml + "\n# Other\n");
    QVERIFY(view->loadFile(other));
    view->setPropertiesExpanded(true);
    QVERIFY(text().contains(QLatin1String("sidebar (1)")));
    QVERIFY(!text().contains(QLatin1String("order: 3")));
    QVERIFY(!text().contains(QLatin1String("k: v")));
  }

  // Right-clicking a branch gives the menu for text: its link only opens
  // and closes it, and is nothing to copy. Qt lists "Copy Link Location" for
  // any page with links, and greys it out where there is none.
  void aBranchHasNoLinkToCopy() {
    DocumentView *view =
        open("---\nsidebar:\n  order: 3\n---\n\n[site](https://example.com)\n");
    view->setPropertiesExpanded(true);
    // Whether "Copy Link Location" can be chosen there; nothing if no menu.
    const auto canCopyLinkAt = [&](const QString &words) {
      QTextBrowser *b = browserOf(view);
      QTextCursor mid(b->document());
      mid.setPosition(b->document()->find(words).selectionStart() + 2);
      std::optional<bool> enabled;
      QTimer::singleShot(100, view, [&enabled] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if(!menu) return;
        for(const QAction *a : menu->actions())
          if(QString(a->text()).remove(u'&') ==
             QLatin1String("Copy Link Location"))
            enabled = a->isEnabled();
        menu->close();
      });
      emit b->customContextMenuRequested(b->cursorRect(mid).center());
      return enabled;
    };
    QCOMPARE(canCopyLinkAt(QStringLiteral("site")), std::optional(true));
    QCOMPARE(canCopyLinkAt(QStringLiteral("sidebar (1)")),
             std::optional(false));
    QCOMPARE(canCopyLinkAt(QStringLiteral("Properties (1)")),
             std::optional(false));
  }

  // Front matter that isn't valid YAML is shown as written, as plain text,
  // with no count in the title; the document below is untouched.
  void unreadableFrontMatterShowsAsWritten() {
    DocumentView *view =
        open("---\ntitle: Lights: a guide\n---\n\n# Body\n\ntext\n");
    const auto text = [&] {
      return browserOf(view)->toPlainText();
    };
    QVERIFY(view->hasProperties());
    view->setPropertiesExpanded(true);
    QVERIFY(text().contains(QLatin1String("Properties")));
    QVERIFY(!text().contains(QLatin1String("Properties (")));
    QVERIFY(text().contains(QLatin1String("title: Lights: a guide")));
    QVERIFY(text().contains(QLatin1String("Body")));
  }

  void hiddenPropertiesLeaveNoTrace() {
    DocumentView *view = open(withFrontMatter("# Title\n\nbody\n"));
    QSignalSpy changed(view, &DocumentView::propertiesChanged);
    view->setPropertiesExpanded(true);
    view->setPropertiesVisible(false);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(browserOf(view)->toPlainText().trimmed(),
             QStringLiteral("Title\nbody"));
    QVERIFY(view->hasProperties());
    view->setPropertiesVisible(true);
    QVERIFY(view->propertiesExpanded());
    QVERIFY(browserOf(view)->toPlainText().contains(QLatin1String("Harbour")));
  }

  void aDocumentWithoutFrontMatterHasNoPropertiesBar() {
    DocumentView *view = open("# Title\n");
    QVERIFY(!view->hasProperties());
    QVERIFY(
        !browserOf(view)->toPlainText().contains(QLatin1String("Properties")));
  }

  // --- Footnotes -------------------------------------------------------

  // A page with notes, and enough text over them to scroll.
  static QByteArray withFootnotes() {
    QByteArray text =
        "# Tea\n\nTea came first.[^tea] Then coffee.[^coffee]\n\n";
    for(int i = 0; i < 60; ++i) text += "A paragraph of filling.\n\n";
    text += "Tea, once more.[^tea]\n\n"
            "[^tea]: A note on **tea**.\n"
            "[^coffee]: A note on coffee.\n";
    return text;
  }
  // What the browser has lit up: Find's matches, and where a jump landed.
  static QString litUp(DocumentView *view) {
    QStringList parts;
    for(const auto all = browserOf(view)->extraSelections();
        const QTextEdit::ExtraSelection &one : all)
      parts += one.cursor.selectedText().replace(QChar::ParagraphSeparator,
                                                 QLatin1Char(' '));
    return parts.join(QLatin1Char('|'));
  }

  // The rows of the Footnotes panel that are lit: all their cells have a
  // background of their own.
  static QList<int> litRows(DocumentView *view) {
    const QList<QTextFrame *> frames =
        browserOf(view)->document()->rootFrame()->childFrames();
    const auto *notes =
        frames.isEmpty() ? nullptr : qobject_cast<QTextTable *>(frames.last());
    QList<int> rows;
    // From the second: the first is the bar, which has one always.
    for(int row = 1; notes && row < notes->rows(); ++row) {
      bool lit = true;
      for(int column = 0; column < notes->columns(); ++column)
        lit = lit && notes->cellAt(row, column)
                         .format()
                         .hasProperty(QTextFormat::BackgroundBrush);
      if(lit) rows.append(row);
    }
    return rows;
  }

  // The notes are behind a bar at the end of the page, which says how many.
  void footnotesAreBehindABarAtTheEndOfThePage() {
    DocumentView *view = open(withFootnotes());
    const auto text = [&] {
      return browserOf(view)->toPlainText();
    };
    QVERIFY(view->hasFootnotes());
    QVERIFY(!view->footnotesExpanded());
    QVERIFY(text().trimmed().endsWith(QLatin1String("Footnotes (2)")));
    QVERIFY(!text().contains(QLatin1String("A note on")));

    view->setFootnotesExpanded(true);
    QVERIFY(text().contains(QLatin1String("Footnotes (2)")));
    QVERIFY(text().indexOf(QLatin1String("Footnotes (2)")) >
            text().indexOf(QLatin1String("Tea, once more.")));
    QVERIFY(text().indexOf(QLatin1String("A note on tea.")) <
            text().indexOf(QLatin1String("A note on coffee.")));

    // The bar's own link closes it again.
    emit browserOf(view)->anchorClicked(
        QUrl(QStringLiteral("mdv:toggle-footnotes")));
    QVERIFY(!view->footnotesExpanded());
    QVERIFY(!text().contains(QLatin1String("A note on")));
  }

  void aPageWithoutFootnotesHasNoBar() {
    DocumentView *view = open("# Tea\n\nNo notes here.\n");
    QVERIFY(!view->hasFootnotes());
    QVERIFY(
        !browserOf(view)->toPlainText().contains(QLatin1String("Footnotes")));
    view->setFootnotesExpanded(true);  // nothing to expand, and no harm
    QVERIFY(
        !browserOf(view)->toPlainText().contains(QLatin1String("Footnotes")));
  }

  // Opening and closing the bar is at the end of the page, and moves nothing
  // the reader is looking at.
  void theFootnotesBarLeavesTheReaderWhereTheyAre() {
    DocumentView *view = open(withFootnotes());
    QScrollBar *bar = browserOf(view)->verticalScrollBar();
    bar->setValue(bar->maximum() / 2);
    const int was = bar->value();
    QVERIFY(was > 0);
    view->setFootnotesExpanded(true);
    QCOMPARE(bar->value(), was);
    view->setFootnotesExpanded(false);
    QCOMPARE(bar->value(), was);
  }

  // A footnote's number opens the bar if it is closed, goes to the note, and
  // lights it up, so the reader can tell which they were sent to.
  void aFootnotesNumberGoesToItsNote() {
    DocumentView *view = open(withFootnotes());
    QScrollBar *bar = browserOf(view)->verticalScrollBar();
    QCOMPARE(bar->value(), 0);
    emit browserOf(view)->anchorClicked(QUrl(QStringLiteral("#fn-2")));
    QVERIFY(view->footnotesExpanded());
    QTRY_VERIFY(bar->value() > 0);
    // The note's whole row, from edge to edge, and no other row.
    QCOMPARE(litRows(view), QList<int>({2}));
    QCOMPARE(litUp(view), QString());  // not as selected text
    // For a moment only.
    QTRY_COMPARE_WITH_TIMEOUT(litRows(view), QList<int>(), 4000);
    // Another note takes the light from the first.
    emit browserOf(view)->anchorClicked(QUrl(QStringLiteral("#fn-2")));
    emit browserOf(view)->anchorClicked(QUrl(QStringLiteral("#fn-1")));
    QCOMPARE(litRows(view), QList<int>({1}));
    // And closing the bar leaves nothing lit behind it.
    view->setFootnotesExpanded(false);
    view->setFootnotesExpanded(true);
    QCOMPARE(litRows(view), QList<int>());
  }

  // A note's arrow goes back to where it was marked, which is lit up too. A
  // note marked twice has an arrow for each.
  void aNotesArrowGoesBackToItsMark() {
    DocumentView *view = open(withFootnotes());
    view->setFootnotesExpanded(true);
    const QString html = browserOf(view)->toHtml();
    QCOMPARE(html.count(QLatin1String("href=\"#fnref-1-")), 2);
    QCOMPARE(html.count(QLatin1String("href=\"#fnref-2-")), 1);

    QScrollBar *bar = browserOf(view)->verticalScrollBar();
    bar->setValue(bar->maximum());
    QVERIFY(bar->value() > 0);
    emit browserOf(view)->anchorClicked(QUrl(QStringLiteral("#fnref-1-1")));
    // The first mark is under the title, near the top.
    QTRY_VERIFY(bar->value() < bar->maximum() / 4);
    const int nearTop = bar->value();
    QCOMPARE(litUp(view), QStringLiteral("1"));
    // The second mark is near the end.
    emit browserOf(view)->anchorClicked(QUrl(QStringLiteral("#fnref-1-2")));
    QTRY_VERIFY(bar->value() > nearTop);
    QCOMPARE(litUp(view), QStringLiteral("1"));
    QVERIFY(view->footnotesExpanded());
  }

  // Resting the pointer on a footnote's number says the note, whether the
  // bar is open or not.
  void aFootnotesNumberSaysItsNote() {
    DocumentView *view = open("Tea came first.[^tea]\n\n"
                              "[^tea]: A note on **tea**, and more.\n");
    QCOMPARE(tipAt(view, QStringLiteral("1")),
             QStringLiteral("A note on tea, and more."));
    view->setFootnotesExpanded(true);
    QCOMPARE(tipAt(view, QStringLiteral("1")),
             QStringLiteral("A note on tea, and more."));
    // Its arrow back says where it goes back to.
    QCOMPARE(tipAt(view, QStringLiteral("\u21A9")),
             marked(QStringLiteral("Tea came first.")));
  }

  // A note's arrow says the words that lead up to its mark: the last of
  // them, where there are many. A note marked twice has two arrows, which
  // say different things.
  void aNotesArrowSaysWhereItGoesBackTo() {
    DocumentView *view =
        open("Short.[^a] This sentence is a long one, with a good many words "
             "in it before it gets to where its mark is put.[^b] And a third "
             "time, the first again.[^a]\n\n"
             "[^a]: Note A.\n[^b]: Note B.\n");
    view->setFootnotesExpanded(true);
    const auto arrow = [&](const char *mark) {
      const QTextDocument *doc = browserOf(view)->document();
      for(QTextBlock b = doc->begin(); b.isValid(); b = b.next())
        for(auto it = b.begin(); !it.atEnd(); ++it)
          if(it.fragment().charFormat().anchorHref() ==
             QLatin1Char('#') + QLatin1String(mark)) {
            QTextCursor at(b);
            at.setPosition(it.fragment().position());
            const QRect left = browserOf(view)->cursorRect(at);
            at.movePosition(QTextCursor::NextCharacter);
            return QTextDocumentFragment::fromHtml(
                       view->linkToolTip(
                           {(left.left() +
                             browserOf(view)->cursorRect(at).left()) /
                                2,
                            left.center().y()}))
                .toPlainText();
          }
      return QStringLiteral("no such arrow");
    };
    QCOMPARE(arrow("fnref-1-1"), marked(QStringLiteral("Short.")));
    // Another footnote's number on the way is not part of the words.
    const QString second = arrow("fnref-2-1");
    QVERIFY2(second.endsWith(QLatin1String("to where its mark is put.")),
             qPrintable(second));
    QVERIFY(second.contains(QChar(0x2026)));
    QVERIFY(!second.contains(QLatin1String("Short")));
    QVERIFY(!second.contains(QLatin1String("This sentence")));
    const QString third = arrow("fnref-1-2");
    QVERIFY2(third.endsWith(QLatin1String("the first again.")),
             qPrintable(third));
    QVERIFY(third != arrow("fnref-1-1"));
  }

  // The number is small. A click a little to either side of it, or under
  // it, is a click on it; and the tooltip is its note from there too.
  void aFootnotesNumberIsEasyToHit() {
    DocumentView *view = open("Tea came first.[^tea] And then more of it.\n\n"
                              "A second paragraph, further down.\n\n"
                              "[^tea]: A note on tea.\n");
    QTextBrowser *browser = browserOf(view);
    const QPoint on = middleOf(view, QStringLiteral("1"));
    QVERIFY(!browser->anchorAt(on).isEmpty());
    const int reach =
        qRound(QFontMetricsF(browser->document()->defaultFont()).height() / 3);
    for(const QPoint beside :
        {on + QPoint(reach, 0), on - QPoint(reach, 0), on + QPoint(0, reach)}) {
      view->setFootnotesExpanded(false);
      if(!browser->anchorAt(beside).isEmpty()) continue;  // on it, at this size
      QCOMPARE(view->linkToolTip(beside), view->linkToolTip(on));
      QTest::mouseClick(browser->viewport(), Qt::LeftButton, {}, beside);
      QVERIFY(view->footnotesExpanded());
    }
    // Further off is not it.
    view->setFootnotesExpanded(false);
    const QPoint away = middleOf(view, QStringLiteral("further"));
    QCOMPARE(view->linkToolTip(away), QString());
    QTest::mouseClick(browser->viewport(), Qt::LeftButton, {}, away);
    QVERIFY(!view->footnotesExpanded());
    // And it has no line under it.
    static const QRegularExpression underlined(
        QStringLiteral("href=\"#fn-1\"[^>]*underline"));
    QVERIFY(!browser->toHtml().contains(underlined));
  }

  // Footnotes are the document's words, and are counted, the same whether
  // their bar is open or not. The bar's own line, the numbers and the arrows
  // are mdv's, and are not.
  void footnotesAreCountedAsTheDocumentsText() {
    DocumentView *view = open("Three words here.[^a] Two more.[^a][^b]\n\n"
                              "[^a]: A **bold** note.\n"
                              "[^b]: One.\n");
    // Three + two in the text, three + one in the notes.
    QTRY_COMPARE(view->documentCount().words, 9);
    const mdv::TextCount closed = view->documentCount();
    // "Three words here." + " Two more." + "A bold note." + "One."
    QCOMPARE(closed.characters, 17 + 10 + 12 + 4);
    view->setFootnotesExpanded(true);
    QTest::qWait(120);
    QCOMPARE(view->documentCount(), closed);
  }

  // A long note is a few lines in its tooltip, and no more.
  void aLongFootnoteIsAFewLinesInItsToolTip() {
    QByteArray note;
    for(int i = 0; i < 80; ++i) note += "word" + QByteArray::number(i) + " ";
    DocumentView *view = open("Tea.[^tea]\n\n[^tea]: " + note + "\n",
                              QStringLiteral("doc.md"), 500, 400);
    const QString tip = tipAt(view, QStringLiteral("1"));
    const QStringList lines = tip.split(QLatin1Char('\n'));
    QCOMPARE(lines.size(), 4);
    QVERIFY(lines.first().startsWith(QLatin1String("word0 word1")));
    QVERIFY(lines.last().endsWith(QChar(0x2026)));
    QVERIFY(!tip.contains(QLatin1String("word79")));
    // Nothing between the lines is lost or said twice.
    QString joined = lines.join(QLatin1Char(' '));
    joined.chop(1);
    QVERIFY2(
        QString::fromLatin1(note).startsWith(joined.left(joined.size() - 8)),
        qPrintable(joined));
    // No line is wider than the page.
    QFont font = QToolTip::font();
    font.setPointSizeF(browserOf(view)->document()->defaultFont().pointSizeF() *
                       0.85);
    for(const QString &line : lines)
      QVERIFY(QFontMetrics(font).horizontalAdvance(line) <=
              browserOf(view)->viewport()->width());
  }

  // Find looks in the footnotes too. They are not in the page while their
  // bar is closed, so a match in one opens it.
  void findOpensTheFootnotesForAMatchInOne() {
    DocumentView *view = open("Tea came first.[^tea]\n\n"
                              "[^tea]: A note on *Assam*.\n");
    view->showFindBar();
    auto *field = view->findChild<QLineEdit *>();
    QVERIFY(field);
    // A match in the text alone leaves the bar as it is.
    field->setText(QStringLiteral("came"));
    QTRY_COMPARE(litUp(view), QStringLiteral("came"));
    QVERIFY(!view->footnotesExpanded());
    field->setText(QStringLiteral("assam"));
    QTRY_VERIFY(view->footnotesExpanded());
    QTRY_COMPARE(litUp(view), QStringLiteral("Assam"));
    // The reader can close it again, with the search as it is.
    view->setFootnotesExpanded(false);
    QTest::qWait(300);
    QVERIFY(!view->footnotesExpanded());
    QCOMPARE(litUp(view), QString());
    // And no match anywhere leaves it closed.
    field->setText(QStringLiteral("coffee"));
    QTest::qWait(300);
    QVERIFY(!view->footnotesExpanded());
  }

  void theFootnotesBarFollowsItsPreference() {
    QSettings().setValue(QStringLiteral("footnotes/expandByDefault"), true);
    DocumentView *view = open(withFootnotes());
    QVERIFY(view->footnotesExpanded());
    QVERIFY(browserOf(view)->toPlainText().contains(
        QLatin1String("A note on tea.")));
  }

  void thePropertiesPanelFollowsThePreferences() {
    QSettings().setValue(QStringLiteral("properties/expandByDefault"), true);
    DocumentView *open1 = open(withFrontMatter("text\n"));
    QVERIFY(browserOf(open1)->toPlainText().contains(QLatin1String("Harbour")));
    QSettings().setValue(QStringLiteral("properties/showByDefault"), false);
    DocumentView *hidden = open(withFrontMatter("text\n"));
    QVERIFY(!hidden->propertiesVisible());
    QCOMPARE(browserOf(hidden)->toPlainText().trimmed(),
             QStringLiteral("text"));
  }

  // The metadata itself must not be taken for a heading.
  void frontMatterIsNotAHeading() {
    DocumentView *view = open(withFrontMatter("# Title\n\n## Part\n"));
    QCOMPARE(view->headings().size(), 2);
    QCOMPARE(view->headings()[0].text, QStringLiteral("Title"));
  }

  // The panel scrolls away with the page, so the outline has a row to get back
  // to it: first, highlighted while it's where the reader is, and only there
  // while the panel is.
  void theOutlineLeadsBackToTheProperties() {
    DocumentView *view =
        open(withFrontMatter("## Opening\n\n" + longDocument()));
    view->setOutlineVisible(true);
    QTest::qWait(60);
    QTreeWidget *tree = outlineTreeOf(view);
    QTreeWidgetItem *row = tree->topLevelItem(0);
    QCOMPARE(row->text(0), QStringLiteral("Properties"));
    QCOMPARE(row->childCount(), 0);
    QCOMPARE(tree->topLevelItem(1)->text(0), QStringLiteral("Opening"));
    QCOMPARE(tree->currentItem(), row);

    view->scrollToHeading(QStringLiteral("section-6"));
    QTest::qWait(60);
    QVERIFY(tree->currentItem() != row);
    tree->scrollToItem(row);
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier,
                      tree->visualItemRect(row).center());
    QCOMPARE(vbarOf(view)->value(), 0);
    QCOMPARE(tree->currentItem(), row);

    view->setPropertiesVisible(false);
    QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("Opening"));
    view->setPropertiesVisible(true);
    QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("Properties"));
  }

  // The panel is above the text, so changing it must not move a reader who is
  // further down the page.
  void changingThePropertiesKeepsTheReadersPlace_data() {
    QTest::addColumn<QByteArray>("opening");
    QTest::newRow("text first") << QByteArray("Opening words.\n\n");
    // Qt puts empty blocks of its own around tables at the start of a page.
    QTest::newRow("code first") << QByteArray("```\ncode\n```\n\n");
  }
  void changingThePropertiesKeepsTheReadersPlace() {
    QFETCH(QByteArray, opening);
    DocumentView *view = open(withFrontMatter(opening + longDocument()));
    view->scrollToHeading(QStringLiteral("section-6"));
    QTest::qWait(50);
    const QString top = topBlockText(view);
    QVERIFY(!top.isEmpty());
    view->setPropertiesExpanded(true);
    QTest::qWait(400);
    QCOMPARE(topBlockText(view), top);
    view->setPropertiesVisible(false);
    QTest::qWait(400);
    QCOMPARE(topBlockText(view), top);
    view->setPropertiesVisible(true);
    QTest::qWait(400);
    QCOMPARE(topBlockText(view), top);
  }

  void changingThePropertiesKeepsTheZoom() {
    DocumentView *view = open(withFrontMatter("# Title\n\nbody\n"));
    view->zoomIn();
    const int percent = view->zoomPercent();
    const qreal heading = headingPointSize(browserOf(view)->document(), 1);
    view->setPropertiesExpanded(true);
    QCOMPARE(view->zoomPercent(), percent);
    QCOMPARE(headingPointSize(browserOf(view)->document(), 1), heading);
  }

  // An open search keeps finding the right text after the page has shifted.
  void changingThePropertiesRefreshesAnOpenSearch() {
    DocumentView *view = open(withFrontMatter("body\n"));
    view->showFindBar();
    findInputOf(view)->setText(QStringLiteral("Harbour"));
    QCOMPARE(view->propertiesExpanded(), false);
    const QString none = findReadoutOf(view);
    view->setPropertiesExpanded(true);
    QVERIFY(findReadoutOf(view) != none);
    QCOMPARE(browserOf(view)->extraSelections().size(), 1);
    QCOMPARE(browserOf(view)->extraSelections().at(0).cursor.selectedText(),
             QStringLiteral("Harbour"));
  }

  // ...but doesn't drag the reader back to a match they scrolled away from.
  void anOpenSearchDoesNotMoveTheReaderWhenThePropertiesChange() {
    DocumentView *view = open(withFrontMatter(longDocument()));
    view->showFindBar();
    findInputOf(view)->setText(QStringLiteral("Paragraph 2.1"));
    view->scrollToHeading(QStringLiteral("section-8"));
    QTest::qWait(50);
    const QString top = topBlockText(view);
    view->setPropertiesVisible(false);
    QTest::qWait(50);
    QCOMPARE(topBlockText(view), top);
    view->setPropertiesVisible(true);
    view->setPropertiesExpanded(true);
    QTest::qWait(50);
    QCOMPARE(topBlockText(view), top);
  }

  // Front matter can come and go as the file is edited.
  void hotReloadUpdatesTheProperties() {
    DocumentView *view = open("text\n");
    QSignalSpy changed(view, &DocumentView::propertiesChanged);
    writeFile(dir(), QStringLiteral("doc.md"), withFrontMatter("text\n"));
    QTRY_VERIFY(view->hasProperties());
    QVERIFY(changed.count() >= 1);
    QVERIFY(browserOf(view)->toPlainText().contains(
        QLatin1String("Properties (2)")));
    writeFile(dir(), QStringLiteral("doc.md"), "text\n");
    QTRY_VERIFY(!view->hasProperties());
    QCOMPARE(browserOf(view)->toPlainText().trimmed(), QStringLiteral("text"));
  }

  // === Hot reload =========================================================

  void anExternalEditReRendersInPlace() {
    DocumentView *view = open("# Before\n\nold body\n");
    QVERIFY(view->isWatching());
    QSignalSpy headings(view, &DocumentView::headingsChanged);
    QTest::qWait(30);
    writeFile(dir(), QStringLiteral("doc.md"),
              "# After\n\n## More\n\nnew body\n");
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(view)->toPlainText().contains(QStringLiteral("new body")),
        3000);
    QCOMPARE(view->headings().size(), 2);
    QCOMPARE(view->headings()[0].text, QStringLiteral("After"));
    QVERIFY(headings.count() >= 1);
    QCOMPARE(outlineTreeOf(view)->topLevelItem(0)->text(0),
             QStringLiteral("After"));
  }

  // Most editors save by writing a new file and renaming it over the old
  // one; the watch has to survive that, save after save.
  void atomicSavesKeepReloading() {
    DocumentView *view = open("# v0\n");
    const QString path = view->filePath();
    for(int i = 1; i <= 3; ++i) {
      QTest::qWait(150);
      const QString tmp = writeFile(dir(), QStringLiteral("doc.md.tmp"),
                                    "# v" + QByteArray::number(i) + "\n");
#ifdef Q_OS_WIN
      QFile::remove(path);
#endif
      QVERIFY(QFile::rename(tmp, path) ||
              (QFile::remove(path) && QFile::rename(tmp, path)));
      QTRY_VERIFY2_WITH_TIMEOUT(
          browserOf(view)->toPlainText().contains(QStringLiteral("v%1").arg(i)),
          qPrintable(QStringLiteral("save %1 was not picked up").arg(i)), 3000);
    }
  }

  // Some editors delete the file and write a fresh one. The gap can outlast
  // the reload debounce; the document should still catch the new content.
  void aDeleteThenRecreateIsPickedUp() {
    DocumentView *view = open("# first\n");
    const QString path = view->filePath();
    auto *watcher = view->findChild<QFileSystemWatcher *>();
    QVERIFY(watcher);
    QTRY_VERIFY(watcher->files().contains(path));

    // Wait for the deletion to be *noticed* (the watch on the old file is
    // gone), then for the debounced reload to have run against the missing
    // file. Only then is the fresh file written, so the order of events is
    // the same on every run.
    QVERIFY(QFile::remove(path));
    QTRY_VERIFY_WITH_TIMEOUT(watcher->files().isEmpty(), 3000);
    QTest::qWait(400);  // well past the 120 ms reload debounce
    writeFile(dir(), QStringLiteral("doc.md"), "# second\n");

    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(view)->toPlainText().contains(QStringLiteral("second")),
        1500);

    // ...and the watch is back on the file itself, so later saves still land.
    QTRY_VERIFY(watcher->files().contains(path));
    QTest::qWait(150);
    writeFile(dir(), QStringLiteral("doc.md"), "# third\n");
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(view)->toPlainText().contains(QStringLiteral("third")), 1500);
  }

  // A file that is still there but can't be read (permissions changed, or
  // another program has it locked) must not be re-read forever: a few quick
  // retries, then wait for the next real change.
  void anUnreadableFileIsNotRetriedForever() {
#ifdef Q_OS_WIN
    QSKIP("removing read permission from a file's owner needs ACLs on Windows");
#else
    DocumentView *view = open("# first\n");
    const QString path = view->filePath();
    auto *watcher = view->findChild<QFileSystemWatcher *>();
    QVERIFY(watcher);
    QTRY_VERIFY(watcher->files().contains(path));

    // The reload debounce is the view's own 120 ms single-shot timer; it is
    // "pending" whenever a reload (or a retry) is queued.
    auto reloadPending = [&] {
      return std::ranges::any_of(
          view->findChildren<QTimer *>(), [&](const QTimer *t) {
            return t->parent() == view && t->isSingleShot() && t->isActive() &&
                   t->interval() == 120;
          });
    };

    QVERIFY(QFile::setPermissions(path, QFileDevice::Permissions()));
    if(QFile(path).open(QIODevice::ReadOnly))
      QSKIP("this user can read the file regardless of its permissions");
    // Removing the permissions is itself a change, so a reload is attempted
    // and fails. Poll the timer for long enough that an endless 120 ms retry
    // would be caught: it has to go quiet and STAY quiet.
    QTRY_VERIFY_WITH_TIMEOUT(reloadPending(), 2000);
    QTRY_VERIFY_WITH_TIMEOUT(!reloadPending(), 3000);
    for(int i = 0; i < 10; ++i) {
      QTest::qWait(60);
      QVERIFY2(!reloadPending(), "still retrying an unreadable file");
    }
    QVERIFY(browserOf(view)->toPlainText().contains(QStringLiteral("first")));

    // Readable again and changed: the document catches up.
    QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner |
                                            QFileDevice::WriteOwner));
    writeFile(dir(), QStringLiteral("doc.md"), "# readable again\n");
    QTRY_VERIFY_WITH_TIMEOUT(browserOf(view)->toPlainText().contains(
                                 QStringLiteral("readable again")),
                             3000);
#endif
  }

  // Reload pressed just after the file was deleted: it fails, but the document
  // still picks the file up once it is back.
  void aFailedReloadKeepsWatching() {
    DocumentView *view = open("# v0\n");
    const QString path = view->filePath();
    QVERIFY(QFile::remove(path));
    QTest::qWait(40);  // the deletion is noticed, its reload not yet run
    bool warned = false;
    QTimer::singleShot(20, view, [&] {
      if(auto *box =
             qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
        warned = true;
        box->reject();
      }
    });
    view->reload();
    QVERIFY(warned);
    QTest::qWait(300);
    writeFile(dir(), QFileInfo(path).fileName(), "# back\n");
    QTRY_VERIFY(browserOf(view)->toPlainText().contains(QLatin1String("back")));
  }

  void watchingCanBeSwitchedOffAndBackOn() {
    DocumentView *view = open("# one\n");
    view->setWatching(false);
    QVERIFY(!view->isWatching());
    QTest::qWait(50);
    writeFile(dir(), QStringLiteral("doc.md"), "# two\n");
    QTest::qWait(600);
    QVERIFY2(browserOf(view)->toPlainText().contains(QStringLiteral("one")),
             "an unwatched document must not reload");

    view->setWatching(true);
    QVERIFY(view->isWatching());
    QTest::qWait(50);
    writeFile(dir(), QStringLiteral("doc.md"), "# three\n");
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(view)->toPlainText().contains(QStringLiteral("three")), 3000);
  }

  // Switching watch off cancels a reload that is already queued.
  // A program that never pauses between writes still shows as it goes along,
  // not only once it stops.
  void aFileBeingWrittenAllTheTimeKeepsUpdating() {
    DocumentView *view = open("# Start\n");
    QTest::qWait(50);
    int updates = 0;
    // Ends the connection with this test, as the variable it writes to ends.
    const QObject scope;
    connect(view, &DocumentView::headingsChanged, &scope, [&] {
      ++updates;
    });
    int writes = 0;
    QElapsedTimer clock;
    clock.start();
    while(clock.elapsed() < 3000) {
      writeFile(dir(), QStringLiteral("doc.md"),
                "# Write " + QByteArray::number(++writes) + "\n");
      QTest::qWait(50);
    }
    // Every quarter second would be 12; leave room for a busy machine. On macOS
    // Qt asks the system to hold changes back for half a second at a time.
#ifdef Q_OS_MACOS
    constexpr int atLeast = 2;
#else
    constexpr int atLeast = 5;
#endif
    QVERIFY2(updates >= atLeast, qPrintable(QString::number(updates)));
    QTRY_VERIFY_WITH_TIMEOUT(browserOf(view)->toPlainText().contains(
                                 QStringLiteral("Write %1").arg(writes)),
                             3000);
  }

  // Many programs empty a file before writing it again. Reading it in between
  // must not blank the page.
  void aFileCaughtEmptyMidSaveDoesNotBlankThePage() {
    DocumentView *view = open("# Start\n");
    QTest::qWait(50);
    bool blank = false;
    // Ends the connection with this test, as the variable it writes to ends.
    const QObject scope;
    connect(view, &DocumentView::headingsChanged, &scope, [&] {
      blank |= browserOf(view)->toPlainText().trimmed().isEmpty();
    });
    for(int i = 0; i < 4; ++i) {
      writeFile(dir(), QStringLiteral("doc.md"), "");
      QTest::qWait(200);
      const QByteArray text = "Save " + QByteArray::number(i);
      writeFile(dir(), QStringLiteral("doc.md"), "# " + text + "\n");
      QTRY_VERIFY_WITH_TIMEOUT(
          browserOf(view)->toPlainText().contains(QString::fromLatin1(text)),
          3000);
    }
    QVERIFY(!blank);
    // Left empty, it does show as empty.
    writeFile(dir(), QStringLiteral("doc.md"), "");
    QTRY_VERIFY_WITH_TIMEOUT(browserOf(view)->toPlainText().trimmed().isEmpty(),
                             3000);
  }

  // Each redraw makes a new document; the one it replaces must go, or a file
  // that keeps changing fills up the memory.
  void replacedPagesAreNotKept() {
    DocumentView *view = open("# Start\n");
    QList<QPointer<QTextDocument>> pages;
    for(int i = 0; i < 5; ++i) {
      pages << browserOf(view)->document();
      reloadWith(view, "# Page " + QByteArray::number(i) + "\n", false);
      if(QTest::currentTestFailed()) return;
    }
    pages << browserOf(view)->document();
    view->refresh();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    for(const QPointer<QTextDocument> &page : std::as_const(pages))
      QVERIFY(page.isNull());
    QCOMPARE(view->findChildren<QTextDocument *>().size(), 1);
  }

  // The page can change under a drag that started on the one before.
  void aReloadInTheMiddleOfADragIsHarmless_data() {
    QTest::addColumn<int>("clicks");
    QTest::newRow("by letter") << 1;
    QTest::newRow("by word") << 2;
    QTest::newRow("by paragraph") << 3;
  }

  void aReloadInTheMiddleOfADragIsHarmless() {
    QFETCH(int, clicks);
    DocumentView *view = open("alpha bravo charlie delta\n\necho foxtrot\n");
    QTextBrowser *b = browserOf(view);
    QWidget *vp = b->viewport();
    const auto at = [b](int position) {
      QTextCursor c(b->document());
      c.setPosition(position);
      return b->cursorRect(c).center() + QPoint(2, 0);
    };
    const QPoint from = at(8);
    if(clicks > 1) QTest::mouseDClick(vp, Qt::LeftButton, {}, from);
    const auto send = [vp](QEvent::Type type, const QPoint &pos) {
      QMouseEvent e(type, QPointF(pos), QPointF(vp->mapToGlobal(pos)),
                    type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                    type == QEvent::MouseButtonRelease ? Qt::NoButton
                                                       : Qt::LeftButton,
                    Qt::NoModifier);
      QApplication::sendEvent(vp, &e);
    };
    // A double click ends with its second press still held.
    send(clicks == 2 ? QEvent::MouseButtonDblClick : QEvent::MouseButtonPress,
         from);
    send(QEvent::MouseMove, at(14));
    reloadWith(view, "alpha bravo charlie delta\n\necho foxtrot golf\n", false);
    if(QTest::currentTestFailed()) return;
    for(int position : {15, 8, 9, 2, 20, 30}) {
      send(QEvent::MouseMove, at(position));
      QCOMPARE(b->textCursor().document(), b->document());
    }
    send(QEvent::MouseButtonRelease, at(20));
    b->copy();

    // The next selection works as ever.
    QTest::qWait(QApplication::doubleClickInterval() + 50);
    QTest::mouseDClick(vp, Qt::LeftButton, {}, at(8));
    QCOMPARE(b->textCursor().selectedText(), QStringLiteral("bravo"));
  }

  // A small change is made to the page where it is, and gives what opening the
  // file again would.
  void aSmallChangeUpdatesThePageInPlace_data() {
    QTest::addColumn<int>("zoom");
    QTest::addColumn<QByteArray>("replace");
    QTest::addColumn<QByteArray>("by");
    const QByteArray line = "Paragraph 5.4";
    QTest::newRow("text") << 0 << line << QByteArray("New *text* here");
    QTest::newRow("a heading") << 0 << line << QByteArray("### New\n\n" + line);
    QTest::newRow("the first code block")
        << 0 << line << QByteArray("```cpp\n\tint x;\n```\n\n" + line);
    QTest::newRow("zoomed in") << 360 << line << QByteArray("### New\n\nText");
    QTest::newRow("a property")
        << 0 << QByteArray("first") << QByteArray("second");
  }

  void aSmallChangeUpdatesThePageInPlace() {
    QFETCH(int, zoom);
    QFETCH(QByteArray, replace);
    QFETCH(QByteArray, by);
    const QByteArray before =
        "---\ntitle: first\n---\n\n" + longDocument(10, 8);
    QByteArray after = before;
    after.replace(after.indexOf(replace), replace.size(), by);
    QVERIFY(after != before);

    DocumentView *view = open(before);
    if(zoom) wheel(view, zoom, Qt::ControlModifier);
    const QTextDocument *page = browserOf(view)->document();
    reloadWith(view, after, false);
    if(QTest::currentTestFailed()) return;
    QCOMPARE(browserOf(view)->document(), page);

    DocumentView *fresh = open(after);
    if(zoom) wheel(fresh, zoom, Qt::ControlModifier);
    QTest::qWait(50);
    QCOMPARE(browserOf(view)->toHtml(), browserOf(fresh)->toHtml());
    QCOMPARE(browserOf(view)->document()->size(),
             browserOf(fresh)->document()->size());
    QCOMPARE(
        browserOf(view)->document()->defaultTextOption().tabStopDistance(),
        browserOf(fresh)->document()->defaultTextOption().tabStopDistance());
  }

  // A page with footnotes edited while it is open is what it would be
  // opened new: a note reworded, one added, the last one taken away, with
  // the bar closed or open.
  void anEditedPageKeepsUpWithItsFootnotes_data() {
    QTest::addColumn<bool>("expanded");
    QTest::addColumn<QByteArray>("replace");
    QTest::addColumn<QByteArray>("by");
    for(const bool expanded : {false, true}) {
      const QByteArray state = expanded ? " (open)" : " (closed)";
      QTest::newRow("a note reworded" + state)
          << expanded << QByteArray("A note on tea.")
          << QByteArray("Another thing about *tea*.");
      QTest::newRow("a note added" + state)
          << expanded << QByteArray("Paragraph 2.2")
          << QByteArray("Paragraph 2.2[^new]\n\n[^new]: A new note.");
      QTest::newRow("the only note taken away" + state)
          << expanded << QByteArray("first.[^tea]") << QByteArray("first.");
      QTest::newRow("text over the notes" + state)
          << expanded << QByteArray("Paragraph 3.1")
          << QByteArray("New text here");
    }
  }

  void anEditedPageKeepsUpWithItsFootnotes() {
    QFETCH(bool, expanded);
    QFETCH(QByteArray, replace);
    QFETCH(QByteArray, by);
    const QByteArray before = "Tea came first.[^tea]\n\n" + longDocument(6, 4) +
                              "\n[^tea]: A note on tea.\n";
    QByteArray after = before;
    after.replace(after.indexOf(replace), replace.size(), by);
    QVERIFY(after != before);

    DocumentView *view = open(before);
    view->setFootnotesExpanded(expanded);
    reloadWith(view, after, false);
    if(QTest::currentTestFailed()) return;
    QCOMPARE(view->footnotesExpanded(), expanded);

    DocumentView *fresh = open(after);
    fresh->setFootnotesExpanded(expanded);
    QTest::qWait(50);
    QCOMPARE(browserOf(view)->toPlainText(), browserOf(fresh)->toPlainText());
    QCOMPARE(browserOf(view)->toHtml(), browserOf(fresh)->toHtml());
    QCOMPARE(view->hasFootnotes(), fresh->hasFootnotes());
    QTRY_COMPARE(view->documentCount(), fresh->documentCount());
  }

  // An image drawn again under the same name shows, whatever else changed and
  // however the page asks for it.
  void aChangedImageShowsAfterAReload_data() {
    QTest::addColumn<QByteArray>("image");
    QTest::addColumn<bool>("textToo");
    const auto images = std::to_array<std::pair<const char *, QByteArray>>({
        {"markdown", "![chart](my%20chart.png)"},
        {"double quotes", "<img src=\"my chart.png\">"},
        {"single quotes", "<img src='my chart.png'>"},
        {"no quotes", "<img alt=x src=my%20chart.png>"},
        {"in a table", "| a |\n| - |\n| ![chart](my%20chart.png) |"},
    });
    for(const auto &[name, image] : images) {
      QTest::addRow("%s", name) << image << false;
      QTest::addRow("%s, and the text elsewhere", name) << image << true;
    }
  }

  void aChangedImageShowsAfterAReload() {
    QFETCH(QByteArray, image);
    QFETCH(bool, textToo);
    const QString picture = dir() + QStringLiteral("/my chart.png");
    const auto draw = [&](int size) {
      QImage drawn(size, size, QImage::Format_RGB32);
      drawn.fill(Qt::red);
      QVERIFY(drawn.save(picture));
    };
    draw(20);
    // Well away from where the text changes.
    const QByteArray text = image + "\n\n" + longDocument(6, 6);
    DocumentView *view = open(text);
    QTest::qWait(50);
    const qreal before = browserOf(view)->document()->size().height();
    draw(220);
    reloadWith(view, text + (textToo ? "\nMore.\n" : ""), false);
    if(QTest::currentTestFailed()) return;
    QVERIFY(browserOf(view)->document()->size().height() > before + 180);
  }

  // A picture in a footnote is first on the page when its bar is opened.
  // Drawn again after that, it shows after a reload like any other.
  void aChangedImageInAFootnoteShowsAfterAReload() {
    const QString picture = dir() + QStringLiteral("/chart.png");
    const auto draw = [&](int size) {
      QImage drawn(size, size, QImage::Format_RGB32);
      drawn.fill(Qt::red);
      QVERIFY(drawn.save(picture));
    };
    draw(20);
    const QByteArray text = "Tea.[^tea]\n\n" + longDocument(6, 6) +
                            "\n[^tea]: A chart: ![chart](chart.png)\n";
    DocumentView *view = open(text);
    view->setFootnotesExpanded(true);
    QTest::qWait(50);
    const qreal before = browserOf(view)->document()->size().height();
    draw(220);
    reloadWith(view, text, false);
    if(QTest::currentTestFailed()) return;
    QVERIFY(view->footnotesExpanded());
    QVERIFY(browserOf(view)->document()->size().height() > before + 180);
  }

  // Taken off the page, drawn again, and put back.
  void anImageThatComesBackIsTheNewOne() {
    const QString picture = dir() + QStringLiteral("/chart.png");
    const auto draw = [&](int size) {
      QImage drawn(size, size, QImage::Format_RGB32);
      drawn.fill(Qt::red);
      QVERIFY(drawn.save(picture));
    };
    draw(20);
    const QByteArray text = longDocument(6, 6);
    const QByteArray with = text + "\n![chart](chart.png)\n";
    DocumentView *view = open(with);
    QTest::qWait(50);
    const qreal before = browserOf(view)->document()->size().height();
    reloadWith(view, text, false);
    draw(220);
    reloadWith(view, with, false);
    if(QTest::currentTestFailed()) return;
    QVERIFY(browserOf(view)->document()->size().height() > before + 180);
  }

  // Right-click `text` and choose Copy Link Location. What that copied, or a
  // note of why it couldn't be chosen.
  QString copyLinkAt(DocumentView *view, const QString &text) {
    QTextBrowser *b = browserOf(view);
    QTextCursor mid(b->document());
    mid.setPosition(positionOf(view, text) + static_cast<int>(text.size()) / 2);
    QString copied = QStringLiteral("<no menu>");
    QTimer::singleShot(100, this, [&copied] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if(!menu) return;
      copied = QStringLiteral("<not in the menu>");
      for(QAction *a : menu->actions()) {
        if(a->text().remove(u'&') != QLatin1String("Copy Link Location"))
          continue;
        copied = QStringLiteral("<greyed out>");
        if(!a->isEnabled()) break;
        QGuiApplication::clipboard()->clear();
        a->trigger();
        copied = QGuiApplication::clipboard()->text();
      }
      menu->close();
    });
    emit b->customContextMenuRequested(b->cursorRect(mid).center());
    return copied;
  }

  // The menu for a link is the menu for the link under the pointer, however
  // far the page has been scrolled.
  void theMenuForALinkIsForThatLinkOnAScrolledPage() {
    DocumentView *view =
        open("[first link](https://example.com/first)\n\n" +
             longDocument(12, 8) + "\n[last link](https://example.com/last)\n");
    QCOMPARE(copyLinkAt(view, QStringLiteral("first link")),
             QStringLiteral("https://example.com/first"));
    vbarOf(view)->setValue(vbarOf(view)->maximum());
    QVERIFY(vbarOf(view)->value() > 500);
    QCOMPARE(copyLinkAt(view, QStringLiteral("last link")),
             QStringLiteral("https://example.com/last"));
  }

  // --- A link's tooltip: where it goes (#213) ----------------------------

  // The middle of <text> in the page, as a point in the viewport.
  static QPoint middleOf(DocumentView *view, const QString &text) {
    QTextCursor mid(browserOf(view)->document());
    mid.setPosition(positionOf(view, text) + static_cast<int>(text.size()) / 2);
    const QRect before = browserOf(view)->cursorRect(mid);
    // Inside the letter there, and not on its edge: a point on the edge of
    // a single small letter, a footnote's number, is on it with one font
    // and beside it with another.
    mid.movePosition(QTextCursor::NextCharacter);
    const QRect after = browserOf(view)->cursorRect(mid);
    return after.top() == before.top() && after.left() > before.left()
               ? QPoint((before.left() + after.left()) / 2, before.center().y())
               : before.center();
  }

  // What the tooltip at <text> says, as plain text, a line to a line.
  static QString tipAt(DocumentView *view, const QString &text) {
    return QTextDocumentFragment::fromHtml(
               view->linkToolTip(middleOf(view, text)))
        .toPlainText();
  }

  // <text> as a tooltip has it after an icon, where the icon font is there.
  // The icon is a picture, which as plain text is the character that stands
  // for one.
  static QString marked(const QString &text) {
    return Codicon::family().isEmpty()
               ? text
               : QString(QChar::ObjectReplacementCharacter) + QLatin1Char(' ') +
                     text;
  }
  // An address, as the tooltip of a link that leaves mdv has it.
  static QString outside(const QString &address) { return marked(address); }

  void aLinksToolTipSaysWhereItGoes() {
    DocumentView *view = open("# Install it\n\n"
                              "[the site](https://example.com/guide)\n\n"
                              "[mail](mailto:someone@example.com)\n\n"
                              "[above](#install-it)\n\n"
                              "[nowhere](#no-such-place)\n\n"
                              "[beside](other.md)\n\n"
                              "[up and down](../a/./b/other.md#part)\n\n"
                              "plain words\n");
    QCOMPARE(tipAt(view, QStringLiteral("the site")),
             outside(QStringLiteral("https://example.com/guide")));
    QCOMPARE(tipAt(view, QStringLiteral("mail")),
             outside(QStringLiteral("mailto:someone@example.com")));
    // A place on the page is the heading there, after an icon of its own.
    QCOMPARE(tipAt(view, QStringLiteral("above")),
             marked(QStringLiteral("Install it")));
    // A place that isn't there is its name, struck through, after the same
    // icon, which is not struck through.
    QCOMPARE(tipAt(view, QStringLiteral("nowhere")),
             marked(QStringLiteral("#no-such-place")));
    const QString broken =
        view->linkToolTip(middleOf(view, QStringLiteral("nowhere")));
    QVERIFY(broken.contains(QLatin1String("<s>#no-such-place</s>")));
    QVERIFY(broken.indexOf(QLatin1String("<img ")) <
            broken.indexOf(QLatin1String("<s>")));
    QVERIFY(!view->linkToolTip(middleOf(view, QStringLiteral("above")))
                 .contains(QLatin1String("<s>")));
    // A file is its whole path, worked out, as a click opens it.
    const QDir folder = QFileInfo(view->filePath()).absoluteDir();
    QCOMPARE(tipAt(view, QStringLiteral("beside")),
             marked(QDir::toNativeSeparators(
                 folder.filePath(QStringLiteral("other.md")))));
    QSignalSpy files(view, &DocumentView::openFileRequested);
    emit browserOf(view)->anchorClicked(
        QUrl(QStringLiteral("../a/./b/other.md#part")));
    QCOMPARE(files.size(), 1);
    QCOMPARE(tipAt(view, QStringLiteral("up and down")),
             marked(QDir::toNativeSeparators(files.at(0).at(0).toString())));
    // A link that leaves mdv, one to a place on the page and one to a file
    // each have an icon, and no two the same. A place that isn't there has
    // the one a place has.
    const auto picture = [&](const QString &text) {
      const QString tip = view->linkToolTip(middleOf(view, text));
      const qsizetype at = tip.indexOf(QLatin1String("<img "));
      return at < 0 ? QString() : tip.mid(at, tip.indexOf(u'>', at) - at);
    };
    QCOMPARE(picture(QStringLiteral("the site")).isEmpty(),
             Codicon::family().isEmpty());
    QCOMPARE(picture(QStringLiteral("above")).isEmpty(),
             Codicon::family().isEmpty());
    if(!Codicon::family().isEmpty())
      QVERIFY(picture(QStringLiteral("the site")) !=
              picture(QStringLiteral("above")));
    if(!Codicon::family().isEmpty()) {
      QVERIFY(picture(QStringLiteral("beside")) !=
              picture(QStringLiteral("the site")));
      QVERIFY(picture(QStringLiteral("beside")) !=
              picture(QStringLiteral("above")));
    }
    QCOMPARE(picture(QStringLiteral("beside")),
             picture(QStringLiteral("up and down")));
    QCOMPARE(picture(QStringLiteral("nowhere")),
             picture(QStringLiteral("above")));
    // Nothing where there is no link.
    QVERIFY(view->linkToolTip(middleOf(view, QStringLiteral("plain words")))
                .isEmpty());
  }

  // A file on another machine is marked as a web address is: reading it
  // calls on that machine.
  void aToolTipMarksAFileOnAnotherMachine() {
    DocumentView *view =
        open("[two slashes](//server/share/notes.md)\n\n"
             "[an address](file://server/share/notes.md)\n\n"
             "[backslashes](\\\\\\\\server\\\\share\\\\notes.md)\n\n"
             "[this machine](file:///etc/notes.md)\n");
    const QString there = outside(
        QDir::toNativeSeparators(QStringLiteral("//server/share/notes.md")));
    QCOMPARE(tipAt(view, QStringLiteral("two slashes")), there);
    QCOMPARE(tipAt(view, QStringLiteral("an address")), there);
    QCOMPARE(tipAt(view, QStringLiteral("backslashes")), there);
    // One on this machine has a mark, and it is another.
    QCOMPARE(tipAt(view, QStringLiteral("this machine")),
             marked(QDir::toNativeSeparators(QStringLiteral("/etc/notes.md"))));
    const auto picture = [&](const QString &text) {
      const QString tip = view->linkToolTip(middleOf(view, text));
      const qsizetype at = tip.indexOf(QLatin1String("<img "));
      return at < 0 ? QString() : tip.mid(at, tip.indexOf(u'>', at) - at);
    };
    if(!Codicon::family().isEmpty())
      QVERIFY(picture(QStringLiteral("this machine")) !=
              picture(QStringLiteral("two slashes")));
    QCOMPARE(picture(QStringLiteral("an address")),
             picture(QStringLiteral("two slashes")));
  }

  // The link's text is its author's. The tooltip is the address.
  void aToolTipShowsAnAddressThatIsNotWhatItLooksLike() {
    DocumentView *view =
        open("[https://example.com/sign-in](https://example.net/sign-in)\n\n"
             "[before the at](https://example.com@example.net/verify)\n\n"
             "[borrowed](https://ex\xD0\xB0mple.com/)\n\n"
             "[its own script](https://b\xC3\xBC"
             "cher.example/)\n");
    QCOMPARE(tipAt(view, QStringLiteral("https://example.com/sign-in")),
             outside(QStringLiteral("https://example.net/sign-in")));
    QCOMPARE(tipAt(view, QStringLiteral("before the at")),
             outside(QStringLiteral("https://example.net/verify")));
    QCOMPARE(tipAt(view, QStringLiteral("borrowed")),
             outside(QStringLiteral("https://xn--exmple-4nf.com/")));
    QCOMPARE(tipAt(view, QStringLiteral("its own script")),
             outside(QString::fromUtf8("https://b\xC3\xBC"
                                       "cher.example/")));
  }

  // What the author says of a link goes first, and where it goes under
  // that, always: a title is never there in the address's place.
  void aLinksOwnTitleGoesOverItsAddress() {
    DocumentView *view = open(
        "[titled](https://example.net/ \"https://example.com/ is safe\")\n");
    QCOMPARE(tipAt(view, QStringLiteral("titled")),
             QStringLiteral("https://example.com/ is safe\n") +
                 outside(QStringLiteral("https://example.net/")));
    // The title is in italics and the address is not, so that an address
    // written in a title can't be taken for the one the link goes to.
    const QString tip =
        view->linkToolTip(middleOf(view, QStringLiteral("titled")));
    QVERIFY2(tip.contains(QLatin1String("<i>https://example.com/ is safe</i>")),
             qPrintable(tip));
    QCOMPARE(tip.count(QLatin1String("<i>")), 1);
    QVERIFY(tip.indexOf(QLatin1String("</i>")) <
            tip.indexOf(QLatin1String("https://example.net/")));
  }

  void aLongAddressInAToolTipKeepsItsHost() {
    const QByteArray address =
        "https://docs.example.com/library/guides/operating-systems/linux/"
        "fedora/workstation/installing/signal-desktop/from-the-official-"
        "repository/install-signal-desktop.html";
    DocumentView *view =
        open("[long](" + address + ")\n", QStringLiteral("doc.md"), 560, 400);
    const QString tip = tipAt(view, QStringLiteral("long"));
    QVERIFY2(tip.contains(QStringLiteral("https://docs.example.com/\u2026/")),
             qPrintable(tip));
    QVERIFY2(tip.contains(QLatin1String("install-signal-desktop.html")),
             qPrintable(tip));
    QFont font = QToolTip::font();
    font.setPointSizeF(browserOf(view)->document()->defaultFont().pointSizeF() *
                       0.85);
    QVERIFY(QFontMetrics(font).horizontalAdvance(tip) <=
            browserOf(view)->viewport()->width());
  }

  // The tooltip's text is a share of the page's, 85%, and so follows zoom:
  // it is there to be read and checked, at whatever size the reader reads.
  void aLinksToolTipIsSizedWithThePage() {
    DocumentView *view = open("[the site](https://example.com/guide)\n");
    const auto size = [&] {
      const QString tip =
          view->linkToolTip(middleOf(view, QStringLiteral("the site")));
      const qsizetype at = tip.indexOf(QLatin1String("font-size:"));
      return at < 0 ? QString()
                    : tip.mid(at + 10,
                              tip.indexOf(QLatin1String("pt"), at) - at - 10);
    };
    const qreal page = browserOf(view)->document()->defaultFont().pointSizeF();
    QCOMPARE(size(), QString::number(page * 0.85, 'f', 1));
    for(int i = 0; i < 6; ++i) view->zoomIn();
    QCOMPARE(browserOf(view)->document()->defaultFont().pointSizeF(), page + 6);
    QCOMPARE(size(), QString::number((page + 6) * 0.85, 'f', 1));
  }

  // On a scrolled page the tooltip is of the link under the pointer, title
  // and all.
  void aToolTipIsForTheLinkUnderThePointerOnAScrolledPage() {
    DocumentView *view =
        open("[first link](https://example.com/first \"one\")\n\n" +
             longDocument(12, 8) +
             "\n[last link](https://example.com/last \"two\")\n");
    QCOMPARE(tipAt(view, QStringLiteral("first link")),
             QStringLiteral("one\n") +
                 outside(QStringLiteral("https://example.com/first")));
    vbarOf(view)->setValue(vbarOf(view)->maximum());
    QVERIFY(vbarOf(view)->value() > 500);
    QCOMPARE(tipAt(view, QStringLiteral("last link")),
             QStringLiteral("two\n") +
                 outside(QStringLiteral("https://example.com/last")));
  }

  // The tooltip comes when the pointer rests on a link, and goes when the
  // pointer leaves the link, not a moment after.
  void aToolTipShowsOnALinkAndGoesWithThePointer() {
    DocumentView *view =
        open("[the site](https://example.com/guide)\n\nplain words\n");
    QWidget *page = browserOf(view)->viewport();
    const auto rest = [&](const QString &text) {
      const QPoint at = middleOf(view, text);
      QHelpEvent help(QEvent::ToolTip, at, page->mapToGlobal(at));
      QApplication::sendEvent(page, &help);
    };
    rest(QStringLiteral("the site"));
    QTRY_VERIFY(QToolTip::isVisible());
    QVERIFY(
        QToolTip::text().contains(QLatin1String("https://example.com/guide")));
    // Along the link it stays.
    hover(view, middleOf(view, QStringLiteral("the site")) + QPoint(3, 0));
    QVERIFY(QToolTip::isVisible());
    hover(view, middleOf(view, QStringLiteral("plain words")));
    QTRY_VERIFY(!QToolTip::isVisible());
    // Resting where there is no link shows none.
    rest(QStringLiteral("plain words"));
    QTest::qWait(50);
    QVERIFY(!QToolTip::isVisible());
  }

  // Whether the end of the page has been laid out.
  static bool isLaidOut(DocumentView *view) {
    return browserOf(view)->document()->lastBlock().layout()->lineCount() > 0;
  }

  // A document is loaded before its tab gives it a size. Laid out by then, it
  // would all have to be done again.
  void aPageIsNotLaidOutBeforeItIsShown() {
    DocumentView view;
    QVERIFY(view.loadFile(
        writeFile(dir(), QStringLiteral("doc.md"), longDocument(40, 8))));
    QVERIFY(!isLaidOut(&view));
    QTabWidget tabs;
    tabs.resize(900, 600);
    tabs.show();
    QVERIFY(QTest::qWaitForWindowExposed(&tabs));
    tabs.addTab(&view, QStringLiteral("doc"));
    QCOMPARE(outlineTreeOf(&view)->currentItem()->text(0),
             QStringLiteral("Section 1"));
    QTRY_VERIFY(isLaidOut(&view));
    view.setParent(nullptr);
  }

  // Whether this program has `path` open. On Windows that keeps others from
  // renaming a new version over it, which is how most programs save.
  static bool isHeldOpen(const QString &path, bool *known) {
    *known = true;
#ifdef Q_OS_LINUX
    const QString wanted = QFileInfo(path).canonicalFilePath();
    const QDir fds(QStringLiteral("/proc/self/fd"));
    return std::ranges::any_of(
        fds.entryList(QDir::Files | QDir::System), [&](const QString &fd) {
          return QFile::symLinkTarget(fds.filePath(fd)) == wanted;
        });
#elif defined(Q_OS_WIN)
    const QString aside = path + QStringLiteral(".aside");
    if(!QFile::rename(path, aside)) return true;
    QFile::rename(aside, path);
    return false;
#else
    *known = false;
    return false;
#endif
  }

  // The file is read and let go of before the page is drawn, on opening and
  // on each reload. The signals here are sent once the page has been drawn.
  void theFileIsNotHeldOpenWhileThePageIsDrawn() {
    const QString path =
        writeFile(dir(), QStringLiteral("held.md"), longDocument(4, 4));
    bool known = false;
    QList<bool> held;
    DocumentView view;
    connect(&view, &DocumentView::fileLoaded, &view, [&] {
      held << isHeldOpen(path, &known);
    });
    QVERIFY(view.loadFile(path));
    if(!known) QSKIP("no way to tell which files are open on this platform");
    QCOMPARE(held, QList<bool>({false}));

    connect(&view, &DocumentView::headingsChanged, &view, [&] {
      held << isHeldOpen(path, &known);
    });
    QByteArray changed = longDocument(4, 4);
    changed.replace("## Section", "## Chapter");
    writeFile(dir(), QStringLiteral("held.md"), changed);
    view.reload();
    QCOMPARE(held, QList<bool>({false, false}));
  }

  // Reloaded while another tab is in front, with the headings all changed.
  void theOutlineIsRightAfterAReloadOutOfSight() {
    DocumentView *view = open(longDocument(12, 8));
    const int end = vbarOf(view)->maximum();
    vbarOf(view)->setValue(end);
    QCOMPARE(outlineTreeOf(view)->currentItem()->text(0),
             QStringLiteral("Section 12"));
    view->hide();
    QByteArray renamed = longDocument(12, 8);
    renamed.replace("## Section", "## Chapter");
    writeFile(dir(), QStringLiteral("doc.md"), renamed);
    view->reload();
    view->show();
    QTest::qWait(60);
    QCOMPARE(vbarOf(view)->value(), end);
    QVERIFY(outlineTreeOf(view)->currentItem());
    QCOMPARE(outlineTreeOf(view)->currentItem()->text(0),
             QStringLiteral("Chapter 12"));
  }

  // A section too near the end to scroll to, picked in the outline, is still
  // the marked one on coming back to a page that was redrawn meanwhile.
  void aPickedHeadingSurvivesARedrawOutOfSight_data() {
    QTest::addColumn<QString>("change");
    for(const char *change : {"nothing", "a word", "all of it", "the font"})
      QTest::newRow(change) << QString::fromLatin1(change);
  }

  void aPickedHeadingSurvivesARedrawOutOfSight() {
    QFETCH(QString, change);
    const QByteArray end = "## Credits\n\nShort.\n\n## License\n\nShort.\n";
    DocumentView *view = open(longDocument(6, 6) + end);
    vbarOf(view)->setValue(vbarOf(view)->maximum());
    QTreeWidget *tree = outlineTreeOf(view);
    view->setOutlineVisible(true);
    QTest::qWait(20);
    const auto found = tree->findItems(QStringLiteral("Credits"),
                                       Qt::MatchExactly | Qt::MatchRecursive);
    QCOMPARE(found.size(), 1);
    tree->scrollToItem(found.first());
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, {},
                      tree->visualItemRect(found.first()).center());
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Credits"));

    view->hide();
    QByteArray text = longDocument(6, 6);
    if(change == QLatin1String("a word"))
      text.replace("Paragraph 3.3", "Paragraph three");
    if(change == QLatin1String("all of it")) text.replace("lorem", "dolor");
    if(change == QLatin1String("the font")) {
      QSettings().setValue(QStringLiteral("fonts/prose.size"), 18);
      view->refresh();
    } else {
      writeFile(dir(), QStringLiteral("doc.md"), text + end);
      view->reload();
    }
    view->show();
    QTest::qWait(60);
    QVERIFY(tree->currentItem());
    QCOMPARE(tree->currentItem()->text(0), QStringLiteral("Credits"));
  }

  // Saved again while the page is being redrawn for the save before.
  void aSaveDuringTheRedrawIsNotMissed_data() {
    QTest::addColumn<bool>("opening");
    QTest::newRow("while reloading") << false;
    QTest::newRow("while opening") << true;
  }

  void aSaveDuringTheRedrawIsNotMissed() {
    QFETCH(bool, opening);
    DocumentView *view = opening ? new DocumentView : open("# Start\n");
    const std::unique_ptr<DocumentView> owned(opening ? view : nullptr);
    QTest::qWait(50);
    connect(
        browserOf(view), &QTextEdit::textChanged, this,
        [this] {
          writeFile(dir(), QStringLiteral("doc.md"), "# The last word\n");
        },
        Qt::SingleShotConnection);
    const QString path = writeFile(dir(), QStringLiteral("doc.md"), "# Next\n");
    // Windows tells saves apart by the time they carry, in steps of up to 16
    // ms, and takes two with the same time for one.
    QTest::qWait(40);
    if(opening) QVERIFY(view->loadFile(path));
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(view)->toPlainText().contains(QLatin1String("last word")),
        3000);
  }

  void switchingWatchOffCancelsAPendingReload() {
    DocumentView *view = open("# one\n");
    QTest::qWait(50);
    writeFile(dir(), QStringLiteral("doc.md"), "# two\n");
    QTest::qWait(20);  // change seen, debounce still running
    view->setWatching(false);
    QTest::qWait(600);
    QVERIFY(browserOf(view)->toPlainText().contains(QStringLiteral("one")));
  }

  // The reader's place is kept across a reload, wherever the edit was.
  void aReloadKeepsTheReadersPlace_data() {
    QTest::addColumn<bool>("editAbove");
    QTest::newRow("edit below the viewport") << false;
    QTest::newRow("edit above the viewport") << true;
  }

  void aReloadKeepsTheReadersPlace() {
    QFETCH(bool, editAbove);
    const QByteArray original = longDocument(10, 8);
    DocumentView *view = open(original);
    view->scrollToAnchor(positionOf(view, QStringLiteral("Paragraph 5.4")));
    QTest::qWait(400);
    QVERIFY(topBlockText(view).startsWith(QStringLiteral("Paragraph 5.4")));

    const QByteArray extra =
        "An inserted paragraph that was not there before, with some length "
        "to it so the layout really does shift.\n\n";
    writeFile(dir(), QStringLiteral("doc.md"),
              editAbove ? extra + extra + original : original + extra + extra);
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(view)->toPlainText().contains(QStringLiteral("inserted")),
        3000);
    QTest::qWait(450);
    QVERIFY2(topBlockText(view).startsWith(QStringLiteral("Paragraph 5.4")),
             qPrintable(topBlockText(view)));
  }

  // Where `text` is drawn, in pixels down from the top of the viewport.
  static int yOf(DocumentView *view, const QString &text) {
    QTextCursor c(browserOf(view)->document());
    c.setPosition(qMax(0, positionOf(view, text)));
    return browserOf(view)->cursorRect(c).top();
  }

  // Reload through View > Reload's path, or by letting the watcher notice the
  // write. Returns once the new content is in and the page has settled.
  void reloadWith(DocumentView *view, const QByteArray &content, bool watched) {
    view->setWatching(watched);
    QTest::qWait(50);
    QSignalSpy reloaded(view, &DocumentView::headingsChanged);
    writeFile(dir(), QStringLiteral("doc.md"), content);
    if(!watched) view->reload();
    QTRY_VERIFY_WITH_TIMEOUT(reloaded.count() > 0, 3000);
    QTest::qWait(450);
  }

  // To the pixel: the text being read is drawn where it was before.
  void aReloadDoesNotMoveTheText_data() {
    QTest::addColumn<bool>("watched");
    QTest::addColumn<QByteArray>("before");
    QTest::addColumn<QByteArray>("after");
    QTest::addColumn<QString>("reading");
    QTest::addColumn<int>("y");  // where the reader has it in the viewport
    QTest::addColumn<QString>("find");

    const QByteArray text = longDocument(10, 8);
    const QByteArray extra =
        "An inserted paragraph that was not there before, with some length "
        "to it so the layout really does shift.\n\n";
    const auto edited = [](QByteArray md, const QByteArray &from,
                           const QByteArray &to) {
      if(!md.contains(from)) qFatal("nothing to edit");
      return md.replace(from, to);
    };
    const auto around = [](const QByteArray &middle) {
      return longDocument(4, 8) + middle + "\n" + longDocument(4, 8);
    };
    QByteArray code = "```\n";
    QByteArray table = "| a | b |\n|---|---|\n";
    QByteArray list;
    for(int i = 100; i < 200; ++i) {
      const QByteArray n = QByteArray::number(i);
      code += "code line " + n + "\n";
      table += "| row " + n + " | x |\n";
      list += "- item " + n + "\n";
    }
    code = around(code + "```\n");
    table = around(table);
    list = around(list);
    const QByteArray twoEdits =
        edited(edited(text, "Paragraph 2.2 lorem", "Paragraph 2.2 new lorem"),
               "Paragraph 9.2 lorem", "Paragraph 9.2 new lorem");
    const QByteArray removed =
        edited(text, text.left(text.indexOf("## Section 2")), QByteArray());

    const QString para = QStringLiteral("Paragraph 5.4");
    const QString line = QStringLiteral("code line 150");
    const QString row = QStringLiteral("row 150");
    const QString item = QStringLiteral("item 150");
    for(const bool watched : {false, true}) {
      const auto add = [watched](const char *what, const QByteArray &before,
                                 const QByteArray &after,
                                 const QString &reading, int y,
                                 const QString &find = QString()) {
        QTest::addRow("%s: %s", watched ? "watched" : "reload", what)
            << watched << before << after << reading << y << find;
      };
      add("same text, at a paragraph", text, text, para, 0);
      add("same text, into a paragraph", text, text, para, -20);
      add("same text, between paragraphs", text, text, para, 6);
      add("same text, in a code block", code, code, line, 0);
      add("same text, in a table", table, table, row, 0);
      add("same text, in a list", list, list, item, 0);
      add("same text, searching", text, text, para, 0,
          QStringLiteral("Paragraph 2.1"));
      add("added above", text, extra + text, para, -20);
      add("added below", text, text + extra, para, -20);
      add("added above and below", text, extra + text + extra, para, -20);
      add("edited above and below", text, twoEdits, para, -20);
      add("removed above", text, removed, para, -20);
      add("added above a code block", code, extra + code, line, 0);
      add("added around a table", table, extra + table + extra, row, 0);
      add("the paragraph itself edited", text,
          edited(text, "Paragraph 5.4 lorem", "Paragraph 5.4 new lorem"), para,
          -20);
    }
  }

  void aReloadDoesNotMoveTheText() {
    QFETCH(bool, watched);
    QFETCH(QByteArray, before);
    QFETCH(QByteArray, after);
    QFETCH(QString, reading);
    QFETCH(int, y);
    QFETCH(QString, find);
    DocumentView *view = open(before);
    if(!find.isEmpty()) {
      view->showFindBar();
      findInputOf(view)->setText(find);
    }
    vbarOf(view)->setValue(vbarOf(view)->value() + yOf(view, reading) - y);
    QTest::qWait(50);
    QCOMPARE(yOf(view, reading), y);

    reloadWith(view, after, watched);
    if(QTest::currentTestFailed()) return;
    const int now = yOf(view, reading);
    QVERIFY2(qAbs(now - y) <= 1,
             qPrintable(QStringLiteral("moved %1 px").arg(now - y)));
  }

  // === Someone else editing while you read ================================
  //
  // As in a shared document: whatever happens to the file, the text being read
  // stays where it is on screen.

  // Put `text` at `y` in the viewport, as a reader who scrolled there.
  void readAt(DocumentView *view, const QString &text, int y) {
    vbarOf(view)->setValue(vbarOf(view)->value() + yOf(view, text) - y);
    QTest::qWait(50);
    QCOMPARE(yOf(view, text), y);
  }

  void waitForText(DocumentView *view, const QString &text) {
    QTRY_VERIFY_WITH_TIMEOUT(browserOf(view)->toPlainText().contains(text),
                             3000);
  }

  static void compareY(DocumentView *view, const QString &text, int y) {
    const int now = yOf(view, text);
    QVERIFY2(qAbs(now - y) <= 1,
             qPrintable(QStringLiteral("moved %1 px").arg(now - y)));
  }

  // Editors that save by writing a new file and renaming it over the old one.
  void aReplacedFileDoesNotMoveTheText() {
    const QByteArray text = longDocument(10, 8);
    const QString reading = QStringLiteral("Paragraph 5.4");
    DocumentView *view = open(text);
    readAt(view, reading, -20);
    if(QTest::currentTestFailed()) return;
    QSaveFile f(view->filePath());
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("Replaced.\n\n" + text);
    QVERIFY(f.commit());
    waitForText(view, QStringLiteral("Replaced."));
    QTest::qWait(450);
    compareY(view, reading, -20);
  }

  // Edit after edit, above and below; some land while the page is still
  // settling from the one before. Nothing may add up.
  void manyEditsDoNotMoveTheText_data() {
    QTest::addColumn<int>("gap");
    QTest::newRow("still settling") << 200;
    QTest::newRow("settled") << 500;
  }

  void manyEditsDoNotMoveTheText() {
    QFETCH(int, gap);
    QByteArray text = longDocument(10, 8);
    const QString reading = QStringLiteral("Paragraph 5.4");
    DocumentView *view = open(text);
    readAt(view, reading, -20);
    if(QTest::currentTestFailed()) return;
    for(int i = 0; i < 6; ++i) {
      const QByteArray note = "Note " + QByteArray::number(i) + ".\n\n";
      text = i % 2 ? text + note : note + text;
      writeFile(dir(), QStringLiteral("doc.md"), text);
      waitForText(view, QString::fromLatin1(note.trimmed()));
      if(QTest::currentTestFailed()) return;
      QTest::qWait(gap);
    }
    QTest::qWait(450);
    compareY(view, reading, -20);
  }

  // A slow writer: the file is empty, or half there, for long enough to be
  // shown that way. The reader's place comes back with the text.
  void aSlowWriteDoesNotLoseThePlace_data() {
    QTest::addColumn<int>("share");  // percent there in the meantime
    QTest::newRow("emptied first") << 0;
    QTest::newRow("a quarter written") << 25;
  }

  void aSlowWriteDoesNotLoseThePlace() {
    QFETCH(int, share);
    const QByteArray text = longDocument(10, 8);
    const QString reading = QStringLiteral("Paragraph 5.4");
    DocumentView *view = open(text);
    readAt(view, reading, -20);
    if(QTest::currentTestFailed()) return;
    const QByteArray edited = "Rewritten.\n\n" + text;
    writeFile(dir(), QStringLiteral("doc.md"),
              edited.left(edited.size() * share / 100));
    QTest::qWait(600);
    writeFile(dir(), QStringLiteral("doc.md"), edited);
    waitForText(view, reading);
    if(QTest::currentTestFailed()) return;
    QTest::qWait(450);
    compareY(view, reading, -20);
  }

  // The paragraph at the top of the page is deleted: the one after it, which
  // was in view too, has no reason to go anywhere but up into the gap.
  void deletingTheTopParagraphKeepsTheNextInView() {
    const QByteArray text = longDocument(10, 8);
    DocumentView *view = open(text);
    readAt(view, QStringLiteral("Paragraph 5.4"), -20);
    if(QTest::currentTestFailed()) return;
    const QString next = QStringLiteral("Paragraph 5.5");
    const int was = yOf(view, next);
    QByteArray edited = text;
    const qsizetype from = edited.indexOf("Paragraph 5.4");
    edited.remove(from, edited.indexOf("Paragraph 5.5") - from);
    reloadWith(view, "Added.\n\n" + edited + "Added.\n", true);
    if(QTest::currentTestFailed()) return;
    const int now = yOf(view, next);
    QVERIFY2(now >= 0 && now <= was,
             qPrintable(QStringLiteral("from %1 to %2").arg(was).arg(now)));
  }

  // Reading at the very top is no different: what is added above the first
  // line is there to scroll up to.
  void addingAboveTheFirstLineDoesNotMoveIt() {
    const QByteArray text = longDocument(10, 8);
    DocumentView *view = open(text);
    const QString first = QStringLiteral("Section 1");
    const int y = yOf(view, first);
    reloadWith(view, "Added.\n\n" + text, true);
    if(QTest::currentTestFailed()) return;
    compareY(view, first, y);
    QVERIFY(vbarOf(view)->value() > 0);
  }

  // A slow write caught partway through the text in view: the page is too
  // short to hold the place, until the rest arrives.
  void aWriteCutOffInViewDoesNotLoseThePlace() {
    const QByteArray text = longDocument(10, 8);
    const QString reading = QStringLiteral("Paragraph 5.4");
    DocumentView *view = open(text);
    readAt(view, reading, -20);
    if(QTest::currentTestFailed()) return;
    reloadWith(view, text.left(text.indexOf("Paragraph 5.6")), true);
    reloadWith(view, text, true);
    if(QTest::currentTestFailed()) return;
    compareY(view, reading, -20);
  }

  // Once the reader has moved on, returning text doesn't fetch them back.
  void aReaderWhoMovedOnStaysThere() {
    const QByteArray text = longDocument(10, 8);
    DocumentView *view = open(text);
    readAt(view, QStringLiteral("Paragraph 8.4"), -20);
    if(QTest::currentTestFailed()) return;
    reloadWith(view, text.left(text.indexOf("## Section 6")), true);
    readAt(view, QStringLiteral("Paragraph 2.3"), 10);
    if(QTest::currentTestFailed()) return;
    reloadWith(view, text, true);
    if(QTest::currentTestFailed()) return;
    compareY(view, QStringLiteral("Paragraph 2.3"), 10);
  }

  // Moving on counts even if they end up back where the page left them.
  void aReaderWhoScrolledAndCameBackStaysThere() {
    const QByteArray text = longDocument(10, 8);
    DocumentView *view = open(text);
    readAt(view, QStringLiteral("Paragraph 8.4"), -20);
    if(QTest::currentTestFailed()) return;
    reloadWith(view, text.left(text.indexOf("## Section 6")), true);
    QScrollBar *bar = vbarOf(view);
    const int left = bar->value();
    QCOMPARE(left, bar->maximum());
    bar->setValue(0);
    bar->setValue(left);
    const QString reading = QStringLiteral("Paragraph 5.8");
    const int y = yOf(view, reading);
    reloadWith(view, text, true);
    if(QTest::currentTestFailed()) return;
    compareY(view, reading, y);
  }

  void aReloadKeepsTheSelection() {
    const QByteArray text = longDocument(10, 8);
    DocumentView *view = open(text);
    readAt(view, QStringLiteral("Paragraph 5.4"), -20);
    if(QTest::currentTestFailed()) return;
    // One well out of view, which must not pull the page to it either.
    QTextCursor c = browserOf(view)->document()->find(
        QStringLiteral("Paragraph 8.2 lorem"));
    const int scroll = vbarOf(view)->value();
    browserOf(view)->setTextCursor(c);
    vbarOf(view)->setValue(scroll);
    reloadWith(view, "Added.\n\n" + text + "Added.\n", true);
    if(QTest::currentTestFailed()) return;
    QCOMPARE(browserOf(view)->textCursor().selectedText(),
             QStringLiteral("Paragraph 8.2 lorem"));
    compareY(view, QStringLiteral("Paragraph 5.4"), -20);
  }

  void aReloadStaysOnTheSameMatch() {
    const QByteArray text = longDocument(10, 8);
    DocumentView *view = open(text);
    view->showFindBar();
    findInputOf(view)->setText(QStringLiteral("Paragraph 5."));
    for(int i = 0; i < 3; ++i)
      findButtonOf(view, QStringLiteral("Next"))->click();
    QCOMPARE(findReadoutOf(view), QStringLiteral("4 of 8"));
    reloadWith(view, "Paragraph 5.0\n\n" + text, true);
    if(QTest::currentTestFailed()) return;
    QCOMPARE(findReadoutOf(view), QStringLiteral("5 of 9"));
  }

  // Not even for a moment: no frame is drawn with the text somewhere else.
  void theTextDoesNotFlickerElsewhere() {
    class Frames : public QObject {
    public:
      DocumentView *view;
      QString reading;
      QList<int> ys;
      bool eventFilter(QObject *, QEvent *e) override {
        if(e->type() == QEvent::Paint) ys << yOf(view, reading);
        return false;
      }
    } frames;
    const QByteArray text = longDocument(10, 8);
    frames.view = open(text);
    frames.reading = QStringLiteral("Paragraph 5.4");
    readAt(frames.view, frames.reading, -20);
    if(QTest::currentTestFailed()) return;
    browserOf(frames.view)->viewport()->installEventFilter(&frames);
    reloadWith(frames.view, "Added.\n\n" + text, true);
    browserOf(frames.view)->viewport()->removeEventFilter(&frames);
    if(QTest::currentTestFailed()) return;
    QVERIFY(!frames.ys.isEmpty());
    for(const int y : std::as_const(frames.ys))
      QVERIFY2(qAbs(y + 20) <= 1,
               qPrintable(QStringLiteral("drawn %1 px away").arg(y + 20)));
  }

  // At the very end there is nothing below to fill the page from.
  void aReloadAtTheEndStaysAtTheEnd() {
    const QByteArray text = longDocument(10, 8);
    DocumentView *view = open(text);
    vbarOf(view)->setValue(vbarOf(view)->maximum());
    reloadWith(view, text, false);
    QCOMPARE(vbarOf(view)->value(), vbarOf(view)->maximum());
  }

  // Click through the outline, reloading after each: neither the page nor the
  // marked heading moves, down to the last ones, which can't reach the top.
  void reloadingAfterAnOutlineClickMovesNothing_data() {
    QTest::addColumn<QByteArray>("ending");
    QTest::newRow("long last section") << QByteArray();
    QTest::newRow("short last sections")
        << QByteArray("## Usage\n\nShort.\n\n## Credits\n\nShort.\n\n"
                      "## License\n\nMIT\n");
    QTest::newRow("nothing under the last heading")
        << QByteArray("## Credits\n\nShort.\n\n## License\n");
  }

  void reloadingAfterAnOutlineClickMovesNothing() {
    QFETCH(QByteArray, ending);
    const QByteArray text = longDocument(4, 6) + ending;
    DocumentView *view = open(text);
    view->setOutlineVisible(true);
    QTest::qWait(60);
    QTreeWidget *tree = outlineTreeOf(view);
    const int rows = tree->topLevelItemCount();
    QStringList moved;
    for(int i = 0; i < rows; ++i) {
      QTreeWidgetItem *item = tree->topLevelItem(i);
      const QString name = item->text(0);
      tree->setCurrentItem(item);
      emit tree->itemClicked(item, 0);
      QTest::qWait(50);
      const int scroll = vbarOf(view)->value();
      reloadWith(view, text, false);
      if(QTest::currentTestFailed()) return;
      const int now = vbarOf(view)->value();
      const QString marked = tree->currentItem()->text(0);
      if(now != scroll || marked != name)
        moved << QStringLiteral("%1: %2 px, now on %3")
                     .arg(name)
                     .arg(now - scroll)
                     .arg(marked);
    }
    QVERIFY2(moved.isEmpty(), qPrintable(moved.join(QStringLiteral("; "))));
  }

  // Every paragraph is drawn again, the ones after the last heading included:
  // they used to vanish on the first reload, leaving blank space.
  void nothingVanishesAfterTheLastHeading() {
    const QByteArray text =
        longDocument(4, 6) + "## Last\n\nClosing one.\n\nClosing two.\n";
    DocumentView *view = open(text);
    const auto undrawn = [view] {
      QStringList blocks;
      QTextDocument *doc = browserOf(view)->document();
      for(QTextBlock b = doc->begin(); b.isValid(); b = b.next())
        if(doc->documentLayout()->blockBoundingRect(b).height() <= 0)
          blocks << b.text();
      return blocks;
    };
    QCOMPARE(undrawn(), QStringList());
    reloadWith(view, text, false);
    if(QTest::currentTestFailed()) return;
    QCOMPARE(undrawn(), QStringList());
    view->zoomIn();
    QTest::qWait(50);
    QCOMPARE(undrawn(), QStringList());
  }

  // As reported (#119): the last heading of mdv's own help, at whatever size
  // the window happens to be.
  void reloadingHelpStaysOnItsLastHeading() {
    QStringList moved;
    for(const QSize size : {QSize(1300, 950), QSize(1540, 1000),
                            QSize(900, 600), QSize(1100, 750)}) {
      DocumentView view;
      view.resize(size);
      view.show();
      QVERIFY(QTest::qWaitForWindowExposed(&view));
      QVERIFY(view.loadFile(QStringLiteral(":/help/help.md")));
      view.setOutlineVisible(true);
      QTest::qWait(60);
      QTreeWidget *tree = outlineTreeOf(&view);
      QTreeWidgetItem *last = tree->topLevelItem(tree->topLevelItemCount() - 1);
      while(last->childCount() > 0) last = last->child(last->childCount() - 1);
      const QString name = last->text(0);
      tree->setCurrentItem(last);
      emit tree->itemClicked(last, 0);
      QTest::qWait(50);
      const int scroll = vbarOf(&view)->value();
      view.reload();
      QTest::qWait(400);
      const QString marked = tree->currentItem()->text(0);
      const int now = vbarOf(&view)->value();
      if(now != scroll || marked != name)
        moved << QStringLiteral("%1x%2: %3 px, %4 -> %5")
                     .arg(size.width())
                     .arg(size.height())
                     .arg(now - scroll)
                     .arg(name, marked);
    }
    QVERIFY2(moved.isEmpty(), qPrintable(moved.join(QStringLiteral("; "))));
  }

  // Qt rounds column widths, which can make the page a pixel too wide. Which
  // widths do it depends on the font, so try a run of them.
  void aTableThatFitsNeedsNoSidewaysScroll() {
    DocumentView *view = open(
        "| Target | Format | Reach | Notes |\n|---|---|---|---|\n"
        "| Some words that wrap | Some words that wrap in here | "
        "Some words that wrap in here | Some more words that wrap in here |\n");
    QScrollBar *h = browserOf(view)->horizontalScrollBar();
    const QSize size = view->size();
    for(int less = 0; less < 24; ++less) {
      view->resize(size.width() - less, size.height());
      QCoreApplication::processEvents();
      QVERIFY2(!h->isVisible() && h->maximum() == 0,
               qPrintable(QStringLiteral("%1 px wide: scrolls by %2")
                              .arg(view->width())
                              .arg(h->maximum())));
    }
  }

  void aReloadKeepsTheSidewaysScroll() {
    const QByteArray text =
        "```\n" + QByteArray(600, 'x') + "\n```\n\n" + longDocument();
    DocumentView *view = open(text);
    QScrollBar *h = browserOf(view)->horizontalScrollBar();
    QVERIFY(h->maximum() > 200);
    h->setValue(200);
    reloadWith(view, text, false);
    QCOMPARE(h->value(), 200);
  }

  // Scrolling on straight after a reload is not undone by it.
  void scrollingRightAfterAReloadSticks() {
    const QByteArray text = longDocument(10, 8);
    DocumentView *view = open(text);
    vbarOf(view)->setValue(1000);
    view->reload();
    QTest::qWait(50);
    vbarOf(view)->setValue(2000);
    view->resize(view->width(), view->height() - 20);  // a late range change
    QTest::qWait(450);
    QCOMPARE(vbarOf(view)->value(), 2000);
  }

  void aReloadKeepsTheZoom() {
    DocumentView *view = open("# v1\n\nbody\n");
    QTextDocument *doc = browserOf(view)->document();
    const qreal base = doc->defaultFont().pointSizeF();
    wheel(view, 360, Qt::ControlModifier);
    const qreal zoomed = doc->defaultFont().pointSizeF();
    QVERIFY(zoomed != base);
    const qreal h1 = headingPointSize(doc, 1);

    QTest::qWait(50);
    writeFile(dir(), QStringLiteral("doc.md"), "# v2\n\nbody\n");
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(view)->toPlainText().contains(QStringLiteral("v2")), 3000);
    doc = browserOf(view)->document();  // a reload makes a new one
    QCOMPARE(doc->defaultFont().pointSizeF(), zoomed);
    QCOMPARE(headingPointSize(doc, 1), h1);
  }

  // Settings are applied again whenever the system changes between light and
  // dark, a theme file is saved or Preferences closes. None of that is the
  // reader asking for a different size.
  void applyingSettingsAgainKeepsTheZoom() {
    DocumentView *view = open("# Title\n\nbody\n");
    wheel(view, 360, Qt::ControlModifier);
    const int percent = view->zoomPercent();
    QVERIFY(percent > 100);
    const qreal zoomed =
        browserOf(view)->document()->defaultFont().pointSizeF();
    const qreal h1 = headingPointSize(browserOf(view)->document(), 1);

    view->refresh();
    QTextDocument *doc = browserOf(view)->document();
    QCOMPARE(doc->defaultFont().pointSizeF(), zoomed);
    QCOMPARE(headingPointSize(doc, 1), h1);
    QCOMPARE(view->zoomPercent(), percent);

    // A new size in Preferences moves the text by as much, zoom and all,
    // and Reset Zoom goes to the new size.
    QSettings settings;
    const int size =
        settings.value(QStringLiteral("fonts/prose.size"), 14).toInt();
    settings.setValue(QStringLiteral("fonts/prose.size"), size + 2);
    view->refresh();
    doc = browserOf(view)->document();
    QCOMPARE(doc->defaultFont().pointSizeF(), zoomed + 2);
    view->resetZoom();
    QCOMPARE(doc->defaultFont().pointSizeF(), qreal(size + 2));
    QCOMPARE(view->zoomPercent(), 100);
    settings.setValue(QStringLiteral("fonts/prose.size"), size);
  }

  // === Find ===============================================================

  void theFindBarOpensFocusedAndClosesBackToTheText() {
    DocumentView *view = open("alpha beta gamma\n");
    view->activateWindow();
    FindBar *bar = findBarOf(view);
    QVERIFY(!bar->isVisible());

    view->showFindBar();
    QVERIFY(bar->isVisible());
    QTRY_VERIFY(findInputOf(view)->hasFocus());

    QTest::keyClick(findInputOf(view), Qt::Key_Escape);
    QVERIFY(!bar->isVisible());
    QTRY_VERIFY(browserOf(view)->hasFocus());
  }

  // Closing the find bar leaves the page where the find took it. Hiding the
  // box that has the focus makes Qt pass the focus on as Tab would, and a
  // text browser that is given the focus that way goes to its next link.
  void closingTheFindBarLeavesThePageWhereItIs_data() {
    QTest::addColumn<bool>("withEsc");
    QTest::newRow("Esc") << true;
    QTest::newRow("the close button") << false;
  }
  void closingTheFindBarLeavesThePageWhereItIs() {
    QFETCH(bool, withEsc);
    DocumentView *view =
        open(longDocument(6) + "\n[a link](https://example.org)\n\n" +
             longDocument(30) + "\nneedle\n");
    view->activateWindow();
    QVERIFY(clickText(view, QStringLiteral("Section 1")));

    view->showFindBar();
    QTRY_VERIFY(findInputOf(view)->hasFocus());
    QTest::keyClicks(findInputOf(view), QStringLiteral("needle"));
    QTRY_VERIFY(vbarOf(view)->value() > 2000);
    QTest::qWait(400);
    const int found = vbarOf(view)->value();

    if(withEsc) QTest::keyClick(findInputOf(view), Qt::Key_Escape);
    else
      QTest::mouseClick(findButtonOf(view, QStringLiteral("Close")),
                        Qt::LeftButton);
    QVERIFY(!findBarOf(view)->isVisible());
    QTRY_VERIFY(browserOf(view)->hasFocus());
    QTest::qWait(400);
    QCOMPARE(vbarOf(view)->value(), found);
    // No link was picked out as Tab would pick it.
    QVERIFY(!browserOf(view)->textCursor().hasSelection());
  }

  void findCountsMatchesPerTheToggles_data() {
    QTest::addColumn<QString>("query");
    QTest::addColumn<bool>("matchCase");
    QTest::addColumn<bool>("wholeWord");
    QTest::addColumn<bool>("regex");
    QTest::addColumn<QString>("readout");

    // Document: "apple Apple APPLE pineapple apples 10 200 3000"
    QTest::newRow("plain") << "apple" << false << false << false << "1 of 5";
    QTest::newRow("match case")
        << "apple" << true << false << false << "1 of 3";
    QTest::newRow("whole word")
        << "apple" << false << true << false << "1 of 3";
    QTest::newRow("case + word")
        << "apple" << true << true << false << "1 of 1";
    QTest::newRow("no match")
        << "pear" << false << false << false << "No results";
    QTest::newRow("empty query")
        << "" << false << false << false << "No results";
    QTest::newRow("regex") << "\\d+" << false << false << true << "1 of 3";
    QTest::newRow("regex alternation")
        << "pine|10" << false << false << true << "1 of 2";
    QTest::newRow("regex + case-insensitive")
        << "a.p" << false << false << true << "1 of 5";
    QTest::newRow("regex + whole word")
        << "appl(e|es)" << false << true << true << "1 of 4";
    QTest::newRow("regex metachars are literal when regex is off")
        << "a.p" << false << false << false << "No results";
    QTest::newRow("invalid regex")
        << "(" << false << false << true << "Invalid regex";
    QTest::newRow("zero-width regex terminates")
        << "^" << false << false << true << "No results";
    QTest::newRow("possibly-empty regex terminates")
        << "z*" << false << false << true << "No results";
  }

  void findCountsMatchesPerTheToggles() {
    QFETCH(QString, query);
    QFETCH(bool, matchCase);
    QFETCH(bool, wholeWord);
    QFETCH(bool, regex);
    QFETCH(QString, readout);

    DocumentView *view =
        open("apple Apple APPLE pineapple apples 10 200 3000\n");
    view->showFindBar();
    findButtonOf(view, QStringLiteral("Match Case"))->setChecked(matchCase);
    findButtonOf(view, QStringLiteral("Match Whole"))->setChecked(wholeWord);
    findButtonOf(view, QStringLiteral("Use Regular"))->setChecked(regex);
    findInputOf(view)->setText(query);

    QCOMPARE(findReadoutOf(view), readout);
    // Highlights agree with the readout.
    const int expected =
        readout.contains(QStringLiteral(" of "))
            ? readout.section(QStringLiteral(" of "), 1).toInt()
            : 0;
    QCOMPARE(browserOf(view)->extraSelections().size(), expected);
  }

  void matchCaseAppliesToRegexSearches() {
    DocumentView *view = open("apple Apple APPLE pineapple apples\n");
    view->showFindBar();
    findButtonOf(view, QStringLiteral("Use Regular"))->setChecked(true);
    findButtonOf(view, QStringLiteral("Match Case"))->setChecked(true);
    findInputOf(view)->setText(QStringLiteral("APP.E"));
    QCOMPARE(findReadoutOf(view), QStringLiteral("1 of 1"));
  }

  void fixingAnInvalidRegexClearsTheError() {
    DocumentView *view = open("one two three\n");
    view->showFindBar();
    findButtonOf(view, QStringLiteral("Use Regular"))->setChecked(true);
    findInputOf(view)->setText(QStringLiteral("t(wo"));
    QCOMPARE(findReadoutOf(view), QStringLiteral("Invalid regex"));
    QVERIFY(browserOf(view)->extraSelections().isEmpty());
    findInputOf(view)->setText(QStringLiteral("t(wo|hree)"));
    QCOMPARE(findReadoutOf(view), QStringLiteral("1 of 2"));
  }

  void steppingWrapsAroundInBothDirections() {
    DocumentView *view = open("cat one cat two cat three\n");
    view->showFindBar();
    findInputOf(view)->setText(QStringLiteral("cat"));
    QCOMPARE(findReadoutOf(view), QStringLiteral("1 of 3"));

    QTest::keyClick(findInputOf(view), Qt::Key_Return);
    QCOMPARE(findReadoutOf(view), QStringLiteral("2 of 3"));
    QTest::keyClick(findInputOf(view), Qt::Key_Return);
    QTest::keyClick(findInputOf(view), Qt::Key_Return);
    QCOMPARE(findReadoutOf(view), QStringLiteral("1 of 3"));
    QTest::keyClick(findInputOf(view), Qt::Key_Return, Qt::ShiftModifier);
    QCOMPARE(findReadoutOf(view), QStringLiteral("3 of 3"));

    findButtonOf(view, QStringLiteral("Previous"))->click();
    QCOMPARE(findReadoutOf(view), QStringLiteral("2 of 3"));
    findButtonOf(view, QStringLiteral("Next"))->click();
    QCOMPARE(findReadoutOf(view), QStringLiteral("3 of 3"));
  }

  void theCurrentMatchIsHighlightedMoreStrongly() {
    DocumentView *view = open("cat one cat two cat three\n");
    view->showFindBar();
    findInputOf(view)->setText(QStringLiteral("cat"));
    QTest::keyClick(findInputOf(view), Qt::Key_Return);  // current = 2nd
    const auto sels = browserOf(view)->extraSelections();
    QCOMPARE(sels.size(), 3);
    const int a0 = sels[0].format.background().color().alpha();
    const int a1 = sels[1].format.background().color().alpha();
    const int a2 = sels[2].format.background().color().alpha();
    QCOMPARE(a0, a2);
    QVERIFY(a1 > a0);
    // Each highlight covers exactly its match.
    for(const auto &sel : sels)
      QCOMPARE(sel.cursor.selectedText(), QStringLiteral("cat"));
  }

  void closingFindClearsTheHighlights() {
    DocumentView *view = open("cat one cat two\n");
    view->showFindBar();
    findInputOf(view)->setText(QStringLiteral("cat"));
    QCOMPARE(browserOf(view)->extraSelections().size(), 2);
    findButtonOf(view, QStringLiteral("Close"))->click();
    QVERIFY(!findBarOf(view)->isVisible());
    QVERIFY(browserOf(view)->extraSelections().isEmpty());

    // Reopening with the same query highlights again.
    view->showFindBar();
    QCOMPARE(findInputOf(view)->text(), QStringLiteral("cat"));
    QCOMPARE(browserOf(view)->extraSelections().size(), 2);
    QCOMPARE(findReadoutOf(view), QStringLiteral("1 of 2"));
  }

  // F3 / Shift+F3 are live even with the bar closed; they must do nothing.
  void stepKeysAreInertWhileFindIsClosed() {
    DocumentView *view = open("cat one cat two\n");
    for(QAction *a : view->actions()) {
      if(a->shortcut() == QKeySequence(QKeySequence::FindNext) ||
         a->shortcut() == QKeySequence(QKeySequence::FindPrevious))
        a->trigger();
    }
    QVERIFY(!findBarOf(view)->isVisible());
    QVERIFY(browserOf(view)->extraSelections().isEmpty());
  }

  void theFindShortcutOpensTheBar() {
    DocumentView *view = open("cat\n");
    bool found = false;
    for(QAction *a : view->actions()) {
      if(a->shortcut() == QKeySequence(QKeySequence::Find)) {
        a->trigger();
        found = true;
      }
    }
    QVERIFY(found);
    QVERIFY(findBarOf(view)->isVisible());
  }

  void findIsSeededFromAShortSelection() {
    DocumentView *view = open("alpha beta gamma\n\nsecond paragraph here\n");
    QTextBrowser *b = browserOf(view);
    QTextCursor c(b->document());
    c.setPosition(positionOf(view, QStringLiteral("beta")));
    c.setPosition(c.position() + 4, QTextCursor::KeepAnchor);
    b->setTextCursor(c);
    view->showFindBar();
    QCOMPARE(findInputOf(view)->text(), QStringLiteral("beta"));
    QCOMPARE(findReadoutOf(view), QStringLiteral("1 of 1"));

    // A selection spanning paragraphs is not a search term.
    c.setPosition(positionOf(view, QStringLiteral("gamma")));
    c.setPosition(positionOf(view, QStringLiteral("paragraph")),
                  QTextCursor::KeepAnchor);
    b->setTextCursor(c);
    view->showFindBar();
    QCOMPARE(findInputOf(view)->text(), QStringLiteral("beta"));
  }

  void aVeryLongSelectionDoesNotSeedFind() {
    const QByteArray word(250, 'x');
    DocumentView *view = open(word + "\n");
    QTextBrowser *b = browserOf(view);
    QTextCursor c(b->document());
    c.select(QTextCursor::Document);
    b->setTextCursor(c);
    view->showFindBar();
    QCOMPARE(findInputOf(view)->text(), QString());
  }

  // Opening find lands on the first match from where the reader is, not
  // back at the top of the document.
  void findStartsFromTheReadersPosition() {
    DocumentView *view = open(longDocument(10, 8));
    view->scrollToHeading(QStringLiteral("section-6"));
    QTest::qWait(30);
    view->showFindBar();
    findInputOf(view)->setText(QStringLiteral("Section"));
    QCOMPARE(findReadoutOf(view), QStringLiteral("6 of 10"));
  }

  void steppingBringsTheMatchIntoView() {
    DocumentView *view = open(longDocument(10, 8));
    view->showFindBar();
    findInputOf(view)->setText(QStringLiteral("Section"));
    QTextBrowser *b = browserOf(view);
    for(int i = 0; i < 9; ++i) {
      QTest::keyClick(findInputOf(view), Qt::Key_Return);
      const auto sels = b->extraSelections();
      const int current =
          findReadoutOf(view).section(QLatin1Char(' '), 0, 0).toInt();
      QTextCursor at(b->document());
      at.setPosition(sels[current - 1].cursor.selectionStart());
      const QRect r = b->cursorRect(at);
      QVERIFY2(
          r.top() >= 0 && r.bottom() <= b->viewport()->height(),
          qPrintable(QStringLiteral("match %1 is off screen").arg(current)));
    }
  }

  void findResultsFollowAHotReload() {
    DocumentView *view = open("cat one\n");
    view->showFindBar();
    findInputOf(view)->setText(QStringLiteral("cat"));
    QCOMPARE(findReadoutOf(view), QStringLiteral("1 of 1"));
    QTest::qWait(50);
    writeFile(dir(), QStringLiteral("doc.md"), "cat one cat two cat three\n");
    QTRY_COMPARE_WITH_TIMEOUT(findReadoutOf(view), QStringLiteral("1 of 3"),
                              3000);
    QCOMPARE(browserOf(view)->extraSelections().size(), 3);
  }

  void findTogglesAreRemembered() {
    DocumentView *view = open("cat\n");
    view->showFindBar();
    findButtonOf(view, QStringLiteral("Match Case"))->setChecked(true);
    findButtonOf(view, QStringLiteral("Use Regular"))->setChecked(true);
    QVERIFY(QSettings().value(QStringLiteral("find/caseSensitive")).toBool());
    QVERIFY(QSettings().value(QStringLiteral("find/regex")).toBool());
    QVERIFY(!QSettings().value(QStringLiteral("find/wholeWord")).toBool());

    DocumentView *again = open("cat\n", QStringLiteral("again.md"));
    QVERIFY(findButtonOf(again, QStringLiteral("Match Case"))->isChecked());
    QVERIFY(findButtonOf(again, QStringLiteral("Use Regular"))->isChecked());
    QVERIFY(!findButtonOf(again, QStringLiteral("Match Whole"))->isChecked());
  }

  void theFindBarStaysInTheTopRightCorner() {
    DocumentView *view = open(longDocument());
    view->showFindBar();
    FindBar *bar = findBarOf(view);
    QTextBrowser *b = browserOf(view);
    auto check = [&] {
      QVERIFY(bar->geometry().top() >= 0 && bar->geometry().top() < 40);
      QVERIFY(bar->geometry().right() <= b->width());
      QVERIFY(b->width() - bar->geometry().right() < 60);
    };
    check();
    view->resize(700, 500);
    QTest::qWait(40);
    check();
  }

  // === Code-block copy button =============================================

  void theCopyButtonAppearsOnlyOverACodeBlock() {
    DocumentView *view =
        open("# Heading\n\nparagraph\n\n> a quote\n\n| t |\n|---|\n| c |\n\n"
             "```\ncode\n```\n\nafter\n");
    QToolButton *btn = copyButtonOf(view);
    QVERIFY(btn);
    QVERIFY(!btn->isVisible());

    const QList<QPoint> blocks = codeBlockHoverPoints(view);
    QCOMPARE(blocks.size(), 1);  // not the quote, not the table
    QVERIFY(!btn->isVisible());  // pointer parked off the page

    hover(view, blocks[0]);
    QVERIFY(btn->isVisible());
    QCOMPARE(btn->toolTip(), QStringLiteral("Copy"));

    // Moving onto ordinary text hides it again.
    const QRect para = browserOf(view)->cursorRect(
        QTextCursor(browserOf(view)->document()->findBlock(
            positionOf(view, QStringLiteral("after")))));
    hover(view, para.center());
    QVERIFY(!btn->isVisible());
  }

  void theCopyButtonSitsAtTheTopRightOfItsBlock() {
    DocumentView *view =
        open("text\n\n```\nline 1\nline 2\nline 3\n```\n\nmore\n");
    const QList<QPoint> blocks = codeBlockHoverPoints(view);
    QCOMPARE(blocks.size(), 1);
    hover(view, blocks[0]);
    QToolButton *btn = copyButtonOf(view);
    QWidget *vp = browserOf(view)->viewport();
    QVERIFY(vp->rect().contains(btn->geometry()));
    QVERIFY(btn->geometry().center().x() > vp->width() * 3 / 4);
    QVERIFY(btn->geometry().center().y() < blocks[0].y());
    // It sits *on* the block: pointing at the button still shows it.
    hover(view, btn->geometry().center());
    QVERIFY(btn->isVisible());
  }

  // What lands on the clipboard is the code exactly as written.
  void copyingGivesTheCodeExactlyAsWritten_data() {
    QTest::addColumn<QString>("fence");
    QTest::addColumn<QString>("code");

    const QStringList fences = {QStringLiteral("```"), QStringLiteral("```cpp"),
                                QStringLiteral("```python")};
    for(const QString &fence : fences) {
      const QByteArray tag = fence.toUtf8() + ": ";
      QTest::newRow((tag + "simple").constData()) << fence << "x = 1\ny = 2";
      QTest::newRow((tag + "indentation").constData())
          << fence << "if a:\n    if b:\n        c()\n  odd()";
      QTest::newRow((tag + "tabs inside a line").constData())
          << fence << "a\tb\nc\t\td";
      QTest::newRow((tag + "leading tab").constData())
          << fence << "all:\n\techo hi";
      QTest::newRow((tag + "html characters").constData())
          << fence << "if (a < b && c > d) s = \"<&amp;>\";";
      QTest::newRow((tag + "blank lines inside").constData())
          << fence << "first\n\n\nlast";
      QTest::newRow((tag + "leading blank line").constData())
          << fence << "\nafter a blank line";
      QTest::newRow((tag + "trailing blank lines").constData())
          << fence << "text\n\n";
      QTest::newRow((tag + "trailing spaces").constData())
          << fence << "padded   \nnext";
      QTest::newRow((tag + "runs of spaces").constData())
          << fence << "a    b     c";
      QTest::newRow((tag + "unicode").constData())
          << fence << QString::fromUtf8("s = \"héllo 🇨🇦 — 日本語\"");
      QTest::newRow((tag + "single character").constData()) << fence << "x";
    }
  }

  void copyingGivesTheCodeExactlyAsWritten() {
    QFETCH(QString, fence);
    QFETCH(QString, code);
    DocumentView *view = open(
        ("before\n\n" + fence + "\n" + code + "\n```\n\nafter\n").toUtf8());
    QCOMPARE(copyCodeBlock(view), code);
  }

  // A tab in code is drawn four columns wide — where the next character
  // lands, not just a setting — and stays that way through a refresh and zoom.
  // The yardstick is four spaces, the columns a tab stands for: that holds
  // even on a machine whose "monospace" resolves to a proportional font.
  void aTabInCodeIsFourColumnsWide() {
    DocumentView *view = open("```\n\tX\n    X\n```\n");
    QTextBrowser *browser = browserOf(view);
    auto xOf = [&](int occurrence) {
      QTextCursor c(browser->document());
      for(int i = 0; i <= occurrence; ++i)
        c = browser->document()->find(QStringLiteral("X"), c);
      c.setPosition(c.selectionStart());
      return browser->cursorRect(c).x();
    };
    // macOS lays text out with fractional advances, and in CI the tab has
    // landed 1 to 2 px past four spaces, varying from run to run. Elsewhere
    // the two agree to within a pixel.
#ifdef Q_OS_MACOS
    const int slack = 2;
#else
    const int slack = 1;
#endif
    QVERIFY2(qAbs(xOf(0) - xOf(1)) <= slack,
             qPrintable(QStringLiteral("%1 vs %2").arg(xOf(0)).arg(xOf(1))));

    view->refresh();
    QVERIFY(qAbs(xOf(0) - xOf(1)) <= slack);

    wheel(view, 360, Qt::ControlModifier);
    QVERIFY2(qAbs(xOf(0) - xOf(1)) <= slack,
             qPrintable(QStringLiteral("%1 vs %2").arg(xOf(0)).arg(xOf(1))));
  }

  // With no code font chosen, code still gets a fixed-width one: narrow and
  // wide letters take the same room. A default the system doesn't have by
  // name falls back to a proportional font instead.
  void codeLinesUpInColumnsByDefault() {
    QVERIFY(!QSettings().contains(QStringLiteral("fonts/mono")));
    DocumentView *view = open("```\niiiiiiiiX\nMMMMMMMMX\n```\n");
    QTextBrowser *browser = browserOf(view);
    QTextCursor narrow = browser->document()->find(QStringLiteral("X"));
    QTextCursor wide = browser->document()->find(QStringLiteral("X"), narrow);
    const QString family = QFontInfo(narrow.charFormat().font()).family();
    narrow.setPosition(narrow.selectionStart());
    wide.setPosition(wide.selectionStart());
    const int narrowX = browser->cursorRect(narrow).x();
    const int wideX = browser->cursorRect(wide).x();
    QVERIFY2(qAbs(narrowX - wideX) <= 1,
             qPrintable(QStringLiteral("%1 vs %2 in %3")
                            .arg(narrowX)
                            .arg(wideX)
                            .arg(family)));
  }

  // mdv's own icons are characters in its icon font, and an empty box
  // anywhere else: copying leaves them out, a callout's and the Properties
  // bar's alike. The same character typed in the document is the reader's
  // text, and is kept.
  // --- The counts in the status bar (#209) -------------------------------

  // The document's count is of its text: code blocks and the Properties
  // panel are left out, and so are mdv's own icons.
  void theDocumentIsCountedWithoutCodeOrProperties() {
    DocumentView *view = open("---\ntitle: Not counted here\n---\n"
                              "# Two words\n\nThree more words.\n\n"
                              "```\nint notCounted = 1;\n```\n\n"
                              "    indented code too\n\n"
                              "`inline` code is text.\n\n"
                              "> [!NOTE]\n> In a note.\n");
    // Two + three + four + the title "Note" and its three.
    QTRY_COMPARE(view->documentCount().words, 13);
    QVERIFY(!view->selectionCount());
    // The same with the panel open: it isn't the document's text.
    const mdv::TextCount closed = view->documentCount();
    view->setPropertiesExpanded(true);
    QTest::qWait(120);
    QCOMPARE(view->documentCount(), closed);
    // "Two words" + "Three more words." + "inline code is text." + "Note" +
    // "In a note."
    QCOMPARE(closed.characters, 9 + 17 + 20 + 4 + 10);
  }

  // A selection is counted whatever it is, code included, and the count
  // goes when the selection does.
  void aSelectionIsCountedWhateverItIs() {
    DocumentView *view = open("Some text here.\n\n```\nabcdefghij\n```\n\n"
                              "A flag: \xF0\x9F\x87\xA8\xF0\x9F\x87\xA6.\n");
    QTextBrowser *b = browserOf(view);
    QTRY_COMPARE(view->documentCount().words, 5);
    QSignalSpy changed(view, &DocumentView::countsChanged);
    const auto select = [&](const QString &words) {
      QTextCursor found = b->document()->find(words);
      b->setTextCursor(found);
      return !found.isNull();
    };

    QVERIFY(select(QStringLiteral("abcdefghij")));
    QTRY_VERIFY(view->selectionCount().has_value());
    QCOMPARE(selected(view).characters, 10);
    QCOMPARE(selected(view).words, 1);
    QCOMPARE(selected(view).codePoints, 10);
    QVERIFY(!changed.empty());

    QVERIFY(select(QString::fromUtf8("\xF0\x9F\x87\xA8\xF0\x9F\x87\xA6")));
    QTRY_COMPARE(selected(view).codePoints, 2);
    QCOMPARE(selected(view).characters, 1);

    QVERIFY(select(QStringLiteral("text here")));
    QTRY_COMPARE(selected(view).words, 2);
    QCOMPARE(selected(view).characters, 9);

    // Over the end of a line: the break isn't a character.
    b->selectAll();
    QTRY_COMPARE(selected(view).words, 6);
    QCOMPARE(selected(view).characters, 15 + 10 + 10);

    QTextCursor none = b->textCursor();
    none.clearSelection();
    b->setTextCursor(none);
    QTRY_VERIFY(!view->selectionCount());
    // The document's own count was never the selection's.
    QCOMPARE(view->documentCount().words, 5);
  }

  // A paragraph that ends the file has a space after it in the page, where
  // the file's last line break was. It isn't counted; a space that ends a
  // line of code is.
  void aSpaceThatIsOnlyTheFilesLineBreakIsNotCounted() {
    DocumentView *view = open("one two three\n");
    QTextBrowser *b = browserOf(view);
    QTRY_COMPARE(view->documentCount().characters, 13);
    b->selectAll();
    QTRY_VERIFY(view->selectionCount().has_value());
    QCOMPARE(selected(view).characters, 13);

    DocumentView *code = open("```\nabc  \n```\n", QStringLiteral("code.md"));
    browserOf(code)->selectAll();
    QTRY_VERIFY(code->selectionCount().has_value());
    QCOMPARE(selected(code).characters, 5);
  }

  // Selecting a callout's title doesn't count the icon in front of it, or
  // the space that sets it off.
  void anIconIsNotCounted() {
    if(Codicon::family().isEmpty()) QSKIP("the icon font isn't available");
    DocumentView *view = open("> [!NOTE]\n> Mind the gap.\n");
    QTextBrowser *b = browserOf(view);
    b->selectAll();
    QTRY_VERIFY(view->selectionCount().has_value());
    QCOMPARE(selected(view).words, 4);
    QCOMPARE(selected(view).characters, 4 + 13);
    QCOMPARE(selected(view).codePoints, 4 + 13);

    // Started just after the icon, the selection has the space and not the
    // icon: the space still isn't counted. One character further in, there
    // is no space to leave out.
    const int title =
        b->document()->find(QStringLiteral("Note")).selectionStart();
    const auto select = [&](int from, int to) {
      QTextCursor cursor(b->document());
      cursor.setPosition(from);
      cursor.setPosition(to, QTextCursor::KeepAnchor);
      b->setTextCursor(cursor);
    };
    select(title - 1, title + 4);
    QTRY_COMPARE(selected(view).characters, 4);
    select(title, title + 4);
    QTRY_COMPARE(selected(view).characters, 4);
    select(title + 1, title + 4);
    QTRY_COMPARE(selected(view).characters, 3);
    // The space alone is nothing.
    select(title - 1, title);
    QTRY_COMPARE(selected(view).characters, 0);
  }

  // The count follows the file when it changes on disk, and a page read
  // again from the start.
  void theCountFollowsTheFile() {
    DocumentView *view = open("one two three\n");
    QTRY_COMPARE(view->documentCount().words, 3);
    QSignalSpy changed(view, &DocumentView::countsChanged);
    writeFile(dir(), QStringLiteral("doc.md"), "one two three four five\n");
    view->reload();
    QTRY_COMPARE(view->documentCount().words, 5);
    QCOMPARE(changed.size(), 1);
    // Read again with nothing changed: nothing is announced.
    view->reload();
    QTest::qWait(150);
    QCOMPARE(changed.size(), 1);
    // An empty file is nothing.
    writeFile(dir(), QStringLiteral("doc.md"), "");
    view->reload();
    QTRY_COMPARE(view->documentCount().words, 0);
    QCOMPARE(view->documentCount().characters, 0);
  }

  void copyingLeavesMdvsOwnIconsOut() {
    if(Codicon::family().isEmpty()) QSKIP("the icon font isn't available");
    const QString own = QString(QChar(0xEA74));  // the note icon, as text
    DocumentView *view =
        open(QByteArray(
                 "---\ntitle: T\n---\nbefore\n\n> [!NOTE]\n> Mind the gap.\n\n"
                 "> [!WARNING]\n> Careful.\n\nkept ") +
             own.toUtf8() + QByteArray(" here\n"));
    QTextBrowser *b = browserOf(view);
    const auto isPrivate = [](QChar c) {
      return c.unicode() >= 0xE000 && c.unicode() <= 0xF8FF;
    };
    // They are on the page: the bar's arrow, two callouts' icons, and the
    // document's own.
    const QString page = b->toPlainText();
    QCOMPARE(std::count_if(page.cbegin(), page.cend(), isPrivate), 4);

    b->selectAll();
    b->copy();
    const QString copied = QGuiApplication::clipboard()->text();
    QCOMPARE(std::count_if(copied.cbegin(), copied.cend(), isPrivate), 1);
    QVERIFY2(copied.contains(QStringLiteral("kept ") + own +
                             QStringLiteral(" here")),
             qPrintable(copied));
    // Each title starts its line, with nothing left of the icon's space.
    QVERIFY2(copied.contains(QLatin1String("\nNote\nMind the gap.")),
             qPrintable(copied));
    QVERIFY2(copied.contains(QLatin1String("\nWarning\nCareful.")),
             qPrintable(copied));
    QVERIFY2(copied.contains(QLatin1String("Properties (1)")),
             qPrintable(copied));

    // A selection that takes in only the second callout's icon.
    QTextCursor part(b->document());
    part.setPosition(positionOf(view, QStringLiteral("Warning")) - 2);
    part.setPosition(positionOf(view, QStringLiteral("Careful.")) + 8,
                     QTextCursor::KeepAnchor);
    b->setTextCursor(part);
    b->copy();
    QCOMPARE(QGuiApplication::clipboard()->text(),
             QStringLiteral("Warning\nCareful."));
  }

  // Over a callout there is no copy button, though it is a one-cell table
  // like a code block; over code inside one there is, and it copies the code.
  void aCalloutIsNotTakenForACodeBlock() {
    DocumentView *view = open("> [!NOTE]\n> ```\n> x;\n> ```\n\n"
                              "> [!TIP]\n> only text\n",
                              QStringLiteral("doc.md"), 900, 900);
    QCOMPARE(codeBlockHoverPoints(view).size(), 1);
    QCOMPARE(copyCodeBlock(view, 0), QStringLiteral("x;"));
    QToolButton *btn = copyButtonOf(view);
    for(const char *title : {"Note", "Tip", "only text"}) {
      const QRect at = browserOf(view)->cursorRect(
          QTextCursor(browserOf(view)->document()->findBlock(
              positionOf(view, QLatin1String(title)))));
      hover(view, at.center());
      QVERIFY2(!btn->isVisible(), title);
    }
  }

  // True-up after #201: a quote is told from a code block by how its first
  // line is set, which changed when the quote's own element went. Code that
  // opens a quote, and code in a nested quote, each still copy as code.
  void codeInAQuoteCopiesWhereverItIs() {
    DocumentView *view =
        open("> ```c\n> opens();\n> ```\n\n"
             "> outer\n>\n> > ```c\n> > nested();\n> > ```\n\n"
             "> > ```c\n> > opensNested();\n> > ```\n\n> only text\n",
             QStringLiteral("doc.md"), 900, 900);
    QCOMPARE(codeBlockHoverPoints(view).size(), 3);
    QCOMPARE(copyCodeBlock(view, 0), QStringLiteral("opens();"));
    QCOMPARE(copyCodeBlock(view, 1), QStringLiteral("nested();"));
    QCOMPARE(copyCodeBlock(view, 2), QStringLiteral("opensNested();"));
  }

  void eachBlockCopiesItsOwnCode() {
    DocumentView *view =
        open("```\nfirst\n```\n\n> quoted\n>\n> ```js\n> second();\n> ```\n\n"
             "- item\n\n  ```py\n  third = 3\n  ```\n\nplain\n\n    fourth "
             "(indented)\n",
             QStringLiteral("doc.md"), 900, 900);
    QCOMPARE(codeBlockHoverPoints(view).size(), 4);
    QCOMPARE(copyCodeBlock(view, 0), QStringLiteral("first"));
    QCOMPARE(copyCodeBlock(view, 1), QStringLiteral("second();"));
    QCOMPARE(copyCodeBlock(view, 2), QStringLiteral("third = 3"));
    QCOMPARE(copyCodeBlock(view, 3), QStringLiteral("fourth (indented)"));
  }

  void copyingShowsACheckMarkBriefly() {
    DocumentView *view = open("```\ncode\n```\n\n```\nother\n```\n");
    const QList<QPoint> blocks = codeBlockHoverPoints(view);
    QCOMPARE(blocks.size(), 2);
    QToolButton *btn = copyButtonOf(view);

    hover(view, blocks[0]);
    const QString idle = btn->text();
    btn->click();
    const QString confirmed = btn->text();
    QVERIFY(confirmed != idle);
    QTRY_COMPARE_WITH_TIMEOUT(btn->text(), idle, 3000);

    // Moving to another block drops the check mark straight away: it would
    // otherwise claim a block was copied that wasn't.
    btn->click();
    QCOMPARE(btn->text(), confirmed);
    hover(view, blocks[1]);
    QCOMPARE(btn->text(), idle);
  }

  // However the page is scrolled, a visible button is a reachable button.
  void theCopyButtonIsNeverPlacedOffScreen() {
    QByteArray md = "intro\n\n```\n";
    for(int i = 0; i < 60; ++i) md += "line " + QByteArray::number(i) + "\n";
    md += "```\n\nmiddle\n\n```\nshort\n```\n\n" + longDocument(3, 4);
    DocumentView *view = open(md);
    QToolButton *btn = copyButtonOf(view);
    QWidget *vp = browserOf(view)->viewport();
    QScrollBar *bar = vbarOf(view);
    int shown = 0;
    for(int v = 0; v <= bar->maximum(); v += 11) {
      bar->setValue(v);
      for(int y = 1; y < vp->height(); y += 7) {
        hover(view, QPoint(vp->width() / 2, y));
        if(!btn->isVisible()) continue;
        ++shown;
        QVERIFY2(vp->rect().contains(btn->geometry()),
                 qPrintable(QStringLiteral("scroll %1, pointer y %2: button at "
                                           "y %3..%4 in a %5px viewport")
                                .arg(v)
                                .arg(y)
                                .arg(btn->y())
                                .arg(btn->geometry().bottom())
                                .arg(vp->height())));
      }
    }
    QVERIFY(shown > 100);
  }

  // In a block taller than the window, the button rides the top edge.
  void theCopyButtonStaysReachableInATallBlock() {
    QByteArray md = "```\n";
    for(int i = 0; i < 80; ++i) md += "line " + QByteArray::number(i) + "\n";
    md += "```\n";
    DocumentView *view = open(md);
    vbarOf(view)->setValue(vbarOf(view)->maximum() / 2);
    QWidget *vp = browserOf(view)->viewport();
    hover(view, vp->rect().center());
    QToolButton *btn = copyButtonOf(view);
    QVERIFY(btn->isVisible());
    QVERIFY(btn->y() >= 0 && btn->y() < 20);
    btn->click();
    const QString text = QGuiApplication::clipboard()->text();
    QVERIFY(text.startsWith(QStringLiteral("line 0\n")));
    QVERIFY(text.endsWith(QStringLiteral("line 79")));
  }

  void theCopyButtonFollowsAWideBlockWhenTheWindowIsNarrow() {
    const QByteArray wide(400, 'w');
    DocumentView *view =
        open("```\n" + wide + "\n```\n", QStringLiteral("doc.md"), 400, 400);
    const QList<QPoint> blocks = codeBlockHoverPoints(view);
    QCOMPARE(blocks.size(), 1);
    hover(view, blocks[0]);
    QToolButton *btn = copyButtonOf(view);
    QVERIFY(btn->isVisible());
    QVERIFY(browserOf(view)->viewport()->rect().contains(btn->geometry()));
    btn->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), QString::fromLatin1(wide));
  }

  void theCopyButtonIsDroppedWhenTheDocumentReloads() {
    DocumentView *view = open("```\nold code\n```\n");
    const QList<QPoint> blocks = codeBlockHoverPoints(view);
    QCOMPARE(blocks.size(), 1);
    hover(view, blocks[0]);
    QToolButton *btn = copyButtonOf(view);
    QVERIFY(btn->isVisible());

    QVERIFY(view->loadFile(
        writeFile(dir(), QStringLiteral("doc.md"), "just a paragraph now\n")));
    QTest::qWait(60);
    QVERIFY2(!btn->isVisible(), "the block it belonged to no longer exists");
    QCOMPARE(codeBlockHoverPoints(view).size(), 0);
  }

  void theCopyButtonTakesTheThemesColours() {
    DocumentView *view = open("```\ncode\n```\n");
    const QString before = copyButtonOf(view)->styleSheet();
    QVERIFY(!before.isEmpty());
    QSettings().setValue(QStringLiteral("theme/followSystem"), false);
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("blackboard"));
    ContentTheme::active().reload();
    view->refresh();
    QVERIFY(copyButtonOf(view)->styleSheet() != before);
  }
};

MDV_TEST_MAIN(TestDocumentView)
#include "tst_documentview.moc"
