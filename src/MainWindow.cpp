#include "MainWindow.h"

#include <functional>

#include <QAction>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPalette>
#include <QProcess>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStyleHints>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <ranges>

#include "AboutDialog.h"
#include "ChromeStyle.h"
#include "CodiconFont.h"
#include "ContentTheme.h"
#include "DocumentView.h"
#include "EditorArea.h"
#include "EditorGroup.h"
#include "ExternalEditor.h"
#include "FilePath.h"
#include "FindBar.h"
#include "Labels.h"
#include "OutlinePanel.h"
#include "PreferencesDialog.h"
#include "WindowsChrome.h"

namespace {

// The button in the status bar that shows where the document is kept. Its
// text is the whole path, for a screen reader and for what clicking it
// copies; what it draws is as much of that as there is room for, whole
// folders dropped from the front (mdv::elidedPath()). It asks for the room
// the whole path needs and makes do with less, so that the bar's other
// things are never pushed out of the window.
class PathButton : public QToolButton {
public:
  using QToolButton::QToolButton;

  // Called for a click with the middle button, which a button otherwise
  // takes no notice of.
  std::function<void()> middleClicked;

  QSize minimumSizeHint() const override {
    QSize least = QToolButton::sizeHint();
    least.setWidth(least.width() - fontMetrics().horizontalAdvance(shown()) +
                   fontMetrics().horizontalAdvance(QStringLiteral("\u2026")));
    return least;
  }

protected:
  void mousePressEvent(QMouseEvent *e) override {
    // A button lets any press but the left one go by, to whatever is under
    // it. The middle one is kept, so that its release comes here too.
    if(e->button() == Qt::MiddleButton) {
      e->accept();
      return;
    }
    QToolButton::mousePressEvent(e);
  }

  void mouseReleaseEvent(QMouseEvent *e) override {
    if(e->button() != Qt::MiddleButton) {
      QToolButton::mouseReleaseEvent(e);
      return;
    }
    e->accept();
    // A click is a press and a release in one place: let go elsewhere, it
    // was thought better of.
    if(middleClicked && rect().contains(e->position().toPoint()))
      middleClicked();
  }

  void paintEvent(QPaintEvent *) override {
    QStylePainter painter(this);
    QStyleOptionToolButton option;
    initStyleOption(&option);
    // What the style leaves for the text: its own padding is the difference
    // between the size it asks for and the text it asked for it with.
    const int around = QToolButton::sizeHint().width() -
                       fontMetrics().horizontalAdvance(shown());
    const QString fits =
        mdv::elidedPath(shown(), fontMetrics(), width() - around);
    option.text = literalLabel(fits);
    // A button centres its text. Drawn only as wide as the text needs, it
    // starts at the left, and lights up under the pointer no wider than that.
    option.rect.setWidth(
        std::min(width(), around + fontMetrics().horizontalAdvance(fits)));
    painter.drawComplexControl(QStyle::CC_ToolButton, option);
  }

private:
  // The text as it reads: text() has each "&" doubled, to show as one.
  QString shown() const {
    return text().replace(QLatin1String("&&"), QLatin1String("&"));
  }
};

// Calls a function when the watched widget's font changes.
class FontChangeWatcher : public QObject {
public:
  FontChangeWatcher(std::function<void()> onChange, QObject *parent)
      : QObject(parent), m_onChange(std::move(onChange)) {}

protected:
  bool eventFilter(QObject *watched, QEvent *e) override {
    if(e->type() == QEvent::FontChange) m_onChange();
    return QObject::eventFilter(watched, e);
  }

private:
  std::function<void()> m_onChange;
};

constexpr int kRecentFilesLimit = 10;
constexpr const char *kRecentFilesKey = "recentFiles";

// What the tests have revealInFileManager() do instead.
std::function<void(const QString &)> &folderOpener() {
  static std::function<void(const QString &)> function;
  return function;
}

// Open the platform file manager with the file highlighted. Windows/macOS can
// select the file itself; elsewhere we fall back to opening its folder.
void revealInFileManager(const QString &path) {
  if(folderOpener()) {
    folderOpener()(path);
    return;
  }
  const QFileInfo info(path);
  // With the file gone there is nothing to point at, but the folder still
  // opens.
  if(!info.exists()) {
    QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
    return;
  }
#ifdef Q_OS_WIN
  // The switch and the path as two arguments. As one, a path with a space in
  // it has quotes put around the whole of it, switch included, and Explorer
  // takes that for something it can't make sense of and opens Documents.
  QProcess::startDetached(QStringLiteral("explorer.exe"),
                          {QStringLiteral("/select,"),
                           QDir::toNativeSeparators(info.absoluteFilePath())});
#elif defined(Q_OS_MACOS)
  QProcess::startDetached(QStringLiteral("open"),
                          {QStringLiteral("-R"), info.absoluteFilePath()});
#else
  QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
#endif
}
}  // namespace

void MainWindow::setFolderOpener(
    std::function<void(const QString &path)> opener) {
  folderOpener() = std::move(opener);
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
  setWindowTitle(tr("mdv"));
  resize(900, 600);

  m_area = new EditorArea(this);
  connect(m_area, &EditorArea::currentDocumentChanged, this,
          &MainWindow::onCurrentDocumentChanged);
  connect(m_area, &EditorArea::filesDropped, this,
          [this](const QStringList &paths) {
            for(const QString &p : paths) openFile(p);
          });
  // A local-file link clicked in a document opens as a new tab (and lands in
  // Recent Files) through the same path as any other open.
  connect(m_area, &EditorArea::openFileRequested, this,
          [this](const QString &path, const QString &place) {
            openFile(path, place);
          });

  // A middle click on a page asks for its document in an editor.
  connect(m_area, &EditorArea::editRequested, this, &MainWindow::editFile);

  // Catch-all for drops that miss the EditorArea (menubar, status bar,
  // any chrome). Drops anywhere on the window get routed to the
  // currently active group via openFile().
  setAcceptDrops(true);

  auto *fileMenu = new QMenu(tr("&File"), this);

  auto *openAction = fileMenu->addAction(tr("&Open..."));
  openAction->setShortcut(QKeySequence::Open);
  connect(openAction, &QAction::triggered, this, &MainWindow::onOpen);

  m_recentMenu = fileMenu->addMenu(tr("Open &Recent"));
  // Reopen All lives in the Recent submenu, which is rebuilt on every show, so
  // the action itself is made once here and added to the window as well: its
  // shortcut then works whether or not the menu is open.
  m_reopenAllAction = new QAction(tr("Reopen &All"), this);
  m_reopenAllAction->setShortcut(QKeySequence(tr("Ctrl+Shift+T")));
  connect(m_reopenAllAction, &QAction::triggered, this,
          &MainWindow::reopenAllRecent);
  addAction(m_reopenAllAction);
  // QMenu suppresses per-action tooltips by default; opt in so each entry's
  // full path tooltip actually shows.
  m_recentMenu->setToolTipsVisible(true);
  // Rebuild on demand so the menu reflects the current list even if it
  // was changed via openFile / Clear since the menu was last shown.
  connect(m_recentMenu, &QMenu::aboutToShow, this,
          &MainWindow::rebuildRecentMenu);

  // mdv only shows a document. This hands it to a program that changes it;
  // mdv then shows each save as it happens.
  if(ExternalEditor::available()) {
    m_editAction = fileMenu->addAction(tr("Open in &Editor"));
    m_editAction->setShortcut(QKeySequence(tr("Ctrl+Shift+E")));
    m_editAction->setEnabled(false);
    connect(m_editAction, &QAction::triggered, this, [this] {
      if(auto *doc = m_area->currentDocument(); doc && !doc->isBundled())
        editFile(doc->filePath());
    });
  }

  fileMenu->addSeparator();

  m_closeTabAction = fileMenu->addAction(tr("&Close Tab"));
  // Keep the platform-standard Close keys (Ctrl+F4 on Windows) and add Ctrl+W,
  // which Windows doesn't bind by default but everyone reaches for.
  QList<QKeySequence> closeKeys =
      QKeySequence::keyBindings(QKeySequence::Close);
  if(const QKeySequence ctrlW(Qt::CTRL | Qt::Key_W); !closeKeys.contains(ctrlW))
    closeKeys.append(ctrlW);
  m_closeTabAction->setShortcuts(closeKeys);
  connect(m_closeTabAction, &QAction::triggered, this,
          &MainWindow::onCloseCurrentTab);

  m_closeGroupAction = fileMenu->addAction(tr("Close All in &Group"));
  m_closeGroupAction->setShortcut(QKeySequence(tr("Ctrl+Shift+W")));
  connect(m_closeGroupAction, &QAction::triggered, this,
          &MainWindow::onCloseAllInActive);

  m_closeAllAction = fileMenu->addAction(tr("Close &All Tabs"));
  m_closeAllAction->setShortcut(QKeySequence(tr("Ctrl+Alt+Shift+W")));
  connect(m_closeAllAction, &QAction::triggered, this,
          &MainWindow::onCloseAllEverywhere);

  m_reopenAction = fileMenu->addAction(tr("Reopen Closed &Tab"));
  m_reopenAction->setShortcut(QKeySequence(tr("Ctrl+T")));
  connect(m_reopenAction, &QAction::triggered, this,
          &MainWindow::onReopenClosed);

  fileMenu->addSeparator();

  // Preferences sits in its own group just above Quit, for anyone who looks
  // for it in a menu; Ctrl+, opens it too.
  // The action is also added to the window itself so the shortcut works
  // whether or not the menu has ever been shown.
  auto *prefsAction = new QAction(tr("&Preferences..."), this);
  // QKeySequence::Preferences only carries a key on macOS (Cmd+,). Everywhere
  // else the platform defines none, so name Ctrl+, ourselves — Qt maps "Ctrl"
  // to Cmd on macOS, so this one sequence is right on all three.
  prefsAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma));
  // The roles move these three into the app menu on macOS; elsewhere they
  // do nothing.
  prefsAction->setMenuRole(QAction::PreferencesRole);
  connect(prefsAction, &QAction::triggered, this, &MainWindow::onPreferences);
  addAction(prefsAction);
  fileMenu->addAction(prefsAction);

  m_area->setHints(
      {{.text = tr("Open a Document"), .action = openAction},
       {.text = tr("Reopen All Documents"), .action = m_reopenAllAction},
       {.text = tr("Open Preferences"), .action = prefsAction}});

  fileMenu->addSeparator();

  auto *quitAction = fileMenu->addAction(tr("&Quit"));
  quitAction->setShortcut(QKeySequence::Quit);
  quitAction->setMenuRole(QAction::QuitRole);
  connect(quitAction, &QAction::triggered, this, &QWidget::close);

  // Refresh the context-dependent actions (close family, reopen, recent) each
  // time the menu opens, so no-op items show greyed instead of clickable.
  connect(fileMenu, &QMenu::aboutToShow, this,
          &MainWindow::updateFileMenuState);
  // Also refresh on document changes: disabling a QAction disables its
  // shortcut too, so if we only updated on menu-open, Ctrl+W could stay dead
  // after opening a file until the File menu was next shown. This keeps the
  // shortcuts in step with the actual open/close/switch state.
  connect(m_area, &EditorArea::currentDocumentChanged, this,
          &MainWindow::updateFileMenuState);
  // Closing a tab that isn't the current one changes neither the current
  // document nor the pin state, so nothing above fires — but it does make
  // "Reopen Closed Tab" possible, and its shortcut only works while the action
  // is enabled.
  connect(m_area, &EditorArea::closedTabsChanged, this,
          &MainWindow::updateFileMenuState);
  // Pin/unpin doesn't change the current document, but it flips whether the
  // bulk closes have anything to act on — refresh on it too.
  connect(m_area, &EditorArea::pinStateChanged, this,
          &MainWindow::updateFileMenuState);

  loadRecentFiles();
  rebuildRecentMenu();

  auto *viewMenu = new QMenu(tr("&View"), this);

  m_reloadAction = viewMenu->addAction(tr("Re&load"));
  m_reloadAction->setShortcuts(
      {QKeySequence(Qt::CTRL | Qt::Key_R), QKeySequence(Qt::Key_F5)});
  m_reloadAction->setEnabled(false);
  connect(m_reloadAction, &QAction::triggered, this, [this] {
    if(auto *doc = m_area->currentDocument()) doc->reload();
  });
  viewMenu->addSeparator();

  auto *splitRightAction = viewMenu->addAction(tr("Split &Right"));
  splitRightAction->setShortcut(QKeySequence(tr("Ctrl+\\")));
  connect(splitRightAction, &QAction::triggered, this,
          &MainWindow::onSplitRight);

  auto *splitDownAction = viewMenu->addAction(tr("Split &Down"));
  splitDownAction->setShortcut(QKeySequence(tr("Ctrl+Shift+\\")));
  connect(splitDownAction, &QAction::triggered, this, &MainWindow::onSplitDown);

  m_pinAction = viewMenu->addAction(tr("&Pin Tab"));
  m_pinAction->setCheckable(true);
  m_pinAction->setShortcut(QKeySequence(Qt::Key_F8));
  connect(m_pinAction, &QAction::toggled, this, [this](bool on) {
    if(auto *doc = m_area->currentDocument()) doc->setPinned(on);
  });
  syncPinAction(m_area->currentDocument());

  // Tab navigation / reordering shortcuts. No menu items — these are
  // pure keyboard affordances that everybody-expects. addAction() puts
  // them in scope for the window's shortcut context without showing them
  // anywhere visible.
  auto bindShortcut = [this](const QString &name, const QString &keys,
                             void (MainWindow::*slot)()) {
    auto *action = new QAction(name, this);
    action->setShortcut(QKeySequence(keys));
    connect(action, &QAction::triggered, this, slot);
    addAction(action);
  };
  bindShortcut(tr("Next Tab"), tr("Ctrl+PgDown"), &MainWindow::onNextTab);
  bindShortcut(tr("Previous Tab"), tr("Ctrl+PgUp"), &MainWindow::onPreviousTab);
  bindShortcut(tr("Move Tab Right"), tr("Ctrl+Shift+PgDown"),
               &MainWindow::onMoveTabRight);
  bindShortcut(tr("Move Tab Left"), tr("Ctrl+Shift+PgUp"),
               &MainWindow::onMoveTabLeft);

  // Persistent status text lives in a normal status-bar widget, not a
  // showMessage() temporary. Hovering a menu posts an (empty) status-tip
  // message that would overwrite a temporary and never restore it; a normal
  // widget is merely hidden under any temporary message and reappears once
  // the menu closes.
  auto *pathButton = new PathButton(this);
  // The middle button opens the folder the document is in, as the menu's
  // Open Containing Folder does, and like it only while there is one.
  pathButton->middleClicked = [this] {
    if(m_currentPath.isEmpty()) return;
    if(!QFileInfo(m_currentPath).dir().exists()) return;
    revealInFileManager(m_currentPath);
  };
  m_statusButton = pathButton;
  m_statusButton->setObjectName(QStringLiteral("documentPath"));
  m_statusButton->setText(tr("No file open."));
  m_statusButton->setEnabled(false);
  m_statusButton->setAutoRaise(true);
  m_statusButton->setFocusPolicy(Qt::NoFocus);
  m_statusButton->setCursor(Qt::PointingHandCursor);
  m_statusButton->setContextMenuPolicy(Qt::CustomContextMenu);
  // The Windows style draws a sunken frame around status-bar items; clear it
  // so the button sits flush. The button itself is flat with a theme-agnostic
  // grey hover wash (matching the tab buttons) and a little left pad.
  refreshStatusBarStyle();
  connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this,
          [this](Qt::ColorScheme) {
            // On Windows colorSchemeChanged fires *before* Qt swaps the
            // palette, so refreshing inline would re-read the old (light)
            // colors. Defer to the next event-loop turn, once the swap lands.
            QTimer::singleShot(0, this, [this] {
              refreshStatusBarStyle();
            });
            // When following the system scheme, the active content theme
            // tracks it — reload and re-render every open document. This reads
            // colorScheme() directly (not the palette), so it's fine inline.
            if(ContentTheme::followsSystem()) onPreferencesApplied();
          });
  // All the room the bar has left over, and no more: see PathButton.
  statusBar()->addWidget(m_statusButton, 1);

  // Left-click copies the full path; the temporary status message reappears as
  // the button once it times out.
  connect(m_statusButton, &QToolButton::clicked, this, [this] {
    if(m_currentPath.isEmpty()) return;
    QGuiApplication::clipboard()->setText(m_currentPath);
    statusBar()->showMessage(tr("Path copied to clipboard"), 1500);
  });
  connect(m_statusButton, &QWidget::customContextMenuRequested, this,
          [this](const QPoint &pos) {
            if(m_currentPath.isEmpty()) return;
            QMenu menu;
            QAction *copy = menu.addAction(tr("Copy Path"));
            QAction *reveal = menu.addAction(tr("Open Containing Folder"));
            reveal->setEnabled(QFileInfo(m_currentPath).dir().exists());
            QAction *chosen = menu.exec(m_statusButton->mapToGlobal(pos));
            if(chosen == copy) {
              QGuiApplication::clipboard()->setText(m_currentPath);
              statusBar()->showMessage(tr("Path copied to clipboard"), 1500);
            } else if(chosen == reveal) {
              revealInFileManager(m_currentPath);
            }
          });

  auto *helpMenu = new QMenu(tr("&Help"), this);
  auto *helpAction = helpMenu->addAction(tr("mdv &Help"));
  helpAction->setShortcut(QKeySequence::HelpContents);
  connect(helpAction, &QAction::triggered, this, [this] {
    openFile(QStringLiteral(":/help/help.md"));
  });
  helpMenu->addSeparator();
  auto *aboutAction = helpMenu->addAction(tr("&About mdv"));
  aboutAction->setMenuRole(QAction::AboutRole);
  connect(aboutAction, &QAction::triggered, this, [this] {
    AboutDialog dialog(this);
    dialog.exec();
    if(dialog.noticesAsked())
      openFile(QString::fromLatin1(AboutDialog::noticesPath()));
  });

  // The system draws the window's frame. On macOS the menu bar is the one at
  // the top of the screen, and Qt moves Preferences, About and Quit into the
  // app menu by their menu roles (set above).
  menuBar()->addMenu(fileMenu);
  menuBar()->addMenu(viewMenu);
  menuBar()->addMenu(helpMenu);
  setCentralWidget(m_area);

  // Let the frame follow the dark theme on Windows.
  applyWindowsChrome(this);

  // The outline lives inside each DocumentView (so split groups toggle it
  // independently); this menu item just flips the active document's copy and
  // mirrors its state. syncOutlineAction() keeps it pointed at the active doc.
  viewMenu->addSeparator();
  m_outlineAction = viewMenu->addAction(tr("Show &Outline"));
  m_outlineAction->setCheckable(true);
  m_outlineAction->setShortcut(QKeySequence(Qt::Key_F9));
  connect(m_outlineAction, &QAction::toggled, this, [this](bool on) {
    if(auto *doc = m_area->currentDocument()) doc->setOutlineVisible(on);
  });
  syncOutlineAction(m_area->currentDocument());

  // The front matter panel at the top of the page, on the same terms.
  m_propertiesAction = viewMenu->addAction(tr("Show Prop&erties"));
  m_propertiesAction->setCheckable(true);
  connect(m_propertiesAction, &QAction::toggled, this, [this](bool on) {
    if(auto *doc = m_area->currentDocument()) doc->setPropertiesVisible(on);
  });
  syncPropertiesAction(m_area->currentDocument());

  // Zoom acts on the active document, like Ctrl+wheel. The actions are also
  // added to the window itself so their shortcuts work while the View menu is
  // closed.
  viewMenu->addSeparator();
  m_zoomInAction = viewMenu->addAction(tr("Zoom &In"));
  m_zoomInAction->setShortcuts(
      {QKeySequence::ZoomIn, QKeySequence(tr("Ctrl+="))});
  m_zoomOutAction = viewMenu->addAction(tr("Zoom &Out"));
  m_zoomOutAction->setShortcut(QKeySequence::ZoomOut);
  m_zoomResetAction = viewMenu->addAction(tr("&Reset Zoom"));
  m_zoomResetAction->setShortcut(QKeySequence(tr("Ctrl+0")));
  addAction(m_zoomInAction);
  addAction(m_zoomOutAction);
  addAction(m_zoomResetAction);
  connect(m_zoomInAction, &QAction::triggered, this, [this] {
    if(auto *doc = m_area->currentDocument()) doc->zoomIn();
  });
  connect(m_zoomOutAction, &QAction::triggered, this, [this] {
    if(auto *doc = m_area->currentDocument()) doc->zoomOut();
  });
  connect(m_zoomResetAction, &QAction::triggered, this, [this] {
    if(auto *doc = m_area->currentDocument()) doc->resetZoom();
  });

  // Status-bar buttons on the right: zoom out, the zoom percentage (click to
  // reset), zoom in. They trigger the actions above.
  auto makeZoomButton = [this](const QString &objectName, QAction *action) {
    auto *b = new QToolButton(this);
    b->setObjectName(objectName);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);
    b->setCursor(Qt::PointingHandCursor);
    b->setToolTip(QStringLiteral("%1 (%2)").arg(
        action->text().remove(QLatin1Char('&')),
        action->shortcut().toString(QKeySequence::NativeText)));
    connect(b, &QToolButton::clicked, action, &QAction::trigger);
    return b;
  };
  m_zoomOutButton = makeZoomButton(QStringLiteral("zoomOut"), m_zoomOutAction);
  m_zoomResetButton =
      makeZoomButton(QStringLiteral("zoomReset"), m_zoomResetAction);
  m_zoomInButton = makeZoomButton(QStringLiteral("zoomIn"), m_zoomInAction);
  if(const QString family = Codicon::family(); !family.isEmpty()) {
    QFont glyphs(family);
    glyphs.setPixelSize(14);
    m_zoomOutButton->setFont(glyphs);
    m_zoomOutButton->setText(QString(QChar(Codicon::ZoomOut)));
    m_zoomInButton->setFont(glyphs);
    m_zoomInButton->setText(QString(QChar(Codicon::ZoomIn)));
  } else {
    m_zoomOutButton->setText(QStringLiteral("\u2212"));
    m_zoomInButton->setText(QStringLiteral("+"));
  }
  // One container, no spacing inside, so the three read as one control; the
  // status bar's own item spacing would otherwise apply between each of them.
  auto *zoomBox = new QWidget(this);
  zoomBox->setObjectName(QStringLiteral("zoomControls"));
  auto *zoomLayout = new QHBoxLayout(zoomBox);
  zoomLayout->setContentsMargins(0, 0, 0, 0);
  zoomLayout->setSpacing(0);
  zoomLayout->addWidget(m_zoomOutButton);
  zoomLayout->addWidget(m_zoomResetButton);
  zoomLayout->addWidget(m_zoomInButton);
  // How long the selection is, to the left of the zoom.
  m_countLabel = new QLabel(this);
  m_countLabel->setObjectName(QStringLiteral("selectionCounts"));
  m_countLabel->setAccessibleName(
      tr("Word and character counts of the selection"));
  statusBar()->addPermanentWidget(m_countLabel);
  statusBar()->addPermanentWidget(zoomBox);
  sizeZoomLabel();
  // Re-measure whenever the label's own font changes, however it arrives
  // (system font, app font, a stylesheet).
  m_zoomResetButton->installEventFilter(new FontChangeWatcher(
      [this] {
        sizeZoomLabel();
      },
      m_zoomResetButton));
  syncZoom(m_area->currentDocument());

  viewMenu->addSeparator();
  m_fullScreenAction = viewMenu->addAction(tr("&Full Screen"));
  m_fullScreenAction->setCheckable(true);
  m_fullScreenAction->setEnabled(false);
  // F11 everywhere, along with the platform's own keys (Ctrl+Cmd+F on macOS).
  QList<QKeySequence> fullScreenKeys{QKeySequence(Qt::Key_F11)};
  for(const auto all = QKeySequence::keyBindings(QKeySequence::FullScreen);
      const QKeySequence &k : all)
    if(!fullScreenKeys.contains(k)) fullScreenKeys.append(k);
  m_fullScreenAction->setShortcuts(fullScreenKeys);
  connect(m_fullScreenAction, &QAction::triggered, this,
          &MainWindow::setFullScreen);

  // A hidden menu bar takes its shortcuts with it, so the window has them too.
  for(const QMenu *menu : {fileMenu, viewMenu, helpMenu})
    for(const auto all = menu->actions(); QAction *action : all)
      if(!action->isSeparator() && !action->menu()) addAction(action);
}

MainWindow::~MainWindow() = default;

void MainWindow::dragEnterEvent(QDragEnterEvent *e) {
  if(!e->mimeData()->hasUrls()) return;
  for(const auto all = e->mimeData()->urls(); const QUrl &url : all) {
    if(url.isLocalFile()) {
      EditorGroup::acceptFileDrop(e);
      return;
    }
  }
}

void MainWindow::dropEvent(QDropEvent *e) {
  if(!e->mimeData()->hasUrls()) return;
  QStringList paths;
  for(const auto all = e->mimeData()->urls(); const QUrl &url : all)
    if(url.isLocalFile()) paths << url.toLocalFile();
  // Only accept the drop if there is something to open, and then only as a
  // copy: a source told its files were moved may remove the originals.
  if(paths.isEmpty() || !EditorGroup::acceptFileDrop(e)) return;
  for(const QString &path : std::as_const(paths)) openFile(path);
}

void MainWindow::onOpen() {
  const QStringList paths = QFileDialog::getOpenFileNames(
      this, tr("Open Markdown Files"), QString(),
      tr("Markdown files (*.md *.markdown *.mkd);;All files (*)"));

  for(const QString &path : paths) openFile(path);
}

DocumentView *MainWindow::openFile(const QString &path, const QString &place) {
  DocumentView *doc = m_area->openFile(path);
  if(doc) {
    if(!doc->isBundled()) addToRecentFiles(doc->filePath());
    // A place that isn't in it is no reason not to show the document: it
    // opens at its top, or stays where it was if it was open already.
    if(!place.isEmpty()) doc->goToPlace(place);
    return doc;
  }

  // Open failed. If the file is simply gone (vs. a transient read error on a
  // file that still exists), drop the dead entry from the recent list. Recent
  // entries are stored in the canonical-else-absolute form DocumentView uses,
  // so normalize `path` the same way before matching — a relative or CLI path
  // otherwise won't match the canonical stored string. canonicalFilePath() is
  // empty for a missing file, so the absolute form is what matches here.
  const QFileInfo info(path);
  if(!info.exists()) {
    removeFromRecentFiles(mdv::canonicalPath(path));
  }
  return doc;
}

void MainWindow::editFile(const QString &path) {
  if(!ExternalEditor::available()) return;
  const ExternalEditor::Outcome outcome = ExternalEditor::open(path);
  switch(outcome.what) {
  case ExternalEditor::Outcome::Started:
    break;
  case ExternalEditor::Outcome::NoneFound:
    QMessageBox::warning(
        this, tr("Open in Editor"),
        tr("mdv couldn't find a program to edit this document with.\n\n"
           "Choose one under External editor in Preferences."));
    break;
  case ExternalEditor::Outcome::CouldNotStart:
    QMessageBox::warning(
        this, tr("Open in Editor"),
        tr("Couldn't start %1.\n\n"
           "Choose another program under External editor in Preferences.")
            .arg(outcome.program.isEmpty() ? tr("the editor")
                                           : outcome.program));
    break;
  }
}

void MainWindow::onCloseCurrentTab() {
  EditorGroup *group = m_area->activeGroup();
  if(!group || group->count() == 0) return;
  group->closeTab(group->currentIndex());
}

void MainWindow::onCloseAllInActive() { m_area->closeAllInActive(); }

void MainWindow::onCloseAllEverywhere() { m_area->closeAllEverywhere(); }

void MainWindow::onReopenClosed() {
  if(m_area->reopenLastClosed()) return;
  // Nothing closed in this window is left to bring back: mdv has just
  // started, or every one is back already. What was open before it is in
  // Open Recent, so the walk back goes on there, most recent first. It is
  // opened as it would be from that list, which says so if it has gone and
  // takes it off.
  const QString last = lastRecentNotOpen();
  if(!last.isEmpty()) openFile(last);
}

QString MainWindow::lastRecentNotOpen() const {
  // Not asked of the disk: this is looked up every time the menus are
  // brought up to date, and a file on a share that has gone away would hold
  // that up.
  for(const QString &file : m_recentFiles)
    if(!m_area->isOpen(file)) return file;
  return {};
}

void MainWindow::updateFileMenuState() {
  EditorGroup *active = m_area->activeGroup();

  // Close Tab closes the current tab explicitly — works even if it's pinned,
  // so it only needs a tab present.
  m_closeTabAction->setEnabled(active && active->count() > 0);

  // The bulk closes skip pinned tabs, so they're no-ops (greyed) unless there's
  // an unpinned tab to act on — in the active group, and anywhere,
  // respectively.
  m_closeGroupAction->setEnabled(active && active->hasUnpinnedTabs());
  m_closeAllAction->setEnabled(m_area->hasUnpinnedTabs());

  // Reopen needs something to bring back: a tab closed in this window, or
  // failing that a recent file that isn't open. Recent needs a non-empty list
  // (the submenu greys out as a whole rather than opening onto nothing).
  m_reopenAction->setEnabled(m_area->hasClosedTabs() ||
                             !lastRecentNotOpen().isEmpty());
  m_recentMenu->menuAction()->setEnabled(!m_recentFiles.isEmpty());
  m_reopenAllAction->setEnabled(!m_recentFiles.isEmpty());
}

void MainWindow::onPreferences() {
  if(!m_preferencesDialog) {
    m_preferencesDialog = new PreferencesDialog(this);
    connect(m_preferencesDialog, &PreferencesDialog::preferencesApplied, this,
            &MainWindow::onPreferencesApplied);
  }
  // Always reload from settings before opening. Without this, edits the
  // user made and then Cancelled would persist in the dialog's widgets
  // and surface again next time it opens.
  m_preferencesDialog->reload();
  m_preferencesDialog->exec();
}

void MainWindow::onPreferencesApplied() {
  // Theme name may have changed in QSettings; pull the new values into
  // the singleton, then push the resulting stylesheet to every open
  // DocumentView (they each re-render to pick up the new rules).
  ContentTheme::active().reload();
  const auto docs = findChildren<DocumentView *>();
  for(DocumentView *doc : docs) doc->refresh();
  const auto groups = findChildren<EditorGroup *>();
  for(EditorGroup *group : groups) group->refreshFileStates();
  DocumentView *current = m_area->currentDocument();
  if(current && !m_currentPath.isEmpty()) showPath(current);
}

void MainWindow::onSplitRight() { m_area->splitActive(EditorArea::Right); }

void MainWindow::onSplitDown() { m_area->splitActive(EditorArea::Bottom); }

void MainWindow::onNextTab() {
  if(auto *group = m_area->activeGroup()) group->nextTab();
}

void MainWindow::onPreviousTab() {
  if(auto *group = m_area->activeGroup()) group->previousTab();
}

void MainWindow::onMoveTabRight() {
  if(auto *group = m_area->activeGroup()) group->moveCurrentTabRight();
}

void MainWindow::onMoveTabLeft() {
  if(auto *group = m_area->activeGroup()) group->moveCurrentTabLeft();
}

void MainWindow::refreshStatusBarStyle() {
  // Colors track the system palette: WindowText for the label/button, the
  // palette's disabled WindowText for the dimmed state, and translucent
  // WindowText washes for hover/press (which read on any scheme). Zero
  // vertical padding lets the status bar center the button to text height;
  // horizontal padding gives the hover pill room while keeping a small inset.
  // Read the application palette, not this window's palette() — the explicit
  // stylesheet below folds its colors back into the widget palette, so reading
  // our own would feed on the sheet we just set. The app palette is the clean
  // system source.
  const QPalette pal = QGuiApplication::palette();
  const QColor txt = pal.color(QPalette::WindowText);
  const QString fg = txt.name();
  const QString dis =
      pal.color(QPalette::Disabled, QPalette::WindowText).name();
  const QString hover = cssRgba(txt, 0.18);
  const QString press = cssRgba(txt, 0.30);
  const QString sheet =
      QStringLiteral(
          "QStatusBar { color: %1; }"
          "QStatusBar::item { border: none; }"
          "QStatusBar QLabel { color: %1; padding: 0px 8px; }"
          "QStatusBar QToolButton { border: none; background: transparent;"
          " color: %1; padding: 0px 8px 0px 4px; border-radius: 4px; }"
          "QStatusBar #zoomControls QToolButton { padding: 0px 1px; }"
          "QStatusBar QToolButton:disabled { color: %2; }"
          "QStatusBar #documentPath:enabled { color: %5; }"
          "QStatusBar QToolButton:enabled:hover { background: %3; }"
          "QStatusBar QToolButton:enabled:pressed { background: %4; }")
          .arg(fg, dis, hover, press,
               m_pathInRed ? deletedFileColor(pal).name() : fg);
  if(sheet != statusBar()->styleSheet()) statusBar()->setStyleSheet(sheet);
}

void MainWindow::changeEvent(QEvent *e) {
  QMainWindow::changeEvent(e);
  if(e->type() == QEvent::WindowStateChange && m_fullScreenAction &&
     isFullScreen() != m_fullScreen)
    applyFullScreen();
  // The explicit stylesheet would otherwise stay frozen at its old colors.
  // ApplicationPaletteChange is what Linux delivers when the app palette swaps;
  // Windows delivers PaletteChange to the widget instead. Both arrive *after*
  // the palette is updated, so refreshStatusBarStyle() reads fresh colors.
  if(e->type() == QEvent::ApplicationPaletteChange ||
     e->type() == QEvent::PaletteChange) {
    refreshStatusBarStyle();
    // Qt sends ApplicationPaletteChange to windows only. The rest of the chrome
    // has stylesheets of its own, so pass it on. colorSchemeChanged doesn't
    // cover this: it stays quiet between two light schemes, or two dark ones.
    const auto outlines = findChildren<OutlinePanel *>();
    for(OutlinePanel *panel : outlines) panel->refreshTheme();
    const auto findBars = findChildren<FindBar *>();
    for(FindBar *bar : findBars) bar->refreshTheme();
  }
}

void MainWindow::setFullScreen(bool on) {
  // The rest follows from the change of state; see applyFullScreen(). Set this
  // way, a maximized window comes back maximized.
  setWindowState(windowState().setFlag(Qt::WindowFullScreen, on));
}

void MainWindow::applyFullScreen() {
  const bool on = m_fullScreen = isFullScreen();
  m_fullScreenAction->setChecked(on);
  m_fullScreenAction->setEnabled(on || m_area->currentDocument());

  // The text is about to be wrapped to another width.
  DocumentView *doc = m_area->currentDocument();
  const int place = doc ? doc->topAnchor() : 0;
  // On macOS the menu bar belongs to the screen, and hides by itself.
  if(!menuBar()->isNativeMenuBar()) menuBar()->setVisible(!on);
  statusBar()->setVisible(!on);
  m_area->setFullScreen(on);
  if(doc) doc->scrollToAnchor(place);
}

void MainWindow::keyPressEvent(QKeyEvent *e) {
  // Only gets here if nothing nearer had a use for it, such as the box in the
  // find bar. The bar goes first even when the page has the focus.
  if(e->key() == Qt::Key_Escape && isFullScreen()) {
    DocumentView *doc = m_area->currentDocument();
    if(!doc || !doc->closeFindBar()) setFullScreen(false);
    return;
  }
  QMainWindow::keyPressEvent(e);
}

void MainWindow::onCurrentDocumentChanged(DocumentView *doc) {
  if(m_fullScreenAction) m_fullScreenAction->setEnabled(doc || isFullScreen());
  m_reloadAction->setEnabled(doc != nullptr);
  if(m_editAction) m_editAction->setEnabled(doc && !doc->isBundled());
  syncOutlineAction(doc);
  syncPinAction(doc);
  syncPropertiesAction(doc);
  syncZoom(doc);
  syncCounts(doc);
  disconnect(m_fileStateConn);
  m_pathInRed = false;

  if(!doc) {
    setWindowTitle(tr("mdv"));
    m_currentPath.clear();
    m_statusButton->setText(tr("No file open."));
    m_statusButton->setToolTip(QString());
    m_statusButton->setEnabled(false);
    refreshStatusBarStyle();
    return;
  }
  setWindowTitle(tr("%1 — mdv").arg(doc->displayName()));
  if(doc->isBundled()) {  // no path worth copying, and no folder to open
    m_currentPath.clear();
    m_statusButton->setText(doc->displayName());
    m_statusButton->setToolTip(QString());
    m_statusButton->setEnabled(false);
    refreshStatusBarStyle();
    return;
  }
  m_currentPath = QDir::toNativeSeparators(doc->filePath());
  m_statusButton->setEnabled(true);
  showPath(doc);
  m_fileStateConn =
      connect(doc, &DocumentView::fileStateChanged, this, [this, doc] {
        showPath(doc);
      });
}

void MainWindow::showPath(DocumentView *doc) {
  const bool deleted = doc->fileState() == DocumentView::FileState::Deleted;
  m_statusButton->setText(literalLabel(m_currentPath));
  const QString copy = tr("Click to copy path");
  m_statusButton->setToolTip(deleted
                                 ? tr("Unable to read %1").arg(m_currentPath) +
                                       QLatin1Char('\n') + copy
                                 : copy);
  // The same as its tab, which a document on its own doesn't have.
  m_pathInRed =
      deleted &&
      QSettings().value(QStringLiteral("view/tabStatusColors"), true).toBool();
  refreshStatusBarStyle();
}

void MainWindow::sizeZoomLabel() {
  if(!m_zoomResetButton) return;
  // Widest digit in every position, since digits differ slightly in width in
  // some fonts; "%" from the translation, as the label shows it.
  const QFontMetrics fm(m_zoomResetButton->font());
  QChar widest = QLatin1Char('0');
  for(char c = '0'; c <= '9'; ++c)
    if(fm.horizontalAdvance(QLatin1Char(c)) > fm.horizontalAdvance(widest))
      widest = QLatin1Char(c);
  const QString sample = tr("%1%").arg(QString(3, widest));
  m_zoomResetButton->setFixedWidth(fm.horizontalAdvance(sample) + 8);
}

void MainWindow::syncZoom(DocumentView *doc) {
  // Constructed after the first currentDocumentChanged can fire; nothing to
  // sync until the zoom controls exist.
  if(!m_zoomResetButton) return;
  disconnect(m_zoomConn);
  for(QAction *a : {m_zoomInAction, m_zoomOutAction, m_zoomResetAction})
    a->setEnabled(doc != nullptr);
  for(QToolButton *b : {m_zoomOutButton, m_zoomResetButton, m_zoomInButton})
    b->setEnabled(doc != nullptr);
  auto showPercent = [this](int percent) {
    m_zoomResetButton->setText(tr("%1%").arg(percent));
  };
  showPercent(doc ? doc->zoomPercent() : 100);
  if(doc)
    m_zoomConn = connect(doc, &DocumentView::zoomChanged, this, showPercent);
}

namespace {

// "1 word" or "1,240 words", and the like: the number as the reader's part
// of the world writes it.
QString counted(qsizetype n, const char *one, const char *many) {
  return n == 1 ? QCoreApplication::translate("MainWindow", one)
                : QCoreApplication::translate("MainWindow", many)
                      .arg(QLocale().toString(n));
}

}  // namespace

QString MainWindow::countsText(const std::optional<mdv::TextCount> &selection) {
  if(!selection) return {};
  QString text = tr("%1, %2").arg(
      counted(selection->words, QT_TR_NOOP("1 word"), QT_TR_NOOP("%1 words")),
      counted(selection->characters, QT_TR_NOOP("1 character"),
              QT_TR_NOOP("%1 characters")));
  // Only where one character is several code points: an emoji, a flag, a
  // letter with a separate accent. Then a rule about length may count it
  // differently from what is seen, and this is the other number.
  if(selection->codePoints != selection->characters)
    text += tr(" (%1)").arg(counted(selection->codePoints,
                                    QT_TR_NOOP("1 code point"),
                                    QT_TR_NOOP("%1 code points")));
  return text;
}

void MainWindow::syncCounts(DocumentView *doc) {
  if(!m_countLabel) return;
  disconnect(m_countConn);
  const auto show = [this, doc] {
    m_countLabel->setText(doc ? countsText(doc->selectionCount()) : QString());
  };
  show();
  if(doc) m_countConn = connect(doc, &DocumentView::countsChanged, this, show);
}

void MainWindow::syncOutlineAction(DocumentView *doc) {
  // Follow only the active document, so a toggle elsewhere doesn't move the
  // checkmark out from under the user.
  disconnect(m_outlineConn);
  m_outlineAction->setEnabled(doc != nullptr);
  {
    const QSignalBlocker block(m_outlineAction);  // don't echo back as a toggle
    m_outlineAction->setChecked(doc && doc->outlineVisible());
  }
  if(doc)
    m_outlineConn = connect(doc, &DocumentView::outlineVisibilityChanged,
                            m_outlineAction, &QAction::setChecked);
}

void MainWindow::syncPinAction(DocumentView *doc) {
  disconnect(m_pinConn);
  m_pinAction->setEnabled(doc != nullptr);
  {
    const QSignalBlocker block(m_pinAction);
    m_pinAction->setChecked(doc && doc->isPinned());
  }
  if(doc)
    m_pinConn = connect(doc, &DocumentView::pinnedChanged, m_pinAction,
                        &QAction::setChecked);
}

void MainWindow::syncPropertiesAction(DocumentView *doc) {
  disconnect(m_propertiesConn);
  const auto show = [this, doc] {
    const bool available = doc && doc->hasProperties();
    m_propertiesAction->setEnabled(available);
    const QSignalBlocker block(m_propertiesAction);
    m_propertiesAction->setChecked(available && doc->propertiesVisible());
  };
  show();
  if(doc)
    m_propertiesConn =
        connect(doc, &DocumentView::propertiesChanged, this, show);
}

void MainWindow::loadRecentFiles() {
  QSettings s;
  m_recentFiles = s.value(kRecentFilesKey).toStringList();
  updateFileMenuState();
}

void MainWindow::saveRecentFiles() {
  QSettings s;
  s.setValue(kRecentFilesKey, m_recentFiles);
  updateFileMenuState();
}

void MainWindow::addToRecentFiles(const QString &canonical) {
  if(canonical.isEmpty()) return;
  // A list kept by an older mdv can hold this file under another spelling:
  // another letter case, or a short (8.3) name. Only the disk can say whether
  // such an entry is this file, since a folder can be set to tell letter
  // cases apart. It is asked only about entries that could be that: ones on
  // the drive or share this file was just read from, and as many folders
  // deep. An entry anywhere else is never looked up, so one on a share that
  // has gone away can't hold up the opening of some other file.
  const auto root = [](const QString &path) {
    // "C:" of "C:/a/b.md", "//server/share" of "//server/share/a/b.md".
    return mdv::rootOf(path).toCaseFolded();
  };
  const auto couldBe = [&](const QString &entry) {
    return root(entry) == root(canonical) &&
           entry.count(QLatin1Char('/')) == canonical.count(QLatin1Char('/')) &&
           (entry.compare(canonical, Qt::CaseInsensitive) == 0 ||
            entry.contains(QLatin1Char('~')));
  };
  m_recentFiles.removeIf([&](const QString &entry) {
    return entry == canonical ||
           (couldBe(entry) && mdv::canonicalPath(entry) == canonical);
  });
  m_recentFiles.prepend(canonical);
  while(m_recentFiles.size() > kRecentFilesLimit) m_recentFiles.removeLast();
  saveRecentFiles();
  // No explicit rebuildRecentMenu() here — the submenu's aboutToShow
  // handler rebuilds on demand.
}

void MainWindow::removeFromRecentFiles(const QString &path) {
  // aboutToShow rebuilds the submenu, so a save is all that's needed here.
  if(m_recentFiles.removeAll(path) > 0) saveRecentFiles();
}

void MainWindow::reopenAllRecent() {
  // Snapshot before iterating; openFile() mutates m_recentFiles — prepending
  // each file it opens (addToRecentFiles) and dropping any that are gone
  // (removeFromRecentFiles). Walk in reverse (oldest → most-recent) so the
  // most-recent file ends up as the last tab opened, and therefore the active
  // one. Every entry goes through openFile() with no existence pre-check, so
  // a missing file gets the same "Couldn't open" dialog and pruning that
  // opening it from the list directly would — without the pre-check, Reopen
  // All used to skip dead entries silently and leave them in the list
  // forever.
  const QStringList files = m_recentFiles;
  for(const auto &file : std::views::reverse(files)) {
    openFile(file);
  }
}

void MainWindow::rebuildRecentMenu() {
  m_recentMenu->clear();

  // When empty, the "Open Recent" parent is greyed by updateFileMenuState(),
  // so there's nothing to populate here — no "(none)" placeholder needed.
  if(m_recentFiles.isEmpty()) return;

  m_recentMenu->addAction(m_reopenAllAction);

  m_recentMenu->addSeparator();

  for(const QString &path : std::as_const(m_recentFiles)) {
    const QFileInfo info(path);
    auto *action = m_recentMenu->addAction(literalLabel(info.fileName()));
    action->setToolTip(QDir::toNativeSeparators(path));
    connect(action, &QAction::triggered, this, [this, path] {
      openFile(path);
    });
  }

  m_recentMenu->addSeparator();
  auto *clearAction = m_recentMenu->addAction(tr("&Clear Recently Opened"));
  connect(clearAction, &QAction::triggered, this, [this] {
    m_recentFiles.clear();
    saveRecentFiles();
    rebuildRecentMenu();
  });
}
