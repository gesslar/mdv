// Content themes (src/ContentTheme.*): loading, the colour rules applied on
// the way to the stylesheet, choosing the active theme, and the user's
// imported themes on disk.

#include <QAbstractTextDocumentLayout>
#include <QColor>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QSet>
#include <QStyleHints>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>
#include <array>

#include "CodiconFont.h"
#include "ContentTheme.h"
#include "Markdown.h"
#include "TestSupport.h"
#include "UserContent.h"

namespace {

// Ask the platform for a colour scheme. The headless test platform may not be
// able to switch; report whether it did, so a test can skip rather than lie.
bool forceColorScheme(Qt::ColorScheme scheme) {
  QGuiApplication::styleHints()->setColorScheme(scheme);
  return QGuiApplication::styleHints()->colorScheme() == scheme;
}

QByteArray
themeJson(const QByteArray &name, const QByteArray &type,
          const QByteArray &colors = "{\"text.foreground\":\"#111111\"}",
          const QByteArray &extra = QByteArray()) {
  return "{\"name\":\"" + name + "\",\"type\":\"" + type +
         "\",\"colors\":" + colors + extra + "}";
}

// A fresh install follows the system. Tests about the single theme picked by
// hand turn that off first.
void pickByHand() {
  QSettings().setValue(QStringLiteral("theme/followSystem"), false);
}

// A scratch directory (inside the sandbox) to import theme files *from*.
QString inbox() { return mdvtest::sandbox().path() + QStringLiteral("/inbox"); }

ContentTheme loaded(const QByteArray &json) {
  const QString path =
      mdvtest::writeFile(inbox(), QStringLiteral("probe.json"), json);
  ContentTheme t;
  if(!t.loadFile(path)) qFatal("test theme failed to load");
  return t;
}

// Every table in the document, outer before inner, in reading order.
void collectTables(QTextFrame *frame, QList<QTextTable *> &out) {
  for(QTextFrame *child : frame->childFrames()) {
    if(auto *table = qobject_cast<QTextTable *>(child)) out << table;
    collectTables(child, out);
  }
}

}  // namespace

class TestContentTheme : public QObject {
  Q_OBJECT

private slots:
  void init() {
    mdvtest::resetState();
    QDir(inbox()).removeRecursively();
    QGuiApplication::styleHints()->unsetColorScheme();
  }

  void cleanupTestCase() { QGuiApplication::styleHints()->unsetColorScheme(); }

  // --- Bundled themes ---------------------------------------------------

  // The README promises eight bundled themes as four dark/light pairs.
  void eightThemesAreBundledAsFourPairs() {
    const QStringList ids = ContentTheme::availableThemes();
    QCOMPARE(ids.size(), 8);
    int light = 0;
    int dark = 0;
    for(const QString &id : ids) {
      QVERIFY2(ContentTheme::isBundled(id), qPrintable(id));
      const QString type = ContentTheme::typeFor(id);
      if(type == QLatin1String("light")) ++light;
      else if(type == QLatin1String("dark")) ++dark;
      else QFAIL(qPrintable(id + QStringLiteral(" has type ") + type));
      QVERIFY(!ContentTheme::displayNameFor(id).isEmpty());
      QVERIFY(ContentTheme::displayNameFor(id) !=
              id);  // a real name, not the id
    }
    QCOMPARE(light, 4);
    QCOMPARE(dark, 4);
    QStringList sorted = ids;
    sorted.sort();
    QCOMPARE(ids, sorted);
  }

  // A placeholder the theme doesn't define would emit broken CSS such as
  // `color: ;` — which silently drops that rule for the whole document.
  void everyBundledThemeFillsTheWholeStylesheet() {
    static const QRegularExpression emptyValue(QStringLiteral(":\\s*;"));
    static const QRegularExpression emptyQuoted(QStringLiteral("\"\""));
    for(const QString &id : ContentTheme::availableThemes()) {
      ContentTheme t;
      QVERIFY2(t.loadBundled(id), qPrintable(id));
      const QString qss = t.qss();
      QVERIFY2(!qss.isEmpty(), qPrintable(id));
      QVERIFY2(!qss.contains(QStringLiteral("@{")), qPrintable(id));
      const auto m = emptyValue.match(qss);
      QVERIFY2(!m.hasMatch(),
               qPrintable(id + QStringLiteral(": empty value near: ") +
                          qss.mid(qMax(0, m.capturedStart() - 60), 80)));
      QVERIFY2(!qss.contains(emptyQuoted), qPrintable(id));
    }
  }

  // Every colour a bundled theme ships must be one Qt can actually parse.
  void everyBundledColourIsAValidColour() {
    const QStringList keys = {
        QStringLiteral("text.foreground"),
        QStringLiteral("text.background"),
        QStringLiteral("heading.foreground"),
        QStringLiteral("heading.border"),
        QStringLiteral("link.foreground"),
        QStringLiteral("code.foreground"),
        QStringLiteral("code.background"),
        QStringLiteral("code.border"),
        QStringLiteral("code.inline.background"),
        QStringLiteral("blockquote.foreground"),
        QStringLiteral("blockquote.border"),
        QStringLiteral("blockquote.background"),
        QStringLiteral("table.border"),
        QStringLiteral("table.header.background"),
        QStringLiteral("table.header.foreground"),
        QStringLiteral("hr.foreground"),
        QStringLiteral("callout.note"),
        QStringLiteral("callout.tip"),
        QStringLiteral("callout.important"),
        QStringLiteral("callout.warning"),
        QStringLiteral("callout.caution"),
    };
    for(const QString &id : ContentTheme::availableThemes()) {
      ContentTheme t;
      QVERIFY(t.loadBundled(id));
      for(const QString &key : keys) {
        const QString value = t.renderedColor(key);
        QVERIFY2(QColor(value).isValid(),
                 qPrintable(id + QStringLiteral(" ") + key +
                            QStringLiteral(" = '") + value +
                            QStringLiteral("'")));
      }
    }
  }

  void loadFailuresAreReported() {
    ContentTheme t;
    QVERIFY(!t.loadBundled(QStringLiteral("no-such-theme")));
    QVERIFY(!t.loadFile(inbox() + QStringLiteral("/missing.json")));
    QVERIFY(!t.loadFile(
        mdvtest::writeFile(inbox(), QStringLiteral("bad.json"), "{ not json")));
    QVERIFY(!t.loadFile(
        mdvtest::writeFile(inbox(), QStringLiteral("arr.json"), "[1,2,3]")));
  }

  // A failed load must not leave a half-replaced theme behind.
  void failedLoadKeepsThePreviousTheme() {
    ContentTheme t;
    QVERIFY(t.loadBundled(QStringLiteral("blackboard")));
    const QString before = t.qss();
    QVERIFY(!t.loadFile(
        mdvtest::writeFile(inbox(), QStringLiteral("bad.json"), "{ not json")));
    QCOMPARE(t.name(), QStringLiteral("Blackboard"));
    QCOMPARE(t.qss(), before);
  }

  // --- Colour rules -----------------------------------------------------

  // Theme authors write CSS-standard #RRGGBBAA; Qt parses 8 digits as
  // #AARRGGBB. The stylesheet has to receive the Qt ordering.
  void eightDigitHexIsReorderedForQt_data() {
    QTest::addColumn<QString>("authored");
    QTest::addColumn<QString>("rendered");
    QTest::newRow("rrggbbaa") << "#11223344" << "#44112233";
    QTest::newRow("upper case") << "#AABBCCDD" << "#DDAABBCC";
    QTest::newRow("six digits untouched") << "#112233" << "#112233";
    QTest::newRow("three digits untouched") << "#abc" << "#abc";
    QTest::newRow("named untouched") << "red" << "red";
    QTest::newRow("rgba() untouched") << "rgba(1,2,3,0.5)" << "rgba(1,2,3,0.5)";
  }

  void eightDigitHexIsReorderedForQt() {
    QFETCH(QString, authored);
    QFETCH(QString, rendered);
    const ContentTheme t = loaded(themeJson(
        "T", "dark", "{\"link.foreground\":\"" + authored.toUtf8() + "\"}"));
    QCOMPARE(t.renderedColor(QStringLiteral("link.foreground")), rendered);
    // And Qt reads the result as the colour the author meant.
    if(authored == QLatin1String("#11223344")) {
      const QColor c(rendered);
      QCOMPARE(c.red(), 0x11);
      QCOMPARE(c.green(), 0x22);
      QCOMPARE(c.blue(), 0x33);
      QCOMPARE(c.alpha(), 0x44);
    }
  }

  void undefinedColourIsEmpty() {
    const ContentTheme t = loaded(themeJson("T", "dark"));
    QCOMPARE(t.color(QStringLiteral("nope")), QString());
    QCOMPARE(t.renderedColor(QStringLiteral("nope")), QString());
  }

  // Block backgrounds are pre-mixed onto the page colour so they come out
  // opaque (a translucent fill would seam between text lines).
  void blockBackgroundsAreFlattenedOntoThePage_data() {
    QTest::addColumn<QString>("key");
    QTest::newRow("code") << "code.background";
    QTest::newRow("blockquote") << "blockquote.background";
    QTest::newRow("table header") << "table.header.background";
  }

  void blockBackgroundsAreFlattenedOntoThePage() {
    QFETCH(QString, key);
    // White at ~50% over black is mid grey.
    const ContentTheme t =
        loaded(themeJson("T", "dark",
                         "{\"text.background\":\"#000000\",\"" + key.toUtf8() +
                             "\":\"#ffffff80\"}"));
    QCOMPARE(t.renderedColor(key), QStringLiteral("#808080"));

    // 25% red over white.
    const ContentTheme u =
        loaded(themeJson("T", "light",
                         "{\"text.background\":\"#ffffff\",\"" + key.toUtf8() +
                             "\":\"#ff000040\"}"));
    const QColor c(u.renderedColor(key));
    QCOMPARE(c.alpha(), 255);
    QCOMPARE(c.red(), 255);
    QVERIFY2(qAbs(c.green() - 191) <= 1, qPrintable(c.name()));
    QVERIFY2(qAbs(c.blue() - 191) <= 1, qPrintable(c.name()));
  }

  void opaqueBlockBackgroundPassesThrough() {
    const ContentTheme t = loaded(themeJson(
        "T", "dark",
        "{\"text.background\":\"#000000\",\"code.background\":\"#AABBCC\"}"));
    QCOMPARE(QColor(t.renderedColor(QStringLiteral("code.background"))),
             QColor(0xAA, 0xBB, 0xCC));
  }

  // Other colours keep their alpha; only block fills are flattened.
  void nonBlockColoursKeepTheirAlpha() {
    const ContentTheme t = loaded(themeJson(
        "T", "dark",
        "{\"text.background\":\"#000000\",\"heading.border\":\"#ffffff80\"}"));
    QCOMPARE(QColor(t.renderedColor(QStringLiteral("heading.border"))).alpha(),
             0x80);
  }

  // With no page colour to mix onto, the tint is kept (right hue, right
  // alpha) rather than turned into something else.
  void translucentBlockWithoutAPageColourKeepsItsTint() {
    const ContentTheme t =
        loaded(themeJson("T", "dark", "{\"code.background\":\"#ff000080\"}"));
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression(QStringLiteral("translucent")));
    const QColor c(t.renderedColor(QStringLiteral("code.background")));
    QVERIFY(c.isValid());
    QCOMPARE(c.red(), 255);
    QCOMPARE(c.green(), 0);
    QCOMPARE(c.blue(), 0);
    QCOMPARE(c.alpha(), 0x80);
  }

  // --- Non-colour placeholders -----------------------------------------

  void fontsComeFromSettingsWithDefaults() {
    const ContentTheme t = loaded(themeJson("T", "dark"));
    QCOMPARE(t.renderedColor(QStringLiteral("fonts.prose")),
             QStringLiteral("sans-serif"));
#ifdef Q_OS_WIN
    const QString mono = QStringLiteral("Consolas");
#elif defined(Q_OS_MACOS)
    const QString mono = QStringLiteral("Menlo");
#else
    const QString mono = QStringLiteral("monospace");
#endif
    QCOMPARE(t.renderedColor(QStringLiteral("fonts.mono")), mono);
    QCOMPARE(t.renderedColor(QStringLiteral("fonts.prose.size")),
             QStringLiteral("14px"));

    QSettings s;
    s.setValue(QStringLiteral("fonts/prose"), QStringLiteral("Comfortaa"));
    s.setValue(QStringLiteral("fonts/mono"), QStringLiteral("Fira Code"));
    s.setValue(QStringLiteral("fonts/prose.size"), 18);
    QCOMPARE(t.renderedColor(QStringLiteral("fonts.prose")),
             QStringLiteral("Comfortaa"));
    QCOMPARE(t.renderedColor(QStringLiteral("fonts.mono")),
             QStringLiteral("Fira Code"));
    // Preferences store a bare number; CSS needs a unit.
    QCOMPARE(t.renderedColor(QStringLiteral("fonts.prose.size")),
             QStringLiteral("18px"));

    s.setValue(QStringLiteral("fonts/prose.size"), QStringLiteral("12pt"));
    QCOMPARE(t.renderedColor(QStringLiteral("fonts.prose.size")),
             QStringLiteral("12pt"));
  }

  void monoFontReachesTheStylesheet() {
    QSettings().setValue(QStringLiteral("fonts/mono"),
                         QStringLiteral("Test Mono Face"));
    ContentTheme t;
    QVERIFY(t.loadBundled(QStringLiteral("blackboard")));
    QVERIFY(t.qss().contains(QStringLiteral("\"Test Mono Face\"")));
  }

  void spacingAndWeightsComeFromTheTheme() {
    const ContentTheme t =
        loaded(themeJson("T", "dark", "{\"text.foreground\":\"#111111\"}",
                         ",\"spacing\":{\"paragraph\":\"7em\"},\"weights\":{"
                         "\"heading\":\"650\"}"));
    QCOMPARE(t.renderedColor(QStringLiteral("spacing.paragraph")),
             QStringLiteral("7em"));
    QCOMPARE(t.spacing(QStringLiteral("paragraph")), QStringLiteral("7em"));
    QCOMPARE(t.renderedColor(QStringLiteral("weights.heading")),
             QStringLiteral("650"));
  }

  // A theme that says nothing about weights must still produce valid CSS.
  void missingWeightHasADefault() {
    const ContentTheme t = loaded(themeJson("T", "dark"));
    bool ok = false;
    const int w = t.renderedColor(QStringLiteral("weights.heading")).toInt(&ok);
    QVERIFY(ok);
    QVERIFY(w >= 100 && w <= 900);
  }

  void nameAndTypeAreExposed() {
    const ContentTheme t = loaded(themeJson("My Theme", "light"));
    QCOMPARE(t.name(), QStringLiteral("My Theme"));
    QCOMPARE(t.type(), QStringLiteral("light"));
  }

  // --- Choosing the active theme ----------------------------------------

  // A fresh install follows the system: Suit and Tie where it is light,
  // Tuxedo where it is dark. A system that doesn't say gets the light one.
  void aFreshInstallFollowsTheSystem() {
    QVERIFY(ContentTheme::followsSystem());
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Suit and Tie"));

    if(!forceColorScheme(Qt::ColorScheme::Dark))
      QSKIP("this platform cannot be switched to a dark colour scheme");
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Tuxedo"));

    QVERIFY(forceColorScheme(Qt::ColorScheme::Light));
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Suit and Tie"));
  }

  // Which slot a colour scheme reads, and what each slot holds when nothing
  // is picked. Asked directly, since the test platform can't be made dark.
  void eachColourSchemeHasItsSlotAndDefault() {
    using CS = Qt::ColorScheme;
    QCOMPARE(ContentTheme::followedSettingFor(CS::Light),
             QStringLiteral("theme/light"));
    QCOMPARE(ContentTheme::followedSettingFor(CS::Unknown),
             QStringLiteral("theme/light"));
    QCOMPARE(ContentTheme::followedSettingFor(CS::Dark),
             QStringLiteral("theme/dark"));
    QCOMPARE(ContentTheme::defaultThemeFor(QStringLiteral("theme/light")),
             QStringLiteral("suit-and-tie"));
    QCOMPARE(ContentTheme::defaultThemeFor(QStringLiteral("theme/dark")),
             QStringLiteral("tuxedo"));
    QCOMPARE(ContentTheme::defaultThemeFor(QStringLiteral("theme/content")),
             QStringLiteral("suit-and-tie"));
  }

  // With following turned off and nothing picked, it is Suit and Tie, in
  // either colour scheme.
  void theThemePickedByHandDefaultsToSuitAndTie() {
    pickByHand();
    QVERIFY(!ContentTheme::followsSystem());
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Suit and Tie"));

    if(!forceColorScheme(Qt::ColorScheme::Dark))
      QSKIP("this platform cannot be switched to a dark colour scheme");
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Suit and Tie"));
  }

  void manualChoiceIsHonoured() {
    pickByHand();
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("whiteboard"));
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(),
             ContentTheme::displayNameFor(QStringLiteral("whiteboard")));
    QCOMPARE(ContentTheme::active().type(), QStringLiteral("light"));
  }

  // A stored choice that no longer exists must not leave the document
  // unstyled: fall back to the default.
  void missingThemeFallsBackToTheDefault() {
    pickByHand();
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("deleted-long-ago"));
    QTest::ignoreMessage(
        QtWarningMsg, QRegularExpression(QStringLiteral("no longer exists")));
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Suit and Tie"));
    QVERIFY(!ContentTheme::active().qss().contains(QStringLiteral("@{")));
    // ...and the setting stops naming it, so this happens once, not on every
    // launch.
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("suit-and-tie"));
    ContentTheme::active().reload();  // no warning this time
  }

  // Each slot goes back to a theme of its own kind — the light slot to a
  // light one — whichever colour scheme is active right now, and the other
  // settings are left alone.
  void aMissingThemeInAnySlotGoesBackToThatSlotsDefault() {
    QSettings s;
    s.setValue(QStringLiteral("theme/followSystem"), true);
    s.setValue(QStringLiteral("theme/light"), QStringLiteral("gone-light"));
    s.setValue(QStringLiteral("theme/dark"), QStringLiteral("gone-dark"));
    s.setValue(QStringLiteral("theme/content"), QStringLiteral("whiteboard"));
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression(QStringLiteral("gone-light")));
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression(QStringLiteral("gone-dark")));
    ContentTheme::active().reload();
    QCOMPARE(s.value(QStringLiteral("theme/light")).toString(),
             QStringLiteral("suit-and-tie"));
    QCOMPARE(s.value(QStringLiteral("theme/dark")).toString(),
             QStringLiteral("tuxedo"));
    QCOMPARE(s.value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("whiteboard"));
    QVERIFY(s.value(QStringLiteral("theme/followSystem")).toBool());
    QCOMPARE(ContentTheme::typeFor(QStringLiteral("suit-and-tie")),
             QStringLiteral("light"));
    QCOMPARE(ContentTheme::typeFor(QStringLiteral("tuxedo")),
             QStringLiteral("dark"));
  }

  // A theme file that is there but broken — one being edited — keeps its
  // place in the settings; documents use the default until it loads again.
  void aBrokenThemeFileKeepsItsSetting() {
    mdvtest::writeFile(ContentTheme::userThemesDir(),
                       QStringLiteral("wip.content.json"), "{ not json");
    pickByHand();
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("wip"));
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression(QStringLiteral("failed to load")));
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Suit and Tie"));
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("wip"));
  }

  // "Follow system": the OS colour scheme picks between the preferred light
  // and dark themes; the manual choice is ignored.
  void followSystemPicksByColourScheme() {
    QSettings s;
    s.setValue(QStringLiteral("theme/followSystem"), true);
    s.setValue(QStringLiteral("theme/content"), QStringLiteral("corporate"));
    s.setValue(QStringLiteral("theme/light"), QStringLiteral("sky-diving"));
    s.setValue(QStringLiteral("theme/dark"), QStringLiteral("bubblegum-goth"));

    // Light (and a system that doesn't say, which counts as light) uses the
    // preferred light.
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(),
             ContentTheme::displayNameFor(QStringLiteral("sky-diving")));

    if(!forceColorScheme(Qt::ColorScheme::Dark))
      QSKIP("this platform cannot be switched to a dark colour scheme");
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(),
             ContentTheme::displayNameFor(QStringLiteral("bubblegum-goth")));
  }

  // --- Imported themes --------------------------------------------------

  void importCopiesTheThemeIntoTheUserFolder() {
    const QString src =
        mdvtest::writeFile(inbox(), QStringLiteral("solar.json"),
                           themeJson("Solar Flare", "light"));
    QString id;
    QString error;
    QVERIFY2(ContentTheme::importThemeFile(src, &id, &error),
             qPrintable(error));
    QCOMPARE(id, QStringLiteral("solar"));
    QVERIFY(QFile::exists(ContentTheme::userThemePath(id)));
    QVERIFY(QFile::exists(src));  // a copy, not a move
    QVERIFY(!ContentTheme::isBundled(id));
    QCOMPARE(ContentTheme::displayNameFor(id), QStringLiteral("Solar Flare"));
    QCOMPARE(ContentTheme::typeFor(id), QStringLiteral("light"));

    // Listed after the bundled themes.
    const QStringList ids = ContentTheme::availableThemes();
    QCOMPARE(ids.size(), 9);
    QCOMPARE(ids.last(), QStringLiteral("solar"));

    // And selectable.
    pickByHand();
    QSettings().setValue(QStringLiteral("theme/content"), id);
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Solar Flare"));
  }

  void importAcceptsNullOutParameters() {
    const QString src = mdvtest::writeFile(
        inbox(), QStringLiteral("quiet.json"), themeJson("Quiet", "dark"));
    QVERIFY(ContentTheme::importThemeFile(src, nullptr, nullptr));
    QVERIFY(!ContentTheme::importThemeFile(
        inbox() + QStringLiteral("/nope.json"), nullptr, nullptr));
  }

  void importRejectsThingsThatAreNotThemes_data() {
    QTest::addColumn<QString>("fileName");
    QTest::addColumn<QByteArray>("content");
    QTest::newRow("not json") << "a.json" << QByteArray("hello");
    QTest::newRow("json array") << "a.json" << QByteArray("[]");
    QTest::newRow("no colors")
        << "a.json" << QByteArray("{\"name\":\"A\",\"type\":\"dark\"}");
    QTest::newRow("empty colors") << "a.json" << themeJson("A", "dark", "{}");
    QTest::newRow("no type") << "a.json"
                             << QByteArray("{\"name\":\"A\",\"colors\":"
                                           "{\"text.foreground\":\"#111\"}}");
    QTest::newRow("bad type") << "a.json" << themeJson("A", "sepia");
    QTest::newRow("bundled name")
        << "blackboard.json" << themeJson("Impostor", "dark");
    QTest::newRow("bundled name, full suffix")
        << "whiteboard.content.json" << themeJson("Impostor", "light");
  }

  void importRejectsThingsThatAreNotThemes() {
    QFETCH(QString, fileName);
    QFETCH(QByteArray, content);
    const QString src = mdvtest::writeFile(inbox(), fileName, content);
    QString id = QStringLiteral("untouched");
    QString error;
    QVERIFY(!ContentTheme::importThemeFile(src, &id, &error));
    QVERIFY2(!error.isEmpty(), "a rejection needs a message for the user");
    QCOMPARE(id, QStringLiteral("untouched"));
    QCOMPARE(ContentTheme::availableThemes().size(), 8);  // nothing landed
  }

  void importOfAMissingFileIsRejected() {
    QString id;
    QString error;
    QVERIFY(!ContentTheme::importThemeFile(
        inbox() + QStringLiteral("/nope.json"), &id, &error));
    QVERIFY(!error.isEmpty());
  }

  void reimportReplacesTheExistingTheme() {
    const QString src = mdvtest::writeFile(inbox(), QStringLiteral("mine.json"),
                                           themeJson("First", "dark"));
    QVERIFY(ContentTheme::importThemeFile(src, nullptr, nullptr));
    mdvtest::writeFile(inbox(), QStringLiteral("mine.json"),
                       themeJson("Second", "light"));
    QString error;
    QVERIFY2(ContentTheme::importThemeFile(src, nullptr, &error),
             qPrintable(error));
    QCOMPARE(ContentTheme::displayNameFor(QStringLiteral("mine")),
             QStringLiteral("Second"));
    QCOMPARE(ContentTheme::availableThemes().size(), 9);
  }

  // Importing a file straight out of the themes folder is a no-op, not a
  // delete (removing the destination first would remove the source too).
  void importingFromTheThemesFolderKeepsTheFile() {
    const QString src = mdvtest::writeFile(inbox(), QStringLiteral("keep.json"),
                                           themeJson("Keeper", "dark"));
    QVERIFY(ContentTheme::importThemeFile(src, nullptr, nullptr));
    const QString inPlace = ContentTheme::userThemePath(QStringLiteral("keep"));

    QString id;
    QString error;
    QVERIFY2(ContentTheme::importThemeFile(inPlace, &id, &error),
             qPrintable(error));
    QCOMPARE(id, QStringLiteral("keep"));
    QVERIFY(QFile::exists(inPlace));
    QCOMPARE(ContentTheme::displayNameFor(QStringLiteral("keep")),
             QStringLiteral("Keeper"));
  }

  void userThemesCanBeRemovedButBundledOnesCannot() {
    const QString src = mdvtest::writeFile(inbox(), QStringLiteral("temp.json"),
                                           themeJson("Temp", "dark"));
    QVERIFY(ContentTheme::importThemeFile(src, nullptr, nullptr));
    QVERIFY(ContentTheme::removeUserTheme(QStringLiteral("temp")));
    QVERIFY(
        !QFile::exists(ContentTheme::userThemePath(QStringLiteral("temp"))));
    QCOMPARE(ContentTheme::availableThemes().size(), 8);

    QVERIFY(!ContentTheme::removeUserTheme(QStringLiteral("temp")));  // gone
    QVERIFY(!ContentTheme::removeUserTheme(QStringLiteral("blackboard")));
    ContentTheme t;
    QVERIFY(t.loadBundled(QStringLiteral("blackboard")));
  }

  // The selected theme was deleted from disk: next load uses the default.
  void deletedSelectedThemeFallsBackToTheDefault() {
    const QString src = mdvtest::writeFile(inbox(), QStringLiteral("gone.json"),
                                           themeJson("Gone", "dark"));
    QVERIFY(ContentTheme::importThemeFile(src, nullptr, nullptr));
    pickByHand();
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("gone"));
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Gone"));

    QVERIFY(ContentTheme::removeUserTheme(QStringLiteral("gone")));
    QTest::ignoreMessage(
        QtWarningMsg, QRegularExpression(QStringLiteral("no longer exists")));
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Suit and Tie"));
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("suit-and-tie"));
  }

  // === The content folder ================================================

  void theContentFolderIsReadTheWayPeopleTypeIt_data() {
    QTest::addColumn<QString>("typed");
    QTest::addColumn<QString>("used");
    const QString home = QDir::homePath();
    QTest::newRow("absolute") << home + "/a" << home + "/a";
    QTest::newRow("trailing slash") << home + "/a/" << home + "/a";
    QTest::newRow("spaces around") << " " + home + "/a " << home + "/a";
    QTest::newRow("tilde") << "~/a" << home + "/a";
    QTest::newRow("just a tilde") << "~" << home;
    QTest::newRow("relative") << "a/b" << home + "/a/b";
    QTest::newRow("empty") << "" << UserContent::defaultDir();
  }

  void theContentFolderIsReadTheWayPeopleTypeIt() {
    QFETCH(QString, typed);
    QFETCH(QString, used);
    UserContent::setDir(typed);
    QCOMPARE(UserContent::dir(), used);
    QCOMPARE(ContentTheme::userThemesDir(), used + QStringLiteral("/themes"));
  }

  // A drive that isn't plugged in costs the reader their theme for now, not
  // the choice itself.
  void anUnreachableFolderKeepsTheThemeChoice_data() {
    QTest::addColumn<bool>("mountPointRemains");
    QTest::newRow("gone") << false;
    QTest::newRow("empty mount point") << true;
  }

  void anUnreachableFolderKeepsTheThemeChoice() {
    QFETCH(bool, mountPointRemains);
    const QString away = mdvtest::sandbox().path() + QStringLiteral("/away");
    QDir(away).removeRecursively();
    if(mountPointRemains) QVERIFY(QDir().mkpath(away));
    UserContent::setDir(away);
    pickByHand();
    QSettings().setValue(QStringLiteral("theme/content"),
                         QStringLiteral("mine"));
    QTest::ignoreMessage(QtWarningMsg,
                         "ContentTheme: failed to load theme 'mine'");
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Suit and Tie"));
    QCOMPARE(QSettings().value(QStringLiteral("theme/content")).toString(),
             QStringLiteral("mine"));

    mdvtest::writeFile(
        away + QStringLiteral("/themes"), QStringLiteral("mine.content.json"),
        "{\"name\":\"Mine\",\"type\":\"dark\",\"colors\":{\"a\":\"#fff\"}}");
    ContentTheme::active().reload();
    QCOMPARE(ContentTheme::active().name(), QStringLiteral("Mine"));
  }

  // A file dropped into the themes folder by hand under a bundled name must
  // not shadow or duplicate the bundled theme.
  void handPlacedFileCannotShadowABundledTheme() {
    mdvtest::writeFile(ContentTheme::userThemesDir(),
                       QStringLiteral("blackboard.content.json"),
                       themeJson("Impostor", "light"));
    const QStringList ids = ContentTheme::availableThemes();
    QCOMPARE(ids.count(QStringLiteral("blackboard")), 1);
    QCOMPARE(ids.size(), 8);
    QCOMPARE(ContentTheme::displayNameFor(QStringLiteral("blackboard")),
             QStringLiteral("Blackboard"));
    QCOMPARE(ContentTheme::typeFor(QStringLiteral("blackboard")),
             QStringLiteral("dark"));
  }

  // Whatever the picker lists, the user must be able to select and load.
  void everyListedThemeCanBeLoaded() {
    mdvtest::writeFile(ContentTheme::userThemesDir(),
                       QStringLiteral("plain.content.json"),
                       themeJson("Plain", "dark"));
    mdvtest::writeFile(ContentTheme::userThemesDir(),
                       QStringLiteral("solar.dark.content.json"),
                       themeJson("Dotted", "dark"));
    mdvtest::writeFile(ContentTheme::userThemesDir(),
                       QStringLiteral("notes.txt"), "not a theme");

    const QStringList ids = ContentTheme::availableThemes();
    QVERIFY(ids.contains(QStringLiteral("plain")));
    // A file name with extra dots keeps them in its id, so the id still
    // leads back to the file.
    QVERIFY(ids.contains(QStringLiteral("solar.dark")));
    QVERIFY(!ids.contains(QStringLiteral("solar")));
    for(const QString &id : ids) {
      ContentTheme t;
      const bool ok = ContentTheme::isBundled(id)
                          ? t.loadBundled(id)
                          : t.loadFile(ContentTheme::userThemePath(id));
      QVERIFY2(ok,
               qPrintable(QStringLiteral("listed but not loadable: ") + id));
    }
  }
  // --- Quotes and code blocks, as laid out -----------------------------

  // The stylesheet, applied: a nested quote's table has a margin above it
  // only, and a code block inside a quote keeps its own frame rather than
  // the quote's bar and fill. In every bundled theme, since each one resolves
  // the template with its own values.
  void nestedQuotesAndQuotedCodeKeepTheirFrames() {
    const QString html =
        mdv::renderMarkdown(QStringLiteral("> outer\n>\n> > inner\n>\n"
                                           "> ```c\n> x;\n> ```\n"))
            .html;
    for(const QString &id : ContentTheme::availableThemes()) {
      if(!ContentTheme::isBundled(id)) continue;
      ContentTheme t;
      QVERIFY(t.loadBundled(id));
      QTextDocument doc;
      doc.setDefaultStyleSheet(t.qss());
      doc.setHtml(html);

      QList<QTextTable *> tables;
      collectTables(doc.rootFrame(), tables);
      QCOMPARE(tables.size(), 3);  // the quote, the nested quote, the code
      const QTextFrameFormat outer = tables.at(0)->frameFormat();
      const QTextFrameFormat nested = tables.at(1)->frameFormat();
      QVERIFY2(outer.leftMargin() > 0, qPrintable(id));
      QCOMPARE(nested.leftMargin(), 0.0);
      QCOMPARE(nested.rightMargin(), 0.0);
      QVERIFY2(nested.topMargin() > 0, qPrintable(id));
      QCOMPARE(nested.bottomMargin(), 0.0);

      const QTextTableCellFormat quoteCell =
          tables.at(0)->cellAt(0, 0).format().toTableCellFormat();
      const QTextTableCellFormat codeCell =
          tables.at(2)->cellAt(0, 0).format().toTableCellFormat();
      QCOMPARE(codeCell.background().color(),
               QColor(t.renderedColor(QStringLiteral("code.background"))));
      // The code frame is a box; the quote's cell has only its left bar.
      QCOMPARE(quoteCell.topBorder(), 0.0);
      QVERIFY2(codeCell.topBorder() > 0, qPrintable(id));
      QCOMPARE(codeCell.leftBorder(), codeCell.topBorder());
    }
  }
  // A code block that opens a quote starts right under the quote's padding
  // and its own margin. With the <blockquote> element inside the cell, Qt put
  // an empty line of the element's own above it.
  void codeOpeningAQuoteHasNoEmptyLineAboveIt() {
    ContentTheme t;
    QVERIFY(t.loadBundled(QStringLiteral("suit-and-tie")));
    QTextDocument doc;
    doc.setDefaultStyleSheet(t.qss());
    doc.setHtml(
        mdv::renderMarkdown(QStringLiteral("> ```c\n> x;\n> ```\n")).html);
    doc.setTextWidth(800);

    QList<QTextTable *> tables;
    collectTables(doc.rootFrame(), tables);
    QCOMPARE(tables.size(), 2);  // the quote, then the code inside it
    QTextTable *quote = tables.at(0);
    QTextTable *code = tables.at(1);
    const QAbstractTextDocumentLayout *layout = doc.documentLayout();
    const qreal gap = layout->frameBoundingRect(code).top() -
                      layout->frameBoundingRect(quote).top();
    const qreal expected =
        quote->cellAt(0, 0).format().toTableCellFormat().topPadding() +
        code->frameFormat().topMargin();
    // A border's width either side of it, but nowhere near a line of text.
    const qreal line = QFontMetricsF(doc.defaultFont()).lineSpacing();
    QVERIFY2(gap < expected + line / 2,
             qPrintable(QStringLiteral("gap %1, expected about %2")
                            .arg(gap)
                            .arg(expected)));
  }
  // True-up after #201: the same for a nested quote that opens a quote, which
  // #201 said of both and tested for code alone.
  void aQuoteOpeningAQuoteHasNoEmptyLineAboveIt() {
    ContentTheme t;
    QVERIFY(t.loadBundled(QStringLiteral("suit-and-tie")));
    QTextDocument doc;
    doc.setDefaultStyleSheet(t.qss());
    doc.setHtml(
        mdv::renderMarkdown(QStringLiteral("> > inner\n>\n> outer\n")).html);
    doc.setTextWidth(800);

    QList<QTextTable *> tables;
    collectTables(doc.rootFrame(), tables);
    QCOMPARE(tables.size(), 2);
    const QAbstractTextDocumentLayout *layout = doc.documentLayout();
    const qreal gap = layout->frameBoundingRect(tables.at(1)).top() -
                      layout->frameBoundingRect(tables.at(0)).top();
    const qreal expected =
        tables.at(0)->cellAt(0, 0).format().toTableCellFormat().topPadding() +
        tables.at(1)->frameFormat().topMargin();
    const qreal line = QFontMetricsF(doc.defaultFont()).lineSpacing();
    QVERIFY2(gap < expected + line / 2,
             qPrintable(QStringLiteral("gap %1, expected about %2")
                            .arg(gap)
                            .arg(expected)));
  }

  // True-up after #201: a quote in a list item is set in with the item, and
  // six levels of quote are each inside the one before.
  void quotesAreSetInWhereTheyAre() {
    ContentTheme t;
    QVERIFY(t.loadBundled(QStringLiteral("suit-and-tie")));
    const auto laidOut = [&](const QString &markdown, QTextDocument &doc) {
      doc.setDefaultStyleSheet(t.qss());
      doc.setHtml(mdv::renderMarkdown(markdown).html);
      doc.setTextWidth(800);
      QList<QTextTable *> tables;
      collectTables(doc.rootFrame(), tables);
      return tables;
    };
    QTextDocument listed;
    const QList<QTextTable *> inList =
        laidOut(QStringLiteral("> plain\n\n- item\n\n  > quoted\n"), listed);
    QCOMPARE(inList.size(), 2);
    const QAbstractTextDocumentLayout *layout = listed.documentLayout();
    QVERIFY(layout->frameBoundingRect(inList.at(1)).left() >
            layout->frameBoundingRect(inList.at(0)).left());

    QTextDocument deep;
    const QList<QTextTable *> six =
        laidOut(QStringLiteral("> > > > > > six\n"), deep);
    QCOMPARE(six.size(), 6);
    for(int i = 1; i < six.size(); ++i) {
      const QRectF outer =
          deep.documentLayout()->frameBoundingRect(six.at(i - 1));
      const QRectF inner = deep.documentLayout()->frameBoundingRect(six.at(i));
      QVERIFY2(outer.contains(inner), qPrintable(QString::number(i)));
      QVERIFY(inner.left() > outer.left());
    }
  }

  // A quote written as raw HTML with attributes isn't turned into a table,
  // but it still gets the quote's text colour.
  void rawHtmlQuoteWithAttributesKeepsTheQuoteColour() {
    ContentTheme t;
    QVERIFY(t.loadBundled(QStringLiteral("suit-and-tie")));
    QTextDocument doc;
    doc.setDefaultStyleSheet(t.qss());
    doc.setHtml(mdv::renderMarkdown(
                    QStringLiteral("<blockquote cite=\"https://example.com\">"
                                   "\n\nquoted\n\n</blockquote>\n"))
                    .html);
    const QTextCursor found = doc.find(QStringLiteral("quoted"));
    QVERIFY(!found.isNull());
    QCOMPARE(found.charFormat().foreground().color(),
             QColor(t.renderedColor(QStringLiteral("blockquote.foreground"))));
  }
  // A callout's bar and title take its kind's colour, in every bundled theme;
  // its text and fill are the quote's.
  void calloutsTakeTheirKindsColour() {
    for(const QString &id : ContentTheme::availableThemes()) {
      if(!ContentTheme::isBundled(id)) continue;
      ContentTheme t;
      QVERIFY(t.loadBundled(id));
      for(const char *kind :
          {"note", "tip", "important", "warning", "caution"}) {
        const QString key = QStringLiteral("callout.") + QLatin1String(kind);
        QVERIFY2(!t.color(key).isEmpty(), qPrintable(id + u' ' + key));
        QTextDocument doc;
        doc.setDefaultStyleSheet(t.qss());
        doc.setHtml(
            mdv::renderMarkdown(
                QStringLiteral("> [!%1]\n> text\n").arg(QLatin1String(kind)))
                .html);
        QList<QTextTable *> tables;
        collectTables(doc.rootFrame(), tables);
        QCOMPARE(tables.size(), 1);
        const QTextTableCellFormat cell =
            tables.at(0)->cellAt(0, 0).format().toTableCellFormat();
        const QColor colour(t.renderedColor(key));
        QCOMPARE(cell.leftBorderBrush().color(), colour);
        QCOMPARE(
            cell.background().color(),
            QColor(t.renderedColor(QStringLiteral("blockquote.background"))));
        // The title is the kind's name with a capital.
        QString name = QLatin1String(kind);
        name[0] = name[0].toUpper();
        const QTextCursor title = doc.find(name);
        const QTextCursor text = doc.find(QStringLiteral("text"));
        QVERIFY(!title.isNull() && !text.isNull());
        QCOMPARE(title.charFormat().foreground().color(), colour);
        QCOMPARE(
            text.charFormat().foreground().color(),
            QColor(t.renderedColor(QStringLiteral("blockquote.foreground"))));
      }
    }
  }

  // What is inside a callout keeps its own look: the callout's bar and colour
  // stop at its own cell and title. Raised in review on #206, where a rule
  // naming the table reached every cell in it. In every bundled theme.
  void whatIsInsideACalloutKeepsItsOwnLook() {
    const QString html =
        mdv::renderMarkdown(QStringLiteral("> [!WARNING]\n> outer text\n>\n"
                                           "> ```c\n> x;\n> ```\n>\n"
                                           "> | a | b |\n> |---|---|\n"
                                           "> | one | two |\n>\n"
                                           "> > plain quote\n>\n"
                                           "> > [!NOTE]\n> > inner text\n"))
            .html;
    for(const QString &id : ContentTheme::availableThemes()) {
      if(!ContentTheme::isBundled(id)) continue;
      ContentTheme t;
      QVERIFY(t.loadBundled(id));
      const auto colour = [&](const char *key) {
        return QColor(t.renderedColor(QLatin1String(key)));
      };
      QTextDocument doc;
      doc.setDefaultStyleSheet(t.qss());
      doc.setHtml(html);
      QList<QTextTable *> tables;
      collectTables(doc.rootFrame(), tables);
      // The warning, then inside it: code, a table, a quote, a note.
      QCOMPARE(tables.size(), 5);
      const auto cell = [&](int table, int row = 0) {
        return tables.at(table)->cellAt(row, 0).format().toTableCellFormat();
      };
      const QByteArray theme = id.toUtf8();

      QCOMPARE(cell(0).leftBorderBrush().color(), colour("callout.warning"));

      // The code block: its own box and fill.
      QVERIFY2(cell(1).topBorder() > 0, theme);
      QCOMPARE(cell(1).leftBorder(), cell(1).topBorder());
      QCOMPARE(cell(1).leftBorderBrush().color(), colour("code.border"));
      QCOMPARE(cell(1).background().color(), colour("code.background"));

      // The table: a row's cell has no bar at its left and no fill of the
      // quote's, and keeps the line under it.
      QCOMPARE(tables.at(2)->rows(), 2);
      QCOMPARE(cell(2, 1).leftBorder(), 0.0);
      QVERIFY2(cell(2, 1).bottomBorder() > 0, theme);
      QVERIFY2(cell(2, 1).background().style() == Qt::NoBrush, theme);

      // The quote and the note: each its own bar.
      QCOMPARE(cell(3).leftBorderBrush().color(), colour("blockquote.border"));
      QCOMPARE(cell(4).leftBorderBrush().color(), colour("callout.note"));
      QCOMPARE(cell(3).leftBorder(), cell(0).leftBorder());
      QCOMPARE(cell(4).leftBorder(), cell(0).leftBorder());

      // Titles take their own kind's colour; all the text is the quote's.
      const auto shown = [&](const char *text) {
        const QTextCursor found = doc.find(QLatin1String(text));
        return found.isNull() ? QColor()
                              : found.charFormat().foreground().color();
      };
      QCOMPARE(shown("Warning"), colour("callout.warning"));
      QCOMPARE(shown("Note"), colour("callout.note"));
      for(const char *text : {"outer text", "one", "plain quote", "inner text"})
        QCOMPARE(shown(text), colour("blockquote.foreground"));
    }
  }

  // The same for a plain quote: a table in it is a table, and the quote's
  // text, at every depth, is the quote's colour.
  void whatIsInsideAQuoteKeepsItsOwnLook() {
    const QString html =
        mdv::renderMarkdown(QStringLiteral("> quoted\n>\n"
                                           "> | a | b |\n> |---|---|\n"
                                           "> | one | two |\n>\n"
                                           "> > deeper\n>\n> back out\n"))
            .html;
    for(const QString &id : ContentTheme::availableThemes()) {
      if(!ContentTheme::isBundled(id)) continue;
      ContentTheme t;
      QVERIFY(t.loadBundled(id));
      QTextDocument doc;
      doc.setDefaultStyleSheet(t.qss());
      doc.setHtml(html);
      QList<QTextTable *> tables;
      collectTables(doc.rootFrame(), tables);
      QCOMPARE(tables.size(), 3);  // the quote, the table, the nested quote
      const QByteArray theme = id.toUtf8();
      const QColor bar(t.renderedColor(QStringLiteral("blockquote.border")));
      const QColor fill(
          t.renderedColor(QStringLiteral("blockquote.background")));
      for(int quote : {0, 2}) {
        const QTextTableCellFormat cell =
            tables.at(quote)->cellAt(0, 0).format().toTableCellFormat();
        QVERIFY2(cell.leftBorder() > 0, theme);
        QCOMPARE(cell.leftBorderBrush().color(), bar);
        QCOMPARE(cell.background().color(), fill);
        QCOMPARE(cell.topBorder(), 0.0);
        QCOMPARE(cell.bottomBorder(), 0.0);
      }
      const QTextTableCellFormat row =
          tables.at(1)->cellAt(1, 0).format().toTableCellFormat();
      QCOMPARE(row.leftBorder(), 0.0);
      QVERIFY2(row.bottomBorder() > 0, theme);
      QVERIFY2(row.background().style() == Qt::NoBrush, theme);

      const QColor text(
          t.renderedColor(QStringLiteral("blockquote.foreground")));
      for(const char *word : {"quoted", "one", "deeper", "back out"}) {
        const QTextCursor found = doc.find(QLatin1String(word));
        QVERIFY2(!found.isNull(), word);
        QCOMPARE(found.charFormat().foreground().color(), text);
      }
    }
  }

  // Every kind inside every other: each keeps its own bar and title colour,
  // whichever comes later in the stylesheet.
  void aCalloutInsideAnotherKeepsItsOwnColour() {
    ContentTheme t;
    QVERIFY(t.loadBundled(QStringLiteral("tuxedo")));
    const QStringList kinds = {"note", "tip", "important", "warning",
                               "caution"};
    for(const QString &outer : kinds) {
      for(const QString &inner : kinds) {
        if(outer == inner) continue;
        QTextDocument doc;
        doc.setDefaultStyleSheet(t.qss());
        doc.setHtml(mdv::renderMarkdown(
                        QStringLiteral("> [!%1]\n> a\n>\n> > [!%2]\n> > b\n")
                            .arg(outer.toUpper(), inner.toUpper()))
                        .html);
        QList<QTextTable *> tables;
        collectTables(doc.rootFrame(), tables);
        QCOMPARE(tables.size(), 2);
        const QByteArray pair = (outer + u' ' + inner).toUtf8();
        for(int i = 0; i < 2; ++i) {
          const QString kind = i == 0 ? outer : inner;
          const QColor colour(
              t.renderedColor(QStringLiteral("callout.") + kind));
          QVERIFY2(tables.at(i)
                           ->cellAt(0, 0)
                           .format()
                           .toTableCellFormat()
                           .leftBorderBrush()
                           .color() == colour,
                   pair.constData());
          QString title = kind;
          title[0] = title[0].toUpper();
          QVERIFY2(doc.find(title).charFormat().foreground().color() == colour,
                   pair.constData());
        }
      }
    }
  }

  // The icon is in the icon font, bold like its title, and its kind's colour.
  void aCalloutsIconIsInTheIconFontAndItsKindsColour() {
    if(Codicon::family().isEmpty()) QSKIP("the icon font isn't available");
    ContentTheme t;
    QVERIFY(t.loadBundled(QStringLiteral("suit-and-tie")));
    const auto kinds =
        std::to_array<std::pair<const char *, char16_t>>({{"note", 0xEA74},
                                                          {"tip", 0xEA61},
                                                          {"important", 0xEB42},
                                                          {"warning", 0xEA6C},
                                                          {"caution", 0xEBA5}});
    for(const auto &[kind, glyph] : kinds) {
      QTextDocument doc;
      doc.setDefaultStyleSheet(t.qss());
      doc.setHtml(
          mdv::renderMarkdown(
              QStringLiteral("> [!%1]\n> text\n").arg(QLatin1String(kind)))
              .html);
      const QTextCursor icon = doc.find(QString(QChar(glyph)));
      QVERIFY2(!icon.isNull(), kind);
      const QTextCharFormat format = icon.charFormat();
      QVERIFY2(format.fontFamilies().toStringList().contains(Codicon::family()),
               kind);
      QCOMPARE(format.fontWeight(), int(QFont::Bold));
      QCOMPARE(format.foreground().color(),
               QColor(t.renderedColor(QStringLiteral("callout.") +
                                      QLatin1String(kind))));
    }
  }

  // A callout colour a theme sets to nothing is as good as left out.
  void aCalloutColourSetToNothingUsesTheQuotes() {
    const ContentTheme t = loaded(themeJson(
        "Blank", "light",
        "{\"text.foreground\":\"#111111\",\"text.background\":\"#ffffff\","
        "\"blockquote.foreground\":\"#222222\","
        "\"blockquote.border\":\"#aa0000\","
        "\"blockquote.background\":\"#eeeeee\","
        "\"callout.note\":\"\",\"callout.tip\":\"#00aa00\"}"));
    QTextDocument doc;
    doc.setDefaultStyleSheet(t.qss());
    doc.setHtml(
        mdv::renderMarkdown(QStringLiteral("> [!NOTE]\n> a\n\n> [!TIP]\n> b\n"))
            .html);
    QList<QTextTable *> tables;
    collectTables(doc.rootFrame(), tables);
    QCOMPARE(tables.size(), 2);
    const auto bar = [&](int i) {
      return tables.at(i)
          ->cellAt(0, 0)
          .format()
          .toTableCellFormat()
          .leftBorderBrush()
          .color();
    };
    QCOMPARE(bar(0), QColor(QStringLiteral("#aa0000")));
    QCOMPARE(bar(1), QColor(QStringLiteral("#00aa00")));
    QCOMPARE(doc.find(QStringLiteral("Note")).charFormat().foreground().color(),
             QColor(QStringLiteral("#222222")));
    QCOMPARE(doc.find(QStringLiteral("Tip")).charFormat().foreground().color(),
             QColor(QStringLiteral("#00aa00")));
  }

  // A quote written as HTML is left to Qt, in the quote's text colour.
  void aQuoteWrittenAsHtmlKeepsTheQuoteColour() {
    ContentTheme t;
    QVERIFY(t.loadBundled(QStringLiteral("suit-and-tie")));
    QTextDocument doc;
    doc.setDefaultStyleSheet(t.qss());
    doc.setHtml(
        mdv::renderMarkdown(
            QStringLiteral("<blockquote>\n\nquoted\n\n</blockquote>\n\n"
                           "<BLOCKQUOTE>\n\nshouted\n\n</BLOCKQUOTE>\n"))
            .html);
    QList<QTextTable *> tables;
    collectTables(doc.rootFrame(), tables);
    QCOMPARE(tables.size(), 0);
    // Set in from the left, as a quote is.
    QVERIFY(doc.find(QStringLiteral("quoted")).blockFormat().leftMargin() > 0 ||
            doc.find(QStringLiteral("quoted")).blockFormat().indent() > 0);
    for(const char *word : {"quoted", "shouted"})
      QCOMPARE(
          doc.find(QLatin1String(word)).charFormat().foreground().color(),
          QColor(t.renderedColor(QStringLiteral("blockquote.foreground"))));
  }

  // A theme without callout colours gets the quote's bar and text colour.
  void aThemeWithoutCalloutColoursUsesTheQuotes() {
    const ContentTheme t = loaded(themeJson(
        "Plain", "light",
        "{\"text.foreground\":\"#111111\",\"text.background\":\"#ffffff\","
        "\"blockquote.foreground\":\"#222222\","
        "\"blockquote.border\":\"#aa0000\","
        "\"blockquote.background\":\"#eeeeee\"}"));
    QTextDocument doc;
    doc.setDefaultStyleSheet(t.qss());
    doc.setHtml(
        mdv::renderMarkdown(QStringLiteral("> [!WARNING]\n> text\n")).html);
    QList<QTextTable *> tables;
    collectTables(doc.rootFrame(), tables);
    QCOMPARE(tables.size(), 1);
    QCOMPARE(tables.at(0)
                 ->cellAt(0, 0)
                 .format()
                 .toTableCellFormat()
                 .leftBorderBrush()
                 .color(),
             QColor(QStringLiteral("#aa0000")));
    const QTextCursor title = doc.find(QStringLiteral("Warning"));
    QVERIFY(!title.isNull());
    QCOMPARE(title.charFormat().foreground().color(),
             QColor(QStringLiteral("#222222")));
  }
};

MDV_TEST_MAIN(TestContentTheme)
#include "tst_contenttheme.moc"
