#include "UserGrammars.h"

#include <memory>
#include <vector>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QSaveFile>
#include <QStringList>

#include "TextMateGrammar.h"

namespace UserGrammars {

namespace {

const QStringList &fileFilters() {
  static const QStringList filters{QStringLiteral("*.json"),
                                   QStringLiteral("*.tmLanguage"),
                                   QStringLiteral("*.plist")};
  return filters;
}

// The names in a list: its entries that are text, and not blank. An empty
// name is no language's, and no alias anyone can write.
QStringList strings(const QJsonValue &json) {
  QStringList out;
  const QJsonArray list = json.toArray();
  for(const auto &value : list)
    if(value.isString() && !value.toString().trimmed().isEmpty())
      out << value.toString();
  return out;
}

QFileInfoList filesIn(const QString &folder) {
  return QDir(folder).entryInfoList(fileFilters(), QDir::Files, QDir::Name);
}

struct Entry {
  QJsonObject json;
  std::unique_ptr<TextMateGrammar> grammar;  // made when first needed
};

struct Store {
  QString seen;  // the folder and its files, as of the last refresh()
  std::vector<Entry> entries;
  // Grammars that add to others ("injectionSelector"). They answer to no
  // label of their own.
  QList<QJsonObject> injections;
  // Positions in `entries`.
  QHash<QString, std::size_t> byLabel;
  QHash<QString, std::size_t> byExtension;
  QHash<QString, std::size_t> byScope;
};

Store &store() {
  static Store instance;
  return instance;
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
    entry.grammar = std::make_unique<TextMateGrammar>(
        entry.json,
        [](const QString &scope) {
          const Store &s = store();
          const auto other = s.byScope.constFind(scope);
          return other == s.byScope.cend() ? QJsonObject()
                                           : s.entries.at(*other).json;
        },
        store().injections);
  }
  return entry.grammar.get();
}

}  // namespace

QString dir(const QString &contentDir) {
  return contentDir + QStringLiteral("/grammars");
}

QList<File> files(const QString &contentDir) {
  QList<File> out;
  for(const auto all = filesIn(dir(contentDir)); const QFileInfo &info : all) {
    File file{.name = info.fileName(),
              .language = {},
              .aliases = {},
              .problem = {},
              .injection = false,
              .selector = {},
              .addsTo = {}};
    const QJsonObject json =
        TextMateGrammar::readFile(info.absoluteFilePath(), &file.problem);
    file.language = json.value(QLatin1String("name")).toString().trimmed();
    if(file.language.isEmpty()) file.language = info.baseName();
    file.aliases = strings(json.value(QLatin1String("aliases")));
    if(json.contains(QLatin1String("injectionSelector"))) {
      file.injection = true;
      file.addsTo = strings(json.value(QLatin1String("injectTo")));
      file.selector = json.value(QLatin1String("injectionSelector")).toString();
      // One that would never add anything is said to be unusable, not listed
      // as if it worked.
      const QJsonValue to = json.value(QLatin1String("injectTo"));
      if(!file.problem.isEmpty()) {
        // Already unreadable as a file.
      } else if(!TextMateGrammar::readsSelector(file.selector)) {
        file.problem =
            QCoreApplication::translate(
                "UserGrammars",
                "Its injectionSelector, \"%1\", is not one mdv can read.")
                .arg(file.selector);
      } else if(to.isArray() && file.addsTo.isEmpty()) {
        file.problem = QCoreApplication::translate(
            "UserGrammars", "Its injectTo list names no language.");
      }
    }
    out << file;
  }
  return out;
}

bool importFile(const QString &path, QString *error,
                const QString &contentDir) {
  const auto fail = [error](const QString &why) {
    if(error) *error = why;
    return false;
  };
  const QFileInfo source(path);
  if(!QDir::match(fileFilters(), source.fileName()))
    return fail(QCoreApplication::translate(
        "UserGrammars",
        "The file's name has to end in .json, .tmLanguage or .plist."));
  // Left out of the folder's listing, the same as a hidden file anywhere.
  if(source.fileName().startsWith(QLatin1Char('.')))
    return fail(QCoreApplication::translate(
                    "UserGrammars",
                    "%1 is a hidden file, because its name starts with a dot. "
                    "Rename it, then import it again.")
                    .arg(source.fileName()));
  QString why;
  if(TextMateGrammar::readFile(path, &why).isEmpty())
    return fail(
        QCoreApplication::translate("UserGrammars", "mdv can't use %1:\n%2")
            .arg(source.fileName(), why));

  const QString folder = dir(contentDir);
  if(!QDir().mkpath(folder))
    return fail(QCoreApplication::translate("UserGrammars",
                                            "Couldn't create the folder:\n%1")
                    .arg(QDir::toNativeSeparators(folder)));
  const QString target = folder + QLatin1Char('/') + source.fileName();
  // Chosen from the folder itself, it is already in place.
  if(source.canonicalFilePath() == QFileInfo(target).canonicalFilePath())
    return true;

  // An earlier file stays as it was unless the new one is written in full.
  QFile in(path);
  QSaveFile out(target);
  if(!in.open(QIODevice::ReadOnly)) return fail(in.errorString());
  if(!out.open(QIODevice::WriteOnly)) return fail(out.errorString());
  out.write(in.readAll());
  if(!out.commit()) return fail(out.errorString());
  return true;
}

bool removeFile(const QString &name, const QString &contentDir) {
  return QFile::remove(dir(contentDir) + QLatin1Char('/') + name);
}

void refresh() {
  const QFileInfoList files = filesIn(dir());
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
    if(json.contains(QLatin1String("injectionSelector"))) {
      s.injections << json;
      continue;
    }
    const std::size_t entry = s.entries.size();
    s.entries.push_back({.json = json, .grammar = nullptr});
    claim(s.byLabel, file.baseName(), entry);
    claim(s.byLabel, json.value(QLatin1String("name")).toString(), entry);
    for(const auto all = strings(json.value(QLatin1String("aliases")));
        const QString &alias : all)
      claim(s.byLabel, alias, entry);
    for(const auto all = strings(json.value(QLatin1String("fileTypes")));
        const QString &ext : all)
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
