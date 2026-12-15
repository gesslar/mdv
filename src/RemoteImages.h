#pragma once

#include <QString>

class QTextDocument;

namespace mdv {

// Whether an image's source names another machine: an address with a host in
// it, or a path that starts with two slashes or backslashes, which on Windows
// is a share on the network. Just showing such an image makes Windows connect
// to that machine and offer it the user's sign-in, so a document could report
// being opened to whoever wrote it. mdv shows the images on this computer and
// nothing else.
bool namesAnotherMachine(const QString &source);

// Have `page` leave those images out: no room is made for them and nothing is
// drawn. Qt's own image code looks for a file before and after it asks the
// text browser for one, so refusing there is not enough; this takes its place
// for the images that are refused, and hands it all the others.
void refuseRemoteImages(QTextDocument *page);

}  // namespace mdv
