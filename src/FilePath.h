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

// A file as it is named to mdv from outside, on the command line: its path,
// and the place in it to open it at, if one is named after a "#".
struct FileAndPlace {
  QString path;
  QString place;  // "" for the top
};

// <argument> told apart into a file and a place in it: "notes.md#intro" is
// the file notes.md and the place "intro".
//
// A file's own name may have a "#" in it, so what is on the disk decides.
// An argument that names a file as it stands is that file. Otherwise it is
// cut at each "#" in turn, from the last one back, until what is before the
// cut is a file; the place is what follows that cut, up to the next "#".
// With no file to be found that way, it is all path, and opening it says
// what is wrong with it.
FileAndPlace fileAndPlace(const QString &argument);

// What stays whole when a path is shortened.
enum class Keep {
  Name,         // the file's name
  ShareAndName  // and, of a path on another machine, the machine and share
};

// <path> shortened to fit <width> pixels in <font>, a folder at a time from
// the front, so that what is left is whole names and the file's own name is
// there for as long as it fits: "…/Guides/Install Signal.md". With no room
// for even "…/" and the file's name, the name alone; and with no room for
// that, the name with its middle left out.
//
// With Keep::ShareAndName a path on another machine keeps the start that
// says which, however little room there is, as an address keeps its host:
// "\\server\share\…\Install Signal.md".
QString elidedPath(const QString &path, const QFontMetrics &font, int width,
                   Keep keep = Keep::Name);

// Whether a file's or an image's source, as a document writes it, names
// another machine: an address with a host in it, or a path that starts with
// two slashes or backslashes, which on Windows is a share on the network.
// Just reading such a file makes Windows connect to that machine and offer
// it the user's sign-in, so a document could report being opened to whoever
// wrote it.
bool namesAnotherMachine(const QString &source);

// The machine a path is on: "server" of "//server/share/a.md" and of
// "\\server\share\a.md". Empty for a path on this one.
QString machineOf(const QString &path);

// Where a path starts: "//server/share" of "//server/share/a/b.md", "C:" of
// "C:/a/b.md", and nothing of "/a/b.md". With the slashes it was given.
QString rootOf(const QString &path);

}  // namespace mdv
