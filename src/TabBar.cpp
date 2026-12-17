#include "TabBar.h"

#include <QApplication>
#include <QDataStream>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QStyleOptionTab>
#include <QStylePainter>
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
  ds << processToken() << reinterpret_cast<quintptr>(this)
     << static_cast<qint32>(index);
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
  // Compared as an address only, until it is known to be one of ours. It
  // came through a drag as a number.
  // NOLINTNEXTLINE(performance-no-int-to-ptr)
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
  // Not a tab of this mdv, or a pinned one over another group's bar, which
  // it can't move to: forbidden cursor.
  EditorGroup *source = draggedGroup(e->mimeData());
  const bool pinned = draggedTabIsPinned(e->mimeData());
  if(!source || (pinned && source != parentWidget())) {
    setDropIndex(-1);
    e->ignore();
    return;
  }
  setDropIndex(insertionIndexAt(e->position().toPoint(), pinned));
  e->acceptProposedAction();
}

void TabBar::dragLeaveEvent(QDragLeaveEvent *e) {
  setDropIndex(-1);
  QTabBar::dragLeaveEvent(e);
}

void TabBar::dropEvent(QDropEvent *e) {
  setDropIndex(-1);

  int idx = -1;
  EditorGroup *source = draggedGroup(e->mimeData(), &idx);
  auto *target = qobject_cast<EditorGroup *>(parentWidget());
  if(!source || !target) return;

  const bool pinned = draggedTabIsPinned(e->mimeData());
  const int at = insertionIndexAt(e->position().toPoint(), pinned);

  // Back on its own bar: the tab moves along it. Taking it out first shifts
  // every later tab down one.
  if(source == target) {
    const int to = at > idx ? at - 1 : at;
    if(to != idx) moveTab(idx, to);
    e->acceptProposedAction();
    return;
  }

  if(pinned) return;  // pinned: locked to its group

  DocumentView *doc = source->takeDocument(idx);
  if(!doc) return;

  target->addDocument(doc, at);
  e->acceptProposedAction();
}

int TabBar::insertionIndexAt(const QPoint &pos, bool pinned) const {
  const bool rtl = layoutDirection() == Qt::RightToLeft;
  int at = count();
  for(int i = 0; i < count(); ++i) {
    const int middle = tabRect(i).center().x();
    if(rtl ? pos.x() > middle : pos.x() < middle) {
      at = i;
      break;
    }
  }

  // Pinned tabs keep to the start of the bar, so a pinned tab lands among
  // them and any other after them.
  int pinnedCount = 0;
  if(auto *group = qobject_cast<EditorGroup *>(parentWidget())) {
    for(int i = 0; i < group->count(); ++i) {
      auto *doc = group->documentAt(i);
      if(doc && doc->isPinned()) ++pinnedCount;
    }
  }
  return pinned ? qMin(at, pinnedCount) : qMax(at, pinnedCount);
}

QPixmap TabBar::tabPixmap(int index) {
  QStyleOptionTab opt;
  initStyleOption(&opt, index);
  opt.rect = QRect(QPoint(0, 0), tabRect(index).size());

  const qreal dpr = devicePixelRatioF();
  QPixmap pix(opt.rect.size() * dpr);
  pix.setDevicePixelRatio(dpr);
  pix.fill(palette().color(QPalette::Window));

  QStylePainter p(&pix, this);
  p.drawControl(QStyle::CE_TabBarTab, opt);

  // The close or pin button is a widget of its own, placed by the style.
  const auto drawButton = [&](ButtonPosition side, QStyle::SubElement where) {
    QWidget *button = tabButton(index, side);
    if(!button) return;
    QRect slot = style()->subElementRect(where, &opt, this);
    slot = QStyle::alignedRect(layoutDirection(), Qt::AlignCenter,
                               button->size(), slot);
    button->render(&p, slot.topLeft(), QRegion(), QWidget::DrawChildren);
  };
  drawButton(LeftSide, QStyle::SE_TabBarTabLeftButton);
  drawButton(RightSide, QStyle::SE_TabBarTabRightButton);
  return pix;
}

void TabBar::setDropIndex(int index) {
  if(index == m_dropIndex) return;
  m_dropIndex = index;
  update();
}

void TabBar::paintEvent(QPaintEvent *e) {
  QTabBar::paintEvent(e);
  if(m_dropIndex < 0) return;

  // A line where the dragged tab would land: at the leading edge of the tab
  // it goes before, or past the last tab.
  constexpr int thickness = 2;
  const bool rtl = layoutDirection() == Qt::RightToLeft;
  int x = rtl ? width() : 0;
  if(count() > 0) {
    const bool end = m_dropIndex >= count();
    const QRect r = tabRect(end ? count() - 1 : m_dropIndex);
    x = (end != rtl) ? r.right() + 1 : r.left();
  }
  x = qBound(0, x - thickness / 2, width() - thickness);

  // The same colour as the overlay that previews a drop on the page.
  QColor accent = palette().color(QPalette::Accent);
  if(!accent.isValid()) accent = palette().color(QPalette::Highlight);
  QPainter p(this);
  p.fillRect(x, 0, thickness, height(), accent);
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
  // visually meaningful to carry. It rides half a bar's height above the
  // cursor, on a clear strip of that height, so that with the cursor on the
  // middle of a tab bar it covers neither the tabs nor the line that shows
  // where it would land.
  const QRect r = tabRect(tabIndex);
  if(r.isValid()) {
    const QPixmap tab = tabPixmap(tabIndex);
    const qreal dpr = tab.devicePixelRatio();
    const int gap = height() / 2;
    QPixmap pix(tab.width(), tab.height() + qRound(gap * dpr));
    pix.setDevicePixelRatio(dpr);
    pix.fill(Qt::transparent);
    QPainter(&pix).drawPixmap(0, 0, tab);
    drag->setPixmap(pix);
    drag->setHotSpot(QPoint(r.width() / 2, r.height() + gap));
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
