#include "JumpScrollBar.h"

#include <algorithm>

#include <QEasingCurve>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QVariantAnimation>

namespace {

// Long enough to see which way the page went, short enough not to wait for.
constexpr int kGlideMs = 200;

}  // namespace

JumpScrollBar::JumpScrollBar(Qt::Orientation orientation, QWidget *parent)
    : QScrollBar(orientation, parent), m_page(parent),
      m_glide(new QVariantAnimation(this)) {
  m_glide->setDuration(kGlideMs);
  m_glide->setEasingCurve(QEasingCurve::OutCubic);
  connect(m_glide, &QVariantAnimation::valueChanged, this,
          [this](const QVariant &v) {
            // Setting up a glide reports its start value too; only a running
            // one may move the bar.
            if(!isJumping()) return;
            const QScopedValueRollback own(m_ownMove, true);
            setValue(v.toInt());
          });
  connect(this, &QAbstractSlider::actionTriggered, this,
          &JumpScrollBar::onAction);
}

bool JumpScrollBar::isJumping() const {
  return m_glide->state() == QAbstractAnimation::Running;
}

int JumpScrollBar::destination() const {
  return isJumping() ? std::clamp(m_target, minimum(), maximum()) : value();
}

bool JumpScrollBar::canGlide() const {
  // The page, not the bar, which full screen keeps hidden.
  const QWidget *page = m_page ? m_page : this;
  return m_smooth && page->isVisible() &&
         style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr,
                            this) > 0;
}

void JumpScrollBar::jumpTo(int target) {
  target = std::clamp(target, minimum(), maximum());
  if(!canGlide() || target == value()) {
    const bool interrupted = isJumping();
    m_glide->stop();
    setValue(target);
    if(interrupted) emit jumpInterrupted();
    return;
  }
  // Redirecting a glide that is under way starts the new one from here, so
  // repeated jumps (a held key) run together into one movement.
  m_glide->stop();
  m_target = target;
  m_glide->setStartValue(value());
  m_glide->setEndValue(target);
  m_glide->start();
  emit jumpStarted();
}

void JumpScrollBar::jumpBy(const std::function<void()> &move) {
  if(!canGlide()) {
    move();
    return;
  }
  const int from = value();
  int target;
  {
    // Let it happen unseen, note where it went, and put the bar back.
    const QSignalBlocker quiet(this);
    const QScopedValueRollback own(m_ownMove, true);
    move();
    target = value();
    setValue(from);
  }
  jumpTo(target);
}

void JumpScrollBar::onAction(int action) {
  if(!canGlide()) return;
  int target = 0;
  switch(action) {
  // Pages count from where the bar is heading, so quick presses add up.
  case SliderPageStepAdd:
    target = destination() + pageStep();
    break;
  case SliderPageStepSub:
    target = destination() - pageStep();
    break;
  case SliderToMinimum:
    target = minimum();
    break;
  case SliderToMaximum:
    target = maximum();
    break;
  default:
    return;
  }
  // Qt has worked out the new position but not applied it yet, and it asks us
  // here for any change: stay put, and glide there instead.
  setSliderPosition(value());
  jumpTo(target);
}

void JumpScrollBar::sliderChange(SliderChange change) {
  QScrollBar::sliderChange(change);
  if(change == SliderValueChange && !m_ownMove && isJumping()) {
    m_glide->stop();
    emit jumpInterrupted();
  }
}

void JumpScrollBar::mousePressEvent(QMouseEvent *e) {
  QStyleOptionSlider option;
  initStyleOption(&option);
  const QStyle::SubControl part = style()->hitTestComplexControl(
      QStyle::CC_ScrollBar, &option, e->position().toPoint(), this);

  // Taking hold of the handle stops it under the pointer.
  if(part == QStyle::SC_ScrollBarSlider && isJumping()) {
    m_glide->stop();
    emit jumpInterrupted();
  }

  // Where the platform has a track click go to the clicked place (KDE's
  // default, macOS's option, the middle button on Linux), Qt moves the handle
  // there at once and starts dragging it. Glide there; the drag still works,
  // and takes over as soon as the pointer moves. Page-wise track clicks arrive
  // in onAction() instead.
  const auto hint = [this](QStyle::StyleHint h) {
    return style()->styleHint(h, nullptr, this) != 0;
  };
  const bool absolute =
      (e->button() == Qt::LeftButton &&
       hint(QStyle::SH_ScrollBar_LeftClickAbsolutePosition)) ||
      (e->button() == Qt::MiddleButton &&
       hint(QStyle::SH_ScrollBar_MiddleClickAbsolutePosition));
  if(absolute && (part == QStyle::SC_ScrollBarAddPage ||
                  part == QStyle::SC_ScrollBarSubPage)) {
    jumpBy([this, e] {
      QScrollBar::mousePressEvent(e);
    });
    return;
  }
  QScrollBar::mousePressEvent(e);
}
