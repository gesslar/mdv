// The Preferences dialog (src/PreferencesDialog.*): what it shows, what OK /
// Apply / Cancel do, importing and deleting themes, and that applied changes
// reach the documents that are open.

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QProxyStyle>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QWindow>

#include "DocumentHarness.h"
#include "EditorArea.h"
#include "EditorGroup.h"
#include "ExternalEditor.h"
#include "MainWindow.h"
#include "PreferencesDialog.h"
#include "TestSupport.h"
#include "UserContent.h"
#include "UserGrammars.h"

using namespace mdvtest;

namespace {

QByteArray themeJson(const QByteArray &name, const QByteArray &type,
                     const QByteArray &background = "#102030") {
  return "{\"name\":\"" + name + "\",\"type\":\"" + type +
         "\",\"colors\":{\"text.foreground\":\"#808080\","
         "\"text.background\":\"" +
         background + "\"}}";
}

// A grammar that colors one word.
// A style that, like the Windows 11 one, draws each chosen cell of a table
// as a lozenge of its own, and the one the keyboard is on in another color.
class LozengeStyle : public QProxyStyle {
public:
  void drawPrimitive(PrimitiveElement element, const QStyleOption *option,
                     QPainter *painter, const QWidget *widget) const override {
    if(element == PE_PanelItemViewItem &&
       option->state.testAnyFlags(State_Selected | State_HasFocus |
                                  State_MouseOver)) {
      painter->fillRect(option->rect.adjusted(4, 4, -4, -4),
                        option->state.testFlag(State_HasFocus) ? Qt::green
                                                               : Qt::red);
      return;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
  }
};

QByteArray grammarJson(const QByteArray &name,
                       const QByteArray &aliases = "[]") {
  return "{\"aliases\":" + aliases + ",\"name\":\"" + name +
         "\",\"scopeName\":\"source." + name +
         "\",\"patterns\":[{\"match\":\"\\\\bzap\\\\b\","
         "\"name\":\"keyword.control\"}]}";
}

// Stands in for the system file manager so nothing is really launched.
class UrlCatcher : public QObject {
  Q_OBJECT
public:
  QList<QUrl> urls;
public slots:
  void open(const QUrl &url) { urls.append(url); }
};

// Handles on the dialog's controls, found the way a user would name them.
struct Controls {
  QCheckBox *followSystem = nullptr;
  QCheckBox *outlineDefault = nullptr;
  QCheckBox *propertiesDefault = nullptr;
  QCheckBox *propertiesExpanded = nullptr;
  QCheckBox *footnotesExpanded = nullptr;
  QCheckBox *smoothJumping = nullptr;
  QCheckBox *tabStatusColors = nullptr;
  QComboBox *theme = nullptr;
  QComboBox *light = nullptr;
  QComboBox *dark = nullptr;
  QFontComboBox *prose = nullptr;
  QFontComboBox *mono = nullptr;
  QSpinBox *size = nullptr;
  QPushButton *ok = nullptr;
  QPushButton *apply = nullptr;
  QPushButton *cancel = nullptr;

  explicit Controls(QDialog *d) {
    for(QCheckBox *c : d->findChildren<QCheckBox *>()) {
      if(c->text().contains(QLatin1String("system"))) followSystem = c;
      if(c->text().contains(QLatin1String("outline"))) outlineDefault = c;
      if(c->text().contains(QLatin1String("properties"))) propertiesDefault = c;
      if(c->text() == QLatin1String("Expanded")) propertiesExpanded = c;
      if(c->text().contains(QLatin1String("footnotes"))) footnotesExpanded = c;
      if(c->text() == QLatin1String("Smooth jumping")) smoothJumping = c;
      if(c->text().contains(QLatin1String("status colors")))
        tabStatusColors = c;
    }
    QList<QComboBox *> plain;
    for(QComboBox *c : d->findChildren<QComboBox *>()) {
      if(auto *f = qobject_cast<QFontComboBox *>(c)) {
        if(f->fontFilters() & QFontComboBox::MonospacedFonts) mono = f;
        else prose = f;
      } else {
        plain << c;
      }
    }
    if(plain.size() == 3) {
      theme = plain[0];
      light = plain[1];
      dark = plain[2];
    }
    size = d->findChild<QSpinBox *>();
    auto *box = d->findChild<QDialogButtonBox *>();
    ok = box->button(QDialogButtonBox::Ok);
    apply = box->button(QDialogButtonBox::Apply);
    cancel = box->button(QDialogButtonBox::Cancel);
  }

  bool complete() const {
    return followSystem && outlineDefault && propertiesDefault &&
           propertiesExpanded && footnotesExpanded && smoothJumping &&
           tabStatusColors && theme && light && dark && prose && mono && size &&
           ok && apply && cancel;
  }
};

// The small icon button next to a control, by its tooltip's first word(s).
QToolButton *toolButton(QWidget *dialog, const QString &tipStart,
                        QComboBox *beside = nullptr) {
  for(QToolButton *b : dialog->findChildren<QToolButton *>()) {
    if(!b->toolTip().startsWith(tipStart)) continue;
    if(beside && b->y() != beside->y() &&
       qAbs(b->geometry().center().y() - beside->geometry().center().y()) > 12)
      continue;
    if(beside && b->parentWidget() != beside->parentWidget()) continue;
    return b;
  }
  return nullptr;
}

// The box holding the program documents are edited with.
QLineEdit *editorBox(QWidget *dialog) {
  return dialog->findChild<QLineEdit *>(QStringLiteral("externalEditor"));
}

// The External editor page: which editor, and the command for a custom one.
struct EditorControls {
  QRadioButton *system = nullptr;
  QRadioButton *custom = nullptr;
  QLineEdit *box = nullptr;
  QPushButton *browse = nullptr;
  QLabel *help = nullptr;

  explicit EditorControls(QWidget *d)
      : system(d->findChild<QRadioButton *>(
            QStringLiteral("externalEditorSystem"))),
        custom(d->findChild<QRadioButton *>(
            QStringLiteral("externalEditorCustom"))),
        box(editorBox(d)), browse(d->findChild<QPushButton *>(
                               QStringLiteral("externalEditorBrowse"))),
        help(d->findChild<QLabel *>(QStringLiteral("externalEditorHelp"))) {}

  bool complete() const { return system && custom && box && browse && help; }
};

// The box holding the custom content folder, and the buttons beside it.
QLineEdit *folderBox(QWidget *dialog) {
  for(QLineEdit *e : dialog->findChildren<QLineEdit *>())
    if(e->toolTip().startsWith(QLatin1String("Where mdv keeps"))) return e;
  return nullptr;
}

// The button beside it that chooses another folder. There is a "Browse..."
// on the External editor page too, so its label doesn't tell them apart.
QPushButton *folderBrowse(QWidget *dialog) {
  for(QPushButton *b : dialog->findChildren<QPushButton *>())
    if(b->toolTip().startsWith(QLatin1String("Choose a different folder")))
      return b;
  return nullptr;
}

QPushButton *pushButton(QWidget *dialog, const QString &text) {
  for(QPushButton *b : dialog->findChildren<QPushButton *>())
    if(b->text() == text) return b;
  return nullptr;
}

QStringList itemsOf(QComboBox *c) {
  QStringList out;
  for(int i = 0; i < c->count(); ++i) out << c->itemData(i).toString();
  return out;
}

bool selectTheme(QComboBox *c, const QString &id) {
  const int i = c->findData(id);
  if(i < 0) return false;
  c->setCurrentIndex(i);
  return true;
}

// Every stored setting, for "nothing changed" comparisons.
QMap<QString, QVariant> storedSettings() {
  QSettings s;
  QMap<QString, QVariant> out;
  for(const QString &k : s.allKeys()) out.insert(k, s.value(k));
  return out;
}

}  // namespace

class TestPreferences : public QObject {
  Q_OBJECT

  QString m_dir;
  int m_serial = 0;
  QPointer<PreferencesDialog> m_dialog;
  QPointer<MainWindow> m_window;

  PreferencesDialog *dialog() {
    if(!m_dialog) {
      m_dialog = new PreferencesDialog;
      m_dialog->show();
      if(!QTest::qWaitForWindowExposed(m_dialog)) qFatal("dialog not exposed");
    }
    return m_dialog;
  }

  // What MainWindow does each time the user opens Preferences.
  void reopen() {
    dialog()->reload();
    dialog()->show();
    QTest::qWait(10);
  }

  static void settle() {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTest::qWait(20);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  // Bring the External editor page, the last one, to the front.
  void showLanguagesPage() {
    dialog()->findChild<QListWidget *>()->setCurrentRow(2);
    QTest::qWait(20);
  }

  void showEditorPage() {
    auto *list = dialog()->findChild<QListWidget *>();
    list->setCurrentRow(list->count() - 1);
    QTest::qWait(20);
  }

  QString themeFile(const QString &fileName, const QByteArray &json) {
    return writeFile(m_dir, fileName, json);
  }

private slots:
  void init() {
    resetState();
    // Most of these tests work the single theme picker, which is only there
    // when the theme isn't following the system. A fresh install does follow
    // it; aFreshInstallShowsTheDefaults() covers that.
    QSettings().setValue(QStringLiteral("theme/followSystem"), false);
    m_dir = sandbox().path() + QStringLiteral("/prefs%1").arg(++m_serial);
    QDir().mkpath(m_dir);
  }

  void cleanup() {
    delete m_dialog;
    delete m_window;
    settle();
  }

  // === Pages ============================================================

  void thePagesAreListedAtTheSide() {
    auto *list = dialog()->findChild<QListWidget *>();
    auto *pages = dialog()->findChild<QStackedWidget *>();
    QVERIFY(list && pages);
    QStringList names;
    for(int i = 0; i < list->count(); ++i) names << list->item(i)->text();
    QCOMPARE(names,
             (QStringList{QStringLiteral("Appearance"), QStringLiteral("View"),
                          QStringLiteral("Languages"),
                          QStringLiteral("Custom content"),
                          QStringLiteral("External editor")}));
    QCOMPARE(pages->count(), list->count());

    // Each name is readable in full, and shows its own page.
    const Controls c(dialog());
    const QList<QWidget *> onPage{c.theme, c.smoothJumping,
                                  dialog()->findChild<QTableWidget *>(),
                                  folderBox(dialog()), editorBox(dialog())};
    QCOMPARE(list->currentRow(), 0);
    for(int i = 0; i < list->count(); ++i) {
      QVERIFY(list->visualItemRect(list->item(i)).width() >
              list->fontMetrics().horizontalAdvance(names.at(i)));
      QTest::mouseClick(list->viewport(), Qt::LeftButton, {},
                        list->visualItemRect(list->item(i)).center());
      for(int j = 0; j < onPage.size(); ++j)
        QCOMPARE(onPage.at(j)->isVisible(), i == j);
    }
  }

  // A window made before the dialog has its size goes back to what it was when
  // shown on another screen, and Qt complains of widths below zero.
  void itsWindowIsMadeAtItsFullSize() {
    const PreferencesDialog d;
    QCOMPARE(d.size(), d.sizeHint());
    d.winId();  // created here, unless it was already
    QCOMPARE(d.windowHandle()->size(), d.size());
#ifndef Q_OS_WIN
    const PreferencesDialog fresh;
    QVERIFY(!fresh.testAttribute(Qt::WA_WState_Created));
#endif
  }

  // KDE's keys for the next and the previous pane are Ctrl+PgDown and
  // Ctrl+], with no Ctrl+Tab. Whatever the system names, the keys people
  // reach for there are bound, and the system's own come first.
  void theKeysPeopleReachForGoThroughThePagesWhateverTheSystemNames() {
    const QKeySequence bracket(QStringLiteral("Ctrl+]"));
    const QKeySequence pageDown(QStringLiteral("Ctrl+PgDown"));
    const QList<QKeySequence> forward =
        PreferencesDialog::pageKeys(+1, {pageDown, bracket});
    QCOMPARE(forward.value(0), pageDown);
    QCOMPARE(forward.value(1), bracket);
    QCOMPARE(forward.count(pageDown), 1);
    const QList<QKeySequence> back = PreferencesDialog::pageKeys(-1, {});
#ifdef Q_OS_MACOS
    // A Mac's own way from tab to tab, and no Tab: with Command, that goes
    // from app to app.
    QVERIFY(forward.contains(QKeySequence(Qt::CTRL | Qt::Key_BraceRight)));
    QVERIFY(back.contains(QKeySequence(Qt::CTRL | Qt::Key_BraceLeft)));
    QVERIFY(!forward.contains(QKeySequence(Qt::CTRL | Qt::Key_Tab)));
    QVERIFY(!forward.contains(QKeySequence(Qt::META | Qt::Key_Tab)));
#else
    QVERIFY(forward.contains(QKeySequence(Qt::CTRL | Qt::Key_Tab)));
    // Both spellings: a real press on X11 answers to the first alone, and
    // one sent by a test to the second.
    QVERIFY(back.contains(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab)));
    QVERIFY(
        back.contains(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab)));
#endif
    QVERIFY(back.contains(QKeySequence(Qt::CTRL | Qt::Key_PageUp)));
    QVERIFY(!back.contains(pageDown));
  }

  // The system's keys for the next and the previous pane, Ctrl+Tab, and
  // mdv's own for the next and the previous tab, go from page to page.
  void thePagesCanBeGoneThroughByKeyboard_data() {
    QTest::addColumn<QKeySequence>("next");
    QTest::addColumn<QKeySequence>("previous");
    const auto first = [](QKeySequence::StandardKey key) {
      const QList<QKeySequence> keys = QKeySequence::keyBindings(key);
      return keys.isEmpty() ? QKeySequence() : keys.constFirst();
    };
    QTest::newRow("the system's")
        << first(QKeySequence::NextChild) << first(QKeySequence::PreviousChild);
    QTest::newRow("mdv's") << QKeySequence(QStringLiteral("Ctrl+PgDown"))
                           << QKeySequence(QStringLiteral("Ctrl+PgUp"));
#ifdef Q_OS_MACOS
    QTest::newRow("a Mac's braces")
        << QKeySequence(Qt::CTRL | Qt::Key_BraceRight)
        << QKeySequence(Qt::CTRL | Qt::Key_BraceLeft);
#else
    QTest::newRow("Ctrl+Tab")
        << QKeySequence(Qt::CTRL | Qt::Key_Tab)
        << QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab);
#endif
  }
  void thePagesCanBeGoneThroughByKeyboard() {
    QFETCH(QKeySequence, next);
    QFETCH(QKeySequence, previous);
    if(next.isEmpty() || previous.isEmpty())
      QSKIP("this system has no keys of its own for it");
    auto *list = dialog()->findChild<QListWidget *>();
    auto *pages = dialog()->findChild<QStackedWidget *>();
    const int count = list->count();
    QVERIFY(count > 2);
    QCOMPARE(list->currentRow(), 0);
    for(int page = 1; page < count; ++page) {
      QTest::keySequence(dialog(), next);
      QCOMPARE(list->currentRow(), page);
      QCOMPARE(pages->currentIndex(), page);
    }
    // After the last page comes the first, and before the first the last.
    QTest::keySequence(dialog(), next);
    QCOMPARE(list->currentRow(), 0);
    QTest::keySequence(dialog(), previous);
    QCOMPARE(list->currentRow(), count - 1);
    QTest::keySequence(dialog(), previous);
    QCOMPARE(list->currentRow(), count - 2);
    QCOMPARE(pages->currentIndex(), count - 2);
  }

  // Wherever the keyboard is: in a box, a list or the table. It is not left
  // on a page that has gone out of sight.
  void thePageKeysWorkFromInsideAPage() {
    auto *list = dialog()->findChild<QListWidget *>();
    auto *pages = dialog()->findChild<QStackedWidget *>();
    const QKeySequence next(QStringLiteral("Ctrl+PgDown"));
    const QKeySequence previous(QStringLiteral("Ctrl+PgUp"));
    const Controls c(dialog());
    const QList<QWidget *> onPage{c.theme, c.smoothJumping,
                                  dialog()->findChild<QTableWidget *>(),
                                  folderBox(dialog())};
    // The keyboard is on the list of pages, and Tab goes from there into
    // the page now shown.
    const auto tabGoesIntoThePage = [&] {
      if(!list->hasFocus()) return false;
      if(pages->isAncestorOf(QApplication::focusWidget())) return false;
      QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
      return pages->currentWidget()->isAncestorOf(QApplication::focusWidget());
    };
    for(int page = 0; page < onPage.size(); ++page) {
      list->setCurrentRow(page);
      onPage.at(page)->setFocus();
      QTRY_VERIFY(onPage.at(page)->hasFocus());
      QTest::keySequence(onPage.at(page), next);
      QCOMPARE(list->currentRow(), page + 1);
      QVERIFY(tabGoesIntoThePage());
    }
    // Backwards, and round the end: from the first page to the last.
    list->setCurrentRow(1);
    onPage.at(1)->setFocus();
    QTRY_VERIFY(onPage.at(1)->hasFocus());
    QTest::keySequence(onPage.at(1), previous);
    QCOMPARE(list->currentRow(), 0);
    QVERIFY(tabGoesIntoThePage());
    QTest::keySequence(QApplication::focusWidget(), previous);
    QCOMPARE(list->currentRow(), list->count() - 1);
    QVERIFY(tabGoesIntoThePage());

    // On a button under the pages, it stays there.
    c.ok->setFocus();
    QTest::keySequence(c.ok, next);
    QVERIFY(c.ok->hasFocus());
  }

  void okSavesChangesFromEveryPage() {
    const Controls c(dialog());
    auto *list = dialog()->findChild<QListWidget *>();
    c.size->setValue(c.size->value() + 1);
    const int size = c.size->value();
    list->setCurrentRow(1);
    const bool smooth = !c.smoothJumping->isChecked();
    c.smoothJumping->setChecked(smooth);
    list->setCurrentRow(3);
    c.ok->click();
    PreferencesDialog again;
    const Controls after(&again);
    QCOMPARE(after.size->value(), size);
    QCOMPARE(after.smoothJumping->isChecked(), smooth);
  }

  // === What the dialog shows =============================================

  void aFreshInstallShowsTheDefaults() {
    QSettings().remove(QStringLiteral("theme/followSystem"));
    const Controls c(dialog());
    QVERIFY(c.complete());
    QVERIFY(c.followSystem->isChecked());
    QVERIFY(!c.theme->isVisible());
    QVERIFY(c.light->isVisible());
    QVERIFY(c.dark->isVisible());
    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("suit-and-tie"));
    QCOMPARE(c.light->currentData().toString(), QStringLiteral("suit-and-tie"));
    QCOMPARE(c.dark->currentData().toString(), QStringLiteral("tuxedo"));
    QCOMPARE(c.size->value(), 14);
    QVERIFY(!c.outlineDefault->isChecked());
  }

  void theDialogShowsWhatIsStored() {
    QSettings s;
    s.setValue(QStringLiteral("theme/followSystem"), true);
    s.setValue(QStringLiteral("theme/content"), QStringLiteral("corporate"));
    s.setValue(QStringLiteral("theme/light"), QStringLiteral("sky-diving"));
    s.setValue(QStringLiteral("theme/dark"), QStringLiteral("bubblegum-goth"));
    s.setValue(QStringLiteral("fonts/prose.size"), 19);
    s.setValue(QStringLiteral("outline/showByDefault"), true);

    const Controls c(dialog());
    QVERIFY(c.followSystem->isChecked());
    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("corporate"));
    QCOMPARE(c.light->currentData().toString(), QStringLiteral("sky-diving"));
    QCOMPARE(c.dark->currentData().toString(),
             QStringLiteral("bubblegum-goth"));
    QCOMPARE(c.size->value(), 19);
    QVERIFY(c.outlineDefault->isChecked());
  }

  void thePickersOfferTheRightThemes() {
    const Controls c(dialog());
    QCOMPARE(itemsOf(c.theme), ContentTheme::availableThemes());
    QCOMPARE(c.light->count(), 4);
    QCOMPARE(c.dark->count(), 4);
    for(const QString &id : itemsOf(c.light))
      QCOMPARE(ContentTheme::typeFor(id), QStringLiteral("light"));
    for(const QString &id : itemsOf(c.dark))
      QCOMPARE(ContentTheme::typeFor(id), QStringLiteral("dark"));
    // Shown by their proper names.
    QCOMPARE(c.theme->currentText(), QStringLiteral("Suit and Tie"));
  }

  // "Follow system" swaps the single picker for a light/dark pair.
  void followSystemSwitchesBetweenOnePickerAndAPair() {
    const Controls c(dialog());
    QVERIFY(c.theme->isVisible());
    QVERIFY(!c.light->isVisible());
    QVERIFY(!c.dark->isVisible());
    c.followSystem->click();
    QVERIFY(!c.theme->isVisible());
    QVERIFY(c.light->isVisible());
    QVERIFY(c.dark->isVisible());
    c.followSystem->click();
    QVERIFY(c.theme->isVisible());
    QVERIFY(!c.light->isVisible());
  }

  void theFontSizeIsKeptWithinAReadableRange() {
    const Controls c(dialog());
    c.size->setValue(2);
    QCOMPARE(c.size->value(), 8);
    c.size->setValue(500);
    QCOMPARE(c.size->value(), 48);
  }

  // === OK / Apply / Cancel ===============================================

  void okSavesEverythingAndCloses() {
    const Controls c(dialog());
    QSignalSpy applied(dialog(), &PreferencesDialog::preferencesApplied);
    QVERIFY(selectTheme(c.theme, QStringLiteral("whiteboard")));
    QVERIFY(selectTheme(c.light, QStringLiteral("cherry-adjacent")));
    QVERIFY(selectTheme(c.dark, QStringLiteral("corporate")));
    c.size->setValue(17);
    c.outlineDefault->setChecked(true);
    c.ok->click();

    QSettings s;
    QCOMPARE(s.value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("whiteboard"));
    QCOMPARE(s.value(QStringLiteral("theme/light")).toString(),
             QStringLiteral("cherry-adjacent"));
    QCOMPARE(s.value(QStringLiteral("theme/dark")).toString(),
             QStringLiteral("corporate"));
    QCOMPARE(s.value(QStringLiteral("theme/followSystem")).toBool(), false);
    QCOMPARE(s.value(QStringLiteral("fonts/prose.size")).toInt(), 17);
    QCOMPARE(s.value(QStringLiteral("outline/showByDefault")).toBool(), true);
    QCOMPARE(applied.count(), 1);
    QVERIFY(!dialog()->isVisible());
    QCOMPARE(dialog()->result(), int(QDialog::Accepted));
  }

  // Footnotes are behind their bar unless told otherwise.
  void theFootnotesSettingIsSaved() {
    const Controls c(dialog());
    QVERIFY(!c.footnotesExpanded->isChecked());
    c.footnotesExpanded->setChecked(true);
    c.ok->click();
    QCOMPARE(
        QSettings().value(QStringLiteral("footnotes/expandByDefault")).toBool(),
        true);
    reopen();
    QVERIFY(Controls(dialog()).footnotesExpanded->isChecked());
  }

  // Shown but collapsed unless told otherwise; "Expanded" only means
  // something while the panel is shown.
  void thePropertiesSettingsAreSavedAndDependOnEachOther() {
    const Controls c(dialog());
    QVERIFY(c.propertiesDefault->isChecked());
    QVERIFY(!c.propertiesExpanded->isChecked());
    QVERIFY(c.propertiesExpanded->isEnabled());
    c.propertiesExpanded->setChecked(true);
    c.propertiesDefault->setChecked(false);
    QVERIFY(!c.propertiesExpanded->isEnabled());
    c.ok->click();

    QSettings s;
    QCOMPARE(s.value(QStringLiteral("properties/showByDefault")).toBool(),
             false);
    QCOMPARE(s.value(QStringLiteral("properties/expandByDefault")).toBool(),
             true);
    reopen();
    const Controls again(dialog());
    QVERIFY(!again.propertiesDefault->isChecked());
    QVERIFY(again.propertiesExpanded->isChecked());
    QVERIFY(!again.propertiesExpanded->isEnabled());
  }

  void smoothJumpingIsOnUntilSwitchedOff() {
    const Controls c(dialog());
    QVERIFY(c.smoothJumping->isChecked());
    c.smoothJumping->setChecked(false);
    c.ok->click();
    QCOMPARE(QSettings().value(QStringLiteral("view/smoothJumping")).toBool(),
             false);
    reopen();
    QVERIFY(!Controls(dialog()).smoothJumping->isChecked());
  }

  void tabStatusColorsAreOnUntilSwitchedOff() {
    const Controls c(dialog());
    QVERIFY(c.tabStatusColors->isChecked());
    c.tabStatusColors->setChecked(false);
    c.ok->click();
    QCOMPARE(QSettings().value(QStringLiteral("view/tabStatusColors")).toBool(),
             false);
    reopen();
    QVERIFY(!Controls(dialog()).tabStatusColors->isChecked());
  }

  void applySavesAndStaysOpen() {
    const Controls c(dialog());
    QSignalSpy applied(dialog(), &PreferencesDialog::preferencesApplied);
    c.size->setValue(20);
    c.apply->click();
    QCOMPARE(QSettings().value(QStringLiteral("fonts/prose.size")).toInt(), 20);
    QCOMPARE(applied.count(), 1);
    QVERIFY(dialog()->isVisible());
    c.size->setValue(22);
    c.apply->click();
    QCOMPARE(QSettings().value(QStringLiteral("fonts/prose.size")).toInt(), 22);
    QCOMPARE(applied.count(), 2);
  }

  void cancelSavesNothing() {
    QSettings().setValue(QStringLiteral("fonts/prose.size"), 15);
    const QMap<QString, QVariant> before = storedSettings();
    const Controls c(dialog());
    QSignalSpy applied(dialog(), &PreferencesDialog::preferencesApplied);
    QVERIFY(selectTheme(c.theme, QStringLiteral("whiteboard")));
    c.followSystem->setChecked(true);
    c.size->setValue(30);
    c.outlineDefault->setChecked(true);
    c.cancel->click();

    QCOMPARE(storedSettings(), before);
    QCOMPARE(applied.count(), 0);
    QVERIFY(!dialog()->isVisible());
    QCOMPARE(dialog()->result(), int(QDialog::Rejected));
  }

  // Cancelled edits must be gone the next time the dialog opens — otherwise
  // an OK there would quietly save them.
  void cancelledEditsDoNotComeBack() {
    const Controls c(dialog());
    QVERIFY(selectTheme(c.theme, QStringLiteral("whiteboard")));
    c.followSystem->setChecked(true);
    c.size->setValue(30);
    c.outlineDefault->setChecked(true);
    c.cancel->click();
    reopen();

    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("suit-and-tie"));
    QVERIFY(!c.followSystem->isChecked());
    QCOMPARE(c.size->value(), 14);
    QVERIFY(!c.outlineDefault->isChecked());
    QVERIFY(c.theme->isVisible());
  }

  void aCancelledFontChoiceDoesNotComeBack() {
    const Controls c(dialog());
    const QString initialProse = c.prose->currentFont().family();
    const QString initialMono = c.mono->currentFont().family();
    // Pick any other entry in each list.
    c.prose->setCurrentIndex((c.prose->currentIndex() + 1) % c.prose->count());
    c.mono->setCurrentIndex((c.mono->currentIndex() + 1) % c.mono->count());
    if(c.prose->currentFont().family() == initialProse ||
       c.mono->currentFont().family() == initialMono)
      QSKIP("this machine has only one font to choose from");
    c.cancel->click();
    reopen();

    QCOMPARE(c.prose->currentFont().family(), initialProse);
    QCOMPARE(c.mono->currentFont().family(), initialMono);
  }

  // Apply a different font, then go back to the one the list opened on and
  // press OK: the last choice wins, in the same dialog session.
  void goingBackToTheDefaultFontAfterApplyTakesEffect() {
    const Controls c(dialog());
    for(QFontComboBox *list : {c.prose, c.mono}) {
      const QString key = list == c.prose ? QStringLiteral("fonts/prose")
                                          : QStringLiteral("fonts/mono");
      const int startRow = list->currentIndex();
      const QString start = list->currentFont().family();
      list->setCurrentIndex((startRow + 1) % list->count());
      const QString other = list->currentFont().family();
      if(other == start) QSKIP("this machine has only one font to choose from");

      c.apply->click();
      QCOMPARE(QSettings().value(key).toString(), other);

      list->setCurrentIndex(startRow);
      QCOMPARE(list->currentFont().family(), start);
      c.apply->click();
      QVERIFY2(QSettings().value(key).toString() != other,
               "the earlier choice is still in force");
      // Back on the default means back to following it, not a saved copy.
      QVERIFY(!QSettings().contains(key));
    }
    c.ok->click();
    QVERIFY(!QSettings().contains(QStringLiteral("fonts/prose")));
    QVERIFY(!QSettings().contains(QStringLiteral("fonts/mono")));
  }

  void aSavedFontChoiceIsShownAgain() {
    const Controls c(dialog());
    c.mono->setCurrentIndex((c.mono->currentIndex() + 1) % c.mono->count());
    const QString chosen = c.mono->currentFont().family();
    c.ok->click();
    QCOMPARE(QSettings().value(QStringLiteral("fonts/mono")).toString(),
             chosen);
    c.mono->setCurrentIndex(0);
    c.cancel->click();
    reopen();
    QCOMPARE(c.mono->currentFont().family(), chosen);
  }

  // Opening Preferences and pressing OK without touching anything is a
  // no-op: documents must look the same afterwards.
  void okWithoutChangesChangesNothingVisible() {
    const ContentTheme &t = ContentTheme::active();
    auto effective = [&](const char *key) {
      return QFontInfo(QFont(t.renderedColor(QString::fromLatin1(key))))
          .family();
    };
    const QString proseBefore = effective("fonts.prose");
    const QString monoBefore = effective("fonts.mono");
    const QString sizeBefore =
        t.renderedColor(QStringLiteral("fonts.prose.size"));
    const QString themeBefore = t.name();

    const Controls c(dialog());
    c.ok->click();
    ContentTheme::active().reload();

    QCOMPARE(ContentTheme::active().name(), themeBefore);
    QCOMPARE(t.renderedColor(QStringLiteral("fonts.prose.size")), sizeBefore);
    const QString proseAfter = effective("fonts.prose");
    const QString monoAfter = effective("fonts.mono");
    QCOMPARE(proseAfter + QStringLiteral(" / ") + monoAfter,
             proseBefore + QStringLiteral(" / ") + monoBefore);
    // Nothing was chosen, so nothing is pinned: documents keep following the
    // default fonts rather than a copy of them saved at this moment.
    QVERIFY(!QSettings().contains(QStringLiteral("fonts/prose")));
    QVERIFY(!QSettings().contains(QStringLiteral("fonts/mono")));
  }

  // === Importing and deleting themes =====================================

  void bundledThemesHaveNoReloadOrDeleteButtons() {
    const Controls c(dialog());
    QToolButton *reload =
        toolButton(dialog(), QStringLiteral("Reload"), c.theme);
    QToolButton *del = toolButton(dialog(), QStringLiteral("Delete"), c.theme);
    QVERIFY(reload && del);
    for(const QString &id : itemsOf(c.theme)) {
      selectTheme(c.theme, id);
      QVERIFY2(!reload->isVisible(), qPrintable(id));
      QVERIFY2(!del->isVisible(), qPrintable(id));
    }
  }

  void importingAThemeAddsAndSelectsIt() {
    const Controls c(dialog());
    const QString src = themeFile(QStringLiteral("solar.json"),
                                  themeJson("Solar Flare", "light"));
    bool asked = false;
    answerNextFileDialog(src, &asked);
    toolButton(dialog(), QStringLiteral("Import"))->click();
    if(!asked) QSKIP("the file chooser could not be driven on this platform");

    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("solar"));
    QCOMPARE(c.theme->currentText(), QStringLiteral("Solar Flare"));
    QCOMPARE(c.theme->count(), 9);
    // It is a light theme: offered as a preferred-light choice, not dark.
    QVERIFY(itemsOf(c.light).contains(QStringLiteral("solar")));
    QVERIFY(!itemsOf(c.dark).contains(QStringLiteral("solar")));
    // The other pickers keep their selections.
    QCOMPARE(c.light->currentData().toString(), QStringLiteral("suit-and-tie"));
    QCOMPARE(c.dark->currentData().toString(), QStringLiteral("tuxedo"));
    // An imported theme can be reloaded and deleted.
    QVERIFY(
        toolButton(dialog(), QStringLiteral("Reload"), c.theme)->isVisible());
    QVERIFY(
        toolButton(dialog(), QStringLiteral("Delete"), c.theme)->isVisible());
    // Importing alone doesn't switch themes; OK does.
    QVERIFY(QSettings().value(QStringLiteral("theme/content")).toString() !=
            QLatin1String("solar"));
    c.ok->click();
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("solar"));
  }

  void cancellingTheImportChooserChangesNothing() {
    const Controls c(dialog());
    bool asked = false;
    answerNextFileDialog(QString(), &asked);
    toolButton(dialog(), QStringLiteral("Import"))->click();
    if(!asked) QSKIP("the file chooser could not be driven on this platform");
    QCOMPARE(c.theme->count(), 8);
    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("suit-and-tie"));
  }

  void importingSomethingThatIsNotAThemeIsRefusedWithAReason() {
    const Controls c(dialog());
    const QString src = themeFile(QStringLiteral("junk.json"), "{\"a\":1}");
    bool asked = false;
    bool warned = false;
    QString message;
    answerNextFileDialog(src, &asked);
    answerNextMessageBox(QMessageBox::Ok, &warned, &message);
    toolButton(dialog(), QStringLiteral("Import"))->click();
    if(!asked) QSKIP("the file chooser could not be driven on this platform");
    QVERIFY(warned);
    QVERIFY(!message.isEmpty());
    QCOMPARE(c.theme->count(), 8);
    QCOMPARE(ContentTheme::availableThemes().size(), 8);
  }

  void importingOverAnExistingThemeAsksFirst() {
    const Controls c(dialog());
    QString src =
        themeFile(QStringLiteral("mine.json"), themeJson("First", "dark"));
    bool asked = false;
    answerNextFileDialog(src, &asked);
    toolButton(dialog(), QStringLiteral("Import"))->click();
    if(!asked) QSKIP("the file chooser could not be driven on this platform");
    QCOMPARE(c.theme->currentText(), QStringLiteral("First"));

    // Same file name, new content; answer "No".
    themeFile(QStringLiteral("mine.json"), themeJson("Second", "dark"));
    bool confirm = false;
    answerNextFileDialog(src);
    answerNextMessageBox(QMessageBox::No, &confirm);
    toolButton(dialog(), QStringLiteral("Import"))->click();
    QVERIFY2(confirm, "replacing an imported theme should ask first");
    QCOMPARE(ContentTheme::displayNameFor(QStringLiteral("mine")),
             QStringLiteral("First"));

    // ...and "Yes".
    answerNextFileDialog(src);
    answerNextMessageBox(QMessageBox::Yes, &confirm);
    toolButton(dialog(), QStringLiteral("Import"))->click();
    QCOMPARE(ContentTheme::displayNameFor(QStringLiteral("mine")),
             QStringLiteral("Second"));
    QCOMPARE(c.theme->currentText(), QStringLiteral("Second"));
    QCOMPARE(c.theme->count(), 9);
  }

  void deletingAnImportedThemeAsksAndThenRemovesItEverywhere() {
    QVERIFY(ContentTheme::importThemeFile(
        themeFile(QStringLiteral("night.json"), themeJson("Night", "dark")),
        nullptr, nullptr));
    reopen();
    const Controls c(dialog());
    QVERIFY(selectTheme(c.theme, QStringLiteral("night")));
    QVERIFY(itemsOf(c.dark).contains(QStringLiteral("night")));
    QToolButton *del = toolButton(dialog(), QStringLiteral("Delete"), c.theme);
    QVERIFY(del->isVisible());

    bool asked = false;
    answerNextMessageBox(QMessageBox::No, &asked);
    del->click();
    QVERIFY(asked);
    QVERIFY(itemsOf(c.theme).contains(QStringLiteral("night")));
    QVERIFY(
        QFile::exists(ContentTheme::userThemePath(QStringLiteral("night"))));

    answerNextMessageBox(QMessageBox::Yes, &asked);
    del->click();
    QVERIFY(!itemsOf(c.theme).contains(QStringLiteral("night")));
    QVERIFY(!itemsOf(c.dark).contains(QStringLiteral("night")));
    QVERIFY(
        !QFile::exists(ContentTheme::userThemePath(QStringLiteral("night"))));
    // The picker lands on a real theme, with no delete button.
    QVERIFY(ContentTheme::isBundled(c.theme->currentData().toString()));
    QVERIFY(!del->isVisible());
  }

  // Deleting the theme that is in use must not leave documents unstyled or
  // the setting pointing at a file that is gone.
  void deletingTheThemeInUseFallsBackCleanly() {
    QVERIFY(ContentTheme::importThemeFile(
        themeFile(QStringLiteral("night.json"), themeJson("Night", "dark")),
        nullptr, nullptr));
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("night"));
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Night"));
    reopen();
    const Controls c(dialog());
    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("night"));

    // Stand in for the window: it re-reads the theme and re-renders open
    // documents whenever the dialog says something was applied — and only
    // then. So what is checked straight after the delete is what the reader
    // sees at that moment, before Cancel, OK or anything else.
    QSignalSpy applied(dialog(), &PreferencesDialog::preferencesApplied);
    const auto asTheWindowDoes =
        connect(dialog(), &PreferencesDialog::preferencesApplied, this, [] {
          ContentTheme::active().reload();
        });

    answerNextMessageBox(QMessageBox::Yes);
    toolButton(dialog(), QStringLiteral("Delete"), c.theme)->click();

    ContentTheme suitAndTie;
    QVERIFY(suitAndTie.loadBundled(QStringLiteral("suit-and-tie")));
    QCOMPARE(applied.count(), 1);
    QCOMPARE(ContentTheme::active().name(), suitAndTie.name());
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("suit-and-tie"));

    c.cancel->click();  // the delete already happened; Cancel can't undo it
    disconnect(asTheWindowDoes);
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("suit-and-tie"));
  }

  // With "follow system" on, each slot falls back to a theme of its own kind:
  // a deleted light theme to Suit and Tie, a deleted dark theme to Tuxedo.
  // The other slot, and the manual choice, are left as they were.
  void deletingAFollowedThemeFallsBackToItsOwnKind_data() {
    QTest::addColumn<QString>("type");
    QTest::addColumn<QString>("key");
    QTest::addColumn<QString>("fallback");
    QTest::newRow("light slot") << "light" << "theme/light" << "suit-and-tie";
    QTest::newRow("dark slot") << "dark" << "theme/dark" << "tuxedo";
  }

  void deletingAFollowedThemeFallsBackToItsOwnKind() {
    QFETCH(QString, type);
    QFETCH(QString, key);
    QFETCH(QString, fallback);
    QVERIFY(ContentTheme::importThemeFile(
        themeFile(QStringLiteral("mine.json"),
                  themeJson("Mine", type.toLatin1().constData())),
        nullptr, nullptr));
    QVERIFY(ContentTheme::importThemeFile(
        themeFile(QStringLiteral("other.json"), themeJson("Other", "dark")),
        nullptr, nullptr));
    QSettings s;
    s.setValue(QStringLiteral("theme/followSystem"), true);
    s.setValue(key, QStringLiteral("mine"));
    s.setValue(QStringLiteral("theme/content"), QStringLiteral("other"));
    reopen();
    const Controls c(dialog());
    QComboBox *picker = type == QLatin1String("light") ? c.light : c.dark;
    QCOMPARE(picker->currentData().toString(), QStringLiteral("mine"));

    answerNextMessageBox(QMessageBox::Yes);
    toolButton(dialog(), QStringLiteral("Delete"), picker)->click();
    QCOMPARE(picker->currentData().toString(), fallback);
    c.cancel->click();

    QCOMPARE(QSettings().value(key).toString(), fallback);
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("other"));
    QVERIFY(QSettings().value(QStringLiteral("theme/followSystem")).toBool());
  }

  // Deleting a theme that is merely selected in the dialog, not the saved
  // choice, commits nothing: Cancel still leaves the settings as they were.
  void deletingAnUnsavedSelectionChangesNoSetting() {
    QVERIFY(ContentTheme::importThemeFile(
        themeFile(QStringLiteral("night.json"), themeJson("Night", "dark")),
        nullptr, nullptr));
    reopen();
    const Controls c(dialog());
    const QString saved =
        QSettings().value(QStringLiteral("theme/content")).toString();
    c.theme->setCurrentIndex(c.theme->findData(QStringLiteral("night")));

    QSignalSpy applied(dialog(), &PreferencesDialog::preferencesApplied);
    answerNextMessageBox(QMessageBox::Yes);
    toolButton(dialog(), QStringLiteral("Delete"), c.theme)->click();
    QCOMPARE(applied.count(), 0);  // documents weren't using it: no re-render
    c.cancel->click();
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             saved);
  }

  // "Reload" re-applies one theme from disk without committing anything
  // else the user has half-edited in the dialog.
  void reloadingAThemeAppliesItWithoutSavingOtherEdits() {
    const QString src = themeFile(QStringLiteral("live.json"),
                                  themeJson("Live", "dark", "#101010"));
    QVERIFY(ContentTheme::importThemeFile(src, nullptr, nullptr));
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("live"));
    ContentTheme::active().reload();
    reopen();
    const Controls c(dialog());
    QSignalSpy applied(dialog(), &PreferencesDialog::preferencesApplied);
    connect(dialog(), &PreferencesDialog::preferencesApplied, this, [] {
      ContentTheme::active().reload();
    });

    // The theme author edits the installed file...
    writeFile(ContentTheme::userThemesDir(),
              QStringLiteral("live.content.json"),
              themeJson("Live", "dark", "#202020"));
    // ...while some other edits sit unsaved in the dialog.
    c.size->setValue(33);
    c.outlineDefault->setChecked(true);
    toolButton(dialog(), QStringLiteral("Reload"), c.theme)->click();

    QCOMPARE(applied.count(), 1);
    QCOMPARE(ContentTheme::active().color(QStringLiteral("text.background")),
             QStringLiteral("#202020"));
    QVERIFY(!QSettings().contains(QStringLiteral("fonts/prose.size")));
    QVERIFY(!QSettings().contains(QStringLiteral("outline/showByDefault")));
  }

  // === The custom content folder =========================================

  void theDialogShowsWhereCustomContentIsKept() {
    QCOMPARE(folderBox(dialog())->text(),
             QDir::toNativeSeparators(UserContent::defaultDir()));
    UserContent::setDir(m_dir);
    reopen();
    QCOMPARE(folderBox(dialog())->text(), QDir::toNativeSeparators(m_dir));
  }

  // Typing a folder lists the themes in it straight away, and OK keeps it.
  void aTypedFolderIsUsedAndSaved() {
    writeFile(m_dir + QStringLiteral("/themes"),
              QStringLiteral("there.content.json"), themeJson("There", "dark"));
    const Controls c(dialog());
    QLineEdit *box = folderBox(dialog());
    dialog()->findChild<QListWidget *>()->setCurrentRow(3);
    box->setFocus();
    QTRY_VERIFY(box->hasFocus());
    box->selectAll();
    QTest::keyClicks(box, QDir::toNativeSeparators(m_dir));
    QTest::keyClick(box, Qt::Key_Tab);
    QVERIFY(!box->hasFocus());
    QVERIFY(itemsOf(c.theme).contains(QStringLiteral("there")));
    QVERIFY(itemsOf(c.dark).contains(QStringLiteral("there")));
    QVERIFY(selectTheme(c.theme, QStringLiteral("there")));
    c.ok->click();
    QCOMPARE(UserContent::dir(), m_dir);
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("There"));
  }

  // On a Mac, clicking a button doesn't take the focus from the box, so OK
  // can't rely on the box having reported its new text.
  void okUsesTheFolderEvenIfTheBoxStillHasFocus() {
    const Controls c(dialog());
    folderBox(dialog())->setText(m_dir);
    c.ok->click();
    QCOMPARE(UserContent::dir(), m_dir);
  }

  void cancelPutsTheOldFolderBack() {
    QVERIFY(ContentTheme::importThemeFile(
        themeFile(QStringLiteral("night.json"), themeJson("Night", "dark")),
        nullptr, nullptr));
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("night"));
    reopen();
    const auto before = storedSettings();
    const Controls c(dialog());
    answerNextFileDialog(m_dir);
    folderBrowse(dialog())->click();
    QCOMPARE(folderBox(dialog())->text(), QDir::toNativeSeparators(m_dir));
    QVERIFY(!itemsOf(c.theme).contains(QStringLiteral("night")));
    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("suit-and-tie"));
    c.cancel->click();
    QCOMPARE(storedSettings(), before);
    QCOMPARE(UserContent::dir(), UserContent::defaultDir());
  }

  // Documents can be redrawn while the dialog is open: the system switching
  // between light and dark does it. They use the saved folder until OK.
  void aFolderThatIsNotAppliedYetIsOnlySeenByTheDialog() {
    QVERIFY(ContentTheme::importThemeFile(
        themeFile(QStringLiteral("night.json"), themeJson("Night", "dark")),
        nullptr, nullptr));
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("night"));
    QDir().mkpath(m_dir + QStringLiteral("/themes"));
    reopen();
    const auto before = storedSettings();
    const Controls c(dialog());
    folderBox(dialog())->setText(m_dir);
    emit folderBox(dialog())->editingFinished();
    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("suit-and-tie"));
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Night"));
    c.cancel->click();
    QCOMPARE(storedSettings(), before);
  }

  // With the drive unplugged, saving some other preference must not cost the
  // reader the theme that is on it. Picking another theme still works.
  void savingWhileTheFolderIsAwayKeepsTheThemeChoice() {
    UserContent::setDir(m_dir + QStringLiteral("/away"));
    QSettings s;
    s.setValue(QStringLiteral("theme/content"), QStringLiteral("mine"));
    s.setValue(QStringLiteral("theme/light"), QStringLiteral("mine-light"));
    reopen();
    const Controls c(dialog());
    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("suit-and-tie"));
    QCOMPARE(c.light->currentData().toString(), QStringLiteral("suit-and-tie"));
    c.size->setValue(20);
    c.apply->click();
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("mine"));
    QCOMPARE(QSettings().value(QStringLiteral("theme/light")).toString(),
             QStringLiteral("mine-light"));

    // Choosing the one already shown counts as a choice.
    c.theme->setFocus();
    emit c.theme->activated(c.theme->currentIndex());
    c.ok->click();
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("suit-and-tie"));
    QCOMPARE(QSettings().value(QStringLiteral("theme/light")).toString(),
             QStringLiteral("mine-light"));
  }

  // The drive coming back with the dialog open is no reason to save the default
  // it was showing. Nor is an empty folder, such as Open makes.
  void theThemeChoiceSurvivesTheFolderComingBack_data() {
    QTest::addColumn<bool>("withTheTheme");
    QTest::newRow("with the theme") << true;
    QTest::newRow("empty") << false;
  }

  void theThemeChoiceSurvivesTheFolderComingBack() {
    QFETCH(bool, withTheTheme);
    const QString away = m_dir + QStringLiteral("/away");
    UserContent::setDir(away);
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("mine"));
    reopen();
    const Controls c(dialog());
    QVERIFY(QDir().mkpath(away + QStringLiteral("/themes")));
    if(withTheTheme)
      writeFile(away + QStringLiteral("/themes"),
                QStringLiteral("mine.content.json"), themeJson("Mine", "dark"));
    c.ok->click();
    ContentTheme::active().reload();
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("mine"));
    QCOMPARE(ContentTheme::active().name(),
             withTheTheme ? QStringLiteral("Mine")
                          : QStringLiteral("Suit and Tie"));
  }

  // Deleting from a folder that isn't applied yet leaves the theme of the same
  // name in the saved folder, and the choice of it, alone.
  void deletingInAnotherFolderLeavesTheSavedChoice() {
    QVERIFY(ContentTheme::importThemeFile(
        themeFile(QStringLiteral("night.json"), themeJson("Night", "dark")),
        nullptr, nullptr));
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("night"));
    const QString copy = writeFile(m_dir + QStringLiteral("/themes"),
                                   QStringLiteral("night.content.json"),
                                   themeJson("Night", "dark"));
    reopen();
    const Controls c(dialog());
    folderBox(dialog())->setText(m_dir);
    emit folderBox(dialog())->editingFinished();
    answerNextMessageBox(QMessageBox::Yes);
    toolButton(dialog(), QStringLiteral("Delete"), c.theme)->click();
    QVERIFY(!QFile::exists(copy));
    c.cancel->click();
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("night"));
    QVERIFY(
        QFile::exists(ContentTheme::userThemePath(QStringLiteral("night"))));
  }

  // Going back to the old folder within the dialog brings its theme back too.
  void clearingTheBoxGoesBackToTheUsualFolder() {
    QVERIFY(ContentTheme::importThemeFile(
        themeFile(QStringLiteral("night.json"), themeJson("Night", "dark")),
        nullptr, nullptr));
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("night"));
    reopen();
    const Controls c(dialog());
    QLineEdit *box = folderBox(dialog());
    box->setText(m_dir);
    QTest::keyClick(box, Qt::Key_Tab);
    emit box->editingFinished();
    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("suit-and-tie"));
    box->clear();
    emit box->editingFinished();
    QCOMPARE(box->text(), QDir::toNativeSeparators(UserContent::defaultDir()));
    QCOMPARE(c.theme->currentData().toString(), QStringLiteral("night"));
    c.ok->click();
    QVERIFY(!QSettings().contains(QStringLiteral("content/dir")));
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("night"));
  }

  void anImportGoesIntoTheFolderTheBoxShows() {
    const QString src =
        themeFile(QStringLiteral("night.json"), themeJson("Night", "dark"));
    folderBox(dialog())->setText(m_dir + QStringLiteral("/new"));
    answerNextFileDialog(src);
    toolButton(dialog(), QStringLiteral("Import"))->click();
    QVERIFY(QFile::exists(m_dir +
                          QStringLiteral("/new/themes/night.content.json")));
  }

  // === External editor ==================================================

  // The system's editor, until the reader says otherwise.
  void theSystemsEditorIsTheDefault() {
    const EditorControls e(dialog());
    QVERIFY(e.complete());
    QVERIFY(e.system->isChecked());
    QVERIFY(!e.custom->isChecked());
    QVERIFY(e.system->text().startsWith(QLatin1String("Use system default")));
    // The command is for a custom editor, and greyed without one.
    QCOMPARE(e.box->text(), QString());
    QVERIFY(!e.box->isEnabled());
    QVERIFY(!e.browse->isEnabled());
    QVERIFY(!e.help->isEnabled());
    Controls(dialog()).ok->click();
    QVERIFY(!QSettings().contains(ExternalEditor::customKey()));
    QVERIFY(!QSettings().contains(ExternalEditor::commandKey()));
  }

  void choosingACustomEditorOpensItsCommand() {
    const EditorControls e(dialog());
    showEditorPage();
    e.custom->click();
    QVERIFY(e.box->isEnabled());
    QVERIFY(e.browse->isEnabled());
    QVERIFY(e.box->hasFocus());
    e.system->click();
    QVERIFY(!e.box->isEnabled());
  }

  void aCustomEditorIsSavedAndShownAgain() {
    {
      const EditorControls e(dialog());
      e.custom->click();
      e.box->setText(QStringLiteral("  code --reuse-window %f "));
      Controls(dialog()).ok->click();
    }
    QVERIFY(QSettings().value(ExternalEditor::customKey()).toBool());
    QCOMPARE(QSettings().value(ExternalEditor::commandKey()).toString(),
             QStringLiteral("code --reuse-window %f"));
    reopen();
    const EditorControls e(dialog());
    QVERIFY(e.custom->isChecked());
    QVERIFY(e.box->isEnabled());
    QCOMPARE(e.box->text(), QStringLiteral("code --reuse-window %f"));
  }

  // Back on the system's editor, the command is still there to come back to.
  void theCommandIsKeptWhileTheSystemsEditorIsUsed() {
    QSettings().setValue(ExternalEditor::customKey(), true);
    QSettings().setValue(ExternalEditor::commandKey(), QStringLiteral("kate"));
    reopen();
    {
      const EditorControls e(dialog());
      e.system->click();
      Controls(dialog()).ok->click();
    }
    QVERIFY(!QSettings().contains(ExternalEditor::customKey()));
    QCOMPARE(QSettings().value(ExternalEditor::commandKey()).toString(),
             QStringLiteral("kate"));
    reopen();
    const EditorControls e(dialog());
    QVERIFY(e.system->isChecked());
    QCOMPARE(e.box->text(), QStringLiteral("kate"));
    QVERIFY(!e.box->isEnabled());
  }

  // There is nothing to start, so it is the system's editor after all.
  void aCustomEditorWithNoCommandIsTheSystems() {
    {
      const EditorControls e(dialog());
      e.custom->click();
      e.box->setText(QStringLiteral("   "));
      Controls(dialog()).ok->click();
    }
    QVERIFY(!QSettings().contains(ExternalEditor::customKey()));
    QVERIFY(!QSettings().contains(ExternalEditor::commandKey()));
    reopen();
    QVERIFY(EditorControls(dialog()).system->isChecked());
  }

  void cancelForgetsAChangeOfEditor() {
    {
      const EditorControls e(dialog());
      e.custom->click();
      e.box->setText(QStringLiteral("kate"));
      Controls(dialog()).cancel->click();
    }
    QVERIFY(!QSettings().contains(ExternalEditor::customKey()));
    QVERIFY(!QSettings().contains(ExternalEditor::commandKey()));
    reopen();
    const EditorControls e(dialog());
    QVERIFY(e.system->isChecked());
    QCOMPARE(e.box->text(), QString());
  }

  // Under the command, where it can be read while typing.
  void theEditorPageSaysHowToPlaceTheDocument() {
    const EditorControls e(dialog());
    showEditorPage();
    e.custom->click();
    QVERIFY(e.help->isVisible());
    QVERIFY(e.help->text().contains(QLatin1String("%f")));
    QVERIFY(e.help->text().contains(QLatin1String("code --reuse-window %f")));
    // What a path with spaces in it needs, and an example written that way.
    QVERIFY(e.help->text().contains(QLatin1String("put the path in quotes")));
    QVERIFY(e.help->text().contains(QLatin1String("&quot; %f")));
    QVERIFY(e.help->wordWrap());
    // It runs from the box's left edge to the Browse button's right one,
    // under both, and all of it shows as wrapped.
    QVERIFY(e.help->geometry().top() >= e.box->geometry().bottom());
    QCOMPARE(e.help->geometry().left(), e.box->geometry().left());
    QCOMPARE(e.help->geometry().right(), e.browse->geometry().right());
    QVERIFY(e.help->height() >= e.help->heightForWidth(e.help->width()));
    // And the command is indented under its radio button.
    QVERIFY(e.box->mapTo(dialog(), QPoint(0, 0)).x() >
            e.custom->mapTo(dialog(), QPoint(0, 0)).x());
    // It wraps to the room there is, and doesn't make the dialog wider to
    // fit more on a line.
    const int before = dialog()->sizeHint().width();
    e.help->setText(QStringLiteral("many words ").repeated(200));
    QCOMPARE(dialog()->sizeHint().width(), before);
  }

  // In quotes, spaces in it or not, so that it reads as one thing whatever
  // is typed after it, and shows how a path is written.
  void aBrowsedEditorGoesInTheBoxInQuotes() {
    const EditorControls e(dialog());
    e.custom->click();
    const auto quoted = [](const QString &path) {
      return QLatin1Char('"') + QDir::toNativeSeparators(path) +
             QLatin1Char('"');
    };
    const QString plain = writeFile(m_dir, QStringLiteral("editor"), "x");
    const QString spaced = writeFile(m_dir + QStringLiteral("/my programs"),
                                     QStringLiteral("editor"), "x");
    bool asked = false;
    answerNextFileDialog(plain, &asked);
    e.browse->click();
    if(!asked) QSKIP("the file chooser could not be driven on this platform");
    QCOMPARE(e.box->text(), quoted(plain));
    answerNextFileDialog(spaced);
    e.browse->click();
    QCOMPARE(e.box->text(), quoted(spaced));
    // Cancelling the choice leaves the box alone.
    answerNextFileDialog(QString());
    e.browse->click();
    QCOMPARE(e.box->text(), quoted(spaced));
  }

  void theOpenButtonOpensTheFolder() {
    QVERIFY(!QDir(ContentTheme::userThemesDir()).exists());
    UrlCatcher catcher;
    QDesktopServices::setUrlHandler(QStringLiteral("file"), &catcher, "open");
    pushButton(dialog(), QStringLiteral("Open"))->click();
    QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
    // The folder is created on demand so there is something to open, with a
    // place for themes and one for grammars inside it.
    QVERIFY(QDir(ContentTheme::userThemesDir()).exists());
    QVERIFY(QDir(UserGrammars::dir()).exists());
    QCOMPARE(catcher.urls.size(), 1);
    QCOMPARE(QDir(catcher.urls[0].toLocalFile()).absolutePath(),
             QDir(UserContent::dir()).absolutePath());
  }

  // === Languages =========================================================

  QTableWidget *languages() { return dialog()->findChild<QTableWidget *>(); }

  QStringList languageRows() {
    QStringList rows;
    for(int i = 0; i < languages()->rowCount(); ++i)
      rows << languages()->item(i, 0)->text() + QStringLiteral(" | ") +
                  languages()->item(i, 1)->text() + QStringLiteral(" | ") +
                  languages()->item(i, 2)->text();
    return rows;
  }

  void importingALanguageListsItAndCopiesTheFile() {
    QCOMPARE(languageRows(), QStringList());
    QVERIFY(!pushButton(dialog(), QStringLiteral("Remove"))->isEnabled());
    const QString src = writeFile(m_dir, QStringLiteral("zed.tmLanguage.json"),
                                  grammarJson("Zed"));
    QSignalSpy applied(dialog(), &PreferencesDialog::preferencesApplied);
    const auto before = storedSettings();
    bool asked = false;
    answerNextFileDialog(src, &asked);
    pushButton(dialog(), QStringLiteral("Import..."))->click();
    if(!asked) QSKIP("the file chooser could not be driven on this platform");

    QCOMPARE(languageRows(), QStringList({"Zed | zed | "}));
    QVERIFY(QFile::exists(UserGrammars::dir() +
                          QStringLiteral("/zed.tmLanguage.json")));
    QCOMPARE(applied.count(), 1);
    QCOMPARE(storedSettings(), before);
    // It is selected, so a mistake can be undone straight away.
    QVERIFY(pushButton(dialog(), QStringLiteral("Remove"))->isEnabled());
  }

  // A grammar that adds to others is listed as such, not as a language.
  void aGrammarThatAddsToOthersIsListedAsSuch() {
    writeFile(UserGrammars::dir(), QStringLiteral("doc.json"),
              R"({"scopeName":"doc.injection","injectionSelector":)"
              R"("L:comment.block","injectTo":["source.lpc"],"patterns":[]})");
    writeFile(UserGrammars::dir(), QStringLiteral("any.json"),
              R"({"scopeName":"any.injection","injectionSelector":"string",)"
              R"("patterns":[]})");
    QCOMPARE(languageRows(),
             QStringList({"any (adds to other languages) | any | ",
                          "doc (adds to source.lpc) | doc | "}));
    QCOMPARE(languages()->item(1, 0)->toolTip(),
             QStringLiteral("Adds to: L:comment.block"));
  }

  // True-up after #202: before it, Import refused a grammar that adds to
  // others. It is copied in, listed as what it is, and selected.
  void importingAGrammarThatAddsToOthersListsItAsSuch() {
    const QString src =
        writeFile(m_dir, QStringLiteral("doc.injection.tmLanguage.json"),
                  R"({"scopeName":"doc.x","injectionSelector":"L:comment",)"
                  R"("patterns":[]})");
    QSignalSpy applied(dialog(), &PreferencesDialog::preferencesApplied);
    bool asked = false;
    answerNextFileDialog(src, &asked);
    pushButton(dialog(), QStringLiteral("Import..."))->click();
    if(!asked) QSKIP("the file chooser could not be driven on this platform");
    QCOMPARE(languageRows(),
             QStringList({"doc (adds to other languages) | doc | "}));
    QVERIFY(QFile::exists(UserGrammars::dir() +
                          QStringLiteral("/doc.injection.tmLanguage.json")));
    QCOMPARE(applied.count(), 1);
    QVERIFY(pushButton(dialog(), QStringLiteral("Remove"))->isEnabled());
  }

  // One that names itself is listed by that name, and
  // several grammars it adds to are all given.
  void aGrammarThatAddsToOthersIsListedByItsNameAndAllItAddsTo() {
    writeFile(UserGrammars::dir(),
              QStringLiteral("lpcdoc.injection.tmLanguage.json"),
              R"({"name":"LPC docs","aliases":["ld"],"scopeName":"doc.x",)"
              R"("injectionSelector":"L:comment","injectTo":["source.a",)"
              R"("source.b"],"patterns":[]})");
    QCOMPARE(languageRows(),
             QStringList({"LPC docs (adds to source.a, source.b) | lpcdoc | "
                          "ld"}));
  }

  // One that would never add anything is said to be unusable, with the
  // reason, where it used to be listed as if it worked.
  void aGrammarThatCanAddToNothingIsListedAsUnusable_data() {
    QTest::addColumn<QByteArray>("keys");
    QTest::addColumn<QString>("reason");
    QTest::newRow("a selector in brackets")
        << QByteArray(R"j("injectionSelector":"(comment.line)")j")
        << "(comment.line)";
    QTest::newRow("a selector with |")
        << QByteArray(R"j("injectionSelector":"comment | string")j")
        << "comment | string";
    QTest::newRow("an empty selector")
        << QByteArray(R"j("injectionSelector":"")j") << "injectionSelector";
    QTest::newRow("a selector that is no text")
        << QByteArray(R"j("injectionSelector":["comment"])j")
        << "injectionSelector";
    QTest::newRow("an empty injectTo")
        << QByteArray(R"j("injectionSelector":"comment","injectTo":[])j")
        << "injectTo";
    QTest::newRow("an injectTo of things that aren't names")
        << QByteArray(R"j("injectionSelector":"comment","injectTo":[1,null])j")
        << "injectTo";
    QTest::newRow("an injectTo of empty names")
        << QByteArray(R"j("injectionSelector":"comment","injectTo":["", " "])j")
        << "injectTo";
  }
  void aGrammarThatCanAddToNothingIsListedAsUnusable() {
    QFETCH(QByteArray, keys);
    QFETCH(QString, reason);
    writeFile(UserGrammars::dir(), QStringLiteral("doc.json"),
              R"({"scopeName":"doc.x",)" + keys + R"(,"patterns":[]})");
    QCOMPARE(languageRows(), QStringList({"doc (can't be used) | doc | "}));
    const QString tip = languages()->item(0, 0)->toolTip();
    QVERIFY2(tip.contains(reason), qPrintable(tip));
  }

  // A file that can't be read at all says so, whatever it was meant to be.
  void aBrokenGrammarThatAddsToOthersIsListedAsUnusable() {
    writeFile(UserGrammars::dir(), QStringLiteral("doc.json"),
              R"({"scopeName":"doc.x","injectionSelector":"comment",)");
    QCOMPARE(languageRows(), QStringList({"doc (can't be used) | doc | "}));
  }

  void importingAFileThatIsNoGrammarSaysWhy() {
    const QString src =
        writeFile(m_dir, QStringLiteral("junk.json"), "{\"a\":1}");
    bool asked = false;
    bool warned = false;
    QString message;
    answerNextFileDialog(src, &asked);
    answerNextMessageBox(QMessageBox::Ok, &warned, &message);
    pushButton(dialog(), QStringLiteral("Import..."))->click();
    if(!asked) QSKIP("the file chooser could not be driven on this platform");
    QVERIFY(warned);
    QVERIFY(message.contains(QStringLiteral("junk.json")));
    QCOMPARE(languageRows(), QStringList());
    QVERIFY(!QFile::exists(UserGrammars::dir() + QStringLiteral("/junk.json")));
  }

  void importingOverALanguageAsksFirst() {
    const QString name = QStringLiteral("zed.json");
    writeFile(UserGrammars::dir(), name, grammarJson("Old"));
    const QString src = writeFile(m_dir, name, grammarJson("New"));
    reopen();
    bool asked = false;
    bool confirm = false;
    answerNextFileDialog(src, &asked);
    answerNextMessageBox(QMessageBox::No, &confirm);
    pushButton(dialog(), QStringLiteral("Import..."))->click();
    if(!asked) QSKIP("the file chooser could not be driven on this platform");
    QVERIFY(confirm);
    QCOMPARE(languageRows(), QStringList({"Old | zed | "}));

    answerNextFileDialog(src);
    answerNextMessageBox(QMessageBox::Yes);
    pushButton(dialog(), QStringLiteral("Import..."))->click();
    QCOMPARE(languageRows(), QStringList({"New | zed | "}));
  }

  // It would be copied, then never show up.
  void aHiddenFileIsRefusedWithAReason() {
    QTemporaryDir from;
    const QString path =
        writeFile(from.path(), QStringLiteral(".zed.json"), grammarJson("Zed"));
    QString error;
    QVERIFY(!UserGrammars::importFile(path, &error));
    QVERIFY2(error.contains(QStringLiteral("starts with a dot")),
             qPrintable(error));
    QVERIFY(!QFile::exists(UserGrammars::dir() + QStringLiteral("/.zed.json")));
  }

  // Picked from the grammars folder itself, the file is left as it is.
  void importingAFileAlreadyInPlaceKeepsIt() {
    const QString path = writeFile(
        UserGrammars::dir(), QStringLiteral("zed.json"), grammarJson("Zed"));
    QString error;
    QVERIFY2(UserGrammars::importFile(path, &error), qPrintable(error));
    QCOMPARE(QFileInfo(path).size(), grammarJson("Zed").size());
  }

  void removingALanguageAsksAndThenDeletesTheFile() {
    const QString a = writeFile(UserGrammars::dir(), QStringLiteral("a.json"),
                                grammarJson("Aye"));
    const QString b = writeFile(UserGrammars::dir(), QStringLiteral("b.json"),
                                grammarJson("Bee"));
    reopen();
    QPushButton *remove = pushButton(dialog(), QStringLiteral("Remove"));
    languages()->selectRow(1);
    bool asked = false;
    answerNextMessageBox(QMessageBox::No, &asked);
    remove->click();
    QVERIFY(asked);
    QVERIFY(QFile::exists(b));

    QString text;
    answerNextMessageBox(QMessageBox::Yes, nullptr, &text);
    remove->click();
    QVERIFY(text.contains(QStringLiteral("b.json")));
    QVERIFY(!QFile::exists(b));
    QVERIFY(QFile::exists(a));
    QCOMPARE(languageRows(), QStringList({"Aye | a | "}));
    QVERIFY(!remove->isEnabled());
  }

  // A chosen language is one colour from end to end, whichever of its cells
  // was clicked, and the other languages are left as they were.
  void aChosenLanguageIsOneColorFromEndToEnd() {
    writeFile(UserGrammars::dir(), QStringLiteral("zed.tmLanguage.json"),
              grammarJson("Zed", R"(["zedlang", "zz"])"));
    writeFile(UserGrammars::dir(), QStringLiteral("amber.tmLanguage.json"),
              grammarJson("Amber"));
    reopen();
    showLanguagesPage();
    QTableWidget *table = languages();
    QCOMPARE(table->rowCount(), 2);
    LozengeStyle lozenges;
    table->setStyle(&lozenges);
    const auto restore = qScopeGuard([table] {
      table->setStyle(nullptr);
    });
    table->setFocus();
    // Three places in a cell that its text doesn't reach: just inside two
    // of its corners, clear of the lines between cells, and further in at
    // its right, where a style that draws chosen cells one by one paints.
    const auto corners = [table](int row, int column) {
      const QRect cell = table->visualItemRect(table->item(row, column))
                             .adjusted(2, 2, -3, -3);
      const QImage shown = table->viewport()->grab().toImage();
      // The picture is in the screen's own dots, which on a scaled display
      // are more than the widget's.
      const auto at = [&shown](QPoint point) {
        return shown.pixelColor(point * shown.devicePixelRatio());
      };
      return QList<QColor>{at(cell.topLeft()), at(cell.bottomRight()),
                           at(cell.bottomRight() - QPoint(8, 8))};
    };
    const QList<QColor> plain = corners(1, 0);
    QCOMPARE(plain, (QList<QColor>{plain.at(0), plain.at(0), plain.at(0)}));

    for(int clicked = 0; clicked < table->columnCount(); ++clicked) {
      table->setCurrentCell(1, clicked);
      const QColor chosen = corners(1, 0).at(0);
      QVERIFY(chosen != plain.at(0));
      for(int column = 0; column < table->columnCount(); ++column) {
        QCOMPARE(corners(1, column), (QList<QColor>{chosen, chosen, chosen}));
        QCOMPARE(corners(0, column), plain);
      }
    }
  }

  void theLanguageListShowsAliases() {
    writeFile(UserGrammars::dir(), QStringLiteral("zed.tmLanguage.json"),
              grammarJson("Zed", R"(["zedlang", "zz"])"));
    reopen();
    QCOMPARE(languageRows(), QStringList({"Zed | zed | zedlang, zz"}));
    // The whole name is a hover away.
    QCOMPARE(languages()->item(0, 1)->toolTip(),
             QStringLiteral("zed.tmLanguage.json"));
  }

  // A file put there by hand that doesn't work is listed, with the reason, and
  // can be removed.
  void aBrokenLanguageFileIsListedAsSuch() {
    writeFile(UserGrammars::dir(), QStringLiteral("bad.json"), "{nope");
    reopen();
    QCOMPARE(languageRows(), QStringList({"bad (can't be used) | bad | "}));
    QVERIFY(!languages()->item(0, 0)->toolTip().isEmpty());
  }

  // Like the themes, the list is of the folder in the box, and documents only
  // change for the folder they use.
  void theLanguagesAreThoseOfTheFolderInTheBox() {
    writeFile(UserGrammars::dir(), QStringLiteral("a.json"),
              grammarJson("Aye"));
    writeFile(m_dir + QStringLiteral("/grammars"), QStringLiteral("b.json"),
              grammarJson("Bee"));
    reopen();
    QCOMPARE(languageRows(), QStringList({"Aye | a | "}));
    folderBox(dialog())->setText(m_dir);
    emit folderBox(dialog())->editingFinished();
    QCOMPARE(languageRows(), QStringList({"Bee | b | "}));

    QSignalSpy applied(dialog(), &PreferencesDialog::preferencesApplied);
    languages()->selectRow(0);
    answerNextMessageBox(QMessageBox::Yes);
    pushButton(dialog(), QStringLiteral("Remove"))->click();
    QCOMPARE(languageRows(), QStringList());
    QCOMPARE(applied.count(), 0);
    QVERIFY(QFile::exists(UserGrammars::dir() + QStringLiteral("/a.json")));
  }

  // === Through the real window ===========================================

  // Ctrl+, → change things → OK: every open document picks them up, in
  // every group, and new documents use them too.
  void applyingPreferencesUpdatesEveryOpenDocument() {
    m_window = new MainWindow;
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window));
    auto *area = m_window->findChild<EditorArea *>();
    DocumentView *a = m_window->openFile(
        writeFile(m_dir, QStringLiteral("a.md"), "# A\n\ntext\n"));
    area->splitActive(EditorArea::Right);
    DocumentView *b = m_window->openFile(
        writeFile(m_dir, QStringLiteral("b.md"), "# B\n\ntext\n"));
    QVERIFY(browserOf(a)->palette().color(QPalette::Base).lightness() > 128);

    QAction *prefs = nullptr;
    for(QAction *act : m_window->findChildren<QAction *>())
      if(act->text().remove(QLatin1Char('&')) ==
         QLatin1String("Preferences..."))
        prefs = act;
    QVERIFY2(prefs, "the window has no Preferences action");

    bool opened = false;
    onNextModal<PreferencesDialog>(
        [](PreferencesDialog *d) {
          const Controls c(d);
          selectTheme(c.theme, QStringLiteral("blackboard"));
          c.size->setValue(23);
          c.outlineDefault->setChecked(true);
          c.ok->click();
        },
        &opened);
    prefs->trigger();
    QVERIFY(opened);
    QTest::qWait(50);

    for(DocumentView *doc : {a, b}) {
      QVERIFY(browserOf(doc)->palette().color(QPalette::Base).lightness() <
              128);
      QCOMPARE(browserOf(doc)->document()->defaultFont().pointSize(), 23);
      // "Show outline by default" is for documents opened from now on.
      QVERIFY(!doc->outlineVisible());
    }
    DocumentView *fresh =
        m_window->openFile(writeFile(m_dir, QStringLiteral("c.md"), "# C\n"));
    QVERIFY(fresh->outlineVisible());
    QCOMPARE(browserOf(fresh)->document()->defaultFont().pointSize(), 23);
  }

  // True-up after #202: the same for a grammar that adds to another. With it
  // gone, what it coloured in an open document is the host's colour again.
  void removingAGrammarThatAddsToOthersUncolorsOpenDocuments() {
    writeFile(UserGrammars::dir(), QStringLiteral("zed.json"),
              R"({"scopeName":"source.zed","patterns":[{"begin":"//",)"
              R"("end":"$","name":"comment.line.zed"}]})");
    writeFile(UserGrammars::dir(), QStringLiteral("a-doc.json"),
              R"({"scopeName":"doc.zed","injectionSelector":"comment.line",)"
              R"("patterns":[{"match":"@\\w+","name":"keyword.tag"}]})");
    m_window = new MainWindow;
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window));
    DocumentView *doc = m_window->openFile(writeFile(
        m_dir, QStringLiteral("a.md"), "```zed\n// note @tag\n```\n"));
    const auto colorOf = [doc](const QString &word) {
      return browserOf(doc)
          ->document()
          ->find(word)
          .charFormat()
          .foreground()
          .color();
    };
    QVERIFY(colorOf(QStringLiteral("@tag")) != colorOf(QStringLiteral("note")));

    QAction *prefs = nullptr;
    for(QAction *act : m_window->findChildren<QAction *>())
      if(act->text().remove(QLatin1Char('&')) ==
         QLatin1String("Preferences..."))
        prefs = act;
    QVERIFY(prefs);
    onNextModal<PreferencesDialog>([](PreferencesDialog *d) {
      d->findChild<QTableWidget *>()->selectRow(0);  // a-doc sorts first
      answerNextMessageBox(QMessageBox::Yes);
      pushButton(d, QStringLiteral("Remove"))->click();
      d->reject();
    });
    prefs->trigger();
    QVERIFY(
        !QFile::exists(UserGrammars::dir() + QStringLiteral("/a-doc.json")));
    QVERIFY(QFile::exists(UserGrammars::dir() + QStringLiteral("/zed.json")));
    QTRY_COMPARE(colorOf(QStringLiteral("@tag")),
                 colorOf(QStringLiteral("note")));
  }

  void removingALanguageUncolorsOpenDocuments() {
    writeFile(UserGrammars::dir(), QStringLiteral("zed.json"),
              grammarJson("Zed"));
    m_window = new MainWindow;
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window));
    DocumentView *doc = m_window->openFile(
        writeFile(m_dir, QStringLiteral("a.md"), "```zed\nzap other\n```\n"));
    const auto colorOf = [doc](const QString &word) {
      return browserOf(doc)
          ->document()
          ->find(word)
          .charFormat()
          .foreground()
          .color();
    };
    QVERIFY(colorOf(QStringLiteral("zap")) != colorOf(QStringLiteral("other")));

    QAction *prefs = nullptr;
    for(QAction *act : m_window->findChildren<QAction *>())
      if(act->text().remove(QLatin1Char('&')) ==
         QLatin1String("Preferences..."))
        prefs = act;
    QVERIFY(prefs);
    onNextModal<PreferencesDialog>([](PreferencesDialog *d) {
      d->findChild<QTableWidget *>()->selectRow(0);
      answerNextMessageBox(QMessageBox::Yes);
      pushButton(d, QStringLiteral("Remove"))->click();
      d->reject();
    });
    prefs->trigger();
    QCOMPARE(colorOf(QStringLiteral("zap")), colorOf(QStringLiteral("other")));
  }

  void cancellingPreferencesLeavesOpenDocumentsAlone() {
    m_window = new MainWindow;
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window));
    DocumentView *a = m_window->openFile(
        writeFile(m_dir, QStringLiteral("a.md"), "# A\n\ntext\n"));
    const QColor page = browserOf(a)->palette().color(QPalette::Base);
    QAction *prefs = nullptr;
    for(QAction *act : m_window->findChildren<QAction *>())
      if(act->text().remove(QLatin1Char('&')) ==
         QLatin1String("Preferences..."))
        prefs = act;
    QVERIFY(prefs);

    for(int round = 0; round < 2; ++round) {
      bool opened = false;
      QString shownTheme;
      onNextModal<PreferencesDialog>(
          [&shownTheme](PreferencesDialog *d) {
            const Controls c(d);
            shownTheme = c.theme->currentData().toString();
            selectTheme(c.theme, QStringLiteral("whiteboard"));
            c.cancel->click();
          },
          &opened);
      prefs->trigger();
      QVERIFY(opened);
      // The second opening starts from what is saved, not from the edit
      // that was cancelled the first time.
      QCOMPARE(shownTheme, QStringLiteral("suit-and-tie"));
    }
    QCOMPARE(browserOf(a)->palette().color(QPalette::Base), page);
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Suit and Tie"));
  }
};

MDV_TEST_MAIN(TestPreferences)
#include "tst_preferences.moc"
