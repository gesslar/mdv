// The emoji font mdv ships (src/EmojiFont.*, resources/fonts/twemoji.ttf): that
// emoji come from it, whole and at full size, and that text does not. Not built
// on macOS, which keeps the system's emoji.

#include <QFont>
#include <QFontDatabase>
#include <QGlyphRun>
#include <QImage>
#include <QPainter>
#include <QRawFont>
#include <QTextLayout>

#include "EmojiFont.h"
#include "TestSupport.h"

using namespace mdvtest;

namespace {

QList<QGlyphRun> shape(const QString &text, const QFont &font) {
  QTextLayout layout(text, font);
  layout.beginLayout();
  layout.createLine().setLineWidth(10000);
  layout.endLayout();
  return layout.glyphRuns();
}

// Width of what is actually painted, in logical pixels.
qreal paintedWidth(const QString &text, const QFont &font, qreal scale) {
  QImage image(QSize(200, 100) * scale, QImage::Format_ARGB32_Premultiplied);
  image.setDevicePixelRatio(scale);
  image.fill(Qt::transparent);
  QPainter painter(&image);
  painter.setFont(font);
  painter.drawText(QPointF(20, 70), text);
  painter.end();
  int left = image.width();
  int right = -1;
  for(int y = 0; y < image.height(); ++y)
    for(int x = 0; x < image.width(); ++x)
      if(qAlpha(image.pixel(x, y)) > 20) {
        left = qMin(left, x);
        right = qMax(right, x);
      }
  return right < 0 ? 0 : (right - left + 1) / scale;
}

}  // namespace

class TestEmoji : public QObject {
  Q_OBJECT

private slots:
  void initTestCase() { EmojiFont::install(); }

  void theFontLoads() {
    QCOMPARE(EmojiFont::family(), QStringLiteral("Twemoji mdv"));
    QCOMPARE(QFontDatabase::applicationEmojiFontFamilies(),
             QStringList{EmojiFont::family()});
  }

  // Each of these is one picture, however many characters spell it.
  void emojiAreWholeAndFullSize_data() {
    QTest::addColumn<QString>("emoji");
    const auto row = [](const char *name, const char *emoji) {
      QTest::newRow(name) << QString::fromUtf8(emoji);
    };
    row("face", "😀");
    row("flag", "🇨🇦");
    row("flag joined with the emoji mark", "🏳️‍🌈");
    row("symbol with the emoji mark", "⚠️");
    row("joined, mark in the middle", "❤️‍🔥");
    row("family", "👨‍👩‍👧");
    row("skin tone", "👍🏽");
    row("keycap", "1️⃣");
    row("Emoji 16", "🫩");
  }

  void emojiAreWholeAndFullSize() {
    QFETCH(QString, emoji);
    for(const auto which :
        {QFontDatabase::GeneralFont, QFontDatabase::FixedFont}) {
      QFont font = QFontDatabase::systemFont(which);
      font.setPixelSize(40);
      const QList<QGlyphRun> runs = shape(emoji, font);
      QCOMPARE(runs.size(), 1);
      QCOMPARE(runs[0].rawFont().familyName(), EmojiFont::family());
      QCOMPARE(runs[0].glyphIndexes().size(), 1);
      QVERIFY(runs[0].glyphIndexes().at(0) != 0);
      // Qt drew flags smaller the higher the display's scale.
      const qreal width = paintedWidth(emoji, font, 1.0);
      QVERIFY(width > 20);
      QVERIFY(qAbs(paintedWidth(emoji, font, 1.7) - width) <= 2);
      QVERIFY(qAbs(paintedWidth(emoji, font, 2.0) - width) <= 2);
    }
  }

  // The font has glyphs for these as parts of emoji (keycaps, for one).
  void textIsNotTakenFromIt() {
    const QFont font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    const QString text = QString::fromUtf8("0123456789 #1 * © ® and text");
    const QList<QGlyphRun> runs = shape(text, font);
    QVERIFY(!runs.isEmpty());
    for(const QGlyphRun &run : runs)
      QVERIFY(run.rawFont().familyName() != EmojiFont::family());
  }
};

MDV_TEST_MAIN(TestEmoji)
#include "tst_emoji.moc"
