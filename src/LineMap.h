#pragma once

#include <optional>

#include <QList>
#include <QString>

namespace mdv {

// Where the lines of one text went in an edited version of it. Lines are
// compared one by one, so edits in several places don't blur into one big
// change, and a line that was only reworded still counts as the same line.
class LineMap {
public:
  LineMap(const QString &from, const QString &to);

  // Where the character at `position` is now, or nothing if its line is gone.
  std::optional<int> find(int position) const;

  // The same, but for a line that is gone, the place it was taken out of.
  int nearest(int position) const;

private:
  struct Line {
    int start;
    int length;
  };
  static QList<Line> split(const QString &text);
  static int lineAt(const QList<Line> &lines, int position);

  QString m_from;
  QString m_to;
  QList<Line> m_fromLines;
  QList<Line> m_toLines;
  QList<int> m_match;  // for each line of m_from, its line in m_to or -1
};

}  // namespace mdv
