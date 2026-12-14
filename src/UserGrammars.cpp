#include "UserGrammars.h"

#include <memory>
#include <vector>

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QStringList>

#include "TextMateGrammar.h"
#include "UserContent.h"

namespace UserGrammars {

namespace {

struct Entry {
  QJsonObject json;
  std::unique_ptr<TextMateGrammar> grammar;  // made when first needed
};

struct Store {
  QString seen;  // the folder and its files, as of the last refresh()
  std::vector<Entry> entries;
  // Positions in `entries`.
  QHash<QString, std::size_t> byLabel;
  QHash<QString, std::size_t> byExtension;
  QHash<QString, std::size_t> byScope;
};

Store &store() {
  static Store instance;
  return instance;
}

QStringList strings(const QJsonValue &json) {
  QStringList out;
  const QJsonArray list = json.toArray();
  for(const QJsonValue value : list) out << value.toString();
  return out;
}

// The first file (they are sorted by name) to claim a label keeps it.
void claim(QHash<QString, std::size_t> &index, const QString &label,
           std::size_t entry) {
  const QString key = label.trimmed().toLower();
  if(!key.isEmpty() && !index.contains(key)) index.insert(key, entry);
}

TextMateGrammar *find(const QHash<QString, std::size_t> &index,
                      const QString &label) {
  const auto it = index.constFind(label.trimmed().toLower());
  if(it == index.cend()) return nullptr;
  Entry &entry = store().entries.at(*it);
  if(!entry.grammar) {
    entry.grammar =
        std::make_unique<TextMateGrammar>(entry.json, [](const QString &scope) {
          const Store &s = store();
          const auto other = s.byScope.constFind(scope);
          return other == s.byScope.cend() ? QJsonObject()
                                           : s.entries.at(*other).json;
        });
  }
  return entry.grammar.get();
}

}  // namespace

QString dir() { return UserContent::dir() + QStringLiteral("/grammars"); }

void refresh() {
  const QFileInfoList files = QDir(dir()).entryInfoList(
      {QStringLiteral("*.json"), QStringLiteral("*.tmLanguage"),
       QStringLiteral("*.plist")},
      QDir::Files, QDir::Name);
  QString now = dir();
  for(const QFileInfo &file : files) {
    now += QStringLiteral("\n%1 %2 %3")
               .arg(file.fileName())
               .arg(file.size())
               .arg(file.lastModified().toMSecsSinceEpoch());
  }
  Store &s = store();
  if(s.seen == now) return;

  s = Store();
  s.seen = now;
  for(const QFileInfo &file : files) {
    QString error;
    const QJsonObject json =
        TextMateGrammar::readFile(file.absoluteFilePath(), &error);
    if(json.isEmpty()) {
      qWarning("UserGrammars: skipping '%s': %s", qPrintable(file.fileName()),
               qPrintable(error));
      continue;
    }
    const std::size_t entry = s.entries.size();
    s.entries.push_back({json, nullptr});
    claim(s.byLabel, file.baseName(), entry);
    claim(s.byLabel, json.value(QLatin1String("name")).toString(), entry);
    for(const QString &alias : strings(json.value(QLatin1String("aliases"))))
      claim(s.byLabel, alias, entry);
    for(const QString &ext : strings(json.value(QLatin1String("fileTypes"))))
      claim(s.byExtension, ext, entry);
    const QString scope = json.value(QLatin1String("scopeName")).toString();
    if(!s.byScope.contains(scope)) s.byScope.insert(scope, entry);
  }
}

TextMateGrammar *forLabel(const QString &language) {
  return find(store().byLabel, language);
}

TextMateGrammar *forExtension(const QString &language) {
  return find(store().byExtension, language);
}

}  // namespace UserGrammars
