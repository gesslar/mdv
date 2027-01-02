// The application window (src/MainWindow.*): window title and status bar,
// the recent-files list, when File-menu entries are available, keyboard
// actions, and how files reach it (links, drops, the outline toggle).

#include <QAbstractButton>
#include <algorithm>
#include <optional>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDropEvent>
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QStyleHints>
#include <QStyleOptionSlider>
#include <QTabBar>
#include <QTextBrowser>
#include <QTimer>
#include <QtMath>

#include "AboutDialog.h"
#include "ChromeStyle.h"
#include "DocumentHarness.h"
#include "EditorArea.h"
#include "EditorGroup.h"
#include "ExternalEditor.h"
#include "FilePath.h"
#include "FindBar.h"
#include "JumpScrollBar.h"
#include "MainWindow.h"
#include "OutlinePanel.h"
#include "OverlayScrollBar.h"
#include "TestSupport.h"
#include "TextCount.h"
#include "Watermark.h"

using namespace mdvtest;

namespace {

// What Qt actually paints for a menu entry / tab / button label: a single
// "&" marks a keyboard mnemonic and is not shown; "&&" shows one "&".
QString asDisplayed(const QString &label) {
  QString out;
  for(int i = 0; i < label.size(); ++i) {
    if(label[i] == QLatin1Char('&')) {
      if(i + 1 < label.size() && label[i + 1] == QLatin1Char('&')) {
        out += QLatin1Char('&');
        ++i;
      }
      continue;
    }
    out += label[i];
  }
  return out;
}

QString plain(QString label) { return label.remove(QLatin1Char('&')); }

}  // namespace

Q_DECLARE_METATYPE(mdv::TextCount)

class TestMainWindow : public QObject {
  Q_OBJECT

  QString m_dir;
  int m_serial = 0;
  QPointer<MainWindow> m_window;
  // The documents handed to the editor, and how it says that went.
  QStringList m_edited;
  ExternalEditor::Outcome m_editing;
  // The documents whose folder was asked for.
  QStringList m_foldersOpened;

  QString file(const QString &name, const QByteArray &content = QByteArray()) {
    return writeFile(m_dir, name,
                     content.isEmpty() ? "# " + name.toUtf8() + "\n\nbody\n"
                                       : content);
  }

  MainWindow *window() {
    if(!m_window) {
      m_window = new MainWindow;
      m_window->show();
      if(!QTest::qWaitForWindowExposed(m_window))
        qFatal("window never exposed");
    }
    return m_window;
  }

  // Close the window and start a new one, as quitting and relaunching would.
  void relaunch() {
    delete m_window;
    settle();
  }

  static void settle() {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTest::qWait(20);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  EditorArea *area() { return window()->findChild<EditorArea *>(); }
  EditorGroup *group() { return area()->activeGroup(); }

  QMenu *menu(const QString &title) {
    for(QMenu *m : window()->findChildren<QMenu *>())
      if(plain(m->title()) == title) return m;
    return nullptr;
  }

  QAction *menuAction(const QString &menuTitle, const QString &text) {
    QMenu *m = menu(menuTitle);
    if(!m) return nullptr;
    for(QAction *a : m->actions())
      if(plain(a->text()) == text) return a;
    return nullptr;
  }

  // The action a keyboard shortcut is bound to, wherever it lives.
  QAction *actionFor(const QKeySequence &keys) {
    for(QAction *a : window()->findChildren<QAction *>())
      if(a->shortcuts().contains(keys)) return a;
    return nullptr;
  }

  // The File menu as the user would find it on opening it.
  QAction *fileAction(const QString &text) {
    emit menu(QStringLiteral("File"))->aboutToShow();
    return menuAction(QStringLiteral("File"), text);
  }

  // The entries of File ▸ Open Recent, as shown (files only).
  QStringList recentEntries() {
    QMenu *recent = menu(QStringLiteral("Open Recent"));
    emit recent->aboutToShow();
    QStringList names;
    for(QAction *a : recent->actions()) {
      if(a->isSeparator()) continue;
      const QString t = plain(a->text());
      if(t == QLatin1String("Reopen All") ||
         t == QLatin1String("Clear Recently Opened"))
        continue;
      names << asDisplayed(a->text());
    }
    return names;
  }

  QAction *recentAction(const QString &text) {
    QMenu *recent = menu(QStringLiteral("Open Recent"));
    emit recent->aboutToShow();
    for(QAction *a : recent->actions())
      if(plain(a->text()) == text) return a;
    return nullptr;
  }

  QToolButton *statusButton() {
    return window()->statusBar()->findChild<QToolButton *>();
  }

  QStringList tabNames() {
    QStringList names;
    for(int i = 0; i < group()->count(); ++i) names << group()->tabText(i);
    return names;
  }

  QAbstractButton *tabButton(int index) {
    const auto side = QTabBar::ButtonPosition(group()->style()->styleHint(
        QStyle::SH_TabBar_CloseButtonPosition, nullptr, group()->tabBar()));
    return qobject_cast<QAbstractButton *>(
        group()->tabBar()->tabButton(index, side));
  }

private slots:
  void init() {
    resetState();
    // No test in this file starts a real editor: this stands in for it.
    m_edited.clear();
    m_editing = {};
    ExternalEditor::setOpener([this](const QString &path) {
      m_edited << path;
      return m_editing;
    });
    // Nor a file manager.
    m_foldersOpened.clear();
    MainWindow::setFolderOpener([this](const QString &path) {
      m_foldersOpened << path;
    });
    m_dir = sandbox().path() + QStringLiteral("/window%1").arg(++m_serial);
    QDir().mkpath(m_dir);
  }

  void cleanup() {
    settle();
    if(const QString wrong = pagesLeftOver(); !wrong.isEmpty())
      QTest::qFail(qPrintable(wrong), __FILE__, __LINE__);
    if(const QString wrong = documentsOutsideTabs(); !wrong.isEmpty())
      QTest::qFail(qPrintable(wrong), __FILE__, __LINE__);
    delete m_window;
    settle();
    ExternalEditor::setOpener({});
    MainWindow::setFolderOpener({});
    if(const QString wrong = documentsLeftOver(); !wrong.isEmpty())
      QTest::qFail(qPrintable(wrong), __FILE__, __LINE__);
  }

  // === Title and status bar ==============================================

  void anEmptyWindowSaysSo() {
    QCOMPARE(window()->windowTitle(), QStringLiteral("mdv"));
    QCOMPARE(statusButton()->text(), QStringLiteral("No file open."));
    QVERIFY(!statusButton()->isEnabled());
  }

  void anEmptyGroupShowsTheWatermark() {
    auto *mark = group()->findChild<Watermark *>();
    QVERIFY(mark);
    QVERIFY(mark->isVisible());
    QCOMPARE(mark->size(), group()->size());
    QVERIFY(mark->accessibleName().contains(QStringLiteral("Open a Document")));
    QVERIFY(
        mark->accessibleName().contains(QStringLiteral("Open Preferences")));

    window()->openFile(file(QStringLiteral("a.md")));
    QVERIFY(!mark->isVisible());
    area()->closeAllEverywhere();
    settle();
    QVERIFY(mark->isVisible());
  }

  void theWatermarkOffersReopenAllOnlyWithRecentFiles() {
    auto *mark = group()->findChild<Watermark *>();
    const QString reopen = QStringLiteral("Reopen All Documents");
    QVERIFY(!mark->accessibleName().contains(reopen));
    window()->openFile(file(QStringLiteral("a.md")));
    area()->closeAllEverywhere();
    settle();
    QVERIFY(mark->accessibleName().contains(reopen));
  }

  void aNewSplitShowsTheWatermarkToo() {
    window()->openFile(file(QStringLiteral("a.md")));
    actionFor(QKeySequence(QStringLiteral("Ctrl+\\")))->trigger();
    settle();
    auto *mark = group()->findChild<Watermark *>();
    QVERIFY(mark->isVisible());
    QVERIFY(mark->accessibleName().contains(QStringLiteral("Open a Document")));
  }

  void keyCapsSplitAShortcut() {
#ifdef Q_OS_MACOS
    QCOMPARE(Watermark::keyCaps(QKeySequence(QStringLiteral("Ctrl+Shift+O"))),
             QStringList({QString(QChar(0x21E7)), QString(QChar(0x2318)),
                          QStringLiteral("O")}));
#else
    QCOMPARE(Watermark::keyCaps(QKeySequence(QStringLiteral("Ctrl+Shift+O"))),
             QStringList({"Ctrl", "Shift", "O"}));
    QCOMPARE(Watermark::keyCaps(QKeySequence(Qt::CTRL | Qt::Key_Comma)),
             QStringList({"Ctrl", ","}));
#endif
    QCOMPARE(Watermark::keyCaps(QKeySequence()), QStringList());
  }

  void theTitleAndStatusBarNameTheCurrentFile() {
    const QString a = file(QStringLiteral("alpha.md"));
    const QString b = file(QStringLiteral("beta.md"));
    DocumentView *da = window()->openFile(a);
    QVERIFY(da);
    QCOMPARE(window()->windowTitle(), QString::fromUtf8("alpha.md — mdv"));
    QCOMPARE(asDisplayed(statusButton()->text()),
             QDir::toNativeSeparators(da->filePath()));
    QVERIFY(statusButton()->isEnabled());

    window()->openFile(b);
    QCOMPARE(window()->windowTitle(), QString::fromUtf8("beta.md — mdv"));
    group()->setCurrentIndex(0);
    QCOMPARE(window()->windowTitle(), QString::fromUtf8("alpha.md — mdv"));
    QCOMPARE(asDisplayed(statusButton()->text()),
             QDir::toNativeSeparators(da->filePath()));

    group()->closeTab(0);
    group()->closeTab(0);
    settle();
    QCOMPARE(window()->windowTitle(), QStringLiteral("mdv"));
    QCOMPARE(statusButton()->text(), QStringLiteral("No file open."));
    QVERIFY(!statusButton()->isEnabled());
  }

  QColor pathColor() {
    statusButton()->ensurePolished();
    return statusButton()->palette().color(QPalette::ButtonText);
  }

  // Right-click the path: can the folder be opened? Empty if the menu lacks it.
  std::optional<bool> canOpenFolder() {
    std::optional<bool> enabled;
    QTimer::singleShot(100, this, [&enabled] {
      auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if(!menu) return;
      for(QAction *a : menu->actions())
        if(a->text() == QLatin1String("Open Containing Folder"))
          enabled = a->isEnabled();
      menu->close();
    });
    emit statusButton() -> customContextMenuRequested(QPoint(5, 5));
    return enabled;
  }

  // The middle button on the path opens the folder the document is in.
  void aMiddleClickOnThePathOpensItsFolder() {
    DocumentView *doc = window()->openFile(file(QStringLiteral("a.md")));
    window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(window()));
    QGuiApplication::clipboard()->setText(QStringLiteral("untouched"));
    QTest::mouseClick(statusButton(), Qt::MiddleButton, {}, QPoint(5, 5));
    QCOMPARE(m_foldersOpened,
             QStringList{QDir::toNativeSeparators(doc->filePath())});
    // And does nothing else: the path is not copied.
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("untouched"));

    // The left button still copies, and opens nothing.
    m_foldersOpened.clear();
    QTest::mouseClick(statusButton(), Qt::LeftButton, {}, QPoint(5, 5));
    QCOMPARE(QGuiApplication::clipboard()->text(),
             QDir::toNativeSeparators(doc->filePath()));
    QVERIFY(m_foldersOpened.isEmpty());
  }

  // Pressed on the path and let go somewhere else, it was thought better of.
  void aMiddleClickLetGoOffThePathOpensNothing() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(window()));
    QTest::mousePress(statusButton(), Qt::MiddleButton, {}, QPoint(5, 5));
    QTest::mouseRelease(statusButton(), Qt::MiddleButton, {}, QPoint(5, -200));
    QVERIFY(m_foldersOpened.isEmpty());
  }

  // As in the menu: no document, no folder; the Help page has none either;
  // and a folder that has gone can't be opened.
  void aMiddleClickOnThePathNeedsAFolderToOpen() {
    window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(window()));
    QTest::mouseClick(statusButton(), Qt::MiddleButton, {}, QPoint(5, 5));
    QVERIFY(m_foldersOpened.isEmpty());

    window()->openFile(QStringLiteral(":/help/help.md"));
    QTest::mouseClick(statusButton(), Qt::MiddleButton, {}, QPoint(5, 5));
    QVERIFY(m_foldersOpened.isEmpty());

    const QString folder = m_dir + QStringLiteral("/going");
    window()->openFile(writeFile(folder, QStringLiteral("b.md"), "# b\n"));
    QVERIFY(QDir(folder).removeRecursively());
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(folder), 3000);
    QTest::mouseClick(statusButton(), Qt::MiddleButton, {}, QPoint(5, 5));
    QVERIFY(m_foldersOpened.isEmpty());
  }

  // On its own, a document has no tab to turn red.
  void thePathTurnsRedWhenTheFileIsDeleted() {
    const QString path = file(QStringLiteral("a.md"));
    DocumentView *doc = window()->openFile(path);
    const QString shown = QDir::toNativeSeparators(doc->filePath());
    const QColor plain = pathColor();
    const QColor red = deletedFileColor(QGuiApplication::palette());
    QCOMPARE(statusButton()->toolTip(), QStringLiteral("Click to copy path"));
    QTest::qWait(50);
    QVERIFY(QFile::remove(path));
    QTRY_COMPARE_WITH_TIMEOUT(pathColor(), red, 3000);
    QCOMPARE(asDisplayed(statusButton()->text()), shown);
    QCOMPARE(statusButton()->toolTip(),
             QStringLiteral("Unable to read ") + shown +
                 QStringLiteral("\nClick to copy path"));
    statusButton()->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), shown);

    // It is about this document only.
    DocumentView *other = window()->openFile(file(QStringLiteral("b.md")));
    QCOMPARE(pathColor(), plain);
    group()->closeTab(group()->indexOf(other));
    settle();
    QCOMPARE(pathColor(), red);

    file(QStringLiteral("a.md"));
    QTRY_COMPARE_WITH_TIMEOUT(pathColor(), plain, 3000);
    QCOMPARE(statusButton()->toolTip(), QStringLiteral("Click to copy path"));
  }

  void theRedPathFollowsThePreference() {
    const QString path = file(QStringLiteral("a.md"));
    window()->openFile(path);
    const QColor plain = pathColor();
    QTest::qWait(50);
    QVERIFY(QFile::remove(path));
    QTRY_VERIFY_WITH_TIMEOUT(pathColor() != plain, 3000);
    QSettings().setValue(QStringLiteral("view/tabStatusColors"), false);
    QMetaObject::invokeMethod(window(), "onPreferencesApplied");
    QCOMPARE(pathColor(), plain);
    QVERIFY(
        statusButton()->toolTip().startsWith(QLatin1String("Unable to read ")));
    QSettings().setValue(QStringLiteral("view/tabStatusColors"), true);
    QMetaObject::invokeMethod(window(), "onPreferencesApplied");
    QVERIFY(pathColor() != plain);
  }

  // Also when the whole folder goes at once.
  void aMissingFolderCantBeOpened() {
    const QString path = writeFile(m_dir + QStringLiteral("/sub"),
                                   QStringLiteral("a.md"), "# a\n");
    DocumentView *doc = window()->openFile(path);
    QTest::qWait(50);
    QCOMPARE(canOpenFolder(), std::optional(true));
    QVERIFY(QFile::remove(path));
    QTRY_COMPARE_WITH_TIMEOUT(doc->fileState(),
                              DocumentView::FileState::Deleted, 3000);
    QCOMPARE(canOpenFolder(), std::optional(true));  // it is still there
    QVERIFY(QFileInfo(path).dir().removeRecursively());
    QCOMPARE(canOpenFolder(), std::optional(false));
  }

  void theTitleFollowsTheActiveGroup() {
    window()->openFile(file(QStringLiteral("left.md")));
    area()->splitActive(EditorArea::Right);
    QCOMPARE(window()->windowTitle(), QStringLiteral("mdv"));  // empty group
    window()->openFile(file(QStringLiteral("right.md")));
    QCOMPARE(window()->windowTitle(), QString::fromUtf8("right.md — mdv"));
  }

  void clickingTheStatusBarCopiesThePath() {
    DocumentView *doc = window()->openFile(file(QStringLiteral("a.md")));
    QGuiApplication::clipboard()->setText(QStringLiteral("<untouched>"));
    statusButton()->click();
    QCOMPARE(QGuiApplication::clipboard()->text(),
             QDir::toNativeSeparators(doc->filePath()));
    QCOMPARE(window()->statusBar()->currentMessage(),
             QStringLiteral("Path copied to clipboard"));
  }

  // A file name is shown as it is spelled, wherever it appears. ("&" is the
  // awkward one: Qt reads it as "underline the next letter".)
  void anAmpersandInAFileNameIsShown() {
    DocumentView *doc = window()->openFile(file(QStringLiteral("Q&A.md")));
    QVERIFY(doc);
    QCOMPARE(window()->windowTitle(), QString::fromUtf8("Q&A.md — mdv"));
    QCOMPARE(asDisplayed(group()->tabText(0)), QStringLiteral("Q&A.md"));
    QCOMPARE(recentEntries(), QStringList({"Q&A.md"}));
    QCOMPARE(asDisplayed(statusButton()->text()),
             QDir::toNativeSeparators(doc->filePath()));
  }

  // === Recent files ======================================================

  void recentFilesAreListedMostRecentFirst() {
    QVERIFY(recentEntries().isEmpty());
    const QString a = file(QStringLiteral("a.md"));
    window()->openFile(a);
    window()->openFile(file(QStringLiteral("b.md")));
    window()->openFile(file(QStringLiteral("c.md")));
    QCOMPARE(recentEntries(), QStringList({"c.md", "b.md", "a.md"}));
    // Opening one again moves it to the front without duplicating it.
    window()->openFile(a);
    QCOMPARE(recentEntries(), QStringList({"a.md", "c.md", "b.md"}));
    // Each entry says where the file lives.
    QCOMPARE(recentAction(QStringLiteral("a.md"))->toolTip(),
             QDir::toNativeSeparators(QFileInfo(a).canonicalFilePath()));
  }

  // Where letter case doesn't tell files apart (Windows, and macOS as it
  // comes), one file asked for in three spellings is one tab and one entry,
  // under the name the disk has for it.
  void aFileIsTheSameHoweverItsNameIsCased() {
    const QString path = file(QStringLiteral("CaseTest.md"));
    const QFileInfo info(path);
    const QString lower = info.dir().filePath(QStringLiteral("casetest.md"));
    const QString upper = info.dir().filePath(QStringLiteral("CASETEST.MD"));
    if(!QFileInfo::exists(lower))
      QSKIP("letter case tells files apart on this file system");

    DocumentView *doc = window()->openFile(lower);
    QVERIFY(doc);
    QCOMPARE(QFileInfo(doc->filePath()).fileName(),
             QStringLiteral("CaseTest.md"));
    QCOMPARE(window()->openFile(upper), doc);
    QCOMPARE(window()->openFile(path), doc);
    QCOMPARE(tabNames(), QStringList({"CaseTest.md"}));
    QCOMPARE(recentEntries(), QStringList({"CaseTest.md"}));
  }

  // A list kept by an older mdv can name a file in another letter case. When
  // the file is opened, that entry is replaced, and the others stay.
  void anOlderSpellingInRecentFilesIsReplaced() {
    const QString path = file(QStringLiteral("CaseTest.md"));
    const QString other = file(QStringLiteral("other.md"));
    // As an older mdv would have kept it: the folder as the disk spells it
    // (on macOS the temporary folder is reached through a link), and only
    // the name in another case.
    const QString upper = QFileInfo(mdv::canonicalPath(path))
                              .dir()
                              .filePath(QStringLiteral("CASETEST.MD"));
    if(!QFileInfo::exists(upper))
      QSKIP("letter case tells files apart on this file system");
    window()->openFile(other);
    relaunch();
    QSettings().setValue(QStringLiteral("recentFiles"),
                         QStringList({upper, mdv::canonicalPath(other)}));
    relaunch();
    QCOMPARE(recentEntries(), QStringList({"CASETEST.MD", "other.md"}));

    QVERIFY(window()->openFile(path));
    QCOMPARE(recentEntries(), QStringList({"CaseTest.md", "other.md"}));
  }

  // Where a folder tells letter cases apart, two files that differ only in
  // case are two entries.
  void filesThatDifferOnlyInCaseAreBothRecent() {
    const QString lower = file(QStringLiteral("twins.md"));
    const QString upper =
        QFileInfo(lower).dir().filePath(QStringLiteral("TWINS.MD"));
    if(QFileInfo::exists(upper))
      QSKIP("letter case doesn't tell files apart on this file system");
    file(QStringLiteral("TWINS.MD"));
    window()->openFile(lower);
    window()->openFile(upper);
    QCOMPARE(recentEntries(), QStringList({"TWINS.MD", "twins.md"}));
  }

  void recentFilesSurviveARestart() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    relaunch();
    QCOMPARE(recentEntries(), QStringList({"b.md", "a.md"}));
    // Nothing is reopened by itself, though.
    QCOMPARE(group()->count(), 0);
  }

  void theRecentListKeepsTheLastTen() {
    for(int i = 1; i <= 13; ++i)
      window()->openFile(file(QStringLiteral("f%1.md").arg(i)));
    const QStringList recent = recentEntries();
    QCOMPARE(recent.size(), 10);
    QCOMPARE(recent.first(), QStringLiteral("f13.md"));
    QCOMPARE(recent.last(), QStringLiteral("f4.md"));
  }

  void choosingARecentFileOpensIt() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    group()->closeAll();
    settle();
    recentAction(QStringLiteral("a.md"))->trigger();
    QCOMPARE(tabNames(), QStringList({"a.md"}));
    QCOMPARE(recentEntries(), QStringList({"a.md", "b.md"}));
  }

  // A recent file that has since been deleted: say so, and stop listing it.
  void aVanishedRecentFileIsDroppedFromTheList() {
    window()->openFile(file(QStringLiteral("keep.md")));
    const QString gone = file(QStringLiteral("gone.md"));
    window()->openFile(gone);
    group()->closeAll();
    settle();
    QVERIFY(QFile::remove(gone));

    bool warned = false;
    answerNextMessageBox(QMessageBox::Ok, &warned);
    recentAction(QStringLiteral("gone.md"))->trigger();
    QVERIFY(warned);
    QCOMPARE(group()->count(), 0);
    QCOMPARE(recentEntries(), QStringList({"keep.md"}));
    relaunch();
    QCOMPARE(recentEntries(), QStringList({"keep.md"}));
  }

  // "Reopen All" restores the whole list, ending on the most recent file.
  void reopenAllOpensEveryRecentFile() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    window()->openFile(file(QStringLiteral("c.md")));
    relaunch();
    recentAction(QStringLiteral("Reopen All"))->trigger();
    QCOMPARE(tabNames(), QStringList({"a.md", "b.md", "c.md"}));
    QCOMPARE(group()->currentDocument()->displayName(), QStringLiteral("c.md"));
    // The list is unchanged by it.
    QCOMPARE(recentEntries(), QStringList({"c.md", "b.md", "a.md"}));
  }

  // Ctrl+Shift+T does the same with the menus closed, after a fresh start.
  void ctrlShiftTReopensEveryRecentFile() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    relaunch();
    window()->activateWindow();
    QTRY_VERIFY(QApplication::activeWindow() == window());
    QCOMPARE(group()->count(), 0);
    QTest::keyClick(window(), Qt::Key_T,
                    Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(tabNames(), QStringList({"a.md", "b.md"}));
    QCOMPARE(group()->currentDocument()->displayName(), QStringLiteral("b.md"));
    // It is the menu's Reopen All entry, with its shortcut shown there.
    QCOMPARE(recentAction(QStringLiteral("Reopen All"))->shortcut(),
             QKeySequence(QStringLiteral("Ctrl+Shift+T")));
  }

  void clearingRecentFilesEmptiesTheList() {
    window()->openFile(file(QStringLiteral("a.md")));
    recentAction(QStringLiteral("Clear Recently Opened"))->trigger();
    QVERIFY(recentEntries().isEmpty());
    QVERIFY(!fileAction(QStringLiteral("Open Recent"))->isEnabled());
    relaunch();
    QVERIFY(recentEntries().isEmpty());
    // Open tabs are not affected by clearing the list.
    window()->openFile(file(QStringLiteral("b.md")));
    recentAction(QStringLiteral("Clear Recently Opened"))->trigger();
    QCOMPARE(group()->count(), 1);
  }

  // === File menu availability ============================================

  void fileMenuEntriesAreOfferedOnlyWhenTheyApply() {
    QVERIFY(!fileAction(QStringLiteral("Close Tab"))->isEnabled());
    QVERIFY(!fileAction(QStringLiteral("Close All in Group"))->isEnabled());
    QVERIFY(!fileAction(QStringLiteral("Close All Tabs"))->isEnabled());
    QVERIFY(!fileAction(QStringLiteral("Reopen Closed Tab"))->isEnabled());
    QVERIFY(!fileAction(QStringLiteral("Open Recent"))->isEnabled());
    QVERIFY(fileAction(QStringLiteral("Open..."))->isEnabled());
    QVERIFY(fileAction(QStringLiteral("Quit"))->isEnabled());

    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    QVERIFY(fileAction(QStringLiteral("Close Tab"))->isEnabled());
    QVERIFY(fileAction(QStringLiteral("Close All in Group"))->isEnabled());
    QVERIFY(fileAction(QStringLiteral("Close All Tabs"))->isEnabled());
    QVERIFY(fileAction(QStringLiteral("Open Recent"))->isEnabled());

    // Only pinned tabs left: the bulk closes would do nothing.
    a->setPinned(true);
    QVERIFY(fileAction(QStringLiteral("Close Tab"))->isEnabled());
    QVERIFY(!fileAction(QStringLiteral("Close All in Group"))->isEnabled());
    QVERIFY(!fileAction(QStringLiteral("Close All Tabs"))->isEnabled());

    group()->closeTab(0);
    settle();
    QVERIFY(fileAction(QStringLiteral("Reopen Closed Tab"))->isEnabled());
    QVERIFY(!fileAction(QStringLiteral("Close Tab"))->isEnabled());
  }

  // The keyboard shortcut only fires while its menu entry is enabled, and
  // nobody opens the File menu before pressing a shortcut — so the entries
  // have to be right *without* the menu having been shown.
  void pinningUpdatesTheShortcutsWithoutOpeningTheMenu() {
    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    QAction *closeGroup = menuAction(QStringLiteral("File"),
                                     QStringLiteral("Close All in Group"));
    QVERIFY(closeGroup->isEnabled());
    a->setPinned(true);
    QVERIFY(!closeGroup->isEnabled());
    a->setPinned(false);
    QVERIFY(closeGroup->isEnabled());
  }

  void reopenIsAvailableRightAfterClosingABackgroundTab() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    window()->openFile(file(QStringLiteral("c.md")));
    group()->setCurrentIndex(0);
    QAction *reopen =
        menuAction(QStringLiteral("File"), QStringLiteral("Reopen Closed Tab"));
    emit menu(QStringLiteral("File"))->aboutToShow();
    QVERIFY(!reopen->isEnabled());

    // Close a tab that isn't the one being read, with its × button.
    tabButton(2)->click();
    settle();
    QCOMPARE(tabNames(), QStringList({"a.md", "b.md"}));
    QVERIFY(reopen->isEnabled());
  }

  void closeTabIsAvailableOnAFreshWindowWithAFile() {
    // No File menu shown at any point: straight to the shortcut.
    window()->openFile(file(QStringLiteral("a.md")));
    QAction *close = actionFor(QKeySequence(Qt::CTRL | Qt::Key_W));
    QVERIFY(close);
    QVERIFY(close->isEnabled());
    close->trigger();
    settle();
    QVERIFY(window()->isVisible());
    QCOMPARE(area()->documentCount(), 0);
  }

  // === Keyboard actions ==================================================

  void closeTabClosesTheCurrentTab() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    window()->openFile(file(QStringLiteral("c.md")));
    group()->setCurrentIndex(1);
    actionFor(QKeySequence(Qt::CTRL | Qt::Key_W))->trigger();
    settle();
    QCOMPARE(tabNames(), QStringList({"a.md", "c.md"}));
  }

  void closingTheLastDocumentLeavesAnEmptyWindow() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    QTest::keyClick(window(), Qt::Key_W, Qt::ControlModifier);
    settle();
    QVERIFY(window()->isVisible());
    QCOMPARE(tabNames(), QStringList({"a.md"}));
    QTest::keyClick(window(), Qt::Key_W, Qt::ControlModifier);
    settle();
    QVERIFY(window()->isVisible());
    QCOMPARE(area()->documentCount(), 0);
  }

  void theLastTabsCloseButtonLeavesAnEmptyWindow() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    tabButton(0)->click();
    settle();
    QVERIFY(window()->isVisible());
    QCOMPARE(tabNames(), QStringList({"b.md"}));
    tabButton(0)->click();
    settle();
    QVERIFY(window()->isVisible());
    QCOMPARE(area()->documentCount(), 0);
  }

  void theLastTabsMenuCloseLeavesAnEmptyWindow() {
    window()->openFile(file(QStringLiteral("a.md")));
    QMenu menu;
    group()->populateTabContextMenu(&menu, group()->documentAt(0));
    for(QAction *a : menu.actions())
      if(plain(a->text()) == QStringLiteral("Close")) a->trigger();
    settle();
    QVERIFY(window()->isVisible());
    QCOMPARE(area()->documentCount(), 0);
  }

  void closeAllLeavesAnEmptyWindow() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    area()->closeAllEverywhere();
    settle();
    QVERIFY(window()->isVisible());
    QCOMPARE(area()->documentCount(), 0);
  }

  void reopenClosedTabBringsItBack() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    actionFor(QKeySequence(Qt::CTRL | Qt::Key_W))->trigger();
    settle();
    QAction *reopen = actionFor(QKeySequence(QStringLiteral("Ctrl+T")));
    QVERIFY(reopen);
    QVERIFY(reopen->isEnabled());
    reopen->trigger();
    QCOMPARE(tabNames(), QStringList({"a.md", "b.md"}));
  }

  // A window that has just started has closed nothing, and Ctrl+T walks
  // back through what was open before it: Open Recent, most recent first.
  void reopenClosedTabBringsBackRecentFilesAfterAFreshStart() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    window()->openFile(file(QStringLiteral("c.md")));
    relaunch();
    QCOMPARE(area()->documentCount(), 0);
    QAction *reopen = actionFor(QKeySequence(QStringLiteral("Ctrl+T")));
    QVERIFY(reopen->isEnabled());
    QTest::keyClick(window(), Qt::Key_T, Qt::ControlModifier);
    QCOMPARE(tabNames(), QStringList({"c.md"}));
    QTest::keyClick(window(), Qt::Key_T, Qt::ControlModifier);
    QTest::keyClick(window(), Qt::Key_T, Qt::ControlModifier);
    QCOMPARE(tabNames(), QStringList({"c.md", "b.md", "a.md"}));
    // Every one is back, and there is nothing more to bring.
    QVERIFY(!reopen->isEnabled());
    QTest::keyClick(window(), Qt::Key_T, Qt::ControlModifier);
    QCOMPARE(area()->documentCount(), 3);
  }

  // What was closed in this window comes first, and only then the rest.
  void reopenClosedTabTakesThisWindowsClosedTabsFirst() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    relaunch();
    window()->openFile(file(QStringLiteral("c.md")));
    window()->openFile(file(QStringLiteral("a.md")));
    actionFor(QKeySequence(Qt::CTRL | Qt::Key_W))->trigger();  // closes a.md
    settle();
    QAction *reopen = actionFor(QKeySequence(QStringLiteral("Ctrl+T")));
    reopen->trigger();
    QCOMPARE(tabNames(), QStringList({"c.md", "a.md"}));
    // One that is open is passed over: b.md is the only one left.
    QVERIFY(reopen->isEnabled());
    reopen->trigger();
    QCOMPARE(tabNames(), QStringList({"c.md", "a.md", "b.md"}));
    QVERIFY(!reopen->isEnabled());
  }

  // With nothing in Open Recent either, there is nothing to reopen.
  void reopenClosedTabIsOffWithNothingToBringBack() {
    QAction *reopen = actionFor(QKeySequence(QStringLiteral("Ctrl+T")));
    QVERIFY(!reopen->isEnabled());
    window()->openFile(file(QStringLiteral("a.md")));
    QVERIFY(!reopen->isEnabled());
  }

  // A recent file that has gone is reported as it is from Open Recent, and
  // taken off the list.
  void reopenClosedTabSaysSoWhenTheRecentFileHasGone() {
    const QString gone = file(QStringLiteral("gone.md"));
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(gone);
    relaunch();
    QVERIFY(QFile::remove(gone));
    bool warned = false;
    answerNextMessageBox(QMessageBox::Ok, &warned);
    actionFor(QKeySequence(QStringLiteral("Ctrl+T")))->trigger();
    QVERIFY(warned);
    QCOMPARE(area()->documentCount(), 0);
    QCOMPARE(recentEntries(), QStringList({"a.md"}));
    actionFor(QKeySequence(QStringLiteral("Ctrl+T")))->trigger();
    QCOMPARE(tabNames(), QStringList({"a.md"}));
  }

  void closeAllShortcutsRespectPins() {
    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    a->setPinned(true);
    area()->splitActive(EditorArea::Right);
    window()->openFile(file(QStringLiteral("c.md")));
    window()->openFile(file(QStringLiteral("d.md")));
    QCOMPARE(area()->findChildren<EditorGroup *>().size(), 2);

    // Close All in Group: only the active (right-hand) group.
    actionFor(QKeySequence(QStringLiteral("Ctrl+Shift+W")))->trigger();
    settle();
    QCOMPARE(area()->findChildren<EditorGroup *>().size(), 1);
    QCOMPARE(tabNames(), QStringList({"a.md", "b.md"}));

    actionFor(QKeySequence(QStringLiteral("Ctrl+Alt+Shift+W")))->trigger();
    settle();
    QCOMPARE(tabNames(), QStringList({"a.md"}));
  }

  void tabNavigationShortcutsWork() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->openFile(file(QStringLiteral("b.md")));
    window()->openFile(file(QStringLiteral("c.md")));
    actionFor(QKeySequence(QStringLiteral("Ctrl+PgDown")))->trigger();
    QCOMPARE(group()->currentIndex(), 0);
    actionFor(QKeySequence(QStringLiteral("Ctrl+PgUp")))->trigger();
    QCOMPARE(group()->currentIndex(), 2);
    actionFor(QKeySequence(QStringLiteral("Ctrl+Shift+PgUp")))->trigger();
    QCOMPARE(tabNames(), QStringList({"a.md", "c.md", "b.md"}));
    actionFor(QKeySequence(QStringLiteral("Ctrl+Shift+PgDown")))->trigger();
    QCOMPARE(tabNames(), QStringList({"a.md", "b.md", "c.md"}));
  }

  void splitShortcutsAddAGroup() {
    window()->openFile(file(QStringLiteral("a.md")));
    EditorGroup *first = group();
    actionFor(QKeySequence(QStringLiteral("Ctrl+\\")))->trigger();
    QTest::qWait(30);
    QCOMPARE(area()->findChildren<EditorGroup *>().size(), 2);
    EditorGroup *right = group();
    QVERIFY(right->mapTo(area(), QPoint(0, 0)).x() >
            first->mapTo(area(), QPoint(0, 0)).x());

    actionFor(QKeySequence(QStringLiteral("Ctrl+Shift+\\")))->trigger();
    QTest::qWait(30);
    QCOMPARE(area()->findChildren<EditorGroup *>().size(), 3);
    QVERIFY(group()->mapTo(area(), QPoint(0, 0)).y() >
            right->mapTo(area(), QPoint(0, 0)).y());
  }

  // File ends: ... | Preferences... | Quit — Preferences in a group of its own,
  // directly above Quit.
  void preferencesIsInTheFileMenuAboveQuit() {
    QStringList tail;
    const QList<QAction *> actions = menu(QStringLiteral("File"))->actions();
    for(const QAction *a : actions.mid(qMax(0, actions.size() - 4)))
      tail << (a->isSeparator() ? QStringLiteral("|") : plain(a->text()));
    QCOMPARE(tail,
             (QStringList{QStringLiteral("|"), QStringLiteral("Preferences..."),
                          QStringLiteral("|"), QStringLiteral("Quit")}));
    QVERIFY(fileAction(QStringLiteral("Preferences..."))->isEnabled());
  }

  void helpOpensAsADocument() {
    QAction *help =
        menuAction(QStringLiteral("Help"), QStringLiteral("mdv Help"));
    QVERIFY(help);
    help->trigger();
    settle();
    QCOMPARE(tabNames(), QStringList({"Help"}));
    QCOMPARE(window()->windowTitle(), QString::fromUtf8("Help — mdv"));
    QCOMPARE(statusButton()->text(), QStringLiteral("Help"));
    QVERIFY(!statusButton()->isEnabled());
    QVERIFY(browserOf(group()->documentAt(0))
                ->toPlainText()
                .contains(QStringLiteral("Keyboard shortcuts")));
    QVERIFY(recentEntries().isEmpty());

    // Asking again goes to the same tab.
    help->trigger();
    settle();
    QCOMPARE(group()->count(), 1);
  }

  void reloadReadsTheFileAgain_data() {
    QTest::addColumn<QKeyCombination>("keys");
    QTest::newRow("Ctrl+R") << QKeyCombination(Qt::CTRL, Qt::Key_R);
    QTest::newRow("F5") << QKeyCombination(Qt::Key_F5);
  }

  // Also with watching off, which is when it matters most.
  void reloadReadsTheFileAgain() {
    QFETCH(QKeyCombination, keys);
    QAction *reload =
        menuAction(QStringLiteral("View"), QStringLiteral("Reload"));
    QVERIFY(reload);
    QVERIFY(!reload->isEnabled());

    const QString path = file(QStringLiteral("a.md"));
    DocumentView *doc = window()->openFile(path);
    QVERIFY(reload->isEnabled());
    doc->setWatching(false);
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("# Changed\n");
    f.close();
    QTest::qWait(300);
    QVERIFY(!browserOf(doc)->toPlainText().contains(QLatin1String("Changed")));

    window()->activateWindow();
    QTRY_VERIFY(QApplication::activeWindow() == window());
    QTest::keyClick(window(), keys.key(), keys.keyboardModifiers());
    QVERIFY(browserOf(doc)->toPlainText().contains(QLatin1String("Changed")));
    QVERIFY(!doc->isWatching());
  }

  void reloadingAMissingFileKeepsThePage() {
    const QString path = file(QStringLiteral("a.md"));
    DocumentView *doc = window()->openFile(path);
    const QString before = browserOf(doc)->toPlainText();
    QVERIFY(QFile::remove(path));
    QString message;
    QTimer::singleShot(200, window(), [&] {
      if(auto *box =
             qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
        message = box->text();
        box->reject();
      }
    });
    menuAction(QStringLiteral("View"), QStringLiteral("Reload"))->trigger();
    QVERIFY(message.contains(QStringLiteral("Couldn't reload")));
    QCOMPARE(browserOf(doc)->toPlainText(), before);
  }

  // Every shortcut the help page lists has to exist.
  void helpListsRealShortcuts() {
#ifdef Q_OS_MACOS
    QSKIP("the page gives the keys for Windows and Linux");
#endif
    window()->openFile(file(QStringLiteral("a.md")));
    QSet<QString> real;
    for(const QAction *a : window()->findChildren<QAction *>())
      for(const QKeySequence &k : a->shortcuts())
        real.insert(k.toString(QKeySequence::PortableText));

    QFile page(QStringLiteral(":/help/help.md"));
    // Text: a checkout on Windows can have CRLF line ends.
    QVERIFY(page.open(QIODevice::ReadOnly | QIODevice::Text));
    // Table rows end in one or more keys: | Find | `Ctrl+F` |
    static const QRegularExpression row(
        QStringLiteral("^\\| .* \\| (`.+`) \\|$"),
        QRegularExpression::MultilineOption);
    static const QRegularExpression key(QStringLiteral("`([^`]+)`"));
    int checked = 0;
    auto rows = row.globalMatch(QString::fromUtf8(page.readAll()));
    while(rows.hasNext()) {
      auto keys = key.globalMatch(rows.next().captured(1));
      while(keys.hasNext()) {
        const QString text = keys.next().captured(1);
        QVERIFY2(real.contains(
                     QKeySequence(text).toString(QKeySequence::PortableText)),
                 qPrintable(text));
        ++checked;
      }
    }
    QCOMPARE(checked, 26);
  }

  void preferencesCanBeOpenedFromTheKeyboard() {
    QAction *prefs = nullptr;
    for(QAction *a : window()->findChildren<QAction *>())
      if(plain(a->text()) == QLatin1String("Preferences...")) prefs = a;
    QVERIFY(prefs);
    QCOMPARE(prefs->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_Comma));

    // And the key really does it: press Ctrl+, in the window and the
    // Preferences dialog comes up. (It is modal, so a timer closes it.)
    bool opened = false;
    QTimer::singleShot(200, window(), [&] {
      if(auto *dialog =
             qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
        opened = dialog->windowTitle().contains(QLatin1String("Preferences"));
        dialog->reject();
      }
    });
    QTest::keyClick(window(), Qt::Key_Comma, Qt::ControlModifier);
    QTRY_VERIFY(opened);
  }

  // --- The path in the status bar, when there isn't room for all of it ---

  // Folders go from the front, whole, and the file's name is there for as
  // long as it fits.
  void aPathTooLongLosesWholeFoldersFromTheFront() {
    const QFontMetrics font(window()->font());
    const QString path =
        QStringLiteral("/home/reader/Documents/Guides/Install Signal.md");
    const auto in = [&](const QString &text, int extra = 0) {
      return mdv::elidedPath(path, font, font.horizontalAdvance(text) + extra);
    };
    const QString dots = QStringLiteral("\u2026");
    // Room for all of it, to the pixel.
    QCOMPARE(in(path), path);
    // A pixel short: the first folder goes, and "home" with it is no use.
    QCOMPARE(in(path, -1),
             dots +
                 QStringLiteral("/reader/Documents/Guides/Install Signal.md"));
    QCOMPARE(in(dots + QStringLiteral("/Documents/Guides/Install Signal.md")),
             dots + QStringLiteral("/Documents/Guides/Install Signal.md"));
    QCOMPARE(
        in(dots + QStringLiteral("/Documents/Guides/Install Signal.md"), -1),
        dots + QStringLiteral("/Guides/Install Signal.md"));
    QCOMPARE(in(dots + QStringLiteral("/Install Signal.md")),
             dots + QStringLiteral("/Install Signal.md"));
    // No room for that either: the name with its middle out, and both ends.
    const QString least = in(QStringLiteral("Install Sig"));
    QVERIFY2(least.startsWith(QLatin1String("Ins")) &&
                 least.endsWith(QLatin1String(".md")) && least.contains(dots),
             qPrintable(least));
    QVERIFY(font.horizontalAdvance(least) <=
            font.horizontalAdvance(QStringLiteral("Install Sig")));

    // As Windows writes it.
    const QString windows =
        QStringLiteral("C:\\Users\\reader\\Documents\\Install Signal.md");
    // Given the room its shorter form needs, and not the room of the whole
    // less a pixel: in some fonts the dots are wider than the "C:" they
    // would stand for.
    const QString shorter =
        dots + QStringLiteral("\\reader\\Documents\\Install Signal.md");
    QCOMPARE(mdv::elidedPath(windows, font, font.horizontalAdvance(shorter)),
             shorter);
    // Not a path at all ("No file open.", Help's name): its middle goes.
    const QString name = QStringLiteral("Third-party notices");
    QCOMPARE(mdv::elidedPath(name, font, font.horizontalAdvance(name)), name);
    QVERIFY(mdv::elidedPath(name, font, font.horizontalAdvance(name) / 2)
                .contains(dots));
    // A file at the root.
    QCOMPARE(mdv::elidedPath(QStringLiteral("/notes.md"), font, 4000),
             QStringLiteral("/notes.md"));
  }

  // The button says the whole path whatever it has room to draw, and the
  // bar's other things stay in the window when the path is long.
  void aLongPathLeavesRoomForTheRestOfTheStatusBar() {
    QString deep = m_dir;
    for(int i = 0; i < 12; ++i)
      deep += QStringLiteral("/a folder with a long name %1").arg(i);
    QVERIFY(QDir().mkpath(deep));
    const QString path =
        writeFile(deep, QStringLiteral("the file.md"), "text\n");
    window()->resize(700, 500);
    DocumentView *doc = window()->openFile(path);
    settle();
    auto *button =
        window()->findChild<QToolButton *>(QStringLiteral("documentPath"));
    auto *counts =
        window()->findChild<QLabel *>(QStringLiteral("selectionCounts"));
    auto *zoom = window()->findChild<QWidget *>(QStringLiteral("zoomControls"));
    QVERIFY(button && counts && zoom);
    doc->findChild<QTextBrowser *>()->selectAll();
    QTRY_COMPARE(counts->text(), QStringLiteral("1 word, 4 characters"));
    // All of it is still the button's text: for a screen reader, and its
    // being a label for what a click copies.
    QVERIFY(button->text().endsWith(QLatin1String("the file.md")));
    QVERIFY(button->text().size() > 300);
    // And everything is inside the bar.
    const QRect bar = window()->statusBar()->rect();
    for(QWidget *w : {static_cast<QWidget *>(button),
                      static_cast<QWidget *>(counts), zoom}) {
      const QRect at(w->mapTo(window()->statusBar(), QPoint(0, 0)), w->size());
      QVERIFY2(bar.contains(at), qPrintable(w->objectName()));
    }
    QVERIFY(button->geometry().right() < counts->geometry().left());
  }

  // --- The counts in the status bar (#209) -------------------------------

  void theCountsAreWordedForOneAndForMany_data() {
    QTest::addColumn<bool>("selected");
    QTest::addColumn<mdv::TextCount>("selection");
    QTest::addColumn<QString>("text");
    const auto row = [](const char *name,
                        std::optional<mdv::TextCount> selection,
                        const char *text) {
      QTest::newRow(name) << selection.has_value()
                          << selection.value_or(mdv::TextCount())
                          << QString::fromUtf8(text);
    };
    row("nothing selected", {}, "");
    row("nothing in it",
        mdv::TextCount{.words = 0, .characters = 0, .codePoints = 0},
        "0 words, 0 characters");
    row("one of each",
        mdv::TextCount{.words = 1, .characters = 1, .codePoints = 1},
        "1 word, 1 character");
    row("many",
        mdv::TextCount{.words = 1240, .characters = 7812, .codePoints = 7812},
        "1,240 words, 7,812 characters");
    row("ten characters",
        mdv::TextCount{.words = 1, .characters = 10, .codePoints = 10},
        "1 word, 10 characters");
    row("a flag", mdv::TextCount{.words = 0, .characters = 1, .codePoints = 2},
        "0 words, 1 character (2 code points)");
    row("an accent apart from its letter",
        mdv::TextCount{.words = 1, .characters = 4, .codePoints = 5},
        "1 word, 4 characters (5 code points)");
  }
  void theCountsAreWordedForOneAndForMany() {
    QFETCH(bool, selected);
    QFETCH(mdv::TextCount, selection);
    QFETCH(QString, text);
    const QLocale before;
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    const auto restore = qScopeGuard([&] {
      QLocale::setDefault(before);
    });
    QCOMPARE(MainWindow::countsText(selected ? std::optional(selection)
                                             : std::nullopt),
             text);
  }

  // The status bar shows the counts of what is selected in the document in
  // front, and nothing with nothing selected or no document.
  void theStatusBarShowsTheCountsOfTheSelectionInFront() {
    auto *counts =
        window()->findChild<QLabel *>(QStringLiteral("selectionCounts"));
    QVERIFY(counts);
    QVERIFY(counts->text().isEmpty());
    QVERIFY(!counts->accessibleName().isEmpty());

    DocumentView *a = window()->openFile(
        writeFile(m_dir, QStringLiteral("three.md"), "one two three\n"));
    DocumentView *b = window()->openFile(
        writeFile(m_dir, QStringLiteral("flag.md"),
                  "a \xF0\x9F\x87\xA8\xF0\x9F\x87\xA6 here\n"));
    settle();
    QVERIFY(counts->text().isEmpty());

    auto *page = b->findChild<QTextBrowser *>();
    QTextCursor flag = page->document()->find(
        QString::fromUtf8("\xF0\x9F\x87\xA8\xF0\x9F\x87\xA6"));
    page->setTextCursor(flag);
    QTRY_COMPARE(counts->text(),
                 QStringLiteral("0 words, 1 character (2 code points)"));

    // The other tab comes to the front, with nothing selected and so no
    // counts; all of it selected is all of it counted; and back, where the
    // selection still is.
    group()->setCurrentIndex(group()->indexOf(a));
    QTRY_VERIFY(counts->text().isEmpty());
    a->findChild<QTextBrowser *>()->selectAll();
    QTRY_COMPARE(counts->text(), QStringLiteral("3 words, 13 characters"));
    group()->setCurrentIndex(group()->indexOf(b));
    QTRY_COMPARE(counts->text(),
                 QStringLiteral("0 words, 1 character (2 code points)"));

    group()->closeTab(group()->indexOf(b));
    group()->closeTab(group()->indexOf(a));
    QTRY_VERIFY(counts->text().isEmpty());
  }

  // About shows the running version, the website and the licence, with a
  // button that opens the repository.
  void aboutShowsTheVersionLicenseAndRepository() {
    // A known version, so the check can't pass on an empty string.
    const QString savedVersion = QCoreApplication::applicationVersion();
    QCoreApplication::setApplicationVersion(QStringLiteral("9.8.7-test"));
    const auto restore = qScopeGuard([&] {
      QCoreApplication::setApplicationVersion(savedVersion);
    });
    QString title;
    QString text;
    bool hasGitHubButton = false;
    bool websiteLinkOpens = false;
    QStringList defaultButtons;
    QTimer::singleShot(200, window(), [&] {
      if(auto *dialog =
             qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
        title = dialog->windowTitle();
        for(QLabel *label : dialog->findChildren<QLabel *>())
          text += label->text();
        if(auto *heading =
               dialog->findChild<QLabel *>(QStringLiteral("aboutHeading")))
          websiteLinkOpens =
              heading->openExternalLinks() &&
              heading->textInteractionFlags().testFlags(
                  Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
        hasGitHubButton = dialog->findChild<QPushButton *>(
                              QStringLiteral("viewOnGitHub")) != nullptr;
        // Tab to each button in turn: Enter must stay Close's.
        const QList<QPushButton *> all = dialog->findChildren<QPushButton *>();
        for(QPushButton *focused : all) {
          focused->setFocus();
          for(const QPushButton *b : all)
            if(b->isDefault()) defaultButtons << b->text();
        }
        dialog->reject();
      }
    });
    menuAction(QStringLiteral("Help"), QStringLiteral("About mdv"))->trigger();
    QTRY_COMPARE(title, QStringLiteral("About mdv"));
    QVERIFY(text.contains(QLatin1String("9.8.7-test")));
    QVERIFY(text.contains(QLatin1String("href=\"https://m-d-v.app\"")));
    QVERIFY(websiteLinkOpens);
    QVERIFY(text.contains(QLatin1String("0BSD")));
    QVERIFY(text.contains(QLatin1String("Flatpak")));
    QVERIFY(hasGitHubButton);
    // Three buttons, and with the focus on any of them the default is Close.
    QCOMPARE(defaultButtons.size(), 3);
    for(const QString &name : std::as_const(defaultButtons))
      QVERIFY2(name.contains(QLatin1String("Close")), qPrintable(name));
  }

  // What is compiled into mdv asks for its copyright and license to go with
  // every copy. A package is only the binary, so the page with them is inside
  // it, and About opens it as a document.
  void aboutOpensTheThirdPartyNotices() {
    bool clicked = false;
    QTimer::singleShot(200, window(), [&] {
      auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
      if(!dialog) return;
      if(auto *button = dialog->findChild<QPushButton *>(
             QStringLiteral("thirdPartyNotices"))) {
        clicked = true;
        button->click();
      } else {
        dialog->reject();
      }
    });
    menuAction(QStringLiteral("Help"), QStringLiteral("About mdv"))->trigger();
    QTRY_VERIFY(clicked);
    settle();
    QVERIFY(!QApplication::activeModalWidget());
    QCOMPARE(tabNames(), QStringList({"Third-party notices"}));
    QCOMPARE(statusButton()->text(), QStringLiteral("Third-party notices"));
    QVERIFY(recentEntries().isEmpty());
    const QString page = browserOf(group()->documentAt(0))->toPlainText();
    for(const char *notice : {
            "Martin Mit",                                // md4c
            "Copyright (c) 2018, Joao Paulo Magalhaes",  // rapidyaml, c4core
            "Copyright (c) 2021 The fast_float authors",
            "Copyright (c) 2011-2021, Scott Tsai",  // debugbreak
            "Volker Krause",                        // KSyntaxHighlighting
            "The above copyright notice and this permission notice",  // MIT
            "Redistributions in binary form must reproduce",  // BSD-2-Clause
        })
      QVERIFY2(page.contains(QLatin1String(notice)), notice);

    // Each license is there to its last line: one of them was cut short.
    QCOMPARE(page.count(QLatin1String("DEALINGS IN THE SOFTWARE.")) +
                 page.count(QLatin1String("DEALINGS\nIN THE SOFTWARE.")),
             4);  // MIT: md4c, rapidyaml, fast_float, KSyntaxHighlighting
    QCOMPARE(page.count(QLatin1String("POSSIBILITY OF SUCH DAMAGE.")), 1);

    // Every link to a place on the page has that place.
    const QString source = [] {
      QFile file(QString::fromLatin1(AboutDialog::noticesPath()));
      return file.open(QIODevice::ReadOnly | QIODevice::Text)
                 ? QString::fromUtf8(file.readAll())
                 : QString();
    }();
    static const QRegularExpression link(QStringLiteral("\\]\\(#([^)]+)\\)"));
    QSet<QString> places;
    for(const auto &heading : group()->documentAt(0)->headings())
      places.insert(heading.id);
    int links = 0;
    for(auto it = link.globalMatch(source); it.hasNext(); ++links) {
      const QString id = it.next().captured(1);
      QVERIFY2(places.contains(id), qPrintable(id));
    }
    QVERIFY(links >= 6);

    // Asked for again, it is the same tab; Help beside it keeps its name.
    QTimer::singleShot(200, window(), [] {
      if(auto *dialog =
             qobject_cast<QDialog *>(QApplication::activeModalWidget()))
        if(auto *button = dialog->findChild<QPushButton *>(
               QStringLiteral("thirdPartyNotices")))
          button->click();
    });
    menuAction(QStringLiteral("Help"), QStringLiteral("About mdv"))->trigger();
    settle();
    QCOMPARE(tabNames(), QStringList({"Third-party notices"}));
    menuAction(QStringLiteral("Help"), QStringLiteral("mdv Help"))->trigger();
    settle();
    QCOMPARE(tabNames(), QStringList({"Third-party notices", "Help"}));
    group()->closeTab(1);
    settle();

    // Closing About the ordinary way opens nothing.
    group()->closeTab(0);
    settle();
    QTimer::singleShot(200, window(), [] {
      if(auto *dialog =
             qobject_cast<QDialog *>(QApplication::activeModalWidget()))
        dialog->reject();
    });
    menuAction(QStringLiteral("Help"), QStringLiteral("About mdv"))->trigger();
    settle();
    QVERIFY(tabNames().isEmpty());
  }

  // Every shortcut is bound to exactly one action: a clash makes Qt report
  // the key as ambiguous and fire neither.
  void noTwoActionsShareAShortcut() {
    window()->openFile(file(QStringLiteral("a.md")));
    QHash<QString, QString> seen;
    for(QAction *a : window()->findChildren<QAction *>()) {
      // Document-scoped actions (find, etc.) only apply inside their view.
      if(a->shortcutContext() != Qt::WindowShortcut) continue;
      for(const QKeySequence &k : a->shortcuts()) {
        if(k.isEmpty()) continue;
        const QString key = k.toString();
        QVERIFY2(!seen.contains(key),
                 qPrintable(QStringLiteral("%1 is bound to both \"%2\" and "
                                           "\"%3\"")
                                .arg(key, seen.value(key), a->text())));
        seen.insert(key, a->text());
      }
    }
    QVERIFY(seen.size() >= 10);
  }

  // === Open in Editor ====================================================

  void openInEditorNeedsAFileToEdit() {
    QAction *edit = fileAction(QStringLiteral("Open in Editor"));
    QVERIFY(edit);
    QVERIFY(!edit->isEnabled());
    DocumentView *doc = window()->openFile(file(QStringLiteral("a.md")));
    QVERIFY(edit->isEnabled());
    edit->trigger();
    QCOMPARE(m_edited, QStringList{doc->filePath()});

    // The help page is part of mdv, and not a file anyone can change.
    window()->openFile(QStringLiteral(":/help/help.md"));
    QVERIFY(!edit->isEnabled());
    group()->setCurrentIndex(0);
    QVERIFY(edit->isEnabled());
    group()->closeTab(0);
    group()->closeTab(0);
    QVERIFY(!edit->isEnabled());
  }

  void ctrlShiftEOpensTheDocumentInTheEditor() {
    window()->openFile(file(QStringLiteral("a.md")));
    DocumentView *b = window()->openFile(file(QStringLiteral("b.md")));
    QTest::keyClick(window(), Qt::Key_E,
                    Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(m_edited, QStringList{b->filePath()});
  }

  void aMiddleClickOnThePageOpensItInTheEditor() {
    DocumentView *doc = window()->openFile(file(QStringLiteral("a.md")));
    QTest::qWait(50);
    QWidget *page = browserOf(doc)->viewport();
    QTest::mouseClick(page, Qt::MiddleButton, Qt::NoModifier,
                      page->rect().center());
    QCOMPARE(m_edited, QStringList{doc->filePath()});

    // The other buttons are for other things.
    QTest::mouseClick(page, Qt::LeftButton, Qt::NoModifier,
                      page->rect().center());
    QCOMPARE(m_edited.size(), 1);
    // Pressed in one place and let go in another is not a click.
    QTest::mousePress(page, Qt::MiddleButton, Qt::NoModifier, QPoint(20, 20));
    QTest::mouseRelease(page, Qt::MiddleButton, Qt::NoModifier,
                        QPoint(200, 200));
    QCOMPARE(m_edited.size(), 1);
  }

  // The page clicked, which in a split window needn't be the one File ▸
  // Open in Editor would take.
  void aMiddleClickEditsThePageItIsOn() {
    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    actionFor(QKeySequence(QStringLiteral("Ctrl+\\")))->trigger();
    settle();
    DocumentView *b = window()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);
    QCOMPARE(area()->currentDocument(), b);
    QWidget *page = browserOf(a)->viewport();
    QTest::mouseClick(page, Qt::MiddleButton, Qt::NoModifier,
                      page->rect().center());
    QCOMPARE(m_edited, QStringList{a->filePath()});
  }

  void aMiddleClickOnTheHelpPageDoesNothing() {
    DocumentView *help = window()->openFile(QStringLiteral(":/help/help.md"));
    QTest::qWait(50);
    QWidget *page = browserOf(help)->viewport();
    QTest::mouseClick(page, Qt::MiddleButton, Qt::NoModifier,
                      page->rect().center());
    QVERIFY(m_edited.isEmpty());
  }

  // Saving in the editor is what changes the page: mdv is told nothing.
  void theEditorsSavesShowOnThePage() {
    const QString path = file(QStringLiteral("a.md"), "before\n");
    DocumentView *doc = window()->openFile(path);
    ExternalEditor::setOpener([](const QString &edited) {
      writeFile(QFileInfo(edited).absolutePath(), QFileInfo(edited).fileName(),
                "after\n");
      return ExternalEditor::Outcome{};
    });
    QTest::keyClick(window(), Qt::Key_E,
                    Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_VERIFY(browserOf(doc)->toPlainText().contains(QLatin1String("after")));
  }

  void anEditorThatDoesntStartIsReported_data() {
    QTest::addColumn<int>("what");
    QTest::addColumn<QString>("program");
    QTest::addColumn<QString>("says");
    QTest::newRow("none found")
        << static_cast<int>(ExternalEditor::Outcome::NoneFound) << QString()
        << QStringLiteral("couldn't find a program");
    QTest::newRow("could not start")
        << static_cast<int>(ExternalEditor::Outcome::CouldNotStart)
        << QStringLiteral("no-such-editor")
        << QStringLiteral("Couldn't start no-such-editor.");
    // The system's editor may go without a name.
    QTest::newRow("could not start, unnamed")
        << static_cast<int>(ExternalEditor::Outcome::CouldNotStart) << QString()
        << QStringLiteral("Couldn't start the editor.");
  }
  void anEditorThatDoesntStartIsReported() {
    QFETCH(int, what);
    QFETCH(QString, program);
    QFETCH(QString, says);
    window()->openFile(file(QStringLiteral("a.md")));
    m_editing = {.what = static_cast<ExternalEditor::Outcome::What>(what),
                 .program = program};
    bool warned = false;
    QString text;
    answerNextMessageBox(QMessageBox::Ok, &warned, &text);
    QTest::keyClick(window(), Qt::Key_E,
                    Qt::ControlModifier | Qt::ShiftModifier);
    QVERIFY(warned);
    QVERIFY2(text.contains(says), qPrintable(text));
    // And where to put it right.
    QVERIFY2(text.contains(QLatin1String("External editor in Preferences")),
             qPrintable(text));
  }

  // === How files arrive ==================================================

  void aLinkToAnotherFileOpensItInANewTab() {
    file(QStringLiteral("other.md"));
    DocumentView *a =
        window()->openFile(file(QStringLiteral("a.md"), "[go](other.md)\n"));
    QTest::qWait(50);
    QVERIFY(clickText(a, QStringLiteral("go")));
    QCOMPARE(tabNames(), QStringList({"a.md", "other.md"}));
    QCOMPARE(group()->currentDocument()->displayName(),
             QStringLiteral("other.md"));
    QCOMPARE(recentEntries(), QStringList({"other.md", "a.md"}));
    // Clicking it again goes to the tab that's already open.
    group()->setCurrentIndex(0);
    QVERIFY(clickText(a, QStringLiteral("go")));
    QCOMPARE(group()->count(), 2);
    QCOMPARE(group()->currentIndex(), 1);
  }

  // Enough under each heading that every one can be at the top of the page.
  static QByteArray longPage() {
    QByteArray page;
    for(int section = 1; section <= 9; ++section) {
      page += "# Section " + QByteArray::number(section) + "\n\n";
      for(int line = 0; line < 40; ++line) page += "Some words here.\n\n";
    }
    return page;
  }

  // A file is opened at the place that is named with it.
  void aFileOpensAtThePlaceNamedWithIt() {
    window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(window()));
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("long.md"), longPage()),
                           QStringLiteral("section-6"));
    QVERIFY(doc);
    QTRY_COMPARE(doc->currentHeadingId(), QStringLiteral("section-6"));
    // Open already, it goes to the place asked for.
    QCOMPARE(window()->openFile(doc->filePath(), QStringLiteral("section-3")),
             doc);
    QTRY_COMPARE(doc->currentHeadingId(), QStringLiteral("section-3"));
    QCOMPARE(group()->count(), 1);
    // A place that isn't in it moves nothing.
    window()->openFile(doc->filePath(), QStringLiteral("no-such-place"));
    QTest::qWait(400);
    QCOMPARE(doc->currentHeadingId(), QStringLiteral("section-3"));
  }

  // One that isn't in the file is no reason not to open it: at its top.
  void aFileWithoutThePlaceOpensAtItsTop() {
    window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(window()));
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("long.md"), longPage()),
                           QStringLiteral("no-such-place"));
    QVERIFY(doc);
    QTest::qWait(400);
    QCOMPARE(vbarOf(doc)->value(), 0);
    QCOMPARE(tabNames(), QStringList({"long.md"}));
  }

  // A link from one document to a place in another opens it there.
  void aLinkToAPlaceInAnotherFileOpensItThere() {
    window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(window()));
    file(QStringLiteral("long.md"), longPage());
    DocumentView *a = window()->openFile(
        file(QStringLiteral("a.md"), "[go](long.md#section-7)\n"));
    QTest::qWait(50);
    QVERIFY(clickText(a, QStringLiteral("go")));
    QCOMPARE(tabNames(), QStringList({"a.md", "long.md"}));
    DocumentView *there = group()->currentDocument();
    QCOMPARE(there->displayName(), QStringLiteral("long.md"));
    QTRY_COMPARE(there->currentHeadingId(), QStringLiteral("section-7"));
  }

  // A note is not on the page while the notes are closed, which is how a
  // document opens. Asked for by name, they are opened and it is gone to.
  void aFileOpensAtANoteNamedWithIt() {
    window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(window()));
    const QByteArray page =
        "Words with a note.[^1]\n\n" + longPage() + "[^1]: The note itself.\n";
    file(QStringLiteral("noted.md"), page);
    DocumentView *a = window()->openFile(
        file(QStringLiteral("a.md"), "[go](noted.md#fn-1)\n"));
    QTest::qWait(50);
    QVERIFY(clickText(a, QStringLiteral("go")));
    DocumentView *noted = group()->currentDocument();
    QCOMPARE(noted->displayName(), QStringLiteral("noted.md"));
    QVERIFY(browserOf(noted)->toPlainText().contains(
        QStringLiteral("The note itself.")));
    QTRY_VERIFY(vbarOf(noted)->value() > vbarOf(noted)->maximum() / 2);
  }

  // mdv's own Help is opened at a place the same way.
  void helpOpensAtAPlace() {
    window()->show();
    QVERIFY(QTest::qWaitForWindowExposed(window()));
    DocumentView *help = window()->openFile(
        QStringLiteral(":/help/help.md"), QStringLiteral("keyboard-shortcuts"));
    QVERIFY(help);
    QTRY_COMPARE(help->currentHeadingId(),
                 QStringLiteral("keyboard-shortcuts"));
  }

  void aLinkToAMissingFileSaysSoAndOpensNothing() {
    DocumentView *a = window()->openFile(
        file(QStringLiteral("a.md"), "[go](not-there.md)\n"));
    QTest::qWait(50);
    bool warned = false;
    answerNextMessageBox(QMessageBox::Ok, &warned);
    QVERIFY(clickText(a, QStringLiteral("go")));
    QVERIFY(warned);
    QCOMPARE(tabNames(), QStringList({"a.md"}));
  }

  void filesDroppedOnTheWindowOpen() {
    const QString a = file(QStringLiteral("a.md"));
    const QString b = file(QStringLiteral("b.md"));
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(a), QUrl::fromLocalFile(b)});
    const QPoint pos(20, window()->height() - 5);  // over the status bar
    QDragEnterEvent enter(mdvtest::dragPos(pos), Qt::CopyAction, &mime,
                          Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(window(), &enter);
    QVERIFY(enter.isAccepted());
    QDropEvent drop(QPointF(pos), Qt::CopyAction, &mime, Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(window(), &drop);
    QCOMPARE(tabNames(), QStringList({"a.md", "b.md"}));
    QCOMPARE(recentEntries(), QStringList({"b.md", "a.md"}));
  }

  // As for a group: a move offered with Shift held is taken as a copy, so the
  // program the file came from keeps it.
  void filesOfferedToTheWindowAsAMoveAreTakenAsACopy() {
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(file(QStringLiteral("a.md")))});
    const QPoint pos(20, window()->height() - 5);  // over the status bar
    const Qt::DropActions offered = Qt::MoveAction | Qt::CopyAction;

    QDragEnterEvent enter(mdvtest::dragPos(pos), offered, &mime, Qt::LeftButton,
                          Qt::ShiftModifier);
    enter.setDropAction(Qt::MoveAction);
    enter.ignore();
    QApplication::sendEvent(window(), &enter);
    QVERIFY(enter.isAccepted());
    QCOMPARE(enter.dropAction(), Qt::CopyAction);

    QDropEvent drop(QPointF(pos), offered, &mime, Qt::LeftButton,
                    Qt::ShiftModifier);
    drop.setDropAction(Qt::MoveAction);
    drop.ignore();
    QApplication::sendEvent(window(), &drop);
    QVERIFY(drop.isAccepted());
    QCOMPARE(drop.dropAction(), Qt::CopyAction);
    QCOMPARE(tabNames(), QStringList({"a.md"}));
  }

  // Offered only as a move, the file is not taken, and nothing opens.
  void filesOfferedToTheWindowOnlyAsAMoveAreRefused() {
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(file(QStringLiteral("a.md")))});
    const QPoint pos(20, window()->height() - 5);  // over the status bar

    QDragEnterEvent enter(mdvtest::dragPos(pos), Qt::MoveAction, &mime,
                          Qt::LeftButton, Qt::NoModifier);
    enter.ignore();
    QApplication::sendEvent(window(), &enter);
    QVERIFY(!enter.isAccepted());

    QDropEvent drop(QPointF(pos), Qt::MoveAction, &mime, Qt::LeftButton,
                    Qt::NoModifier);
    drop.ignore();
    QApplication::sendEvent(window(), &drop);
    QVERIFY(!drop.isAccepted());
    QCOMPARE(tabNames(), QStringList());
  }

  // === View ▸ Show Outline ================================================

  void theOutlineToggleTracksTheCurrentDocument() {
    QAction *outline =
        menuAction(QStringLiteral("View"), QStringLiteral("Show Outline"));
    QVERIFY(outline);
    QVERIFY(!outline->isEnabled());  // nothing open

    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    QVERIFY(outline->isEnabled());
    QVERIFY(!outline->isChecked());
    outline->trigger();
    QVERIFY(a->outlineVisible());

    // Another document has its own outline state.
    DocumentView *b = window()->openFile(file(QStringLiteral("b.md")));
    QVERIFY(!outline->isChecked());
    QVERIFY(!b->outlineVisible());
    group()->setCurrentIndex(0);
    QVERIFY(outline->isChecked());
    // Switching tabs must not have changed either document.
    QVERIFY(a->outlineVisible());
    QVERIFY(!b->outlineVisible());

    // Toggled from elsewhere (the tab menu), the View menu keeps up.
    a->setOutlineVisible(false);
    QVERIFY(!outline->isChecked());

    group()->closeAll();
    settle();
    QVERIFY(!outline->isEnabled());
    QVERIFY(!outline->isChecked());
  }

  void f9ShowsAndHidesTheOutline() {
    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    window()->activateWindow();
    QTRY_VERIFY(QApplication::activeWindow() == window());
    QTest::keyClick(window(), Qt::Key_F9);
    QVERIFY(a->outlineVisible());
    QTest::keyClick(window(), Qt::Key_F9);
    QVERIFY(!a->outlineVisible());
  }

  // === View ▸ Pin Tab =====================================================

  void f8PinsAndUnpinsTheCurrentTab() {
    QAction *pin =
        menuAction(QStringLiteral("View"), QStringLiteral("Pin Tab"));
    QVERIFY(pin);
    QVERIFY(!pin->isEnabled());  // nothing open

    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    DocumentView *b = window()->openFile(file(QStringLiteral("b.md")));
    window()->activateWindow();
    QTRY_VERIFY(QApplication::activeWindow() == window());
    QTest::keyClick(window(), Qt::Key_F8);
    QVERIFY(b->isPinned());
    QVERIFY(!a->isPinned());
    QCOMPARE(area()->currentDocument(), b);
    QVERIFY(pin->isChecked());

    // The menu follows the current tab, and a pin changed elsewhere.
    group()->setCurrentIndex(group()->indexOf(a));
    QVERIFY(!pin->isChecked());
    QVERIFY(b->isPinned());
    a->setPinned(true);
    QVERIFY(pin->isChecked());

    QTest::keyClick(window(), Qt::Key_F8);
    QVERIFY(!a->isPinned());
    QVERIFY(b->isPinned());
  }

  // === View ▸ Full Screen =================================================

  static OverlayScrollBar *overlayBarOf(DocumentView *doc) {
    for(OverlayScrollBar *b :
        browserOf(doc)->findChildren<OverlayScrollBar *>())
      if(b->orientation() == Qt::Vertical) return b;
    return nullptr;
  }

  void pressKey(Qt::Key key) {
    window()->activateWindow();
    QTRY_VERIFY(QApplication::activeWindow() == window());
    QWidget *focus = QApplication::focusWidget();
    QTest::keyClick(focus ? focus : window(), key);
    QTest::qWait(20);
  }

  void fullScreenShowsOnlyThePage_data() {
    QTest::addColumn<Qt::Key>("leaveWith");
    QTest::newRow("Esc") << Qt::Key_Escape;
    QTest::newRow("F11") << Qt::Key_F11;
  }

  void fullScreenShowsOnlyThePage() {
    QFETCH(Qt::Key, leaveWith);
    window()->openFile(file(QStringLiteral("a.md")));
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("b.md"), longDocument()));
    doc->setOutlineVisible(true);
    const int outlineWidth = outlineOf(doc)->width();

    pressKey(Qt::Key_F11);
    QVERIFY(window()->isFullScreen());
    QVERIFY(!window()->menuBar()->isVisible() ||
            window()->menuBar()->isNativeMenuBar());
    QVERIFY(!window()->statusBar()->isVisible());
    QVERIFY(!group()->tabBar()->isVisible());
    QVERIFY(!outlineOf(doc)->isVisible());
    QVERIFY(!vbarOf(doc)->isVisible());
    QCOMPARE(browserOf(doc)->viewport()->mapTo(window(), QPoint(0, 0)),
             QPoint(0, 0));
    QCOMPARE(browserOf(doc)->viewport()->size(), window()->size());

    pressKey(leaveWith);
    QVERIFY(!window()->isFullScreen());
    QVERIFY(window()->statusBar()->isVisible());
    QVERIFY(group()->tabBar()->isVisible());
    QVERIFY(outlineOf(doc)->isVisible());
    QCOMPARE(outlineOf(doc)->width(), outlineWidth);
    QVERIFY(vbarOf(doc)->isVisible());
  }

  // Tabs stay away in full screen whatever opens or closes there, and what
  // comes back afterwards fits the documents that are open by then.
  void fullScreenAndALoneDocumentAgreeOnTabs() {
    window()->openFile(file(QStringLiteral("a.md")));
    QVERIFY(!group()->tabBar()->isVisible());
    pressKey(Qt::Key_F11);
    QVERIFY(!group()->tabBar()->isVisible());
    pressKey(Qt::Key_F11);
    QVERIFY(!group()->tabBar()->isVisible());

    pressKey(Qt::Key_F11);
    window()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(20);
    QVERIFY(!group()->tabBar()->isVisible());
    pressKey(Qt::Key_F11);
    QVERIFY(group()->tabBar()->isVisible());

    pressKey(Qt::Key_F11);
    QTest::keyClick(window(), Qt::Key_W, Qt::ControlModifier);
    settle();
    QVERIFY(!group()->tabBar()->isVisible());
    pressKey(Qt::Key_F11);
    QVERIFY(!group()->tabBar()->isVisible());
  }

  void fullScreenNeedsADocument() {
    QAction *full =
        menuAction(QStringLiteral("View"), QStringLiteral("Full Screen"));
    QVERIFY(full);
    QVERIFY(!full->isEnabled());
    window()->openFile(file(QStringLiteral("a.md")));
    QVERIFY(full->isEnabled());
    full->trigger();
    QVERIFY(window()->isFullScreen());
    QVERIFY(full->isChecked());
    // Emptied meanwhile, there is still a way out.
    area()->closeAllEverywhere();
    settle();
    QVERIFY(full->isEnabled());
    pressKey(Qt::Key_Escape);
    QVERIFY(!window()->isFullScreen());
    QVERIFY(!full->isEnabled());
  }

  void aMaximizedWindowComesBackMaximized() {
    window()->openFile(file(QStringLiteral("a.md")));
    window()->showMaximized();
    pressKey(Qt::Key_F11);
    QVERIFY(window()->isFullScreen());
    pressKey(Qt::Key_F11);
    QVERIFY(window()->isMaximized());
    QVERIFY(!window()->isFullScreen());
  }

  void escapeClosesTheFindBarBeforeFullScreen() {
    DocumentView *doc = window()->openFile(file(QStringLiteral("a.md")));
    pressKey(Qt::Key_F11);
    doc->showFindBar();
    pressKey(Qt::Key_Escape);
    QVERIFY(!findBarOf(doc)->isVisible());
    QVERIFY(window()->isFullScreen());

    // The same after clicking back into the page.
    doc->showFindBar();
    QTest::mouseClick(browserOf(doc)->viewport(), Qt::LeftButton, {},
                      browserOf(doc)->viewport()->rect().center());
    QVERIFY(!findInputOf(doc)->hasFocus());
    pressKey(Qt::Key_Escape);
    QVERIFY(!findBarOf(doc)->isVisible());
    QVERIFY(window()->isFullScreen());

    pressKey(Qt::Key_Escape);
    QVERIFY(!window()->isFullScreen());
  }

  // Also for a document in another tab, and on the other side of a split.
  void fullScreenKeepsEveryOutlinesWidth() {
    const auto dragOutline = [](DocumentView *doc, int by) {
      QWidget *handle =
          qobject_cast<QSplitter *>(outlineOf(doc)->parentWidget())->handle(1);
      const QPoint at = handle->rect().center();
      QTest::mousePress(handle, Qt::LeftButton, {}, at);
      QTest::mouseMove(handle, at + QPoint(by, 0));
      QTest::mouseRelease(handle, Qt::LeftButton, {}, at);
      QTest::qWait(20);
    };
    window()->resize(1400, 700);
    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    a->setOutlineVisible(true);
    QTest::qWait(20);
    const int before = outlineOf(a)->width();
    dragOutline(a, -60);
    const int widthA = outlineOf(a)->width();
    QVERIFY(widthA < before);
    DocumentView *b = window()->openFile(file(QStringLiteral("b.md")));
    b->setOutlineVisible(true);
    QTest::qWait(20);
    dragOutline(b, -30);
    const int widthB = outlineOf(b)->width();
    QVERIFY(widthB != widthA);
    area()->splitActive(EditorArea::Right);
    window()->openFile(file(QStringLiteral("c.md")));

    pressKey(Qt::Key_F11);
    pressKey(Qt::Key_F11);
    QCOMPARE(outlineOf(b)->width(), widthB);
    EditorGroup *left = area()->findChildren<EditorGroup *>().constFirst();
    if(left->indexOf(a) < 0)
      left = area()->findChildren<EditorGroup *>().constLast();
    left->setCurrentIndex(left->indexOf(a));
    QTest::qWait(20);
    QCOMPARE(outlineOf(a)->width(), widthA);
  }

  // The menu bar is hidden, but its shortcuts work, and what they bring up
  // fills the screen too.
  void shortcutsWorkInFullScreen() {
    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    DocumentView *b = window()->openFile(file(QStringLiteral("b.md")));
    pressKey(Qt::Key_F11);
    QTest::keyClick(window(), Qt::Key_PageUp, Qt::ControlModifier);
    QVERIFY(a->isVisible());
    QVERIFY(!b->isVisible());
    QTest::keyClick(window(), Qt::Key_F1);
    DocumentView *help = area()->currentDocument();
    QVERIFY(help->isBundled());
    QTest::qWait(20);
    QCOMPARE(browserOf(help)->viewport()->size(), window()->size());
    QTest::keyClick(window(), Qt::Key_W, Qt::ControlModifier);
    settle();
    QVERIFY(!area()->currentDocument()->isBundled());
    QVERIFY(window()->isFullScreen());
  }

  void fullScreenShowsOneSideOfASplit() {
    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    EditorGroup *left = group();
    area()->splitActive(EditorArea::Right);
    DocumentView *b = window()->openFile(file(QStringLiteral("b.md")));
    area()->splitActive(EditorArea::Bottom);
    DocumentView *c = window()->openFile(file(QStringLiteral("c.md")));
    auto *split = qobject_cast<QSplitter *>(left->parentWidget());
    QVERIFY(split);
    split->setSizes({300, 600});
    QTest::qWait(20);
    const int width = left->width();

    b->setFocus();
    QTRY_COMPARE(area()->currentDocument(), b);
    pressKey(Qt::Key_F11);
    QVERIFY(!a->isVisible());
    QVERIFY(!c->isVisible());
    QCOMPARE(browserOf(b)->viewport()->size(), window()->size());
    QCOMPARE(area()->currentDocument(), b);

    pressKey(Qt::Key_Escape);
    QVERIFY(a->isVisible());
    QVERIFY(b->isVisible());
    QVERIFY(c->isVisible());
    QCOMPARE(area()->currentDocument(), b);
    QVERIFY2(qAbs(left->width() - width) <= 2,
             qPrintable(QString::number(left->width())));

    // Closing the one on show brings up another.
    pressKey(Qt::Key_F11);
    QTest::keyClick(window(), Qt::Key_W, Qt::ControlModifier);
    settle();
    DocumentView *next = area()->currentDocument();
    QVERIFY(next);
    QCOMPARE(browserOf(next)->viewport()->size(), window()->size());
    pressKey(Qt::Key_Escape);
    QVERIFY(a->isVisible());
    QVERIFY(c->isVisible());
  }

  void theScrollBarShowsWhileScrollingInFullScreen() {
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("a.md"), longDocument(40)));
    OverlayScrollBar *bar = nullptr;
    for(OverlayScrollBar *b :
        browserOf(doc)->findChildren<OverlayScrollBar *>())
      if(b->orientation() == Qt::Vertical) bar = b;
    QVERIFY(bar);
    vbarOf(doc)->setValue(200);
    QVERIFY(!bar->isVisible());

    pressKey(Qt::Key_F11);
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 6000);
    const int width = browserOf(doc)->viewport()->width();
    vbarOf(doc)->setValue(500);
    QVERIFY(bar->isVisible());
    QCOMPARE(bar->value(), 500);
    QCOMPARE(bar->maximum(), vbarOf(doc)->maximum());
    QCOMPARE(browserOf(doc)->viewport()->width(), width);
    bar->setValue(800);  // dragged
    QCOMPARE(vbarOf(doc)->value(), 800);
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 6000);
  }

  void movingTheMouseShowsTheFullScreenScrollBar() {
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("a.md"), longDocument(40)));
    OverlayScrollBar *bar = overlayBarOf(doc);
    QWidget *page = browserOf(doc)->viewport();
    QTest::mouseMove(page, QPoint(100, 100));
    QTest::qWait(20);
    QVERIFY(!bar->isVisible());

    pressKey(Qt::Key_F11);
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 6000);
    const int place = vbarOf(doc)->value();
    QTest::mouseMove(page, QPoint(140, 120));
    QTRY_VERIFY(bar->isVisible());
    QCOMPARE(vbarOf(doc)->value(), place);
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 6000);
    // Reported again without having moved, it stays away.
    QTest::mouseMove(page, QPoint(140, 120));
    QTest::qWait(50);
    QVERIFY(!bar->isVisible());

    // A page that fits has nothing to show.
    DocumentView *small = window()->openFile(file(QStringLiteral("b.md")));
    QTest::mouseMove(browserOf(small)->viewport(), QPoint(200, 160));
    QTest::qWait(50);
    QVERIFY(!overlayBarOf(small)->isVisible());
  }

  void theFullScreenScrollBarFades_data() {
    QTest::addColumn<bool>("animated");
    QTest::newRow("fading") << true;
    QTest::newRow("animations off") << false;
  }

  void theFullScreenScrollBarFades() {
    QFETCH(bool, animated);
    setAnimations(animated);
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("a.md"), longDocument(40)));
    OverlayScrollBar *bar = overlayBarOf(doc);
    auto *effect =
        qobject_cast<QGraphicsOpacityEffect *>(bar->graphicsEffect());
    QVERIFY(effect);
    pressKey(Qt::Key_F11);
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 6000);

    QList<qreal> seen;
    // Ends the connection with this test, as the variable it writes to ends.
    const QObject scope;
    connect(effect, &QGraphicsOpacityEffect::opacityChanged, &scope,
            [&seen](qreal opacity) {
              seen << opacity;
            });
    const auto halfway = [&seen] {
      return std::ranges::any_of(seen, [](qreal o) {
        return o > 0.05 && o < 0.95;
      });
    };
    vbarOf(doc)->setValue(500);
    QVERIFY(bar->isVisible());
    QTRY_COMPARE(effect->opacity(), 1.0);
    QCOMPARE(halfway(), animated);
    seen.clear();
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 6000);
    QCOMPARE(effect->opacity(), 0.0);
    QCOMPARE(halfway(), animated);
  }

  void clickingTheFullScreenScrollBarGlides_data() {
    QTest::addColumn<bool>("goesThere");
    QTest::newRow("by a page") << false;
    QTest::newRow("to the spot") << true;
  }

  void clickingTheFullScreenScrollBarGlides() {
    QFETCH(bool, goesThere);
    setAnimations(true);
    TestStyle::trackClicksGoThere = goesThere;
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("a.md"), longDocument(40)));
    pressKey(Qt::Key_F11);
    QTest::qWait(400);
    QScrollBar *real = vbarOf(doc);
    real->setValue(10);
    OverlayScrollBar *bar = nullptr;
    for(OverlayScrollBar *b :
        browserOf(doc)->findChildren<OverlayScrollBar *>())
      if(b->orientation() == Qt::Vertical) bar = b;
    QVERIFY(bar && bar->isVisible());

    QTest::mouseClick(bar, Qt::LeftButton, {},
                      QPoint(bar->width() / 2, bar->height() * 3 / 4));
    // On its way, not there yet. A busy machine may draw few of the places in
    // between, so they aren't counted.
    QCOMPARE(real->value(), 10);
    QVERIFY(static_cast<JumpScrollBar *>(real)->isJumping());
    QTRY_VERIFY(real->value() > 200);
    QTest::qWait(400);
    QCOMPARE(bar->value(), real->value());
    if(!goesThere) QCOMPARE(real->value(), 10 + real->pageStep());
  }

  void quickClicksOnTheFullScreenScrollBarAddUp() {
    setAnimations(true);
    TestStyle::trackClicksGoThere = false;
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("a.md"), longDocument(60)));
    pressKey(Qt::Key_F11);
    QTest::qWait(400);
    QScrollBar *real = vbarOf(doc);
    real->setValue(10);
    OverlayScrollBar *bar = overlayBarOf(doc);
    const QPoint low(bar->width() / 2, bar->height() * 9 / 10);
    for(int i = 0; i < 3; ++i) {
      QTest::mouseClick(bar, Qt::LeftButton, {}, low);
      QTest::qWait(50);  // on its way, but not there
    }
    QTRY_COMPARE(real->value(), 10 + 3 * real->pageStep());
    QTest::qWait(300);
    QCOMPARE(real->value(), 10 + 3 * real->pageStep());
  }

  void takingTheFullScreenHandleStopsTheGlide() {
    setAnimations(true);
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("a.md"), longDocument(60)));
    pressKey(Qt::Key_F11);
    QTest::qWait(400);
    auto *real = static_cast<JumpScrollBar *>(vbarOf(doc));
    real->setValue(10);
    OverlayScrollBar *bar = overlayBarOf(doc);
    real->jumpTo(real->maximum());
    QTRY_VERIFY(real->value() > 10);
    QVERIFY(real->isJumping());
    QStyleOptionSlider option;
    option.initFrom(bar);
    option.subControls = QStyle::SC_All;
    option.orientation = Qt::Vertical;
    option.minimum = bar->minimum();
    option.maximum = bar->maximum();
    option.pageStep = bar->pageStep();
    option.sliderPosition = option.sliderValue = bar->value();
    const QPoint handle = bar->style()
                              ->subControlRect(QStyle::CC_ScrollBar, &option,
                                               QStyle::SC_ScrollBarSlider, bar)
                              .center();
    QTest::mousePress(bar, Qt::LeftButton, {}, handle);
    QVERIFY(bar->isSliderDown());
    QVERIFY(!real->isJumping());
    const int stopped = real->value();
    QTest::qWait(300);
    QCOMPARE(real->value(), stopped);
    QTest::mouseRelease(bar, Qt::LeftButton, {}, handle);
  }

  void fullScreenKeepsTheSelection() {
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("a.md"), longDocument(40)));
    QTest::qWait(50);
    // Selected, then scrolled away from.
    QTextCursor selection(browserOf(doc)->document());
    selection.movePosition(QTextCursor::NextWord, QTextCursor::KeepAnchor, 4);
    browserOf(doc)->setTextCursor(selection);
    const QString text = selection.selectedText();
    QVERIFY(!text.isEmpty());
    doc->scrollToHeading(QStringLiteral("section-20"));
    QTest::qWait(400);
    browserOf(doc)->setTextCursor(selection);
    doc->scrollToHeading(QStringLiteral("section-20"));
    QTest::qWait(400);
    browserOf(doc)->setFocus();
    const QString top = topBlockText(doc);
    for(int i = 0; i < 2; ++i) {
      pressKey(Qt::Key_F11);
      QTest::qWait(400);
      QCOMPARE(browserOf(doc)->textCursor().selectedText(), text);
      QCOMPARE(topBlockText(doc), top);
    }
  }

  void fullScreenKeepsTheReadersPlace() {
    DocumentView *doc =
        window()->openFile(file(QStringLiteral("a.md"), longDocument(40)));
    QTest::qWait(50);
    doc->scrollToHeading(QStringLiteral("section-20"));
    QTest::qWait(400);
    const QString top = topBlockText(doc);
    pressKey(Qt::Key_F11);
    QTest::qWait(400);
    QCOMPARE(topBlockText(doc), top);
    pressKey(Qt::Key_Escape);
    QTest::qWait(400);
    QCOMPARE(topBlockText(doc), top);
  }

  // === View ▸ Show Properties =============================================

  void thePropertiesToggleTracksTheCurrentDocument() {
    QAction *properties =
        menuAction(QStringLiteral("View"), QStringLiteral("Show Properties"));
    QVERIFY(properties);
    QVERIFY(!properties->isEnabled());  // nothing open

    const QString path = writeFile(m_dir, QStringLiteral("front.md"),
                                   "---\ntitle: x\n---\n\ntext\n");
    DocumentView *a = window()->openFile(path);
    QVERIFY(properties->isEnabled());
    QVERIFY(properties->isChecked());
    properties->trigger();
    QVERIFY(!a->propertiesVisible());

    // A document without front matter has nothing to show.
    DocumentView *b = window()->openFile(file(QStringLiteral("b.md")));
    QVERIFY(!properties->isEnabled());
    QVERIFY(!properties->isChecked());
    QVERIFY(b->propertiesVisible());  // its own state is untouched

    group()->setCurrentIndex(0);
    QVERIFY(properties->isEnabled());
    QVERIFY(!properties->isChecked());
    // Toggled from elsewhere (the tab menu), the View menu keeps up.
    a->setPropertiesVisible(true);
    QVERIFY(properties->isChecked());
  }

  // === View ▸ Zoom, and the zoom buttons in the status bar ================

  void zoomActsOnTheCurrentDocumentAndShowsItsPercentage() {
    QAction *zoomIn =
        menuAction(QStringLiteral("View"), QStringLiteral("Zoom In"));
    QAction *zoomOut =
        menuAction(QStringLiteral("View"), QStringLiteral("Zoom Out"));
    QAction *reset =
        menuAction(QStringLiteral("View"), QStringLiteral("Reset Zoom"));
    QVERIFY(zoomIn && zoomOut && reset);
    auto *inButton =
        window()->findChild<QAbstractButton *>(QStringLiteral("zoomIn"));
    auto *outButton =
        window()->findChild<QAbstractButton *>(QStringLiteral("zoomOut"));
    auto *resetButton =
        window()->findChild<QAbstractButton *>(QStringLiteral("zoomReset"));
    QVERIFY(inButton && outButton && resetButton);

    // Nothing open: everything disabled, showing 100%.
    QVERIFY(!zoomIn->isEnabled());
    QVERIFY(!inButton->isEnabled());
    QCOMPARE(resetButton->text(), QStringLiteral("100%"));

    // The buttons sit in the status bar's permanent (right-hand) area, in
    // the order out, reset, in.
    QVERIFY(outButton->x() < resetButton->x());
    QVERIFY(resetButton->x() < inButton->x());

    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    QVERIFY(inButton->isEnabled() && resetButton->isEnabled());
    QCOMPARE(a->zoomPercent(), 100);

    inButton->click();
    inButton->click();
    const int zoomed = a->zoomPercent();
    QVERIFY(zoomed > 100);
    QCOMPARE(resetButton->text(), QStringLiteral("%1%").arg(zoomed));

    // Another document keeps its own zoom, and the label follows the tab.
    DocumentView *b = window()->openFile(file(QStringLiteral("b.md")));
    QCOMPARE(b->zoomPercent(), 100);
    QCOMPARE(resetButton->text(), QStringLiteral("100%"));
    zoomOut->trigger();
    QVERIFY(b->zoomPercent() < 100);
    group()->setCurrentIndex(0);
    QCOMPARE(resetButton->text(), QStringLiteral("%1%").arg(zoomed));

    // Reset returns the current document to the Preferences size only.
    resetButton->click();
    QCOMPARE(a->zoomPercent(), 100);
    QCOMPARE(resetButton->text(), QStringLiteral("100%"));
    QVERIFY(b->zoomPercent() < 100);

    // The keys work with the View menu closed and the document focused:
    // Ctrl++ and Ctrl+= zoom in, Ctrl+- zooms out, Ctrl+0 resets.
    window()->activateWindow();
    a->setFocus();
    QTRY_VERIFY(QApplication::focusWidget() &&
                a->isAncestorOf(QApplication::focusWidget()));
    QTest::keySequence(window(), QKeySequence(QKeySequence::ZoomIn));
    QVERIFY(a->zoomPercent() > 100);
    QCOMPARE(resetButton->text(), QStringLiteral("%1%").arg(a->zoomPercent()));
    const int afterPlus = a->zoomPercent();
    QTest::keySequence(window(), QKeySequence(QStringLiteral("Ctrl+=")));
    QVERIFY(a->zoomPercent() > afterPlus);
    QTest::keySequence(window(), QKeySequence(QStringLiteral("Ctrl+0")));
    QCOMPARE(a->zoomPercent(), 100);
    QTest::keySequence(window(), QKeySequence(QKeySequence::ZoomOut));
    QVERIFY(a->zoomPercent() < 100);
    QCOMPARE(resetButton->text(), QStringLiteral("%1%").arg(a->zoomPercent()));
    QTest::keySequence(window(), QKeySequence(QStringLiteral("Ctrl+0")));
    QCOMPARE(a->zoomPercent(), 100);
    QVERIFY(b->zoomPercent() < 100);

    group()->closeAll();
    settle();
    QVERIFY(!zoomIn->isEnabled());
    QCOMPARE(resetButton->text(), QStringLiteral("100%"));
  }

  // The percentage has a fixed width, so the buttons beside it stay put as the
  // number changes, and it is re-measured when the font changes.
  void zoomPercentageKeepsItsWidth() {
    DocumentView *doc = window()->openFile(file(QStringLiteral("a.md")));
    auto *reset =
        window()->findChild<QToolButton *>(QStringLiteral("zoomReset"));
    auto *zoomIn = window()->findChild<QToolButton *>(QStringLiteral("zoomIn"));
    QVERIFY(reset && zoomIn);
    settle();
    const int width = reset->width();
    const int inX = zoomIn->mapTo(window(), QPoint()).x();
    for(int i = 0; i < 6; ++i) doc->zoomIn();
    settle();
    QVERIFY(reset->text() != QStringLiteral("100%"));
    QCOMPARE(reset->width(), width);
    QCOMPARE(zoomIn->mapTo(window(), QPoint()).x(), inX);
    for(int i = 0; i < 12; ++i) doc->zoomOut();
    settle();
    QCOMPARE(reset->width(), width);
    QCOMPARE(zoomIn->mapTo(window(), QPoint()).x(), inX);

    // Zoom stops at 999%, so the label never needs a fourth digit.
    for(int i = 0; i < 300; ++i) doc->zoomIn();
    settle();
    QVERIFY(doc->zoomPercent() <= 999);
    QVERIFY(doc->zoomPercent() > 900);
    QCOMPARE(reset->width(), width);
    QCOMPARE(zoomIn->mapTo(window(), QPoint()).x(), inX);

    // And it stops above 0%: the document font never goes below 1 point.
    for(int i = 0; i < 600; ++i) doc->zoomOut();
    settle();
    QVERIFY(doc->zoomPercent() > 0);
    QVERIFY(doc->zoomPercent() < 20);
    QCOMPARE(reset->width(), width);

    // A bigger font on the label (however it arrives) widens it to fit.
    QFont bigger = reset->font();
    bigger.setPointSizeF(bigger.pointSizeF() * 2);
    reset->setFont(bigger);
    settle();
    QVERIFY(reset->width() > width);
    QVERIFY(reset->width() >=
            QFontMetrics(bigger).horizontalAdvance(QStringLiteral("999%")));
  }

  // === Scrolling ==========================================================

  // tests/fixtures/long-code-tail.md: a long document whose last part is large
  // code blocks with long lines. While Qt lays it out in steps, QTextEdit sizes
  // the scrollbar by scaling the height so far by the share of characters laid
  // out, and long unwrapped lines pack many characters into little height, so
  // the estimate overshoots. The scrollbar must end up matching the finished
  // layout, or the document ends in a screenful (or more) of empty space.
  void scrollRangeMatchesTheFinishedLayout() {
    window()->resize(1500, 1000);
    settle();
    DocumentView *doc =
        window()->openFile(fixture(QStringLiteral("long-code-tail.md")));
    QVERIFY(doc);
    settle();
    QTextBrowser *b = browserOf(doc);
    const qreal height =
        b->document()->documentLayout()->documentSize().height();
    const int expected = qMax(0, qCeil(height) - b->viewport()->height());
    QTRY_VERIFY2(qAbs(b->verticalScrollBar()->maximum() - expected) <= 1,
                 qPrintable(QStringLiteral("scroll max %1, expected %2")
                                .arg(b->verticalScrollBar()->maximum())
                                .arg(expected)));
  }

  // Zooming relays the document out; the scroll range must follow the new
  // layout at every step, so zoom can't bring back the empty space either.
  void zoomKeepsTheScrollRangeMatchingTheLayout() {
    window()->resize(1500, 1000);
    settle();
    DocumentView *doc =
        window()->openFile(fixture(QStringLiteral("long-code-tail.md")));
    QVERIFY(doc);
    settle();
    QTextBrowser *b = browserOf(doc);
    auto check = [&](const char *step) {
      const qreal height =
          b->document()->documentLayout()->documentSize().height();
      const int expected = qMax(0, qCeil(height) - b->viewport()->height());
      QTRY_VERIFY2(qAbs(b->verticalScrollBar()->maximum() - expected) <= 1,
                   qPrintable(QStringLiteral("%1: scroll max %2, expected %3")
                                  .arg(QLatin1String(step))
                                  .arg(b->verticalScrollBar()->maximum())
                                  .arg(expected)));
    };
    check("opened");
    for(int i = 0; i < 4; ++i) doc->zoomIn();
    check("zoomed in");
    for(int i = 0; i < 8; ++i) doc->zoomOut();
    check("zoomed out");
    doc->resetZoom();
    check("reset");
  }

  // === Theme changes reach every open document ===========================

  void followingTheSystemReThemesOpenDocuments() {
    QSettings().setValue(QStringLiteral("theme/followSystem"), true);
    ContentTheme::active().reload();
    DocumentView *a = window()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    DocumentView *b = window()->openFile(file(QStringLiteral("b.md")));
    // A system that doesn't say which it is counts as light.
    const QColor lightPage = browserOf(a)->palette().color(QPalette::Base);
    QVERIFY(lightPage.lightness() > 128);

    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
    const bool switched =
        QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    QTest::qWait(50);
    if(!switched) {
      QGuiApplication::styleHints()->unsetColorScheme();
      QSKIP("this platform cannot be switched to a dark colour scheme");
    }
    const QColor pageA = browserOf(a)->palette().color(QPalette::Base);
    const QColor pageB = browserOf(b)->palette().color(QPalette::Base);
    QGuiApplication::styleHints()->unsetColorScheme();
    QVERIFY(pageA.lightness() < 128);
    QVERIFY(pageB.lightness() < 128);
  }

  // From one light scheme to another: the light/dark setting stays the same, so
  // the palette is the only thing that changes.
  void theChromeFollowsAPaletteChange() {
    window()->openFile(file(QStringLiteral("a.md")));
    settle();
    const QColor colour(173, 181, 198);
    QPalette palette = QGuiApplication::palette();
    palette.setColor(QPalette::Window, colour);
    palette.setColor(QPalette::WindowText, QColor(1, 2, 3));
    QApplication::setPalette(palette);
    settle();
    const QString outline = window()->findChild<OutlinePanel *>()->styleSheet();
    const QString findBar = window()->findChild<FindBar *>()->styleSheet();
    QApplication::setPalette(QPalette());
    settle();

    QVERIFY(outline.contains(QStringLiteral("#010203")));
    QVERIFY(findBar.contains(colour.name()));
  }
};

MDV_TEST_MAIN(TestMainWindow)
#include "tst_mainwindow.moc"
