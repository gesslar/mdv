// Opening a document in a program that can change it (issue #227): what a
// command typed in Preferences starts, and how the system's own editor is
// found where mdv has to work that out for itself.

#include <optional>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QTest>
#include <QUrl>

#include "ExternalEditor.h"
#include "TestSupport.h"

using namespace mdvtest;
using ExternalEditor::Command;
using ExternalEditor::Outcome;

Q_DECLARE_METATYPE(ExternalEditor::Command)

class TestExternalEditor : public QObject {
  Q_OBJECT

  QString m_dir;
  int m_serial = 0;

  // Set a custom editor, as Preferences would.
  static void useCustom(const QString &command) {
    QSettings().setValue(ExternalEditor::customKey(), true);
    QSettings().setValue(ExternalEditor::commandKey(), command);
  }

  // A document's path as a program is handed it.
  static QString native(const QString &path) {
    return QDir::toNativeSeparators(path);
  }

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
  // A program that is there to be started, and its path.
  QString program(const QString &name) {
    const QString path = writeFile(m_dir + QStringLiteral("/bin"), name,
                                   QByteArrayLiteral("#!/bin/sh\n"));
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner |
                                    QFile::ExeOwner);
    return path;
  }

  // The folders a system keeps its lists in, all of them in the sandbox.
  ExternalEditor::DesktopDirs dirs() const {
    return {.config = {m_dir + QStringLiteral("/config")},
            .data = {m_dir + QStringLiteral("/home"),
                     m_dir + QStringLiteral("/system")},
            .desktops = {
              QStringLiteral("kde")
            }};
  }

  // Install a program's desktop file where the whole system would have it.
  // It opens <types>, calls itself <categories>, and is started by a
  // program that exists unless <lines> says otherwise.
  void install(const QString &id, const QString &types,
               const QString &categories, const QByteArray &lines = {}) {
    QByteArray text = "[Desktop Entry]\nType=Application\nName=" +
                      QFileInfo(id).completeBaseName().toUtf8() +
                      "\nMimeType=" + types.toUtf8() +
                      "\nCategories=" + categories.toUtf8() + "\n";
    if(!lines.contains("Exec="))
      text += "Exec=" + program(QFileInfo(id).completeBaseName()).toUtf8() +
              " %U\n";
    const QFileInfo where(m_dir + QStringLiteral("/system/applications/") + id);
    writeFile(where.absolutePath(), where.fileName(), text + lines);
  }

  // What the system gathers from the desktop files: which opens what.
  void cache(const QByteArray &lines) {
    writeFile(m_dir + QStringLiteral("/system/applications"),
              QStringLiteral("mimeinfo.cache"), "[MIME Cache]\n" + lines);
  }

  // The name of the editor found for a Markdown document, or "" for none.
  QString editorFor(const QStringList &types = {
                        QStringLiteral("text/markdown")}) const {
    const auto found = ExternalEditor::desktopEditor(types, dirs());
    return found ? found->name : QString();
  }
#endif

private slots:
  void init() {
    resetState();
    ExternalEditor::setOpener({});
    m_dir = sandbox().path() + QStringLiteral("/editor%1").arg(++m_serial);
    QDir().mkpath(m_dir);
  }

  // === A program named in Preferences ====================================

  void aTypedCommandIsTheProgramItsOptionsAndTheDocument_data() {
    QTest::addColumn<QString>("typed");
    QTest::addColumn<Command>("starts");
    const QString doc = native(QStringLiteral("/notes/to do.md"));
    const auto row = [](const char *typed, const QString &program,
                        const QStringList &arguments) {
      QTest::newRow(typed) << QString::fromLatin1(typed)
                           << Command{.program = program,
                                      .arguments = arguments};
    };
    row("kate", QStringLiteral("kate"), {doc});
    row("  code --reuse-window  ", QStringLiteral("code"),
        {QStringLiteral("--reuse-window"), doc});
    // Quotes keep a path with a space in one piece.
    row("\"/opt/my editor/run\" -n", QStringLiteral("/opt/my editor/run"),
        {QStringLiteral("-n"), doc});
    row("\"C:\\Program Files\\Ed\\ed.exe\"",
        QStringLiteral("C:\\Program Files\\Ed\\ed.exe"), {doc});
    // The document goes where %f stands, rather than last.
    row("emacsclient -c %f -a emacs", QStringLiteral("emacsclient"),
        {QStringLiteral("-c"), doc, QStringLiteral("-a"),
         QStringLiteral("emacs")});
    row("edit --file=%f", QStringLiteral("edit"),
        {QStringLiteral("--file=") + doc});
    // The document is one argument, spaces and all, with quotes or without.
    row("edit -n %f", QStringLiteral("edit"), {QStringLiteral("-n"), doc});
    row("edit -n \"%f\"", QStringLiteral("edit"), {QStringLiteral("-n"), doc});
    row("edit -n '%f'", QStringLiteral("edit"), {QStringLiteral("-n"), doc});
    row("", QString(), {});
    row("   ", QString(), {});
  }
  void aTypedCommandIsTheProgramItsOptionsAndTheDocument() {
    QFETCH(QString, typed);
    QFETCH(Command, starts);
    const Command got =
        ExternalEditor::fromText(typed, QStringLiteral("/notes/to do.md"));
    QCOMPARE(got.program, starts.program);
    QCOMPARE(got.arguments, starts.arguments);
  }

  // A command is read as written, and mdv doesn't guess where a path was
  // meant to end: in quotes it is one word, and without them it stops at
  // its first space, whether or not the file is there.
  void aPathWithSpacesIsTheProgramOnlyInQuotes() {
    const QString editor = writeFile(m_dir + QStringLiteral("/my programs"),
                                     QStringLiteral("the editor"), "x");
    const QString doc = native(QStringLiteral("/notes/to do.md"));
    Command got = ExternalEditor::fromText(QLatin1Char('"') + editor +
                                               QStringLiteral("\" -n %f -w"),
                                           QStringLiteral("/notes/to do.md"));
    QCOMPARE(got.program, editor);
    QCOMPARE(got.arguments,
             (QStringList{QStringLiteral("-n"), doc, QStringLiteral("-w")}));
    // Quotes around the document out of habit change nothing.
    got = ExternalEditor::fromText(QLatin1Char('"') + editor +
                                       QStringLiteral("\" -n \"%f\""),
                                   QStringLiteral("/notes/to do.md"));
    QCOMPARE(got.program, editor);
    QCOMPARE(got.arguments, (QStringList{QStringLiteral("-n"), doc}));

    // Without quotes, with options after it or alone.
    const QString first = editor.left(editor.indexOf(QLatin1Char(' ')));
    got = ExternalEditor::fromText(editor + QStringLiteral(" -n %f"),
                                   QStringLiteral("/notes/to do.md"));
    QCOMPARE(got.program, first);
    QCOMPARE(got.arguments.last(), doc);
    QCOMPARE(got.arguments.size(), 4);  // "programs/the", "editor", "-n", doc
    got = ExternalEditor::fromText(editor, QStringLiteral("/notes/to do.md"));
    QCOMPARE(got.program, first);
  }

  // "notepad" is a name for the system to look up, not a path: a file of
  // that name where mdv happens to be running is nothing to do with it.
  void aBareNameIsOneWordForTheSystemToFind() {
    writeFile(m_dir, QStringLiteral("ed tool"), "x");
    const QString before = QDir::currentPath();
    QVERIFY(QDir::setCurrent(m_dir));
    const Command got = ExternalEditor::fromText(
        QStringLiteral("ed tool %f"), QStringLiteral("/notes/to do.md"));
    QVERIFY(QDir::setCurrent(before));
    QCOMPARE(got.program, QStringLiteral("ed"));
    QCOMPARE(got.arguments,
             (QStringList{QStringLiteral("tool"),
                          native(QStringLiteral("/notes/to do.md"))}));
  }

  // Spaces all the way: in the program's path, as Browse writes it in
  // quotes, and in the document's. A script stands in for the editor and
  // makes the file it is handed.
  void aProgramAndADocumentWithSpacesInTheirPathsStart() {
#ifdef Q_OS_WIN
    const QString editor =
        writeFile(m_dir + QStringLiteral("/my programs"),
                  QStringLiteral("make it.cmd"), "@copy NUL %1 >NUL\r\n");
#else
    const QString editor =
        writeFile(m_dir + QStringLiteral("/my programs"),
                  QStringLiteral("make it"), "#!/bin/sh\n: > \"$1\"\n");
    QVERIFY(QFile::setPermissions(editor, QFile::ReadOwner | QFile::WriteOwner |
                                              QFile::ExeOwner));
#endif
    QVERIFY(QDir().mkpath(m_dir + QStringLiteral("/my notes")));
    const QString made = m_dir + QStringLiteral("/my notes/made it.md");
    useCustom(QLatin1Char('"') + QDir::toNativeSeparators(editor) +
              QStringLiteral("\" %f"));
    QCOMPARE(ExternalEditor::open(made).what, Outcome::Started);
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(made), 10000);
  }

  // How a script's command line is written for cmd, which runs on Windows
  // alone but is text anywhere.
  void aScriptsCommandLineIsWrittenForCmd_data() {
    QTest::addColumn<QStringList>("arguments");
    QTest::addColumn<QString>("written");
    const auto row = [](const char *name, const QStringList &arguments,
                        const char *written) {
      QTest::newRow(name) << arguments << QString::fromLatin1(written);
    };
    // Plain words stay bare: a script may compare them as they are.
    row("plain", {QStringLiteral("-n"), QStringLiteral("C:\\notes\\a.md")},
        "-n C:\\notes\\a.md");
    row("space", {QStringLiteral("C:\\my notes\\a.md")},
        "\"C:\\my notes\\a.md\"");
    row("ampersand", {QStringLiteral("C:\\n\\x&calc.exe&.md")},
        "\"C:\\n\\x&calc.exe&.md\"");
    row("caret, brackets", {QStringLiteral("a^b(c).md")}, "\"a^b(c).md\"");
    row("variable", {QStringLiteral("100%TEMP%.md")},
        "\"100%%cd:~,%TEMP%%cd:~,%.md\"");
    row("empty", {QString()}, "\"\"");
    row("ends in a backslash", {QStringLiteral("C:\\dir\\")},
        "\"C:\\dir\\\\\"");
    row("quotes", {QStringLiteral("say \"hi\"")}, "\"say \"\"hi\"\"\"");
  }
  void aScriptsCommandLineIsWrittenForCmd() {
    QFETCH(QStringList, arguments);
    QFETCH(QString, written);
    QCOMPARE(ExternalEditor::batchCommandLine(
                 QStringLiteral("C:\\my tools\\ed.cmd"), arguments),
             QStringLiteral("/e:ON /v:OFF /d /c \"\"C:\\my tools\\ed.cmd\" ") +
                 written + QLatin1Char('"'));
  }

  // A line break would end the command and start another.
  void aScriptIsNotStartedOnWhatCantBeWrittenForCmd() {
    const QString script = QStringLiteral("C:\\tools\\ed.cmd");
    QCOMPARE(ExternalEditor::batchCommandLine(
                 script, {QStringLiteral("a.md\ncalc.exe")}),
             QString());
    QCOMPARE(ExternalEditor::batchCommandLine(
                 script, {QStringLiteral("a.md\rcalc.exe")}),
             QString());
    QCOMPARE(ExternalEditor::batchCommandLine(
                 QStringLiteral("C:\\tools\\e\"d.cmd"), {}),
             QString());
  }

#ifdef Q_OS_WIN
  // A bare name is looked for on the folder list and nowhere else: not in
  // the folder mdv is running in, which can be the document's own.
  void aNameIsFoundOnTheFolderListAndNotBesideTheDocument() {
    const QString listed = m_dir + QStringLiteral("/on the list");
    const QString wanted = writeFile(
        listed, QStringLiteral("mdv-test-editor.cmd"), "@copy NUL %1 >NUL\r\n");
    writeFile(m_dir, QStringLiteral("mdv-test-planted.cmd"),
              "@copy NUL %1 >NUL\r\n");
    const QByteArray path = qgetenv("PATH");
    qputenv("PATH",
            QDir::toNativeSeparators(listed).toLocal8Bit() + ';' + path);
    const QString before = QDir::currentPath();
    QVERIFY(QDir::setCurrent(m_dir));
    const QString found =
        ExternalEditor::locatedProgram(QStringLiteral("mdv-test-editor"));
    const QString planted =
        ExternalEditor::locatedProgram(QStringLiteral("mdv-test-planted"));
    const QString made = m_dir + QStringLiteral("/made.md");
    useCustom(QStringLiteral("mdv-test-planted %f"));
    const Outcome::What refused = ExternalEditor::open(made).what;
    QTest::qWait(500);
    const bool plantedRan = QFile::exists(made);
    useCustom(QStringLiteral("mdv-test-editor %f"));
    const Outcome::What started = ExternalEditor::open(made).what;
    QVERIFY(QDir::setCurrent(before));
    qputenv("PATH", path);

    QCOMPARE(found, QDir::toNativeSeparators(wanted));
    QCOMPARE(planted, QString());
    QCOMPARE(refused, Outcome::CouldNotStart);
    QVERIFY(!plantedRan);
    QCOMPARE(started, Outcome::Started);
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(made), 10000);
  }

  void aProgramsPathIsTakenAsItStands() {
    const QString script = writeFile(m_dir + QStringLiteral("/my tools"),
                                     QStringLiteral("ed.cmd"), "@rem\r\n");
    const QString native = QDir::toNativeSeparators(script);
    QCOMPARE(ExternalEditor::locatedProgram(native), native);
    // Without its ending, as the Run box takes it. Windows lists the
    // endings in capitals, and doesn't tell the two apart.
    QCOMPARE(ExternalEditor::locatedProgram(native.chopped(4)).toLower(),
             native.toLower());
    QCOMPARE(ExternalEditor::locatedProgram(native + QStringLiteral("x")),
             QString());
    // Not a full path: from where it would be looked for is anyone's guess.
    const QString before = QDir::currentPath();
    QVERIFY(QDir::setCurrent(m_dir));
    const QString relative =
        ExternalEditor::locatedProgram(QStringLiteral("my tools\\ed.cmd"));
    QVERIFY(QDir::setCurrent(before));
    QCOMPARE(relative, QString());
  }

  // "notepad++" is on no folder list: it says in the registry where it is.
  void aNameAProgramRegisteredIsFound() {
    const QString paths = QStringLiteral(
        "HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\"
        "App Paths");
    const QSettings registry(paths, QSettings::NativeFormat);
    for(const QString &name : registry.childGroups()) {
      if(!name.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)) continue;
      // One that only the registry knows, so that this is what found it.
      if(!QStandardPaths::findExecutable(name).isEmpty()) continue;
      QString path = registry.value(name + QStringLiteral("/.")).toString();
      if(path.contains(QLatin1Char('%')) || path.isEmpty()) continue;
      path.remove(QLatin1Char('"'));
      if(!QFileInfo(path).isFile()) continue;
      QCOMPARE(ExternalEditor::locatedProgram(name.chopped(4)).toLower(),
               QDir::toNativeSeparators(path).toLower());
      return;
    }
    QSKIP("no program on this system is known by name alone");
  }

  // "code" on Windows is a script, and a script is read by cmd, to which
  // "&", "%" and more mean something. A document can be called anything a
  // file can, and its name is still only a name: the script is handed it
  // whole, and nothing in it is run.
  void aScriptIsHandedADocumentsNameWhatevertIsCalled_data() {
    QTest::addColumn<QString>("name");
    const auto row = [](const char *name) {
      QTest::newRow(name) << QString::fromLatin1(name);
    };
    row("plain.md");
    row("R&D.md");
    row("two words & more.md");
    // Would make a folder called "pwned" where mdv is running.
    row("x&md;pwned&.md");
    row("%OS%&md;pwned&.md");
    row("100%TEMP%.md");
    row("50%.md");
    row("a^b.md");
    row("(notes).md");
    row("!TEMP!.md");
    row("a,b;c=d.md");
    row("it's.md");
  }
  void aScriptIsHandedADocumentsNameWhatevertIsCalled() {
    QFETCH(QString, name);
    const QString editor =
        writeFile(m_dir + QStringLiteral("/programs"),
                  QStringLiteral("make-it.cmd"), "@copy NUL %1 >NUL\r\n");
    const QString made = m_dir + QLatin1Char('/') + name;
    const QString before = QDir::currentPath();
    QVERIFY(QDir::setCurrent(m_dir));
    useCustom(QDir::toNativeSeparators(editor) + QStringLiteral(" %f"));
    const Outcome::What what = ExternalEditor::open(made).what;
    QTest::qWait(1500);  // time for anything in the name to be run, too
    QVERIFY(QDir::setCurrent(before));
    QCOMPARE(what, Outcome::Started);
    QVERIFY2(!QFileInfo::exists(m_dir + QStringLiteral("/pwned")),
             "part of the document's name was run as a command");
    QVERIFY(QFile::exists(made));
    // And by the name it has, not one with a variable filled in.
    QVERIFY(QDir(m_dir).entryList(QDir::Files).contains(name));
  }
#endif

  // The real thing, with a program every system has standing in for the
  // editor: it makes the file it is handed.
  void theTypedProgramIsStartedOnTheDocument() {
    const QString made = m_dir + QStringLiteral("/made.md");
#ifdef Q_OS_WIN
    useCustom(QStringLiteral("cmd /c copy NUL"));
#else
    useCustom(QStringLiteral("touch"));
#endif
    QVERIFY(!QFile::exists(made));
    QCOMPARE(ExternalEditor::open(made).what, Outcome::Started);
    QTRY_VERIFY(QFile::exists(made));
  }

  // The command stays in Preferences while the system's editor is in use,
  // and is not the one to start then.
  void aCommandIsInUseOnlyWhileACustomEditorIsChosen() {
    QCOMPARE(ExternalEditor::customCommand(), QString());
    QSettings().setValue(ExternalEditor::commandKey(), QStringLiteral("kate"));
    QCOMPARE(ExternalEditor::customCommand(), QString());
    QSettings().setValue(ExternalEditor::customKey(), true);
    QCOMPARE(ExternalEditor::customCommand(), QStringLiteral("kate"));
    QSettings().setValue(ExternalEditor::commandKey(), QStringLiteral("  "));
    QCOMPARE(ExternalEditor::customCommand(), QString());
    QSettings().setValue(ExternalEditor::customKey(), false);
    QSettings().setValue(ExternalEditor::commandKey(), QStringLiteral("kate"));
    QCOMPARE(ExternalEditor::customCommand(), QString());
  }

  // A Mac app is started through "open", which opens the document and
  // hands the app only what follows "--args".
  void aMacAppGetsItsOptionsAfterTheDocument() {
    const QString app = QStringLiteral("/Applications/My Editor.app");
    const QString doc = QStringLiteral("/notes/to do.md");
    const QString open = QStringLiteral("/usr/bin/open");
    const QString a = QStringLiteral("-a");
    Command got = ExternalEditor::appCommand(app, {doc}, doc);
    QCOMPARE(got.program, open);
    QCOMPARE(got.arguments, (QStringList{a, app, doc}));
    // Wherever the document was asked for, it is what "open" opens.
    got = ExternalEditor::appCommand(
        app, {QStringLiteral("--reuse-window"), doc, QStringLiteral("-w")},
        doc);
    QCOMPARE(got.arguments, (QStringList{a, app, doc, QStringLiteral("--args"),
                                         QStringLiteral("--reuse-window"),
                                         QStringLiteral("-w")}));
    // Inside an option, it is the app's to read.
    const QString option = QStringLiteral("--file=") + doc;
    got = ExternalEditor::appCommand(app, {option}, doc);
    QCOMPARE(got.arguments,
             (QStringList{a, app, QStringLiteral("--args"), option}));
  }

  void aProgramThatIsntThereIsReported() {
    const QString missing =
        native(m_dir + QStringLiteral("/no-such-editor.exe"));
    useCustom(missing);
    const Outcome outcome =
        ExternalEditor::open(m_dir + QStringLiteral("/a.md"));
    QCOMPARE(outcome.what, Outcome::CouldNotStart);
    QCOMPARE(outcome.program, missing);
  }

  // What every other test file relies on to start nothing.
  void theTestsCanStandInForTheEditor() {
    QStringList asked;
    ExternalEditor::setOpener([&asked](const QString &path) {
      asked << path;
      return Outcome{.what = Outcome::NoneFound, .program = QString()};
    });
    QCOMPARE(ExternalEditor::open(QStringLiteral("/notes/a.md")).what,
             Outcome::NoneFound);
    QCOMPARE(asked, QStringList{QStringLiteral("/notes/a.md")});
    ExternalEditor::setOpener({});
  }

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
  // Notepad and TextEdit come with the system, so there is always one.
  void theSystemHasAnEditor() {
    QVERIFY(ExternalEditor::systemEditorName().has_value());
  }
#endif

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)

  // === Desktop files =====================================================

  void aDesktopFileIsRead() {
    const QString file =
        writeFile(m_dir, QStringLiteral("org.example.Write.desktop"),
                  "# A comment\n"
                  "[Desktop Entry]\n"
                  "Type=Application\n"
                  "Name=Write\n"
                  "Name[de]=Schreiben\n"
                  "Exec = write --new-window %U\n"
                  "TryExec=write\n"
                  "Icon=org.example.Write\n"
                  "Categories=Qt;Utility;TextEditor;\n"
                  "Terminal=false\n"
                  "\n"
                  "[Desktop Action new]\n"
                  "Name=New Document\n"
                  "Exec=write --blank\n");
    const auto read = ExternalEditor::readDesktopEntry(file);
    QVERIFY(read);
    const ExternalEditor::DesktopEntry entry =
        read.value_or(ExternalEditor::DesktopEntry{});
    QCOMPARE(entry.id, QStringLiteral("org.example.Write.desktop"));
    QCOMPARE(entry.file, file);
    QCOMPARE(entry.name, QStringLiteral("Write"));
    QCOMPARE(entry.exec, QStringLiteral("write --new-window %U"));
    QCOMPARE(entry.tryExec, QStringLiteral("write"));
    QCOMPARE(entry.icon, QStringLiteral("org.example.Write"));
    QCOMPARE(entry.categories,
             (QStringList{QStringLiteral("Qt"), QStringLiteral("Utility"),
                          QStringLiteral("TextEditor")}));
    QVERIFY(entry.application);
    QVERIFY(!entry.terminal);
    QVERIFY(!entry.hidden);
  }

  void aFileThatIsntADesktopFileIsNothing() {
    QVERIFY(!ExternalEditor::readDesktopEntry(m_dir + QStringLiteral("/none")));
    QVERIFY(!ExternalEditor::readDesktopEntry(
        writeFile(m_dir, QStringLiteral("x.desktop"), "[Other]\nName=x\n")));
  }

  void execIsFilledInForTheDocument_data() {
    QTest::addColumn<QString>("exec");
    QTest::addColumn<Command>("starts");
    const QString doc = QStringLiteral("/notes/to do.md");
    const QString url = QStringLiteral("file:///notes/to%20do.md");
    const auto row = [](const char *exec, const QString &program,
                        const QStringList &arguments) {
      QTest::newRow(exec) << QString::fromLatin1(exec)
                          << Command{.program = program,
                                     .arguments = arguments};
    };
    const QString write = QStringLiteral("write");
    row("write %f", write, {doc});
    row("write %F", write, {doc});
    row("write %u", write, {url});
    row("write %U", write, {url});
    // No place named for a file: it goes last.
    row("write --new-window", write, {QStringLiteral("--new-window"), doc});
    row("write --file=%f", write, {QStringLiteral("--file=") + doc});
    // The icon is two words, the name one, and the file's own place one.
    row("write %i --title %c --from %k %f", write,
        {QStringLiteral("--icon"), QStringLiteral("write-icon"),
         QStringLiteral("--title"), QStringLiteral("Write It"),
         QStringLiteral("--from"), QStringLiteral("/apps/write.desktop"), doc});
    // Retired codes stand for nothing, and leave no empty word behind.
    row("write %m %v %f", write, {doc});
    row("write --zoom=100%% %f", write, {QStringLiteral("--zoom=100%"), doc});
    // Quotes keep a word together, and a backslash in them a quote.
    row("\"/opt/my editor/run\" \"--title=a \\\"b\\\"\" %f",
        QStringLiteral("/opt/my editor/run"),
        {QStringLiteral("--title=a \"b\""), doc});
    // As Flatpak writes them.
    row("/usr/bin/flatpak run --file-forwarding org.example.Write @@u %U @@",
        QStringLiteral("/usr/bin/flatpak"),
        {QStringLiteral("run"), QStringLiteral("--file-forwarding"),
         QStringLiteral("org.example.Write"), QStringLiteral("@@u"), url,
         QStringLiteral("@@")});
    row("", QString(), {});
  }
  void execIsFilledInForTheDocument() {
    QFETCH(QString, exec);
    QFETCH(Command, starts);
    ExternalEditor::DesktopEntry entry;
    entry.file = QStringLiteral("/apps/write.desktop");
    entry.name = QStringLiteral("Write It");
    entry.icon = QStringLiteral("write-icon");
    entry.exec = exec;
    const Command got = ExternalEditor::desktopCommand(
        entry, QStringLiteral("/notes/to do.md"));
    QCOMPARE(got.program, starts.program);
    QCOMPARE(got.arguments, starts.arguments);
  }

  // === Which program opens what ==========================================

  // The reader's own choices come before the system's, a list for this
  // desktop before the one for all, and a default before the rest.
  void theProgramsForATypeComeMostPreferredFirst() {
    const QString config = m_dir + QStringLiteral("/config");
    writeFile(config, QStringLiteral("mimeapps.list"),
              "[Default Applications]\n"
              "text/markdown=chosen.desktop;\n"
              "text/plain=other.desktop;\n"
              "[Added Associations]\n"
              "text/markdown=added.desktop;\n"
              "[Removed Associations]\n"
              "text/markdown=unwanted.desktop;\n");
    writeFile(config, QStringLiteral("kde-mimeapps.list"),
              "[Default Applications]\n"
              "text/markdown=chosen-on-kde.desktop;\n");
    // Another desktop's list is not this one's.
    writeFile(config, QStringLiteral("gnome-mimeapps.list"),
              "[Default Applications]\n"
              "text/markdown=chosen-on-gnome.desktop;\n");
    writeFile(m_dir + QStringLiteral("/system/applications"),
              QStringLiteral("mimeapps.list"),
              "[Default Applications]\n"
              "text/markdown=system-default.desktop;\n");
    cache("text/markdown=cached.desktop;unwanted.desktop;added.desktop;\n"
          "text/plain=plain.desktop;\n");
    // A folder nothing was gathered from: each program there is asked.
    const QString home = m_dir + QStringLiteral("/home/applications");
    writeFile(home, QStringLiteral("loose.desktop"),
              "[Desktop Entry]\nMimeType=text/plain;text/markdown;\n");
    writeFile(home, QStringLiteral("unrelated.desktop"),
              "[Desktop Entry]\nMimeType=text/plain;\n");

    QCOMPARE(
        ExternalEditor::associatedApps(QStringLiteral("text/markdown"), dirs()),
        (QStringList{QStringLiteral("chosen-on-kde.desktop"),
                     QStringLiteral("chosen.desktop"),
                     QStringLiteral("system-default.desktop"),
                     QStringLiteral("added.desktop"),
                     QStringLiteral("loose.desktop"),
                     QStringLiteral("cached.desktop")}));
    QCOMPARE(
        ExternalEditor::associatedApps(QStringLiteral("image/png"), dirs()),
        QStringList());
  }

  // Taken off Markdown by the reader: a list further down that names it as
  // the default doesn't bring it back.
  void aProgramTakenOffATypeIsNoDefaultFurtherDown() {
    writeFile(m_dir + QStringLiteral("/config"),
              QStringLiteral("mimeapps.list"),
              "[Removed Associations]\n"
              "text/markdown=unwanted.desktop;\n");
    writeFile(m_dir + QStringLiteral("/system/applications"),
              QStringLiteral("mimeapps.list"),
              "[Default Applications]\n"
              "text/markdown=unwanted.desktop;kept.desktop;\n");
    cache("text/markdown=unwanted.desktop;cached.desktop;\n");
    QCOMPARE(
        ExternalEditor::associatedApps(QStringLiteral("text/markdown"), dirs()),
        (QStringList{QStringLiteral("kept.desktop"),
                     QStringLiteral("cached.desktop")}));

    // In the list that makes it the default, it is one.
    writeFile(m_dir + QStringLiteral("/config"),
              QStringLiteral("mimeapps.list"),
              "[Default Applications]\n"
              "text/markdown=unwanted.desktop;\n"
              "[Removed Associations]\n"
              "text/markdown=unwanted.desktop;\n");
    const QStringList apps =
        ExternalEditor::associatedApps(QStringLiteral("text/markdown"), dirs());
    QVERIFY(!apps.isEmpty());
    QCOMPARE(apps.constFirst(), QStringLiteral("unwanted.desktop"));
  }

  // Where the system has gathered no list of what opens what, each program
  // is asked, those in folders inside too.
  void withNoListGatheredProgramsInFoldersInsideAreFoundToo() {
    install(QStringLiteral("kde/write.desktop"),
            QStringLiteral("text/markdown;"), QStringLiteral("TextEditor;"));
    install(QStringLiteral("plain.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("TextEditor;"));
    // The settings folder is read for its lists and is not a place for
    // programs: a desktop file there, as one started at login is, is no
    // editor, and nothing under it is gone through.
    writeFile(m_dir + QStringLiteral("/config/autostart"),
              QStringLiteral("starter.desktop"),
              "[Desktop Entry]\nType=Application\nName=starter\n"
              "MimeType=text/markdown;\nCategories=TextEditor;\n"
              "Exec=/bin/true %U\n");
    writeFile(m_dir + QStringLiteral("/config"),
              QStringLiteral("loose.desktop"),
              "[Desktop Entry]\nType=Application\nName=loose\n"
              "MimeType=text/markdown;\nCategories=TextEditor;\n"
              "Exec=/bin/true %U\n");
    QCOMPARE(
        ExternalEditor::associatedApps(QStringLiteral("text/markdown"), dirs()),
        QStringList{QStringLiteral("kde-write.desktop")});
    QCOMPARE(editorFor(), QStringLiteral("write"));
  }

  // === Which of them is the editor =======================================

  // mdv opens Markdown and so does another viewer; the one that writes it
  // is the editor, though it is nobody's default.
  void anEditorForMarkdownIsChosenOverItsViewers() {
    install(QStringLiteral("dev.gesslar.mdv.desktop"),
            QStringLiteral("text/markdown;"), QStringLiteral("Office;"));
    install(QStringLiteral("viewer.desktop"), QStringLiteral("text/markdown;"),
            QStringLiteral("Qt;Graphics;Viewer;"));
    install(QStringLiteral("markdown-writer.desktop"),
            QStringLiteral("text/markdown;text/plain;"),
            QStringLiteral("Qt;Office;WordProcessor;"));
    install(QStringLiteral("notepad.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("Utility;TextEditor;"));
    writeFile(m_dir + QStringLiteral("/config"),
              QStringLiteral("mimeapps.list"),
              "[Default Applications]\n"
              "text/markdown=dev.gesslar.mdv.desktop;\n"
              "text/plain=notepad.desktop;\n");
    cache("text/markdown=dev.gesslar.mdv.desktop;viewer.desktop;"
          "markdown-writer.desktop;\n"
          "text/plain=markdown-writer.desktop;notepad.desktop;\n");
    QCOMPARE(editorFor(), QStringLiteral("markdown-writer"));
  }

  // The usual case: nothing but mdv opens Markdown.
  void withNoEditorForMarkdownItIsTheOneForPlainText() {
    install(QStringLiteral("dev.gesslar.mdv.desktop"),
            QStringLiteral("text/markdown;"), QStringLiteral("Office;"));
    install(QStringLiteral("notepad.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("Utility;TextEditor;"));
    install(QStringLiteral("other-editor.desktop"),
            QStringLiteral("text/plain;"), QStringLiteral("TextEditor;"));
    writeFile(m_dir + QStringLiteral("/config"),
              QStringLiteral("mimeapps.list"),
              "[Default Applications]\ntext/plain=notepad.desktop;\n");
    cache("text/markdown=dev.gesslar.mdv.desktop;\n"
          "text/plain=other-editor.desktop;notepad.desktop;\n");
    QCOMPARE(editorFor(), QStringLiteral("notepad"));
  }

  // A word processor opens plain text too, and so does a document viewer.
  void forPlainTextOnlyATextEditorWillDo() {
    install(QStringLiteral("office.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("Office;WordProcessor;"));
    install(QStringLiteral("viewer.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("Graphics;Viewer;"));
    install(QStringLiteral("notepad.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("Utility;TextEditor;"));
    cache("text/plain=office.desktop;viewer.desktop;notepad.desktop;\n");
    QCOMPARE(editorFor(), QStringLiteral("notepad"));
  }

  // Markdown goes by an older name as well.
  void anEditorForMarkdownsOtherNameCounts() {
    install(QStringLiteral("old-writer.desktop"),
            QStringLiteral("text/x-markdown;"), QStringLiteral("TextEditor;"));
    install(QStringLiteral("notepad.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("TextEditor;"));
    cache("text/x-markdown=old-writer.desktop;\n"
          "text/plain=notepad.desktop;\n");
    QCOMPARE(editorFor({QStringLiteral("text/markdown"),
                        QStringLiteral("text/x-markdown")}),
             QStringLiteral("old-writer"));
  }

  void aProgramThatCantBeStartedIsPassedOver_data() {
    QTest::addColumn<QByteArray>("lines");
    // mdv has no terminal to run it in.
    QTest::newRow("terminal") << QByteArrayLiteral("Terminal=true\n");
    // Hidden is how a desktop file says its program was removed.
    QTest::newRow("hidden") << QByteArrayLiteral("Hidden=true\n");
    QTest::newRow("gone") << QByteArrayLiteral("Exec=/nowhere/editor %f\n");
    QTest::newRow("no Exec") << QByteArrayLiteral("Exec=\n");
    QTest::newRow("TryExec gone")
        << QByteArrayLiteral("TryExec=/nowhere/editor\n");
    QTest::newRow("not a program") << QByteArrayLiteral("Type=Link\n");
  }
  void aProgramThatCantBeStartedIsPassedOver() {
    QFETCH(QByteArray, lines);
    // "Type=" a second time takes the place of the first.
    install(QStringLiteral("first.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("TextEditor;"), lines);
    install(QStringLiteral("second.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("TextEditor;"));
    cache("text/plain=first.desktop;second.desktop;\n");
    QCOMPARE(editorFor(), QStringLiteral("second"));
  }

  // "kde-write.desktop" is write.desktop in a folder named kde.
  void aProgramInASubfolderIsFound() {
    install(QStringLiteral("kde/write.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("TextEditor;"));
    cache("text/plain=kde-write.desktop;\n");
    const auto editor = ExternalEditor::desktopEditor({}, dirs());
    QVERIFY(editor);
    const ExternalEditor::DesktopEntry found =
        editor.value_or(ExternalEditor::DesktopEntry{});
    QCOMPARE(found.id, QStringLiteral("kde-write.desktop"));
    QCOMPARE(found.name, QStringLiteral("write"));
  }

  void aSystemWithNoEditorHasNone() {
    install(QStringLiteral("dev.gesslar.mdv.desktop"),
            QStringLiteral("text/markdown;"), QStringLiteral("Office;"));
    cache("text/markdown=dev.gesslar.mdv.desktop;\n");
    QCOMPARE(editorFor(), QString());
  }

  // The editor found is what is started, on the document.
  void theEditorFoundIsStartedOnTheDocument() {
    install(QStringLiteral("notepad.desktop"), QStringLiteral("text/plain;"),
            QStringLiteral("TextEditor;"));
    cache("text/plain=notepad.desktop;\n");
    const auto editor = ExternalEditor::desktopEditor({}, dirs());
    QVERIFY(editor);
    const ExternalEditor::DesktopEntry found =
        editor.value_or(ExternalEditor::DesktopEntry{});
    const Command starts =
        ExternalEditor::desktopCommand(found, QStringLiteral("/notes/a.md"));
    QCOMPARE(starts.program, m_dir + QStringLiteral("/bin/notepad"));
    QCOMPARE(starts.arguments,
             QStringList{QStringLiteral("file:///notes/a.md")});
  }

#endif
};

MDV_TEST_MAIN(TestExternalEditor)
#include "tst_externaleditor.moc"
