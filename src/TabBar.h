#pragma once

#include <QPoint>
#include <QTabBar>

// QTabBar subclass that starts a cross-group QDrag once the cursor leaves
// the bar's geometry. Within the bar, the parent QTabBar's built-in
// move-within-bar gesture continues to work normally.
class TabBar : public QTabBar {
  Q_OBJECT

public:
  explicit TabBar(QWidget *parent = nullptr);
  ~TabBar() override;

  static const char *mimeType();  // "application/x-mdv-tab"

  // What a drag of this bar's tab `index` carries.
  QByteArray dragPayload(int index) const;

  // The group a dragged tab is coming from, and its index there. Null unless
  // the drag was started by a tab bar that is alive in this process: the
  // payload names its bar by address, which means nothing in another mdv, and
  // any program can offer data of this type.
  static class EditorGroup *draggedGroup(const class QMimeData *mime,
                                         int *index = nullptr);

  // True if the tab-drag payload refers to a pinned document. Pinned tabs are
  // locked to their group, so drop targets reject them (forbidden cursor).
  static bool draggedTabIsPinned(const class QMimeData *mime);

  // Where a tab held over this bar would land if dropped now: the index it
  // would be inserted before, count() for the end, or -1 with no drag over
  // the bar. A line is drawn there.
  int dropIndex() const { return m_dropIndex; }

protected:
  void mousePressEvent(QMouseEvent *e) override;
  void mouseMoveEvent(QMouseEvent *e) override;
  void mouseReleaseEvent(QMouseEvent *e) override;
  void dragEnterEvent(QDragEnterEvent *e) override;
  void dragMoveEvent(QDragMoveEvent *e) override;
  void dragLeaveEvent(QDragLeaveEvent *e) override;
  void dropEvent(QDropEvent *e) override;
  void paintEvent(QPaintEvent *e) override;

private:
  void startCrossGroupDrag(int tabIndex);
  // A picture of one tab, drawn afresh. Not grabbed from the bar: when a drag
  // starts the tab may still be sliding along it, away from its own place.
  QPixmap tabPixmap(int index);
  // The insertion index for a drop at `pos`: before the tab under the cursor
  // when over its first half, after it otherwise. `pinned` says which side of
  // this group's pinned tabs the dragged tab has to stay on.
  int insertionIndexAt(const QPoint &pos, bool pinned) const;
  void setDropIndex(int index);

  int m_pressIndex = -1;
  QPoint m_pressPos;
  // The pressed tab's page widget, captured at press so the cross-group drag
  // can recompute its live index — a within-bar reorder may move it meanwhile.
  QWidget *m_pressTab = nullptr;
  bool m_dragInFlight = false;
  int m_dropIndex = -1;
};
