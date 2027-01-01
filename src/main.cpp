#include <functional>

#include <QApplication>
#include <QCommandLineParser>
#include <QFileOpenEvent>
#include <QIcon>

#ifndef Q_OS_MACOS
#include "EmojiFont.h"
#include "FilePath.h"
#endif
#include "MainWindow.h"

namespace {

// macOS doesn't put a clicked file on the command line: it starts mdv, or finds
// it running, and sends the file as an event. Other systems never send one.
class Application : public QApplication {
public:
  using QApplication::QApplication;
  std::function<void(const QString &)> openFile;

protected:
  bool event(QEvent *e) override {
    if(e->type() == QEvent::FileOpen && openFile) {
      const QString path = static_cast<QFileOpenEvent *>(e)->file();
      if(!path.isEmpty()) {
        openFile(path);
        return true;
      }
    }
    return QApplication::event(e);
  }
};

}  // namespace

int main(int argc, char *argv[]) {
  Application app(argc, argv);

  // Identity comes from CMake (MDV_* compile defs, see CMakeLists.txt), so the
  // version lives in exactly one place: project(VERSION) there.
  QCoreApplication::setOrganizationName(MDV_ORG);
  QCoreApplication::setApplicationName(MDV_APP);
  QCoreApplication::setApplicationVersion(MDV_VERSION);

  // Window icon for X11 title bars, Windows, and macOS. On Wayland this does
  // NOT drive the dock/taskbar icon — that comes from a .desktop file whose
  // basename matches the app_id set below (see
  // resources/dev.gesslar.mdv.desktop).
  Application::setWindowIcon(QIcon(QStringLiteral(":/icons/mdv.png")));
  QGuiApplication::setDesktopFileName(QStringLiteral("dev.gesslar.mdv"));

#ifndef Q_OS_MACOS
  EmojiFont::install();
#endif

  QCommandLineParser parser;
  parser.setApplicationDescription("An offline Markdown viewer.");
  parser.addHelpOption();
  parser.addVersionOption();
  parser.addPositionalArgument("file", "Markdown file to open.", "[file...]");
  const QCommandLineOption fullScreen(
      QStringLiteral("fullscreen"),
      "Show the last file in full screen. Esc or F11 leaves it.");
  parser.addOption(fullScreen);
  parser.process(app);

  MainWindow window;
  app.openFile = [&window](const QString &path) {
    window.openFile(path);
    // It may be in the Dock, or behind other windows.
    window.setWindowState(window.windowState() & ~Qt::WindowMinimized);
    window.raise();
    window.activateWindow();
  };

  const QStringList args = parser.positionalArguments();
  // From the start, rather than as an ordinary window first.
  if(parser.isSet(fullScreen) && !args.isEmpty()) window.setFullScreen(true);
  window.show();

  DocumentView *shown = nullptr;
  for(const QString &arg : args) {
    // "notes.md#intro" opens notes.md at its heading "intro".
    const mdv::FileAndPlace file = mdv::fileAndPlace(arg);
    if(DocumentView *doc = window.openFile(file.path, file.place)) shown = doc;
  }
  // Nothing to fill the screen with.
  if(!shown) window.setFullScreen(false);

  return Application::exec();
}
