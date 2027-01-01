// Where a link goes, and how its address is shown before it is followed
// (issue #213).

#include <QFileInfo>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QTest>
#include <QUrl>

#include "FilePath.h"
#include "LinkTarget.h"
#include "TestSupport.h"

using mdv::LinkTarget;

class TestLinkTarget : public QObject {
  Q_OBJECT

  static QString u(const char *utf8) { return QString::fromUtf8(utf8); }

  // <path>, which is under "/docs", as it is on this system. On Windows the
  // folder of "/docs/guide/page.md" is on the drive the test runs from,
  // "C:/docs/guide", and so is a file beside it; a path that says where it
  // starts, "/etc/notes.md", is left as it is written.
  static QString onThisDrive(const QString &path) {
    if(!path.startsWith(QLatin1String("/docs"))) return path;
    const QString docs =
        QFileInfo(QStringLiteral("/docs/guide/page.md")).absolutePath();
    return docs.left(docs.size() - QStringLiteral("/docs/guide").size()) + path;
  }

private slots:
  // A share is on another machine however its two slashes are written, and
  // however they are spelled: mdv does not so much as ask after such a file,
  // which would sign the reader in to whoever's machine it is.
  void aShareIsAnotherMachineHoweverItsSlashesLean_data() {
    QTest::addColumn<QString>("source");
    QTest::addColumn<bool>("another");
    const auto row = [](const char *source, bool another) {
      QTest::newRow(source) << QString::fromLatin1(source) << another;
    };
    row("//server/share/pic.png", true);
    row("\\\\server\\share\\pic.png", true);
    row("/\\server/share/pic.png", true);
    row("\\/server/share/pic.png", true);
    row("/%5Cserver/share/pic.png", true);
    row("%5C/server/share/pic.png", true);
    row("%5C%5Cserver/share/pic.png", true);
    row("file://server/share/pic.png", true);
    row("file:////server/share/pic.png", true);
    row("file:///%5Cserver/share/pic.png", true);
    row("pics/pic.png", false);
    row("/home/reader/pic.png", false);
    row("file:///home/reader/pic.png", false);
  }
  void aShareIsAnotherMachineHoweverItsSlashesLean() {
    QFETCH(QString, source);
    QFETCH(bool, another);
    QCOMPARE(mdv::namesAnotherMachine(source), another);
  }

  // And a link to one says so, whichever way its slashes lean.
  void aLinkToAShareWithMixedSlashesKnowsItsMachine() {
    for(const char *link : {"/%5Cserver/share/a.md", "%5C/server/share/a.md",
                            "%5C%5Cserver%5Cshare%5Ca.md"}) {
      const LinkTarget target = mdv::linkTarget(
          QUrl(QString::fromLatin1(link)), QStringLiteral("/docs/page.md"));
      QCOMPARE(target.kind, LinkTarget::Kind::File);
      QCOMPARE(target.path, QStringLiteral("//server/share/a.md"));
      QCOMPARE(target.machine, QStringLiteral("server"));
    }
  }

  // A numbered address of the long kind keeps its brackets, without which
  // its port is one more of its colons.
  void aNumberedAddressKeepsItsBrackets() {
    QCOMPARE(
        mdv::shownAddress(QUrl(QStringLiteral("https://[::1]:8080/guide"))),
        QStringLiteral("https://[::1]:8080/guide"));
    QCOMPARE(mdv::shownAddress(QUrl(QStringLiteral("http://[2001:db8::2]/"))),
             QStringLiteral("http://[2001:db8::2]/"));
    QCOMPARE(mdv::shownAddress(QUrl(QStringLiteral("http://192.0.2.7:81/a"))),
             QStringLiteral("http://192.0.2.7:81/a"));
  }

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
    if(target.kind == LinkTarget::Kind::File)
      QCOMPARE(target.path, onThisDrive(goesTo));
    if(target.kind == LinkTarget::Kind::Outside)
      QCOMPARE(target.url, QUrl(link));
  }

  // --- A file on another machine -----------------------------------------

  // However it is written, it is the path "//server/share/…", and the link
  // knows the machine. Reading it means calling on that machine.
  void aFileOnAShareKnowsItsMachine_data() {
    QTest::addColumn<QString>("link");
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("machine");
    const auto row = [](const char *name, const char *link, const char *path,
                        const char *machine) {
      QTest::newRow(name) << QString::fromUtf8(link) << QString::fromUtf8(path)
                          << QString::fromUtf8(machine);
    };
    row("two slashes", "//server/share/notes.md", "//server/share/notes.md",
        "server");
    row("a file: address with a host", "file://server/share/notes.md",
        "//server/share/notes.md", "server");
    row("a file: address with four slashes", "file:////server/share/notes.md",
        "//server/share/notes.md", "server");
    row("backslashes, as Markdown hands them on",
        "%5C%5Cserver%5Cshare%5Cnotes.md", "//server/share/notes.md", "server");
    row("backslashes", "\\\\server\\share\\notes.md", "//server/share/notes.md",
        "server");
    row("dots to work out", "//server/share/a/../notes.md",
        "//server/share/notes.md", "server");
    row("a place in it", "//server/share/notes.md#part",
        "//server/share/notes.md", "server");
    // On this machine.
    row("three slashes", "file:///etc/notes.md", "/etc/notes.md", "");
    row("localhost", "file://localhost/etc/notes.md", "/etc/notes.md", "");
    row("beside the document", "notes.md", "/docs/guide/notes.md", "");
  }
  void aFileOnAShareKnowsItsMachine() {
    QFETCH(QString, link);
    QFETCH(QString, path);
    QFETCH(QString, machine);
    const LinkTarget target =
        mdv::linkTarget(QUrl(link), QStringLiteral("/docs/guide/page.md"));
    QCOMPARE(target.kind, LinkTarget::Kind::File);
    QCOMPARE(target.path, machine.isEmpty() ? onThisDrive(path) : path);
    QCOMPARE(target.machine, machine);
  }

  // A link to a file may name a place in it, as one to this page does.
  void aLinkToAFileKeepsThePlaceItNames() {
    const QString page = QStringLiteral("/docs/guide/page.md");
    const LinkTarget there =
        mdv::linkTarget(QUrl(QStringLiteral("notes.md#next-steps")), page);
    QCOMPARE(there.kind, LinkTarget::Kind::File);
    QCOMPARE(there.path, onThisDrive(QStringLiteral("/docs/guide/notes.md")));
    QCOMPARE(there.place, QStringLiteral("next-steps"));
    const LinkTarget top =
        mdv::linkTarget(QUrl(QStringLiteral("notes.md")), page);
    QCOMPARE(top.place, QString());
    // Written with its letters encoded, it is the name they spell.
    const LinkTarget spelled =
        mdv::linkTarget(QUrl(QStringLiteral("notes.md#caf%C3%A9")), page);
    QCOMPARE(spelled.place, QString::fromUtf8("caf\xc3\xa9"));
  }

  // On the command line a file may be followed by "#" and a place in it. A
  // file's own name may have a "#" in it too, so the disk decides which.
  void aFileNamedFromOutsideMayEndInAPlace() {
    const QString dir = mdvtest::sandbox().path() + QStringLiteral("/places");
    const QString plain =
        mdvtest::writeFile(dir, QStringLiteral("notes.md"), "# a\n");
    const QString hashed =
        mdvtest::writeFile(dir, QStringLiteral("issue#12.md"), "# b\n");
    const auto told = [](const QString &argument) {
      const mdv::FileAndPlace file = mdv::fileAndPlace(argument);
      return QStringList{file.path, file.place};
    };
    QCOMPARE(told(plain), (QStringList{plain, QString()}));
    QCOMPARE(told(plain + QStringLiteral("#intro")),
             (QStringList{plain, QStringLiteral("intro")}));
    // A file with a "#" in its name is that file, with or without a place.
    QCOMPARE(told(hashed), (QStringList{hashed, QString()}));
    QCOMPARE(told(hashed + QStringLiteral("#intro")),
             (QStringList{hashed, QStringLiteral("intro")}));
    // The place is what follows the file, up to the next "#".
    QCOMPARE(told(plain + QStringLiteral("#intro#more")),
             (QStringList{plain, QStringLiteral("intro")}));
    QCOMPARE(told(hashed + QStringLiteral("#intro#more")),
             (QStringList{hashed, QStringLiteral("intro")}));
    // Nothing after the "#" is no place.
    QCOMPARE(told(plain + QStringLiteral("#")),
             (QStringList{plain, QString()}));
    // A folder is not a file to open at a place.
    QCOMPARE(told(dir + QStringLiteral("#intro")),
             (QStringList{dir + QStringLiteral("#intro"), QString()}));
    // With no file to be found it is all path, for opening it to report.
    const QString missing = dir + QStringLiteral("/gone.md#intro");
    QCOMPARE(told(missing), (QStringList{missing, QString()}));
    // mdv's own pages are files to it as well.
    QCOMPARE(told(QStringLiteral(":/help/help.md#keyboard-shortcuts")),
             (QStringList{QStringLiteral(":/help/help.md"),
                          QStringLiteral("keyboard-shortcuts")}));
  }

  // A document that is itself on a share: the files beside it are there too.
  void aLinkBesideADocumentOnAShareIsOnThatShare() {
    const QString page = QStringLiteral("//server/share/docs/page.md");
    const LinkTarget beside =
        mdv::linkTarget(QUrl(QStringLiteral("notes.md")), page);
    QCOMPARE(beside.path, QStringLiteral("//server/share/docs/notes.md"));
    QCOMPARE(beside.machine, QStringLiteral("server"));
    const LinkTarget up =
        mdv::linkTarget(QUrl(QStringLiteral("../notes.md")), page);
    QCOMPARE(up.path, QStringLiteral("//server/share/notes.md"));
    const LinkTarget other = mdv::linkTarget(
        QUrl(QStringLiteral("//elsewhere/share/notes.md")), page);
    QCOMPARE(other.machine, QStringLiteral("elsewhere"));
  }

  void aPathSaysWhichMachineAndWhereItStarts() {
    QCOMPARE(mdv::machineOf(QStringLiteral("//server/share/a.md")),
             QStringLiteral("server"));
    QCOMPARE(mdv::machineOf(QStringLiteral("\\\\server\\share\\a.md")),
             QStringLiteral("server"));
    QCOMPARE(mdv::machineOf(QStringLiteral("/home/reader/a.md")), QString());
    // Windows reads two slashes of different kinds as a share's as well.
    QCOMPARE(mdv::machineOf(QStringLiteral("/\\server/share/a.md")),
             QStringLiteral("server"));
    QCOMPARE(mdv::machineOf(QStringLiteral("\\/server/share/a.md")),
             QStringLiteral("server"));
    QCOMPARE(mdv::machineOf(QStringLiteral("C:/Users/reader/a.md")), QString());
    QCOMPARE(mdv::rootOf(QStringLiteral("//server/share/a/b.md")),
             QStringLiteral("//server/share"));
    QCOMPARE(mdv::rootOf(QStringLiteral("\\\\server\\share\\a\\b.md")),
             QStringLiteral("\\\\server\\share"));
    QCOMPARE(mdv::rootOf(QStringLiteral("//server/share")),
             QStringLiteral("//server/share"));
    QCOMPARE(mdv::rootOf(QStringLiteral("C:/a/b.md")), QStringLiteral("C:"));
    QCOMPARE(mdv::rootOf(QStringLiteral("/a/b.md")), QString());
  }

  // Shortened for a tooltip, a path on another machine keeps the machine and
  // the share, as an address keeps its host.
  void aSharePathTooLongKeepsItsMachine() {
    const QFontMetrics font(QGuiApplication::font());
    const QString dots = QStringLiteral("\u2026");
    const QString path =
        QStringLiteral("\\\\fileserver\\team\\docs\\guides\\notes.md");
    const auto in = [&](const QString &text, int extra = 0) {
      return mdv::elidedPath(path, font, font.horizontalAdvance(text) + extra,
                             mdv::Keep::ShareAndName);
    };
    QCOMPARE(in(path), path);
    const QString one = QStringLiteral("\\\\fileserver\\team\\") + dots +
                        QStringLiteral("\\guides\\notes.md");
    QCOMPARE(in(one), one);
    const QString none = QStringLiteral("\\\\fileserver\\team\\") + dots +
                         QStringLiteral("\\notes.md");
    QCOMPARE(in(one, -1), none);
    // With no room, the machine and share are whole all the same.
    const QString least =
        mdv::elidedPath(path, font, 10, mdv::Keep::ShareAndName);
    QVERIFY2(least.startsWith(QStringLiteral("\\\\fileserver\\team\\")),
             qPrintable(least));
    // The status bar's way gives them up for the file's name.
    QCOMPARE(mdv::elidedPath(path, font, font.horizontalAdvance(one)),
             dots + QStringLiteral("\\team\\docs\\guides\\notes.md"));
    // A path on this machine is shortened the same either way.
    const QString local = QStringLiteral("/home/reader/Documents/notes.md");
    QCOMPARE(mdv::elidedPath(local, font, font.horizontalAdvance(local) - 1,
                             mdv::Keep::ShareAndName),
             mdv::elidedPath(local, font, font.horizontalAdvance(local) - 1));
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
