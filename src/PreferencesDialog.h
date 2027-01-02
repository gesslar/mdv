#pragma once

#include <QDialog>
#include <QKeySequence>
#include <QList>
#include <QString>
#include <array>

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QToolButton;
class QVBoxLayout;

// Modal dialog accessed via File → Preferences (Ctrl+,). Owns the user
// choices that are not "structural": the active content theme, the
// prose / mono font families, and the prose font size.
//
// Mono size is intentionally not exposed: the stylesheet sets it
// relatively (0.92em) so that Ctrl+wheel zoom scales prose and code
// together. If a future toolbar gets explicit size presets, they can
// scale the same single "prose size" setting.
class PreferencesDialog : public QDialog {
  Q_OBJECT

public:
  explicit PreferencesDialog(QWidget *parent = nullptr);

  // Re-populate the widgets from QSettings. Called by MainWindow before
  // each exec() so the dialog always opens reflecting the persisted
  // state — Cancel discards in-flight edits, no stale values survive
  // into the next opening.
  void reload();

  // The keys that go to the next page (step +1) or the one before (-1):
  // the system's own for it, which are passed in, and the ones that work
  // everywhere whatever the system has.
  static QList<QKeySequence> pageKeys(int step,
                                      const QList<QKeySequence> &systems);

signals:
  // Emitted after the user clicks Apply or OK and the new values have
  // been persisted to QSettings. MainWindow listens to this and
  // refreshes every open DocumentView.
  void preferencesApplied();

protected:
  void changeEvent(QEvent *e) override;

private slots:
  void onApply();
  void onAccepted();
  void onImportTheme();
  void onDeleteTheme();
  void onImportLanguage();
  void onRemoveLanguage();
  void onBrowseContentFolder();
  void onOpenContentFolder();
  void onChooseEditor();

private:
  // Add a page to the list at the side, and return the layout its settings go
  // in. The page's own widget is the layout's parent.
  QVBoxLayout *addPage(char16_t glyph, const QString &name);
  // Color the list at the side from the system palette.
  void refreshPageList();
  // Show the page after this one (+1) or before it (-1), round the ends.
  void stepPage(int step);
  // Write the help under the editor's command, in the palette's colors.
  void refreshEditorHelp();

  void saveToSettings();

  // Persist just the theme selection keys (followSystem + the three theme
  // ids). Used by saveToSettings() on OK/Apply — kept separate so the
  // theme-only commits don't drag the font/outline widgets along.
  void saveThemeSelection();

  // Clear and refill the manual theme combo from ContentTheme::
  // availableThemes() (all themes), selecting <selectId> (or the first entry
  // if it's gone). Signals are blocked while repopulating; ends by calling
  // updateThemeButtons().
  void populateThemeCombo(const QString &selectId);

  // Clear and refill a preferred-light/dark combo with only the themes whose
  // ContentTheme::typeFor() matches <type>, selecting <selectId> if present.
  void populateTypedCombo(QComboBox *combo, const QString &type,
                          const QString &selectId);

  // Show each combo's Refresh/Delete buttons only when that combo's selection
  // is a user import (bundled themes are read-only). Covers the manual combo
  // and both preferred light/dark combos.
  void updateThemeButtons();

  // Confirm and delete the user theme currently selected in <combo>, then
  // repopulate every picker. No-op for bundled or empty selections. Shared by
  // the manual, light, and dark delete buttons.
  void deleteThemeFromCombo(QComboBox *combo);

  // Reload <combo>'s currently-selected theme from disk and re-apply it.
  // Persists ONLY <settingsKey> (this combo's value) plus followSystem — never
  // the sibling combos or the font/outline widgets — so a Reload can't commit
  // another picker's in-flight edit behind Cancel's back. Shared by the
  // manual, light, and dark Reload buttons.
  void refreshThemeFromCombo(QComboBox *combo, const QString &settingsKey);

  // Look in the content folder typed in the box from now on, and list its
  // themes and languages. The pickers, Import and Delete all work on the folder
  // the box shows; documents keep using the saved one until OK or Apply.
  void useTypedContentFolder();

  // List the grammar files in the folder in the box.
  void showLanguages();
  // A grammar file came or went. Documents show the difference at once, if it
  // was in the folder they use.
  void languagesChanged();

  // Fill all three pickers from the folder in the box, selecting <wanted>
  // (manual, light, dark). One that isn't there is remembered in
  // m_missingTheme, and its picker shows the default for that setting.
  void showThemes(const QStringList &wanted);

  // Build a "picker row": <combo> followed by per-theme Reload/Delete
  // codicon buttons, returned via <refresh>/<del> for wiring and visibility.
  // Reused for the manual combo and both preferred light/dark combos.
  static QHBoxLayout *makeThemeRow(QComboBox *combo, QToolButton *&refresh,
                                   QToolButton *&del);

  // Toggle between the manual single-picker and the light/dark pair pickers
  // based on the "follow system" checkbox.
  void updateThemeMode();

  // The pages, by name, and the pages themselves in the same order.
  QListWidget *m_pageList = nullptr;
  QStackedWidget *m_pages = nullptr;
  QCheckBox *m_followSystem = nullptr;
  QWidget *m_singleWidget = nullptr;
  QWidget *m_pairWidget = nullptr;
  QComboBox *m_themeCombo = nullptr;
  QComboBox *m_lightCombo = nullptr;
  QComboBox *m_darkCombo = nullptr;
  QToolButton *m_refreshTheme = nullptr;
  QToolButton *m_importTheme = nullptr;
  QToolButton *m_deleteTheme = nullptr;
  QToolButton *m_lightRefresh = nullptr;
  QToolButton *m_lightDelete = nullptr;
  QToolButton *m_darkRefresh = nullptr;
  QToolButton *m_darkDelete = nullptr;
  QFontComboBox *m_proseFont = nullptr;
  QSpinBox *m_proseSize = nullptr;
  QFontComboBox *m_monoFont = nullptr;
  // When no font has been saved, the lists show the font documents are
  // already using. These hold that family (empty once a real choice is saved)
  // so an OK that leaves the list alone doesn't turn "use the default" into a
  // saved choice.
  QString m_proseDefaultShown;
  QString m_monoDefaultShown;
  QTableWidget *m_languages = nullptr;
  QPushButton *m_removeLanguage = nullptr;
  QLineEdit *m_contentFolder = nullptr;
  // The folder the box shows, which is the saved one until it is edited.
  QString m_folder;
  // For each theme picker (manual, light, dark), the theme it would show if the
  // current content folder had it. Empty when it shows what was picked, and
  // once the user picks something themselves.
  std::array<QString, 3> m_missingTheme;
  QCheckBox *m_outlineDefault = nullptr;
  QCheckBox *m_propertiesDefault = nullptr;
  QCheckBox *m_propertiesExpanded = nullptr;
  QCheckBox *m_footnotesExpanded = nullptr;
  QCheckBox *m_smoothJumping = nullptr;
  QCheckBox *m_tabStatusColors = nullptr;
  // What File ▸ Open in Editor starts: the system's editor or a custom one,
  // and the command for the custom one, with its help underneath. None of
  // it is there where mdv can't start other programs.
  QRadioButton *m_editorSystem = nullptr;
  QRadioButton *m_editorCustom = nullptr;
  QWidget *m_editorDetails = nullptr;
  QLineEdit *m_editor = nullptr;
  QLabel *m_editorHelp = nullptr;
};
