#pragma once

// Shared scaffolding for the mdv test suite.
//
// MDV_TEST_MAIN(TestClass) replaces QTEST_MAIN: it sandboxes the process
// before QApplication exists, so nothing a test does can read or write the
// developer's real settings, recent-files list, or imported themes.

#include <QAbstractButton>
#include <QApplication>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QMessageBox>
#include <QPoint>
#include <QPointF>
#include <QProxyStyle>
#include <QSettings>
#include <QStandardPaths>
#include <QString>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWidget>

#include "ContentTheme.h"
#include "UserGrammars.h"

namespace mdvtest {

// One throwaway directory per test process; removed when the process exits.
inline QTemporaryDir &sandbox() {
  static QTemporaryDir dir;
  return dir;
}

// Point every per-user location at the sandbox. Must run before QApplication
// is constructed (the XDG variables are read once).
inline QtMessageHandler g_previousHandler = nullptr;

inline void quietPlatformChatter(QtMsgType type, const QMessageLogContext &ctx,
                                 const QString &msg) {
  if(msg.contains(QLatin1String("propagateSizeHints"))) return;
  if(g_previousHandler) g_previousHandler(type, ctx, msg);
}

inline void prepareEnvironment(const char *appName) {
  if(qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    qputenv("QT_QPA_PLATFORM", "offscreen");
#ifdef Q_OS_WIN
  // The official Qt builds' offscreen platform reads fonts from files and
  // looks only in Qt's own lib/fonts, which is empty ("Qt no longer ships
  // fonts"). With no fonts text has no width, so anything that measures or
  // clicks on text fails. Point it at the fonts Windows installs.
  if(qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) {
    QByteArray root = qgetenv("SystemRoot");
    if(root.isEmpty()) root = "C:\\Windows";
    qputenv("QT_QPA_FONTDIR", root + "\\Fonts");
  }
#endif

  const QString root = sandbox().path();
  qputenv("XDG_CONFIG_HOME", (root + QStringLiteral("/config")).toUtf8());
  qputenv("XDG_DATA_HOME", (root + QStringLiteral("/data")).toUtf8());
  qputenv("XDG_CACHE_HOME", (root + QStringLiteral("/cache")).toUtf8());
#ifndef Q_OS_LINUX
  // No XDG off Linux; Qt's test mode moves the standard paths to a "qttest"
  // location instead. That location is fixed per user, not per run — the
  // per-process organization name below is what keeps runs apart there, and
  // removeLeftovers() is what cleans it up.
  QStandardPaths::setTestModeEnabled(true);
#endif

  // The app constructs `QSettings s;` everywhere, which follows the default
  // format — so this also keeps Windows runs out of the registry.
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                     root + QStringLiteral("/settings"));

  // Unique per process, so two runs at once (or a run that died) can never
  // see or delete each other's themes, whatever the platform does with paths.
  QCoreApplication::setOrganizationName(
      QStringLiteral("mdv-tests-%1").arg(QCoreApplication::applicationPid()));
  QCoreApplication::setApplicationName(QString::fromLatin1(appName));
}

// Off Linux the per-user locations live outside the sandbox directory, so
// they are not removed with it. Delete this run's own folders; on Linux there
// is nothing to do. Only ever removes a folder named after this process.
inline void removeLeftovers() {
#ifndef Q_OS_LINUX
  const QString org = QCoreApplication::organizationName();
  if(!org.startsWith(QStringLiteral("mdv-tests-"))) return;
  for(const auto where :
      {QStandardPaths::AppDataLocation, QStandardPaths::AppLocalDataLocation,
       QStandardPaths::AppConfigLocation, QStandardPaths::CacheLocation}) {
    QDir dir(QStandardPaths::writableLocation(where));  // .../<org>/<app>
    if(dir.cdUp() && dir.dirName() == org) dir.removeRecursively();
  }
#endif
}

// The platform's style with animations turned off, as in the system settings.
// Every test runs with it, so a jump lands at once; a test about the animation
// itself calls setAnimations(true).
class TestStyle : public QProxyStyle {
public:
  static inline bool animations = false;
  // Whether a click in a scrollbar's track goes to that spot, or by a page.
  static inline bool trackClicksGoThere = false;
  int styleHint(StyleHint hint, const QStyleOption *option,
                const QWidget *widget, QStyleHintReturn *data) const override {
    if(hint == SH_Widget_Animation_Duration) return animations ? 200 : 0;
    if(hint == SH_ScrollBar_LeftClickAbsolutePosition)
      return trackClicksGoThere ? 1 : 0;
    return QProxyStyle::styleHint(hint, option, widget, data);
  }
};
inline void setAnimations(bool on) { TestStyle::animations = on; }

// Gives the application the style above. The application owns it from here
// and deletes it, which the analyzer can't see into Qt to know.
// NOLINTBEGIN(clang-analyzer-cplusplus.NewDeleteLeaks)
inline void useTestStyle() { QApplication::setStyle(new TestStyle); }
// NOLINTEND(clang-analyzer-cplusplus.NewDeleteLeaks)

// Wipe persisted state between test cases: all settings, all imported themes
// and grammars, and the active theme back to the default.
inline void resetState() {
  // Chain in front of Qt Test's own message handler (installed once the run
  // has started, which is why this happens here and not in main()).
  if(!g_previousHandler)
    g_previousHandler = qInstallMessageHandler(quietPlatformChatter);
  QSettings().clear();
  setAnimations(false);
  TestStyle::trackClicksGoThere = false;
  // Belt and braces: only ever delete inside a directory that is recognisably
  // the test sandbox.
  for(const QString &dir :
      {ContentTheme::userThemesDir(), UserGrammars::dir()}) {
    if(dir.contains(QStringLiteral("mdv-tests"))) QDir(dir).removeRecursively();
  }
  UserGrammars::refresh();
  ContentTheme::active().reload();
}

// Position argument for a hand-built QDragEnterEvent / QDragMoveEvent. Qt 6.12
// added constructors taking QPointF and deprecated the QPoint ones; earlier
// versions only have QPoint. Passing dragPos(p) compiles cleanly on both.
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
inline QPointF dragPos(const QPoint &p) { return {p}; }
#else
inline QPoint dragPos(const QPoint &p) { return p; }
#endif

// Absolute path of a document in tests/fixtures/ (see its README). Fails the
// run at once if the file is missing, rather than letting a test open nothing.
inline QString fixture(const QString &name) {
  const QString path = QDir(QStringLiteral(MDV_FIXTURES_DIR)).filePath(name);
  if(!QFileInfo::exists(path)) qFatal("missing fixture %s", qPrintable(path));
  return path;
}

// Write a UTF-8 text file and return its absolute path.
inline QString writeFile(const QString &dir, const QString &name,
                         const QByteArray &content) {
  QDir().mkpath(dir);
  const QString path = QDir(dir).filePath(name);
  QFile f(path);
  if(!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    qFatal("could not write %s", qPrintable(path));
  f.write(content);
  f.close();
  return path;
}

// The app reports some failures with a modal QMessageBox, which would block a
// test forever. Arm this *before* triggering the action: when a message box
// appears it is answered with `button`, and `*seen` (if given) is set.
inline void answerNextMessageBox(QMessageBox::StandardButton button,
                                 bool *seen = nullptr,
                                 QString *text = nullptr) {
  auto *timer = new QTimer(qApp);
  timer->setInterval(10);
  auto *ticks = new int(0);
  QObject::connect(timer, &QTimer::timeout, qApp, [=] {
    auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
    if(box) {
      if(seen) *seen = true;
      if(text) *text = box->text();
      timer->stop();
      timer->deleteLater();
      delete ticks;
      // Press the real button: the static QMessageBox helpers report which
      // button was clicked, not the dialog's result code.
      if(auto *b = box->button(button)) b->click();
      else box->done(button);
      return;
    }
    if(++*ticks > 500) {  // 5 s: nothing appeared; stop looking
      timer->stop();
      timer->deleteLater();
      delete ticks;
    }
  });
  timer->start();
}

// Run `act` on the next modal dialog of type T that appears (within 5 s).
// Arm it *before* the action that opens the dialog, because that action
// blocks until the dialog closes.
template <typename T, typename F>
inline void onNextModal(const F &act, bool *seen = nullptr) {
  auto *timer = new QTimer(qApp);
  timer->setInterval(10);
  auto *ticks = new int(0);
  QObject::connect(timer, &QTimer::timeout, qApp, [=] {
    auto *dialog = qobject_cast<T *>(QApplication::activeModalWidget());
    if(dialog) {
      if(seen) *seen = true;
      timer->stop();
      timer->deleteLater();
      delete ticks;
      act(dialog);
      return;
    }
    if(++*ticks > 500) {
      timer->stop();
      timer->deleteLater();
      delete ticks;
    }
  });
  timer->start();
}

// Answer the next "choose a file" dialog with `path` (empty = Cancel).
inline void answerNextFileDialog(const QString &path, bool *seen = nullptr) {
  onNextModal<QFileDialog>(
      [path](QFileDialog *dialog) {
        if(path.isEmpty()) {
          dialog->reject();
          return;
        }
        // Type the full path into the name box, as a user could. (Selecting
        // the file in the list instead depends on the folder having finished
        // loading in the background, which is a race.)
        if(auto *name =
               dialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit")))
          name->setText(QFileInfo(path).absoluteFilePath());
        else dialog->selectFile(path);
        static_cast<QDialog *>(dialog)->accept();
        if(dialog->isVisible()) dialog->reject();  // never leave it blocking
      },
      seen);
}

// Show a widget at a known size and let its first layout pass finish.
inline void showSized(QWidget *w, int width = 900, int height = 600) {
  w->resize(width, height);
  w->show();
  QVERIFY(QTest::qWaitForWindowExposed(w));
  QTest::qWait(50);
}

}  // namespace mdvtest

#define MDV_TEST_MAIN(TestClass)                                               \
  int main(int argc, char **argv) {                                            \
    mdvtest::prepareEnvironment(#TestClass);                                   \
    QApplication app(argc, argv);                                              \
    mdvtest::useTestStyle();                                                   \
    TestClass tc;                                                              \
    const int result = QTest::qExec(&tc, argc, argv);                          \
    mdvtest::removeLeftovers();                                                \
    return result;                                                             \
  }
