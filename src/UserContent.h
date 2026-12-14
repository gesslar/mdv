#pragma once

#include <QString>

// The folder that holds what the user adds to mdv. Each kind of content has
// its own folder inside it: themes/ (see ContentTheme::userThemesDir) and
// grammars/ (see UserGrammars.h). The folder is
// the "content/dir" setting, or the per-user default when that is unset.
namespace UserContent {

// Where content goes when the user hasn't chosen a folder. On Linux this is
// ~/.local/share/<org>/<app> (QStandardPaths::AppDataLocation).
QString defaultDir();

// The folder in use now. Nothing guarantees that it exists.
QString dir();

// The folder someone means by what they typed. Nothing means the default. A
// leading "~" and a relative path are both taken from the home folder.
QString resolved(const QString &typed);

// Use <dir> from now on; anything resolved() understands. The default folder
// clears the setting, so the default applies.
void setDir(const QString &dir);

// True if the folder in use is one the user chose.
bool isChosen();

}  // namespace UserContent
