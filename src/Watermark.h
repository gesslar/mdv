#pragma once

#include <QList>
#include <QString>
#include <QWidget>

class QAction;

// What an empty editor group shows: mdv's logo as a faint silhouette, and under
// it a few commands with their shortcuts. It is only painted. Clicks and drops
// go through to the group behind it.
class Watermark : public QWidget {
  Q_OBJECT

public:
  // One line: what it says, and the action whose shortcut it shows. The line is
  // left out while the action is disabled.
  struct Hint {
    QString text;
    QAction *action = nullptr;
  };

  explicit Watermark(QWidget *parent);

  void setHints(const QList<Hint> &hints);

  // The keys of a shortcut as the platform writes them, one entry per key cap:
  // {"Ctrl", "Shift", "O"}.
  static QStringList keyCaps(const QKeySequence &shortcut);

protected:
  void paintEvent(QPaintEvent *e) override;

private:
  // The hints to show now.
  QList<Hint> shownHints() const;
  void refresh();

  QList<Hint> m_hints;
};
