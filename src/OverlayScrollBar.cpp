#include "OverlayScrollBar.h"

#include <QAbstractScrollArea>
#include <QEvent>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QTimer>

#include "JumpScrollBar.h"

namespace {

// How long it stays after the page stops moving.
constexpr int kLingerMs = 1000;

}  // namespace

OverlayScrollBar::OverlayScrollBar(Qt::Orientation orientation,
                                   QAbstractScrollArea *page)
    : QScrollBar(orientation, page), m_page(page),
      m_real(orientation == Qt::Vertical ? page->verticalScrollBar()
                                         : page->horizontalScrollBar()),
      m_hide(new QTimer(this)) {
  hide();
  setCursor(Qt::ArrowCursor);
  m_hide->setSingleShot(true);
  m_hide->setInterval(kLingerMs);
  connect(m_hide, &QTimer::timeout, this, [this] {
    // Not from under the pointer.
    if(isSliderDown() || underMouse()) m_hide->start();
    else hide();
  });
  connect(m_real, &QAbstractSlider::valueChanged, this,
          &OverlayScrollBar::reveal);
  connect(m_real, &QAbstractSlider::rangeChanged, this,
          &OverlayScrollBar::follow);
  connect(this, &QAbstractSlider::valueChanged, this, [this](int value) {
    if(!m_pressing) m_real->setValue(value);
  });
  // A page at a time while the track is held down: the page's scrollbar knows
  // how to get there, gliding or not.
  connect(this, &QAbstractSlider::actionTriggered, this, [this](int action) {
    if(action != SliderPageStepAdd && action != SliderPageStepSub) return;
    setSliderPosition(value());
    m_real->triggerAction(SliderAction(action));
  });
  page->installEventFilter(this);
}

void OverlayScrollBar::mousePressEvent(QMouseEvent *e) {
  // Let Qt work out where the press leads, without the page following yet. A
  // page at a time is the exception: that has already been passed on.
  {
    const QScopedValueRollback pressing(m_pressing, true);
    QScrollBar::mousePressEvent(e);
  }
  // The handle is held now, whether it was pressed or came to the pointer. Go
  // there the way the page's own scrollbar would; if the page is already there,
  // this stops it from gliding on.
  auto *jumps = qobject_cast<JumpScrollBar *>(m_real);
  if(isSliderDown() && jumps) jumps->jumpTo(value());
  else m_real->setValue(value());
}

void OverlayScrollBar::setActive(bool on) {
  m_active = on;
  if(!on) {
    m_hide->stop();
    hide();
  }
}

void OverlayScrollBar::follow() {
  const QSignalBlocker quiet(this);  // the page is already there
  setPageStep(m_real->pageStep());
  setSingleStep(m_real->singleStep());
  setRange(m_real->minimum(), m_real->maximum());
  setValue(m_real->value());
  if(maximum() <= minimum()) hide();
}

void OverlayScrollBar::reveal() {
  if(!m_active) return;
  follow();
  if(maximum() <= minimum()) return;
  place();
  show();
  raise();
  m_hide->start();
}

void OverlayScrollBar::place() {
  const QRect page = m_page->rect();
  const QSize size = sizeHint();
  if(orientation() == Qt::Vertical)
    setGeometry(page.right() + 1 - size.width(), 0, size.width(),
                page.height());
  else
    setGeometry(0, page.bottom() + 1 - size.height(), page.width(),
                size.height());
}

bool OverlayScrollBar::eventFilter(QObject *watched, QEvent *event) {
  if(watched == m_page && event->type() == QEvent::Resize && isVisible())
    place();
  return QScrollBar::eventFilter(watched, event);
}
