#pragma once

#include <functional>
#include <memory>

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringView>

#include <KSyntaxHighlighting/Theme>

// Colors code with a TextMate grammar (.tmLanguage), the format VS Code,
// Sublime Text and others use. It works the way VS Code does: line by line,
// with a stack of the begin/end rules that are still open.
//
// A grammar names things with scopes ("keyword.control.lpc"). Those are mapped
// onto KSyntaxHighlighting's text styles, so a theme colors a user's language
// with the same syntax.* keys as a built-in one.
//
// Injections add patterns wherever the scopes around the current spot match a
// selector: those in the grammar's own "injections", and grammars of their own
// with an "injectionSelector" (passed in; see the constructor). Not inside a
// capture's own patterns, and selectors with ( ) or | in them are left out.
class TextMateGrammar {
public:
  using Style = KSyntaxHighlighting::Theme::TextStyle;
  // Finds another grammar by its scope name, for a rule that includes it. An
  // empty object if there is none.
  using Lookup = std::function<QJsonObject(const QString &scopeName)>;
  // Receives the code piece by piece, in order and complete: the pieces put
  // together are exactly the code that went in.
  using Sink = std::function<void(QStringView text, Style style)>;

  // <injections> are grammars with an "injectionSelector". One with an
  // "injectTo" list, as Shiki has them, adds only to the grammars it names by
  // scope; one without adds to any grammar whose scopes match its selector.
  TextMateGrammar(const QJsonObject &grammar, Lookup lookup,
                  const QList<QJsonObject> &injections = {});
  ~TextMateGrammar();
  TextMateGrammar(const TextMateGrammar &) = delete;
  TextMateGrammar &operator=(const TextMateGrammar &) = delete;

  void highlight(const QString &code, const Sink &sink);

  // Whether an "injectionSelector" is one mdv reads: it names a scope, and
  // has no ( ) or | in it.
  static bool readsSelector(const QString &selector);

  // The grammar in a file, JSON or the older XML property list. On failure the
  // object is empty and *error says why.
  static QJsonObject readFile(const QString &path, QString *error);

private:
  class Private;
  std::unique_ptr<Private> d;
};
