#include "TextCount.h"

#include <QChar>
#include <QTextBoundaryFinder>

namespace mdv {

namespace {

// What takes up no place in a line of text: the ways a line or a paragraph
// ends, and the mark Qt keeps where a picture is.
bool uncounted(char32_t c) {
  return c == U'\n' || c == U'\r' || c == QChar::LineSeparator ||
         c == QChar::ParagraphSeparator ||
         c == QChar::ObjectReplacementCharacter;
}

// The code point that starts at <at>: both halves of a pair, if it is one.
char32_t codePointAt(QStringView text, qsizetype at) {
  const QChar c = text.at(at);
  if(c.isHighSurrogate() && at + 1 < text.size() &&
     text.at(at + 1).isLowSurrogate())
    return QChar::surrogateToUcs4(c, text.at(at + 1));
  return c.unicode();
}

bool writtenWithoutSpaces(char32_t c) {
  // The mark that lengthens a sound in Japanese: used with both kana, so it
  // belongs to neither script, and it is a character of its word.
  if(c == 0x30FC) return true;
  switch(QChar::script(c)) {
  case QChar::Script_Han:
  case QChar::Script_Hiragana:
  case QChar::Script_Katakana:
    return QChar::isLetter(c);
  default:
    return false;
  }
}

}  // namespace

TextCount countText(QStringView text) {
  TextCount count;
  if(text.isEmpty()) return count;

  // A word is counted where one starts. Punctuation and spaces start none.
  QTextBoundaryFinder words(QTextBoundaryFinder::Word, text);
  do {
    const qsizetype at = words.position();
    if((words.boundaryReasons() & QTextBoundaryFinder::StartOfItem) &&
       at < text.size() && !writtenWithoutSpaces(codePointAt(text, at)))
      ++count.words;
  } while(words.toNextBoundary() != -1);
  // Chinese and Japanese put no spaces between words, and where one ends is
  // a matter for a dictionary. Each character is counted as a word, as word
  // processors do.
  for(qsizetype i = 0; i < text.size(); ++i) {
    const char32_t c = codePointAt(text, i);
    if(writtenWithoutSpaces(c)) ++count.words;
    if(c > 0xFFFF) ++i;
  }

  // A character runs from one grapheme boundary to the next. It is left out
  // if it starts with something uncounted ("\r\n" is one, and starts so).
  QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, text);
  qsizetype from = 0;
  for(qsizetype to = graphemes.toNextBoundary(); to != -1;
      from = to, to = graphemes.toNextBoundary()) {
    const QStringView one = text.sliced(from, to - from);
    const char32_t first = codePointAt(one, 0);
    if(uncounted(first)) continue;
    ++count.characters;
    for(qsizetype i = 0; i < one.size(); ++i) {
      // The second half of a pair belongs to the code point before it.
      if(one.at(i).isLowSurrogate() && i > 0 && one.at(i - 1).isHighSurrogate())
        continue;
      ++count.codePoints;
    }
  }
  return count;
}

}  // namespace mdv
