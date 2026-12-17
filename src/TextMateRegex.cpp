#include "TextMateRegex.h"

#include <utility>

#include <QChar>
#include <QHash>
#include <QLatin1String>
#include <QList>
#include <QRegularExpressionMatch>
#include <QStringList>
#include <QStringView>

namespace {

// Never matches. Stands in for a \A or \G that can't be true here.
const QLatin1String kNever("(?!)");

// Any one character, a newline included.
const QLatin1String kAny("[\\s\\S]");

// What a \p{...} name stands for inside a character class, for the names
// PCRE2 doesn't know. Empty for the rest (\p{L}, \p{Lu}), which it does.
QString property(const QString &name) {
  static const QHash<QString, QString> names = {
      {QStringLiteral("alpha"), QStringLiteral("[:alpha:]")},
      {QStringLiteral("alnum"), QStringLiteral("[:alnum:]")},
      {QStringLiteral("blank"), QStringLiteral("[:blank:]")},
      {QStringLiteral("cntrl"), QStringLiteral("[:cntrl:]")},
      {QStringLiteral("digit"), QStringLiteral("[:digit:]")},
      {QStringLiteral("graph"), QStringLiteral("[:graph:]")},
      {QStringLiteral("lower"), QStringLiteral("[:lower:]")},
      {QStringLiteral("print"), QStringLiteral("[:print:]")},
      {QStringLiteral("punct"), QStringLiteral("[:punct:]")},
      {QStringLiteral("space"), QStringLiteral("[:space:]")},
      {QStringLiteral("upper"), QStringLiteral("[:upper:]")},
      {QStringLiteral("word"), QStringLiteral("[:word:]")},
      {QStringLiteral("xdigit"), QStringLiteral("[:xdigit:]")},
      {QStringLiteral("letter"), QStringLiteral("\\p{L}")},
      {QStringLiteral("number"), QStringLiteral("\\p{N}")},
      {QStringLiteral("punctuation"), QStringLiteral("\\p{P}")},
      {QStringLiteral("symbol"), QStringLiteral("\\p{S}")},
      {QStringLiteral("surrogate"), QStringLiteral("\\p{Cs}")},
  };
  return names.value(name.toLower());
}

class Translator {
public:
  Translator(QStringView source, bool allowA, bool allowG)
      : m_in(source), m_allowA(allowA), m_allowG(allowG) {}

  // Returns an expression that won't compile if there is something in the
  // source with no equivalent.
  QString run() {
    translate();
    // A reference to a repeated name has to list every group that has it, and
    // they are only all known by the end.
    bool repeated = false;
    for(const QStringList &groups : std::as_const(m_groups))
      repeated = repeated || groups.size() > 1;
    if(repeated) {
      m_known = std::exchange(m_groups, {});
      m_out.clear();
      m_pos = 0;
      m_groupCount = 0;
      translate();
    }
    return m_failed ? QStringLiteral("(") : m_out;
  }

  bool usesA() const { return m_usesA; }
  bool usesG() const { return m_usesG; }

private:
  void translate() {
    QList<Group> groups{Group{}};
    while(m_pos < m_in.size()) {
      const QChar c = m_in[m_pos];
      if(c == u'\\') {
        escape();
      } else if(c == u'[') {
        m_out += characterClass();
      } else if(c == u'#' && groups.last().extended) {
        // A comment. Copied whole, so nothing in it is taken for syntax.
        while(m_pos < m_in.size() && m_in[m_pos] != u'\n')
          m_out += m_in[m_pos++];
      } else if(c == u'(') {
        groups.append(groups.last());
        openGroup(groups);
      } else if(c == u')') {
        m_out += groups.last().close;
        if(groups.size() > 1) groups.removeLast();
        ++m_pos;
      } else if(c == u'{') {
        repeat();
      } else {
        m_out += c;
        ++m_pos;
      }
    }
  }

  struct Group {
    bool extended = false;  // whether "(?x)" is on
    QString close = QStringLiteral(")");
  };

  QRegularExpressionMatch matchHere(const QRegularExpression &re) const {
    return re.matchView(m_in, m_pos, QRegularExpression::NormalMatch,
                        QRegularExpression::AnchorAtOffsetMatchOption);
  }

  static QString groupName(QString name) { return name.replace(u'-', u'_'); }

  // "{2,5}", if that is what comes next.
  void repeat() {
    static const QRegularExpression range(QStringLiteral(R"(\{(\d*),(\d*)\})"));
    const auto m = matchHere(range);
    const QString low = m.captured(1);
    const QString high = m.captured(2);
    if(!m.hasMatch() || (low.isEmpty() && high.isEmpty())) {
      m_out += m_in[m_pos++];
      return;
    }
    m_pos += m.capturedLength();
    if(low.isEmpty()) {
      // "Up to", which is plain text to older PCRE2.
      m_out += QStringLiteral("{0,%1}").arg(high);
    } else if(!high.isEmpty() && low.toInt() > high.toInt()) {
      // Back to front: Oniguruma's way of writing a possessive range.
      m_out += QStringLiteral("{%1,%2}+").arg(high, low);
    } else {
      m_out += m.captured(0);
    }
  }

  // "(", and the options after it if it is "(?imx-imx)" or "(?imx-imx:".
  // Oniguruma's m ("dot matches newline") is PCRE2's s.
  void openGroup(QList<Group> &groups) {
    groups.last().close = QStringLiteral(")");
    if(m_in.sliced(m_pos).startsWith(u"(?~")) {
      // "Anything that doesn't contain": step ahead for as long as it isn't
      // what comes next.
      m_out += QLatin1String("(?:(?!");
      groups.last().close = QStringLiteral(")%1)*").arg(kAny);
      m_pos += 3;
      return;
    }
    static const QRegularExpression namedGroup(
        QStringLiteral(R"(\(\?(?:<([\w-]+)>|'([\w-]+)'))"));
    if(const auto m = matchHere(namedGroup); m.hasMatch()) {
      // Oniguruma lets groups share a name, and lets a name hold a "-". Rules
      // refer to captures by number, so a repeated name can just go.
      const QString name = groupName(m.captured(1) + m.captured(2));
      QStringList &sameName = m_groups[name];
      if(sameName.isEmpty()) m_out += u"(?<" + name + u'>';
      else m_out += u'(';
      sameName << QString::number(++m_groupCount);
      m_pos += m.capturedLength();
      return;
    }
    const QStringView next = m_in.sliced(m_pos + 1);
    if(!next.startsWith(u'?') && !next.startsWith(u'*')) ++m_groupCount;
    qsizetype end = m_pos + 2;
    while(end < m_in.size() && QStringView(u"imx-").contains(m_in[end])) ++end;
    const bool options = m_in.sliced(m_pos).startsWith(u"(?") &&
                         end > m_pos + 2 && end < m_in.size() &&
                         (m_in[end] == u')' || m_in[end] == u':');
    if(!options) {
      m_out += m_in[m_pos++];
      return;
    }
    bool on = true;
    bool extended = groups.last().extended;
    for(qsizetype i = m_pos; i <= end; ++i) {
      const QChar c = m_in[i];
      if(c == u'-') on = false;
      if(c == u'x') extended = on;
      m_out += c == u'm' ? QChar(u's') : c;
    }
    // "(?x)" closes at once and applies to the rest of the group it is in.
    if(m_in[end] == u')') groups.removeLast();
    groups.last().extended = extended;
    m_pos = end + 1;
  }

  // A backslash and what belongs to it, outside a class.
  void escape() {
    const qsizetype start = m_pos;
    const QChar c = m_pos + 1 < m_in.size() ? m_in[m_pos + 1] : QChar();
    if(c == u'A' || c == u'G') {
      const bool isA = c == u'A';
      (isA ? m_usesA : m_usesG) = true;
      const bool allowed = isA ? m_allowA : m_allowG;
      if(allowed) m_out += m_in.sliced(start, 2);
      else m_out += kNever;
      m_pos += 2;
      return;
    }
    // \g<name> and \k<name>: the group again, and what it matched. A number
    // there can be relative (-1), so only names are changed.
    static const QRegularExpression reference(QStringLiteral(
        R"(\\([gk])(?:<([A-Za-z_][\w-]*)>|'([A-Za-z_][\w-]*)'))"));
    if(const auto m = matchHere(reference); m.hasMatch()) {
      const QString kind = m.captured(1);
      const QString name = groupName(m.captured(2) + m.captured(3));
      const QStringList sameName = m_known.value(name);
      if(kind == u'k' && sameName.size() > 1) {
        // What any of them matched, the last one first, as Oniguruma does. One
        // that took no part in the match fails, which moves on to the next.
        QStringList any;
        for(const QString &number : sameName)
          any.prepend(u"\\g{" + number + u'}');
        m_out += u"(?:" + any.join(u'|') + u')';
      } else {
        m_out += u'\\' + kind + u'<' + name + u'>';
      }
      m_pos += m.capturedLength();
      return;
    }
    const QString members = classEscape();
    // Some are only meaningful as a member of a class, so make it one.
    const bool bare = members.startsWith(u'\\') && members.count(u'\\') == 1;
    if(bare || members.size() == 1) m_out += members;
    else m_out += u'[' + members + u']';
  }

  // The same inside a class: the members it stands for.
  QString classEscape() {
    if(m_pos + 1 >= m_in.size()) {
      m_failed = true;
      m_pos = m_in.size();
      return {};
    }
    const qsizetype start = m_pos;
    const QChar c = m_in[m_pos + 1];
    m_pos += 2;
    // The {...} after \x or \p.
    const auto braces = [this] {
      const qsizetype close = m_in.indexOf(u'}', m_pos);
      if(close < 0 || m_in[m_pos] != u'{') return QString();
      const QString inner =
          m_in.sliced(m_pos + 1, close - m_pos - 1).toString();
      m_pos = close + 1;
      return inner;
    };
    switch(c.unicode()) {
    case u'h':  // a hex digit; to PCRE2 it is horizontal space
      return QStringLiteral("0-9A-Fa-f");
    case u'H':
      return QStringLiteral("\\x{0}-/:-@G-`g-\\x{10FFFF}");
    case u'u': {  // \u00e9
      const QString digits = m_in.mid(m_pos, 4).toString();
      m_pos += digits.size();
      return QStringLiteral("\\x{%1}").arg(digits);
    }
    case u'x': {  // \x{2028 2029} is two characters
      const QString codes = braces();
      if(!codes.contains(u' ')) break;
      QString members;
      for(const auto all = codes.split(u' ', Qt::SkipEmptyParts);
          const QString &code : all)
        members += QStringLiteral("\\x{%1}").arg(code);
      return members;
    }
    case u'p': {
      const QString name = braces();
      QString members = property(name.startsWith(u'^') ? name.mid(1) : name);
      if(members.isEmpty()) break;
      if(!name.startsWith(u'^')) return members;
      if(members.startsWith(u'\\')) return u"\\P" + members.mid(2);
      return u"[:^" + members.mid(2);
    }
    case u'i':
    case u'j':
    case u'm':
    case u'q':  // no meaning, so the letter itself; an error to PCRE2
      return c;
    default:
      break;
    }
    return m_in.sliced(start, m_pos - start).toString();
  }

  // "[...]", as an expression for one character.
  //
  // Oniguruma allows classes inside a class, and "&&" between sets that must
  // all hold. PCRE2 has neither, so those become alternatives and lookaheads.
  QString characterClass() {
    ++m_pos;  // the "["
    const bool negated = m_pos < m_in.size() && m_in[m_pos] == u'^';
    if(negated) ++m_pos;

    QString members;     // what goes between plain brackets
    QStringList others;  // classes in this one that can't be written there
    QStringList all;     // the sets before each "&&"
    const auto set = [&] {
      QStringList parts = others;
      if(!members.isEmpty()) parts.prepend(u'[' + members + u']');
      if(parts.isEmpty()) m_failed = true;
      return parts.size() == 1 ? parts.first()
                               : u"(?:" + parts.join(u'|') + u')';
    };

    // A "]" straight after the opening is a plain character.
    if(m_pos < m_in.size() && m_in[m_pos] == u']') {
      members += QLatin1String("\\]");
      ++m_pos;
    }
    // A "-" here can't be a range: nothing, or a whole set, is before it.
    bool noRange = true;
    while(m_pos < m_in.size()) {
      const QChar c = m_in[m_pos];
      const QStringView rest = m_in.sliced(m_pos);
      if(c == u'\\') {
        const QString escaped = classEscape();
        members += escaped;
        static const QRegularExpression wholeSet(
            QStringLiteral(R"(^\\[dDwWsSpP]|^\[:|^0-9A)"));
        noRange = escaped.contains(wholeSet);
      } else if(rest.startsWith(u"[:") && rest.indexOf(u":]") > 0) {
        const qsizetype length = rest.indexOf(u":]") + 2;
        members += rest.first(length);
        m_pos += length;
        noRange = true;
      } else if(c == u'[') {
        const QString inner = characterClass();
        // A plain class only adds to this one, so it can be merged in.
        const bool plain = inner.startsWith(u'[') && !inner.startsWith(u"[^");
        if(plain) members += inner.sliced(1, inner.size() - 2);
        else others << inner;
        noRange = true;
      } else if(rest.startsWith(u"&&")) {
        all << set();
        members.clear();
        others.clear();
        m_pos += 2;
        noRange = true;
      } else if(c == u']') {
        ++m_pos;
        if(all.isEmpty() && others.isEmpty() && !members.isEmpty())
          return (negated ? u"[^" : u"[") + members + u']';
        QString one = set();
        for(const QString &also : std::as_const(all))
          one.prepend(u"(?=" + also + u')');
        return negated ? u"(?:(?!" + one + u')' + kAny + u')'
                       : u"(?:" + one + u')';
      } else {
        if(c == u'-' && noRange) members += u'\\';
        members += c;
        ++m_pos;
        noRange = false;
      }
    }
    m_failed = true;  // never closed
    return {};
  }

  QStringView m_in;
  QString m_out;
  qsizetype m_pos = 0;
  int m_groupCount = 0;
  // The numbers of the groups with each name: so far, and (once there has been
  // a first time through) in all.
  QHash<QString, QStringList> m_groups;
  QHash<QString, QStringList> m_known;
  bool m_allowA;
  bool m_allowG;
  bool m_usesA = false;
  bool m_usesG = false;
  bool m_failed = false;
};

}  // namespace

TextMateRegex::TextMateRegex(const QString &source) : m_source(source) {
  Translator t(source, true, true);
  t.run();
  m_usesA = t.usesA();
  m_usesG = t.usesG();
}

bool TextMateRegex::isValid() const { return expression(true, true).isValid(); }

const QRegularExpression &TextMateRegex::expression(bool atFirstLine,
                                                    bool atAnchor) const {
  // Where the source doesn't ask, there is only one version to keep.
  const bool a = atFirstLine || !m_usesA;
  const bool g = atAnchor || !m_usesG;
  const std::size_t i = (a ? 2U : 0U) + (g ? 1U : 0U);
  if(!m_ready.at(i)) {
    const QString pattern = Translator(m_source, a, g).run();
    m_compiled.at(i) = QRegularExpression(
        pattern, QRegularExpression::UseUnicodePropertiesOption);
    m_ready.at(i) = true;
  }
  return m_compiled.at(i);
}

QString TextMateRegex::translated(const QString &source) {
  return Translator(source, true, true).run();
}
