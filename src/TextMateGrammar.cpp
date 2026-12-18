#include "TextMateGrammar.h"

#include <algorithm>
#include <array>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include <QFile>
#include <QHash>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QLatin1String>
#include <QList>
#include <QRegularExpression>
#include <QRegularExpressionMatch>
#include <QSet>
#include <QStringList>
#include <QXmlStreamReader>

#include "TextMateRegex.h"

namespace {

using KSyntaxHighlighting::Theme;
using Style = TextMateGrammar::Style;
using MaybeStyle = std::optional<Style>;

// Longer lines are left uncolored, as in VS Code. They are data or minified
// code, and slow.
constexpr qsizetype kLongestLine = 20000;

// How deep a capture's own patterns may nest. A grammar can send a capture
// back to itself forever.
constexpr int kDeepestCapture = 16;

// How many captures with patterns of their own are read in one line. Several
// that each go back to the same rule multiply at every level.
constexpr int kMostCaptures = 5000;

// The style for a scope, or nothing if the scope says nothing about looks
// ("meta.block", "punctuation...") and the surrounding style carries on.
MaybeStyle styleForScope(const QString &scope) {
  // A longer entry comes before the shorter one it starts with.
  static const std::array<std::pair<QLatin1String, Style>, 50> styles = {{
      {QLatin1String("comment"), Theme::Comment},
      {QLatin1String("string.regexp"), Theme::SpecialString},
      {QLatin1String("string"), Theme::String},
      {QLatin1String("constant.numeric"), Theme::DecVal},
      {QLatin1String("constant.character.escape"), Theme::SpecialChar},
      // %s and the like. Often most of a string, so they look like the rest.
      {QLatin1String("constant.other.placeholder"), Theme::String},
      {QLatin1String("constant"), Theme::Constant},
      {QLatin1String("keyword.operator.new"), Theme::Keyword},
      {QLatin1String("keyword.operator.expression"), Theme::Keyword},
      {QLatin1String("keyword.operator.word"), Theme::Keyword},
      {QLatin1String("keyword.operator"), Theme::Operator},
      {QLatin1String("keyword.control.import"), Theme::Import},
      {QLatin1String("keyword.control.directive"), Theme::Preprocessor},
      {QLatin1String("keyword.control"), Theme::ControlFlow},
      {QLatin1String("keyword"), Theme::Keyword},
      {QLatin1String("storage.type.primitive"), Theme::DataType},
      {QLatin1String("storage.type.built-in"), Theme::DataType},
      {QLatin1String("storage.type.numeric"), Theme::DataType},
      {QLatin1String("storage"), Theme::Keyword},
      {QLatin1String("entity.name.function"), Theme::Function},
      {QLatin1String("entity.name.command"), Theme::Function},
      {QLatin1String("entity.name.tag"), Theme::Keyword},
      {QLatin1String("entity.name.section"), Theme::Keyword},
      {QLatin1String("entity.name.variable"), Theme::Variable},
      {QLatin1String("entity.name.constant"), Theme::Constant},
      {QLatin1String("entity.name"), Theme::DataType},
      {QLatin1String("entity.other.attribute-name"), Theme::Attribute},
      {QLatin1String("entity.other.inherited-class"), Theme::DataType},
      {QLatin1String("support.function"), Theme::BuiltIn},
      {QLatin1String("support.type.property-name"), Theme::Attribute},
      {QLatin1String("support.type"), Theme::DataType},
      {QLatin1String("support.class"), Theme::DataType},
      {QLatin1String("support.constant"), Theme::Constant},
      {QLatin1String("support.variable"), Theme::Variable},
      {QLatin1String("support"), Theme::BuiltIn},
      {QLatin1String("variable.language"), Theme::Keyword},
      {QLatin1String("variable.function"), Theme::Function},
      {QLatin1String("variable"), Theme::Variable},
      {QLatin1String("invalid.deprecated"), Theme::Warning},
      {QLatin1String("invalid"), Theme::Error},
      {QLatin1String("markup.heading"), Theme::Keyword},
      {QLatin1String("markup.inline.raw"), Theme::String},
      {QLatin1String("markup.raw"), Theme::String},
      {QLatin1String("markup.underline.link"), Theme::String},
      {QLatin1String("meta.preprocessor"), Theme::Preprocessor},
      // Code inside something else, such as ${...} in a string, starts afresh.
      {QLatin1String("meta.template.expression"), Theme::Normal},
      {QLatin1String("meta.embedded"), Theme::Normal},
      {QLatin1String("meta.interpolation"), Theme::Normal},
      {QLatin1String("source"), Theme::Normal},
      {QLatin1String("text"), Theme::Normal},
  }};

  // A name may hold several scopes; the last is the most specific.
  const QStringList scopes = scope.split(u' ', Qt::SkipEmptyParts);
  for(const auto &scope : std::views::reverse(scopes)) {
    for(const auto &[prefix, style] : styles) {
      if(scope.startsWith(prefix) &&
         (scope.size() == prefix.size() || scope.at(prefix.size()) == u'.'))
        return style;
    }
  }
  return {};
}

struct Rule;

// The named rules visible from some place in a grammar. A rule may bring a
// repository of its own, which adds to the one around it.
struct Repository {
  QJsonObject definitions;
  Repository *outer = nullptr;
  Rule *self = nullptr;  // what "$self" means: the grammar's top rule
  QHash<QString, Rule *> made;
};

struct Rule {
  enum Kind { Group, Match, BeginEnd, BeginWhile };
  Kind kind = Group;
  MaybeStyle style;         // "name": everything the rule covers
  MaybeStyle contentStyle;  // "contentName": only what is between the ends
  // The scopes themselves, for injection selectors to match against. A
  // grammar's top rule has its "scopeName" here.
  QStringList scopes;
  QStringList contentScopes;
  std::unique_ptr<TextMateRegex> begin;  // "match" or "begin"
  std::unique_ptr<TextMateRegex> end;    // "end" or "while"
  // The source of `end` when it quotes what `begin` matched (\1), in which
  // case `end` is empty and is worked out each time.
  QString endTemplate;
  bool endLast = false;
  QHash<int, Rule *> beginCaptures;
  QHash<int, Rule *> endCaptures;

  QJsonArray patterns;
  Repository *repository = nullptr;
  // `patterns` with every include followed and every group opened up: the
  // rules to try inside this one. Worked out on first use, since grammars
  // include themselves.
  std::optional<QList<Rule *>> candidates;
  std::optional<QList<Rule *>> children;
};

const QRegularExpression &backReference() {
  static const QRegularExpression re(QStringLiteral(R"(\\(\d+))"));
  return re;
}

// === Scope selectors ======================================================
//
// Which scopes an injection adds to: "L:comment.block.documentation",
// "string, comment - comment.line". Each scope in a selector matches a scope
// that is the same or starts with it and a dot. A space-separated list of them
// has to be found in that order from the outside in; a part after " - " must
// not be. "L:" makes the injection win over the grammar's own patterns where
// both match at the same spot; anything else lets them win.

struct SelectorPart {
  bool first = false;  // "L:"
  QStringList path;
  QList<QStringList> excluded;
};

using Selector = QList<SelectorPart>;

Selector parseSelector(const QString &text) {
  Selector out;
  // Groups and alternatives aren't read: better no injection than a wrong one.
  // The whole selector goes, since a group can hold commas of its own.
  if(text.contains(u'(') || text.contains(u')') || text.contains(u'|'))
    return out;
  for(const auto all = text.split(u',', Qt::SkipEmptyParts);
      const QString &piece : all) {
    QString rest = piece.trimmed();
    SelectorPart part;
    if(rest.size() > 1 && rest.at(1) == u':' &&
       QStringLiteral("LRB").contains(rest.at(0))) {
      part.first = rest.at(0) == u'L';
      rest = rest.mid(2).trimmed();
    }
    QStringList *into = &part.path;
    static const QRegularExpression space(QStringLiteral("\\s+"));
    for(const auto all = rest.split(space, Qt::SkipEmptyParts);
        QString token : all) {
      if(token.startsWith(u'-')) {
        part.excluded.append(QStringList());
        into = &part.excluded.last();
        token = token.mid(1);
        if(token.isEmpty()) continue;
      }
      into->append(token);
    }
    // With nothing before its " - ", a part is everywhere but there.
    part.excluded.removeAll(QStringList());
    if(!part.path.isEmpty() || !part.excluded.isEmpty()) out.append(part);
  }
  return out;
}

bool scopeMatches(const QString &selector, const QString &scope) {
  return scope.startsWith(selector) &&
         (scope.size() == selector.size() || scope.at(selector.size()) == u'.');
}

// <path> is found in <scopes> (outermost first), in order, not necessarily
// next to each other.
bool pathMatches(const QStringList &path, const QStringList &scopes) {
  qsizetype next = 0;
  for(const QString &scope : scopes) {
    if(next < path.size() && scopeMatches(path.at(next), scope)) ++next;
  }
  return next == path.size();
}

// Null if the selector doesn't match; otherwise whether any part that matches
// is marked "L:".
std::optional<bool> selectorMatches(const Selector &selector,
                                    const QStringList &scopes) {
  std::optional<bool> first;
  for(const SelectorPart &part : selector) {
    if(!pathMatches(part.path, scopes)) continue;
    const bool excluded =
        std::ranges::any_of(part.excluded, [&](const QStringList &path) {
          return !path.isEmpty() && pathMatches(path, scopes);
        });
    if(!excluded) first = first.value_or(false) || part.first;
  }
  return first;
}

// One line being read. Remembers where each expression matches next, which
// holds until the reading passes that spot, so that a line is searched about
// once per rule instead of once per rule per word.
struct Line {
  QString text;
  bool first = false;
  QHash<const TextMateRegex *, QRegularExpressionMatch> found;

  QRegularExpressionMatch search(const TextMateRegex &re, qsizetype from,
                                 qsizetype anchor) {
    if(const auto it = found.constFind(&re);
       (it != found.cend()) && (!it->hasMatch() || it->capturedStart() >= from))
      return *it;

    const QRegularExpressionMatch m =
        re.expression(first, from == anchor).match(text, from);
    if(!re.usesAnchor()) found.insert(&re, m);
    return m;
  }
};

// A rule that has begun and not ended.
struct Frame {
  Rule *rule = nullptr;
  Style style = Theme::Normal;         // of the rule as a whole
  Style contentStyle = Theme::Normal;  // of what is inside it
  const TextMateRegex *end = nullptr;
  qsizetype enteredAt = -1;     // position in this line; -1 on later lines
  qsizetype outerAnchor = -1;   // the anchor to go back to when it ends
  bool beganAtLineEnd = false;  // its begin took the whole rest of the line
  // What injections add inside it, before and after its own patterns. They
  // depend only on the open rules, so they are worked out once per frame.
  std::optional<std::pair<QList<Rule *>, QList<Rule *>>> injected;
};

}  // namespace

class TextMateGrammar::Private {
public:
  Private(const QJsonObject &grammar, Lookup lookup,
          const QList<QJsonObject> &injections)
      : m_lookup(std::move(lookup)) {
    m_base = addGrammar(grammar);
    const QString scope = grammar.value(QLatin1String("scopeName")).toString();

    // The grammar's own, keyed by selector. Each is one rule, which may be a
    // match or begin rule itself or only hold patterns, so it is wrapped in a
    // group whose one pattern it is.
    const QJsonObject own =
        grammar.value(QLatin1String("injections")).toObject();
    for(auto it = own.begin(); it != own.end(); ++it) {
      const Selector selector = parseSelector(it.key());
      if(selector.isEmpty() || !it->isObject()) continue;
      const QJsonObject group{
          {QLatin1String("patterns"), QJsonArray{it->toObject()}}};
      m_injections.push_back(
          {.selector = selector, .rule = addRule(group, m_base->repository)});
    }
    // Grammars of their own.
    for(const QJsonObject &injection : injections) {
      const QJsonValue to = injection.value(QLatin1String("injectTo"));
      if(to.isArray() && !to.toArray().contains(QJsonValue(scope))) continue;
      // Its rules go in under its scope name, for its own includes; the
      // grammar's own name is never given away to it (see addGrammar()).
      const Selector selector = parseSelector(
          injection.value(QLatin1String("injectionSelector")).toString());
      if(selector.isEmpty()) continue;
      m_injections.push_back(
          {.selector = selector, .rule = addGrammar(injection)});
    }
  }

  void highlight(const QString &code, const Sink &sink);

private:
  // One pass over a snippet.
  struct Run {
    QList<Frame> stack;
    // End expressions made for this snippet (Rule::endTemplate).
    QHash<QString, std::shared_ptr<TextMateRegex>> ends;
    // What has been styled in the current line so far, as (end, style).
    QList<std::pair<qsizetype, Style>> pieces;
    int captures = 0;  // read in the current line; see kMostCaptures

    void styleUpTo(qsizetype end, Style style) {
      const qsizetype from = pieces.isEmpty() ? 0 : pieces.last().first;
      if(end <= from) return;
      if(!pieces.isEmpty() && pieces.last().second == style)
        pieces.last().first = end;
      else pieces.append({end, style});
    }
  };

  Rule *addGrammar(const QJsonObject &grammar);
  Rule *addRule(const QJsonObject &json, Repository *repository);
  QHash<int, Rule *> addCaptures(const QJsonValue &json,
                                 Repository *repository);
  Rule *named(const QString &name, Repository *repository);
  Rule *included(const QString &include, Repository *repository);
  const QList<Rule *> &childrenOf(Rule *rule);
  const QList<Rule *> &candidatesOf(Rule *rule);
  void collect(Rule *rule, QSet<Rule *> &visited, QList<Rule *> &out);

  void readLine(Run &run, Line &line);
  void readFrom(Run &run, Line &line, qsizetype pos, qsizetype anchor,
                int depth);
  void styleCaptures(Run &run, const Line &line,
                     const QRegularExpressionMatch &match,
                     const QHash<int, Rule *> &captures, Style style,
                     int depth);
  static const TextMateRegex *endFor(Run &run, const Rule *rule,
                                     const QRegularExpressionMatch &begin);
  void injectionsAt(const QList<Frame> &stack, QList<Rule *> &first,
                    QList<Rule *> &last);

  struct Injection {
    Selector selector;
    Rule *rule = nullptr;  // its patterns are what it adds
  };

  Lookup m_lookup;
  Rule *m_base = nullptr;
  std::vector<std::unique_ptr<Rule>> m_rules;
  std::vector<std::unique_ptr<Repository>> m_repositories;
  QHash<QString, Rule *> m_grammars;  // by scope name
  std::vector<Injection> m_injections;
};

// === Reading the grammar ===================================================

Rule *TextMateGrammar::Private::addGrammar(const QJsonObject &grammar) {
  auto &repository =
      m_repositories.emplace_back(std::make_unique<Repository>());
  repository->definitions =
      grammar.value(QLatin1String("repository")).toObject();
  Rule *top = m_rules.emplace_back(std::make_unique<Rule>()).get();
  top->patterns = grammar.value(QLatin1String("patterns")).toArray();
  top->repository = repository.get();
  top->scopes = grammar.value(QLatin1String("scopeName"))
                    .toString()
                    .split(u' ', Qt::SkipEmptyParts);
  repository->self = top;
  // The first to take a scope name keeps it: the grammar itself, then the
  // injections in order. One that copied the grammar's name would otherwise
  // be what the grammar's own includes of itself led to.
  const QString scope = grammar.value(QLatin1String("scopeName")).toString();
  if(!m_grammars.contains(scope)) m_grammars.insert(scope, top);
  return top;
}

Rule *TextMateGrammar::Private::addRule(const QJsonObject &json,
                                        Repository *repository) {
  Rule *rule = m_rules.emplace_back(std::make_unique<Rule>()).get();

  if(const auto own = json.value(QLatin1String("repository")); own.isObject()) {
    auto &inner = m_repositories.emplace_back(std::make_unique<Repository>());
    inner->definitions = own.toObject();
    inner->outer = repository;
    inner->self = repository->self;
    repository = inner.get();
  }
  rule->repository = repository;
  rule->patterns = json.value(QLatin1String("patterns")).toArray();
  // A named rule can be nothing but a reference to another one.
  if(json.contains(QLatin1String("include"))) rule->patterns = {json};
  const QString name = json.value(QLatin1String("name")).toString();
  const QString contentName =
      json.value(QLatin1String("contentName")).toString();
  rule->style = styleForScope(name);
  rule->contentStyle = styleForScope(contentName);
  rule->scopes = name.split(u' ', Qt::SkipEmptyParts);
  rule->contentScopes = contentName.split(u' ', Qt::SkipEmptyParts);

  const auto regex = [&json](QLatin1String key) {
    return std::make_unique<TextMateRegex>(json.value(key).toString());
  };
  const auto captures = [&](QLatin1String key) {
    const QJsonValue own = json.value(key);
    return addCaptures(own.isUndefined() ? json.value(QLatin1String("captures"))
                                         : own,
                       repository);
  };

  if(json.contains(QLatin1String("match"))) {
    rule->kind = Rule::Match;
    rule->begin = regex(QLatin1String("match"));
    rule->beginCaptures = captures(QLatin1String("captures"));
    return rule;
  }
  if(!json.contains(QLatin1String("begin"))) return rule;

  const bool isWhile = json.contains(QLatin1String("while"));
  const QLatin1String endKey(isWhile ? "while" : "end");
  rule->kind = isWhile ? Rule::BeginWhile : Rule::BeginEnd;
  rule->begin = regex(QLatin1String("begin"));
  rule->beginCaptures = captures(QLatin1String("beginCaptures"));
  rule->endCaptures =
      captures(QLatin1String(isWhile ? "whileCaptures" : "endCaptures"));
  rule->endLast =
      json.value(QLatin1String("applyEndPatternLast")).toVariant().toBool();
  const QString end = json.value(endKey).toString();
  if(end.contains(backReference())) rule->endTemplate = end;
  else if(json.contains(endKey)) rule->end = regex(endKey);
  return rule;
}

// Captures are an object keyed by group number, or (rarely) a list.
QHash<int, Rule *>
TextMateGrammar::Private::addCaptures(const QJsonValue &json,
                                      Repository *repository) {
  QHash<int, Rule *> out;
  if(json.isArray()) {
    const QJsonArray list = json.toArray();
    for(qsizetype i = 0; i < list.size(); ++i)
      out.insert(static_cast<int>(i),
                 addRule(list.at(i).toObject(), repository));
    return out;
  }
  const QJsonObject object = json.toObject();
  for(auto it = object.begin(); it != object.end(); ++it) {
    bool isNumber = false;
    const int group = it.key().toInt(&isNumber);
    if(isNumber) out.insert(group, addRule(it->toObject(), repository));
  }
  return out;
}

Rule *TextMateGrammar::Private::named(const QString &name,
                                      Repository *repository) {
  for(Repository *r = repository; r; r = r->outer) {
    if(Rule *rule = r->made.value(name)) return rule;
    const QJsonValue json = r->definitions.value(name);
    if(!json.isObject()) continue;
    Rule *rule = addRule(json.toObject(), r);
    r->made.insert(name, rule);
    return rule;
  }
  return nullptr;
}

// What an "include" refers to: "#name", "$self", "$base", "source.other" or
// "source.other#name". Null if it isn't there; the rest still works.
Rule *TextMateGrammar::Private::included(const QString &include,
                                         Repository *repository) {
  if(include == QLatin1String("$self")) return repository->self;
  if(include == QLatin1String("$base")) return m_base;
  const qsizetype hash = include.indexOf(u'#');
  if(hash == 0) return named(include.mid(1), repository);

  const QString scope = hash < 0 ? include : include.left(hash);
  Rule *top = m_grammars.value(scope);
  if(!top) {
    const QJsonObject grammar = m_lookup ? m_lookup(scope) : QJsonObject();
    if(grammar.isEmpty()) return nullptr;
    top = addGrammar(grammar);
    m_grammars.insert(scope, top);
  }
  return hash < 0 ? top : named(include.mid(hash + 1), top->repository);
}

const QList<Rule *> &TextMateGrammar::Private::childrenOf(Rule *rule) {
  if(!rule->children) {
    QList<Rule *> children;
    for(const auto &value : std::as_const(rule->patterns)) {
      const QJsonObject json = value.toObject();
      if(json.value(QLatin1String("disabled")).toVariant().toBool()) continue;
      const QJsonValue include = json.value(QLatin1String("include"));
      Rule *child = include.isString()
                        ? included(include.toString(), rule->repository)
                        : addRule(json, rule->repository);
      if(child) children.append(child);
    }
    rule->children = children;
  }
  return *rule->children;
}

void TextMateGrammar::Private::collect(Rule *rule, QSet<Rule *> &visited,
                                       QList<Rule *> &out) {
  if(visited.contains(rule)) return;
  visited.insert(rule);
  for(Rule *child : childrenOf(rule)) {
    if(child->kind == Rule::Group) {
      collect(child, visited, out);
      continue;
    }
    // A rule whose end can't be read would never close, and color everything
    // after it. Better without the rule.
    const bool usable =
        child->begin->isValid() && (!child->end || child->end->isValid());
    if(usable) out.append(child);
  }
}

const QList<Rule *> &TextMateGrammar::Private::candidatesOf(Rule *rule) {
  if(!rule->candidates) {
    QList<Rule *> out;
    QSet<Rule *> visited;
    collect(rule, visited, out);
    rule->candidates = out;
  }
  return *rule->candidates;
}

// === Reading code ==========================================================

void TextMateGrammar::Private::highlight(const QString &code,
                                         const Sink &sink) {
  Run run;
  run.stack.append(Frame{.rule = m_base});

  qsizetype start = 0;
  bool first = true;
  while(start <= code.size()) {
    qsizetype end = code.indexOf(u'\n', start);
    if(end < 0) end = code.size();
    const QStringView visible = QStringView(code).sliced(start, end - start);

    run.pieces.clear();
    run.captures = 0;
    if(visible.size() <= kLongestLine) {
      Line line;
      // Grammars count on every line ending in a newline.
      line.text = visible.toString() + u'\n';
      line.first = first;
      readLine(run, line);
    } else {
      run.styleUpTo(visible.size(), Theme::Normal);
    }

    qsizetype from = 0;
    for(const auto &[pieceEnd, style] : std::as_const(run.pieces)) {
      const qsizetype to = qMin(pieceEnd, visible.size());
      if(to > from) sink(visible.sliced(from, to - from), style);
      from = to;
    }
    if(end < code.size()) sink(QStringView(code).sliced(end, 1), Theme::Normal);
    start = end + 1;
    first = false;
  }
}

void TextMateGrammar::Private::readLine(Run &run, Line &line) {
  qsizetype pos = 0;
  qsizetype anchor = run.stack.last().beganAtLineEnd ? 0 : -1;
  for(Frame &frame : run.stack) {
    frame.enteredAt = -1;
    frame.outerAnchor = -1;
    frame.beganAtLineEnd = false;
  }

  // A begin/while rule has to match again on each line. From the outermost in,
  // the first that doesn't ends, with everything inside it.
  for(qsizetype i = 0; i < run.stack.size(); ++i) {
    const Frame frame = run.stack.at(i);
    if(frame.rule->kind != Rule::BeginWhile) continue;
    QRegularExpressionMatch m;
    if(frame.end) m = line.search(*frame.end, pos, anchor);
    if(!m.hasMatch()) {
      run.stack.resize(i);
      break;
    }
    run.styleUpTo(m.capturedStart(), frame.contentStyle);
    styleCaptures(run, line, m, frame.rule->endCaptures, frame.contentStyle, 0);
    run.styleUpTo(m.capturedEnd(), frame.contentStyle);
    anchor = m.capturedEnd();
    pos = qMax(pos, anchor);
  }
  readFrom(run, line, pos, anchor, 0);
}

void TextMateGrammar::Private::readFrom(Run &run, Line &line, qsizetype pos,
                                        qsizetype anchor, int depth) {
  QList<Frame> &stack = run.stack;
  const qsizetype length = line.text.size();

  while(true) {
    // Not inside a capture's own patterns (depth > 0): the stack there is the
    // capture alone, so a selector would be matched without the scopes around
    // it, and its exclusions against nothing.
    if(depth == 0 && !m_injections.empty() && !stack.last().injected) {
      std::pair<QList<Rule *>, QList<Rule *>> injected;
      injectionsAt(stack, injected.first, injected.second);
      stack.last().injected = std::move(injected);
    }
    const Frame top = stack.last();

    // The rule that matches soonest wins; between equals, the one listed
    // first. The end of the open rule is listed before the rest, or after.
    QRegularExpressionMatch best;
    Rule *winner = nullptr;
    const auto consider = [&](const TextMateRegex &re, Rule *rule) {
      if(best.hasMatch() && best.capturedStart() == pos) return;
      const QRegularExpressionMatch m = line.search(re, pos, anchor);
      if(!m.hasMatch()) return;
      if(best.hasMatch() && best.capturedStart() <= m.capturedStart()) return;
      best = m;
      winner = rule;
    };
    // Injections marked "L:" come before all of those, even the end; the
    // rest come after.
    static const std::pair<QList<Rule *>, QList<Rule *>> none;
    const auto &[injectedFirst, injectedLast] =
        top.injected ? *top.injected : none;
    for(Rule *rule : injectedFirst) consider(*rule->begin, rule);
    const bool closes = top.rule->kind == Rule::BeginEnd && top.end;
    if(closes && !top.rule->endLast) consider(*top.end, nullptr);
    for(Rule *rule : candidatesOf(top.rule)) consider(*rule->begin, rule);
    if(closes && top.rule->endLast) consider(*top.end, nullptr);
    for(Rule *rule : injectedLast) consider(*rule->begin, rule);
    if(!best.hasMatch()) break;

    const qsizetype end = best.capturedEnd();
    const bool advanced = end > pos;
    run.styleUpTo(best.capturedStart(), top.contentStyle);

    // Wherever a match takes up no text, there has to be something that keeps
    // the same rules from matching at this spot for ever. In each case below
    // that means giving up on the rest of the line.
    if(!winner) {
      styleCaptures(run, line, best, top.rule->endCaptures, top.style, depth);
      run.styleUpTo(end, top.style);
      if(!advanced && top.enteredAt == pos) break;
      stack.removeLast();
      anchor = top.outerAnchor;
    } else {
      const Style style = winner->style.value_or(top.contentStyle);
      styleCaptures(run, line, best, winner->beginCaptures, style, depth);
      run.styleUpTo(end, style);
      if(winner->kind == Rule::Match) {
        if(!advanced) {
          // As VS Code does: leave the open rule as well, if there is one.
          if(stack.size() > 1) stack.removeLast();
          break;
        }
      } else {
        // The same rule already began right here, perhaps with others since.
        const bool again = std::ranges::any_of(stack, [&](const Frame &frame) {
          return frame.rule == winner && frame.enteredAt == pos;
        });
        if(!advanced && (again || top.rule == winner)) break;
        stack.append(Frame{.rule = winner,
                           .style = style,
                           .contentStyle = winner->contentStyle.value_or(style),
                           .end = endFor(run, winner, best),
                           .enteredAt = pos,
                           .outerAnchor = anchor,
                           .beganAtLineEnd = end == length});
        anchor = end;
      }
    }
    if(advanced) {
      pos = end;
      line.first = false;
    }
  }
  run.styleUpTo(length, stack.last().contentStyle);
}

void TextMateGrammar::Private::styleCaptures(
    Run &run, const Line &line, const QRegularExpressionMatch &match,
    const QHash<int, Rule *> &captures, Style style, int depth) {
  if(captures.isEmpty()) return;

  // Groups can sit inside each other; the innermost decides. These are the
  // ones the current spot is inside, as (end, style).
  QList<std::pair<qsizetype, Style>> open{{match.capturedEnd(), style}};
  const auto closeUpTo = [&](qsizetype pos) {
    while(open.size() > 1 && open.last().first <= pos) {
      run.styleUpTo(open.last().first, open.last().second);
      open.removeLast();
    }
  };
  for(int i = 0; i <= match.lastCapturedIndex(); ++i) {
    Rule *rule = captures.value(i);
    if(!rule || match.capturedLength(i) <= 0) continue;
    const qsizetype from = match.capturedStart(i);
    // A lookahead can capture text beyond the match; that isn't ours to style.
    const qsizetype to = qMin(match.capturedEnd(i), match.capturedEnd());
    if(from >= match.capturedEnd()) continue;

    closeUpTo(from);
    run.styleUpTo(from, open.last().second);
    const Style own = rule->style.value_or(open.last().second);
    if(!rule->patterns.isEmpty() && depth < kDeepestCapture &&
       run.captures < kMostCaptures) {
      ++run.captures;
      // The capture has patterns of its own: read it as code that ends there.
      Line part;
      part.text = line.text.left(to);
      part.first = line.first && from == 0;
      QList<Frame> outer{
          Frame{.rule = rule, .style = own, .contentStyle = own}};
      run.stack.swap(outer);
      readFrom(run, part, from, -1, depth + 1);
      run.stack.swap(outer);
    } else {
      open.append({to, own});
    }
  }
  closeUpTo(match.capturedEnd());
}

// The patterns injections add at the top of <stack>, split by whether they
// come before the open rule's own or after.
void TextMateGrammar::Private::injectionsAt(const QList<Frame> &stack,
                                            QList<Rule *> &first,
                                            QList<Rule *> &last) {
  QStringList scopes;
  for(const Frame &frame : stack) {
    scopes += frame.rule->scopes;
    scopes += frame.rule->contentScopes;
  }
  for(const Injection &injection : m_injections) {
    const std::optional<bool> isFirst =
        selectorMatches(injection.selector, scopes);
    if(!isFirst) continue;
    (*isFirst ? first : last) += candidatesOf(injection.rule);
  }
}

// The expression that ends `rule`, now that `begin` has matched. "\1" in it
// stands for the text of begin's first group, as in a heredoc.
const TextMateRegex *
TextMateGrammar::Private::endFor(Run &run, const Rule *rule,
                                 const QRegularExpressionMatch &begin) {
  if(rule->endTemplate.isEmpty()) return rule->end.get();

  QString source;
  qsizetype from = 0;
  auto it = backReference().globalMatch(rule->endTemplate);
  while(it.hasNext()) {
    const QRegularExpressionMatch m = it.next();
    source +=
        QStringView(rule->endTemplate).sliced(from, m.capturedStart() - from);
    source += QRegularExpression::escape(begin.captured(m.captured(1).toInt()));
    from = m.capturedEnd();
  }
  source += QStringView(rule->endTemplate).sliced(from);

  auto &made = run.ends[source];
  if(!made) made = std::make_shared<TextMateRegex>(source);
  return made->isValid() ? made.get() : nullptr;
}

// === The public face =======================================================

TextMateGrammar::TextMateGrammar(const QJsonObject &grammar, Lookup lookup,
                                 const QList<QJsonObject> &injections)
    : d(std::make_unique<Private>(grammar, std::move(lookup), injections)) {}

TextMateGrammar::~TextMateGrammar() = default;

bool TextMateGrammar::readsSelector(const QString &selector) {
  return !parseSelector(selector).isEmpty();
}

void TextMateGrammar::highlight(const QString &code, const Sink &sink) {
  d->highlight(code, sink);
}

namespace {

// One value of an XML property list, with the reader on its opening tag.
QJsonValue readPlistValue(QXmlStreamReader &xml) {
  const QStringView tag = xml.name();
  if(tag == u"dict") {
    QJsonObject object;
    QString key;
    while(xml.readNextStartElement()) {
      if(xml.name() == u"key") key = xml.readElementText();
      else object.insert(key, readPlistValue(xml));
    }
    return object;
  }
  if(tag == u"array") {
    QJsonArray array;
    while(xml.readNextStartElement()) array.append(readPlistValue(xml));
    return array;
  }
  if(tag == u"true" || tag == u"false") {
    const bool value = tag == u"true";
    xml.skipCurrentElement();
    return value;
  }
  const bool isInteger = tag == u"integer";
  const QString text = xml.readElementText();
  return isInteger ? QJsonValue(text.toInt()) : QJsonValue(text);
}

}  // namespace

QJsonObject TextMateGrammar::readFile(const QString &path, QString *error) {
  const auto fail = [error](const QString &why) {
    if(error) *error = why;
    return QJsonObject();
  };
  QFile file(path);
  if(!file.open(QIODevice::ReadOnly)) return fail(file.errorString());
  const QByteArray data = file.readAll();

  QJsonObject grammar;
  if(data.trimmed().startsWith('<')) {
    QXmlStreamReader xml(data);
    if(xml.readNextStartElement() && xml.name() == u"plist" &&
       xml.readNextStartElement())
      grammar = readPlistValue(xml).toObject();
    if(xml.hasError()) return fail(xml.errorString());
  } else {
    QJsonParseError parse{};
    grammar = QJsonDocument::fromJson(data, &parse).object();
    if(parse.error != QJsonParseError::NoError)
      return fail(parse.errorString());
  }
  if(!grammar.value(QLatin1String("patterns")).isArray() ||
     grammar.value(QLatin1String("scopeName")).toString().isEmpty())
    return fail(QStringLiteral("not a TextMate grammar: it needs "
                               "\"scopeName\" and \"patterns\""));
  return grammar;
}
