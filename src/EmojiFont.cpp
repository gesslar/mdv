#include "EmojiFont.h"

#include <QFontDatabase>
#include <QStringList>

QString EmojiFont::family() {
  static const QString family = [] {
    const int id = QFontDatabase::addApplicationFont(
        QStringLiteral(":/fonts/twemoji.ttf"));
    if(id < 0) return QString();
    return QFontDatabase::applicationFontFamilies(id).value(0);
  }();
  return family;
}

void EmojiFont::install() {
  if(!family().isEmpty())
    QFontDatabase::setApplicationEmojiFontFamilies({family()});
}
