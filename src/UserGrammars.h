#pragma once

#include <QString>

class TextMateGrammar;

// The TextMate grammars the user has put in their content folder (see
// UserContent.h), for languages mdv doesn't know or colors differently.
namespace UserGrammars {

// "grammars" inside the content folder. It may not exist.
QString dir();

// Notice files added, changed or removed since the last look. Cheap when
// nothing has. Called before a document is rendered, so a reload is enough to
// see a new grammar.
void refresh();

// The grammar for a code block labeled <language>, or null. Labels are matched
// without regard to case, against the file's name up to its first dot, the
// grammar's "name" and its "aliases".
TextMateGrammar *forLabel(const QString &language);

// The same, against the file extensions a grammar lists. Those are a weaker
// claim than a name: a grammar for LPC lists "c", but a block labeled "c" is
// still C. So this is for labels nothing else answers to.
TextMateGrammar *forExtension(const QString &language);

}  // namespace UserGrammars
