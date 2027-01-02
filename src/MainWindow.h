#pragma once

#include <functional>
#include <optional>

#include <QList>
#include <QMainWindow>
#include <QStringList>

#include "TextCount.h"

class DocumentView;
class EditorArea;
class PreferencesDialog;
class QAction;
class QLabel;
class QMenu;
class QToolButton;

class MainWindow : public QMainWindow {
  Q_OBJECT

public:
  // What the status bar says of a selection: "120 words, 702 characters",
  // and its code points after that where they differ from its characters.
  // Nothing with nothing selected.
  static QString countsText(const std::optional<mdv::TextCount> &selection);

  // For the tests: what opening a document's folder does in place of
  // starting the file manager. An empty function puts the real thing back.
  static void setFolderOpener(std::function<void(const QString &path)> opener);

  explicit MainWindow(QWidget *parent = nullptr);
  ~MainWindow() override;

  // Open in the active editor group. Returns the DocumentView the user is
  // now looking at, or nullptr on load failure.
  // <place>, if given, is the heading or other named place to show it from.
  DocumentView *openFile(const QString &path, const QString &place = {});

  // Fill the screen with the current document's page, or go back.
  void setFullScreen(bool on);

  // Open a file in a program that can change it, and say so if none starts.
  void editFile(const QString &path);

protected:
  void dragEnterEvent(QDragEnterEvent *e) override;
  void dropEvent(QDropEvent *e) override;
  // Re-pull the status bar stylesheet when the system palette shifts (accent
  // or light/dark), so it keeps belonging to the desktop around it.
  void changeEvent(QEvent *e) override;
  void keyPressEvent(QKeyEvent *e) override;

private slots:
  void onOpen();
  void onCloseCurrentTab();
  void onCloseAllInActive();
  void onCloseAllEverywhere();
  void onReopenClosed();
  void reopenAllRecent();
  void onSplitRight();
  void onSplitDown();
  void onNextTab();
  void onPreviousTab();
  void onMoveTabRight();
  void onMoveTabLeft();
  void onCurrentDocumentChanged(DocumentView *doc);
  // Point the View ▸ Outline toggle at `doc`: reflect its outline state and
  // follow its later toggles, dropping the previous document's connection.
  void syncOutlineAction(DocumentView *doc);
  // The same for View ▸ Pin Tab.
  void syncPinAction(DocumentView *doc);
  // Put the document's path in the status bar, in red if the file is gone.
  void showPath(DocumentView *doc);
  // Same for View ▸ Show Properties, which is also disabled while the
  // document has no front matter.
  void syncPropertiesAction(DocumentView *doc);
  void syncZoom(DocumentView *doc);
  // Fix the zoom percentage's width to its widest three-digit value in the
  // current font, so the buttons beside it never move as the number changes.
  void sizeZoomLabel();
  void rebuildRecentMenu();
  void onPreferences();
  void onPreferencesApplied();

  // Refresh enabled/disabled state of context-dependent File-menu actions
  // (close family, reopen, recent) right before the menu is shown.
  void updateFileMenuState();

private:
  // The most recent file in Open Recent that isn't open, or "" for none.
  QString lastRecentNotOpen() const;
  // The window has become full screen, or stopped being it, whoever asked.
  void applyFullScreen();

  // Rebuild the status-bar stylesheet for the current color scheme. The app
  // themes via QStyleHints, not the Qt palette, so the button's text colour
  // has to be re-applied on every scheme change.
  void refreshStatusBarStyle();

  void loadRecentFiles();
  void saveRecentFiles();
  void addToRecentFiles(const QString &canonical);
  void removeFromRecentFiles(const QString &path);

  EditorArea *m_area = nullptr;
  QToolButton *m_statusButton = nullptr;
  // How long the document in front is, or its selection.
  QLabel *m_countLabel = nullptr;
  QMetaObject::Connection m_countConn;
  void syncCounts(DocumentView *doc);
  // Native-separator path of the current document, backing the status button's
  // copy / reveal actions. Empty when no file is open.
  QString m_currentPath;
  bool m_pathInRed = false;  // its file is gone
  QMetaObject::Connection m_fileStateConn;
  QMenu *m_recentMenu = nullptr;
  QStringList m_recentFiles;
  PreferencesDialog *m_preferencesDialog = nullptr;

  // Held so updateFileMenuState() can toggle them as context changes.
  QAction *m_closeTabAction = nullptr;
  QAction *m_closeGroupAction = nullptr;
  QAction *m_closeAllAction = nullptr;
  QAction *m_reopenAction = nullptr;
  // Open Recent ▸ Reopen All (Ctrl+Shift+T). One lasting action, so its
  // shortcut works while the submenu (rebuilt on every show) is closed.
  QAction *m_reopenAllAction = nullptr;
  // File ▸ Open in Editor, enabled while the document in front is a file.
  // Not there at all where mdv can't start other programs.
  QAction *m_editAction = nullptr;
  // View ▸ Reload, enabled while a document is open.
  QAction *m_reloadAction = nullptr;
  // View ▸ Full Screen, enabled while a document is open, and to leave it.
  QAction *m_fullScreenAction = nullptr;
  bool m_fullScreen = false;  // what the window is laid out for

  // View ▸ Outline toggle, kept in sync with the active document's outline.
  // m_outlineConn follows that document's outlineVisibilityChanged.
  QAction *m_outlineAction = nullptr;
  QMetaObject::Connection m_outlineConn;

  // View ▸ Pin Tab, on the same terms.
  QAction *m_pinAction = nullptr;
  QMetaObject::Connection m_pinConn;

  // View ▸ Show Properties, likewise.
  QAction *m_propertiesAction = nullptr;
  QMetaObject::Connection m_propertiesConn;

  // View ▸ Zoom In / Zoom Out / Reset Zoom, and their status-bar buttons on
  // the right (out, reset, in). The reset button shows the active document's
  // zoom percentage; m_zoomConn follows that document's zoomChanged.
  QAction *m_zoomInAction = nullptr;
  QAction *m_zoomOutAction = nullptr;
  QAction *m_zoomResetAction = nullptr;
  QToolButton *m_zoomInButton = nullptr;
  QToolButton *m_zoomOutButton = nullptr;
  QToolButton *m_zoomResetButton = nullptr;
  QMetaObject::Connection m_zoomConn;
};
