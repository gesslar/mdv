#include "PagePatch.h"

#include <algorithm>
#include <optional>

#include <QHash>
#include <QList>
#include <QSet>
#include <QStringView>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QTextFrame>
#include <QTextList>
#include <QTextTable>

namespace mdv {

namespace {

// === HTML ===================================================================

// The HTML cut up at its outermost elements. Nothing if it doesn't nest
// properly, or has something in it that reaches beyond its own element.
std::optional<QList<QStringView>> outermost(QStringView html) {
  static const QSet<QString> kVoid = {
      QStringLiteral("area"),  QStringLiteral("base"),
      QStringLiteral("br"),    QStringLiteral("col"),
      QStringLiteral("embed"), QStringLiteral("hr"),
      QStringLiteral("img"),   QStringLiteral("input"),
      QStringLiteral("link"),  QStringLiteral("meta"),
      QStringLiteral("param"), QStringLiteral("source"),
      QStringLiteral("track"), QStringLiteral("wbr")};
  static const QSet<QString> kFarReaching = {
      QStringLiteral("html"),   QStringLiteral("head"),
      QStringLiteral("body"),   QStringLiteral("style"),
      QStringLiteral("script"), QStringLiteral("title")};

  QList<QStringView> pieces;
  qsizetype start = 0;
  int depth = 0;
  for(qsizetype i = 0; i < html.size();) {
    if(html[i] != u'<') {
      ++i;
      continue;
    }
    if(html.sliced(i).startsWith(u"<!--")) {
      const qsizetype end = html.indexOf(u"-->", i);
      if(end < 0) return std::nullopt;
      i = end + 3;
      continue;
    }
    const bool closing = i + 1 < html.size() && html[i + 1] == u'/';
    qsizetype n = i + (closing ? 2 : 1);
    const qsizetype nameAt = n;
    while(n < html.size() && html[n].isLetterOrNumber()) ++n;
    const QString name = html.sliced(nameAt, n - nameAt).toString().toLower();
    if(name.isEmpty() || kFarReaching.contains(name)) return std::nullopt;
    QChar quote;
    while(n < html.size() && (!quote.isNull() || html[n] != u'>')) {
      if(!quote.isNull()) {
        if(html[n] == quote) quote = QChar();
      } else if(html[n] == u'"' || html[n] == u'\'') {
        quote = html[n];
      }
      ++n;
    }
    if(n >= html.size()) return std::nullopt;
    const bool empty = kVoid.contains(name) || html[n - 1] == u'/';
    i = n + 1;
    if(closing) {
      if(--depth < 0) return std::nullopt;
    } else if(!empty) {
      ++depth;
    }
    if(depth == 0) {
      // The line break after an element goes with it.
      while(i < html.size() && html[i] == u'\n') ++i;
      pieces << html.sliced(start, i - start);
      start = i;
    }
  }
  if(depth != 0) return std::nullopt;
  if(start < html.size()) pieces << html.sliced(start);
  return pieces;
}

QString joined(const QList<QStringView> &pieces, qsizetype from, qsizetype to) {
  QString out;
  for(qsizetype i = from; i < to; ++i) out += pieces[i];
  return out;
}

// === Pages ==================================================================

// What a page is made of at the outermost level: a block of text, or a table
// (which code blocks and quotes are too).
struct Item {
  QTextBlock block;
  QTextFrame *frame = nullptr;
};

QList<Item> itemsOf(const QTextFrame *frame) {
  QList<Item> items;
  for(auto it = frame->begin(); it != frame->end(); ++it)
    items << Item{it.currentBlock(), it.currentFrame()};
  return items;
}

// Formats name lists and tables by a number that is particular to a document.
template <class Format> Format withoutObject(Format format) {
  format.clearProperty(QTextFormat::ObjectIndex);
  return format;
}

bool sameText(const QTextBlock &a, const QTextBlock &b) {
  if(a.length() != b.length() || a.text() != b.text()) return false;
  auto i = a.begin();
  auto j = b.begin();
  for(; !i.atEnd() && !j.atEnd(); ++i, ++j) {
    const QTextFragment f = i.fragment();
    const QTextFragment g = j.fragment();
    if(f.length() != g.length() ||
       withoutObject(f.charFormat()) != withoutObject(g.charFormat()))
      return false;
  }
  return i.atEnd() && j.atEnd();
}

bool sameBlock(const QTextBlock &a, const QTextBlock &b) {
  if(!sameText(a, b)) return false;
  if(withoutObject(a.blockFormat()) != withoutObject(b.blockFormat()) ||
     withoutObject(a.charFormat()) != withoutObject(b.charFormat()))
    return false;
  const QTextList *l = a.textList();
  const QTextList *m = b.textList();
  if(!l || !m) return !l && !m;
  return l->itemNumber(a) == m->itemNumber(b) && l->count() == m->count() &&
         withoutObject(l->format()) == withoutObject(m->format());
}

bool sameItem(const Item &a, const Item &b);

bool sameFrame(const QTextFrame *a, const QTextFrame *b) {
  if(a->lastPosition() - a->firstPosition() !=
     b->lastPosition() - b->firstPosition())
    return false;
  if(withoutObject(a->frameFormat()) != withoutObject(b->frameFormat()))
    return false;
  const auto *t = qobject_cast<const QTextTable *>(a);
  const auto *u = qobject_cast<const QTextTable *>(b);
  if(!t != !u) return false;
  if(t) {
    if(t->rows() != u->rows() || t->columns() != u->columns()) return false;
    for(int row = 0; row < t->rows(); ++row) {
      for(int column = 0; column < t->columns(); ++column) {
        const QTextTableCell c = t->cellAt(row, column);
        const QTextTableCell d = u->cellAt(row, column);
        if(c.firstPosition() - a->firstPosition() !=
               d.firstPosition() - b->firstPosition() ||
           c.rowSpan() != d.rowSpan() || c.columnSpan() != d.columnSpan() ||
           withoutObject(c.format()) != withoutObject(d.format()))
          return false;
      }
    }
  }
  const QList<Item> in = itemsOf(a);
  const QList<Item> on = itemsOf(b);
  return std::equal(in.begin(), in.end(), on.begin(), on.end(), sameItem);
}

bool sameItem(const Item &a, const Item &b) {
  if(!a.frame != !b.frame) return false;
  return a.frame ? sameFrame(a.frame, b.frame) : sameBlock(a.block, b.block);
}

// Whether the items can be parted before number `at`: a table can't be cut off
// from the block before it, nor a list in two.
bool canPart(const QList<Item> &items, qsizetype at) {
  if(at <= 0 || at >= items.size()) return true;
  if(items[at].frame) return false;
  QSet<const QTextList *> before;
  for(qsizetype i = 0; i < at; ++i)
    if(!items[i].frame)
      if(const QTextList *list = items[i].block.textList()) before << list;
  return std::none_of(items.begin() + at, items.end(), [&](const Item &item) {
    return !item.frame && before.contains(item.block.textList());
  });
}

// Put items of another page into this one, the first of them into the empty
// block the cursor is in. Qt can insert a piece of a document whole, but adds
// an empty line where a list is nested in another; so only tables go that way.
void insertItems(QTextCursor &cursor, const QList<Item> &items) {
  QHash<const QTextList *, QTextList *> lists;
  bool inEmptyBlock = true;
  for(const Item &item : items) {
    if(item.frame) {
      QTextCursor table(item.frame->document());
      table.setPosition(item.frame->firstPosition() - 1);
      table.setPosition(item.frame->lastPosition() + 1,
                        QTextCursor::KeepAnchor);
      cursor.insertFragment(QTextDocumentFragment(table));
      inEmptyBlock = true;  // the one that always follows a table
      continue;
    }
    const QTextBlock &block = item.block;
    const QTextBlockFormat format = withoutObject(block.blockFormat());
    if(inEmptyBlock) {
      cursor.setBlockFormat(format);
      cursor.setBlockCharFormat(block.charFormat());
    } else {
      cursor.insertBlock(format, block.charFormat());
    }
    inEmptyBlock = false;
    if(const QTextList *list = block.textList()) {
      QTextList *&own = lists[list];
      if(own) own->add(cursor.block());
      else own = cursor.createList(withoutObject(list->format()));
    }
    for(auto it = block.begin(); !it.atEnd(); ++it) {
      const QTextFragment part = it.fragment();
      const QTextCharFormat look = part.charFormat();
      if(look.isImageFormat()) {
        for(int n = 0; n < part.length(); ++n)
          cursor.insertImage(look.toImageFormat());
      } else {
        cursor.insertText(part.text(), look);
      }
    }
  }
}

// A piece of a page, imported by itself.
struct Piece {
  std::unique_ptr<QTextDocument> document;
  QList<Item> items;
};

}  // namespace

bool patchPage(
    QTextDocument *page, const QString &from, const QString &to,
    const std::function<std::unique_ptr<QTextDocument>(const QString &)>
        &import) {
  if(from == to) return true;
  const auto before = outermost(from);
  const auto after = outermost(to);
  if(!before || !after) return false;

  // What the two have in common at either end.
  const qsizetype shorter = std::min(before->size(), after->size());
  qsizetype head = 0;
  while(head < shorter && before->at(head) == after->at(head)) ++head;
  qsizetype tail = 0;
  while(tail < shorter - head && before->at(before->size() - 1 - tail) ==
                                     after->at(after->size() - 1 - tail))
    ++tail;

  // Most of it: drawing it all again is as quick.
  const auto changed = [&](const QList<QStringView> &pieces) {
    qsizetype size = 0;
    for(qsizetype i = head; i < pieces.size() - tail; ++i)
      size += pieces[i].size();
    return size;
  };
  if(changed(*before) + changed(*after) > to.size()) return false;

  const QList<Item> live = itemsOf(page->rootFrame());

  // Import the part that changed, as it was and as it is now, with some of its
  // surroundings. Those are there to find the place on the page by: it has to
  // be the only one like it, so take in more until it is.
  for(qsizetype around = 2; around <= 64; around *= 4) {
    const qsizetype lead = std::min(head, around);
    const qsizetype trail = std::min(tail, around);
    const bool fromStart = lead == head;
    const bool toEnd = trail == tail;

    const auto piece = [&](const QList<QStringView> &pieces) {
      Piece p;
      p.document =
          import(joined(pieces, head - lead, pieces.size() - tail + trail));
      p.items = itemsOf(p.document->rootFrame());
      return p;
    };
    Piece was = piece(*before);
    Piece is = piece(*after);
    // The first and last block of a document aren't quite what they would be
    // further in, so those are left out. They are meant to come from the
    // surroundings, which are the same in both. Where the surroundings draw
    // nothing (an empty anchor, an empty div) the end item is part of what
    // changed instead, and leaving it out would leave the change out: take
    // in more of the surroundings.
    const auto sameAtTheEnds = [&] {
      if(was.items.isEmpty() || is.items.isEmpty()) return false;
      return (fromStart || sameItem(was.items.first(), is.items.first())) &&
             (toEnd || sameItem(was.items.last(), is.items.last()));
    };
    if(!sameAtTheEnds()) {
      if(fromStart && toEnd) return false;
      continue;
    }
    for(Piece *p : {&was, &is}) {
      if(!fromStart && !p->items.isEmpty()) p->items.removeFirst();
      if(!toEnd && !p->items.isEmpty()) p->items.removeLast();
    }
    if(was.items.isEmpty() || is.items.isEmpty()) return false;

    qsizetype place = -1;
    int places = 0;
    const qsizetype last = live.size() - was.items.size();
    for(qsizetype i = toEnd ? std::max<qsizetype>(last, 0) : 0;
        i <= (fromStart ? std::min<qsizetype>(last, 0) : last); ++i) {
      if(!std::equal(was.items.begin(), was.items.end(), live.begin() + i,
                     sameItem))
        continue;
      place = i;
      if(++places > 1) break;
    }
    if(places == 0) return false;
    if(places > 1) continue;

    // Of those, the items that really differ.
    const qsizetype fewer = std::min(was.items.size(), is.items.size());
    qsizetype same = 0;
    while(same < fewer && sameItem(was.items[same], is.items[same])) ++same;
    if(same == was.items.size() && same == is.items.size()) return true;
    qsizetype rest = 0;
    while(rest < fewer - same &&
          sameItem(was.items[was.items.size() - 1 - rest],
                   is.items[is.items.size() - 1 - rest]))
      ++rest;
    // Widen that to where it can be cut out, with something in it on both
    // sides: there has to be a block to put the new text in.
    const auto canStart = [&] {
      return same + rest < fewer && canPart(was.items, same) &&
             canPart(is.items, same);
    };
    while(same > 0 && !canStart()) --same;
    const auto canEnd = [&] {
      return same + rest < fewer &&
             !was.items[was.items.size() - rest - 1].frame &&
             !is.items[is.items.size() - rest - 1].frame &&
             canPart(was.items, was.items.size() - rest) &&
             canPart(is.items, is.items.size() - rest);
    };
    while(rest > 0 && !canEnd()) --rest;
    // It ran into the edge of what was imported.
    if(!canStart() || !canEnd() || was.items[same].frame ||
       is.items[same].frame || (rest == 0 && !toEnd))
      continue;

    // From the start of the first block to the end of the last, short of the
    // break after it. The block that follows isn't touched.
    const Item &oldLast = live[place + was.items.size() - rest - 1];
    const auto endOf = [](const QTextBlock &b) {
      return b.position() + b.length() - 1;
    };

    QTextCursor cursor(page);
    cursor.beginEditBlock();
    cursor.setPosition(live[place + same].block.position());
    cursor.setPosition(endOf(oldLast.block), QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
    // What is left is an empty block, to put the first one in.
    insertItems(cursor, is.items.mid(same, is.items.size() - rest - same));
    cursor.endEditBlock();

    const QList<Item> now = itemsOf(page->rootFrame());
    if(now.size() != live.size() - was.items.size() + is.items.size())
      return false;
    return std::equal(is.items.begin(), is.items.end(), now.begin() + place,
                      sameItem);
  }
  return false;
}

}  // namespace mdv
