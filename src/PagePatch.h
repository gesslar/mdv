#pragma once

#include <functional>
#include <memory>

#include <QString>

class QTextDocument;

// Bring a page up to date by changing only the part of it that differs, which
// is far quicker than drawing it all again when little has changed.

namespace mdv {

// `page` shows the HTML `from`; make it show `to`. `import` turns a piece of
// HTML into a document of its own, set up the way `page` was.
//
// The result is the page that importing the whole of `to` would give. False if
// that can't be had this way, or can't be told: `page` may have been changed by
// then, and has to be made afresh.
bool patchPage(
    QTextDocument *page, const QString &from, const QString &to,
    const std::function<std::unique_ptr<QTextDocument>(const QString &)>
        &import);

}  // namespace mdv
