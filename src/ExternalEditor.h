#pragma once

#include <functional>
#include <optional>

#include <QString>
#include <QStringList>

// Opening a document in a program that can change it, which mdv can't. The
// program is the one named in Preferences, or else the one the system has for
// editing Markdown, or else the one it has for plain text.
namespace ExternalEditor {

// A program and what it is started with.
struct Command {
  QString program;
  QStringList arguments;
  bool operator==(const Command &) const = default;
};

// How opening a document went.
struct Outcome {
  enum What {
    Started,
    NoneFound,      // nothing in Preferences, and the system has none
    CouldNotStart,  // `program` is what didn't start
  };
  What what = Started;
  QString program;
};

// Whether mdv can start other programs at all. Inside a Flatpak it can't:
// the programs are outside the sandbox.
bool available();

// The settings' keys. One says whether a program of the reader's choosing is
// used in place of the system's. The other is the command typed for it, which
// is kept while the system's is in use.
QString customKey();
QString commandKey();

// What a typed command starts for a document: the program, its options, and
// the document where "%f" stands, or last if it stands nowhere. The command
// is read as written: its first word is the program, by name or by path, and
// a path with spaces in it is one word only in double quotes. The document
// is always one argument, whatever its path and with quotes or without.
Command fromText(const QString &typed, const QString &path);

// The custom command in use: what was typed in Preferences, or empty while
// the system's editor is the one chosen, whatever is kept there.
QString customCommand();

// What starts a Mac app on a document with some options, through "open":
// the document is what "open" is to open, and the options go to the app.
// <arguments> is a command's, with the document where it was asked for.
Command appCommand(const QString &app, const QStringList &arguments,
                   const QString &document);

// What follows "cmd.exe" on the command line that runs a batch script (.cmd
// or .bat) on some arguments. cmd reads that line before the script does,
// and "&", "%", "^" and more mean something to it, so it is written for each
// argument to reach the script as it is, a document's name included. Empty
// if that can't be done: an argument with a line break in it.
QString batchCommandLine(const QString &script, const QStringList &arguments);

#ifdef Q_OS_WIN
// Where the program that a typed command names is, by its full path: a path
// as it stands, and a bare name on the folder list (PATH) or among the
// programs Windows knows by name. Never in the folder mdv happens to be
// running in. Empty if it isn't found.
QString locatedProgram(const QString &typed);
#endif

// The system's editor by name ("KWrite", "Notepad"), for Preferences to show.
// Nothing if it has none, and empty for one that goes without a name.
std::optional<QString> systemEditorName();

// Open the document for editing.
Outcome open(const QString &path);

// For the tests: what open() does instead, so that no program is started.
// An empty function puts the real one back.
void setOpener(std::function<Outcome(const QString &path)> opener);

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
// --- Linux and the like, where programs describe themselves in desktop
// files and the system keeps lists of which opens what. Here for the tests.

// The parts of a desktop file that matter here.
struct DesktopEntry {
  QString id;    // "org.kde.kwrite.desktop"
  QString file;  // where it was read from
  QString name;
  QString exec;  // Exec=, as written
  QString tryExec;
  QString icon;
  QStringList categories;
  bool application = false;  // Type=Application
  bool terminal = false;     // runs in a terminal, which mdv doesn't have
  bool hidden = false;       // as good as uninstalled
};

// Read a desktop file. Nothing if it can't be read.
std::optional<DesktopEntry> readDesktopEntry(const QString &file);

// What the entry's Exec= starts for a document. Its program is empty if
// Exec= is.
Command desktopCommand(const DesktopEntry &entry, const QString &path);

// Where the system keeps its lists, most preferred first.
struct DesktopDirs {
  QStringList config;    // $XDG_CONFIG_HOME, then $XDG_CONFIG_DIRS
  QStringList data;      // $XDG_DATA_HOME, then $XDG_DATA_DIRS
  QStringList desktops;  // $XDG_CURRENT_DESKTOP, in lower case
  static DesktopDirs ofSystem();
};

// The desktop files that open a type, most preferred first: the defaults,
// then the rest.
QStringList associatedApps(const QString &mimeType, const DesktopDirs &dirs);

// The editor for a document of these types, which are the document's own
// and other names for it. An editor that opens one of them comes first, and
// then one for plain text.
std::optional<DesktopEntry> desktopEditor(const QStringList &mimeTypes,
                                          const DesktopDirs &dirs);
#endif

}  // namespace ExternalEditor
