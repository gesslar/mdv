#pragma once

#include <QString>

#include "FilePath.h"

class QTextDocument;

namespace mdv {

// Have `page` leave out the images that name another machine (see
// namesAnotherMachine() in FilePath.h): no room is made for them and nothing
// is drawn. Qt's own image code looks for a file before and after it asks the
// text browser for one, so refusing there is not enough; this takes its place
// for the images that are refused, and hands it all the others.
void refuseRemoteImages(QTextDocument *page);

}  // namespace mdv
