#pragma once

#include <QWidget>

class QLabel;
class QMenu;
class QToolButton;

// Custom titlebar for the QWindowKit frameless window. Layout (l→r):
//   [icon] [File ▾] [View ▾]   …drag…   [⚙] [─] [▢] [✕]
// MainWindow constructs this, hands the File/View QMenus over via the setters,
// and registers the three rightmost buttons with the QWK agent as the system
// buttons so snap layouts, hover states and click handling work natively.
//
// On macOS the window keeps Apple's own close/minimise/zoom buttons instead:
// the bar leaves room for them on the left, where MainWindow has QWK place
// them, and hides [─] [▢] [✕]:
//   [ ● ● ● ] [icon] [File ▾] [View ▾]   …drag…   [⚙]
class TitleBar : public QWidget {
  Q_OBJECT

public:
  explicit TitleBar(QWidget *parent = nullptr);

  // macOS: the width at the bar's left edge kept clear for Apple's three
  // window buttons, which MainWindow centres in it.
  static constexpr int kMacSystemButtonsWidth = 78;

  void setFileMenu(QMenu *menu);
  void setViewMenu(QMenu *menu);

  QToolButton *fileButton() const { return m_fileBtn; }
  QToolButton *viewButton() const { return m_viewBtn; }
  QToolButton *settingsButton() const { return m_settingsBtn; }
  QToolButton *minButton() const { return m_minBtn; }
  QToolButton *maxButton() const { return m_maxBtn; }
  QToolButton *closeButton() const { return m_closeBtn; }

signals:
  void settingsClicked();
  void minimizeClicked();
  void maximizeClicked();
  void closeClicked();

protected:
  bool eventFilter(QObject *obj, QEvent *e) override;
  void showEvent(QShowEvent *e) override;
  // Re-pull the stylesheet when the system palette shifts (accent or
  // light/dark), so the bar keeps belonging to the desktop around it.
  void changeEvent(QEvent *e) override;

private:
  void refreshMaxIcon();
  void refreshTheme();

  QLabel *m_iconLabel = nullptr;
  QToolButton *m_fileBtn = nullptr;
  QToolButton *m_viewBtn = nullptr;
  QToolButton *m_settingsBtn = nullptr;
  QToolButton *m_minBtn = nullptr;
  QToolButton *m_maxBtn = nullptr;
  QToolButton *m_closeBtn = nullptr;
};
