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

// Use <dir> from now on. An empty path, or the default folder itself, clears
// the setting so the default applies. A leading "~" and a relative path are
// both taken from the home folder.
void setDir(const QString &dir);

// True if the user's own choice of folder can't be found: an unplugged drive,
// or a share that isn't mounted. Always false for the default folder, which
// is normally missing until something is added.
bool isUnavailable();

}  // namespace UserContent
