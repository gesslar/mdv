#pragma once

#include <QFontMetrics>
#include <QString>
#include <QUrl>

namespace mdv {

// Where a link in a document goes: what a click on it does, and what its
// tooltip says before the click. Both ask here, so that one can't say a
// thing the other doesn't do.
struct LinkTarget {
  enum class Kind {
    None,      // nowhere: nothing to open
    Internal,  // one of mdv's own controls in the page ("mdv:…")
    Outside,   // handed to the system: a web address, mailto:, …
    Place,     // a place on this page ("#name")
    File,      // a file, opened in mdv
  };
  Kind kind = Kind::None;
  QUrl url;  // Outside and Internal: the link
  // Place: the name of the place. File: the place in it that the link
  // names, if it names one ("intro" of "notes.md#intro").
  QString place;
  QString path;  // File: absolute, with "." and ".." worked out
  // File: the machine it is on, when that isn't this one ("server" of
  // "//server/share/a.md"). Reading it means calling on that machine.
  QString machine;
};

// <url>, as a link in the document at <documentPath>.
LinkTarget linkTarget(const QUrl &url, const QString &documentPath);

// <host> as a reader can check it. A name with letters that aren't ASCII is
// shown in those letters only when that isn't a way to pass for another
// name: every part of it in one script (or the mixes Japanese, Korean and
// Chinese are written in), and for Cyrillic and Greek, whose letters can
// spell a Latin word, under an ending that belongs to them. Otherwise it is
// the encoded form, "xn--…", which looks like nothing else.
QString shownHost(const QString &host);

// <url> in full, for reading: the host as shownHost() has it, no user name
// before it ("https://bank.example@elsewhere.example/" goes to
// elsewhere.example), and no character that can't be seen or that reorders
// the ones beside it.
QString shownAddress(const QUrl &url);

// shownAddress() made to fit <width> pixels in <font>. The scheme and the
// host are never shortened, whatever the width: they are what says where a
// link goes. Folders go from the front of the path, whole, and then the
// last name loses its middle: "https://example.com/…/guide/install.html".
QString elidedAddress(const QUrl &url, const QFontMetrics &font, int width);

}  // namespace mdv
