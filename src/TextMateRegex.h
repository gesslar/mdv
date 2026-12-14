#pragma once

#include <array>

#include <QRegularExpression>
#include <QString>

// One regular expression out of a TextMate grammar.
//
// Grammars are written for Oniguruma. Qt's engine is PCRE2, which reads nearly
// all of it the same way; the differences grammars really use are rewritten on
// the way in (see translate() in the .cpp). An expression PCRE2 can't express
// is invalid, and the rule holding it is left out.
class TextMateRegex {
public:
  explicit TextMateRegex(const QString &source);

  bool isValid() const;

  // \A is the start of the first line, \G the spot where the enclosing rule's
  // begin left off. Neither is something the engine can tell from one line of
  // text, so the caller says whether each may match here.
  const QRegularExpression &expression(bool atFirstLine, bool atAnchor) const;

  // True if what this matches depends on where the search starts.
  bool usesAnchor() const { return m_usesG; }

  // The same expression in PCRE2's terms, for tests.
  static QString translated(const QString &source);

private:
  QString m_source;
  bool m_usesA = false;
  bool m_usesG = false;
  // Compiled on first use, by [atFirstLine][atAnchor].
  mutable std::array<QRegularExpression, 4> m_compiled;
  mutable std::array<bool, 4> m_ready{};
};
