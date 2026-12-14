#include "UserContent.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace UserContent {

namespace {
constexpr QLatin1String settingsKey("content/dir");
}  // namespace

QString defaultDir() {
  return QDir::cleanPath(
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
}

QString dir() {
  const QString chosen = QSettings().value(settingsKey).toString();
  return chosen.isEmpty() ? defaultDir() : chosen;
}

void setDir(const QString &dir) {
  QString path = QDir::fromNativeSeparators(dir.trimmed());
  if(path == QLatin1String("~") || path.startsWith(QLatin1String("~/")))
    path = QDir::homePath() + path.mid(1);
  if(!path.isEmpty())
    path = QDir::cleanPath(QDir::home().absoluteFilePath(path));

  QSettings s;
  if(path.isEmpty() || path == defaultDir()) s.remove(settingsKey);
  else s.setValue(settingsKey, path);
}

bool isUnavailable() {
  return QSettings().contains(settingsKey) && !QFileInfo(dir()).isDir();
}

}  // namespace UserContent
