#include "Watermark.h"

#include <algorithm>
#include <array>

#include <QAction>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QKeySequence>
#include <QPainter>
#include <QPalette>
#include <QPixmap>

namespace {

// The logo in one colour, filled with `ink`, at `size` logical pixels.
QPixmap logoPixmap(int size, qreal dpr, const QColor &ink) {
  static const QImage shape(QStringLiteral(":/icons/mdv-watermark.png"));
  const int pixels = qRound(size * dpr);
  QPixmap logo = QPixmap::fromImage(shape.scaled(
      pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation));
  QPainter p(&logo);
  p.setCompositionMode(QPainter::CompositionMode_SourceIn);
  p.fillRect(logo.rect(), ink);
  p.end();
  logo.setDevicePixelRatio(dpr);
  return logo;
}

QColor faded(QColor c, float alpha) {
  c.setAlphaF(alpha);
  return c;
}

#ifdef Q_OS_MACOS
constexpr bool kPlusBetweenKeys = false;  // ⌘ O
#else
constexpr bool kPlusBetweenKeys = true;  // Ctrl + O
#endif

}  // namespace

Watermark::Watermark(QWidget *parent) : QWidget(parent) {
  setAttribute(Qt::WA_TransparentForMouseEvents);
}

void Watermark::setHints(const QList<Hint> &hints) {
  for(const Hint &hint : std::as_const(m_hints))
    if(hint.action) hint.action->disconnect(this);
  m_hints = hints;
  for(const Hint &hint : std::as_const(m_hints))
    if(hint.action)
      connect(hint.action, &QAction::changed, this, &Watermark::refresh);
  refresh();
}

QStringList Watermark::keyCaps(const QKeySequence &shortcut) {
  if(shortcut.isEmpty()) return {};
  const QKeyCombination keys = shortcut[0];
  QStringList caps;
#ifdef Q_OS_MACOS
  constexpr std::array kOrder = {Qt::MetaModifier, Qt::AltModifier,
                                 Qt::ShiftModifier, Qt::ControlModifier};
#else
  constexpr std::array kOrder = {Qt::MetaModifier, Qt::ControlModifier,
                                 Qt::AltModifier, Qt::ShiftModifier};
#endif
  for(const Qt::KeyboardModifier modifier : kOrder) {
    if(!keys.keyboardModifiers().testFlag(modifier)) continue;
    // A modifier on its own comes out as "Ctrl+", or "⌘" on macOS.
    QString name = QKeySequence(static_cast<int>(modifier))
                       .toString(QKeySequence::NativeText);
    if(name.size() > 1 && name.endsWith(QLatin1Char('+'))) name.chop(1);
    caps.append(name);
  }
  caps.append(QKeySequence(keys.key()).toString(QKeySequence::NativeText));
  return caps;
}

QList<Watermark::Hint> Watermark::shownHints() const {
  QList<Hint> shown;
  for(const Hint &hint : m_hints)
    if(hint.action && hint.action->isEnabled() &&
       !hint.action->shortcut().isEmpty())
      shown.append(hint);
  return shown;
}

void Watermark::refresh() {
  QStringList lines;
  const auto hints = shownHints();
  for(const Hint &hint : hints)
    lines.append(hint.text + QStringLiteral(": ") +
                 hint.action->shortcut().toString(QKeySequence::NativeText));
  setAccessibleName(lines.join(QLatin1Char('\n')));
  update();
}

void Watermark::paintEvent(QPaintEvent *) {
  const QList<Hint> hints = shownHints();
  const QColor ink = palette().color(QPalette::WindowText);

  QFont textFont = font();
  if(textFont.pointSizeF() > 0)
    textFont.setPointSizeF(textFont.pointSizeF() * 1.15);
  QFont keyFont = font();
  const QFontMetricsF text(textFont, this);
  const QFontMetricsF key(keyFont, this);

  const qreal capHeight = key.height() + 6;
  const qreal capPadding = 8;
  const qreal plusWidth =
      kPlusBetweenKeys ? key.horizontalAdvance(QLatin1Char('+')) + 6 : 4;
  const qreal rowHeight = std::max(text.height(), capHeight) + 12;
  const auto capWidth = [&](const QString &cap) {
    return std::max(key.horizontalAdvance(cap) + 2 * capPadding, capHeight);
  };

  qreal textWidth = 0;
  qreal keysWidth = 0;
  QList<QStringList> caps;
  for(const Hint &hint : hints) {
    caps.append(keyCaps(hint.action->shortcut()));
    qreal width = plusWidth * static_cast<qreal>(caps.last().size() - 1);
    for(const QString &cap : std::as_const(caps.last())) width += capWidth(cap);
    keysWidth = std::max(keysWidth, width);
    textWidth = std::max(textWidth, text.horizontalAdvance(hint.text));
  }
  const qreal gap = 36;
  const qreal margin = 24;
  const qreal rowsWidth = textWidth + gap + keysWidth;
  const qreal rowsHeight = rowHeight * static_cast<qreal>(hints.size());

  // Give up what doesn't fit, the logo first: a split can be a narrow strip.
  const bool showRows = !hints.isEmpty() && rowsWidth + 2 * margin <= width() &&
                        rowsHeight + 2 * margin <= height();
  const qreal below = showRows ? rowsHeight + 2 * margin : 0;
  const int logo = static_cast<int>(
      std::min({200.0, width() - 2 * margin, height() - 2 * margin - below}));
  const bool showLogo = logo >= 72;

  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  const qreal total = (showLogo ? logo : 0) + (showRows ? rowsHeight : 0) +
                      (showLogo && showRows ? 2 * margin : 0);
  qreal y = (height() - total) / 2;
  if(showLogo) {
    p.drawPixmap(QPointF((width() - logo) / 2.0, y),
                 logoPixmap(logo, devicePixelRatioF(), faded(ink, 0.12F)));
    y += logo + 2 * margin;
  }
  if(!showRows) return;

  const qreal left = (width() - rowsWidth) / 2;
  const qreal right = left + rowsWidth;
  for(int i = 0; i < hints.size(); ++i, y += rowHeight) {
    p.setFont(textFont);
    p.setPen(faded(ink, 0.6F));
    p.drawText(QRectF(left, y, textWidth + 1, rowHeight),
               Qt::AlignLeft | Qt::AlignVCenter, hints[i].text);

    // Key caps from the right edge inwards, so the last keys line up.
    p.setFont(keyFont);
    qreal x = right;
    for(qsizetype k = caps[i].size() - 1; k >= 0; --k) {
      const qreal w = capWidth(caps[i][k]);
      x -= w;
      const QRectF cap(x + 0.5, y + (rowHeight - capHeight) / 2 + 0.5, w - 1,
                       capHeight - 1);
      p.setPen(faded(ink, 0.22F));
      p.setBrush(faded(ink, 0.07F));
      p.drawRoundedRect(cap, 4, 4);
      p.setPen(faded(ink, 0.75F));
      p.drawText(cap, Qt::AlignCenter, caps[i][k]);
      if(k > 0) {
        x -= plusWidth;
        if(kPlusBetweenKeys)
          p.drawText(QRectF(x, y, plusWidth, rowHeight), Qt::AlignCenter,
                     QStringLiteral("+"));
      }
    }
  }
}
