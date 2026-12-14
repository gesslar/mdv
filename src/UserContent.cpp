#include "UserContent.h"

#include <QDir>
#include <QSettings>
#include <QStandardPaths>

namespace UserContent {

namespace {
constexpr QLatin1String settingsKey("content/dir");
}  // namespace

QString defaultDir() {
  // Asked for every time a page is drawn, and it can't change. On macOS, asking
  // also leaves something behind until the event loop next clears up.
  static const QString path = QDir::cleanPath(
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
  return path;
}

QString dir() {
  const QString chosen = QSettings().value(settingsKey).toString();
  return chosen.isEmpty() ? defaultDir() : chosen;
}

QString resolved(const QString &typed) {
  QString path = QDir::fromNativeSeparators(typed.trimmed());
  if(path.isEmpty()) return defaultDir();
  if(path == QLatin1String("~") || path.startsWith(QLatin1String("~/")))
    path = QDir::homePath() + path.mid(1);
  return QDir::cleanPath(QDir::home().absoluteFilePath(path));
}

void setDir(const QString &dir) {
  const QString path = resolved(dir);
  QSettings s;
  if(path == defaultDir()) s.remove(settingsKey);
  else s.setValue(settingsKey, path);
}

bool isChosen() { return QSettings().contains(settingsKey); }

}  // namespace UserContent
