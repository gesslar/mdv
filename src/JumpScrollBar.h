#pragma once

#include <functional>

#include <QScrollBar>

class QVariantAnimation;

// A scrollbar that glides to a new place instead of cutting to it, when the
// change is a jump: a click in its track, Page Up/Down, Home/End, or a call to
// jumpTo(). Small moves stay direct (wheel, trackpad, arrows, dragging the
// handle), and so does setValue(). Anything that moves the bar during a glide
// takes over from it.
class JumpScrollBar : public QScrollBar {
  Q_OBJECT

public:
  explicit JumpScrollBar(Qt::Orientation orientation,
                         QWidget *parent = nullptr);

  // The "smooth jumping" preference. Off, or with animations turned off in the
  // system's settings, every jump is immediate.
  void setSmooth(bool on) { m_smooth = on; }

  void jumpTo(int target);
  // Jump to wherever `move` puts the bar — for Qt calls that only know how to
  // go to a place, not where it is.
  void jumpBy(const std::function<void()> &move);

  bool isJumping() const;
  // Where the bar is heading: the end of the glide, or where it is.
  int destination() const;

signals:
  // A glide to destination() is starting, or has been redirected there.
  void jumpStarted();
  // Something else moved the bar before it arrived.
  void jumpInterrupted();

protected:
  void sliderChange(SliderChange change) override;
  void mousePressEvent(QMouseEvent *e) override;

private:
  void onAction(int action);
  bool canGlide() const;

  QWidget *m_page = nullptr;  // what it scrolls
  QVariantAnimation *m_glide = nullptr;
  bool m_smooth = true;
  bool m_ownMove = false;  // the change under way is the glide's, or a probe
  int m_target = 0;
};
