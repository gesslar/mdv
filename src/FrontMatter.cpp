#include "FrontMatter.h"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include <QByteArray>
#include <QRegularExpression>
#include <QStringList>

#include <ryml_all.hpp>

namespace mdv {

namespace {

bool isBlank(const QString &line) { return line.trimmed().isEmpty(); }

bool isComment(const QString &line) {
  return line.trimmed().startsWith(QLatin1Char('#'));
}

// How deep nested objects and lists are shown as a tree. Deeper ones are shown
// as the YAML they were written in.
constexpr int kDeepest = 16;

// How deep a block may nest and be read at all. Deeper, the whole block is
// shown as written. It is rapidyaml's own limit for writing a node back out,
// which is how a branch below kDeepest is shown.
constexpr std::size_t kDeepestRead = ryml::EmitOptions::max_depth_default;

// How many values a block may come to, once its aliases stand for what they
// name. More, and the whole block is shown as written.
constexpr std::size_t kMostValues = 100000;

// And how much text those values may come to, keys included, in bytes. One
// long value named by thousands of aliases is few values and a great deal of
// text, each alias a copy of it.
constexpr std::size_t kMostText = std::size_t{8} * 1024 * 1024;

// rapidyaml reports an error by calling a handler that must not return; by
// default that aborts. These throw instead, so that a block it can't read is
// only shown as written.
struct YamlError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

[[noreturn]] void throwBasic(ryml::csubstr msg,
                             ryml::ErrorDataBasic const & /*where*/,
                             void * /*user*/) {
  throw YamlError(std::string(msg.str, msg.len));
}
[[noreturn]] void throwParse(ryml::csubstr msg,
                             ryml::ErrorDataParse const & /*where*/,
                             void * /*user*/) {
  throw YamlError(std::string(msg.str, msg.len));
}
[[noreturn]] void throwVisit(ryml::csubstr msg,
                             ryml::ErrorDataVisit const & /*where*/,
                             void * /*user*/) {
  throw YamlError(std::string(msg.str, msg.len));
}

void useThrowingHandlers() {
  static const bool done = [] {
    ryml::Callbacks callbacks;
    callbacks.set_error_basic(throwBasic)
        .set_error_parse(throwParse)
        .set_error_visit(throwVisit);
    ryml::set_callbacks(callbacks);
    return true;
  }();
  (void)done;
}

QString text(ryml::csubstr s) {
  return QString::fromUtf8(s.str, static_cast<qsizetype>(s.len));
}

// A plain value as a reader sees it: no value is empty, and text over several
// lines loses the line break YAML keeps at its end.
QString valueOf(ryml::ConstNodeRef node) {
  if(!node.has_val()) return {};
  // `~` and `null` are no value, unless a tag says they are text (`!!str ~`),
  // which rapidyaml's own test for null doesn't look at.
  const bool taggedAsText =
      node.has_val_tag() && ryml::to_tag(node.val_tag()) == ryml::TAG_STR;
  if(node.val_is_null() && !taggedAsText) return {};
  QString value = text(node.val());
  while(value.endsWith(u'\n')) value.chop(1);
  return value;
}

QString writtenAs(ryml::ConstNodeRef node) {
  return QString::fromStdString(ryml::emitrs_yaml<std::string>(node)).trimmed();
}

QList<Property> propertiesOf(ryml::ConstNodeRef node, int depth);

// One value: plain, a list of plain values (joined by commas), or an object
// or a list with an object or a list in it, whose parts are its children.
Property propertyOf(const QString &key, ryml::ConstNodeRef node, int depth) {
  Property p{.key = key};
  if(node.is_map()) {
    if(node.num_children() == 0) return p;
    if(depth >= kDeepest) {
      p.value = writtenAs(node);
      p.raw = true;
      return p;
    }
    p.children = propertiesOf(node, depth + 1);
    return p;
  }
  if(node.is_seq()) {
    bool plain = true;
    for(ryml::ConstNodeRef item : node.children())
      plain = plain && !item.is_map() && !item.is_seq();
    if(plain) {
      QStringList items;
      for(ryml::ConstNodeRef item : node.children())
        if(const QString value = valueOf(item); !value.isEmpty())
          items << value;
      p.value = items.join(QStringLiteral(", "));
      return p;
    }
    if(depth >= kDeepest) {
      p.value = writtenAs(node);
      p.raw = true;
      return p;
    }
    for(ryml::ConstNodeRef item : node.children())
      p.children << propertyOf(QString(), item, depth + 1);
    p.list = true;
    return p;
  }
  p.value = valueOf(node);
  return p;
}

QList<Property> propertiesOf(ryml::ConstNodeRef node, int depth) {
  QList<Property> out;
  for(ryml::ConstNodeRef child : node.children())
    out << propertyOf(text(child.key()), child, depth);
  return out;
}

// How deep the tree nests, how many values it has and how much text they
// are, once every alias
// stands for what it names: an alias is counted as its anchor's whole branch,
// and an alias in that branch as its own, and so on. Walks with the tree's
// links and no recursion, so that it can be asked of any tree. The numbers
// stop at <most>: aliases of aliases multiply.
struct Extent {
  std::size_t depth = 0;
  std::size_t values = 0;
  std::size_t text = 0;  // bytes
};

Extent extentWhenResolved(const ryml::Tree &tree, std::size_t most) {
  if(tree.empty()) return {};
  // Of each node's branch, by id; filled in as the walk leaves the node.
  std::vector<Extent> of(tree.capacity());
  std::unordered_map<std::string, Extent> anchors;
  const auto name = [](ryml::csubstr s) {
    if(s.begins_with('*')) s = s.sub(1);
    return std::string(s.str, s.len);
  };
  // A key can be named too ("&k long key: 1", then "*k : 2"): how long each
  // such key is.
  std::unordered_map<std::string, std::size_t> keys;
  // How long a node's key is, as it will be: its own, or the one it names.
  const auto keyLength = [&](ryml::id_type node) -> std::size_t {
    if(!tree.has_key(node)) return 0;
    if(tree.is_key_ref(node)) {
      const auto found = keys.find(name(tree.key_ref(node)));
      if(found != keys.end()) return found->second;
    }
    return tree.key(node).len;
  };
  const auto capped = [most](std::size_t n) {
    return std::min(n, most);
  };

  const ryml::id_type root = tree.root_id();
  ryml::id_type node = root;
  while(true) {
    if(tree.has_children(node)) {
      node = tree.first_child(node);
      continue;
    }
    // A leaf: itself, or the branch it is an alias of. One defined later, or
    // not at all, is left for resolve() to refuse.
    of[node] = {.depth = 0, .values = 1, .text = 0};
    if(tree.is_val_ref(node)) {
      const auto found = anchors.find(name(tree.val_ref(node)));
      if(found != anchors.end()) of[node] = found->second;
    } else if(tree.has_val(node)) {
      of[node].text = capped(tree.val(node).len);
    }
    // Leave it, and every parent it was the last child of.
    while(true) {
      if(tree.has_val_anchor(node))
        anchors[name(tree.val_anchor(node))] = of[node];
      if(node == root) return of[root];
      const ryml::id_type parent = tree.parent(node);
      of[parent].depth = capped(std::max(of[parent].depth, of[node].depth + 1));
      of[parent].values = capped(of[parent].values + of[node].values);
      if(tree.has_key_anchor(node))
        keys[name(tree.key_anchor(node))] = tree.key(node).len;
      of[parent].text =
          capped(of[parent].text + of[node].text + keyLength(node));
      if(tree.next_sibling(node) != ryml::NONE) {
        node = tree.next_sibling(node);
        break;
      }
      node = parent;
      of[node].values = capped(of[node].values + 1);  // itself
    }
  }
}

// What front matter between the fences reads as: the root's keys, in order.
// Nothing if the block reads as YAML that isn't keys (a document that only
// opens with a rule); throws YamlError if it doesn't read at all.
std::optional<QList<Property>> parseBlock(const QString &block) {
  useThrowingHandlers();
  const QByteArray utf8 = block.toUtf8();
  ryml::Tree tree = ryml::parse_in_arena(
      ryml::csubstr(utf8.constData(), static_cast<size_t>(utf8.size())));
  // rapidyaml reads any depth without recursion, but what it does with the
  // tree afterwards (resolve() here, writing a node back out) calls itself
  // once per level: a few hundred thousand brackets would run it off the end
  // of the stack and close mdv. So would far fewer through aliases, each
  // nested and naming the one before, which only become depth in resolve();
  // and aliases of aliases can ask for more values than there is memory.
  // Nothing that deep or that large is metadata.
  const Extent extent = extentWhenResolved(
      tree, std::max({kDeepestRead, kMostValues, kMostText}) + 1);
  if(extent.depth > kDeepestRead) throw YamlError("nested too deep to read");
  if(extent.values > kMostValues || extent.text > kMostText)
    throw YamlError("too large to read");
  tree.resolve();  // anchors and aliases: an alias shows what it stands for
  const ryml::ConstNodeRef root = tree.crootref();
  if(!root.is_map()) return std::nullopt;
  return propertiesOf(root, 0);
}

// Whether lines that don't read as YAML are still shaped like front matter:
// every line at the margin a `key:`, a list item under a key with no value of
// its own, or the closing bracket of an inline list or object begun above;
// anything indented carries on what is above it. The test the parser before
// rapidyaml made, so that a document which opens with a rule, a line of prose
// and another rule isn't taken for front matter.
bool looksLikeKeys(const QStringList &lines) {
  static const QRegularExpression keyLine(QStringLiteral(
      "^(\"[^\"]+\"|'[^']+'|[^\\s\"'#\\[\\]{}&*!|>%@`,?-].*?)\\s*:"
      "(?:\\s+(.*))?$"));
  bool anyKey = false;
  bool keyHasValue = true;
  QString value;
  for(const QString &line : lines) {
    if(isBlank(line) || isComment(line) || line.at(0).isSpace()) continue;
    if(const auto m = keyLine.match(line); m.hasMatch()) {
      anyKey = true;
      value = m.captured(2).trimmed();
      keyHasValue = !value.isEmpty() && !value.startsWith(u'#');
      continue;
    }
    const bool listItem =
        line == QLatin1String("-") || line.startsWith(QLatin1String("- "));
    if(listItem && anyKey && !keyHasValue) continue;
    if((line.startsWith(u']') && value.startsWith(u'[')) ||
       (line.startsWith(u'}') && value.startsWith(u'{')))
      continue;
    return false;
  }
  return anyKey;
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
    if(*line != fence && *line != QLatin1String("...")) {
      lines << *line;
      continue;
    }

    const QString block = lines.join(u'\n');
    FrontMatter result;
    try {
      const auto properties = parseBlock(block);
      if(!properties) return {};
      result.properties = *properties;
    } catch(const YamlError &) {
      // A block that doesn't read as YAML is front matter, shown as written,
      // only if it is shaped like keys; otherwise it is a document that opens
      // with a rule.
      if(!looksLikeKeys(lines)) return {};
      result.properties = {Property{.value = block, .raw = true}};
    }
    if(!result.properties.isEmpty()) result.bodyStart = pos;
    return result;
  }
  return {};  // never closed
}

}  // namespace mdv
