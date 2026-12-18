// The counts shown in the status bar (issue #209): words, characters as a
// reader sees them, and code points where those differ.

#include <QElapsedTimer>
#include <QtTest>

#include "TestSupport.h"
#include "TextCount.h"

using mdv::countText;
using mdv::TextCount;

class TestTextCount : public QObject {
  Q_OBJECT

private slots:
  void counts_data() {
    QTest::addColumn<QString>("text");
    QTest::addColumn<int>("words");
    QTest::addColumn<int>("characters");
    QTest::addColumn<int>("codePoints");
    const auto row = [](const char *name, const QString &text, int words,
                        int characters, int codePoints) {
      QTest::newRow(name) << text << words << characters << codePoints;
    };
    const auto u = [](const char *utf8) {
      return QString::fromUtf8(utf8);
    };

    row("nothing", QString(), 0, 0, 0);
    row("only spaces", u("   "), 0, 3, 3);
    row("one word", u("hello"), 1, 5, 5);
    row("two words", u("hello world"), 2, 11, 11);
    row("ten characters", u("abcdefghij"), 1, 10, 10);
    row("spaces count, at the ends too", u(" a b "), 2, 5, 5);
    // Punctuation is characters and no words.
    row("punctuation", u("Hello, world!"), 2, 13, 13);
    row("only punctuation", u("... --- !!!"), 0, 11, 11);
    row("an apostrophe is in its word", u("don't stop"), 2, 10, 10);
    row("a hyphen is between words", u("well-known"), 2, 10, 10);
    row("numbers", u("3.14 and 1,000"), 3, 14, 14);
    row("an address", u("see https://example.com/a now"), 6, 29, 29);
    // Lines: the breaks between them count for nothing.
    row("two lines", u("one\ntwo"), 2, 6, 6);
    row("Windows line ends", u("one\r\ntwo\r\n"), 2, 6, 6);
    row("Qt's paragraph separator", u("one\xE2\x80\xA9two"), 2, 6, 6);
    row("Qt's line separator", u("one\xE2\x80\xA8two"), 2, 6, 6);
    row("a tab is a character", u("a\tb"), 2, 3, 3);
    row("a picture's mark is not", u("a\xEF\xBF\xBC b"), 2, 3, 3);
    // One character, several code points.
    row("the Canadian flag", u("\xF0\x9F\x87\xA8\xF0\x9F\x87\xA6"), 0, 1, 2);
    row("an emoji", u("\xF0\x9F\x8E\x89"), 0, 1, 1);
    row("an emoji with a skin tone", u("\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD"), 0,
        1, 2);
    row("a family joined up",
        u("\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F"
          "\x91\xA7"),
        0, 1, 5);
    row("e with an accent, as one code point", u("caf\xC3\xA9"), 1, 4, 4);
    row("e with an accent, as two", u("cafe\xCC\x81"), 1, 4, 5);
    row("two flags and a word",
        u("\xF0\x9F\x87\xA8\xF0\x9F\x87\xA6 eh \xF0\x9F\x87\xAB\xF0\x9F\x87"
          "\xB7"),
        1, 6, 8);
    // No spaces between the words.
    row("Chinese", u("\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C"), 4, 4,
        4);
    row("Japanese with kana",
        u("\xE3\x81\x93\xE3\x82\x93\xE3\x81\xAB\xE3\x81\xA1\xE3\x81\xAF"), 5, 5,
        5);
    row("Chinese and English", u("mdv \xE5\xBE\x88\xE5\xA5\xBD"), 3, 6, 6);
    row("katakana", u("\xE3\x82\xB3\xE3\x83\xBC\xE3\x83\x89"), 3, 3, 3);
    row("Chinese with its punctuation",
        u("\xE4\xBD\xA0\xE5\xA5\xBD\xEF\xBC\x8C\xE4\xB8\x96\xE7\x95\x8C\xE3\x80"
          "\x82"),
        4, 6, 6);
    row("Korean, which has spaces",
        u("\xEC\x95\x88\xEB\x85\x95 \xEC\x84\xB8\xEA\xB3\x84"), 2, 5, 5);
    // Other scripts with spaces.
    row("Cyrillic",
        u("\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xD0\xBC\xD0\xB8"
          "\xD1\x80"),
        2, 10, 10);
    row("Arabic",
        u("\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xD8\xA8\xD9\x83"), 2, 8,
        8);
  }
  void counts() {
    QFETCH(QString, text);
    QFETCH(int, words);
    QFETCH(int, characters);
    QFETCH(int, codePoints);
    const TextCount got = countText(text);
    QCOMPARE(got.words, words);
    QCOMPARE(got.characters, characters);
    QCOMPARE(got.codePoints, codePoints);
  }

  // Half of a pair on its own, or a NUL, is counted and not tripped over.
  void brokenTextIsStillCounted() {
    QString half = QStringLiteral("a");
    half.append(QChar(0xD83C));  // a high surrogate with nothing after it
    half.append(u'b');
    QCOMPARE(countText(half).codePoints, 3);
    QString low(QChar(0xDF89));  // a low one with nothing before it
    QCOMPARE(countText(low).codePoints, 1);
    QString nul = QStringLiteral("a");
    nul.append(QChar(0));
    nul.append(u'b');
    QCOMPARE(countText(nul).characters, 3);
  }

  // A long document is counted in well under the blink of an eye.
  void aLongTextIsCountedQuickly() {
    QString text;
    for(int i = 0; i < 200000; ++i) text += QStringLiteral("word%1 ").arg(i);
    QElapsedTimer timer;
    timer.start();
    const TextCount got = countText(text);
    QCOMPARE(got.words, 200000);
    QVERIFY2(timer.elapsed() < 2000,
             qPrintable(QString::number(timer.elapsed())));
  }
};

MDV_TEST_MAIN(TestTextCount)
#include "tst_textcount.moc"
