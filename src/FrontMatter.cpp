#include "FrontMatter.h"

#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <optional>

namespace mdv {

namespace {

qsizetype indentOf(const QString &line) {
  qsizetype n = 0;
  while(n < line.size() && line[n] == u' ') ++n;
  return n;
}

bool isBlank(const QString &line) { return line.trimmed().isEmpty(); }

bool isComment(const QString &line) {
  return line.trimmed().startsWith(QLatin1Char('#'));
}

bool isListItem(const QString &line) {
  const QString t = line.trimmed();
  return t == QLatin1String("-") || t.startsWith(QLatin1String("- "));
}

// Length of the quoted string `s` opens with, quotes included; -1 if it is
// never closed.
qsizetype quotedLength(const QString &s) {
  const QChar quote = s.at(0);
  for(qsizetype i = 1; i < s.size(); ++i) {
    if(quote == u'"' && s[i] == u'\\') {
      ++i;
    } else if(s[i] == quote) {
      // A doubled single quote is an escaped one.
      if(quote == u'\'' && i + 1 < s.size() && s[i + 1] == quote) ++i;
      else return i + 1;
    }
  }
  return -1;
}

// The text inside a complete quoted string.
QString unquote(const QString &s) {
  QString inner = s.sliced(1, s.size() - 2);
  if(s.at(0) == u'\'')
    return inner.replace(QLatin1String("''"), QLatin1String("'"));
  QString out;
  for(qsizetype i = 0; i < inner.size(); ++i) {
    if(inner[i] != u'\\' || i + 1 >= inner.size()) {
      out.append(inner[i]);
      continue;
    }
    const QChar c = inner[++i];
    if(c == u'n') out.append(u'\n');
    else if(c == u't') out.append(u'\t');
    else if(c == u'"' || c == u'\\' || c == u'/') out.append(c);
    else out.append(u'\\').append(c);  // an escape we don't decode: as written
  }
  return out;
}

// Drop a trailing `# comment` from an unquoted value.
QString withoutComment(const QString &s) {
  static const QRegularExpression comment(QStringLiteral("(^|\\s)#.*$"));
  return QString(s).remove(comment).trimmed();
}

// A value that fits on one line and isn't a collection: plain or quoted text.
// Nothing for anything else.
std::optional<QString> scalar(const QString &source) {
  const QString s = source.trimmed();
  if(s.isEmpty()) return QString();
  if(s[0] == u'"' || s[0] == u'\'') {
    const qsizetype length = quotedLength(s);
    if(length < 0 || !withoutComment(s.sliced(length)).isEmpty()) return {};
    return unquote(s.first(length));
  }
  if(QStringLiteral("[{|>&*!").contains(s[0])) return {};
  return withoutComment(s);
}

// `[a, "b, c"]` → its items. Nothing if it is nested or malformed.
std::optional<QStringList> inlineList(const QString &source) {
  const QString s = source.trimmed();
  QStringList items;
  QString item;
  bool quoted = false;
  qsizetype i = 1;
  const auto finish = [&] {
    if(quoted || !item.trimmed().isEmpty())
      items << (quoted ? item : item.trimmed());
    item.clear();
    quoted = false;
  };
  for(; i < s.size(); ++i) {
    const QChar c = s[i];
    if(c == u']') break;
    if(c == u'[' || c == u'{' || c == u'}') return {};
    if(c == u',') {
      finish();
    } else if((c == u'"' || c == u'\'') && item.trimmed().isEmpty() &&
              !quoted) {
      const QString rest = s.sliced(i);
      const qsizetype length = quotedLength(rest);
      if(length < 0) return {};
      item = unquote(rest.first(length));
      quoted = true;
      i += length - 1;
    } else if(quoted) {
      if(!c.isSpace()) return {};
    } else if(c == u'#' && (item.isEmpty() || item.back().isSpace())) {
      return {};  // a comment inside the list
    } else {
      item.append(c);
    }
  }
  if(i >= s.size() || !withoutComment(s.sliced(i + 1)).isEmpty()) return {};
  finish();
  return items;
}

// The lines with their common indentation removed, as one string.
QString dedented(QStringList lines) {
  while(!lines.isEmpty() && isBlank(lines.last())) lines.removeLast();
  qsizetype indent = -1;
  for(const QString &line : std::as_const(lines)) {
    if(isBlank(line)) continue;
    indent = indent < 0 ? indentOf(line) : std::min(indent, indentOf(line));
  }
  for(QString &line : lines)
    line = line.sliced(std::min(std::max<qsizetype>(indent, 0), line.size()));
  return lines.join(QLatin1Char('\n'));
}

// How deep nested objects are read. Deeper ones are shown as written.
constexpr int kDeepest = 16;

// `key:` then a space or the end of the line. The key may be quoted.
const QRegularExpression &keyLine() {
  static const QRegularExpression re(QStringLiteral(
      "^(\"[^\"]+\"|'[^']+'|[^\\s\"'#\\[\\]{}&*!|>%@`,?-].*?)\\s*:"
      "(?:\\s+(.*))?$"));
  return re;
}

QString keyOf(const QRegularExpressionMatch &m) {
  QString key = m.captured(1);
  if(key[0] == u'"' || key[0] == u'\'') key = unquote(key);
  return key;
}

std::optional<QList<Property>> parseMapping(const QStringList &lines,
                                            int depth);

// `{a: 1, b: "x, y"}` → its properties. Nothing if anything in it is nested
// or malformed.
std::optional<QList<Property>> inlineMap(const QString &source) {
  const QString s = source.trimmed();
  QStringList parts(QString{});
  qsizetype i = 1;
  for(; i < s.size(); ++i) {
    const QChar c = s[i];
    if(c == u'}') break;
    if(c == u'[' || c == u'{' || c == u']') return {};
    if(c == u',') {
      parts << QString();
    } else if(c == u'"' || c == u'\'') {
      const qsizetype length = quotedLength(s.sliced(i));
      if(length < 0) return {};
      parts.last() += s.sliced(i, length);
      i += length - 1;
    } else {
      parts.last() += c;
    }
  }
  if(i >= s.size() || !withoutComment(s.sliced(i + 1)).isEmpty()) return {};
  QList<Property> out;
  for(const QString &part : std::as_const(parts)) {
    if(part.trimmed().isEmpty()) continue;
    const auto m = keyLine().match(part.trimmed());
    if(!m.hasMatch()) return {};
    const auto value = scalar(m.captured(2));
    if(!value) return {};
    out << Property{.key = keyOf(m), .value = *value};
  }
  return out;
}

// A list in which some item is an object: its items, each with no key. The
// lines are those below the list's key, with their own indentation.
std::optional<QList<Property>> listOfItems(const QStringList &below,
                                           int depth) {
  QList<QStringList> items;
  qsizetype indent = -1;
  for(const QString &line : below) {
    if(isBlank(line) || isComment(line)) {
      if(!items.isEmpty()) items.last() << QString();
      continue;
    }
    if(indent < 0) indent = indentOf(line);
    if(indentOf(line) == indent && isListItem(line)) {
      // What follows "- " lines up with the item's lines below it.
      items << QStringList(line.mid(indent + 2));
      continue;
    }
    if(items.isEmpty() || indentOf(line) < indent + 2) return {};
    items.last() << line.mid(indent + 2);
  }
  QList<Property> out;
  for(QStringList lines : std::as_const(items)) {
    while(!lines.isEmpty() && isBlank(lines.last())) lines.removeLast();
    const QString first = lines.value(0);
    if(lines.size() <= 1 && !keyLine().match(first).hasMatch()) {
      const auto value = scalar(first);
      if(!value || isListItem(first)) return {};
      out << Property{.value = *value};
      continue;
    }
    const auto children = parseMapping(lines, depth + 1);
    if(!children) return {};
    out << Property{.children = *children};
  }
  return out;
}

// Build the property from the text after the colon and the lines below it.
Property makeProperty(const QString &key, const QString &inlineValue,
                      const QStringList &below, int depth) {
  const bool hasBelow = std::ranges::any_of(below, [](const QString &line) {
    return !isBlank(line) && !isComment(line);
  });
  const auto asWritten = [&] {
    QString source = inlineValue.trimmed();
    const QString rest = dedented(below);
    if(!source.isEmpty() && !rest.isEmpty()) source.append(u'\n');
    return Property{.key = key, .value = source + rest, .raw = true};
  };

  // Multi-line text: `|` keeps its line breaks, `>` folds them into spaces.
  static const QRegularExpression blockText(
      QStringLiteral("^([|>])[+-]?\\s*(?:#.*)?$"));
  if(const auto m = blockText.match(inlineValue.trimmed()); m.hasMatch()) {
    QString text = dedented(below);
    if(m.captured(1) == QLatin1String(">")) {
      static const QRegularExpression fold(
          QStringLiteral("(?<!\\n)\\n(?!\\n)"));
      text.replace(fold, QStringLiteral(" "));
    }
    return {.key = key, .value = text};
  }

  if(inlineValue.trimmed().startsWith(QLatin1Char('{'))) {
    const QString all =
        (QStringList(inlineValue) + below).join(QLatin1Char(' '));
    if(const auto children = inlineMap(all); children && depth < kDeepest)
      return {.key = key, .children = *children};
    return asWritten();
  }

  if(inlineValue.trimmed().startsWith(QLatin1Char('['))) {
    const QString all =
        (QStringList(inlineValue) + below).join(QLatin1Char(' '));
    if(const auto items = inlineList(all))
      return {.key = key, .value = items->join(QStringLiteral(", "))};
    return asWritten();
  }

  if(!hasBelow) {
    if(const auto value = scalar(inlineValue))
      return {.key = key, .value = *value};
    return asWritten();
  }

  if(!withoutComment(inlineValue).isEmpty() || depth >= kDeepest)
    return asWritten();

  const auto firstBelow = std::ranges::find_if(below, [](const QString &line) {
    return !isBlank(line) && !isComment(line);
  });
  if(!isListItem(*firstBelow)) {
    // A nested object: its keys, read the same way as these.
    const auto children =
        parseMapping(dedented(below).split(QLatin1Char('\n')), depth + 1);
    if(!children || children->isEmpty()) return asWritten();
    return {.key = key, .children = *children};
  }

  // A plain list, one `- item` per line.
  const auto plainList = [&]() -> std::optional<QStringList> {
    static const QRegularExpression nestedKey(QStringLiteral(":(\\s|$)"));
    QStringList items;
    qsizetype indent = -1;
    for(const QString &line : below) {
      if(isBlank(line) || isComment(line)) continue;
      if(indent < 0) indent = indentOf(line);
      if(!isListItem(line) || indentOf(line) != indent) return {};
      const QString item = line.trimmed().sliced(1).trimmed();
      const auto value = scalar(item);
      const bool quoted = item.startsWith(QLatin1Char('"')) ||
                          item.startsWith(QLatin1Char('\''));
      if(!value || isListItem(item) || (!quoted && item.contains(nestedKey)))
        return {};
      if(!value->isEmpty()) items << *value;
    }
    return items;
  };
  if(const auto items = plainList())
    return {.key = key, .value = items->join(QStringLiteral(", "))};
  // Some item is an object.
  if(const auto items = listOfItems(below, depth))
    return {.key = key, .children = *items, .list = true};
  return asWritten();
}

// Keys at the margin of <lines>, each with what belongs to it below. Nothing if
// a line can't be read so.
std::optional<QList<Property>> parseMapping(const QStringList &lines,
                                            int depth) {
  QList<Property> out;
  bool haveKey = false;
  QString key;
  QString inlineValue;
  QStringList below;
  const auto finish = [&] {
    if(haveKey) out << makeProperty(key, inlineValue, below, depth);
    below.clear();
  };

  for(const QString &line : lines) {
    // Below a key, an indented line carries on its value. At the margin only a
    // list can, under a key with no value of its own (an &anchor or !tag only
    // labels the list), and the closing bracket of an inline collection.
    static const QRegularExpression noValue(
        QStringLiteral("^(?:[&!]\\S*(?:\\s+|$))*$"));
    const QString own = withoutComment(inlineValue);
    const bool continues =
        isBlank(line) || line.at(0).isSpace() ||
        (isListItem(line) && noValue.match(own).hasMatch()) ||
        (line.startsWith(u']') && own.startsWith(u'[')) ||
        (line.startsWith(u'}') && own.startsWith(u'{'));
    if(continues) {
      if(!haveKey && !isBlank(line)) return {};
      below << line;
      continue;
    }
    if(isComment(line)) continue;
    const auto m = keyLine().match(line);
    if(!m.hasMatch()) return {};
    finish();
    key = keyOf(m);
    inlineValue = m.captured(2);
    haveKey = true;
  }
  finish();
  return out;
}

}  // namespace

FrontMatter parseFrontMatter(const QString &text) {
  // Walk the lines in place: most documents have no front matter, and they
  // are turned away at their first line.
  qsizetype pos = text.startsWith(QChar(0xFEFF)) ? 1 : 0;
  const auto nextLine = [&]() -> std::optional<QString> {
    if(pos >= text.size()) return {};
    qsizetype end = text.indexOf(u'\n', pos);
    if(end < 0) end = text.size();
    QString line = text.sliced(pos, end - pos);
    pos = std::min(end + 1, text.size());
    while(!line.isEmpty() && line.back().isSpace()) line.chop(1);
    return line;
  };

  const QLatin1String fence("---");
  if(nextLine() != fence) return {};

  QStringList lines;
  bool first = true;
  while(const auto line = nextLine()) {
    if(first && isBlank(*line)) return {};
    first = false;
    if(*line == fence || *line == QLatin1String("...")) {
      const auto properties = parseMapping(lines, 0);
      if(!properties) return {};
      FrontMatter result;
      result.properties = *properties;
      if(!result.properties.isEmpty()) result.bodyStart = pos;
      return result;
    }
    lines << *line;
  }
  return {};  // never closed
}

}  // namespace mdv
