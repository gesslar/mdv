#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>

#ifndef Q_OS_MACOS
#include "EmojiFont.h"
#endif
#include "MainWindow.h"

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);

  // Identity comes from CMake (MDV_* compile defs, see CMakeLists.txt), so the
  // version lives in exactly one place: project(VERSION) there.
  QCoreApplication::setOrganizationName(MDV_ORG);
  QCoreApplication::setApplicationName(MDV_APP);
  QCoreApplication::setApplicationVersion(MDV_VERSION);

  // Window icon for X11 title bars, Windows, and macOS. On Wayland this does
  // NOT drive the dock/taskbar icon — that comes from a .desktop file whose
  // basename matches the app_id set below (see
  // resources/dev.gesslar.mdv.desktop).
  app.setWindowIcon(QIcon(QStringLiteral(":/icons/mdv.png")));
  QGuiApplication::setDesktopFileName(QStringLiteral("dev.gesslar.mdv"));

#ifndef Q_OS_MACOS
  EmojiFont::install();
#endif

  QCommandLineParser parser;
  parser.setApplicationDescription("An offline Markdown viewer.");
  parser.addHelpOption();
  parser.addVersionOption();
  parser.addPositionalArgument("file", "Markdown file to open.", "[file]");
  parser.process(app);

  MainWindow window;
  window.show();

  const QStringList args = parser.positionalArguments();
  for(const QString &path : args) window.openFile(path);

  return app.exec();
}
