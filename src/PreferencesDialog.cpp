#include "PreferencesDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QShortcut>
#include <QSizePolicy>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include "AboutDialog.h"
#include "ChromeStyle.h"
#include "CodiconFont.h"
#include "ContentTheme.h"
#include "ExternalEditor.h"
#include "Labels.h"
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

// Where a page's icon is kept in the list at the side, to be drawn again when
// the colors change.
constexpr int kGlyphRole = Qt::UserRole;
constexpr int kPageIconSize = 18;

// A codicon glyph as an icon, for a list, which takes no icon font. Empty if
// the font failed to load.
QIcon codiconIcon(char16_t glyph, const QColor &color, qreal ratio) {
  const QString family = Codicon::family();
  if(family.isEmpty()) return {};
  QPixmap pixmap(QSize(kPageIconSize, kPageIconSize) * ratio);
  pixmap.setDevicePixelRatio(ratio);
  pixmap.fill(Qt::transparent);
  QPainter p(&pixmap);
  QFont font(family);
  font.setPixelSize(kPageIconSize);
  p.setFont(font);
  p.setPen(color);
  p.drawText(QRect(0, 0, kPageIconSize, kPageIconSize), Qt::AlignCenter,
             QString(QChar(glyph)));
  p.end();
  QIcon icon;
  // The same one when selected; the style would tint it.
  icon.addPixmap(pixmap, QIcon::Normal);
  icon.addPixmap(pixmap, QIcon::Selected);
  return icon;
}

// Draws the cells of a table whose rows are chosen whole, so that a chosen
// row is one colour from end to end.
//
// A table hands each cell to the style on its own, and the styles make
// different things of a chosen one: Breeze sets the cell that was clicked
// apart from the rest of its row, and the Windows 11 style draws every cell
// as a lozenge of its own, with a bar at its left. So the colour under a
// chosen row is painted here, and the style is left the text to draw on it.
class WholeRowDelegate : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter *painter, const QStyleOptionViewItem &option,
             const QModelIndex &index) const override {
    QStyleOptionViewItem cell = option;
    initStyleOption(&cell, index);
    // Neither the cell the keyboard is on nor the one under the pointer is
    // anything by itself: the row is what is chosen.
    cell.state &= ~(QStyle::State_HasFocus | QStyle::State_MouseOver);
    if(cell.state.testFlag(QStyle::State_Selected)) {
      QPalette::ColorGroup group = QPalette::Inactive;
      if(!cell.state.testFlag(QStyle::State_Enabled))
        group = QPalette::Disabled;
      else if(cell.state.testFlag(QStyle::State_Active))
        group = QPalette::Active;
      painter->fillRect(cell.rect,
                        cell.palette.brush(group, QPalette::Highlight));
      // To the style this is now a cell like any other, whose text happens
      // to be the colour for text on what is chosen.
      for(const QPalette::ColorGroup each :
          {QPalette::Active, QPalette::Inactive, QPalette::Disabled})
        cell.palette.setBrush(
            each, QPalette::Text,
            cell.palette.brush(group, QPalette::HighlightedText));
      cell.state &= ~QStyle::State_Selected;
    }
    const QWidget *widget = cell.widget;
    QStyle *style = widget ? widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &cell, painter, widget);
  }
};
}  // namespace

QVBoxLayout *PreferencesDialog::addPage(char16_t glyph, const QString &name) {
  auto *item = new QListWidgetItem(name, m_pageList);
  item->setData(kGlyphRole, QChar(glyph));
  item->setSizeHint(QSize(0, 36));

  auto *page = new QWidget(m_pages);
  auto *layout = new QVBoxLayout(page);
  layout->setContentsMargins(0, 0, 0, 0);
  auto *title = new QLabel(name, page);
  QFont font = title->font();
  font.setPointSizeF(font.pointSizeF() * 1.3);
  font.setBold(true);
  title->setFont(font);
  layout->addWidget(title);
  layout->addSpacing(6);
  m_pages->addWidget(page);
  return layout;
}

QList<QKeySequence>
PreferencesDialog::pageKeys(int step, const QList<QKeySequence> &systems) {
  // The system's own keys for the next and the previous pane of a window
  // come first, then the ones people reach for there, which the system
  // doesn't always name, and the keys that go from tab to tab in mdv's own
  // window.
  const bool forward = step > 0;
#ifdef Q_OS_MACOS
  // A Mac's way from tab to tab is Command with } and {, and that is all
  // that is added for it: Command with Tab goes from app to app.
  const QList<QKeySequence> always{
      QKeySequence(Qt::CTRL |
                   (forward ? Qt::Key_BraceRight : Qt::Key_BraceLeft)),
      QKeySequence(Qt::CTRL | (forward ? Qt::Key_PageDown : Qt::Key_PageUp))};
#else
  // Ctrl+Tab, which KDE leaves out: its own are Ctrl+PgDown and Ctrl+].
  //
  // Going back it is spelled twice. Shift with Tab arrives as Backtab, and
  // what a key press is matched against differs: on X11 it is Ctrl+Shift+Tab
  // and never Ctrl+Shift+Backtab, though that is the spelling Qt gives for
  // the previous pane, and the one a test can send.
  const QList<QKeySequence> always =
      forward ? QList<QKeySequence>{QKeySequence(Qt::CTRL | Qt::Key_Tab),
                                    QKeySequence(Qt::CTRL | Qt::Key_PageDown)}
              : QList<QKeySequence>{
                    QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab),
                    QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab),
                    QKeySequence(Qt::CTRL | Qt::Key_PageUp)};
#endif
  QList<QKeySequence> keys = systems;
  for(const QKeySequence &key : always)
    if(!keys.contains(key)) keys << key;
  return keys;
}

void PreferencesDialog::stepPage(int step) {
  const int count = m_pageList->count();
  if(count < 2) return;
  // What has the keyboard may be on the page that is about to go out of
  // sight. The list of pages takes it: from there Tab goes into the new one.
  if(const QWidget *focused = focusWidget();
     focused && m_pages->isAncestorOf(focused))
    m_pageList->setFocus(Qt::ShortcutFocusReason);
  // Round the ends: after the last page comes the first.
  m_pageList->setCurrentRow((m_pageList->currentRow() + step + count) % count);
}

void PreferencesDialog::refreshPageList() {
  // From the application's palette; see OutlinePanel::refreshTheme().
  const QPalette pal = QGuiApplication::palette();
  const QColor text = pal.color(QPalette::WindowText);
  const QString sheet = QStringLiteral(R"(
QListWidget {
    background: %1; color: %2; border: none; outline: 0; padding: 12px;
}
QListWidget::item {
    border-radius: 6px; padding-left: 10px; padding-right: 10px;
}
QListWidget::item:hover { background: %1; }
QListWidget::item:selected { background: %3; color: %2; }
)")
                            .arg(cssRgba(text, 0.06), text.name(),
                                 cssRgba(pal.color(QPalette::Highlight), 0.5));
  // Setting it, even to the same, comes back here as a palette change.
  if(sheet == m_pageList->styleSheet()) return;
  m_pageList->setStyleSheet(sheet);
  for(int i = 0; i < m_pageList->count(); ++i) {
    QListWidgetItem *item = m_pageList->item(i);
    item->setIcon(codiconIcon(item->data(kGlyphRole).toChar().unicode(), text,
                              devicePixelRatio()));
  }
}

void PreferencesDialog::changeEvent(QEvent *e) {
  QDialog::changeEvent(e);
  if(m_pageList && (e->type() == QEvent::ApplicationPaletteChange ||
                    e->type() == QEvent::PaletteChange)) {
    refreshPageList();
    refreshEditorHelp();
  }
}

void PreferencesDialog::refreshEditorHelp() {
  if(!m_editorHelp) return;
  // Something to type, set off from the words around it: the fixed-width
  // font on a wash of the text's own color, which reads on light and dark.
  const QColor text = QGuiApplication::palette().color(QPalette::WindowText);
  const auto typed = [&text](const QString &what) {
    return QStringLiteral("<span style=\"font-family: '%1'; "
                          "background-color: %2;\">&nbsp;%3&nbsp;</span>")
        .arg(QFontDatabase::systemFont(QFontDatabase::FixedFont).family(),
             cssRgba(text, 0.1), what.toHtmlEscaped());
  };
  const QString place = typed(QStringLiteral("%f"));
  // A path of the kind this system has, in the quotes it needs.
#ifdef Q_OS_WIN
  const QString quotedExample =
      QStringLiteral("\"C:\\Program Files\\Editor\\editor.exe\" %f");
#elif defined(Q_OS_MACOS)
  const QString quotedExample =
      QStringLiteral("\"/Applications/My Editor.app\" %f");
#else
  const QString quotedExample = QStringLiteral("\"/opt/My Editor/editor\" %f");
#endif
  const QStringList lines{
      tr("Include any command-line arguments after the program name. Use %1 "
         "for the document path. If omitted, the path is appended "
         "automatically.")
          .arg(place),
      tr("If the program's path has spaces in it, put the path in quotes. "
         "%1 never needs them.")
          .arg(place),
      tr("Examples:") + QStringLiteral("<br>") +
          typed(QStringLiteral("code --reuse-window %f")) +
          QStringLiteral("<br>") + typed(quotedExample)};
  QString html;
  for(const QString &line : lines)
    html += QStringLiteral("<p style=\"margin: 0 0 6px 0;\">%1</p>").arg(line);
  if(html != m_editorHelp->text()) m_editorHelp->setText(html);
}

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

  // The pages are listed at the side, with the chosen one beside the list.
  auto *outer = new QHBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);
  m_pageList = new QListWidget(this);
  m_pageList->setAccessibleName(tr("Preferences pages"));
  m_pageList->setFrameShape(QFrame::NoFrame);
  m_pageList->setIconSize(QSize(kPageIconSize, kPageIconSize));
  m_pageList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  outer->addWidget(m_pageList);
  auto *root = new QVBoxLayout;
  root->setContentsMargins(20, 16, 20, 16);
  root->setSpacing(16);
  outer->addLayout(root, /*stretch=*/1);
  m_pages = new QStackedWidget(this);
  root->addWidget(m_pages, /*stretch=*/1);
  connect(m_pageList, &QListWidget::currentRowChanged, m_pages,
          &QStackedWidget::setCurrentIndex);

  QVBoxLayout *appearance = addPage(Codicon::SymbolColor, tr("Appearance"));

  // === Theme ===
  // Combo items show the human-readable name but carry the id (filename stem)
  // as userData so QSettings persists the unambiguous handle. All combos are
  // filled in by reload().
  auto *themeGroup = new QGroupBox(tr("Theme"), appearance->parentWidget());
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

  // The theme maker on the website: change colors with a live preview and a
  // readability check, then download a file the Import button above takes.
  auto *makeTheme =
      new QLabel(QStringLiteral("<a href=\"%1/themes/create/\">%2</a>")
                     .arg(QString::fromLatin1(AboutDialog::homePageUrl()),
                          tr("Make your own theme…")),
                 themeGroup);
  makeTheme->setObjectName(QStringLiteral("makeThemeLink"));
  makeTheme->setToolTip(
      tr("Opens the theme maker on m-d-v.app in your browser."));
  makeTheme->setOpenExternalLinks(true);
  makeTheme->setTextInteractionFlags(Qt::TextBrowserInteraction);
  themeOuter->addWidget(makeTheme);

  appearance->addWidget(themeGroup);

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
  auto *fontsGroup = new QGroupBox(tr("Fonts"), appearance->parentWidget());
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

  appearance->addWidget(fontsGroup);
  appearance->addStretch();

  // === View ===
  QVBoxLayout *viewLayout = addPage(Codicon::Eye, tr("View"));
  QWidget *viewPage = viewLayout->parentWidget();
  m_outlineDefault = new QCheckBox(tr("Show outline by default"), viewPage);
  m_outlineDefault->setToolTip(
      tr("Newly opened documents start with the outline panel shown. Each "
         "document can still be toggled individually."));
  viewLayout->addWidget(m_outlineDefault);
  m_propertiesDefault =
      new QCheckBox(tr("Show properties by default"), viewPage);
  m_propertiesDefault->setToolTip(
      tr("Newly opened documents show their front matter (title, date, tags "
         "and so on) above the text. Each document can still be toggled "
         "individually."));
  viewLayout->addWidget(m_propertiesDefault);
  // Indented under the setting it depends on.
  m_propertiesExpanded = new QCheckBox(tr("Expanded"), viewPage);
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
  m_footnotesExpanded = new QCheckBox(tr("Show footnotes expanded"), viewPage);
  m_footnotesExpanded->setToolTip(
      tr("Newly opened documents list their footnotes after the text, "
         "rather than as a single line to click. Each document can still be "
         "opened and closed individually."));
  viewLayout->addWidget(m_footnotesExpanded);
  m_smoothJumping = new QCheckBox(tr("Smooth jumping"), viewPage);
  m_smoothJumping->setToolTip(
      tr("Glide to a new place in the document (from the outline, a link, "
         "Find, Page Up/Down or a click in the scrollbar) instead of "
         "switching to it at once. Jumps are always immediate when "
         "animations are turned off in the system settings."));
  viewLayout->addWidget(m_smoothJumping);
  m_tabStatusColors = new QCheckBox(tr("Show status colors"), viewPage);
  m_tabStatusColors->setToolTip(
      tr("Turn a tab's name green when its file was updated while you were on "
         "another tab, and red when the file has been deleted. The path at "
         "the bottom of the window turns red too. Only for documents watched "
         "for changes."));
  viewLayout->addWidget(m_tabStatusColors);
  viewLayout->addStretch();

  // === Languages ===
  QVBoxLayout *languageLayout = addPage(Codicon::Code, tr("Languages"));
  QWidget *languagePage = languageLayout->parentWidget();
  m_languages = new QTableWidget(0, 3, languagePage);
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
  m_languages->setItemDelegate(new WholeRowDelegate(m_languages));
  m_languages->setSelectionMode(QAbstractItemView::SingleSelection);
  m_languages->setTabKeyNavigation(false);  // Tab goes on to the buttons
  // It has the rest of the page, and scrolls; no need to ask for more.
  m_languages->setMinimumHeight(0);
  m_languages->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
  languageLayout->addWidget(m_languages, /*stretch=*/1);
  auto *importLanguage = new QPushButton(tr("Import..."), languagePage);
  importLanguage->setToolTip(
      tr("Add a language from a TextMate grammar file (.tmLanguage.json)."));
  m_removeLanguage = new QPushButton(tr("Remove"), languagePage);
  m_removeLanguage->setToolTip(tr("Delete the selected language's file."));
  importLanguage->setAutoDefault(false);
  m_removeLanguage->setAutoDefault(false);
  auto *languageRow = new QHBoxLayout;
  languageRow->addStretch(1);
  languageRow->addWidget(importLanguage);
  languageRow->addWidget(m_removeLanguage);
  languageLayout->addLayout(languageRow);

  connect(importLanguage, &QPushButton::clicked, this,
          &PreferencesDialog::onImportLanguage);
  connect(m_removeLanguage, &QPushButton::clicked, this,
          &PreferencesDialog::onRemoveLanguage);
  connect(m_languages, &QTableWidget::itemSelectionChanged, this, [this] {
    m_removeLanguage->setEnabled(!m_languages->selectedItems().isEmpty());
  });

  // === Custom content ===
  QVBoxLayout *contentLayout = addPage(Codicon::Folder, tr("Custom content"));
  QWidget *contentPage = contentLayout->parentWidget();
  m_contentFolder = new QLineEdit(contentPage);
  m_contentFolder->setToolTip(
      tr("Where mdv keeps the themes and languages you import. Files already "
         "in the old folder stay there. Clear "
         "the box to go back to the usual folder."));
  auto *browse = new QPushButton(tr("Browse..."), contentPage);
  browse->setToolTip(tr("Choose a different folder."));
  auto *open = new QPushButton(tr("Open"), contentPage);
  open->setToolTip(tr("Open this folder in the file manager."));
  // Enter in the box means OK, not one of these.
  browse->setAutoDefault(false);
  open->setAutoDefault(false);
  contentLayout->addWidget(
      new QLabel(tr("Folder for your own content:"), contentPage));
  // The box has the full width to itself, so the whole path shows.
  contentLayout->addWidget(m_contentFolder);
  auto *contentRow = new QHBoxLayout;
  contentRow->addStretch(1);
  contentRow->addWidget(browse);
  contentRow->addWidget(open);
  contentLayout->addLayout(contentRow);
  contentLayout->addStretch();

  connect(m_contentFolder, &QLineEdit::editingFinished, this,
          &PreferencesDialog::useTypedContentFolder);
  connect(browse, &QPushButton::clicked, this,
          &PreferencesDialog::onBrowseContentFolder);
  connect(open, &QPushButton::clicked, this,
          &PreferencesDialog::onOpenContentFolder);

  // === External editor ===
  if(ExternalEditor::available()) {
    QVBoxLayout *editorLayout = addPage(Codicon::Edit, tr("External editor"));
    QWidget *editorPage = editorLayout->parentWidget();
    editorLayout->addWidget(new QLabel(
        tr("Choose how documents are opened for editing."), editorPage));
    // Named in reload(), for the editor the system has at that moment.
    m_editorSystem = new QRadioButton(editorPage);
    m_editorSystem->setObjectName(QStringLiteral("externalEditorSystem"));
    m_editorCustom = new QRadioButton(tr("Use a custom editor"), editorPage);
    m_editorCustom->setObjectName(QStringLiteral("externalEditorCustom"));
    editorLayout->addWidget(m_editorSystem);
    editorLayout->addWidget(m_editorCustom);

    // What a custom editor needs, indented under its button, and greyed
    // while the system's is the one in use.
    m_editorDetails = new QWidget(editorPage);
    auto *details = new QVBoxLayout(m_editorDetails);
    details->setContentsMargins(
        style()->pixelMetric(QStyle::PM_ExclusiveIndicatorWidth) +
            style()->pixelMetric(QStyle::PM_RadioButtonLabelSpacing),
        0, 0, 0);
    details->addWidget(new QLabel(tr("Editor command"), m_editorDetails));
    m_editor = new QLineEdit(m_editorDetails);
    m_editor->setObjectName(QStringLiteral("externalEditor"));
    auto *browseEditor = new QPushButton(tr("Browse..."), m_editorDetails);
    browseEditor->setObjectName(QStringLiteral("externalEditorBrowse"));
    browseEditor->setToolTip(tr("Pick the program from your files."));
    browseEditor->setAutoDefault(false);  // Enter in the box means OK
    auto *commandRow = new QHBoxLayout;
    commandRow->addWidget(m_editor, /*stretch=*/1);
    commandRow->addWidget(browseEditor);
    details->addLayout(commandRow);
    m_editorHelp = new QLabel(m_editorDetails);
    m_editorHelp->setObjectName(QStringLiteral("externalEditorHelp"));
    m_editorHelp->setTextFormat(Qt::RichText);
    m_editorHelp->setWordWrap(true);
    // As wide as the row above it, whatever it says. A label that wraps
    // otherwise asks for room to be wide in, and the dialog grows to give it.
    m_editorHelp->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    details->addWidget(m_editorHelp);
    editorLayout->addWidget(m_editorDetails);
    editorLayout->addStretch();
    refreshEditorHelp();

    connect(m_editorCustom, &QRadioButton::toggled, m_editorDetails,
            &QWidget::setEnabled);
    // Chosen by hand, the next thing is to type the command.
    connect(m_editorCustom, &QRadioButton::clicked, m_editor,
            qOverload<>(&QWidget::setFocus));
    connect(browseEditor, &QPushButton::clicked, this,
            &PreferencesDialog::onChooseEditor);
  }

  // As wide as the longest name needs, and no wider.
  int widest = 0;
  for(int i = 0; i < m_pageList->count(); ++i)
    widest = qMax(widest, m_pageList->fontMetrics().horizontalAdvance(
                              m_pageList->item(i)->text()));
  // Beside the name: the icon, and the room around both.
  m_pageList->setFixedWidth(widest + kPageIconSize + 64);
  refreshPageList();
  m_pageList->setCurrentRow(0);

  // From page to page by keyboard, forwards and back.
  for(const int step : {+1, -1}) {
    auto *shortcut = new QShortcut(this);
    shortcut->setKeys(pageKeys(
        step,
        QKeySequence::keyBindings(step > 0 ? QKeySequence::NextChild
                                           : QKeySequence::PreviousChild)));
    shortcut->setContext(Qt::WindowShortcut);
    connect(shortcut, &QShortcut::activated, this, [this, step] {
      stepPage(step);
    });
    // Where one press answers to two of its spellings, it is told of that
    // and not of the press. They are all this one's, and mean the same.
    connect(shortcut, &QShortcut::activatedAmbiguously, this, [this, step] {
      stepPage(step);
    });
  }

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

  // Last, since it creates the window on Windows. One created before the dialog
  // has its size goes back to that size on its way to another screen, and the
  // dialog is laid out far too small.
  resize(sizeHint());
  applyWindowsChrome(this);
}

void PreferencesDialog::reload() {
  // Called from the constructor and by MainWindow::onPreferences before
  // each exec(). Idempotent — pulls every widget back to the persisted
  // value so cancelled edits don't leak into the next opening.
  QSettings s;

  m_folder = UserContent::dir();
  m_contentFolder->setText(QDir::toNativeSeparators(m_folder));
  for(QString &theme : m_missingTheme) theme.clear();

  m_followSystem->setChecked(ContentTheme::followsSystem());

  // Repopulate every picker from disk each time so themes imported or deleted
  // in a previous session (or in this one) are reflected, then select the
  // persisted choices.
  QStringList saved;
  for(const auto all = ContentTheme::themeSettingKeys();
      const QString &key : all)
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
  m_footnotesExpanded->setChecked(
      s.value(QStringLiteral("footnotes/expandByDefault"), false).toBool());
  m_smoothJumping->setChecked(
      s.value(QStringLiteral("view/smoothJumping"), true).toBool());
  m_tabStatusColors->setChecked(
      s.value(QStringLiteral("view/tabStatusColors"), true).toBool());

  if(m_editor) {
    // The system's editor by name, where it gives one.
    const std::optional<QString> system = ExternalEditor::systemEditorName();
    QString label = tr("Use system default");
    if(!system) label = tr("Use system default (none found)");
    else if(!system->isEmpty())
      label = tr("Use system default (%1)").arg(literalLabel(*system));
    m_editorSystem->setText(label);
    const bool custom = s.value(ExternalEditor::customKey(), false).toBool();
    m_editorCustom->setChecked(custom);
    m_editorSystem->setChecked(!custom);
    m_editorDetails->setEnabled(custom);
    m_editor->setText(s.value(ExternalEditor::commandKey()).toString());
  }
}

void PreferencesDialog::saveThemeSelection() {
  QSettings s;
  s.setValue(QStringLiteral("theme/followSystem"), m_followSystem->isChecked());
  // A saved theme that isn't there stays saved, unless the user picked another
  // (see ContentTheme::forgetMissingThemes). A folder they have just changed to
  // is taken as it is.
  const bool sameFolder = m_folder == UserContent::dir();
  const QStringList keys = ContentTheme::themeSettingKeys();
  const std::array<QComboBox *, 3> pickers = {m_themeCombo, m_lightCombo,
                                              m_darkCombo};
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
  s.setValue(QStringLiteral("footnotes/expandByDefault"),
             m_footnotesExpanded->isChecked());
  s.setValue(QStringLiteral("view/smoothJumping"),
             m_smoothJumping->isChecked());
  s.setValue(QStringLiteral("view/tabStatusColors"),
             m_tabStatusColors->isChecked());
  if(m_editor) {
    // The command is kept while the system's editor is in use, to come back
    // to. A custom editor with no command is the system's.
    const QString typed = m_editor->text().trimmed();
    if(typed.isEmpty()) s.remove(ExternalEditor::commandKey());
    else s.setValue(ExternalEditor::commandKey(), typed);
    if(m_editorCustom->isChecked() && !typed.isEmpty())
      s.setValue(ExternalEditor::customKey(), true);
    else s.remove(ExternalEditor::customKey());
  }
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
  for(const auto all = ContentTheme::availableThemes(m_folder);
      const QString &id : all) {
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
  for(const auto all = ContentTheme::availableThemes(m_folder);
      const QString &id : all) {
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
  const std::array<QComboBox *, 3> pickers = {m_themeCombo, m_lightCombo,
                                              m_darkCombo};
  const QStringList keys = ContentTheme::themeSettingKeys();
  QSettings s;
  const bool inUse = m_folder == UserContent::dir();
  bool storedChoiceChanged = false;
  std::array<QString, 3> selection;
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
  std::array<QString, 3> selection;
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
  for(const auto all = UserGrammars::files(m_folder);
      const UserGrammars::File &file : all) {
    const int row = m_languages->rowCount();
    m_languages->insertRow(row);
    const bool usable = file.problem.isEmpty();
    QString shown = file.language;
    QString tip = file.language;
    if(!usable) {
      shown = tr("%1 (can't be used)").arg(file.language);
      tip = file.problem;
    } else if(file.injection) {
      // Not a language of its own: it adds to others.
      shown =
          file.addsTo.isEmpty()
              ? tr("%1 (adds to other languages)").arg(file.language)
              : tr("%1 (adds to %2)")
                    .arg(file.language, file.addsTo.join(QStringLiteral(", ")));
      tip = tr("Adds to: %1").arg(file.selector);
    }
    auto *language = new QTableWidgetItem(shown);
    language->setToolTip(tip);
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
  const std::array<QComboBox *, 3> pickers = {m_themeCombo, m_lightCombo,
                                              m_darkCombo};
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

void PreferencesDialog::onChooseEditor() {
#ifdef Q_OS_WIN
  const QString from = qEnvironmentVariable("ProgramFiles");
  const QString kinds = tr("Programs (*.exe *.cmd *.bat);;All files (*)");
#elif defined(Q_OS_MACOS)
  const QString from = QStringLiteral("/Applications");
  const QString kinds;
#else
  const QString from = QStringLiteral("/usr/bin");
  const QString kinds;
#endif
  const QString path =
      QFileDialog::getOpenFileName(this, tr("Choose an Editor"), from, kinds);
  if(path.isEmpty()) return;
  // In quotes, so that it reads as one thing with whatever options are
  // typed after it, spaces in it or not: the pattern to follow is on show.
  m_editor->setText(QLatin1Char('"') + QDir::toNativeSeparators(path) +
                    QLatin1Char('"'));
}
