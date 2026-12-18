// Following lines of text through an edit (src/LineMap.*).

#include <QElapsedTimer>

#include "LineMap.h"
#include "TestSupport.h"

using mdv::LineMap;

class TestLineMap : public QObject {
  Q_OBJECT

private slots:
  // `|` marks the place to follow, and where it should end up. With no mark in
  // `after`, its line is gone.
  void followsAPlace_data() {
    QTest::addColumn<QString>("before");
    QTest::addColumn<QString>("after");
    const auto row = [](const char *name, const char *before,
                        const char *after) {
      QTest::newRow(name) << QString::fromLatin1(before)
                          << QString::fromLatin1(after);
    };
    row("unchanged", "a\nb|b\nc", "a\nb|b\nc");
    row("added above", "a\nb|b\nc", "x\na\nb|b\nc");
    row("added below", "a\nb|b\nc", "a\nb|b\nc\nx");
    row("edits on both sides", "a\nb\nc|c\nd\ne", "x\nb\nc|c\nd\ny");
    row("removed above", "a\nb\nc|c\nd", "c|c\nd");
    row("line removed", "a\nb|b\nc", "a\nc");
    row("everything removed", "a\nb|b\nc", "");
    row("reworded after the place", "a\none two| three four\nc",
        "a\none two| three five\nc");
    row("reworded before the place", "a\none two three| four\nc",
        "x\na\none 2 three| four\nc");
    row("repeated lines", "x\n-\ny\n-|\nz\n-", "new\nx\n-\ny\n-|\nz\n-");
    row("at the very end", "a\nb|", "x\na\nb|");
    row("in an empty line", "a\n|\nb", "x\na\n|\nb");
  }

  void followsAPlace() {
    QFETCH(QString, before);
    QFETCH(QString, after);
    const int from = static_cast<int>(before.indexOf(u'|'));
    const int to = static_cast<int>(after.indexOf(u'|'));
    const auto found =
        LineMap(before.remove(u'|'), after.remove(u'|')).find(from);
    QCOMPARE(found.value_or(-1), to);
  }

  void aLostPlaceIsWhereItsLineWasTakenOut() {
    const LineMap map(QStringLiteral("a\nb\nc\nd"), QStringLiteral("x\na\nd"));
    QVERIFY(!map.find(4));
    QCOMPARE(map.nearest(4), 4);
    QCOMPARE(LineMap(QStringLiteral("a\nb"), QString()).nearest(2), 0);
  }

  // A book-length file, changed throughout and cut up, stays quick.
  void longTextsAreQuick() {
    QString before;
    QString after;
    for(int i = 0; i < 50000; ++i) {
      const QString line = QStringLiteral("line %1 of a long book\n").arg(i);
      before += line;
      if(i % 7 == 0) after += QStringLiteral("something new\n");
      if(i % 11 != 0) after += line;
    }
    QElapsedTimer timer;
    timer.start();
    const LineMap map(before, after);
    const QString line = QStringLiteral("line 40000 of");
    QCOMPARE(map.find(int(before.indexOf(line))).value_or(-1),
             int(after.indexOf(line)));
    QVERIFY2(timer.elapsed() < 5000,
             qPrintable(QString::number(timer.elapsed())));
  }
};

MDV_TEST_MAIN(TestLineMap)
#include "tst_linemap.moc"
