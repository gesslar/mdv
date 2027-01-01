#include "FilePath.h"

#include <QDir>
#include <QFileInfo>
#include <QUrl>

#include <algorithm>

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

namespace {

// Whether <path> starts as a share does: two slashes, each of them either
// way. Windows takes "/\\server" and "\\/server" for "\\\\server" too.
bool isShare(const QString &path) {
  const auto slash = [](QChar c) {
    return c == QLatin1Char('/') || c == QLatin1Char('\\');
  };
  return path.size() >= 2 && slash(path.at(0)) && slash(path.at(1));
}

}  // namespace

bool namesAnotherMachine(const QString &source) {
  // As written, and with "%5C" read as the backslash it stands for, which is
  // how Markdown hands one on.
  // A loop that returns from three places reads better as one.
  // NOLINTNEXTLINE(readability-use-anyofallof)
  for(const QString &spelled :
      {source.trimmed(),
       QUrl::fromPercentEncoding(source.trimmed().toUtf8())}) {
    if(isShare(spelled)) return true;
    const QUrl url(spelled);
    if(!url.host().isEmpty()) return true;
    // file:////host/share has no host, and a path that begins like a share.
    if(isShare(url.isLocalFile() ? url.toLocalFile()
                                 : url.path(QUrl::FullyDecoded)))
      return true;
  }
  return false;
}

QString machineOf(const QString &path) {
  if(!isShare(path)) return {};
  QString slashed = path;
  slashed.replace(QLatin1Char('\\'), QLatin1Char('/'));
  return slashed.section(QLatin1Char('/'), 2, 2);
}

QString rootOf(const QString &path) {
  QString slashed = path;
  slashed.replace(QLatin1Char('\\'), QLatin1Char('/'));
  // "//server/share" is four parts, the first two of them empty.
  if(isShare(path))
    return path.left(slashed.section(QLatin1Char('/'), 0, 3).size());
  const QString first = slashed.section(QLatin1Char('/'), 0, 0);
  return first.endsWith(QLatin1Char(':')) ? first : QString();
}

QString elidedPath(const QString &path, const QFontMetrics &font, int width,
                   Keep keep) {
  if(font.horizontalAdvance(path) <= width) return path;
  // As it is written: with "\\" on Windows, where a path is shown that way.
  const QChar slash =
      path.contains(u'\\') && !path.contains(u'/') ? u'\\' : u'/';
  // The machine and share, kept whole, and the rest shortened in what room
  // they leave.
  QString start;
  QString rest = path;
  if(keep == Keep::ShareAndName && isShare(path)) {
    start = rootOf(path) + slash;
    rest = path.mid(start.size());
  }
  const QStringList parts = rest.split(slash, Qt::SkipEmptyParts);
  const QString dots = QStringLiteral("\u2026") + slash;
  if(parts.size() > 1) {
    // The most folders that fit, counted from the file's end of the path.
    for(qsizetype from = 1; from < parts.size(); ++from) {
      const QString shorter = start + dots + parts.mid(from).join(slash);
      if(font.horizontalAdvance(shorter) <= width) return shorter;
    }
  }
  const QString name = parts.isEmpty() ? rest : parts.last();
  if(start.isEmpty()) return font.elidedText(name, Qt::ElideMiddle, width);
  // With a start kept, what follows it says that folders are gone.
  const QString lead = parts.size() > 1 ? start + dots : start;
  return lead +
         font.elidedText(name, Qt::ElideMiddle,
                         std::max(0, width - font.horizontalAdvance(lead)));
}

FileAndPlace fileAndPlace(const QString &argument) {
  if(QFileInfo::exists(argument)) return {.path = argument, .place = {}};
  for(qsizetype cut = argument.lastIndexOf(QLatin1Char('#')); cut > 0;
      cut = argument.lastIndexOf(QLatin1Char('#'), cut - 1)) {
    const QString path = argument.left(cut);
    if(!QFileInfo(path).isFile()) continue;
    const qsizetype end = argument.indexOf(QLatin1Char('#'), cut + 1);
    return {.path = path,
            .place = argument.mid(cut + 1, end < 0 ? -1 : end - cut - 1)};
  }
  return {.path = argument, .place = {}};
}

}  // namespace mdv
