// Tabs, groups and splits (src/EditorGroup.*, src/EditorArea.*, src/TabBar.*):
// opening and closing tabs, pinning, bulk closes, reopening, splitting the
// area into side-by-side groups, which group is "active", and dragging tabs
// between groups.

#include <QAbstractButton>
#include <QDataStream>
#include <QDrag>
#include <QDropEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QPointer>
#include <QSaveFile>
#include <QSignalSpy>
#include <QSplitter>
#include <QStyle>
#include <QTabBar>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>
#include <algorithm>

#include "DocumentHarness.h"
#include "EditorArea.h"
#include "EditorGroup.h"
#include "TabBar.h"
#include "TestSupport.h"

using namespace mdvtest;

namespace {

QAction *actionNamed(QMenu &menu, const QString &text) {
  for(QAction *a : menu.actions()) {
    QString t = a->text();
    t.remove(QLatin1Char('&'));
    if(t == text) return a;
  }
  return nullptr;
}

using FileState = DocumentView::FileState;

QStringList tabNames(EditorGroup *g) {
  QStringList names;
  for(int i = 0; i < g->count(); ++i) names << g->tabText(i);
  return names;
}

// The close / unpin button on a tab.
QAbstractButton *tabButton(EditorGroup *g, int index) {
  const auto side = QTabBar::ButtonPosition(g->style()->styleHint(
      QStyle::SH_TabBar_CloseButtonPosition, nullptr, g->tabBar()));
  return qobject_cast<QAbstractButton *>(g->tabBar()->tabButton(index, side));
}

// What a tab drag carries: the group it came from and the tab's index.
QMimeData *tabPayload(EditorGroup *source, int index) {
  auto *mime = new QMimeData;
  mime->setData(QString::fromLatin1(TabBar::mimeType()),
                static_cast<TabBar *>(source->tabBar())->dragPayload(index));
  return mime;
}

// A spot on a tab: `fx` of the way along it.
QPoint onTab(QTabBar *bar, int index, double fx) {
  const QRect r = bar->tabRect(index);
  return {r.left() + static_cast<int>(r.width() * fx), r.center().y()};
}

// Deliver a drag-and-drop to `target` at `pos` the way the windowing system
// would: enter, move, then drop only if the move was accepted. Returns
// whether the target accepted the drag at that spot.
bool dragAndDrop(QWidget *target, const QPoint &pos, QMimeData *mime) {
  QDragEnterEvent enter(mdvtest::dragPos(pos), Qt::MoveAction | Qt::CopyAction,
                        mime, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(target, &enter);
  QDragMoveEvent move(mdvtest::dragPos(pos), Qt::MoveAction | Qt::CopyAction,
                      mime, Qt::LeftButton, Qt::NoModifier);
  move.ignore();
  QApplication::sendEvent(target, &move);
  const bool accepted = move.isAccepted();
  if(accepted) {
    QDropEvent drop(QPointF(pos), Qt::MoveAction | Qt::CopyAction, mime,
                    Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(target, &drop);
  } else {
    QDragLeaveEvent leave;
    QApplication::sendEvent(target, &leave);
  }
  delete mime;
  return accepted;
}

// A point inside a group's document area, as fractions of that area.
QPoint bodyPoint(EditorGroup *g, double fx, double fy) {
  const int top =
      g->tabBar()->isVisible() ? g->tabBar()->geometry().bottom() + 1 : 0;
  return {static_cast<int>(g->width() * fx),
          top + static_cast<int>((g->height() - top) * fy)};
}

}  // namespace

class TestEditor : public QObject {
  Q_OBJECT

  QString m_dir;
  int m_serial = 0;
  QPointer<EditorArea> m_area;
  QPointer<QWidget> m_window;  // stands in for the main window

  QString file(const QString &name, const QByteArray &content = QByteArray()) {
    return writeFile(m_dir, name,
                     content.isEmpty() ? "# " + name.toUtf8() + "\n\nbody\n"
                                       : content);
  }

  EditorArea *area() {
    if(!m_area) {
      // The area always lives inside a window in the app; give it one here.
      m_window = new QWidget;
      auto *layout = new QVBoxLayout(m_window);
      layout->setContentsMargins(0, 0, 0, 0);
      m_area = new EditorArea(m_window);
      layout->addWidget(m_area);
      m_window->resize(1000, 700);
      m_window->show();
      if(!QTest::qWaitForWindowExposed(m_window)) qFatal("never exposed");
    }
    return m_area;
  }

  QList<EditorGroup *> groups() {
    return area()->findChildren<EditorGroup *>();
  }

  // The splitters that arrange groups (not the outline splitter that every
  // document carries inside itself).
  QList<QSplitter *> layoutSplitters() {
    QList<QSplitter *> out;
    for(QSplitter *s : area()->findChildren<QSplitter *>()) {
      bool insideDocument = false;
      for(QWidget *w = s->parentWidget(); w && w != area();
          w = w->parentWidget())
        if(qobject_cast<DocumentView *>(w)) insideDocument = true;
      if(!insideDocument) out << s;
    }
    return out;
  }

  EditorGroup *otherGroup(EditorGroup *than) {
    for(EditorGroup *g : groups())
      if(g != than) return g;
    return nullptr;
  }

  // Let deleteLater()d tabs and groups actually go away.
  static void settle() {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTest::qWait(20);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

private slots:
  void init() {
    resetState();
    m_dir = sandbox().path() + QStringLiteral("/editor%1").arg(++m_serial);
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
    if(const QString wrong = documentsLeftOver(); !wrong.isEmpty())
      QTest::qFail(qPrintable(wrong), __FILE__, __LINE__);
  }

  // === Opening ===========================================================

  void theAreaStartsWithOneEmptyGroup() {
    QCOMPARE(groups().size(), 1);
    QCOMPARE(area()->activeGroup(), groups().constFirst());
    QCOMPARE(area()->activeGroup()->count(), 0);
    QCOMPARE(area()->currentDocument(), nullptr);
    QVERIFY(!area()->hasUnpinnedTabs());
    QVERIFY(!area()->hasClosedTabs());
  }

  void openingAFileAddsATabNamedAfterIt() {
    QSignalSpy current(area(), &EditorArea::currentDocumentChanged);
    const QString path = file(QStringLiteral("notes.md"));
    DocumentView *doc = area()->openFile(path);
    QVERIFY(doc);
    EditorGroup *g = area()->activeGroup();
    QCOMPARE(g->count(), 1);
    QCOMPARE(g->tabText(0), QStringLiteral("notes.md"));
    QCOMPARE(g->tabToolTip(0), QFileInfo(path).canonicalFilePath());
    QCOMPARE(g->currentDocument(), doc);
    QCOMPARE(area()->currentDocument(), doc);
    QVERIFY(area()->hasUnpinnedTabs());
    QCOMPARE(current.count(), 1);
    QCOMPARE(current[0][0].value<DocumentView *>(), doc);
  }

  void aNewTabOpensToTheRightAndBecomesCurrent() {
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    DocumentView *c = area()->openFile(file(QStringLiteral("c.md")));
    QCOMPARE(tabNames(area()->activeGroup()),
             QStringList({"a.md", "b.md", "c.md"}));
    QCOMPARE(area()->currentDocument(), c);
  }

  // Opening a file that already has a tab goes to that tab.
  void openingAnOpenFileFocusesItsTab() {
    const QString a = file(QStringLiteral("a.md"));
    DocumentView *first = area()->openFile(a);
    area()->openFile(file(QStringLiteral("b.md")));
    QCOMPARE(area()->activeGroup()->currentIndex(), 1);

    QCOMPARE(area()->openFile(a), first);
    QCOMPARE(area()->activeGroup()->count(), 2);
    QCOMPARE(area()->activeGroup()->currentIndex(), 0);

    // The same file reached by a different spelling of its path.
    QDir().mkpath(m_dir + QStringLiteral("/sub"));
    QCOMPARE(area()->openFile(m_dir + QStringLiteral("/sub/../a.md")), first);
    QCOMPARE(area()->activeGroup()->count(), 2);
  }

  void openingAMissingFileAddsNoTab() {
    area()->openFile(file(QStringLiteral("a.md")));
    bool warned = false;
    answerNextMessageBox(QMessageBox::Ok, &warned);
    QCOMPARE(area()->openFile(m_dir + QStringLiteral("/missing.md")), nullptr);
    QVERIFY(warned);
    QCOMPARE(area()->activeGroup()->count(), 1);
  }

  void switchingTabsReportsTheCurrentDocument() {
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    DocumentView *b = area()->openFile(file(QStringLiteral("b.md")));
    QSignalSpy current(area(), &EditorArea::currentDocumentChanged);
    area()->activeGroup()->setCurrentIndex(0);
    QCOMPARE(current.count(), 1);
    QCOMPARE(current[0][0].value<DocumentView *>(), a);
    QCOMPARE(area()->currentDocument(), a);
    Q_UNUSED(b);
  }

  // Clicking a tab puts keyboard focus in that tab's document, not on the tab
  // bar, so the arrow and page keys scroll it straight away.
  void clickingATabFocusesItsDocumentForTheKeys() {
    QByteArray md = "# Long\n\n";
    for(int i = 0; i < 200; ++i) md += "Line " + QByteArray::number(i) + "\n\n";
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md"), md));
    area()->openFile(file(QStringLiteral("b.md")));
    m_window->activateWindow();
    QTabBar *bar = area()->activeGroup()->tabBar();
    QTest::mouseClick(bar, Qt::LeftButton, {}, bar->tabRect(0).center());
    QTRY_VERIFY(QApplication::focusWidget() &&
                a->isAncestorOf(QApplication::focusWidget()));
    QCOMPARE(area()->currentDocument(), a);

    QScrollBar *v = browserOf(a)->verticalScrollBar();
    QCOMPARE(v->value(), 0);
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_PageDown);
    QVERIFY(v->value() > 0);
    const int afterPage = v->value();
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Down);
    QVERIFY(v->value() > afterPage);
  }

  // === One document, no tabs =============================================

  void aDocumentOnItsOwnHasNoTab() {
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    EditorGroup *g = area()->activeGroup();
    QCoreApplication::processEvents();
    QVERIFY(!g->tabBar()->isVisible());
    // And the page gets the room.
    QCOMPARE(a->mapTo(g, QPoint(0, 0)).y(), 0);

    area()->openFile(file(QStringLiteral("b.md")));
    QCoreApplication::processEvents();
    QVERIFY(g->tabBar()->isVisible());
    g->setCurrentIndex(0);
    QCoreApplication::processEvents();
    QVERIFY(a->mapTo(g, QPoint(0, 0)).y() >= g->tabBar()->height());

    g->closeTab(1);
    settle();
    QVERIFY(!g->tabBar()->isVisible());
    QCOMPARE(a->mapTo(g, QPoint(0, 0)).y(), 0);
  }

  // Split, the tabs are there to drag, even with nothing else open yet.
  void aSplitWindowKeepsItsTabs() {
    area()->openFile(file(QStringLiteral("a.md")));
    EditorGroup *left = area()->activeGroup();
    area()->splitActive(EditorArea::Right);
    EditorGroup *right = area()->activeGroup();
    QVERIFY(left->tabBar()->isVisibleTo(left));
    area()->openFile(file(QStringLiteral("b.md")));
    QVERIFY(left->tabBar()->isVisibleTo(left));
    QVERIFY(right->tabBar()->isVisibleTo(right));

    // Closing one side leaves one document, and one group.
    right->closeTab(0);
    settle();
    QCOMPARE(groups().size(), 1);
    QVERIFY(!left->tabBar()->isVisible());
  }

  // === Closing ===========================================================

  void closingATabRemovesItAndFreesTheDocument() {
    EditorGroup *g = area()->activeGroup();
    QPointer<DocumentView> a = area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    QSignalSpy closed(g, &EditorGroup::tabClosed);
    const QString path = a->filePath();

    g->closeTab(0);
    settle();
    QCOMPARE(tabNames(g), QStringList({"b.md"}));
    QCOMPARE(closed.count(), 1);
    QCOMPARE(closed[0][0].toString(), path);
    QVERIFY2(a.isNull(), "a closed tab's document should be destroyed");
    QVERIFY(area()->hasClosedTabs());
  }

  void theTabButtonClosesTheTab() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    QAbstractButton *btn = tabButton(g, 0);
    QVERIFY(btn);
    QCOMPARE(btn->toolTip(), QStringLiteral("Close"));
    btn->click();
    settle();
    QCOMPARE(tabNames(g), QStringList({"b.md"}));
    // The remaining tab still has a working button of its own.
    QVERIFY(tabButton(g, 0));
    tabButton(g, 0)->click();
    settle();
    QCOMPARE(g->count(), 0);
  }

  void closingTheCurrentTabMovesToANeighbour() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    DocumentView *b = area()->openFile(file(QStringLiteral("b.md")));
    area()->openFile(file(QStringLiteral("c.md")));
    QSignalSpy current(area(), &EditorArea::currentDocumentChanged);
    g->closeTab(2);
    settle();
    QCOMPARE(area()->currentDocument(), b);
    QCOMPARE(current.last()[0].value<DocumentView *>(), b);
  }

  void closingTheLastTabLeavesAnEmptyGroup() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    QSignalSpy current(area(), &EditorArea::currentDocumentChanged);
    g->closeTab(0);
    settle();
    QCOMPARE(groups().size(), 1);
    QCOMPARE(g->count(), 0);
    QCOMPARE(area()->currentDocument(), nullptr);
    QVERIFY(current.count() >= 1);
    QCOMPARE(current.last()[0].value<DocumentView *>(), nullptr);
    // And the empty group is still usable.
    QVERIFY(area()->openFile(file(QStringLiteral("b.md"))));
    QCOMPARE(g->count(), 1);
  }

  // === Pinning ===========================================================

  void pinnedTabsClusterAtTheLeftInOrder() {
    EditorGroup *g = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    DocumentView *b = area()->openFile(file(QStringLiteral("b.md")));
    DocumentView *c = area()->openFile(file(QStringLiteral("c.md")));
    DocumentView *d = area()->openFile(file(QStringLiteral("d.md")));

    c->setPinned(true);
    QCOMPARE(tabNames(g), QStringList({"c.md", "a.md", "b.md", "d.md"}));
    d->setPinned(true);
    QCOMPARE(tabNames(g), QStringList({"c.md", "d.md", "a.md", "b.md"}));
    // Unpinning drops a tab to the front of the unpinned ones.
    c->setPinned(false);
    QCOMPARE(tabNames(g), QStringList({"d.md", "c.md", "a.md", "b.md"}));
    // Each tab still shows its own document.
    QCOMPARE(g->documentAt(0), d);
    QCOMPARE(g->documentAt(1), c);
    QCOMPARE(g->documentAt(2), a);
    QCOMPARE(g->documentAt(3), b);
  }

  void pinningKeepsTheSameDocumentCurrent() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    DocumentView *b = area()->openFile(file(QStringLiteral("b.md")));
    DocumentView *c = area()->openFile(file(QStringLiteral("c.md")));
    g->setCurrentIndex(1);
    c->setPinned(true);
    QCOMPARE(g->currentDocument(), b);
  }

  // A pinned tab's button unpins it; it takes a second click to close.
  void aPinnedTabsButtonUnpinsInsteadOfClosing() {
    EditorGroup *g = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    a->setPinned(true);
    QCOMPARE(tabButton(g, 0)->toolTip(), QStringLiteral("Unpin"));
    tabButton(g, 0)->click();
    settle();
    QCOMPARE(g->count(), 1);
    QVERIFY(!a->isPinned());
    QCOMPARE(tabButton(g, 0)->toolTip(), QStringLiteral("Close"));
    tabButton(g, 0)->click();
    settle();
    QCOMPARE(g->count(), 0);
  }

  void bulkClosesSpareThePinnedTabs() {
    EditorGroup *g = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    area()->openFile(file(QStringLiteral("c.md")));
    DocumentView *d = area()->openFile(file(QStringLiteral("d.md")));
    area()->openFile(file(QStringLiteral("e.md")));
    a->setPinned(true);  // a | b c d e
    d->setPinned(true);  // a d | b c e
    QCOMPARE(tabNames(g),
             QStringList({"a.md", "d.md", "b.md", "c.md", "e.md"}));

    g->closeToRight(2);  // right of b: c, e
    settle();
    QCOMPARE(tabNames(g), QStringList({"a.md", "d.md", "b.md"}));

    area()->openFile(file(QStringLiteral("f.md")));
    g->closeOthers(g->count() - 1);  // keep f; b goes, pinned stay
    settle();
    QCOMPARE(tabNames(g), QStringList({"a.md", "d.md", "f.md"}));

    g->closeAll();
    settle();
    QCOMPARE(tabNames(g), QStringList({"a.md", "d.md"}));
    QVERIFY(!g->hasUnpinnedTabs());
    QVERIFY(!area()->hasUnpinnedTabs());

    // An explicit close still removes a pinned tab.
    g->closeTab(0);
    settle();
    QCOMPARE(tabNames(g), QStringList({"d.md"}));
  }

  void pinChangesAreAnnounced() {
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    QSignalSpy spy(area(), &EditorArea::pinStateChanged);
    a->setPinned(true);
    QCOMPARE(spy.count(), 1);
    a->setPinned(false);
    QCOMPARE(spy.count(), 2);
  }

  // === Keyboard tab navigation ===========================================

  void nextAndPreviousTabWrapAround() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    g->nextTab();  // one tab: nothing to do
    QCOMPARE(g->currentIndex(), 0);
    area()->openFile(file(QStringLiteral("b.md")));
    area()->openFile(file(QStringLiteral("c.md")));
    QCOMPARE(g->currentIndex(), 2);
    g->nextTab();
    QCOMPARE(g->currentIndex(), 0);
    g->previousTab();
    QCOMPARE(g->currentIndex(), 2);
    g->previousTab();
    QCOMPARE(g->currentIndex(), 1);
  }

  void movingATabStopsAtTheEdges() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    DocumentView *c = area()->openFile(file(QStringLiteral("c.md")));
    g->moveCurrentTabRight();  // already last
    QCOMPARE(tabNames(g), QStringList({"a.md", "b.md", "c.md"}));
    g->moveCurrentTabLeft();
    QCOMPARE(tabNames(g), QStringList({"a.md", "c.md", "b.md"}));
    QCOMPARE(g->currentDocument(), c);
    g->moveCurrentTabLeft();
    g->moveCurrentTabLeft();  // already first
    QCOMPARE(tabNames(g), QStringList({"c.md", "a.md", "b.md"}));
    QCOMPARE(g->currentDocument(), c);
    QCOMPARE(g->documentAt(0), c);
  }

  // An unpinned tab can't be moved in among the pinned ones.
  void aTabCannotCrossThePinBoundary() {
    EditorGroup *g = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    DocumentView *b = area()->openFile(file(QStringLiteral("b.md")));
    a->setPinned(true);
    g->setCurrentWidget(b);
    g->moveCurrentTabLeft();
    QCOMPARE(tabNames(g), QStringList({"a.md", "b.md"}));
    g->setCurrentWidget(a);
    g->moveCurrentTabRight();
    QCOMPARE(tabNames(g), QStringList({"a.md", "b.md"}));
  }

  // === Tab context menu ==================================================

  void theTabMenuReflectsAndChangesTheDocumentsState() {
    EditorGroup *g = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    {
      QMenu menu;
      g->populateTabContextMenu(&menu, a);
      QAction *pin = actionNamed(menu, QStringLiteral("Pin"));
      QAction *watch = actionNamed(menu, QStringLiteral("Watch for changes"));
      QAction *outline = actionNamed(menu, QStringLiteral("Show Outline"));
      QVERIFY(pin && watch && outline);
      QVERIFY(!pin->isChecked());
      QVERIFY(watch->isChecked());
      QVERIFY(!outline->isChecked());
      pin->trigger();
      watch->trigger();
      outline->trigger();
    }
    QVERIFY(a->isPinned());
    QVERIFY(!a->isWatching());
    QVERIFY(a->outlineVisible());
    {
      QMenu menu;
      g->populateTabContextMenu(&menu, a);
      QVERIFY(actionNamed(menu, QStringLiteral("Pin"))->isChecked());
      QVERIFY(
          !actionNamed(menu, QStringLiteral("Watch for changes"))->isChecked());
      QVERIFY(actionNamed(menu, QStringLiteral("Show Outline"))->isChecked());
    }
  }

  void theTabMenuShowsAndHidesTheProperties() {
    EditorGroup *g = area()->activeGroup();
    DocumentView *plain = area()->openFile(file(QStringLiteral("a.md")));
    QMenu plainMenu;
    g->populateTabContextMenu(&plainMenu, plain);
    QVERIFY(!actionNamed(plainMenu, QStringLiteral("Show Properties"))
                 ->isEnabled());

    DocumentView *doc = area()->openFile(
        writeFile(m_dir, QStringLiteral("front.md"), "---\na: 1\n---\ntext\n"));
    QMenu menu;
    g->populateTabContextMenu(&menu, doc);
    QAction *properties = actionNamed(menu, QStringLiteral("Show Properties"));
    QVERIFY(properties->isEnabled());
    QVERIFY(properties->isChecked());
    properties->trigger();
    QVERIFY(!doc->propertiesVisible());

    // A split shows the same page, so it starts with the same panel.
    actionNamed(menu, QStringLiteral("Split Right"))->trigger();
    DocumentView *clone = area()->currentDocument();
    QVERIFY(clone && clone != doc);
    QCOMPARE(clone->filePath(), doc->filePath());
    QVERIFY(!clone->propertiesVisible());
  }

  // A split shows the same branches of the Properties tree open, and so the
  // same line at the top: the place is kept by counting characters, and the
  // open branches are some of them.
  void aSplitOpensTheSameBranchesOfTheProperties() {
    EditorGroup *g = area()->activeGroup();
    QByteArray text = "---\nsidebar:\n  order: 3\n  label: Types\n  badge:\n"
                      "    text: New\n---\n\n";
    for(int i = 0; i < 80; ++i)
      text += "Paragraph " + QByteArray::number(i) + " of the body.\n\n";
    DocumentView *doc =
        area()->openFile(writeFile(m_dir, QStringLiteral("tree.md"), text));
    doc->setPropertiesExpanded(true);
    doc->setOpenProperties(
        {QStringLiteral("/sidebar"), QStringLiteral("/sidebar/badge")});
    const auto shown = [](DocumentView *view) {
      return view->findChild<QTextBrowser *>()->toPlainText();
    };
    QVERIFY(shown(doc).contains(QLatin1String("text: New")));
    doc->scrollToAnchor(
        static_cast<int>(shown(doc).indexOf(QLatin1String("Paragraph 20 "))));
    const int top = doc->topAnchor();

    QMenu menu;
    g->populateTabContextMenu(&menu, doc);
    actionNamed(menu, QStringLiteral("Split Right"))->trigger();
    DocumentView *clone = area()->currentDocument();
    QVERIFY(clone && clone != doc);
    QCOMPARE(clone->openProperties(), doc->openProperties());
    QVERIFY(shown(clone).contains(QLatin1String("text: New")));
    // The same text is at the top of both.
    const auto topLine = [&](DocumentView *view) {
      return shown(view).mid(view->topAnchor(), 12);
    };
    QTRY_COMPARE(topLine(clone), topLine(doc));
    QVERIFY2(topLine(clone).startsWith(QLatin1String("Paragraph")),
             qPrintable(topLine(clone)));
    Q_UNUSED(top);
  }

  // Bulk-close entries grey out when they would close nothing.
  void bulkCloseEntriesAreEnabledOnlyWhenTheyWouldCloseSomething() {
    EditorGroup *g = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    auto enabled = [&](DocumentView *doc, const QString &name) {
      QMenu menu;
      g->populateTabContextMenu(&menu, doc);
      return actionNamed(menu, name)->isEnabled();
    };
    QVERIFY(enabled(a, QStringLiteral("Close")));
    QVERIFY(!enabled(a, QStringLiteral("Close Others")));
    QVERIFY(!enabled(a, QStringLiteral("Close to the Right")));
    QVERIFY(enabled(a, QStringLiteral("Close Group")));

    DocumentView *b = area()->openFile(file(QStringLiteral("b.md")));
    QVERIFY(enabled(a, QStringLiteral("Close Others")));
    QVERIFY(enabled(a, QStringLiteral("Close to the Right")));
    QVERIFY(!enabled(b, QStringLiteral("Close to the Right")));

    b->setPinned(true);  // b | a
    QVERIFY(enabled(b, QStringLiteral("Close Others")));
    QVERIFY(!enabled(a, QStringLiteral("Close Others")));
    a->setPinned(true);
    QVERIFY(!enabled(a, QStringLiteral("Close Group")));
    QVERIFY(enabled(a, QStringLiteral("Close")));
  }

  void theTabMenuClosesTheRightTabs() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    DocumentView *b = area()->openFile(file(QStringLiteral("b.md")));
    area()->openFile(file(QStringLiteral("c.md")));
    {
      QMenu menu;
      g->populateTabContextMenu(&menu, b);
      actionNamed(menu, QStringLiteral("Close to the Right"))->trigger();
      settle();
      QCOMPARE(tabNames(g), QStringList({"a.md", "b.md"}));
    }
    {
      QMenu menu;
      g->populateTabContextMenu(&menu, b);
      actionNamed(menu, QStringLiteral("Close Others"))->trigger();
      settle();
      QCOMPARE(tabNames(g), QStringList({"b.md"}));
    }
    {
      QMenu menu;
      g->populateTabContextMenu(&menu, b);
      actionNamed(menu, QStringLiteral("Close"))->trigger();
      settle();
      QCOMPARE(g->count(), 0);
    }
  }

  // "Split Right" shows the same file side by side, at the same place.
  void splitFromTheTabMenuShowsTheSameFileAtTheSamePlace() {
    EditorGroup *left = area()->activeGroup();
    DocumentView *doc =
        area()->openFile(file(QStringLiteral("long.md"), longDocument(12, 8)));
    QTest::qWait(60);
    doc->scrollToAnchor(positionOf(doc, QStringLiteral("Paragraph 6.3")));
    QTest::qWait(400);
    QVERIFY(topBlockText(doc).startsWith(QStringLiteral("Paragraph 6.3")));
    {
      QMenu menu;
      left->populateTabContextMenu(&menu, doc);
      actionNamed(menu, QStringLiteral("Split Right"))->trigger();
    }
    QTest::qWait(500);

    QCOMPARE(groups().size(), 2);
    EditorGroup *right = otherGroup(left);
    QCOMPARE(area()->activeGroup(), right);
    QCOMPARE(left->count(), 1);
    QCOMPARE(right->count(), 1);
    DocumentView *clone = right->currentDocument();
    QVERIFY(clone != doc);
    QCOMPARE(clone->filePath(), doc->filePath());
    QVERIFY(right->mapTo(area(), QPoint(0, 0)).x() >
            left->mapTo(area(), QPoint(0, 0)).x());
    QVERIFY2(topBlockText(clone).startsWith(QStringLiteral("Paragraph 6.3")),
             qPrintable(topBlockText(clone)));
    QVERIFY2(topBlockText(doc).startsWith(QStringLiteral("Paragraph 6.3")),
             qPrintable(topBlockText(doc)));
  }

  void splitDownPutsTheCopyBelow() {
    EditorGroup *top = area()->activeGroup();
    DocumentView *doc = area()->openFile(file(QStringLiteral("a.md")));
    {
      QMenu menu;
      top->populateTabContextMenu(&menu, doc);
      actionNamed(menu, QStringLiteral("Split Down"))->trigger();
    }
    QTest::qWait(50);
    EditorGroup *bottom = otherGroup(top);
    QVERIFY(bottom);
    QVERIFY(bottom->mapTo(area(), QPoint(0, 0)).y() >
            top->mapTo(area(), QPoint(0, 0)).y());
    QCOMPARE(bottom->mapTo(area(), QPoint(0, 0)).x(),
             top->mapTo(area(), QPoint(0, 0)).x());
  }

  // === Splitting =========================================================

  void splittingAddsAnEmptyActiveGroupOnTheChosenSide_data() {
    QTest::addColumn<int>("side");
    QTest::newRow("left") << static_cast<int>(EditorArea::Left);
    QTest::newRow("right") << static_cast<int>(EditorArea::Right);
    QTest::newRow("top") << static_cast<int>(EditorArea::Top);
    QTest::newRow("bottom") << static_cast<int>(EditorArea::Bottom);
  }

  void splittingAddsAnEmptyActiveGroupOnTheChosenSide() {
    QFETCH(int, side);
    EditorGroup *first = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    QSignalSpy current(area(), &EditorArea::currentDocumentChanged);
    area()->splitActive(EditorArea::SplitSide(side));
    QTest::qWait(50);

    QCOMPARE(groups().size(), 2);
    EditorGroup *fresh = area()->activeGroup();
    QVERIFY(fresh != first);
    QCOMPARE(fresh->count(), 0);
    QCOMPARE(first->currentDocument(), a);
    // The window's "current document" follows the active group: now none.
    QCOMPARE(area()->currentDocument(), nullptr);
    QCOMPARE(current.count(), 1);

    const QPoint f = first->mapTo(area(), QPoint(0, 0));
    const QPoint n = fresh->mapTo(area(), QPoint(0, 0));
    switch(EditorArea::SplitSide(side)) {
    case EditorArea::Left:
      QVERIFY(n.x() < f.x());
      break;
    case EditorArea::Right:
      QVERIFY(n.x() > f.x());
      break;
    case EditorArea::Top:
      QVERIFY(n.y() < f.y());
      break;
    case EditorArea::Bottom:
      QVERIFY(n.y() > f.y());
      break;
    }
    // The space is shared evenly.
    const bool horizontal = side == static_cast<int>(EditorArea::Left) ||
                            side == static_cast<int>(EditorArea::Right);
    const int a1 = horizontal ? first->width() : first->height();
    const int a2 = horizontal ? fresh->width() : fresh->height();
    QVERIFY2(qAbs(a1 - a2) <= 12,
             qPrintable(QStringLiteral("%1 vs %2").arg(a1).arg(a2)));
  }

  void aFileOpensInTheActiveGroup() {
    EditorGroup *first = area()->activeGroup();
    const QString a = file(QStringLiteral("a.md"));
    area()->openFile(a);
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();

    area()->openFile(file(QStringLiteral("b.md")));
    QCOMPARE(tabNames(first), QStringList({"a.md"}));
    QCOMPARE(tabNames(second), QStringList({"b.md"}));

    // The same file may be open in both groups (side-by-side reading).
    area()->openFile(a);
    QCOMPARE(tabNames(second), QStringList({"b.md", "a.md"}));
    QCOMPARE(tabNames(first), QStringList({"a.md"}));
    QVERIFY(first->documentAt(0) != second->documentAt(1));
  }

  void threeGroupsInARowShareOneSplitter() {
    area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    area()->splitActive(EditorArea::Right);
    QTest::qWait(50);
    QCOMPARE(groups().size(), 3);
    // No needless nesting: one splitter holds all three.
    QCOMPARE(layoutSplitters().size(), 1);
    // Left-to-right order: original, first split, second split.
    QList<int> xs;
    for(EditorGroup *g : groups()) xs << g->mapTo(area(), QPoint(0, 0)).x();
    std::ranges::sort(xs);
    QVERIFY(xs[0] < xs[1] && xs[1] < xs[2]);
  }

  // A group whose last tab closes disappears; the rest take its space.
  void anEmptiedGroupCollapses() {
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    QPointer<EditorGroup> second = area()->activeGroup();
    area()->openFile(file(QStringLiteral("b.md")));

    second->closeTab(0);
    settle();
    QVERIFY(second.isNull());
    QCOMPARE(groups().size(), 1);
    QCOMPARE(area()->activeGroup(), first);
    QVERIFY(layoutSplitters().isEmpty());
    QVERIFY(qAbs(first->width() - area()->width()) < 30);
    QCOMPARE(area()->currentDocument(), first->currentDocument());
  }

  void nestedSplitsCollapseBackToOneGroup() {
    area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    area()->openFile(file(QStringLiteral("b.md")));
    area()->splitActive(EditorArea::Bottom);
    area()->openFile(file(QStringLiteral("c.md")));
    area()->splitActive(EditorArea::Left);
    area()->openFile(file(QStringLiteral("d.md")));
    QTest::qWait(30);
    QCOMPARE(groups().size(), 4);

    area()->closeAllEverywhere();
    settle();
    settle();
    QCOMPARE(groups().size(), 1);
    QVERIFY(layoutSplitters().isEmpty());
    QCOMPARE(area()->activeGroup(), groups().constFirst());
    QCOMPARE(area()->activeGroup()->count(), 0);
    // Still usable afterwards.
    QVERIFY(area()->openFile(file(QStringLiteral("e.md"))));
    QCOMPARE(area()->activeGroup()->count(), 1);
    QVERIFY(area()->activeGroup()->isVisible());
  }

  void closeAllEverywhereKeepsPinnedTabsAndTheirGroups() {
    EditorGroup *first = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    a->setPinned(true);
    area()->splitActive(EditorArea::Right);
    area()->openFile(file(QStringLiteral("c.md")));

    area()->closeAllEverywhere();
    settle();
    QCOMPARE(groups().size(), 1);
    QCOMPARE(groups().constFirst(), first);
    QCOMPARE(tabNames(first), QStringList({"a.md"}));
    QCOMPARE(area()->activeGroup(), first);
  }

  void closeAllInActiveOnlyTouchesTheActiveGroup() {
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    area()->openFile(file(QStringLiteral("b.md")));
    area()->openFile(file(QStringLiteral("c.md")));
    area()->closeAllInActive();
    settle();
    QCOMPARE(groups().size(), 1);
    QCOMPARE(tabNames(first), QStringList({"a.md"}));
  }

  // === Which group is active =============================================

  // Closing the last tab of a group you are *not* working in must not pull
  // "active" away from the group you are working in.
  void closingAnotherGroupsLastTabKeepsYourGroupActive() {
    EditorGroup *first = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    area()->openFile(file(QStringLiteral("b.md")));
    area()->splitActive(EditorArea::Right);
    area()->openFile(file(QStringLiteral("c.md")));
    QTest::qWait(30);

    // Go back to working in the first group...
    QTest::mouseClick(first, Qt::LeftButton, Qt::NoModifier,
                      QPoint(first->width() - 5, 5));
    QCOMPARE(area()->activeGroup(), first);

    // ...and close the middle group's only tab with its × button.
    tabButton(second, 0)->click();
    settle();
    QCOMPARE(groups().size(), 2);
    QCOMPARE(area()->activeGroup(), first);
    QCOMPARE(area()->currentDocument(), a);
  }

  void onlyTheActiveGroupsTabChangesAreReported() {
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    area()->splitActive(EditorArea::Right);
    DocumentView *c = area()->openFile(file(QStringLiteral("c.md")));

    QSignalSpy current(area(), &EditorArea::currentDocumentChanged);
    first->setCurrentIndex(0);  // background group changes tab
    QCOMPARE(current.count(), 0);
    QCOMPARE(area()->currentDocument(), c);
  }

  void clickingInAGroupMakesItActive() {
    EditorGroup *first = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    area()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);
    m_window->activateWindow();
    QSignalSpy current(area(), &EditorArea::currentDocumentChanged);

    // Click in the empty strip right of the first group's tabs.
    QTest::mouseClick(first, Qt::LeftButton, Qt::NoModifier,
                      QPoint(first->width() - 5, 5));
    QCOMPARE(area()->activeGroup(), first);
    QCOMPARE(area()->currentDocument(), a);
    QCOMPARE(current.count(), 1);

    // Keyboard focus landing inside a document does it too.
    browserOf(second->currentDocument())->setFocus();
    if(QApplication::focusWidget() != browserOf(second->currentDocument()))
      QSKIP("this platform does not hand out keyboard focus");
    QCOMPARE(area()->activeGroup(), second);
  }

  // === Reopen closed tab =================================================

  void reopenBringsBackTabsMostRecentFirst() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    area()->openFile(file(QStringLiteral("c.md")));
    QVERIFY(!area()->hasClosedTabs());
    g->closeTab(0);  // a
    g->closeTab(1);  // c
    settle();
    QCOMPARE(tabNames(g), QStringList({"b.md"}));
    QVERIFY(area()->hasClosedTabs());

    area()->reopenLastClosed();
    QCOMPARE(tabNames(g), QStringList({"b.md", "c.md"}));
    QCOMPARE(g->currentDocument()->displayName(), QStringLiteral("c.md"));
    area()->reopenLastClosed();
    QCOMPARE(tabNames(g), QStringList({"b.md", "c.md", "a.md"}));
    QVERIFY(!area()->hasClosedTabs());
    area()->reopenLastClosed();  // nothing left: harmless
    QCOMPARE(g->count(), 3);
  }

  void reopenSkipsFilesThatNoLongerExist() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("keep.md")));
    const QString doomed = file(QStringLiteral("doomed.md"));
    area()->openFile(doomed);
    g->closeTab(0);  // keep
    g->closeTab(0);  // doomed (most recent)
    settle();
    QVERIFY(QFile::remove(doomed));

    area()->reopenLastClosed();
    QCOMPARE(tabNames(g), QStringList({"keep.md"}));
    QVERIFY(!area()->hasClosedTabs());
  }

  // Closing the same file twice leaves one entry, not two.
  void aFileClosedTwiceIsRememberedOnce() {
    EditorGroup *g = area()->activeGroup();
    const QString a = file(QStringLiteral("a.md"));
    area()->openFile(a);
    g->closeTab(0);
    area()->openFile(a);
    g->closeTab(0);
    settle();
    area()->reopenLastClosed();
    QCOMPARE(g->count(), 1);
    QVERIFY(!area()->hasClosedTabs());
  }

  void bulkClosedTabsCanAllBeReopened() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    area()->openFile(file(QStringLiteral("c.md")));
    area()->closeAllEverywhere();
    settle();
    QCOMPARE(g->count(), 0);
    area()->reopenLastClosed();
    area()->reopenLastClosed();
    area()->reopenLastClosed();
    QCOMPARE(g->count(), 3);
    QVERIFY(!area()->hasClosedTabs());
  }

  // A tab moved to another group was not closed, so there is nothing to
  // reopen.
  void movingATabIsNotClosingIt() {
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    area()->openFile(file(QStringLiteral("c.md")));
    QTest::qWait(50);
    QVERIFY(
        dragAndDrop(second, bodyPoint(second, 0.5, 0.5), tabPayload(first, 0)));
    QVERIFY(!area()->hasClosedTabs());
  }

  // === Dragging tabs between groups ======================================

  // A tab dragged over from another mdv names a tab bar by an address that
  // means nothing here, and any program can offer data of this type. Three
  // payloads that must be refused, in the body and on the tab bar, and a drop
  // of each that arrives anyway must do nothing.
  void aTabThatIsNotThisMdvsIsRefused_data() {
    QTest::addColumn<int>("kind");
    QTest::newRow("as an older mdv wrote it") << 0;
    QTest::newRow("another mdv, an address that is one of ours") << 1;
    QTest::newRow("this mdv, a tab bar since deleted") << 2;
    QTest::newRow("cut short") << 3;
  }

  void aTabThatIsNotThisMdvsIsRefused() {
    QFETCH(int, kind);
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    area()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);

    QByteArray payload;
    {
      QDataStream ds(&payload, QIODevice::WriteOnly);
      if(kind == 0)
        ds << static_cast<qintptr>(0x1000) << static_cast<qint32>(0);
      else if(kind == 1)
        ds << QUuid::createUuid()
           << reinterpret_cast<quintptr>(second->tabBar())
           << static_cast<qint32>(0);
    }
    if(kind == 2) {
      payload = static_cast<TabBar *>(second->tabBar())->dragPayload(0);
      second->closeTab(0);
      settle();
      QCOMPARE(groups().size(), 1);
    }
    if(kind == 3) {
      payload = static_cast<TabBar *>(second->tabBar())->dragPayload(0);
      payload.chop(2);
    }
    const auto offer = [&payload] {
      auto *mime = new QMimeData;
      mime->setData(QString::fromLatin1(TabBar::mimeType()), payload);
      return mime;
    };

    const QStringList before = tabNames(first);
    QVERIFY(!dragAndDrop(first, bodyPoint(first, 0.9, 0.5), offer()));
    QVERIFY(!dragAndDrop(first->tabBar(), QPoint(5, 5), offer()));
    for(QWidget *target : {static_cast<QWidget *>(first),
                           static_cast<QWidget *>(first->tabBar())}) {
      QMimeData *mime = offer();
      QDropEvent drop(QPointF(bodyPoint(first, 0.9, 0.5)), Qt::MoveAction, mime,
                      Qt::LeftButton, Qt::NoModifier);
      drop.ignore();
      QApplication::sendEvent(target, &drop);
      QVERIFY(!drop.isAccepted());
      delete mime;
    }
    settle();
    QCOMPARE(tabNames(first), before);
    QCOMPARE(groups().size(), kind == 2 ? 1 : 2);
  }

  void droppingATabOnAnotherGroupMovesItThere() {
    EditorGroup *first = area()->activeGroup();
    QPointer<DocumentView> a = area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    area()->openFile(file(QStringLiteral("c.md")));
    QTest::qWait(50);

    QVERIFY(
        dragAndDrop(second, bodyPoint(second, 0.5, 0.5), tabPayload(first, 0)));
    settle();
    QVERIFY(a);  // moved, not recreated
    QCOMPARE(tabNames(first), QStringList({"b.md"}));
    QCOMPARE(tabNames(second), QStringList({"c.md", "a.md"}));
    QCOMPARE(second->currentDocument(), a.data());
    QCOMPARE(groups().size(), 2);
    // The moved tab's button works in its new home.
    QCOMPARE(tabButton(second, 1)->toolTip(), QStringLiteral("Close"));
    tabButton(second, 1)->click();
    settle();
    QCOMPARE(tabNames(second), QStringList({"c.md"}));
  }

  void droppingATabOnAnotherGroupsTabBarMovesItThere() {
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    area()->openFile(file(QStringLiteral("c.md")));
    QTest::qWait(50);

    QVERIFY(
        dragAndDrop(second->tabBar(), QPoint(20, 10), tabPayload(first, 1)));
    settle();
    QCOMPARE(tabNames(first), QStringList({"a.md"}));
    QVERIFY(tabNames(second).contains(QStringLiteral("b.md")));
    QCOMPARE(second->count(), 2);
  }

  void droppingATabOnAnEdgeSplitsThere_data() {
    QTest::addColumn<double>("fx");
    QTest::addColumn<double>("fy");
    QTest::addColumn<int>("dx");
    QTest::addColumn<int>("dy");
    QTest::newRow("left edge") << 0.05 << 0.5 << -1 << 0;
    QTest::newRow("right edge") << 0.95 << 0.5 << 1 << 0;
    QTest::newRow("top edge") << 0.5 << 0.05 << 0 << -1;
    QTest::newRow("bottom edge") << 0.5 << 0.95 << 0 << 1;
  }

  void droppingATabOnAnEdgeSplitsThere() {
    QFETCH(double, fx);
    QFETCH(double, fy);
    QFETCH(int, dx);
    QFETCH(int, dy);
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    QPointer<DocumentView> b = area()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);

    // Drag b out of its own group and onto that group's edge.
    QVERIFY(dragAndDrop(g, bodyPoint(g, fx, fy), tabPayload(g, 1)));
    QTest::qWait(50);
    QCOMPARE(groups().size(), 2);
    EditorGroup *fresh = otherGroup(g);
    QCOMPARE(tabNames(g), QStringList({"a.md"}));
    QCOMPARE(tabNames(fresh), QStringList({"b.md"}));
    QCOMPARE(fresh->currentDocument(), b.data());
    QCOMPARE(area()->activeGroup(), fresh);
    const QPoint from = g->mapTo(area(), QPoint(0, 0));
    const QPoint to = fresh->mapTo(area(), QPoint(0, 0));
    if(dx) QVERIFY((to.x() - from.x()) * dx > 0);
    if(dy) QVERIFY((to.y() - from.y()) * dy > 0);
  }

  void droppingATabBackOnItsOwnGroupDoesNothing() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);
    QVERIFY(!dragAndDrop(g, bodyPoint(g, 0.5, 0.5), tabPayload(g, 0)));
    QCOMPARE(tabNames(g), QStringList({"a.md", "b.md"}));
    QCOMPARE(groups().size(), 1);
  }

  void pinnedTabsCannotBeDraggedToAnotherGroup() {
    EditorGroup *first = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    a->setPinned(true);
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    area()->openFile(file(QStringLiteral("c.md")));
    QTest::qWait(50);

    QVERIFY(!dragAndDrop(second, bodyPoint(second, 0.5, 0.5),
                         tabPayload(first, 0)));
    QVERIFY(!dragAndDrop(second, bodyPoint(second, 0.95, 0.5),
                         tabPayload(first, 0)));
    QVERIFY(
        !dragAndDrop(second->tabBar(), QPoint(20, 10), tabPayload(first, 0)));
    QCOMPARE(tabNames(first), QStringList({"a.md", "b.md"}));
    QCOMPARE(tabNames(second), QStringList({"c.md"}));
    QCOMPARE(groups().size(), 2);
  }

  void draggingAGroupsLastTabAwayCollapsesIt() {
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    QPointer<EditorGroup> second = area()->activeGroup();
    QPointer<DocumentView> b = area()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);

    QVERIFY(
        dragAndDrop(first, bodyPoint(first, 0.5, 0.5), tabPayload(second, 0)));
    settle();
    QVERIFY(second.isNull());
    QVERIFY(b);
    QCOMPARE(groups().size(), 1);
    QCOMPARE(tabNames(first), QStringList({"a.md", "b.md"}));
    QCOMPARE(area()->activeGroup(), first);
    QCOMPARE(area()->currentDocument(), b.data());
  }

  // Sliding a tab along its bar and then out of it hands over from QTabBar's
  // own reordering to a drag. The reordering has to be finished first, or the
  // tab stays drawn where it had slid to, with a gap beside it.
  void aTabDraggedOutAndLetGoSettlesBackInItsPlace() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);
    QTabBar *bar = g->tabBar();
    // QTabBar draws the tab being slid as a plain child widget of its own,
    // shown only while the tab is away from its place.
    const auto slidingTab = [bar]() -> QWidget * {
      for(QWidget *w :
          bar->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
        if(w->isVisible() &&
           QByteArray(w->metaObject()->className()) == "QWidget")
          return w;
      return nullptr;
    };

    const QPoint start = bar->tabRect(1).center();
    const QPoint slid = start - QPoint(30, 0);
    QTest::mousePress(bar, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(bar, start - QPoint(15, 0));
    QTest::mouseMove(bar, slid);
    QVERIFY(slidingTab());
    QVERIFY(slidingTab()->x() < bar->tabRect(1).x());

    // The drag takes over the event loop until it ends: cancel it from inside.
    QTimer::singleShot(200, bar, [this] {
      QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
      QCoreApplication::sendEvent(m_window, &esc);
    });
    QTest::mouseMove(bar, slid + QPoint(0, bar->height() + 60));

    QTRY_VERIFY(!slidingTab());
    QCOMPARE(tabNames(g), QStringList({"a.md", "b.md"}));
  }

  // A tab dragged off its bar can come back to it, landing where it is dropped.
  void aTabDroppedBackOnItsOwnBarMovesThere() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    area()->openFile(file(QStringLiteral("c.md")));
    QTest::qWait(50);
    QTabBar *bar = g->tabBar();

    QVERIFY(dragAndDrop(bar, onTab(bar, 0, 0.25), tabPayload(g, 2)));
    QCOMPARE(tabNames(g), QStringList({"c.md", "a.md", "b.md"}));

    // The second half of a tab is the gap after it.
    QVERIFY(dragAndDrop(bar, onTab(bar, 1, 0.75), tabPayload(g, 0)));
    QCOMPARE(tabNames(g), QStringList({"a.md", "c.md", "b.md"}));

    // Past the last tab: to the end.
    const QPoint past(bar->tabRect(2).right() + 30, bar->height() / 2);
    QVERIFY(dragAndDrop(bar, past, tabPayload(g, 1)));
    QCOMPARE(tabNames(g), QStringList({"a.md", "b.md", "c.md"}));

    // Either side of where it already is: it stays.
    QVERIFY(dragAndDrop(bar, onTab(bar, 1, 0.25), tabPayload(g, 1)));
    QVERIFY(dragAndDrop(bar, onTab(bar, 1, 0.75), tabPayload(g, 1)));
    QCOMPARE(tabNames(g), QStringList({"a.md", "b.md", "c.md"}));
    QCOMPARE(groups().size(), 1);
  }

  void aTabDroppedBetweenAnotherGroupsTabsLandsThere() {
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    QPointer<DocumentView> b = area()->openFile(file(QStringLiteral("b.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    area()->openFile(file(QStringLiteral("c.md")));
    area()->openFile(file(QStringLiteral("d.md")));
    QTest::qWait(50);
    QTabBar *bar = second->tabBar();

    QVERIFY(dragAndDrop(bar, onTab(bar, 1, 0.25), tabPayload(first, 1)));
    settle();
    QCOMPARE(tabNames(first), QStringList({"a.md"}));
    QCOMPARE(tabNames(second), QStringList({"c.md", "b.md", "d.md"}));
    QCOMPARE(second->currentWidget(), b.data());
  }

  // While a tab is held over a bar, the bar marks where it would land.
  void aTabHeldOverABarShowsWhereItWouldLand() {
    EditorGroup *g = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);
    auto *bar = static_cast<TabBar *>(g->tabBar());
    QCOMPARE(bar->dropIndex(), -1);

    std::unique_ptr<QMimeData> mime(tabPayload(g, 0));
    const auto hold = [&](const QPoint &pos) {
      QDragMoveEvent move(mdvtest::dragPos(pos), Qt::MoveAction, mime.get(),
                          Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(bar, &move);
    };
    QDragEnterEvent enter(mdvtest::dragPos(onTab(bar, 0, 0.25)), Qt::MoveAction,
                          mime.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(bar, &enter);
    hold(onTab(bar, 0, 0.25));
    QCOMPARE(bar->dropIndex(), 0);
    hold(onTab(bar, 0, 0.75));
    QCOMPARE(bar->dropIndex(), 1);
    hold(onTab(bar, 1, 0.75));
    QCOMPARE(bar->dropIndex(), 2);

    QDragLeaveEvent leave;
    QApplication::sendEvent(bar, &leave);
    QCOMPARE(bar->dropIndex(), -1);
  }

  // Pinned tabs keep to the start of the bar, whatever is dropped where.
  void aDropOnABarKeepsPinnedTabsFirst() {
    EditorGroup *g = area()->activeGroup();
    DocumentView *a = area()->openFile(file(QStringLiteral("a.md")));
    area()->openFile(file(QStringLiteral("b.md")));
    area()->openFile(file(QStringLiteral("c.md")));
    a->setPinned(true);
    QTest::qWait(50);
    QTabBar *bar = g->tabBar();

    // c, dropped before the pinned a, goes just after it.
    QVERIFY(dragAndDrop(bar, onTab(bar, 0, 0.25), tabPayload(g, 2)));
    QCOMPARE(tabNames(g), QStringList({"a.md", "c.md", "b.md"}));

    // The pinned a, dropped at the far end, stays first.
    QVERIFY(dragAndDrop(bar, onTab(bar, 2, 0.75), tabPayload(g, 0)));
    QCOMPARE(tabNames(g), QStringList({"a.md", "c.md", "b.md"}));
  }

  // A link clicked in a tab that has been moved between groups asks for the
  // file once, not once per group it has lived in.
  void aMovedTabsLinksAskToOpenOnce() {
    EditorGroup *first = area()->activeGroup();
    file(QStringLiteral("other.md"));
    DocumentView *a =
        area()->openFile(file(QStringLiteral("a.md"), "[target](other.md)\n"));
    area()->openFile(file(QStringLiteral("b.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    area()->openFile(file(QStringLiteral("c.md")));
    QTest::qWait(50);
    QVERIFY(dragAndDrop(second, bodyPoint(second, 0.5, 0.5),
                        tabPayload(first, first->indexOf(a))));
    QTest::qWait(50);
    QCOMPARE(second->currentDocument(), a);

    QSignalSpy requests(area(), &EditorArea::openFileRequested);
    QVERIFY(clickText(a, QStringLiteral("target")));
    QCOMPARE(requests.count(), 1);
  }

  // Splitting a group's only tab off to its own edge would give what is
  // there already. It used to empty the group, which was then removed, and
  // the document went with it.
  void droppingAGroupsOnlyTabOnItsOwnEdgeDoesNothing() {
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    QPointer<DocumentView> b = area()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);

    for(const QPointF &at : {QPointF(0.9, 0.5), QPointF(0.1, 0.5),
                             QPointF(0.5, 0.1), QPointF(0.5, 0.9)}) {
      const QPoint pos = bodyPoint(second, at.x(), at.y());
      QVERIFY(!dragAndDrop(second, pos, tabPayload(second, 0)));
      // And a drop that arrives all the same.
      QMimeData *mime = tabPayload(second, 0);
      QDropEvent drop(QPointF(pos), Qt::MoveAction, mime, Qt::LeftButton,
                      Qt::NoModifier);
      QApplication::sendEvent(second, &drop);
      delete mime;
      settle();
      QVERIFY(b);
      QCOMPARE(groups().size(), 2);
      QCOMPARE(tabNames(first), QStringList({"a.md"}));
      QCOMPARE(tabNames(second), QStringList({"b.md"}));
    }

    // With a second tab there is something to split off.
    area()->openFile(file(QStringLiteral("c.md")));
    QTest::qWait(50);
    QVERIFY(dragAndDrop(second, bodyPoint(second, 0.9, 0.5),
                        tabPayload(second, 0)));
    settle();
    QCOMPARE(groups().size(), 3);
  }

  // === Dropping files from the system ====================================

  void filesDroppedOnAGroupOpenThere() {
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    QTest::qWait(50);
    QCOMPARE(area()->activeGroup(), second);
    // Route drops the way the window does.
    connect(area(), &EditorArea::filesDropped, area(),
            [this](const QStringList &paths) {
              for(const QString &p : paths) area()->openFile(p);
            });
    QSignalSpy dropped(area(), &EditorArea::filesDropped);
    m_window->activateWindow();

    const QString x = file(QStringLiteral("x.md"));
    const QString y = file(QStringLiteral("y.md"));
    auto *mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(x), QUrl::fromLocalFile(y),
                   QUrl(QStringLiteral("https://example.com/not-a-file"))});
    QVERIFY(dragAndDrop(first, bodyPoint(first, 0.5, 0.5), mime));

    QCOMPARE(dropped.count(), 1);
    QCOMPARE(dropped[0][0].toStringList(), QStringList({x, y}));
    // Whether or not the window is active: a drag from a file manager
    // arrives while it has the focus, not mdv.
    QCOMPARE(area()->activeGroup(), first);
    QCOMPARE(tabNames(first), QStringList({"a.md", "x.md", "y.md"}));
    QCOMPARE(second->count(), 0);
  }

  // The usual case for a drag from a file manager: it has the focus, and
  // mdv's window is not the active one.
  void filesDroppedFromAnotherWindowOpenInTheGroupDroppedOn() {
    EditorGroup *first = area()->activeGroup();
    area()->openFile(file(QStringLiteral("a.md")));
    area()->splitActive(EditorArea::Right);
    EditorGroup *second = area()->activeGroup();
    QTest::qWait(50);
    connect(area(), &EditorArea::filesDropped, area(),
            [this](const QStringList &paths) {
              for(const QString &p : paths) area()->openFile(p);
            });

    QWidget other;
    other.show();
    other.activateWindow();
    QTest::qWait(50);
    if(m_window->isActiveWindow())
      QSKIP("this platform would not make another window the active one");
    QCOMPARE(area()->activeGroup(), second);

    auto *mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(file(QStringLiteral("x.md")))});
    QVERIFY(dragAndDrop(first, bodyPoint(first, 0.5, 0.5), mime));

    QCOMPARE(area()->activeGroup(), first);
    QCOMPARE(tabNames(first), QStringList({"a.md", "x.md"}));
    QCOMPARE(second->count(), 0);
  }

  // Shift held over Explorer proposes a move. Accepting that tells Explorer
  // the file was taken, and it deletes the original. mdv only ever reads.
  void filesOfferedAsAMoveAreTakenAsACopy() {
    EditorGroup *g = area()->activeGroup();
    const QPoint pos = bodyPoint(g, 0.5, 0.5);
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(file(QStringLiteral("x.md")))});
    const Qt::DropActions offered = Qt::MoveAction | Qt::CopyAction;

    QDragEnterEvent enter(mdvtest::dragPos(pos), offered, &mime, Qt::LeftButton,
                          Qt::ShiftModifier);
    enter.setDropAction(Qt::MoveAction);
    enter.ignore();
    QApplication::sendEvent(g, &enter);
    QVERIFY(enter.isAccepted());
    QCOMPARE(enter.dropAction(), Qt::CopyAction);

    QDragMoveEvent move(mdvtest::dragPos(pos), offered, &mime, Qt::LeftButton,
                        Qt::ShiftModifier);
    move.setDropAction(Qt::MoveAction);
    move.ignore();
    QApplication::sendEvent(g, &move);
    QVERIFY(move.isAccepted());
    QCOMPARE(move.dropAction(), Qt::CopyAction);

    QDropEvent drop(QPointF(pos), offered, &mime, Qt::LeftButton,
                    Qt::ShiftModifier);
    drop.setDropAction(Qt::MoveAction);
    drop.ignore();
    QApplication::sendEvent(g, &drop);
    QVERIFY(drop.isAccepted());
    QCOMPARE(drop.dropAction(), Qt::CopyAction);
  }

  // A source that offers only a move can't be taken up on it. A link leaves
  // its files alone as a copy does, so that will do; with neither, the drag
  // is refused and nothing opens.
  void filesOfferedOnlyAsAMoveAreRefused() {
    EditorGroup *g = area()->activeGroup();
    const QPoint pos = bodyPoint(g, 0.5, 0.5);
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(file(QStringLiteral("x.md")))});
    QSignalSpy dropped(area(), &EditorArea::filesDropped);

    for(const Qt::DropActions offered :
        {Qt::DropActions(Qt::MoveAction), Qt::MoveAction | Qt::LinkAction}) {
      const bool taken = offered.testFlag(Qt::LinkAction);
      QDragEnterEvent enter(mdvtest::dragPos(pos), offered, &mime,
                            Qt::LeftButton, Qt::NoModifier);
      enter.setDropAction(Qt::MoveAction);
      enter.ignore();
      QApplication::sendEvent(g, &enter);
      QCOMPARE(enter.isAccepted(), taken);

      QDragMoveEvent move(mdvtest::dragPos(pos), offered, &mime, Qt::LeftButton,
                          Qt::NoModifier);
      move.setDropAction(Qt::MoveAction);
      move.ignore();
      QApplication::sendEvent(g, &move);
      QCOMPARE(move.isAccepted(), taken);

      QDropEvent drop(QPointF(pos), offered, &mime, Qt::LeftButton,
                      Qt::NoModifier);
      drop.setDropAction(Qt::MoveAction);
      drop.ignore();
      QApplication::sendEvent(g, &drop);
      QCOMPARE(drop.isAccepted(), taken);
      if(taken) QCOMPARE(drop.dropAction(), Qt::LinkAction);
      QCOMPARE(dropped.count(), taken ? 1 : 0);
    }
  }

  void aDropWithNoLocalFilesIsRefused() {
    EditorGroup *g = area()->activeGroup();
    QSignalSpy dropped(area(), &EditorArea::filesDropped);
    auto *mime = new QMimeData;
    mime->setText(QStringLiteral("just some text"));
    QVERIFY(!dragAndDrop(g, bodyPoint(g, 0.5, 0.5), mime));
    QCOMPARE(dropped.count(), 0);
  }

  // === What happened to a tab's file =====================================

  static void write(const QString &path, const QByteArray &content) {
    const QFileInfo info(path);
    writeFile(info.absolutePath(), info.fileName(), content);
  }

  static QColor tabColor(EditorGroup *g, int index) {
    return g->tabBar()->tabTextColor(index);
  }

  // Updated out of sight: green until it is looked at. The tab on show needs
  // no telling.
  void aTabUpdatedOutOfSightIsGreenUntilLookedAt() {
    const QString a = file(QStringLiteral("a.md"));
    const QString b = file(QStringLiteral("b.md"));
    DocumentView *docA = area()->openFile(a);
    DocumentView *docB = area()->openFile(b);
    EditorGroup *g = area()->activeGroup();
    QTest::qWait(50);
    write(a, "# New\n");
    write(b, "# New\n");
    QTRY_COMPARE_WITH_TIMEOUT(docA->fileState(), FileState::Updated, 3000);
    QTRY_VERIFY(browserOf(docB)->toPlainText().contains(QLatin1String("New")));
    QCOMPARE(docB->fileState(), FileState::Normal);
    QVERIFY(tabColor(g, 0).green() > tabColor(g, 0).red());
    QVERIFY(!tabColor(g, 1).isValid());
    QVERIFY(g->tabToolTip(0).contains(QLatin1String("Updated")));

    g->setCurrentIndex(0);
    QCOMPARE(docA->fileState(), FileState::Normal);
    QVERIFY(!tabColor(g, 0).isValid());
    QCOMPARE(g->tabToolTip(0), QFileInfo(a).canonicalFilePath());
  }

  void openingAFileIsNotAnUpdate() {
    DocumentView view;  // not on show
    QVERIFY(view.loadFile(file(QStringLiteral("a.md"))));
    QCOMPARE(view.fileState(), FileState::Normal);
  }

  void savingWithoutAChangeIsNotAnUpdate() {
    const QString a = file(QStringLiteral("a.md"));
    DocumentView *doc = area()->openFile(a);
    area()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);
    QFile f(a);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray same = f.readAll();
    f.close();
    QSignalSpy reloaded(doc, &DocumentView::headingsChanged);
    write(a, same);
    QTRY_VERIFY_WITH_TIMEOUT(reloaded.count() > 0, 3000);
    QCOMPARE(doc->fileState(), FileState::Normal);
  }

  // Deleted: red, on show or not, and looking at it doesn't change that. Back
  // again, it is an update like any other.
  void aDeletedFileTurnsItsTabRed() {
    const QString a = file(QStringLiteral("a.md"));
    const QString b = file(QStringLiteral("b.md"));
    DocumentView *docA = area()->openFile(a);
    DocumentView *docB = area()->openFile(b);
    EditorGroup *g = area()->activeGroup();
    QTest::qWait(50);
    QVERIFY(QFile::remove(a));
    QVERIFY(QFile::remove(b));
    QTRY_COMPARE_WITH_TIMEOUT(docA->fileState(), FileState::Deleted, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(docB->fileState(), FileState::Deleted, 3000);
    for(int i : {0, 1}) {
      QVERIFY(tabColor(g, i).red() > tabColor(g, i).green());
      QVERIFY(g->tabToolTip(i).contains(QLatin1String("Deleted")));
    }
    g->setCurrentIndex(0);
    QCOMPARE(docA->fileState(), FileState::Deleted);
    QVERIFY(!browserOf(docA)->toPlainText().isEmpty());

    write(a, "# Back\n");
    write(b, "# Back\n");
    QTRY_COMPARE_WITH_TIMEOUT(docA->fileState(), FileState::Normal, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(docB->fileState(), FileState::Updated, 3000);
  }

  // A folder above the file is renamed: the file is as gone from its path as
  // one that was deleted, though nothing happened to the file itself. Renamed
  // back, it is the same file again.
  void aRenamedFolderAboveTurnsTheTabRed() {
    QDir top(m_dir);
    QVERIFY(top.mkpath(QStringLiteral("outer/inner")));
    const QString a = writeFile(top.filePath(QStringLiteral("outer/inner")),
                                QStringLiteral("a.md"), "# a\n");
    DocumentView *doc = area()->openFile(a);
    EditorGroup *g = area()->activeGroup();
    QTest::qWait(50);

    // Windows refuses to rename a folder while one below it is watched, so
    // there this can only happen to the folder the file is in.
    const bool renamed =
        top.rename(QStringLiteral("outer"), QStringLiteral("elsewhere"));
#ifndef Q_OS_WIN
    QVERIFY(renamed);
#endif
    if(renamed) {
      QTRY_COMPARE_WITH_TIMEOUT(doc->fileState(), FileState::Deleted, 3000);
      QVERIFY(tabColor(g, 0).red() > tabColor(g, 0).green());
      QVERIFY(top.rename(QStringLiteral("elsewhere"), QStringLiteral("outer")));
      QTRY_COMPARE_WITH_TIMEOUT(doc->fileState(), FileState::Normal, 3000);
    }

    // The folder the file is in, this time, and the way back is made a step
    // at a time, the file last.
    QDir outer(top.filePath(QStringLiteral("outer")));
    QVERIFY(outer.rename(QStringLiteral("inner"), QStringLiteral("other")));
    QTRY_COMPARE_WITH_TIMEOUT(doc->fileState(), FileState::Deleted, 3000);
    QVERIFY(tabColor(g, 0).red() > tabColor(g, 0).green());
    QVERIFY(outer.mkdir(QStringLiteral("inner")));
    QTest::qWait(300);
    QCOMPARE(doc->fileState(), FileState::Deleted);
    write(a, "# a again\n");
    QTRY_COMPARE_WITH_TIMEOUT(doc->fileState(), FileState::Normal, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(doc)->toPlainText().contains(QLatin1String("a again")), 3000);

    // ...and a save is still picked up after all that.
    QTest::qWait(150);
    write(a, "# a once more\n");
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(doc)->toPlainText().contains(QLatin1String("once more")),
        3000);
  }

  // A folder above the file is swapped for another of the same name, in one
  // go: the path never stops leading to a file, but it is a different file.
  void aSwappedFolderAboveShowsTheFileNowThere() {
    QDir top(m_dir);
    QVERIFY(top.mkpath(QStringLiteral("swap/inner")));
    QDir swap(top.filePath(QStringLiteral("swap")));
    const QString a = writeFile(swap.filePath(QStringLiteral("inner")),
                                QStringLiteral("a.md"), "# first\n");
    DocumentView *doc = area()->openFile(a);
    QTest::qWait(300);

    // The folder the file is in.
    writeFile(swap.filePath(QStringLiteral("next")), QStringLiteral("a.md"),
              "# second, and longer\n");
    QVERIFY(swap.rename(QStringLiteral("inner"), QStringLiteral("old")));
    QVERIFY(swap.rename(QStringLiteral("next"), QStringLiteral("inner")));
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(doc)->toPlainText().contains(QLatin1String("second")), 3000);
    // It is this file that is watched from here on.
    QTest::qWait(150);
    write(a, "# second, saved again\n");
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(doc)->toPlainText().contains(QLatin1String("saved again")),
        3000);

    // The one above that, which Windows doesn't let go of (see above).
    writeFile(top.filePath(QStringLiteral("swap2/inner")),
              QStringLiteral("a.md"), "# third, and longer still\n");
    if(!top.rename(QStringLiteral("swap"), QStringLiteral("swap-old"))) {
#ifdef Q_OS_WIN
      return;
#else
      QFAIL("the folder could not be renamed");
#endif
    }
    QVERIFY(top.rename(QStringLiteral("swap2"), QStringLiteral("swap")));
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(doc)->toPlainText().contains(QLatin1String("third")), 3000);
    QTest::qWait(150);
    write(a, "# third, saved again\n");
    QTRY_VERIFY_WITH_TIMEOUT(
        browserOf(doc)->toPlainText().contains(QLatin1String("saved again")),
        3000);
    QCOMPARE(doc->fileState(), FileState::Normal);
  }

  // Editors that save by deleting the file and writing a new one must not
  // make the tab flash red either, though the folder says at once that the
  // file is gone.
  void aDeletedAndRewrittenFileIsNeverShownAsDeleted() {
    const QString a = file(QStringLiteral("a.md"));
    DocumentView *doc = area()->openFile(a);
    bool deleted = false;
    // Ends the connection with this test, as the variable it writes to ends.
    const QObject scope;
    connect(doc, &DocumentView::fileStateChanged, &scope, [&] {
      deleted |= doc->fileState() == FileState::Deleted;
    });
    QTest::qWait(300);
    for(int i = 0; i < 3; ++i) {
      QVERIFY(QFile::remove(a));
      QTest::qWait(40);  // the deletion is noticed, its reload not yet run
      write(a, "# Save " + QByteArray::number(i) + "\n");
      QTRY_VERIFY_WITH_TIMEOUT(browserOf(doc)->toPlainText().contains(
                                   QStringLiteral("Save %1").arg(i)),
                               3000);
      QTest::qWait(150);
    }
    QVERIFY(!deleted);
  }

  // What else goes on in the folders above the file is none of its business.
  void otherFilesInTheFoldersAboveDoNotReloadTheDocument() {
    QDir top(m_dir);
    QVERIFY(top.mkpath(QStringLiteral("quiet/inner")));
    const QString inner = top.filePath(QStringLiteral("quiet/inner"));
    DocumentView *doc =
        area()->openFile(writeFile(inner, QStringLiteral("a.md"), "# a\n"));
    QTest::qWait(300);
    QSignalSpy reloaded(doc, &DocumentView::headingsChanged);
    writeFile(inner, QStringLiteral("sibling.md"), "# sibling\n");
    writeFile(top.filePath(QStringLiteral("quiet")), QStringLiteral("up.md"),
              "# up\n");
    QVERIFY(top.mkdir(QStringLiteral("quiet/another")));
    QTest::qWait(600);
    QCOMPARE(reloaded.count(), 0);
    QCOMPARE(doc->fileState(), FileState::Normal);
  }

  // Editors that save by renaming a new file over the old one must not make
  // the tab flash red.
  void aReplacedFileIsNeverShownAsDeleted() {
    const QString a = file(QStringLiteral("a.md"));
    DocumentView *doc = area()->openFile(a);
    bool deleted = false;
    // Ends the connection with this test, as the variable it writes to ends.
    const QObject scope;
    connect(doc, &DocumentView::fileStateChanged, &scope, [&] {
      deleted |= doc->fileState() == FileState::Deleted;
    });
    QTest::qWait(50);
    for(int i = 0; i < 3; ++i) {
      QSaveFile f(a);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("# Save " + QByteArray::number(i) + "\n");
      QVERIFY(f.commit());
      QTRY_VERIFY_WITH_TIMEOUT(browserOf(doc)->toPlainText().contains(
                                   QStringLiteral("Save %1").arg(i)),
                               3000);
    }
    QVERIFY(!deleted);
  }

  // The colours are about watching: without it, nothing is said.
  void unwatchedTabsAreNotColoured() {
    const QString a = file(QStringLiteral("a.md"));
    DocumentView *doc = area()->openFile(a);
    area()->openFile(file(QStringLiteral("b.md")));
    QTest::qWait(50);
    QVERIFY(QFile::remove(a));
    QTRY_COMPARE_WITH_TIMEOUT(doc->fileState(), FileState::Deleted, 3000);
    doc->setWatching(false);
    QCOMPARE(doc->fileState(), FileState::Normal);
    QVERIFY(!tabColor(area()->activeGroup(), 0).isValid());
    doc->setWatching(true);
    QCOMPARE(doc->fileState(), FileState::Deleted);
  }

  // With the preference off the names stay plain; the tooltip still says it.
  void theColoursCanBeSwitchedOff() {
    const QString a = file(QStringLiteral("a.md"));
    DocumentView *doc = area()->openFile(a);
    EditorGroup *g = area()->activeGroup();
    QTest::qWait(50);
    QVERIFY(QFile::remove(a));
    QTRY_COMPARE_WITH_TIMEOUT(doc->fileState(), FileState::Deleted, 3000);
    QVERIFY(tabColor(g, 0).isValid());
    QSettings().setValue(QStringLiteral("view/tabStatusColors"), false);
    g->refreshFileStates();
    QVERIFY(!tabColor(g, 0).isValid());
    QVERIFY(g->tabToolTip(0).contains(QLatin1String("Deleted")));
    QSettings().setValue(QStringLiteral("view/tabStatusColors"), true);
    g->refreshFileStates();
    QVERIFY(tabColor(g, 0).isValid());
  }

  // The colour goes along to another group, and fits light and dark tabs.
  void theColourFollowsTheTabAndThePalette() {
    const QString a = file(QStringLiteral("a.md"));
    DocumentView *doc = area()->openFile(a);
    area()->openFile(file(QStringLiteral("b.md")));
    EditorGroup *first = area()->activeGroup();
    QTest::qWait(50);
    QVERIFY(QFile::remove(a));
    QTRY_COMPARE_WITH_TIMEOUT(doc->fileState(), FileState::Deleted, 3000);

    QPalette dark;
    dark.setColor(QPalette::Window, QColor(30, 30, 30));
    QPalette light;
    light.setColor(QPalette::Window, QColor(240, 240, 240));
    first->setPalette(dark);
    const QColor onDark = tabColor(first, 0);
    first->setPalette(light);
    QVERIFY(onDark.lightness() > tabColor(first, 0).lightness());

    QCOMPARE(first->takeDocument(0), doc);
    EditorGroup other;
    other.addDocument(doc);
    QVERIFY(tabColor(&other, 0).red() > tabColor(&other, 0).green());
  }
};

MDV_TEST_MAIN(TestEditor)
#include "tst_editor.moc"
