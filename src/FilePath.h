#pragma once

#include <QFontMetrics>
#include <QString>

namespace mdv {

// The one spelling of a file's path that mdv knows it by: absolute, with links
// followed, and on Windows with every folder and the file named as the disk
// names them. There "Readme.md", "README.MD" and "README~1.MD" are one file,
// and Qt's canonicalFilePath() gives back whichever it was handed; two tabs
// or two Recently Opened entries would then count as different documents.
//
// A file that doesn't exist has no such spelling, and gets its absolute path.
QString canonicalPath(const QString &path);

// <path> shortened to fit <width> pixels in <font>, a folder at a time from
// the front, so that what is left is whole names and the file's own name is
// there for as long as it fits: "…/Guides/Install Signal.md". With no room
// for even "…/" and the file's name, the name alone; and with no room for
// that, the name with its middle left out.
QString elidedPath(const QString &path, const QFontMetrics &font, int width);

}  // namespace mdv
