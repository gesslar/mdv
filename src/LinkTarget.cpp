#include "LinkTarget.h"

#include "FilePath.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QStringList>
#include <QStringView>

#include <algorithm>
#include <array>

namespace mdv {

namespace {

constexpr QChar kDots = u'\u2026';

// The scripts a label is written in, leaving out what every script shares
// (digits, the hyphen) and marks that take the script of their letter.
QSet<QChar::Script> scriptsOf(QStringView label) {
  QSet<QChar::Script> scripts;
  for(const auto all = label.toUcs4(); const char32_t c : all) {
    const QChar::Script script = QChar::script(c);
    if(script != QChar::Script_Common && script != QChar::Script_Inherited)
      scripts.insert(script);
  }
  return scripts;
}

bool isAscii(QStringView text) {
  return std::ranges::all_of(text, [](QChar c) {
    return c.unicode() < 0x80;
  });
}

// The mixes that are one way of writing: Japanese, Korean and Chinese, each
// with Latin letters or without.
bool writtenTogether(QSet<QChar::Script> scripts) {
  static const std::array<QSet<QChar::Script>, 3> together = {{
      {QChar::Script_Latin, QChar::Script_Han, QChar::Script_Hiragana,
       QChar::Script_Katakana},
      {QChar::Script_Latin, QChar::Script_Han, QChar::Script_Hangul},
      {QChar::Script_Latin, QChar::Script_Han, QChar::Script_Bopomofo},
  }};
  return std::ranges::any_of(together, [&](const QSet<QChar::Script> &all) {
    return all.contains(scripts);
  });
}

// Endings under which a name wholly in Cyrillic, or in Greek, is at home.
// Under any other, "аррӏе.com" is more likely to be passing for "apple.com".
bool atHome(QChar::Script script, const QString &ending) {
  if(!isAscii(ending)) return scriptsOf(ending) == QSet{script};
  static const QSet<QString> cyrillic = {
      QStringLiteral("ru"), QStringLiteral("su"), QStringLiteral("ua"),
      QStringLiteral("by"), QStringLiteral("bg"), QStringLiteral("kz"),
      QStringLiteral("kg"), QStringLiteral("rs"), QStringLiteral("mk"),
      QStringLiteral("mn"), QStringLiteral("tj"), QStringLiteral("uz"),
      QStringLiteral("eu")};
  static const QSet<QString> greek = {
      QStringLiteral("gr"), QStringLiteral("cy"), QStringLiteral("eu")};
  return (script == QChar::Script_Cyrillic ? cyrillic : greek)
      .contains(ending.toLower());
}

// A character that a reader can't see, or that changes the order the ones
// beside it are shown in, or a space that isn't the plain one.
bool isHidden(char32_t c) {
  switch(QChar::category(c)) {
  case QChar::Other_Control:
  case QChar::Other_Format:
  case QChar::Other_Surrogate:
  case QChar::Other_PrivateUse:
  case QChar::Other_NotAssigned:
  case QChar::Separator_Line:
  case QChar::Separator_Paragraph:
    return true;
  case QChar::Separator_Space:
    return c != U' ';
  default:
    return false;
  }
}

// <text> with each hidden character written as its percent-encoding.
QString withNothingHidden(const QString &text) {
  QString out;
  out.reserve(text.size());
  for(const auto all = text.toUcs4(); const char32_t c : all) {
    const QString one = QString::fromUcs4(&c, 1);
    out +=
        isHidden(c) ? QString::fromLatin1(QUrl::toPercentEncoding(one)) : one;
  }
  return out;
}

// "https://example.com:8080" — the part that is never shortened. Empty for
// an address with no host, such as "mailto:someone@example.com".
QString schemeAndHost(const QUrl &url) {
  if(url.host().isEmpty()) return {};
  // A numbered address of the long kind has colons of its own, and is in
  // brackets so that the port's can be told from them.
  const QString host = url.host();
  QString out = url.scheme() + QStringLiteral("://") +
                (host.contains(QLatin1Char(':'))
                     ? QLatin1Char('[') + host + QLatin1Char(']')
                     : shownHost(host));
  if(url.port() >= 0) out += QLatin1Char(':') + QString::number(url.port());
  return out;
}

// What follows the path: "?query" and "#fragment", each if there is one.
QString queryAndFragment(const QUrl &url) {
  QString out;
  if(url.hasQuery()) out += QLatin1Char('?') + url.query(QUrl::PrettyDecoded);
  if(url.hasFragment())
    out += QLatin1Char('#') + url.fragment(QUrl::PrettyDecoded);
  return withNothingHidden(out);
}

}  // namespace

LinkTarget linkTarget(const QUrl &url, const QString &documentPath) {
  const QString scheme = url.scheme();
  if(scheme == QLatin1String("mdv"))
    return {.kind = LinkTarget::Kind::Internal, .url = url};

#ifdef Q_OS_WIN
  // A plain Windows path in a link — [notes](C:/docs/notes.md) — parses as a
  // URL whose "scheme" is the drive letter. No real URL scheme is one letter
  // long, so treat that as the local file it is instead of handing "c:" to
  // the system as an unknown protocol.
  if(scheme.size() == 1 && scheme.at(0).isLetter())
    return {.kind = LinkTarget::Kind::File,
            .place = url.fragment(),
            .path = QDir::cleanPath(scheme.toUpper() + QLatin1Char(':') +
                                    url.path())};
#endif

  // Any scheme but file (http, https, mailto, …) is the system's to open.
  if(!scheme.isEmpty() && scheme != QLatin1String("file"))
    return {.kind = LinkTarget::Kind::Outside, .url = url};

  if(url.path().isEmpty() && url.hasFragment())
    return {.kind = LinkTarget::Kind::Place, .place = url.fragment()};

  // A file, from the folder of this document if it doesn't say where from.
  // Any #fragment is the place in it to open it at.
  // "file://localhost/…" is this machine, by its own name for itself.
  const bool here =
      url.host().compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0;
  QString rawPath =
      scheme == QLatin1String("file") && !here ? url.toLocalFile() : url.path();
  // "//server/share/a.md" reads as an address with a host and no scheme.
  // It is the path it looks like.
  if(scheme.isEmpty() && !url.host().isEmpty() && !here)
    rawPath = QStringLiteral("//") + url.host() + url.path();
  if(rawPath.isEmpty()) return {};
  // A share is written with slashes either way. Markdown hands a backslash
  // on as "%5C", which is a backslash again by here.
  // One of each is a share to Windows as well.
  if(!mdv::machineOf(rawPath).isEmpty())
    rawPath.replace(QLatin1Char('\\'), QLatin1Char('/'));
  // The document's folder. Of a document on a share, by its slashes: asked
  // for the folder, Qt off Windows makes one slash of the two at its start.
  const QString base =
      documentPath.startsWith(QLatin1String("//"))
          ? documentPath.left(documentPath.lastIndexOf(QLatin1Char('/')))
          : QFileInfo(documentPath).absolutePath();
  QString path = QDir::isAbsolutePath(rawPath)
                     ? rawPath
                     : base + QLatin1Char('/') + rawPath;
  // Cleaned after its first slash: off Windows, cleaning makes one slash of
  // the two that a share starts with.
  const bool share = path.startsWith(QLatin1String("//"));
  path = QDir::cleanPath(share ? path.mid(1) : path);
  if(share && !path.startsWith(QLatin1String("//")))
    path.prepend(QLatin1Char('/'));
  return {.kind = LinkTarget::Kind::File,
          .place = url.fragment(),
          .path = path,
          .machine = machineOf(path)};
}

QString shownHost(const QString &host) {
  const QByteArray encoded = QUrl::toAce(host, QUrl::IgnoreIDNWhitelist);
  // Not a name that can be encoded: as it came, with nothing hidden in it.
  if(encoded.isEmpty()) return withNothingHidden(host);
  QString plain = QString::fromLatin1(encoded);
  QString written = QUrl::fromAce(encoded, QUrl::IgnoreIDNWhitelist);
  const QStringList labels =
      written.split(QLatin1Char('.'), Qt::SkipEmptyParts);
  if(labels.isEmpty()) return plain;
  const QString &ending = labels.last();
  for(const QString &label : labels) {
    if(isAscii(label)) continue;
    const QSet<QChar::Script> scripts = scriptsOf(label);
    if(scripts.size() > 1 && !writtenTogether(scripts)) return plain;
    if(scripts.size() == 1) {
      const QChar::Script script = *scripts.constBegin();
      if((script == QChar::Script_Cyrillic || script == QChar::Script_Greek) &&
         !atHome(script, ending))
        return plain;
    }
    if(withNothingHidden(label) != label) return plain;
  }
  return written;
}

QString shownAddress(const QUrl &url) {
  const QString start = schemeAndHost(url);
  if(start.isEmpty())
    return withNothingHidden(
        url.toDisplayString(QUrl::RemoveUserInfo | QUrl::PrettyDecoded));
  return start + withNothingHidden(url.path(QUrl::PrettyDecoded)) +
         queryAndFragment(url);
}

QString elidedAddress(const QUrl &url, const QFontMetrics &font, int width) {
  QString whole = shownAddress(url);
  if(font.horizontalAdvance(whole) <= width) return whole;
  const QString start = schemeAndHost(url);
  // No host to keep whole: all of it is one name, and loses its middle.
  if(start.isEmpty()) return font.elidedText(whole, Qt::ElideMiddle, width);

  const QString path = withNothingHidden(url.path(QUrl::PrettyDecoded));
  const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
  const QString after =
      (path.size() > 1 && path.endsWith(QLatin1Char('/')) ? QStringLiteral("/")
                                                          : QString()) +
      queryAndFragment(url);
  const QString skipped = start + QLatin1Char('/') + kDots + QLatin1Char('/');
  // The most folders that fit, counted from the end of the path.
  for(qsizetype from = 1; from < parts.size(); ++from) {
    const QString shorter =
        skipped + parts.mid(from).join(QLatin1Char('/')) + after;
    if(font.horizontalAdvance(shorter) <= width) return shorter;
  }
  // The last name alone, with as much of it as there is room for.
  const QString lead = parts.size() > 1 ? skipped : start + QLatin1Char('/');
  const QString last = (parts.isEmpty() ? QString() : parts.last()) + after;
  const int room = width - font.horizontalAdvance(lead);
  if(room < font.horizontalAdvance(kDots))
    return start + QLatin1Char('/') + kDots;
  return lead + font.elidedText(last, Qt::ElideMiddle, room);
}

}  // namespace mdv
