#include "ExternalEditor.h"

#include <utility>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMimeDatabase>
#include <QMimeType>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

#ifdef Q_OS_WIN
#include <string>

#include <qt_windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#endif
#ifdef Q_OS_MACOS
#include <CoreServices/CoreServices.h>
#endif

namespace ExternalEditor {

namespace {

// What the tests have open() do instead.
std::function<Outcome(const QString &)> &replacement() {
  static std::function<Outcome(const QString &)> function;
  return function;
}

// The system's editor: what to call it, and how to start it on a document.
struct SystemEditor {
  QString name;
  std::function<bool(const QString &path)> start;
};

#ifdef Q_OS_WIN

// One argument as Windows wants it written on a command line.
QString quoted(const QString &argument) {
  if(!argument.isEmpty() && !argument.contains(QLatin1Char(' ')) &&
     !argument.contains(QLatin1Char('\t')) &&
     !argument.contains(QLatin1Char('"')))
    return argument;
  // Backslashes count only before a quote, where each is written twice.
  QString out(QLatin1Char('"'));
  qsizetype slashes = 0;
  for(const QChar c : argument) {
    if(c == QLatin1Char('\\')) {
      ++slashes;
      continue;
    }
    if(c == QLatin1Char('"'))
      out += QString(slashes * 2 + 1, QLatin1Char('\\'));
    else out += QString(slashes, QLatin1Char('\\'));
    out += c;
    slashes = 0;
  }
  return out + QString(slashes * 2, QLatin1Char('\\')) + QLatin1Char('"');
}

// Start a program the way the Run box does. That finds what starting it
// directly doesn't: a program known to Windows by its name alone, and a
// script, which is how "code" is installed.
bool startThroughShell(const Command &command) {
  QStringList arguments;
  for(const QString &argument : command.arguments)
    arguments << quoted(argument);
  const std::wstring program =
      QDir::toNativeSeparators(command.program).toStdWString();
  const std::wstring parameters =
      arguments.join(QLatin1Char(' ')).toStdWString();
  SHELLEXECUTEINFOW info = {};
  info.cbSize = sizeof(info);
  info.fMask = SEE_MASK_FLAG_NO_UI;  // mdv says so itself if it fails
  info.lpFile = program.c_str();
  info.lpParameters = parameters.c_str();
  info.nShow = SW_SHOWNORMAL;
  return ShellExecuteExW(&info) != FALSE;
}

#endif

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)

// Started from an AppImage, mdv is pointed at the Qt plugins inside it. A
// program that uses the system's Qt would load those too, and not start.
QProcessEnvironment environmentForOthers() {
  QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
  const QString inside = environment.value(QStringLiteral("APPDIR"));
  if(inside.isEmpty()) return environment;
  for(const auto keys = environment.keys(); const QString &key : keys)
    if(key.startsWith(QLatin1String("QT_")) &&
       environment.value(key).startsWith(inside))
      environment.remove(key);
  return environment;
}

#endif

// Start a program and leave it running. What it prints goes nowhere, and so
// not to the terminal mdv was started from.
bool start(const Command &command) {
  if(command.program.isEmpty()) return false;
  QProcess process;
  process.setProgram(command.program);
  process.setArguments(command.arguments);
  process.setStandardInputFile(QProcess::nullDevice());
  process.setStandardOutputFile(QProcess::nullDevice());
  process.setStandardErrorFile(QProcess::nullDevice());
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
  process.setProcessEnvironment(environmentForOthers());
#endif
#ifdef Q_OS_WIN
  return process.startDetached() || startThroughShell(command);
#else
  return process.startDetached();
#endif
}

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)

// mdv's own desktop file, which opens Markdown too.
constexpr QLatin1String kOwnDesktopFile("dev.gesslar.mdv.desktop");

using KeyFile = QHash<QString, QHash<QString, QString>>;

// A desktop file or a list of associations: groups of "key=value" lines,
// each group under its "[Name]".
KeyFile readKeyFile(const QString &path) {
  KeyFile groups;
  QFile file(path);
  if(!file.open(QIODevice::ReadOnly)) return groups;
  QString group;
  while(!file.atEnd()) {
    const QString line = QString::fromUtf8(file.readLine()).trimmed();
    if(line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
    if(line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
      group = line.mid(1, line.size() - 2);
      continue;
    }
    const qsizetype equals = line.indexOf(QLatin1Char('='));
    if(equals <= 0) continue;
    const QString key = line.left(equals).trimmed();
    // "Name[de]" is the same in another language; the plain one will do.
    if(key.contains(QLatin1Char('['))) continue;
    groups[group].insert(key, line.mid(equals + 1).trimmed());
  }
  return groups;
}

// "a.desktop;b.desktop;" as a list.
QStringList listed(const QString &value) {
  return value.split(QLatin1Char(';'), Qt::SkipEmptyParts);
}

// A value as it reads, with "\s" a space and "\\" one backslash.
QString unescaped(const QString &value) {
  QString out;
  out.reserve(value.size());
  for(qsizetype i = 0; i < value.size(); ++i) {
    if(value.at(i) != QLatin1Char('\\') || i + 1 == value.size()) {
      out += value.at(i);
      continue;
    }
    switch(value.at(++i).unicode()) {
    case 's':
      out += QLatin1Char(' ');
      break;
    case 'n':
      out += QLatin1Char('\n');
      break;
    case 't':
      out += QLatin1Char('\t');
      break;
    case 'r':
      out += QLatin1Char('\r');
      break;
    case '\\':
      out += QLatin1Char('\\');
      break;
    default:  // not an escape: as written
      out += QLatin1Char('\\');
      out += value.at(i);
    }
  }
  return out;
}

// Exec= as its separate words. A word in double quotes can hold spaces, and
// a backslash in there keeps the character after it.
QStringList execWords(const QString &exec) {
  QStringList words;
  QString word;
  bool inWord = false;
  bool inQuotes = false;
  for(qsizetype i = 0; i < exec.size(); ++i) {
    const QChar c = exec.at(i);
    if(inQuotes) {
      if(c == QLatin1Char('"')) inQuotes = false;
      else if(c == QLatin1Char('\\') && i + 1 < exec.size())
        word += exec.at(++i);
      else word += c;
    } else if(c == QLatin1Char('"')) {
      inQuotes = true;
      inWord = true;
    } else if(c.isSpace()) {
      if(inWord) words << word;
      word.clear();
      inWord = false;
    } else {
      word += c;
      inWord = true;
    }
  }
  if(inWord) words << word;
  return words;
}

// Where a desktop file is, by its id. "kde-kate.desktop" can be kate.desktop
// in a folder named kde.
QString desktopFileIn(const QString &folder, const QString &id) {
  QString direct = folder + QLatin1Char('/') + id;
  if(QFileInfo(direct).isFile()) return direct;
  for(qsizetype dash = id.indexOf(QLatin1Char('-')); dash > 0;
      dash = id.indexOf(QLatin1Char('-'), dash + 1)) {
    const QString inside = folder + QLatin1Char('/') + id.left(dash);
    if(!QFileInfo(inside).isDir()) continue;
    const QString found = desktopFileIn(inside, id.mid(dash + 1));
    if(!found.isEmpty()) return found;
  }
  return {};
}

QString desktopFile(const QString &id, const DesktopDirs &dirs) {
  for(const QString &data : dirs.data) {
    const QString found =
        desktopFileIn(data + QLatin1String("/applications"), id);
    if(!found.isEmpty()) return found;
  }
  return {};
}

// The types a desktop file says it opens.
QStringList typesOf(const QString &file) {
  return listed(readKeyFile(file)
                    .value(QStringLiteral("Desktop Entry"))
                    .value(QStringLiteral("MimeType")));
}

// A program that is there to be started.
bool installed(const QString &program) {
  return !QStandardPaths::findExecutable(program).isEmpty();
}

// Something mdv can start, and that isn't mdv.
bool usable(const DesktopEntry &entry) {
  if(!entry.application || entry.hidden || entry.terminal) return false;
  if(entry.id == kOwnDesktopFile) return false;
  if(!entry.tryExec.isEmpty() && !installed(entry.tryExec)) return false;
  const QString program = desktopCommand(entry, QString()).program;
  if(!installed(program)) return false;
  return QFileInfo(QStandardPaths::findExecutable(program))
             .canonicalFilePath() !=
         QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
}

std::optional<SystemEditor> systemEditor() {
  // Every document mdv shows is Markdown, whatever its file is called.
  const QMimeType markdown =
      QMimeDatabase().mimeTypeForName(QStringLiteral("text/markdown"));
  QStringList types{QStringLiteral("text/markdown")};
  if(markdown.isValid()) types << markdown.aliases();
  types.removeDuplicates();
  const std::optional<DesktopEntry> entry =
      desktopEditor(types, DesktopDirs::ofSystem());
  if(!entry) return {};
  return SystemEditor{.name = entry->name,
                      .start = [entry = *entry](const QString &path) {
                        return start(desktopCommand(entry, path));
                      }};
}

#endif

#ifdef Q_OS_WIN

// The endings Windows is asked about.
constexpr QLatin1String kMarkdown(".md");
constexpr QLatin1String kPlainText(".txt");

// One thing Windows knows about what a kind of file is opened with. Empty if
// it knows of nothing.
QString association(ASSOCSTR what, QLatin1String kind, QLatin1String verb) {
  const std::wstring ending = QString(kind).toStdWString();
  const std::wstring action = QString(verb).toStdWString();
  wchar_t text[2048];
  DWORD size = static_cast<DWORD>(std::size(text));
  // Without the flag, an ending nothing is registered for gets the "How do
  // you want to open this?" box for an answer.
  const HRESULT got =
      AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, what, ending.c_str(),
                        action.c_str(), text, &size);
  return got == S_OK ? QString::fromWCharArray(text) : QString();
}

// What Windows does to a kind of file under one of its names for doing it:
// "edit" the ".txt" kind, say.
struct ShellVerb {
  QLatin1String kind;
  QLatin1String verb;
};

std::optional<ShellVerb> editingVerb() {
  const QLatin1String edit("edit");
  const QLatin1String open("open");
  const auto has = [](QLatin1String kind, QLatin1String verb) {
    return !association(ASSOCSTR_COMMAND, kind, verb).isEmpty();
  };
  // Whether it is mdv that does it, or can't be told: then it isn't used.
  const auto mdvDoes = [](QLatin1String kind, QLatin1String verb) {
    const QString program = association(ASSOCSTR_EXECUTABLE, kind, verb);
    return program.isEmpty() ||
           QFileInfo(program).fileName().compare(QLatin1String("mdv.exe"),
                                                 Qt::CaseInsensitive) == 0;
  };
  // What Windows itself calls editing Markdown.
  if(has(kMarkdown, edit) && !mdvDoes(kMarkdown, edit))
    return ShellVerb{.kind = kMarkdown, .verb = edit};
  // Another program that opens Markdown is taken for one that edits it.
  if(has(kMarkdown, open) && !mdvDoes(kMarkdown, open))
    return ShellVerb{.kind = kMarkdown, .verb = open};
  if(has(kPlainText, edit)) return ShellVerb{.kind = kPlainText, .verb = edit};
  if(has(kPlainText, open)) return ShellVerb{.kind = kPlainText, .verb = open};
  return {};
}

std::optional<SystemEditor> systemEditor() {
  const std::optional<ShellVerb> found = editingVerb();
  if(!found) return {};
  const ShellVerb verb = *found;
  return SystemEditor{
      .name = association(ASSOCSTR_FRIENDLYAPPNAME, verb.kind, verb.verb),
      .start = [verb](const QString &path) {
        const std::wstring file = QDir::toNativeSeparators(path).toStdWString();
        const std::wstring folder =
            QDir::toNativeSeparators(QFileInfo(path).absolutePath())
                .toStdWString();
        const std::wstring kind = QString(verb.kind).toStdWString();
        const std::wstring action = QString(verb.verb).toStdWString();
        SHELLEXECUTEINFOW info = {};
        info.cbSize = sizeof(info);
        // The kind is named, so that a document called notes.txt, or with
        // no ending at all, opens in the same program as the rest. And no
        // box of Windows' own if it fails: mdv says so itself.
        info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_CLASSNAME;
        info.lpVerb = action.c_str();
        info.lpFile = file.c_str();
        info.lpClass = kind.c_str();
        info.lpDirectory = folder.c_str();
        info.nShow = SW_SHOWNORMAL;
        return ShellExecuteExW(&info) != FALSE;
      }};
}

#endif

#ifdef Q_OS_MACOS

// The app that edits a kind of file, as the path of its bundle. Empty if
// there is none.
QString editingApp(CFStringRef kind) {
  // Apple retired this in macOS 12 for a call that can't ask for an editor
  // in particular, which is the whole question here: mdv opens Markdown too,
  // as a viewer.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  const CFURLRef app =
      LSCopyDefaultApplicationURLForContentType(kind, kLSRolesEditor, nullptr);
#pragma clang diagnostic pop
  if(!app) return {};
  QString path = QUrl::fromCFURL(app).toLocalFile();
  CFRelease(app);
  while(path.endsWith(QLatin1Char('/'))) path.chop(1);
  return path;
}

std::optional<SystemEditor> systemEditor() {
  const QString open = QStringLiteral("/usr/bin/open");
  for(const CFStringRef kind :
      {CFSTR("net.daringfireball.markdown"), CFSTR("public.plain-text")}) {
    const QString app = editingApp(kind);
    // Not mdv itself, which is at <app>/Contents/MacOS.
    if(app.isEmpty() || QCoreApplication::applicationDirPath().startsWith(
                            app + QLatin1Char('/')))
      continue;
    return SystemEditor{.name = QFileInfo(app).completeBaseName(),
                        .start = [open, app](const QString &path) {
                          return start(
                              {.program = open,
                               .arguments = {QStringLiteral("-a"), app, path}});
                        }};
  }
  // "open -t" is macOS's own way to its text editor, whichever that is.
  return SystemEditor{
      .name = QString(), .start = [open](const QString &path) {
        return start(
            {.program = open, .arguments = {QStringLiteral("-t"), path}});
      }};
}

#endif

}  // namespace

bool available() {
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
  static const bool sandboxed = QFile::exists(QStringLiteral("/.flatpak-info"));
  return !sandboxed;
#else
  return true;
#endif
}

QString customKey() { return QStringLiteral("editor/custom"); }

QString commandKey() { return QStringLiteral("editor/command"); }

Command fromText(const QString &typed, const QString &path) {
  const QString text = typed.trimmed();
  if(text.isEmpty()) return {};
  // As written: the first word is the program, and quotes keep a word with
  // spaces in it whole. Nothing here guesses where a path was meant to end.
  QStringList parts = QProcess::splitCommand(text);
  if(parts.isEmpty()) return {};
  Command command;
  command.program = parts.takeFirst();
  const QString document = QDir::toNativeSeparators(path);
  const QLatin1String place("%f");
  bool placed = false;
  for(QString &part : parts) {
    if(!part.contains(place)) continue;
    // The document is one argument however it is spelled, spaces and all,
    // so quotes put around its place out of habit come off. Double ones
    // went as the command was split.
    part.replace(QLatin1String("'%f'"), place);
    part.replace(place, document);
    placed = true;
  }
  command.arguments = parts;
  if(!placed) command.arguments << document;
#ifdef Q_OS_MACOS
  // An app is a folder, and "open" is what starts one.
  if(command.program.endsWith(QLatin1String(".app")) &&
     QFileInfo(command.program).isDir()) {
    command.arguments.prepend(command.program);
    command.arguments.prepend(QStringLiteral("-a"));
    command.program = QStringLiteral("/usr/bin/open");
  }
#endif
  return command;
}

std::optional<QString> systemEditorName() {
  const std::optional<SystemEditor> editor = systemEditor();
  if(!editor) return {};
  return editor->name;
}

Outcome open(const QString &path) {
  if(replacement()) return replacement()(path);
  const QSettings settings;
  const QString typed = settings.value(customKey(), false).toBool()
                            ? settings.value(commandKey()).toString().trimmed()
                            : QString();
  if(!typed.isEmpty()) {
    const Command command = fromText(typed, path);
    if(start(command)) return {};
    return {.what = Outcome::CouldNotStart,
            .program = command.program.isEmpty() ? typed : command.program};
  }
  const std::optional<SystemEditor> editor = systemEditor();
  if(!editor) return {.what = Outcome::NoneFound, .program = QString()};
  if(editor->start(path)) return {};
  return {.what = Outcome::CouldNotStart, .program = editor->name};
}

void setOpener(std::function<Outcome(const QString &path)> opener) {
  replacement() = std::move(opener);
}

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)

std::optional<DesktopEntry> readDesktopEntry(const QString &file) {
  const KeyFile groups = readKeyFile(file);
  const auto found = groups.constFind(QStringLiteral("Desktop Entry"));
  if(found == groups.constEnd()) return {};
  const QHash<QString, QString> &keys = *found;
  const auto isTrue = [&keys](const char *key) {
    return keys.value(QLatin1String(key)) == QLatin1String("true");
  };
  DesktopEntry entry;
  entry.id = QFileInfo(file).fileName();
  entry.file = file;
  entry.name = unescaped(keys.value(QStringLiteral("Name")));
  entry.exec = keys.value(QStringLiteral("Exec"));
  entry.tryExec = unescaped(keys.value(QStringLiteral("TryExec")));
  entry.icon = unescaped(keys.value(QStringLiteral("Icon")));
  entry.categories = listed(keys.value(QStringLiteral("Categories")));
  entry.application =
      keys.value(QStringLiteral("Type")) == QLatin1String("Application");
  entry.terminal = isTrue("Terminal");
  entry.hidden = isTrue("Hidden");
  return entry;
}

Command desktopCommand(const DesktopEntry &entry, const QString &path) {
  QStringList words = execWords(unescaped(entry.exec));
  if(words.isEmpty()) return {};
  Command command;
  command.program = words.takeFirst();
  const QString url = QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
  bool placed = false;
  for(const QString &word : std::as_const(words)) {
    if(word == QLatin1String("%i")) {
      if(!entry.icon.isEmpty())
        command.arguments << QStringLiteral("--icon") << entry.icon;
      continue;
    }
    QString argument;
    bool stoodForSomething = true;
    for(qsizetype i = 0; i < word.size(); ++i) {
      if(word.at(i) != QLatin1Char('%') || i + 1 == word.size()) {
        argument += word.at(i);
        continue;
      }
      switch(word.at(++i).unicode()) {
      case '%':
        argument += QLatin1Char('%');
        break;
      case 'f':
      case 'F':
        argument += path;
        placed = true;
        break;
      case 'u':
      case 'U':
        argument += url;
        placed = true;
        break;
      case 'c':
        argument += entry.name;
        break;
      case 'k':
        argument += entry.file;
        break;
      default:  // the retired ones, which stand for nothing
        stoodForSomething = false;
      }
    }
    if(argument.isEmpty() && !stoodForSomething) continue;
    command.arguments << argument;
  }
  // A program that names no place for a file takes it last.
  if(!placed) command.arguments << path;
  return command;
}

DesktopDirs DesktopDirs::ofSystem() {
  DesktopDirs dirs;
  dirs.config =
      QStandardPaths::standardLocations(QStandardPaths::GenericConfigLocation);
  dirs.data =
      QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);
  const QStringList desktops = qEnvironmentVariable("XDG_CURRENT_DESKTOP")
                                   .split(QLatin1Char(':'), Qt::SkipEmptyParts);
  for(const QString &desktop : desktops) dirs.desktops << desktop.toLower();
  return dirs;
}

QStringList associatedApps(const QString &mimeType, const DesktopDirs &dirs) {
  // A list for this desktop alone comes before the one for all of them.
  QStringList lists;
  for(const QString &desktop : dirs.desktops)
    lists << desktop + QLatin1String("-mimeapps.list");
  lists << QStringLiteral("mimeapps.list");
  QStringList folders = dirs.config;
  for(const QString &data : dirs.data)
    folders << data + QLatin1String("/applications");

  QStringList defaults;
  QStringList others;
  // Taken off the type by a list before: what later lists say of it doesn't
  // count, as a default or as anything else.
  QStringList removed;
  const auto kept = [&removed](const QStringList &ids) {
    QStringList out;
    for(const QString &id : ids)
      if(!removed.contains(id)) out << id;
    return out;
  };
  const auto add = [&](const QStringList &ids) {
    others << kept(ids);
  };
  for(const QString &folder : std::as_const(folders)) {
    for(const QString &list : std::as_const(lists)) {
      const KeyFile groups = readKeyFile(folder + QLatin1Char('/') + list);
      defaults << kept(
          listed(groups.value(QStringLiteral("Default Applications"))
                     .value(mimeType)));
      add(listed(
          groups.value(QStringLiteral("Added Associations")).value(mimeType)));
      removed << listed(
          groups.value(QStringLiteral("Removed Associations")).value(mimeType));
    }
    // What the programs in the folder say of themselves. The system gathers
    // that into one file; where it hasn't, each program is asked.
    const QString cache = folder + QLatin1String("/mimeinfo.cache");
    if(QFileInfo::exists(cache)) {
      add(listed(readKeyFile(cache)
                     .value(QStringLiteral("MIME Cache"))
                     .value(mimeType)));
      continue;
    }
    const QStringList files = QDir(folder).entryList(
        {QStringLiteral("*.desktop")}, QDir::Files, QDir::Name);
    for(const QString &file : files)
      if(typesOf(folder + QLatin1Char('/') + file).contains(mimeType))
        add({file});
  }
  QStringList all = defaults + others;
  all.removeDuplicates();
  return all;
}

std::optional<DesktopEntry> desktopEditor(const QStringList &mimeTypes,
                                          const DesktopDirs &dirs) {
  const auto first =
      [&dirs](
          const QString &type,
          bool (*suits)(const DesktopEntry &)) -> std::optional<DesktopEntry> {
    for(const auto ids = associatedApps(type, dirs); const QString &id : ids) {
      const QString file = desktopFile(id, dirs);
      if(file.isEmpty()) continue;
      std::optional<DesktopEntry> entry = readDesktopEntry(file);
      if(!entry) continue;
      entry->id = id;
      if(usable(*entry) && suits(*entry)) return entry;
    }
    return {};
  };
  // What opens Markdown may only show it, as mdv does, and nothing says
  // which in so many words. The kind of program it calls itself is the
  // nearest thing: one for writing, and not one for looking.
  for(const QString &type : mimeTypes) {
    const auto found = first(type, [](const DesktopEntry &entry) {
      const auto is = [&entry](const char *category) {
        return entry.categories.contains(QLatin1String(category));
      };
      return (is("TextEditor") || is("WordProcessor")) && !is("Viewer");
    });
    if(found) return found;
  }
  // Plain text is opened by a great deal more, word processors included, so
  // only a text editor will do.
  return first(QStringLiteral("text/plain"), [](const DesktopEntry &entry) {
    return entry.categories.contains(QLatin1String("TextEditor"));
  });
}

#endif

}  // namespace ExternalEditor
