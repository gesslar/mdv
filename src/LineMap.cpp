#include "LineMap.h"

#include <algorithm>

#include <QHash>
#include <QStringView>

namespace mdv {

namespace {

// Comparing every line of one stretch with every line of another is only done
// up to this many pairs. Past it the stretch counts as rewritten.
constexpr qsizetype kMaxPairs = 250'000;

// How alike two lines must be (0 to 1) to count as one line, reworded.
constexpr double kAlike = 0.5;

// Best order-preserving pairing of `rows` with `columns`, where score(i, j) is
// what pairing them is worth (0 = never). Calls pair(i, j) for each.
template <typename Score, typename Pair>
void align(int rows, int columns, Score score, Pair pair) {
  if(rows <= 0 || columns <= 0 || qsizetype(rows) * columns > kMaxPairs) return;
  const int stride = columns + 1;
  QList<double> worth(qsizetype(rows) * columns);
  QList<double> best(qsizetype(rows + 1) * stride, 0.0);
  for(int i = rows - 1; i >= 0; --i) {
    for(int j = columns - 1; j >= 0; --j) {
      const double s = score(i, j);
      worth[qsizetype(i) * columns + j] = s;
      double b = std::max(best[qsizetype(i + 1) * stride + j],
                          best[qsizetype(i) * stride + j + 1]);
      if(s > 0) b = std::max(b, s + best[qsizetype(i + 1) * stride + j + 1]);
      best[qsizetype(i) * stride + j] = b;
    }
  }
  for(int i = 0, j = 0; i < rows && j < columns;) {
    const double here = best[qsizetype(i) * stride + j];
    const double s = worth[qsizetype(i) * columns + j];
    if(s > 0 && here == s + best[qsizetype(i + 1) * stride + j + 1]) {
      pair(i++, j++);
    } else if(here == best[qsizetype(i + 1) * stride + j]) {
      ++i;
    } else {
      ++j;
    }
  }
}

// Matches identical lines by patience diff: lines that occur exactly once on
// both sides pin the two texts together, and the stretches between the pins
// are matched the same way. Line contents are compared as ids.
class Matcher {
public:
  Matcher(const QList<int> &a, const QList<int> &b, QList<int> &match)
      : m_a(a), m_b(b), m_match(match) {}

  void run() {
    QList<Range> todo{{0, int(m_a.size()), 0, int(m_b.size())}};
    while(!todo.isEmpty()) step(todo.takeLast(), todo);
  }

private:
  struct Range {
    int a0, a1, b0, b1;
  };

  void step(Range r, QList<Range> &todo) {
    while(r.a0 < r.a1 && r.b0 < r.b1 && m_a[r.a0] == m_b[r.b0])
      m_match[r.a0++] = r.b0++;
    while(r.a0 < r.a1 && r.b0 < r.b1 && m_a[r.a1 - 1] == m_b[r.b1 - 1])
      m_match[--r.a1] = --r.b1;
    if(r.a0 == r.a1 || r.b0 == r.b1) return;

    const QList<QPair<int, int>> pins = pinned(r);
    if(pins.isEmpty()) {
      align(
          r.a1 - r.a0, r.b1 - r.b0,
          [&](int i, int j) {
            return m_a[r.a0 + i] == m_b[r.b0 + j] ? 1.0 : 0.0;
          },
          [&](int i, int j) {
            m_match[r.a0 + i] = r.b0 + j;
          });
      return;
    }
    int a = r.a0;
    int b = r.b0;
    for(const auto &[pa, pb] : pins) {
      m_match[pa] = pb;
      todo.append({a, pa, b, pb});
      a = pa + 1;
      b = pb + 1;
    }
    todo.append({a, r.a1, b, r.b1});
  }

  // The longest run of once-only lines that are in the same order on both
  // sides, as (line in a, line in b).
  QList<QPair<int, int>> pinned(const Range &r) const {
    struct Seen {
      int inA = 0, inB = 0, b = 0;
    };
    QHash<int, Seen> seen;
    for(int i = r.a0; i < r.a1; ++i) ++seen[m_a[i]].inA;
    for(int j = r.b0; j < r.b1; ++j) {
      Seen &s = seen[m_b[j]];
      ++s.inB;
      s.b = j;
    }
    QList<QPair<int, int>> once;
    for(int i = r.a0; i < r.a1; ++i) {
      const Seen s = seen.value(m_a[i]);
      if(s.inA == 1 && s.inB == 1) once.append({i, s.b});
    }

    // Longest increasing run of the b side.
    QList<int> tails;  // index into `once` that ends the best run of length k+1
    QList<int> before(once.size(), -1);
    for(int i = 0; i < once.size(); ++i) {
      const auto at =
          std::lower_bound(tails.begin(), tails.end(), i, [&](int x, int y) {
            return once[x].second < once[y].second;
          });
      if(at != tails.begin()) before[i] = *(at - 1);
      if(at == tails.end()) tails.append(i);
      else *at = i;
    }
    QList<QPair<int, int>> run;
    for(int i = tails.isEmpty() ? -1 : tails.last(); i >= 0; i = before[i])
      run.prepend(once[i]);
    return run;
  }

  const QList<int> &m_a;
  const QList<int> &m_b;
  QList<int> &m_match;
};

// A line's words, hashed and sorted, for comparing what two lines share.
QList<size_t> words(QStringView line) {
  QList<size_t> out;
  for(const QStringView word : line.split(u' ', Qt::SkipEmptyParts))
    out.append(qHash(word));
  std::sort(out.begin(), out.end());
  return out;
}

// The share of their words two lines have in common, 0 to 1.
double likeness(const QList<size_t> &a, const QList<size_t> &b) {
  if(a.isEmpty() || b.isEmpty()) return 0;
  int shared = 0;
  for(qsizetype i = 0, j = 0; i < a.size() && j < b.size();) {
    if(a[i] == b[j]) {
      ++shared;
      ++i;
      ++j;
    } else if(a[i] < b[j]) {
      ++i;
    } else {
      ++j;
    }
  }
  return 2.0 * shared / double(a.size() + b.size());
}

}  // namespace

LineMap::LineMap(const QString &from, const QString &to)
    : m_from(from), m_to(to), m_fromLines(split(from)), m_toLines(split(to)),
      m_match(m_fromLines.size(), -1) {
  const auto text = [](const QString &s, const Line &l) {
    return QStringView(s).mid(l.start, l.length);
  };

  QHash<QStringView, int> ids;
  const auto idsOf = [&](const QString &s, const QList<Line> &lines) {
    QList<int> out;
    out.reserve(lines.size());
    for(const Line &l : lines) {
      const QStringView t = text(s, l);
      auto it = ids.constFind(t);
      if(it == ids.constEnd()) it = ids.insert(t, int(ids.size()));
      out.append(*it);
    }
    return out;
  };
  const QList<int> a = idsOf(m_from, m_fromLines);
  const QList<int> b = idsOf(m_to, m_toLines);
  Matcher(a, b, m_match).run();

  // What is left between the identical lines: pair up the reworded ones.
  int nextTo = 0;
  for(int i = 0; i < m_match.size();) {
    if(m_match[i] >= 0) {
      nextTo = m_match[i++] + 1;
      continue;
    }
    int end = i;
    while(end < m_match.size() && m_match[end] < 0) ++end;
    const int toEnd =
        end < m_match.size() ? m_match[end] : int(m_toLines.size());
    if(qsizetype(end - i) * (toEnd - nextTo) <= kMaxPairs) {
      QList<QList<size_t>> was;
      QList<QList<size_t>> now;
      for(int k = i; k < end; ++k)
        was.append(words(text(m_from, m_fromLines[k])));
      for(int k = nextTo; k < toEnd; ++k)
        now.append(words(text(m_to, m_toLines[k])));
      align(
          int(was.size()), int(now.size()),
          [&](int x, int y) {
            const double alike = likeness(was[x], now[y]);
            return alike >= kAlike ? alike : 0.0;
          },
          [&](int x, int y) {
            m_match[i + x] = nextTo + y;
          });
    }
    i = end;
  }
}

QList<LineMap::Line> LineMap::split(const QString &text) {
  QList<Line> lines;
  int start = 0;
  while(true) {
    const int end = int(text.indexOf(u'\n', start));
    if(end < 0) break;
    lines.append({start, end - start});
    start = end + 1;
  }
  lines.append({start, int(text.size()) - start});
  return lines;
}

int LineMap::lineAt(const QList<Line> &lines, int position) {
  const auto after = std::upper_bound(lines.begin(), lines.end(), position,
                                      [](int p, const Line &l) {
                                        return p < l.start;
                                      });
  return std::max(0, int(after - lines.begin()) - 1);
}

std::optional<int> LineMap::find(int position) const {
  const int i = lineAt(m_fromLines, position);
  if(m_match[i] < 0) return std::nullopt;
  const Line &was = m_fromLines[i];
  const Line &now = m_toLines[m_match[i]];
  const int column = std::clamp(position - was.start, 0, was.length);

  // Within a reworded line, go by what is the same at either end of it.
  const int shorter = std::min(was.length, now.length);
  int head = 0;
  while(head < shorter && m_from[was.start + head] == m_to[now.start + head])
    ++head;
  if(column <= head) return now.start + column;
  int tail = 0;
  while(tail < shorter - head && m_from[was.start + was.length - 1 - tail] ==
                                     m_to[now.start + now.length - 1 - tail])
    ++tail;
  if(column >= was.length - tail)
    return now.start + now.length - (was.length - column);
  return now.start + std::min(column, now.length - tail);
}

int LineMap::nearest(int position) const {
  if(const auto found = find(position)) return *found;
  int i = lineAt(m_fromLines, position);
  while(i >= 0 && m_match[i] < 0) --i;
  const int line = i < 0 ? 0 : m_match[i] + 1;
  return line < m_toLines.size() ? m_toLines[line].start : int(m_to.size());
}

}  // namespace mdv
