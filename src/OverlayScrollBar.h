#pragma once

#include <QScrollBar>

class QAbstractScrollArea;
class QTimer;

// Stands in for one of a page's scrollbars in full screen. It floats over the
// page while the page is scrolling, then goes away again. The page keeps its
// own scrollbar, hidden, and this one follows it and moves it. Taking no room,
// it can come and go without the text being wrapped again.
class OverlayScrollBar : public QScrollBar {
  Q_OBJECT

public:
  OverlayScrollBar(Qt::Orientation orientation, QAbstractScrollArea *page);

  // Off, it never shows.
  void setActive(bool on);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void mousePressEvent(QMouseEvent *e) override;

private:
  void follow();
  void reveal();
  void place();

  QAbstractScrollArea *m_page;
  QScrollBar *m_real;
  QTimer *m_hide;
  bool m_active = false;
  bool m_pressing = false;  // working out where a press leads
};
