#include "PreferencesDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontComboBox>
#include <QFontInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSizePolicy>
#include <QSpinBox>
#include <QStyle>
#include <QTableWidget>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include "CodiconFont.h"
#include "ContentTheme.h"
#include "UserContent.h"
#include "UserGrammars.h"
#include "WindowsChrome.h"

namespace {

// Build a flat, focus-less toolbutton showing a codicon glyph. Falls back to
// fallbackText if the codicon font failed to load.
QToolButton *makeCodiconButton(char16_t glyph, const QString &fallbackText,
                               const QString &tip, QWidget *parent) {
  auto *b = new QToolButton(parent);
  b->setAutoRaise(true);
  b->setFocusPolicy(Qt::NoFocus);
  b->setToolTip(tip);
  if(const QString family = Codicon::family(); !family.isEmpty()) {
    QFont f(family);
    f.setPixelSize(14);
    b->setFont(f);
    b->setText(QString(QChar(glyph)));
  } else {
    b->setText(fallbackText);
  }
  return b;
}

}  // namespace

QHBoxLayout *PreferencesDialog::makeThemeRow(QComboBox *combo,
                                             QToolButton *&refresh,
                                             QToolButton *&del) {
  QWidget *parent = combo->parentWidget();
  refresh = makeCodiconButton(
      Codicon::Refresh, tr("Reload"),
      tr("Reload this theme from disk and re-apply it."), parent);
  del = makeCodiconButton(Codicon::Trash, tr("Delete"),
                          tr("Delete this imported theme."), parent);
  // Keep the buttons' footprint even while hidden so every combo stays the
  // same width and the rows line up, bundled or not.
  for(QToolButton *b : {refresh, del}) {
    QSizePolicy sp = b->sizePolicy();
    sp.setRetainSizeWhenHidden(true);
    b->setSizePolicy(sp);
  }
  auto *row = new QHBoxLayout;
  row->addWidget(combo, /*stretch=*/1);
  row->addWidget(refresh);
  row->addWidget(del);
  return row;
}

PreferencesDialog::PreferencesDialog(QWidget *parent) : QDialog(parent) {
  setWindowTitle(tr("Preferences"));
  resize(440, 340);

  // Force native window creation so the DWM dark-titlebar opt-in has an HWND to
  // target; the helper is a no-op on non-Windows builds.
  (void)winId();
  applyWindowsChrome(this);

  auto *root = new QVBoxLayout(this);

  // === Theme ===
  // Combo items show the human-readable name but carry the id (filename stem)
  // as userData so QSettings persists the unambiguous handle. All combos are
  // filled in by reload().
  auto *themeGroup = new QGroupBox(tr("Theme"), this);
  auto *themeOuter = new QVBoxLayout(themeGroup);

  // Follow-system toggle + Import, which isn't tied to a single picker.
  m_followSystem = new QCheckBox(tr("Follow system color scheme"), themeGroup);
  m_importTheme = makeCodiconButton(
      Codicon::NewFile, tr("Import"),
      tr("Import a theme JSON file into your themes folder."), themeGroup);
  auto *followRow = new QHBoxLayout;
  followRow->addWidget(m_followSystem);
  followRow->addStretch(1);
  followRow->addWidget(m_importTheme);
  themeOuter->addLayout(followRow);

  // Manual mode (follow off): one picker for any theme, with the per-theme
  // Refresh/Delete actions attached (shown only for user imports).
  m_singleWidget = new QWidget(themeGroup);
  auto *singleForm = new QFormLayout(m_singleWidget);
  singleForm->setContentsMargins(0, 0, 0, 0);
  m_themeCombo = new QComboBox(m_singleWidget);
  auto *singleRow = makeThemeRow(m_themeCombo, m_refreshTheme, m_deleteTheme);
  singleForm->addRow(tr("Content theme:"), singleRow);
  themeOuter->addWidget(m_singleWidget);

  // Follow mode (follow on): preferred light + dark themes, each filtered to
  // its type; the OS scheme picks which renders (see ContentTheme::reload).
  m_pairWidget = new QWidget(themeGroup);
  auto *pairForm = new QFormLayout(m_pairWidget);
  pairForm->setContentsMargins(0, 0, 0, 0);
  m_lightCombo = new QComboBox(m_pairWidget);
  m_darkCombo = new QComboBox(m_pairWidget);
  auto *lightRow = makeThemeRow(m_lightCombo, m_lightRefresh, m_lightDelete);
  auto *darkRow = makeThemeRow(m_darkCombo, m_darkRefresh, m_darkDelete);
  pairForm->addRow(tr("Preferred light:"), lightRow);
  pairForm->addRow(tr("Preferred dark:"), darkRow);
  themeOuter->addWidget(m_pairWidget);

  root->addWidget(themeGroup);

  connect(m_followSystem, &QCheckBox::toggled, this,
          &PreferencesDialog::updateThemeMode);
  connect(m_themeCombo, &QComboBox::currentIndexChanged, this,
          &PreferencesDialog::updateThemeButtons);
  connect(m_lightCombo, &QComboBox::currentIndexChanged, this,
          &PreferencesDialog::updateThemeButtons);
  connect(m_darkCombo, &QComboBox::currentIndexChanged, this,
          &PreferencesDialog::updateThemeButtons);
  // activated() is only ever the user, even picking what is already shown.
  connect(m_themeCombo, &QComboBox::activated, this, [this] {
    m_missingTheme[0].clear();
  });
  connect(m_lightCombo, &QComboBox::activated, this, [this] {
    m_missingTheme[1].clear();
  });
  connect(m_darkCombo, &QComboBox::activated, this, [this] {
    m_missingTheme[2].clear();
  });
  connect(m_refreshTheme, &QToolButton::clicked, this, [this] {
    refreshThemeFromCombo(m_themeCombo, QStringLiteral("theme/content"));
  });
  connect(m_importTheme, &QToolButton::clicked, this,
          &PreferencesDialog::onImportTheme);
  connect(m_deleteTheme, &QToolButton::clicked, this,
          &PreferencesDialog::onDeleteTheme);
  // Reload and Delete are each scoped to their own combo's selection, so
  // neither commits a sibling picker's in-flight change behind Cancel's back.
  connect(m_lightRefresh, &QToolButton::clicked, this, [this] {
    refreshThemeFromCombo(m_lightCombo, QStringLiteral("theme/light"));
  });
  connect(m_darkRefresh, &QToolButton::clicked, this, [this] {
    refreshThemeFromCombo(m_darkCombo, QStringLiteral("theme/dark"));
  });
  connect(m_lightDelete, &QToolButton::clicked, this, [this] {
    deleteThemeFromCombo(m_lightCombo);
  });
  connect(m_darkDelete, &QToolButton::clicked, this, [this] {
    deleteThemeFromCombo(m_darkCombo);
  });

  // === Fonts ===
  auto *fontsGroup = new QGroupBox(tr("Fonts"), this);
  auto *fontsLayout = new QFormLayout(fontsGroup);

  m_proseFont = new QFontComboBox(fontsGroup);
  m_proseFont->setFontFilters(QFontComboBox::ProportionalFonts);
  m_proseSize = new QSpinBox(fontsGroup);
  m_proseSize->setRange(8, 48);
  m_proseSize->setSuffix(tr(" pt"));
  auto *proseRow = new QHBoxLayout;
  proseRow->addWidget(m_proseFont, /*stretch=*/1);
  proseRow->addWidget(m_proseSize);
  fontsLayout->addRow(tr("Prose:"), proseRow);

  m_monoFont = new QFontComboBox(fontsGroup);
  m_monoFont->setFontFilters(QFontComboBox::MonospacedFonts);
  fontsLayout->addRow(tr("Mono:"), m_monoFont);

  root->addWidget(fontsGroup);

  // === View ===
  auto *viewGroup = new QGroupBox(tr("View"), this);
  auto *viewLayout = new QVBoxLayout(viewGroup);
  m_outlineDefault = new QCheckBox(tr("Show outline by default"), viewGroup);
  m_outlineDefault->setToolTip(
      tr("Newly opened documents start with the outline panel shown. Each "
         "document can still be toggled individually."));
  viewLayout->addWidget(m_outlineDefault);
  m_propertiesDefault =
      new QCheckBox(tr("Show properties by default"), viewGroup);
  m_propertiesDefault->setToolTip(
      tr("Newly opened documents show their front matter (title, date, tags "
         "and so on) above the text. Each document can still be toggled "
         "individually."));
  viewLayout->addWidget(m_propertiesDefault);
  // Indented under the setting it depends on.
  m_propertiesExpanded = new QCheckBox(tr("Expanded"), viewGroup);
  m_propertiesExpanded->setToolTip(
      tr("Start with the properties listed, rather than as a single line to "
         "click."));
  auto *expandedRow = new QHBoxLayout;
  expandedRow->addSpacing(
      style()->pixelMetric(QStyle::PM_IndicatorWidth) +
      style()->pixelMetric(QStyle::PM_CheckBoxLabelSpacing));
  expandedRow->addWidget(m_propertiesExpanded);
  viewLayout->addLayout(expandedRow);
  connect(m_propertiesDefault, &QCheckBox::toggled, m_propertiesExpanded,
          &QWidget::setEnabled);
  m_smoothJumping = new QCheckBox(tr("Smooth jumping"), viewGroup);
  m_smoothJumping->setToolTip(
      tr("Glide to a new place in the document (from the outline, a link, "
         "Find, Page Up/Down or a click in the scrollbar) instead of "
         "switching to it at once. Jumps are always immediate when "
         "animations are turned off in the system settings."));
  viewLayout->addWidget(m_smoothJumping);
  m_tabStatusColors =
      new QCheckBox(tr("Show status colors in tabs"), viewGroup);
  m_tabStatusColors->setToolTip(
      tr("Turn a tab's name green when its file was updated while you were on "
         "another tab, and red when the file has been deleted. Only for "
         "documents watched for changes."));
  viewLayout->addWidget(m_tabStatusColors);
  root->addWidget(viewGroup);

  // === Languages ===
  auto *languageGroup = new QGroupBox(tr("Languages"), this);
  auto *languageLayout = new QVBoxLayout(languageGroup);
  m_languages = new QTableWidget(0, 3, languageGroup);
  m_languages->setToolTip(
      tr("Languages you have added, for coloring code blocks. mdv knows a few "
         "hundred others without any help."));
  m_languages->setHorizontalHeaderLabels(
      {tr("Language"), tr("File"), tr("Aliases")});
  m_languages->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  m_languages->horizontalHeader()->setHighlightSections(false);
  m_languages->verticalHeader()->hide();
  m_languages->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_languages->setSelectionBehavior(QAbstractItemView::SelectRows);
  m_languages->setSelectionMode(QAbstractItemView::SingleSelection);
  m_languages->setTabKeyNavigation(false);  // Tab goes on to the buttons
  // Room for three; more than that scroll.
  m_languages->setFixedHeight(
      m_languages->horizontalHeader()->sizeHint().height() +
      3 * m_languages->verticalHeader()->defaultSectionSize() +
      2 * m_languages->frameWidth());
  languageLayout->addWidget(m_languages);
  auto *importLanguage = new QPushButton(tr("Import..."), languageGroup);
  importLanguage->setToolTip(
      tr("Add a language from a TextMate grammar file (.tmLanguage.json)."));
  m_removeLanguage = new QPushButton(tr("Remove"), languageGroup);
  m_removeLanguage->setToolTip(tr("Delete the selected language's file."));
  importLanguage->setAutoDefault(false);
  m_removeLanguage->setAutoDefault(false);
  auto *languageRow = new QHBoxLayout;
  languageRow->addStretch(1);
  languageRow->addWidget(importLanguage);
  languageRow->addWidget(m_removeLanguage);
  languageLayout->addLayout(languageRow);
  root->addWidget(languageGroup);

  connect(importLanguage, &QPushButton::clicked, this,
          &PreferencesDialog::onImportLanguage);
  connect(m_removeLanguage, &QPushButton::clicked, this,
          &PreferencesDialog::onRemoveLanguage);
  connect(m_languages, &QTableWidget::itemSelectionChanged, this, [this] {
    m_removeLanguage->setEnabled(!m_languages->selectedItems().isEmpty());
  });

  // === Custom content ===
  auto *contentGroup = new QGroupBox(tr("Custom content"), this);
  auto *contentLayout = new QVBoxLayout(contentGroup);
  m_contentFolder = new QLineEdit(contentGroup);
  m_contentFolder->setToolTip(
      tr("Where mdv keeps the themes and languages you import. Files already "
         "in the old folder stay there. Clear "
         "the box to go back to the usual folder."));
  auto *browse = new QPushButton(tr("Browse..."), contentGroup);
  browse->setToolTip(tr("Choose a different folder."));
  auto *open = new QPushButton(tr("Open"), contentGroup);
  open->setToolTip(tr("Open this folder in the file manager."));
  // Enter in the box means OK, not one of these.
  browse->setAutoDefault(false);
  open->setAutoDefault(false);
  // The box has the full width to itself, so the whole path shows.
  contentLayout->addWidget(m_contentFolder);
  auto *contentRow = new QHBoxLayout;
  contentRow->addStretch(1);
  contentRow->addWidget(browse);
  contentRow->addWidget(open);
  contentLayout->addLayout(contentRow);
  root->addWidget(contentGroup);

  connect(m_contentFolder, &QLineEdit::editingFinished, this,
          &PreferencesDialog::useTypedContentFolder);
  connect(browse, &QPushButton::clicked, this,
          &PreferencesDialog::onBrowseContentFolder);
  connect(open, &QPushButton::clicked, this,
          &PreferencesDialog::onOpenContentFolder);

  root->addStretch();

  // === Buttons ===
  auto *buttons =
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Apply |
                           QDialogButtonBox::Cancel);
  root->addWidget(buttons);

  connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this,
          &PreferencesDialog::onApply);
  connect(buttons, &QDialogButtonBox::accepted, this,
          &PreferencesDialog::onAccepted);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

  reload();
}

void PreferencesDialog::reload() {
  // Called from the constructor and by MainWindow::onPreferences before
  // each exec(). Idempotent — pulls every widget back to the persisted
  // value so cancelled edits don't leak into the next opening.
  QSettings s;

  m_folder = UserContent::dir();
  m_contentFolder->setText(QDir::toNativeSeparators(m_folder));
  for(QString &theme : m_missingTheme) theme.clear();

  m_followSystem->setChecked(
      s.value(QStringLiteral("theme/followSystem"), false).toBool());

  // Repopulate every picker from disk each time so themes imported or deleted
  // in a previous session (or in this one) are reflected, then select the
  // persisted choices.
  QStringList saved;
  for(const QString &key : ContentTheme::themeSettingKeys())
    saved << s.value(key, ContentTheme::defaultThemeFor(key)).toString();
  showThemes(saved);
  updateThemeMode();
  showLanguages();

  // With nothing saved, show the font documents are actually using (the
  // theme's default, resolved to a real family) rather than leaving the list
  // wherever it happens to be. That is what makes a cancelled pick go away on
  // the next opening, and what keeps an untouched OK from changing the font.
  auto showFont = [](QFontComboBox *combo, const QString &saved,
                     const char *themeKey, QString &defaultShown) {
    if(!saved.isEmpty()) {
      combo->setCurrentFont(QFont(saved));
      defaultShown.clear();
      return;
    }
    const QString fallback =
        ContentTheme::active().renderedColor(QString::fromLatin1(themeKey));
    // Pick a family that is definitely in this (filtered) list — the default
    // if it is listed, else the first entry — and only then hand it to
    // setCurrentFont(). Given a family the list doesn't contain,
    // setCurrentFont leaves the list on whatever row it was (a cancelled pick
    // included) while still reporting the family it was given; and selecting
    // by row alone leaves the reported family stale when the row doesn't
    // change. Doing both keeps what is shown, what is reported, and what the
    // next opening shows all the same.
    if(combo->count() > 0) {
      const int found = combo->findText(QFontInfo(QFont(fallback)).family());
      const int row = found >= 0 ? found : 0;
      combo->setCurrentIndex(row);
      combo->setCurrentFont(QFont(combo->itemText(row)));
    }
    defaultShown = combo->currentFont().family();
  };

  showFont(m_proseFont, s.value(QStringLiteral("fonts/prose")).toString(),
           "fonts.prose", m_proseDefaultShown);

  m_proseSize->setValue(
      s.value(QStringLiteral("fonts/prose.size"), 14).toInt());

  showFont(m_monoFont, s.value(QStringLiteral("fonts/mono")).toString(),
           "fonts.mono", m_monoDefaultShown);

  m_outlineDefault->setChecked(
      s.value(QStringLiteral("outline/showByDefault"), false).toBool());
  m_propertiesDefault->setChecked(
      s.value(QStringLiteral("properties/showByDefault"), true).toBool());
  m_propertiesExpanded->setChecked(
      s.value(QStringLiteral("properties/expandByDefault"), false).toBool());
  m_propertiesExpanded->setEnabled(m_propertiesDefault->isChecked());
  m_smoothJumping->setChecked(
      s.value(QStringLiteral("view/smoothJumping"), true).toBool());
  m_tabStatusColors->setChecked(
      s.value(QStringLiteral("view/tabStatusColors"), true).toBool());
}

void PreferencesDialog::saveThemeSelection() {
  QSettings s;
  s.setValue(QStringLiteral("theme/followSystem"), m_followSystem->isChecked());
  // A saved theme that isn't there stays saved, unless the user picked another
  // (see ContentTheme::forgetMissingThemes). A folder they have just changed to
  // is taken as it is.
  const bool sameFolder = m_folder == UserContent::dir();
  const QStringList keys = ContentTheme::themeSettingKeys();
  QComboBox *const pickers[] = {m_themeCombo, m_lightCombo, m_darkCombo};
  for(int i = 0; i < 3; ++i) {
    if(sameFolder && !m_missingTheme[i].isEmpty()) continue;
    s.setValue(keys[i], pickers[i]->currentData().toString());
  }
}

void PreferencesDialog::saveToSettings() {
  // First, because it decides which themes there are to choose from.
  useTypedContentFolder();
  saveThemeSelection();
  UserContent::setDir(m_folder);
  QSettings s;
  // A font is saved once the user has picked one. With nothing saved, the
  // lists open on the default documents are using (see reload); while a list
  // shows that default, the setting stays UNSET so documents keep following
  // it. "Unset" is written as a remove, not a skipped write: after Apply has
  // saved some other family, going back to the default in the same session
  // has to undo that, or the earlier choice would stay in force.
  auto saveFont = [&s](const QString &key, const QFontComboBox *combo,
                       const QString &defaultShown) {
    const QString family = combo->currentFont().family();
    if(!defaultShown.isEmpty() && family == defaultShown) s.remove(key);
    else s.setValue(key, family);
  };
  saveFont(QStringLiteral("fonts/prose"), m_proseFont, m_proseDefaultShown);
  s.setValue(QStringLiteral("fonts/prose.size"), m_proseSize->value());
  saveFont(QStringLiteral("fonts/mono"), m_monoFont, m_monoDefaultShown);
  s.setValue(QStringLiteral("outline/showByDefault"),
             m_outlineDefault->isChecked());
  s.setValue(QStringLiteral("properties/showByDefault"),
             m_propertiesDefault->isChecked());
  s.setValue(QStringLiteral("properties/expandByDefault"),
             m_propertiesExpanded->isChecked());
  s.setValue(QStringLiteral("view/smoothJumping"),
             m_smoothJumping->isChecked());
  s.setValue(QStringLiteral("view/tabStatusColors"),
             m_tabStatusColors->isChecked());
}

void PreferencesDialog::onApply() {
  saveToSettings();
  emit preferencesApplied();
}

void PreferencesDialog::onAccepted() {
  saveToSettings();
  emit preferencesApplied();
  accept();
}

void PreferencesDialog::populateThemeCombo(const QString &selectId) {
  // Block signals so the clear()/addItem() churn doesn't fire
  // updateThemeButtons() mid-rebuild; we call it explicitly at the end.
  const QSignalBlocker blocker(m_themeCombo);
  m_themeCombo->clear();
  for(const QString &id : ContentTheme::availableThemes(m_folder)) {
    m_themeCombo->addItem(ContentTheme::displayNameFor(id, m_folder), id);
  }
  // findData == -1 (theme was deleted) leaves the combo on index 0, the
  // first bundled theme — a safe fallback.
  if(const int idx = m_themeCombo->findData(selectId); idx >= 0) {
    m_themeCombo->setCurrentIndex(idx);
  }
  updateThemeButtons();
}

void PreferencesDialog::populateTypedCombo(QComboBox *combo,
                                           const QString &type,
                                           const QString &selectId) {
  const QSignalBlocker blocker(combo);
  combo->clear();
  for(const QString &id : ContentTheme::availableThemes(m_folder)) {
    if(ContentTheme::typeFor(id, m_folder) == type) {
      combo->addItem(ContentTheme::displayNameFor(id, m_folder), id);
    }
  }
  if(const int idx = combo->findData(selectId); idx >= 0) {
    combo->setCurrentIndex(idx);
  }
  updateThemeButtons();
}

void PreferencesDialog::updateThemeButtons() {
  // Refresh and Delete are user-theme affordances: bundled themes live in the
  // qrc, so they can't be edited in place or removed. Each combo's pair shows
  // independently, keyed on that combo's own selection.
  const auto apply = [](QComboBox *combo, QToolButton *refresh,
                        QToolButton *del) {
    const QString id = combo->currentData().toString();
    const bool userTheme = !id.isEmpty() && !ContentTheme::isBundled(id);
    refresh->setVisible(userTheme);
    del->setVisible(userTheme);
  };
  apply(m_themeCombo, m_refreshTheme, m_deleteTheme);
  apply(m_lightCombo, m_lightRefresh, m_lightDelete);
  apply(m_darkCombo, m_darkRefresh, m_darkDelete);
}

void PreferencesDialog::updateThemeMode() {
  const bool follow = m_followSystem->isChecked();
  m_singleWidget->setVisible(!follow);
  m_pairWidget->setVisible(follow);
}

void PreferencesDialog::onImportTheme() {
  useTypedContentFolder();
  const QString src = QFileDialog::getOpenFileName(
      this, tr("Import Theme"), QString(),
      tr("Theme files (*.json *.content.json);;All files (*)"));
  if(src.isEmpty()) return;

  // Importing reuses the source's filename stem as the id; confirm before
  // clobbering an existing user theme of the same name. (Authors iterating
  // on a theme should edit in place + Refresh rather than re-import.)
  const QString id = QFileInfo(src).baseName();
  if(!ContentTheme::isBundled(id) &&
     QFile::exists(ContentTheme::userThemePath(id, m_folder))) {
    const auto choice = QMessageBox::question(
        this, tr("Import Theme"),
        tr("A theme named \"%1\" is already imported. Replace it?").arg(id));
    if(choice != QMessageBox::Yes) return;
  }

  QString importedId;
  QString error;
  if(!ContentTheme::importThemeFile(src, &importedId, &error, m_folder)) {
    QMessageBox::warning(this, tr("Import Theme"), error);
    return;
  }
  // Refresh every picker so the new theme lands in the right one(s); show it
  // selected in the manual picker.
  m_missingTheme[0].clear();
  populateThemeCombo(importedId);
  populateTypedCombo(m_lightCombo, QStringLiteral("light"),
                     m_lightCombo->currentData().toString());
  populateTypedCombo(m_darkCombo, QStringLiteral("dark"),
                     m_darkCombo->currentData().toString());
}

void PreferencesDialog::onDeleteTheme() { deleteThemeFromCombo(m_themeCombo); }

void PreferencesDialog::deleteThemeFromCombo(QComboBox *combo) {
  const QString id = combo->currentData().toString();
  if(id.isEmpty() || ContentTheme::isBundled(id)) return;  // guard

  const auto choice = QMessageBox::question(
      this, tr("Delete Theme"),
      tr("Delete the imported theme \"%1\"? This removes the file from your "
         "themes folder.")
          .arg(combo->currentText()));
  if(choice != QMessageBox::Yes) return;

  if(!ContentTheme::removeUserTheme(id, m_folder)) {
    QMessageBox::warning(this, tr("Delete Theme"),
                         tr("Could not delete the theme file."));
    return;
  }
  // The file is gone and Cancel can't bring it back, so anything that still
  // names it is fixed up now rather than left for OK. Each of the three theme
  // settings falls back to its own default (ContentTheme::defaultThemeFor) —
  // so with "follow system" on, a deleted light theme is replaced by a light
  // one. Only a
  // setting that really stored the deleted theme is rewritten; nothing else
  // in the dialog is committed. If the box shows a folder that isn't in use
  // yet, the saved choice is a theme in another folder, and still there.
  QComboBox *const pickers[] = {m_themeCombo, m_lightCombo, m_darkCombo};
  const QStringList keys = ContentTheme::themeSettingKeys();
  QSettings s;
  const bool inUse = m_folder == UserContent::dir();
  bool storedChoiceChanged = false;
  QString selection[3];
  for(int i = 0; i < 3; ++i) {
    const QString fallback = ContentTheme::defaultThemeFor(keys[i]);
    if(inUse && s.value(keys[i]).toString() == id) {
      s.setValue(keys[i], fallback);
      storedChoiceChanged = true;
    }
    // A picker that was showing the deleted theme shows that slot's default;
    // the others keep whatever they had selected.
    const QString current = pickers[i]->currentData().toString();
    selection[i] = current == id ? fallback : current;
  }

  populateThemeCombo(selection[0]);
  populateTypedCombo(m_lightCombo, QStringLiteral("light"), selection[1]);
  populateTypedCombo(m_darkCombo, QStringLiteral("dark"), selection[2]);

  // If documents were using it, re-render them with the replacement now.
  if(storedChoiceChanged) emit preferencesApplied();
}

void PreferencesDialog::refreshThemeFromCombo(QComboBox *combo,
                                              const QString &settingsKey) {
  // Reload one theme from disk and re-apply it. Persist ONLY this combo's own
  // key plus followSystem (which decides whether the renderer reads
  // theme/content or theme/light + theme/dark, and so which picker is even
  // live). Crucially we do NOT call saveThemeSelection(): writing the sibling
  // combos would commit their in-flight edits — and the font/outline widgets
  // are left untouched too — so Cancel still discards everything else. The
  // content folder is saved, since that is where the theme is.
  // preferencesApplied() drives the reload + re-render.
  UserContent::setDir(m_folder);
  QSettings s;
  s.setValue(QStringLiteral("theme/followSystem"), m_followSystem->isChecked());
  s.setValue(settingsKey, combo->currentData().toString());
  emit preferencesApplied();
}

void PreferencesDialog::showThemes(const QStringList &wanted) {
  const QStringList available = ContentTheme::availableThemes(m_folder);
  const QStringList keys = ContentTheme::themeSettingKeys();
  QString selection[3];
  for(int i = 0; i < 3; ++i) {
    const bool found = available.contains(wanted[i]);
    selection[i] = found ? wanted[i] : ContentTheme::defaultThemeFor(keys[i]);
    m_missingTheme[i] = found ? QString() : wanted[i];
  }
  populateThemeCombo(selection[0]);
  populateTypedCombo(m_lightCombo, QStringLiteral("light"), selection[1]);
  populateTypedCombo(m_darkCombo, QStringLiteral("dark"), selection[2]);
}

void PreferencesDialog::showLanguages() {
  m_languages->setRowCount(0);
  for(const UserGrammars::File &file : UserGrammars::files(m_folder)) {
    const int row = m_languages->rowCount();
    m_languages->insertRow(row);
    const bool usable = file.problem.isEmpty();
    auto *language = new QTableWidgetItem(
        usable ? file.language : tr("%1 (can't be used)").arg(file.language));
    language->setToolTip(usable ? file.language : file.problem);
    // Short, since it is also a name the language answers to. The whole name is
    // what Remove goes by.
    auto *name = new QTableWidgetItem(QFileInfo(file.name).baseName());
    name->setToolTip(file.name);
    name->setData(Qt::UserRole, file.name);
    const QString others = file.aliases.join(QStringLiteral(", "));
    auto *aliases = new QTableWidgetItem(others);
    aliases->setToolTip(others);
    m_languages->setItem(row, 0, language);
    m_languages->setItem(row, 1, name);
    m_languages->setItem(row, 2, aliases);
  }
  m_removeLanguage->setEnabled(false);  // nothing is selected
}

void PreferencesDialog::languagesChanged() {
  showLanguages();
  if(m_folder == UserContent::dir()) emit preferencesApplied();
}

void PreferencesDialog::onImportLanguage() {
  useTypedContentFolder();
  const QString path = QFileDialog::getOpenFileName(
      this, tr("Import Language"), QString(),
      tr("TextMate grammars (*.json *.tmLanguage *.plist);;All files (*)"));
  if(path.isEmpty()) return;

  const QString name = QFileInfo(path).fileName();
  const QFileInfo existing(UserGrammars::dir(m_folder) + QLatin1Char('/') +
                           name);
  if(existing.exists() &&
     existing.canonicalFilePath() != QFileInfo(path).canonicalFilePath()) {
    const auto choice = QMessageBox::question(
        this, tr("Import Language"),
        tr("A language file named \"%1\" is already there. Replace it?")
            .arg(name));
    if(choice != QMessageBox::Yes) return;
  }

  QString error;
  if(!UserGrammars::importFile(path, &error, m_folder)) {
    QMessageBox::warning(this, tr("Import Language"), error);
    return;
  }
  languagesChanged();
  for(int row = 0; row < m_languages->rowCount(); ++row)
    if(m_languages->item(row, 1)->data(Qt::UserRole).toString() == name)
      m_languages->selectRow(row);
}

void PreferencesDialog::onRemoveLanguage() {
  const int row = m_languages->currentRow();
  if(row < 0) return;
  const QString name = m_languages->item(row, 1)->data(Qt::UserRole).toString();
  const auto choice = QMessageBox::question(
      this, tr("Remove Language"),
      tr("Remove \"%1\"? This deletes the file %2 from your grammars folder.")
          .arg(m_languages->item(row, 0)->text(), name));
  if(choice != QMessageBox::Yes) return;

  if(!UserGrammars::removeFile(name, m_folder))
    QMessageBox::warning(this, tr("Remove Language"),
                         tr("Could not delete the file."));
  languagesChanged();
}

void PreferencesDialog::useTypedContentFolder() {
  const QString before = m_folder;
  m_folder = UserContent::resolved(m_contentFolder->text());
  m_contentFolder->setText(QDir::toNativeSeparators(m_folder));
  if(m_folder == before) return;

  // Each picker keeps its selection if the new folder has that theme too. One
  // standing in for a theme the last folder didn't have tries for that theme
  // again, so going back to the old folder brings it back.
  QComboBox *const pickers[] = {m_themeCombo, m_lightCombo, m_darkCombo};
  QStringList wanted;
  for(int i = 0; i < 3; ++i)
    wanted << (m_missingTheme[i].isEmpty()
                   ? pickers[i]->currentData().toString()
                   : m_missingTheme[i]);
  showThemes(wanted);
  showLanguages();
}

void PreferencesDialog::onBrowseContentFolder() {
  const QString dir = QFileDialog::getExistingDirectory(
      this, tr("Custom Content Folder"), m_folder);
  if(dir.isEmpty()) return;
  m_contentFolder->setText(QDir::toNativeSeparators(dir));
  useTypedContentFolder();
}

void PreferencesDialog::onOpenContentFolder() {
  useTypedContentFolder();
  const QString &dir = m_folder;
  // Create on first use so there's a destination to land in, with the folders
  // inside it to show where things go. If that fails (the location is
  // unwritable), a folder that is already there can still be opened.
  QDir().mkpath(ContentTheme::userThemesDir(dir));
  QDir().mkpath(UserGrammars::dir(dir));
  if(!QDir(dir).exists()) {
    QMessageBox::warning(this, tr("Open Folder"),
                         tr("Couldn't create the folder:\n%1")
                             .arg(QDir::toNativeSeparators(dir)));
    return;
  }
  QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}
