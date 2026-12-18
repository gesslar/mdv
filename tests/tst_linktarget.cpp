// Where a link goes, and how its address is shown before it is followed
// (issue #213).

#include <QFontMetrics>
#include <QGuiApplication>
#include <QTest>
#include <QUrl>

#include "LinkTarget.h"
#include "TestSupport.h"

using mdv::LinkTarget;

class TestLinkTarget : public QObject {
  Q_OBJECT

  static QString u(const char *utf8) { return QString::fromUtf8(utf8); }

private slots:
  // --- Where a link goes -------------------------------------------------

  void aLinkIsOneOfFiveKinds_data() {
    QTest::addColumn<QString>("link");
    QTest::addColumn<int>("kind");
    QTest::addColumn<QString>("goesTo");  // the place, or the path
    const auto row = [](const char *name, const char *link,
                        LinkTarget::Kind kind, const char *goesTo = "") {
      QTest::newRow(name) << QString::fromUtf8(link) << static_cast<int>(kind)
                          << QString::fromUtf8(goesTo);
    };
    using Kind = LinkTarget::Kind;
    row("https", "https://example.com/a", Kind::Outside);
    row("http", "http://example.com", Kind::Outside);
    row("mail", "mailto:someone@example.com", Kind::Outside);
    row("another program's", "vscode://file/tmp/a.md", Kind::Outside);
    row("mdv's own", "mdv:toggle-properties", Kind::Internal);
    row("a place on this page", "#install", Kind::Place, "install");
    row("a place, in other letters", "#%C3%A9t%C3%A9", Kind::Place,
        "\xC3\xA9t\xC3\xA9");
    row("a file beside this one", "notes.md", Kind::File,
        "/docs/guide/notes.md");
    row("a file in a folder", "more/notes.md", Kind::File,
        "/docs/guide/more/notes.md");
    row("a file a folder up", "../notes.md", Kind::File, "/docs/notes.md");
    row("a file with dots to work out", "./a/../notes.md", Kind::File,
        "/docs/guide/notes.md");
    row("a file by its whole path", "/etc/notes.md", Kind::File,
        "/etc/notes.md");
    row("a file as a file: address", "file:///etc/notes.md", Kind::File,
        "/etc/notes.md");
    row("a file with a space", "my%20notes.md", Kind::File,
        "/docs/guide/my notes.md");
    // The file is opened; the place in it is not gone to.
    row("a file and a place in it", "notes.md#part", Kind::File,
        "/docs/guide/notes.md");
    row("nothing", "", Kind::None);
  }
  void aLinkIsOneOfFiveKinds() {
    QFETCH(QString, link);
    QFETCH(int, kind);
    QFETCH(QString, goesTo);
    const LinkTarget target =
        mdv::linkTarget(QUrl(link), QStringLiteral("/docs/guide/page.md"));
    QCOMPARE(static_cast<int>(target.kind), kind);
    if(target.kind == LinkTarget::Kind::Place) QCOMPARE(target.place, goesTo);
    if(target.kind == LinkTarget::Kind::File) QCOMPARE(target.path, goesTo);
    if(target.kind == LinkTarget::Kind::Outside)
      QCOMPARE(target.url, QUrl(link));
  }

  // --- The host, as a reader can check it --------------------------------

  void aHostIsShownInItsLettersOnlyWhenThatFoolsNobody_data() {
    QTest::addColumn<QString>("host");
    QTest::addColumn<QString>("shown");
    const auto row = [](const char *name, const char *host, const char *shown) {
      QTest::newRow(name) << QString::fromUtf8(host)
                          << QString::fromUtf8(shown);
    };
    row("plain", "example.com", "example.com");
    row("capitals", "Example.COM", "example.com");
    row("a number", "192.168.1.10", "192.168.1.10");
    // One script in a name: itself.
    row("an accent",
        "b\xC3\xBC"
        "cher.de",
        "b\xC3\xBC"
        "cher.de");
    row("an accent, under .com",
        "b\xC3\xBC"
        "cher.com",
        "b\xC3\xBC"
        "cher.com");
    row("an accent, written encoded", "xn--bcher-kva.de",
        "b\xC3\xBC"
        "cher.de");
    row("Japanese", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E.jp",
        "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E.jp");
    // Kanji and kana together are how Japanese is written.
    row("Japanese, two scripts",
        "\xE6\x97\xA5\xE6\x9C\xAC\xE3\x81\xAE\xE3\x82\xB5\xE3\x82\xA4\xE3\x83"
        "\x88.jp",
        "\xE6\x97\xA5\xE6\x9C\xAC\xE3\x81\xAE\xE3\x82\xB5\xE3\x82\xA4\xE3\x83"
        "\x88.jp");
    row("Korean", "\xED\x95\x9C\xEA\xB5\xAD.kr", "\xED\x95\x9C\xEA\xB5\xAD.kr");
    row("Arabic", "\xD9\x85\xD9\x88\xD9\x82\xD8\xB9.com",
        "\xD9\x85\xD9\x88\xD9\x82\xD8\xB9.com");
    // Russian under a Russian ending, in either alphabet.
    row("Russian, .\xD1\x80\xD1\x84",
        "\xD0\xBF\xD1\x80\xD0\xB8\xD0\xBC\xD0\xB5\xD1\x80.\xD1\x80\xD1\x84",
        "\xD0\xBF\xD1\x80\xD0\xB8\xD0\xBC\xD0\xB5\xD1\x80.\xD1\x80\xD1\x84");
    row("Russian, .ru", "\xD0\xBF\xD1\x80\xD0\xB8\xD0\xBC\xD0\xB5\xD1\x80.ru",
        "\xD0\xBF\xD1\x80\xD0\xB8\xD0\xBC\xD0\xB5\xD1\x80.ru");
    row("Greek, .gr", "\xCE\xB5\xCE\xBB\xCE\xBB\xCE\xAC\xCE\xB4\xCE\xB1.gr",
        "\xCE\xB5\xCE\xBB\xCE\xBB\xCE\xAC\xCE\xB4\xCE\xB1.gr");
    // One Cyrillic letter among Latin ones: "paypal" it is not.
    row("one borrowed letter", "p\xD0\xB0ypal.com", "xn--pypal-4ve.com");
    row("one borrowed letter, written encoded", "xn--pypal-4ve.com",
        "xn--pypal-4ve.com");
    // Every letter Cyrillic, spelling what reads as "apple", under .com.
    row("a whole borrowed word", "\xD0\xB0\xD1\x80\xD1\x80\xD3\x8F\xD0\xB5.com",
        "xn--80ak6aa92e.com");
    row("Greek under .com",
        "\xCE\xB5\xCE\xBB\xCE\xBB\xCE\xAC\xCE\xB4\xCE\xB1.com",
        "xn--hxakic4aa.com");
    // One part of the name is enough for all of it to be shown encoded.
    row("a borrowed letter in one part", "login.p\xD0\xB0ypal.com",
        "login.xn--pypal-4ve.com");
    row("no name", "", "");
  }
  void aHostIsShownInItsLettersOnlyWhenThatFoolsNobody() {
    QFETCH(QString, host);
    QFETCH(QString, shown);
    QCOMPARE(mdv::shownHost(host), shown);
  }

  // --- The address in full -----------------------------------------------

  void anAddressIsShownForReading_data() {
    QTest::addColumn<QString>("link");
    QTest::addColumn<QString>("shown");
    const auto row = [](const char *name, const char *link, const char *shown) {
      QTest::newRow(name) << QString::fromUtf8(link)
                          << QString::fromUtf8(shown);
    };
    row("plain", "https://example.com/a/b.html",
        "https://example.com/a/b.html");
    row("no path", "https://example.com", "https://example.com");
    row("a port", "http://localhost:8080/x", "http://localhost:8080/x");
    row("a query and a place", "https://example.com/a?b=1&c=2#d",
        "https://example.com/a?b=1&c=2#d");
    // What is before the "@" is not where it goes, and is left out.
    row("a name before the host", "https://example.com@elsewhere.example/a",
        "https://elsewhere.example/a");
    row("a name and password", "https://user:secret@example.com/a",
        "https://example.com/a");
    row("a borrowed letter", "https://p\xD0\xB0ypal.com/login",
        "https://xn--pypal-4ve.com/login");
    row("letters in the path", "https://example.com/caf%C3%A9",
        "https://example.com/caf\xC3\xA9");
    // A character that turns the text after it around stays encoded.
    row("a right-to-left override", "https://example.com/a%E2%80%AEgpj.exe",
        "https://example.com/a%E2%80%AEgpj.exe");
    row("a space of no width", "https://example.com/a%E2%80%8Bb",
        "https://example.com/a%E2%80%8Bb");
    row("mail", "mailto:someone@example.com", "mailto:someone@example.com");
  }
  void anAddressIsShownForReading() {
    QFETCH(QString, link);
    QFETCH(QString, shown);
    QCOMPARE(mdv::shownAddress(QUrl(link)), shown);
  }

  // --- The address, in less room -----------------------------------------

  void anAddressTooLongKeepsItsHostAndItsLastName() {
    const QFontMetrics font(QGuiApplication::font());
    const QUrl url(QStringLiteral(
        "https://docs.example.com/guides/linux/fedora/install-signal.html"));
    const QString host = QStringLiteral("https://docs.example.com");
    const QString dots = QStringLiteral("\u2026");
    const auto in = [&](const QString &text, int extra = 0) {
      return mdv::elidedAddress(url, font,
                                font.horizontalAdvance(text) + extra);
    };
    const QString whole = url.toString();
    QCOMPARE(in(whole), whole);
    // Folders go from the front of the path, whole.
    const QString two =
        host + u("/") + dots + u("/linux/fedora/install-signal.html");
    QCOMPARE(in(two), two);
    const QString one = host + u("/") + dots + u("/fedora/install-signal.html");
    QCOMPARE(in(two, -1), one);
    const QString none = host + u("/") + dots + u("/install-signal.html");
    QCOMPARE(in(one, -1), none);
    QCOMPARE(in(none), none);
    // Then the last name loses its middle, and the host nothing.
    const QString less = in(none, -1);
    QVERIFY2(less.startsWith(host + u("/") + dots + u("/")), qPrintable(less));
    QVERIFY2(less.endsWith(QLatin1String("html")), qPrintable(less));
    QVERIFY(font.horizontalAdvance(less) < font.horizontalAdvance(none));
    // With no room at all, the host is still whole.
    QCOMPARE(in(QStringLiteral("https")), host + u("/") + dots);
    QCOMPARE(mdv::elidedAddress(url, font, 0), host + u("/") + dots);
  }

  void aQueryStaysWithTheLastName() {
    const QFontMetrics font(QGuiApplication::font());
    const QUrl url(QStringLiteral("https://example.com/a/b/page.html?x=1#top"));
    const QString shorter =
        QStringLiteral("https://example.com/\u2026/page.html?x=1#top");
    QCOMPARE(mdv::elidedAddress(url, font, font.horizontalAdvance(shorter)),
             shorter);
    // A path that ends in a folder keeps its last slash.
    const QUrl folder(QStringLiteral("https://example.com/a/b/c/"));
    const QString shortFolder = QStringLiteral("https://example.com/\u2026/c/");
    QCOMPARE(
        mdv::elidedAddress(folder, font, font.horizontalAdvance(shortFolder)),
        shortFolder);
  }

  // A long host is the whole of the trick in "paypal.com.account.example":
  // it is never the part that goes.
  void aLongHostIsNeverCut() {
    const QFontMetrics font(QGuiApplication::font());
    const QString host = QStringLiteral(
        "https://paypal.com.security.check.account.verify.example");
    const QUrl url(host + QStringLiteral("/signin/index.html"));
    const QString least = mdv::elidedAddress(url, font, 40);
    QVERIFY2(least.startsWith(host), qPrintable(least));
  }

  void anAddressWithNoHostLosesItsMiddle() {
    const QFontMetrics font(QGuiApplication::font());
    const QUrl url(QStringLiteral(
        "mailto:someone.with.a.long.name@a-long-host.example.com"));
    const QString whole = url.toString();
    QCOMPARE(mdv::elidedAddress(url, font, font.horizontalAdvance(whole)),
             whole);
    const QString less =
        mdv::elidedAddress(url, font, font.horizontalAdvance(whole) / 2);
    QVERIFY2(less.startsWith(QLatin1String("mailto:")) &&
                 less.endsWith(QLatin1String(".com")) &&
                 less.contains(QStringLiteral("\u2026")),
             qPrintable(less));
  }
};

MDV_TEST_MAIN(TestLinkTarget)
#include "tst_linktarget.moc"
