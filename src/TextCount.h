#pragma once

#include <QStringView>

namespace mdv {

// How long a piece of text is, for the counts in the status bar.
struct TextCount {
  // Words, by Unicode's word boundaries: text with no spaces between its
  // words (Chinese, Japanese) is counted without relying on them.
  qsizetype words = 0;
  // Characters as a reader sees them: a letter with its accent, or an emoji
  // made of several parts, is one. Line breaks aren't counted, nor is the
  // mark that stands for a picture; spaces are.
  qsizetype characters = 0;
  // Unicode code points over the same text, which is what most editors show
  // as "selected". Differs from `characters` only where one character is
  // several code points: the Canadian flag is 1 and 2.
  qsizetype codePoints = 0;

  bool operator==(const TextCount &) const = default;
};

TextCount countText(QStringView text);

}  // namespace mdv
