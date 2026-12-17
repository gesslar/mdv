#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include "UserContent.h"

class TextMateGrammar;

// The TextMate grammars the user has put in their content folder (see
// UserContent.h), for languages mdv doesn't know or colors differently.
namespace UserGrammars {

// "grammars" inside the content folder: the one in use, unless given another.
// It may not exist.
QString dir(const QString &contentDir = UserContent::dir());

// A grammar file in the folder.
struct File {
  QString name;      // the file's own name
  QString language;  // what the grammar calls itself, or else the file's name
  QStringList aliases;  // other names the grammar answers to, if it has any
  QString problem;      // why mdv can't use it; empty if it can
  // A grammar that adds to others ("injectionSelector") rather than being a
  // language of its own: where it adds, and to which grammars, by scope (none
  // listed: any whose scopes match).
  bool injection = false;
  QString selector;
  QStringList addsTo;
};

// Every grammar file in the content folder, by file name.
QList<File> files(const QString &contentDir = UserContent::dir());

// Copy a grammar file into the content folder, in place of any file there with
// the same name. One that mdv couldn't use is refused, and *error says why.
bool importFile(const QString &path, QString *error,
                const QString &contentDir = UserContent::dir());

// Delete the file called <name> from the content folder.
bool removeFile(const QString &name,
                const QString &contentDir = UserContent::dir());

// Notice files added, changed or removed since the last look. Cheap when
// nothing has. Called before a document is rendered, so a reload is enough to
// see a new grammar.
void refresh();

// The grammar for a code block labeled <language>, or null. Labels are matched
// without regard to case, against the file's name up to its first dot, the
// grammar's "name" and its "aliases". A grammar that adds to others answers to
// none of them; it is part of every grammar it adds to.
TextMateGrammar *forLabel(const QString &language);

// The same, against the file extensions a grammar lists. Those are a weaker
// claim than a name: a grammar for LPC lists "c", but a block labeled "c" is
// still C. So this is for labels nothing else answers to.
TextMateGrammar *forExtension(const QString &language);

}  // namespace UserGrammars
