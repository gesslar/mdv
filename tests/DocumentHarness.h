#pragma once

// Helpers for driving a DocumentView the way a user would: through its
// widgets and the mouse/keyboard, not through private members.

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QByteArray>
#include <QClipboard>
#include <QEvent>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMouseEvent>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QScrollBar>
#include <QString>
#include <QTabWidget>
#include <QTest>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>
#include <QToolButton>
#include <QTreeWidget>
#include <QWheelEvent>
#include <QWidget>

#include "DocumentView.h"
#include "FindBar.h"
#include "OutlinePanel.h"

namespace mdvtest {

inline QTextBrowser *browserOf(DocumentView *view) {
  return view->findChild<QTextBrowser *>();
}

inline QScrollBar *vbarOf(DocumentView *view) {
  return browserOf(view)->verticalScrollBar();
}

// The floating copy button lives directly on the browser's viewport.
inline QToolButton *copyButtonOf(DocumentView *view) {
  return browserOf(view)->viewport()->findChild<QToolButton *>(
      QString(), Qt::FindDirectChildrenOnly);
}

inline FindBar *findBarOf(DocumentView *view) {
  return view->findChild<FindBar *>();
}

inline QLineEdit *findInputOf(DocumentView *view) {
  return findBarOf(view)->findChild<QLineEdit *>(QStringLiteral("findInput"));
}

inline QString findReadoutOf(DocumentView *view) {
  return findBarOf(view)
      ->findChild<QLabel *>(QStringLiteral("findCount"))
      ->text();
}

// One of the find bar's buttons, identified by the start of its tooltip
// ("Match Case", "Match Whole Word", "Use Regular Expression", "Close", ...).
inline QToolButton *findButtonOf(DocumentView *view, const QString &tipPrefix) {
  for(QToolButton *b : findBarOf(view)->findChildren<QToolButton *>())
    if(b->toolTip().startsWith(tipPrefix)) return b;
  return nullptr;
}

inline OutlinePanel *outlineOf(DocumentView *view) {
  return view->findChild<OutlinePanel *>();
}

inline QTreeWidget *outlineTreeOf(DocumentView *view) {
  return outlineOf(view)->findChild<QTreeWidget *>();
}

// Move the pointer over the document, in viewport coordinates.
inline void hover(DocumentView *view, const QPoint &viewportPos) {
  QWidget *vp = browserOf(view)->viewport();
  QMouseEvent e(QEvent::MouseMove, QPointF(viewportPos),
                QPointF(vp->mapToGlobal(viewportPos)), Qt::NoButton,
                Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(vp, &e);
}

// Sweep the pointer down the middle of the viewport and return one hover
// point per code block found — i.e. per run of rows where the copy button
// shows. This is how a test locates code blocks without knowing anything
// about how the view lays them out.
inline QList<QPoint> codeBlockHoverPoints(DocumentView *view) {
  QWidget *vp = browserOf(view)->viewport();
  QToolButton *btn = copyButtonOf(view);
  QList<QPoint> points;
  const int x = vp->width() / 2;
  int runStart = -1;
  int runButtonY = 0;
  auto closeRun = [&](int endY) {
    if(runStart >= 0) points.append(QPoint(x, (runStart + endY) / 2));
    runStart = -1;
  };
  for(int y = 0; y < vp->height(); y += 2) {
    hover(view, QPoint(x, y));
    if(!btn->isVisible()) {
      closeRun(y);
      continue;
    }
    // Two blocks can touch with no gap; the button jumping marks the seam.
    if(runStart >= 0 && btn->y() != runButtonY) closeRun(y);
    if(runStart < 0) {
      runStart = y;
      runButtonY = btn->y();
    }
  }
  closeRun(vp->height());
  hover(view, QPoint(-1, -1));  // park the pointer off the document
  return points;
}

// Hover the n-th code block and click its copy button; returns what landed
// on the clipboard (or a marker string if there is no such block).
inline QString copyCodeBlock(DocumentView *view, int n = 0) {
  const QList<QPoint> points = codeBlockHoverPoints(view);
  if(n >= points.size()) return QStringLiteral("<no such code block>");
  QGuiApplication::clipboard()->setText(
      QStringLiteral("<clipboard untouched>"));
  hover(view, points[n]);
  QToolButton *btn = copyButtonOf(view);
  if(!btn->isVisible()) return QStringLiteral("<button not shown>");
  btn->click();
  return QGuiApplication::clipboard()->text();
}

// Text of the block shown at the very top of the viewport.
inline QString topBlockText(DocumentView *view) {
  return browserOf(view)->cursorForPosition(QPoint(2, 2)).block().text();
}

// Document position of the first occurrence of `text`, or -1.
inline int positionOf(DocumentView *view, const QString &text) {
  const QTextCursor c = browserOf(view)->document()->find(text);
  return c.isNull() ? -1 : c.selectionStart();
}

// Click the middle of the first occurrence of `text` with the real mouse
// path (press + release on the viewport), as a reader clicking a link would.
inline bool clickText(DocumentView *view, const QString &text) {
  QTextBrowser *b = browserOf(view);
  const QTextCursor found = b->document()->find(text);
  if(found.isNull()) return false;
  QTextCursor mid(b->document());
  mid.setPosition(found.selectionStart() +
                  qMax(1, static_cast<int>(text.size()) / 2));
  const QRect r = b->cursorRect(mid);
  QTest::mouseClick(b->viewport(), Qt::LeftButton, Qt::NoModifier, r.center());
  return true;
}

inline void wheel(DocumentView *view, int angleDeltaY,
                  Qt::KeyboardModifiers mods) {
  QWidget *vp = browserOf(view)->viewport();
  const QPoint pos = vp->rect().center();
  QWheelEvent e(QPointF(pos), QPointF(vp->mapToGlobal(pos)), QPoint(),
                QPoint(0, angleDeltaY), Qt::NoButton, mods, Qt::NoScrollPhase,
                false);
  QApplication::sendEvent(vp, &e);
}

// === What is still in memory ===
// Checked after every test, in cleanup(). A leak checker looks at the end of
// the run, by when closing the window has freed whatever piled up in it.

inline QList<DocumentView *> liveViews() {
  QList<DocumentView *> views;
  for(QWidget *w : QApplication::allWidgets())
    if(auto *view = qobject_cast<DocumentView *>(w)) views << view;
  return views;
}

// Before anything is deleted: every document has one page, however often it
// was redrawn. Returns what is wrong, or nothing.
inline QString pagesLeftOver() {
  for(DocumentView *view : liveViews()) {
    const auto pages = browserOf(view)->findChildren<QTextDocument *>().size();
    if(pages != 1)
      return QStringLiteral("%1 holds %2 pages")
          .arg(view->displayName())
          .arg(pages);
  }
  return {};
}

// Likewise for a window with tabs: every document is in one. A closed tab
// takes its document with it.
inline QString documentsOutsideTabs() {
  for(DocumentView *view : liveViews()) {
    QWidget *stack = view->parentWidget();
    auto *tabs =
        qobject_cast<QTabWidget *>(stack ? stack->parentWidget() : nullptr);
    if(!tabs || tabs->indexOf(view) < 0)
      return view->displayName() + QStringLiteral(" is open but in no tab");
  }
  return {};
}

// After the window is gone: so are its documents.
inline QString documentsLeftOver() {
  const QList<DocumentView *> views = liveViews();
  return views.isEmpty() ? QString()
                         : views.first()->displayName() +
                               QStringLiteral(" outlived its window");
}

// A document long enough to scroll, with numbered sections.
inline QByteArray longDocument(int sections = 12, int parasPerSection = 6) {
  QByteArray md;
  for(int s = 1; s <= sections; ++s) {
    md += "## Section " + QByteArray::number(s) + "\n\n";
    for(int p = 1; p <= parasPerSection; ++p) {
      md += "Paragraph " + QByteArray::number(s) + "." + QByteArray::number(p) +
            " lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do "
            "eiusmod tempor incididunt ut labore et dolore magna aliqua.\n\n";
    }
  }
  return md;
}

}  // namespace mdvtest
