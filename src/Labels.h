#pragma once

#include <QString>

// Text for a widget that treats "&" as "underline the next letter and make it
// a keyboard shortcut" — tab titles, menu entries, buttons. Anything that
// comes from outside the program (a file name, a path) has to go through this
// first, or a file called "Q&A.md" is shown as "QA.md".
inline QString literalLabel(QString text) {
  return text.replace(QLatin1Char('&'), QStringLiteral("&&"));
}
