#include "TabBar.h"

#include <QApplication>
#include <QDataStream>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QUuid>

#include "DocumentView.h"
#include "EditorGroup.h"

namespace {

// Every tab bar alive in this process. A drag payload's bar is looked up here
// before anything is done with it.
QSet<const TabBar *> &liveBars() {
  static QSet<const TabBar *> bars;
  return bars;
}

// Made afresh by each mdv that runs, and sent with every tab drag, so a drag
// that began in another mdv is told apart even if its bar's address happens
// to match one of ours.
const QUuid &processToken() {
  static const QUuid token = QUuid::createUuid();
  return token;
}

}  // namespace

TabBar::TabBar(QWidget *parent) : QTabBar(parent) {
  setAcceptDrops(true);
  liveBars().insert(this);
}

TabBar::~TabBar() { liveBars().remove(this); }

const char *TabBar::mimeType() { return "application/x-mdv-tab"; }

QByteArray TabBar::dragPayload(int index) const {
  QByteArray payload;
  QDataStream ds(&payload, QIODevice::WriteOnly);
  ds << processToken() << quintptr(this) << qint32(index);
  return payload;
}

EditorGroup *TabBar::draggedGroup(const QMimeData *mime, int *index) {
  if(!mime || !mime->hasFormat(mimeType())) return nullptr;
  const QByteArray payload = mime->data(mimeType());
  QDataStream ds(payload);
  QUuid token;
  quintptr ptr = 0;
  qint32 idx = -1;
  ds >> token >> ptr >> idx;
  if(ds.status() != QDataStream::Ok || !ds.atEnd()) return nullptr;
  if(token != processToken()) return nullptr;
  // Compared as an address only, until it is known to be one of ours.
  const auto *bar = reinterpret_cast<const TabBar *>(ptr);
  if(!liveBars().contains(bar)) return nullptr;
  auto *group = qobject_cast<EditorGroup *>(bar->parentWidget());
  if(!group || idx < 0 || idx >= group->count()) return nullptr;
  if(index) *index = idx;
  return group;
}

bool TabBar::draggedTabIsPinned(const QMimeData *mime) {
  int idx = -1;
  EditorGroup *group = draggedGroup(mime, &idx);
  if(!group) return false;
  auto *doc = group->documentAt(idx);
  return doc && doc->isPinned();
}

void TabBar::mousePressEvent(QMouseEvent *e) {
  if(e->button() == Qt::LeftButton) {
    m_pressIndex = tabAt(e->pos());
    m_pressPos = e->pos();
    // Capture the pressed tab's page widget (identity) — within-bar reordering
    // can shift its index before a cross-group drag begins, so we recompute the
    // live index from this rather than trusting the press-time index.
    auto *group = qobject_cast<EditorGroup *>(parentWidget());
    m_pressTab = group ? group->widget(m_pressIndex) : nullptr;
  }
  QTabBar::mousePressEvent(e);
}

void TabBar::mouseMoveEvent(QMouseEvent *e) {
  if(m_dragInFlight) return;

  // Defer to built-in handling unless we're tracking a left-button drag
  // that started on a real tab.
  if(!(e->buttons() & Qt::LeftButton) || m_pressIndex < 0) {
    QTabBar::mouseMoveEvent(e);
    return;
  }

  // Inside the bar — let QTabBar handle move-within-bar reordering.
  if(rect().contains(e->pos())) {
    QTabBar::mouseMoveEvent(e);
    return;
  }

  // Outside, but only past the start-drag threshold.
  if((e->pos() - m_pressPos).manhattanLength() <
     QApplication::startDragDistance()) {
    return;
  }

  // Recompute the live index from the captured tab — QTabBar may have reordered
  // it within the bar since the press, leaving m_pressIndex stale.
  auto *group = qobject_cast<EditorGroup *>(parentWidget());
  const int idx = group ? group->indexOf(m_pressTab) : -1;
  if(idx < 0) return;

  // QTabBar has been sliding the tab along the bar, and waits for the button
  // to come up to put it back. The drag takes that release, so give the bar
  // one now; otherwise the tab stays drawn where it had slid to.
  QMouseEvent release(QEvent::MouseButtonRelease, e->position(),
                      e->globalPosition(), Qt::LeftButton, Qt::NoButton,
                      e->modifiers());
  QTabBar::mouseReleaseEvent(&release);

  startCrossGroupDrag(idx);
}

void TabBar::mouseReleaseEvent(QMouseEvent *e) {
  m_pressIndex = -1;
  m_pressTab = nullptr;
  QTabBar::mouseReleaseEvent(e);
}

void TabBar::dragEnterEvent(QDragEnterEvent *e) {
  if(draggedGroup(e->mimeData())) e->acceptProposedAction();
}

void TabBar::dragMoveEvent(QDragMoveEvent *e) {
  if(!e->mimeData()->hasFormat(mimeType())) return;
  // Not a tab of this mdv, or a pinned one, which can't change groups:
  // forbidden cursor.
  if(!draggedGroup(e->mimeData()) || draggedTabIsPinned(e->mimeData())) {
    e->ignore();
    return;
  }
  e->acceptProposedAction();
}

void TabBar::dropEvent(QDropEvent *e) {
  if(draggedTabIsPinned(e->mimeData())) return;  // pinned: locked to its group

  int idx = -1;
  EditorGroup *source = draggedGroup(e->mimeData(), &idx);
  auto *target = qobject_cast<EditorGroup *>(parentWidget());
  if(!source || !target) return;
  if(source == target) return;  // same-group tab-bar drop is a no-op

  DocumentView *doc = source->takeDocument(idx);
  if(!doc) return;

  target->addDocument(doc);
  e->acceptProposedAction();
}

void TabBar::startCrossGroupDrag(int tabIndex) {
  auto *group = qobject_cast<EditorGroup *>(parentWidget());
  if(!group) return;

  auto *mime = new QMimeData;
  mime->setData(mimeType(), dragPayload(tabIndex));

  // The window, not this bar, owns the drag: dropping a group's last tab
  // elsewhere removes the group, and this bar with it, while the drag may
  // still be running.
  auto *drag = new QDrag(window());
  drag->setMimeData(mime);

  // A small pixmap of the tab being dragged — gives the cursor something
  // visually meaningful to carry.
  const QRect r = tabRect(tabIndex);
  if(r.isValid()) {
    QPixmap pix = grab(r);
    drag->setPixmap(pix);
    drag->setHotSpot(QPoint(pix.width() / 2, pix.height() / 2));
  }

  m_dragInFlight = true;
  const QPointer<TabBar> self(this);
  drag->exec(Qt::MoveAction);
  // Where the drag keeps running after the drop is delivered (Wayland, macOS),
  // this bar can be gone by the time exec() returns.
  if(!self) return;
  m_dragInFlight = false;
  m_pressIndex = -1;
  m_pressTab = nullptr;
}
