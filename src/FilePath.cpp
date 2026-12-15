#include "FilePath.h"

#include <QDir>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <string>

#include <windows.h>
#endif

namespace mdv {

QString canonicalPath(const QString &path) {
  const QFileInfo info(path);
  QString canonical = info.canonicalFilePath();
  if(canonical.isEmpty()) return info.absoluteFilePath();
#ifdef Q_OS_WIN
  // Windows looks each part of the path up on the disk and answers with the
  // name it found there: its own letter case, and the long name for a short
  // (8.3) one. Not the drive letter, which Qt has already made a capital.
  const std::wstring given = QDir::toNativeSeparators(canonical).toStdWString();
  std::wstring found(given.size() + 260, L'\0');
  DWORD length =
      GetLongPathNameW(given.c_str(), found.data(), DWORD(found.size()));
  if(length > found.size()) {
    found.resize(length);
    length = GetLongPathNameW(given.c_str(), found.data(), DWORD(found.size()));
  }
  if(length > 0 && length <= found.size()) {
    found.resize(length);
    canonical = QDir::fromNativeSeparators(QString::fromStdWString(found));
  }
#endif
  return canonical;
}

}  // namespace mdv
