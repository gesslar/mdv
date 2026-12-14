#include "OverlayScrollBar.h"

#include <QAbstractScrollArea>
#include <QCursor>
#include <QEnterEvent>
#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QStyle>
#include <QTimer>
#include <QVariantAnimation>

#include "JumpScrollBar.h"

namespace {

// How long it stays after the page stops moving.
constexpr int kLingerMs = 2000;
// Quick to come when wanted, slower to go.
constexpr int kFadeInMs = 300;
constexpr int kFadeOutMs = 500;

}  // namespace

OverlayScrollBar::OverlayScrollBar(Qt::Orientation orientation,
                                   QAbstractScrollArea *page)
    : QScrollBar(orientation, page), m_page(page),
      m_real(orientation == Qt::Vertical ? page->verticalScrollBar()
                                         : page->horizontalScrollBar()),
      m_hide(new QTimer(this)), m_opacity(new QGraphicsOpacityEffect(this)),
      m_fade(new QVariantAnimation(this)) {
  hide();
  setCursor(Qt::ArrowCursor);
  m_hide->setSingleShot(true);
  m_hide->setInterval(kLingerMs);
  connect(m_hide, &QTimer::timeout, this, [this] {
    // Not from under the pointer.
    if(isSliderDown() || underMouse()) m_hide->start();
    else fadeTo(0);
  });
  setGraphicsEffect(m_opacity);
  m_opacity->setOpacity(0);
  connect(m_fade, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &v) {
            m_opacity->setOpacity(v.toReal());
          });
  connect(m_fade, &QVariantAnimation::finished, this, [this] {
    if(m_opacity->opacity() <= 0) hide();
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
  page->viewport()->installEventFilter(this);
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
  m_mouse = QCursor::pos();
  if(!on) vanish();
}

void OverlayScrollBar::follow() {
  const QSignalBlocker quiet(this);  // the page is already there
  setPageStep(m_real->pageStep());
  setSingleStep(m_real->singleStep());
  setRange(m_real->minimum(), m_real->maximum());
  setValue(m_real->value());
  if(maximum() <= minimum()) vanish();
}

void OverlayScrollBar::reveal() {
  if(!m_active) return;
  follow();
  if(maximum() <= minimum()) return;
  place();
  show();
  raise();
  fadeTo(1);
  m_hide->start();
}

void OverlayScrollBar::fadeTo(qreal opacity) {
  const bool fading = m_fade->state() == QAbstractAnimation::Running;
  if(fading && m_fade->endValue().toReal() == opacity) return;
  m_fade->stop();
  if(style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr, this) <=
     0) {
    m_opacity->setOpacity(opacity);
    if(opacity <= 0) hide();
    return;
  }
  // From wherever it is, so turning back halfway doesn't jump.
  if(m_opacity->opacity() == opacity) return;
  m_fade->setDuration(opacity > 0 ? kFadeInMs : kFadeOutMs);
  m_fade->setStartValue(m_opacity->opacity());
  m_fade->setEndValue(opacity);
  m_fade->start();
}

void OverlayScrollBar::vanish() {
  m_hide->stop();
  m_fade->stop();
  m_opacity->setOpacity(0);
  hide();
}

void OverlayScrollBar::enterEvent(QEnterEvent *e) {
  QScrollBar::enterEvent(e);
  reveal();  // it may have been on its way out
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
  if(m_active && watched == m_page->viewport() &&
     event->type() == QEvent::MouseMove) {
    // Qt also reports a move when the page moves under a mouse at rest.
    const QPointF at = static_cast<QMouseEvent *>(event)->globalPosition();
    if(at != m_mouse) reveal();
    m_mouse = at;
  }
  return QScrollBar::eventFilter(watched, event);
}
