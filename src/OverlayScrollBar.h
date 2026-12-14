#pragma once

#include <QPointF>
#include <QScrollBar>

class QAbstractScrollArea;
class QGraphicsOpacityEffect;
class QTimer;
class QVariantAnimation;

// Stands in for one of a page's scrollbars in full screen. It floats over the
// page while the page is scrolling or the mouse moves, then fades away again.
// The page keeps its own scrollbar, hidden, and this one follows it and moves
// it. Taking no room, it can come and go without the text being wrapped again.
class OverlayScrollBar : public QScrollBar {
  Q_OBJECT

public:
  OverlayScrollBar(Qt::Orientation orientation, QAbstractScrollArea *page);

  // Off, it never shows.
  void setActive(bool on);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void enterEvent(QEnterEvent *e) override;
  void mousePressEvent(QMouseEvent *e) override;

private:
  void follow();
  void reveal();
  void place();
  // Fade to fully there, or to gone; at once with animations turned off.
  void fadeTo(qreal opacity);
  void vanish();

  QAbstractScrollArea *m_page;
  QScrollBar *m_real;
  QTimer *m_hide;
  QGraphicsOpacityEffect *m_opacity;
  QVariantAnimation *m_fade;
  QPointF m_mouse;  // where the mouse last was, on the screen
  bool m_active = false;
  bool m_pressing = false;  // working out where a press leads
};
