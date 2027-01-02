#include "DocumentView.h"

#include <algorithm>
#include <array>
#include <functional>
#include <utility>

#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QColor>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPointer>
#include <QRect>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocumentFragment>
#include <QTextEdit>
#include <QTextFragment>
#include <QTextFrame>
#include <QTextLayout>
#include <QTextOption>
#include <QTextStream>
#include <QTextTable>
#include <QTimeZone>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtMath>

#include "AboutDialog.h"
#include "CodiconFont.h"
#include "ContentTheme.h"
#include "EditorGroup.h"
#include "FilePath.h"
#include "FindBar.h"
#include "JumpScrollBar.h"
#include "LineMap.h"
#include "LinkTarget.h"
#include "Markdown.h"
#include "OutlinePanel.h"
#include "OverlayScrollBar.h"
#include "PagePatch.h"
#include "RemoteImages.h"

namespace {

// The Properties panel's row in the outline. Heading ids are slugs, which never
// contain a colon, so this can't clash with one.
QString propertiesOutlineId() { return QStringLiteral("mdv:properties"); }

// The link behind the Properties bar: clicking it expands or collapses.
QUrl propertiesToggleUrl() { return {QStringLiteral("mdv:toggle-properties")}; }

// The link behind the Footnotes bar, which does the same for the notes.
QUrl footnotesToggleUrl() { return {QStringLiteral("mdv:toggle-footnotes")}; }

// Opens or closes the nested object at <path> in the Properties panel.
QUrl propertyToggleUrl(const QString &path) {
  QUrl url(QStringLiteral("mdv:toggle-property"));
  QUrlQuery query;
  query.addQueryItem(QStringLiteral("path"),
                     QString::fromLatin1(QUrl::toPercentEncoding(path)));
  url.setQuery(query);
  return url;
}

// The size of the text of a link's tooltip, as a share of the page's.
constexpr qreal kLinkTipSize = 0.85;

// <glyph> of the icon font for the start of a tooltip's line, as HTML; empty
// where the font isn't there. It is a picture of the glyph and not the glyph:
// set as a letter, an icon sits where its font puts it, higher than the
// letters beside it, and a tooltip has no way to move it. The picture is as
// tall as a line of the text and fills it from top to foot, with the icon
// drawn so that its middle is the middle of a capital.
QString toolTipIcon(char16_t glyph, const QFont &textFont, qreal pixelRatio) {
  const QString family = Codicon::family();
  if(family.isEmpty()) return {};
  QFont iconFont = textFont;
  iconFont.setFamily(family);
  // In pixels: a size in points is a different number of them on a picture
  // than on a screen whose text is scaled, and the icon would come out the
  // size of unscaled text.
  iconFont.setPixelSize(QFontInfo(textFont).pixelSize());
  const QFontMetricsF icons(iconFont);
  const QFontMetricsF letters(textFont);
  const QString text{QChar(glyph)};
  // The icon goes before the text. Two clear pixels after it: with only a
  // space between them, it is a little close.
  const int gap = 2;
  const int width = qCeil(icons.horizontalAdvance(text)) + gap;
  // The whole height of a line, so that an icon taller than a capital has
  // room below the line the letters stand on as well as above it.
  const int height = qCeil(letters.ascent()) + qCeil(letters.descent());
  QImage image(QSize(width, height) * pixelRatio,
               QImage::Format_ARGB32_Premultiplied);
  image.setDevicePixelRatio(pixelRatio);
  image.fill(Qt::transparent);
  {
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(iconFont);
    painter.setPen(QToolTip::palette().color(QPalette::ToolTipText));
    const qreal middle = qCeil(letters.ascent()) - letters.capHeight() / 2;
    painter.drawText(
        QPointF(0, middle - icons.tightBoundingRect(text).center().y()), text);
  }
  QByteArray png;
  QBuffer buffer(&png);
  buffer.open(QIODevice::WriteOnly);
  image.save(&buffer, "PNG");
  // Its foot at the foot of the line, where the tails of letters end.
  return QStringLiteral("<img src=\"data:image/png;base64,%1\" width=\"%2\" "
                        "height=\"%3\" style=\"vertical-align:bottom\">")
      .arg(QString::fromLatin1(png.toBase64()))
      .arg(width)
      .arg(height);
}

// The chevron of an open or closed part of the Properties panel.
QString chevronHtml(bool open) {
  if(const QString family = Codicon::family(); !family.isEmpty()) {
    return QStringLiteral("<span style=\"font-family:'%1'\">%2</span>")
        .arg(family,
             QChar(open ? Codicon::ChevronDown : Codicon::ChevronRight));
  }
  return open ? QStringLiteral("\u25BE") : QStringLiteral("\u25B8");
}

// The text view. It changes three things about QTextBrowser.
//
// What a double-click and drag selects: Qt grows that selection only while the
// pointer is on a word, so the closing paren or full stop at the end of a line
// could never be reached.
//
// The Properties bar works as a button from edge to edge, where a link is
// only as wide as its text.
//
// And it fetches nothing from another machine. This covers what a stylesheet
// asks for; images in the text are refused by mdv::refuseRemoteImages().
class DocumentBrowser : public QTextBrowser {
public:
  using QTextBrowser::QTextBrowser;

  QVariant loadResource(int type, const QUrl &name) override {
    // An address Qt can't make sense of names nothing: "//C$/x.png" has a
    // host that can't be one, and what is left of it reads as a path here.
    if(!name.isValid()) return {};
    // Every way the address can be read. The whole address is decoded by
    // hand: QUrl::toString() refuses FullyDecoded, with a warning each time.
    for(const QString &spelled :
        {name.toString(), QUrl::fromPercentEncoding(name.toEncoded()),
         name.path(QUrl::FullyDecoded)})
      if(mdv::namesAnotherMachine(spelled)) return {};
    return QTextBrowser::loadResource(type, name);
  }

  // Whether a point in the viewport is on the Properties bar or the
  // Footnotes one, and what a click there does.
  std::function<bool(const QPoint &)> isOnBar;
  std::function<void(const QPoint &)> barClicked;
  // The link at a point, which is the one under it or a footnote's number
  // close by.
  std::function<QString(const QPoint &)> linkAt;
  // The page was clicked with the middle button.
  std::function<void()> middleClicked;

protected:
  // What is copied, without mdv's own icons: a callout's and the Properties
  // panel's are characters in the icon font, which are an empty box anywhere
  // else. The same characters in the document's own text are kept.
  QMimeData *createMimeDataFromSelection() const override {
    QMimeData *data = QTextBrowser::createMimeDataFromSelection();
    const QString family = Codicon::family();
    if(!data || family.isEmpty() || !data->hasText()) return data;
    const auto isPrivate = [](QChar c) {
      return c.unicode() >= 0xE000 && c.unicode() <= 0xF8FF;
    };
    QString text = data->text();
    if(std::ranges::none_of(text, isPrivate)) return data;

    // Whether each private-use character selected is an icon, in the order
    // they come, which is the order they have in the text.
    QList<bool> icons;
    const QTextCursor selection = textCursor();
    for(QTextBlock block = document()->findBlock(selection.selectionStart());
        block.isValid() && block.position() < selection.selectionEnd();
        block = block.next()) {
      for(auto it = block.begin(); !it.atEnd(); ++it) {
        const QTextFragment piece = it.fragment();
        const bool icon =
            piece.charFormat().fontFamilies().toStringList().contains(family);
        const QString part = piece.text();
        for(qsizetype i = 0; i < part.size(); ++i) {
          const int at = piece.position() + static_cast<int>(i);
          if(at >= selection.selectionStart() &&
             at < selection.selectionEnd() && isPrivate(part.at(i)))
            icons << icon;
        }
      }
    }
    QString kept;
    kept.reserve(text.size());
    qsizetype seen = 0;
    for(qsizetype i = 0; i < text.size(); ++i) {
      if(isPrivate(text.at(i)) && icons.value(seen++, false)) {
        // And the space that set it off from its label.
        if(i + 1 < text.size() &&
           (text.at(i + 1) == QChar::Nbsp || text.at(i + 1) == u' '))
          ++i;
        continue;
      }
      kept.append(text.at(i));
    }
    data->setText(kept);
    return data;
  }

  void mousePressEvent(QMouseEvent *e) override {
    if(pressBar(e)) return;
    m_word = QTextCursor();
    m_pressedAt = e->position().toPoint();
    QTextBrowser::mousePressEvent(e);
  }

  void mouseDoubleClickEvent(QMouseEvent *e) override {
    if(pressBar(e)) return;  // two quick clicks are two clicks
    QTextBrowser::mouseDoubleClickEvent(e);
    m_word = e->button() == Qt::LeftButton ? textCursor() : QTextCursor();
  }

  void mouseReleaseEvent(QMouseEvent *e) override {
    if(m_barPressed && e->button() == Qt::LeftButton) {
      m_barPressed = false;
      const QPoint pos = e->position().toPoint();
      if(isOnBar(pos)) barClicked(pos);
      // Redrawing the page put the plain pointer back.
      updatePointer(pos);
      return;
    }
    m_word = QTextCursor();
    // A click beside a footnote's number is a click on it. Qt takes a click
    // on a link itself, and one that ends a selection is not a click.
    const QPoint pos = e->position().toPoint();
    const bool inPlace = (pos - m_pressedAt).manhattanLength() <
                         QApplication::startDragDistance();
    const bool beside = e->button() == Qt::LeftButton &&
                        anchorAt(pos).isEmpty() && inPlace &&
                        !textCursor().hasSelection();
    QTextBrowser::mouseReleaseEvent(e);
    if(beside)
      if(const QString link = linkAt(pos); !link.isEmpty())
        emit anchorClicked(QUrl(link));
    // Qt has no use of its own for the middle button here: it pastes with
    // it, and only into text that can be changed.
    if(e->button() == Qt::MiddleButton && inPlace) middleClicked();
  }

  // Auto-scrolling past the edge of the view comes through here as well.
  void mouseMoveEvent(QMouseEvent *e) override {
    QTextBrowser::mouseMoveEvent(e);
    if((e->buttons() & Qt::LeftButton) && m_word.hasSelection())
      extendPastWords(e->position().toPoint());
    if(e->buttons() == Qt::NoButton) updatePointer(e->position().toPoint());
  }

private:
  QPoint m_pressedAt;
  bool pressBar(QMouseEvent *e) {
    m_barPressed =
        e->button() == Qt::LeftButton && isOnBar(e->position().toPoint());
    return m_barPressed;
  }

  // A hand over links and the Properties bar. Qt changes the pointer only as
  // it crosses the edge of a link, so it knows nothing of the rest of the bar,
  // and doesn't put the hand back when the page is redrawn underneath it.
  void updatePointer(const QPoint &pos) {
    if(viewport()->cursor().shape() != Qt::PointingHandCursor)
      m_plainPointer = viewport()->cursor();
    viewport()->setCursor(isOnBar(pos) || !linkAt(pos).isEmpty()
                              ? QCursor(Qt::PointingHandCursor)
                              : m_plainPointer);
  }

  // Inside a word, Qt has already taken the word. Anywhere else (punctuation,
  // a space, the end of a line) select exactly as far as the pointer.
  void extendPastWords(const QPoint &pos) {
    const int at = cursorForPosition(pos).position();
    const int start = m_word.selectionStart();
    const int end = m_word.selectionEnd();
    if(at >= start && at <= end) return;

    QTextCursor word(document());
    word.setPosition(at);
    word.select(QTextCursor::WordUnderCursor);
    if(word.selectionStart() < at && at < word.selectionEnd()) return;

    QTextCursor selection = textCursor();
    selection.setPosition(at < start ? end : start);
    selection.setPosition(at, QTextCursor::KeepAnchor);
    if(selection.anchor() == textCursor().anchor() &&
       selection.position() == textCursor().position())
      return;
    // Setting the cursor also scrolls it into view. A drag leaves the page
    // where it is; only auto-scrolling moves it.
    const int x = horizontalScrollBar()->value();
    const int y = verticalScrollBar()->value();
    setTextCursor(selection);
    horizontalScrollBar()->setValue(x);
    verticalScrollBar()->setValue(y);
    // Qt offers only its own selections for middle-click paste (Linux).
    QClipboard *clipboard = QGuiApplication::clipboard();
    if(clipboard->supportsSelection())
      clipboard->setMimeData(createMimeDataFromSelection(),
                             QClipboard::Selection);
  }

  // The double-clicked word, while its button is still held.
  QTextCursor m_word;
  // The button went down on the Properties bar and is still held.
  bool m_barPressed = false;
  QCursor m_plainPointer;
};

// The browser's horizontal scrollbar. Qt rounds the columns of a table to whole
// pixels, which can leave the page a pixel wider than the window. Anything that
// fits in the page's blank margin is nothing to scroll to, so it doesn't count.
class SidewaysScrollBar : public QScrollBar {
public:
  explicit SidewaysScrollBar(QTextEdit *page)
      : QScrollBar(Qt::Horizontal, page), m_page(page) {}

protected:
  void sliderChange(SliderChange change) override {
    if(change == SliderRangeChange && maximum() > 0 &&
       maximum() <= m_page->document()->documentMargin()) {
      setMaximum(0);  // comes back here with nothing left to do
      return;
    }
    QScrollBar::sliderChange(change);
  }

private:
  QTextEdit *m_page;
};

}  // namespace

DocumentView::DocumentView(QWidget *parent) : QWidget(parent) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);

  auto *browser = new DocumentBrowser(this);
  browser->isOnBar = [this](const QPoint &pos) {
    return isOnPropertiesBar(pos) || isOnFootnotesBar(pos);
  };
  browser->linkAt = [this](const QPoint &pos) {
    return linkAt(pos);
  };
  browser->barClicked = [this](const QPoint &pos) {
    if(isOnFootnotesBar(pos)) setFootnotesExpanded(!m_footnotesExpanded);
    else setPropertiesExpanded(!m_propertiesExpanded);
  };
  browser->middleClicked = [this] {
    // Only a file on disk is there to edit: the help page isn't one.
    if(!m_filePath.isEmpty() && !isBundled()) emit editRequested(m_filePath);
  };
  m_browser = browser;
  m_vbar = new JumpScrollBar(Qt::Vertical, m_browser);
  m_browser->setVerticalScrollBar(m_vbar);
  m_browser->setHorizontalScrollBar(new SidewaysScrollBar(m_browser));
  // These follow the two above, so they come after.
  for(Qt::Orientation o : {Qt::Vertical, Qt::Horizontal})
    m_overlayBars << new OverlayScrollBar(o, m_browser);
  applySmoothJumping();
  // Handle every link click ourselves. With openLinks left on, QTextBrowser
  // navigates the view onto the target (setSource) — which for a local file
  // wipes the rendered document. onAnchorClicked() classifies instead.
  m_browser->setOpenLinks(false);
  connect(m_browser, &QTextBrowser::anchorClicked, this,
          &DocumentView::onAnchorClicked);
  m_browser->setContextMenuPolicy(Qt::CustomContextMenu);
  // Disable QTextBrowser's own drop handling so file URL drops bubble
  // up to the EditorGroup (which interprets them as "open this file")
  // instead of being inserted as text into the rendered document.
  m_browser->setAcceptDrops(false);
  // Ctrl+wheel zoom is intercepted on the viewport so we can re-size headings
  // after each zoom step (see eventFilter / applyHeadingSizes).
  m_browser->viewport()->installEventFilter(this);
  // Apply the active content theme's stylesheet. setDefaultStyleSheet
  // persists across subsequent setHtml() calls on the same document.
  m_browser->document()->setDefaultStyleSheet(ContentTheme::active().qss());
  // Prose font goes through the document's default QFont — CSS body
  // rules don't reliably set font properties on QTextDocument.
  applyDocumentFont();
  // Page background lives on the widget's QPalette::Base, not in the
  // document's CSS — see applyDocumentPalette() comment.
  applyDocumentPalette();
#ifdef Q_OS_MACOS
  // The macOS style frames a text view with dark lines above and below it,
  // which on a document page read as stray borders. Pages run edge to edge.
  m_browser->setFrameShape(QFrame::NoFrame);
#endif
  // The view itself takes no focus; delegate to the browser so a plain
  // setFocus() on a DocumentView lands keyboard focus in the text (where
  // scrolling and the Ctrl+F shortcut need it). Without this, the view's
  // default NoFocus policy makes setFocus() a no-op.
  setFocusProxy(m_browser);
  connect(m_browser, &QWidget::customContextMenuRequested, this,
          &DocumentView::onContextMenuRequested);
  // Scroll-spy: track which section is at the top of the viewport so the
  // outline can highlight it. Heading y-positions move on reflow, so dirty
  // the cache when the document's layout resizes (width change, zoom, edit).
  connect(m_browser->verticalScrollBar(), &QAbstractSlider::valueChanged, this,
          &DocumentView::onScrolled);
  // A reader who scrolls has moved on from a place lost in a reload.
  const auto movedOn = [this] {
    if(!m_reloading) m_lostPlace.reset();
  };
  connect(m_vbar, &QAbstractSlider::valueChanged, this, movedOn);
  connect(m_vbar, &JumpScrollBar::jumpStarted, this, movedOn);
  // A jump is announced as it starts, for the place it is going to, so the
  // outline goes straight there instead of running through every heading on
  // the way. Cut short, the reader is wherever it stopped.
  connect(m_vbar, &JumpScrollBar::jumpStarted, this,
          &DocumentView::updateCurrentHeading);
  connect(m_vbar, &JumpScrollBar::jumpInterrupted, this,
          &DocumentView::updateCurrentHeading);
  watchLayout();

  // Each document carries its own outline panel beside the browser, so split
  // groups can show or hide it independently. Initial visibility follows the
  // "show outline by default" preference; the side and width are remembered
  // globally so a new document inherits the last layout.
  QSettings s;
  m_outlineSide = s.value(QStringLiteral("outline/side"), 0).toInt() == 1
                      ? OutlineSide::Right
                      : OutlineSide::Left;
  m_outlineVisible =
      s.value(QStringLiteral("outline/showByDefault"), false).toBool();
  m_outlineWidth = s.value(QStringLiteral("outline/width"), 240).toInt();
  if(m_outlineWidth < 80) m_outlineWidth = 240;

  m_propertiesVisible =
      s.value(QStringLiteral("properties/showByDefault"), true).toBool();
  m_propertiesExpanded =
      s.value(QStringLiteral("properties/expandByDefault"), false).toBool();
  m_footnotesExpanded =
      s.value(QStringLiteral("footnotes/expandByDefault"), false).toBool();
  m_flashTimer = new QTimer(this);
  m_flashTimer->setSingleShot(true);
  m_flashTimer->setInterval(1500);
  connect(m_flashTimer, &QTimer::timeout, this, [this] {
    flash(0, 0);
  });

  m_outline = new OutlinePanel(this);
  m_outline->setSide(m_outlineSide);
  m_splitter = new QSplitter(Qt::Horizontal, this);
  m_splitter->setChildrenCollapsible(false);
  m_splitter->setHandleWidth(1);
  // Noted as it is dragged: in full screen, the width of a document in another
  // tab can't be read off its panel any more.
  connect(m_splitter, &QSplitter::splitterMoved, this, [this] {
    m_outlineWidth = m_outline->width();
  });

  // The panel talks only to its own document — no MainWindow plumbing.
  // A click in the outline scrolls there and makes that row the current one,
  // even when the page can't scroll (a short section near the end, with the
  // page already at the bottom). Recording it means the next scroll that
  // changes the answer moves the highlight on, rather than being compared
  // against the row from before the click.
  connect(m_outline, &OutlinePanel::headingActivated, this,
          [this](const QString &anchorId) {
            if(anchorId == propertiesOutlineId()) {
              m_vbar->jumpTo(0);
            } else {
              if(!hasAnchor(anchorId)) return;
              scrollToHeading(anchorId);
            }
            m_lastHeadingId = anchorId;
            m_outline->setCurrentHeading(anchorId);
          });
  connect(m_outline, &OutlinePanel::hideRequested, this, [this] {
    setOutlineVisible(false);
  });
  connect(m_outline, &OutlinePanel::moveToOtherSideRequested, this, [this] {
    toggleOutlineSide();
  });
  connect(this, &DocumentView::headingsChanged, this,
          &DocumentView::updateOutline);
  connect(this, &DocumentView::currentHeadingChanged, m_outline,
          &OutlinePanel::setCurrentHeading);

  applyOutlineArrangement();
  m_outline->setVisible(m_outlineVisible);
  layout->addWidget(m_splitter);

  // Anchor-apply window: we keep re-applying on every rangeChanged for a
  // short window after scrollToAnchor() is called, because layout often
  // happens in multiple passes (initial estimate, then refinements once
  // tables/code blocks have measured themselves). When the timer fires
  // we disconnect and let the user own the scroll position.
  m_pendingAnchorTimer = new QTimer(this);
  m_pendingAnchorTimer->setSingleShot(true);
  connect(m_pendingAnchorTimer, &QTimer::timeout, this,
          &DocumentView::dropPendingAnchor);

  // Hot reload. fileChanged fires on external writes; the reload timer
  // debounces the burst a save produces before we re-render in place.
  m_watcher = new QFileSystemWatcher(this);
  connect(m_watcher, &QFileSystemWatcher::fileChanged, this,
          &DocumentView::onFileChanged);
  connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
          &DocumentView::onDirectoryChanged);
  m_reloadTimer = new QTimer(this);
  m_reloadTimer->setSingleShot(true);
  connect(m_reloadTimer, &QTimer::timeout, this, &DocumentView::reloadFromDisk);

  // The count in the status bar follows the selection, a moment behind:
  // dragging one changes it at every pixel, and a reload changes the page
  // under it in many steps.
  m_selectionCountTimer = new QTimer(this);
  m_selectionCountTimer->setSingleShot(true);
  m_selectionCountTimer->setInterval(0);
  watchForCounting();
  connect(m_selectionCountTimer, &QTimer::timeout, this,
          &DocumentView::countSelection);
  connect(m_browser, &QTextEdit::selectionChanged, m_selectionCountTimer,
          qOverload<>(&QTimer::start));

  // Find bar: parented to the browser so it floats over the text. Hidden until
  // Ctrl+F. Browser resize repositions it (handled in eventFilter). It's
  // application chrome, so it themes itself from the system palette — no
  // content-theme restyle hook here.
  m_findBar = new FindBar(m_browser);
  m_browser->installEventFilter(this);
  connect(m_findBar, &FindBar::queryChanged, this, [this] {
    runFind();
  });
  connect(m_findBar, &FindBar::findNext, this, [this] {
    stepMatch(+1);
  });
  connect(m_findBar, &FindBar::findPrevious, this, [this] {
    stepMatch(-1);
  });
  connect(m_findBar, &FindBar::closed, this, &DocumentView::clearFind);

  // Copy button for code blocks: a child of the viewport, so it sits in
  // viewport coordinates and paints over the text. The viewport's mouse moves
  // (already filtered above) decide which block it sits on; scrolling moves
  // blocks under a still pointer, so both scrollbars re-seat it as well. The
  // filter on the button itself catches the pointer leaving it for somewhere
  // outside the block.
  m_copyButton = new QToolButton(m_browser->viewport());
  m_copyButton->setFocusPolicy(Qt::NoFocus);
  m_copyButton->setCursor(Qt::PointingHandCursor);
  m_copyButton->setToolTip(tr("Copy"));
  if(const QString family = Codicon::family(); !family.isEmpty()) {
    QFont f(family);
    f.setPixelSize(14);
    m_copyButton->setFont(f);
    m_copyButton->setText(QString(QChar(Codicon::Copy)));
    m_copyButton->setFixedSize(26, 26);
  } else {
    m_copyButton->setText(tr("Copy"));
  }
  m_copyButton->hide();
  m_copyButton->installEventFilter(this);
  restyleCopyButton();
  connect(m_copyButton, &QToolButton::clicked, this,
          &DocumentView::copyHoveredCode);
  m_copyFeedbackTimer = new QTimer(this);
  m_copyFeedbackTimer->setSingleShot(true);
  m_copyFeedbackTimer->setInterval(1200);
  connect(m_copyFeedbackTimer, &QTimer::timeout, this, [this] {
    if(!Codicon::family().isEmpty())
      m_copyButton->setText(QString(QChar(Codicon::Copy)));
  });
  connect(m_browser->verticalScrollBar(), &QAbstractSlider::valueChanged, this,
          &DocumentView::updateCopyButtonFromCursor);
  connect(m_browser->horizontalScrollBar(), &QAbstractSlider::valueChanged,
          this, &DocumentView::updateCopyButtonFromCursor);

  // Ctrl+F opens it; F3 / Shift+F3 step matches even while focus is in the
  // text. Widget-with-children context routes them to whichever split has
  // focus.
  const auto addFindShortcut = [this](QKeySequence::StandardKey key,
                                      auto handler) {
    auto *a = new QAction(this);
    a->setShortcut(key);
    a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(a, &QAction::triggered, this, handler);
    addAction(a);
  };
  addFindShortcut(QKeySequence::Find, [this] {
    showFindBar();
  });
  addFindShortcut(QKeySequence::FindNext, [this] {
    stepMatch(+1);
  });
  addFindShortcut(QKeySequence::FindPrevious, [this] {
    stepMatch(-1);
  });
}

bool DocumentView::loadFile(const QString &path) {
  QFile file(path);
  if(!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    QMessageBox::warning(
        this, tr("mdv"),
        tr("Couldn't open %1:\n%2").arg(path, file.errorString()));
    return false;
  }

  // The one spelling this file is known by, however it was asked for.
  const QString was = m_filePath;
  m_filePath = mdv::canonicalPath(path);
  if(m_filePath != was) m_openProperties.clear();
  const QFileInfo info(m_filePath);
  // Before reading, so that a save from here on is noticed.
  armWatch();

  QTextStream in(&file);
  in.setEncoding(QStringConverter::Utf8);

  // Resolve inline images relative to the document's own directory. md4c emits
  // ![alt](pic.png) as <img src="pic.png">; QTextBrowser asks loadResource to
  // fetch each src, and for a relative path it joins it onto a search path. We
  // feed HTML via setHtml() (not setSource), so there's no document source to
  // resolve against — without this, relative image srcs would never load.
  // Absolute paths and file:// URLs are handled by Qt directly, except those
  // on another machine, which are refused (RemoteImages.h). Set before
  // setHtml() so the resources are findable during the layout pass it kicks
  // off.
  m_browser->setSearchPaths({info.absolutePath()});

  // Render markdown → HTML externally (via md4c) and feed setHtml, so
  // the document's default stylesheet actually applies. setMarkdown
  // would bypass CSS by baking in QTextCharFormats during import.
  m_text = in.readAll();
  // Let go of the file before drawing the page. While it is open here,
  // Windows won't let another program rename a new version over it or
  // delete it, which is how most of them save.
  file.close();
  const mdv::RenderResult rendered = mdv::renderMarkdown(m_text);
  hideCopyButton();
  showRendered(rendered);
  m_lostPlace.reset();
  m_zoomAccum = 0;  // new document; drop any banked sub-notch zoom scroll
  m_headings = rendered.headings;
  m_headingYDirty = true;
  m_lastHeadingId.clear();

  // QTextBrowser parks the text cursor wherever setMarkdown leaves it
  // and then scrolls to keep the cursor visible, which often lands at
  // the bottom of the document. Anchor the cursor at the start and
  // zero the scrollbars so a freshly loaded document opens at the top.
  // Only if it isn't there already, which a new page is: setting the cursor has
  // Qt lay out the whole document, and it may not have its size yet.
  if(QTextCursor cursor = m_browser->textCursor();
     cursor.position() != 0 || cursor.hasSelection()) {
    cursor.movePosition(QTextCursor::Start);
    m_browser->setTextCursor(cursor);
  }
  m_browser->verticalScrollBar()->setValue(0);
  m_browser->horizontalScrollBar()->setValue(0);

  emit fileLoaded(m_filePath);
  emit headingsChanged();
  emit propertiesChanged();
  return true;
}

// Qt lays a long document out in steps, and while it does, QTextEdit sizes its
// scrollbars from an estimate: the height so far, scaled up by the share of
// characters laid out. Code blocks with long unwrapped lines pack many
// characters into little height, so when they come late the estimate
// overshoots, by over a screenful on some documents. The size-changed handler
// above asks for heading positions, which finishes the layout on the spot, and
// that path never reports the final size, so the estimate stuck and the
// document ended in empty space. Once the size settles, report the real one.
void DocumentView::resyncScrollRange() {
  if(m_resyncQueued) return;
  m_resyncQueued = true;
  QTimer::singleShot(0, this, [this] {
    m_resyncQueued = false;
    QAbstractTextDocumentLayout *lay = m_browser->document()->documentLayout();
    const QSizeF real = lay->documentSize();
    const int expected =
        qMax(0, qCeil(real.height()) - m_browser->viewport()->height());
    if(qAbs(m_browser->verticalScrollBar()->maximum() - expected) > 1)
      emit lay->documentSizeChanged(real);
  });
}

void DocumentView::refresh() {
  // The theme's stylesheet applies as the page is built, and code colours are
  // written into it, so new settings take a redraw.
  // The zoom is the reader's, not a setting, and settings are applied again
  // for reasons that have nothing to do with size: the system going dark in
  // the evening, a theme file saved. It is so many points over or under the
  // size in Preferences, and stays that many.
  const qreal zoom =
      m_browser->document()->defaultFont().pointSizeF() - m_baseFontSize;
  redraw([this, zoom] {
    // The old page is done with. Emptied, it isn't laid out in the new font.
    if(!m_filePath.isEmpty()) m_browser->document()->clear();
    m_browser->document()->setDefaultStyleSheet(ContentTheme::active().qss());
    applyDocumentFont(zoom);
    applyDocumentPalette();
    restyleCopyButton();
    applySmoothJumping();
  });
}

void DocumentView::applySmoothJumping() {
  m_vbar->setSmooth(
      QSettings().value(QStringLiteral("view/smoothJumping"), true).toBool());
}

void DocumentView::applyDocumentFont(qreal zoom) {
  QSettings s;
  QFont f = m_browser->document()->defaultFont();

  const QString family = s.value(QStringLiteral("fonts/prose")).toString();
  if(!family.isEmpty()) f.setFamily(family);

  // Settings store an integer (the spinbox value). Use setPointSize so
  // Ctrl+wheel zoomIn/zoomOut — which works in points — scales it.
  const int size = s.value(QStringLiteral("fonts/prose.size"), 14).toInt();
  // Within zoomBy()'s limits: at least 1pt, and no more than shows as 999%.
  const int zoomed = qRound(size + zoom);
  f.setPointSize(size > 0 ? qBound(1, zoomed, size * 999 / 100) : size);
  m_baseFontSize = size;

  m_browser->document()->setDefaultFont(f);
  applyTabWidth(m_browser->document());
  emit zoomChanged(zoomPercent());
}

void DocumentView::zoomBy(int steps) {
  // Step the DOCUMENT's font, one point per step. QTextEdit::zoomIn /
  // zoomOut would step the widget's font instead and push that onto the
  // document — replacing the prose family and size from Preferences with the
  // UI font on the first step.
  QTextDocument *doc = m_browser->document();
  QFont f = doc->defaultFont();
  if(steps == 0) return;
  // Limits: no smaller than 1pt, and no larger than shows as 999%, so the
  // status bar's percentage never needs a fourth digit. A multi-step request
  // (a fast Ctrl+wheel) goes as far as the limit allows rather than being
  // dropped whole. Steps stay whole points from the current size.
  const qreal current = f.pointSizeF();
  int allowed = steps;
  while(allowed < 0 && current + allowed < 1) ++allowed;
  while(allowed > 0 && m_baseFontSize > 0 &&
        qRound((current + allowed) * 100.0 / m_baseFontSize) > 999)
    --allowed;
  if(allowed == 0) return;
  f.setPointSizeF(current + allowed);
  {
    const QScopedValueRollback restyling(m_restyling, true);
    doc->setDefaultFont(f);
    // Heading fragments carry absolute sizes that don't follow the default
    // font, so re-derive them.
    applyHeadingSizes(m_browser->document());
  }
  onLaidOut();
  emit zoomChanged(zoomPercent());
}

void DocumentView::resetZoom() {
  const qreal size = m_browser->document()->defaultFont().pointSizeF();
  zoomBy(qRound(m_baseFontSize - size));
}

int DocumentView::zoomPercent() const {
  if(m_baseFontSize <= 0) return 100;
  return qRound(m_browser->document()->defaultFont().pointSizeF() * 100.0 /
                m_baseFontSize);
}

void DocumentView::applyTabWidth(QTextDocument *doc) {
  // Tabs in code are kept as tabs (so copied code stays runnable), which
  // makes their width ours to choose. Qt's default tab stop is a fixed 80 px
  // whatever the font; four columns of the code font is what the same code
  // looked like when the parser still expanded tabs to four spaces.
  //
  // The column width is measured from the font a code block is really laid
  // out in, read back from the document, rather than rebuilt from the theme's
  // font name: how a name like "monospace" resolves differs by platform, and
  // a rebuilt font that resolves differently puts the tab stop off the grid.
  QFont mono(
      ContentTheme::active().renderedColor(QStringLiteral("fonts.mono")));
  mono.setStyleHint(QFont::Monospace);
  for(QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
    // <pre> is the only thing that makes a block's lines non-breakable.
    if(!b.blockFormat().nonBreakableLines() || b.begin().atEnd()) continue;
    mono = b.begin().fragment().charFormat().font();
    break;
  }
  mono = mono.resolve(doc->defaultFont());

  const qreal width =
      4 * QFontMetricsF(mono).horizontalAdvance(QLatin1Char(' '));
  QTextOption option = doc->defaultTextOption();
  // Setting the option lays the whole document out again, so only do it when
  // the width really changed — this runs after every render and zoom step.
  if(qFuzzyCompare(option.tabStopDistance(), width)) return;
  option.setTabStopDistance(width);
  doc->setDefaultTextOption(option);
}

void DocumentView::applyDocumentPalette() {
  // body { background-color } in the document's CSS doesn't paint the
  // viewport — QTextBrowser draws the viewport using the widget's
  // QPalette::Base. Pull the theme's text.background / text.foreground
  // through the palette so the page color shows. Element-level CSS
  // rules in the template still win for headings, code, etc.
  const QString bg =
      ContentTheme::active().color(QStringLiteral("text.background"));
  const QString fg =
      ContentTheme::active().color(QStringLiteral("text.foreground"));

  QPalette p = m_browser->palette();
  if(!bg.isEmpty()) p.setColor(QPalette::Base, QColor(bg));
  if(!fg.isEmpty()) p.setColor(QPalette::Text, QColor(fg));
  m_browser->setPalette(p);
}

void DocumentView::applyHeadingSizes(QTextDocument *doc) const {
  // Runs after every render, reload and zoom — the same moments the code
  // font (and so the tab width) can have changed.
  applyTabWidth(doc);

  const qreal base = doc->defaultFont().pointSizeF();
  if(base <= 0.0) return;  // pixel-sized font; nothing to scale from

  // Descending scale, indexed by heading level 1..6. Without this, Qt's HTML
  // importer sizes headings via a FontSizeAdjustment that both overrides any
  // explicit size and renders h5 smaller than h6.
  static constexpr std::array<qreal, 7> kScale = {0.0, 2.2,  1.7, 1.35,
                                                  1.1, 0.95, 0.85};

  QTextCursor cur(doc);
  cur.beginEditBlock();
  for(QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
    const int level = block.blockFormat().headingLevel();
    if(level < 1 || level > 6) continue;
    const qreal pt = base * kScale[level];
    // Qt's HTML importer hangs the heading's `id` on its first UTF-16 code
    // unit alone, which leaves that unit in a fragment of its own. When the
    // heading opens with an emoji that cuts the sequence apart (a flag shapes
    // as two lone regional-indicator letters). Carrying the same anchor on
    // every fragment lets the split one merge back into its neighbour.
    QStringList anchorNames;
    for(auto it = block.begin(); it != block.end() && anchorNames.isEmpty();
        ++it)
      anchorNames = it.fragment().charFormat().anchorNames();
    // Per fragment, so inline spans inside a heading (bold, code, links) keep
    // their other attributes; clearing the adjustment lets the absolute size
    // we set actually win. The new formats are gathered first and applied
    // after: applying one can merge fragments, which would pull the block's
    // fragment list out from under the iterator.
    struct Span {
      int position;
      int length;
      QTextCharFormat format;
    };
    QList<Span> spans;
    for(auto it = block.begin(); it != block.end(); ++it) {
      const QTextFragment frag = it.fragment();
      if(!frag.isValid()) continue;
      QTextCharFormat fmt = frag.charFormat();
      fmt.clearProperty(QTextFormat::FontSizeAdjustment);
      // Qt compares formats property-by-property in insertion order, so the
      // size and the anchor are dropped and re-added in one fixed order;
      // otherwise two fragments with equal properties still stay separate.
      const QStringList names =
          fmt.anchorNames().isEmpty() ? anchorNames : fmt.anchorNames();
      fmt.clearProperty(QTextFormat::FontPointSize);
      fmt.clearProperty(QTextFormat::IsAnchor);
      fmt.clearProperty(QTextFormat::AnchorName);
      fmt.setFontPointSize(pt);
      if(!names.isEmpty()) {
        fmt.setAnchor(true);
        fmt.setAnchorNames(names);
      }
      spans.append({.position = frag.position(),
                    .length = frag.length(),
                    .format = fmt});
    }
    for(const Span &span : spans) {
      cur.setPosition(span.position);
      cur.setPosition(span.position + span.length, QTextCursor::KeepAnchor);
      cur.setCharFormat(span.format);
    }
  }
  cur.endEditBlock();

  // Qt lays a long page out in steps. An edit made partway through lays out
  // what it touched and takes that for the end of the job, which left the text
  // after the last heading undrawn. Have it start over from the top. Not for a
  // page still being put together: it has no layout yet, and Qt would take all
  // of it for changed at the next edit instead.
  if(doc == m_browser->document())
    doc->markContentsDirty(0, doc->characterCount());
}

bool DocumentView::eventFilter(QObject *watched, QEvent *event) {
  if(watched == m_browser && event->type() == QEvent::Resize) {
    // Keep the floating find bar pinned to the top-right as the text area
    // resizes (group split/resize, outline toggle).
    if(m_findBar && m_findBar->isVisible()) positionFindBar();
    return false;  // observe only
  }
  // Ctrl+Home / Ctrl+End jump to the top and bottom, like plain Home and End.
  // The read-only text view maps only the unmodified keys to the scrollbar.
  if(watched == m_browser && event->type() == QEvent::KeyPress) {
    auto *key = static_cast<QKeyEvent *>(event);
    if(key->modifiers() == Qt::ControlModifier &&
       (key->key() == Qt::Key_Home || key->key() == Qt::Key_End)) {
      m_browser->verticalScrollBar()->triggerAction(
          key->key() == Qt::Key_Home ? QAbstractSlider::SliderToMinimum
                                     : QAbstractSlider::SliderToMaximum);
      return true;
    }
  }
  // Copy button tracking — all observe-only. Moving over the viewport picks
  // the block; leaving the viewport or the button re-checks where the pointer
  // went (onto the button counts as still over its block).
  if(watched == m_browser->viewport() && event->type() == QEvent::MouseMove) {
    const QPoint at = static_cast<QMouseEvent *>(event)->position().toPoint();
    updateCopyButton(at);
    // A link's tooltip goes as the pointer leaves the link, and not a
    // moment later over something it doesn't describe.
    if(!m_tipLink.isEmpty() && linkAt(at) != m_tipLink) {
      QToolTip::hideText();
      m_tipLink.clear();
    }
    return false;
  }
  // Where a link goes, before it is followed.
  if(watched == m_browser->viewport() && event->type() == QEvent::ToolTip) {
    auto *help = static_cast<QHelpEvent *>(event);
    const QString tip = linkToolTip(help->pos());
    if(tip.isEmpty()) {
      QToolTip::hideText();
      m_tipLink.clear();
      event->ignore();
    } else {
      QToolTip::showText(help->globalPos(), tip, m_browser->viewport());
      m_tipLink = linkAt(help->pos());
    }
    return true;
  }
  if((watched == m_browser->viewport() || watched == m_copyButton) &&
     event->type() == QEvent::Leave) {
    updateCopyButtonFromCursor();
    return false;
  }
  // The reading line is a share of the viewport's height, so a resize can
  // move a heading across it without any scroll. Re-check once the scroll
  // range has settled. Redrawing the page resizes the viewport too, as the
  // scrollbar goes and comes back; that ends at the same height, and is no
  // reason to take the mark off a heading the reader clicked.
  if(watched == m_browser->viewport() && event->type() == QEvent::Resize) {
    QTimer::singleShot(0, this, [this] {
      if(m_browser->viewport()->height() != m_headingCheckHeight) onScrolled();
    });
    return false;
  }
  if(watched == m_browser->viewport() && event->type() == QEvent::Wheel) {
    auto *wheel = static_cast<QWheelEvent *>(event);
    if(wheel->modifiers() & Qt::ControlModifier) {
      // Accumulate sub-notch deltas: trackpads and hi-res mice send |delta| <
      // 120 per event, so dividing each event by 120 would floor to 0 and never
      // zoom. Bank the remainder and act only once a full notch has built up.
      m_zoomAccum += wheel->angleDelta().y();
      const int steps = m_zoomAccum / 120;
      if(steps != 0) {
        m_zoomAccum -= steps * 120;
        zoomBy(steps);
      }
      return true;  // consume — we own Ctrl+wheel zoom
    }
  }
  return QWidget::eventFilter(watched, event);
}

void DocumentView::onAnchorClicked(const QUrl &url) {
  if(url == propertiesToggleUrl()) {
    setPropertiesExpanded(!m_propertiesExpanded);
    return;
  }
  if(url == footnotesToggleUrl()) {
    setFootnotesExpanded(!m_footnotesExpanded);
    return;
  }
  if(url.scheme() == QLatin1String("mdv") &&
     url.path() == QLatin1String("toggle-property")) {
    // Fully encoded, so that it is all ASCII on the way to being decoded: as
    // Qt hands it over otherwise, a key that isn't comes back as Unicode,
    // which toLatin1() turns into question marks.
    const QString path = QUrl::fromPercentEncoding(
        QUrlQuery(url)
            .queryItemValue(QStringLiteral("path"), QUrl::FullyEncoded)
            .toLatin1());
    if(!m_openProperties.remove(path)) m_openProperties.insert(path);
    refreshProperties();
    return;
  }

  // The tooltip says where a link goes from the same answer.
  const mdv::LinkTarget target = mdv::linkTarget(url, m_filePath);
  switch(target.kind) {
  case mdv::LinkTarget::Kind::Outside:
    QDesktopServices::openUrl(target.url);
    break;
  case mdv::LinkTarget::Kind::Place:
    if(goToFootnote(target.place)) break;
    // Only jump if the place exists: asked for a name it can't find,
    // QTextBrowser::scrollToAnchor scrolls to the top.
    if(hasAnchor(target.place)) jumpToAnchor(target.place);
    break;
  case mdv::LinkTarget::Kind::File:
#ifndef Q_OS_WIN
    // Only Windows reads a file on another machine by its path. Elsewhere
    // it is the system's to open, if it has a way.
    if(!target.machine.isEmpty()) {
      QDesktopServices::openUrl(QUrl::fromLocalFile(target.path));
      break;
    }
#endif
    emit openFileRequested(target.path, target.place);
    break;
  case mdv::LinkTarget::Kind::Internal:
  case mdv::LinkTarget::Kind::None:
    break;
  }
}

QString DocumentView::textAtPlace(const QString &name) const {
  if(name.isEmpty()) return {};
  const QTextDocument *doc = m_browser->document();
  for(QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
    for(auto it = b.begin(); !it.atEnd(); ++it) {
      const QTextCharFormat f = it.fragment().charFormat();
      if(!f.isAnchor() || !f.anchorNames().contains(name)) continue;
      // Without mdv's icons, which are letters of a font of their own.
      QString text;
      for(const QString all = b.text(); const QChar c : all)
        if(c.category() != QChar::Other_PrivateUse) text += c;
      return text.simplified();
    }
  }
  return {};
}

QString DocumentView::linkToolTip(const QPoint &position) const {
  const QString link = linkAt(position);
  if(link.isEmpty()) return {};
  // In a size that goes with the page's: a tooltip's own is the size of a
  // menu, which beside text set for reading is small, and smaller the more
  // the page is zoomed. This one is there to be read and checked.
  QFont tipFont = QToolTip::font();
  tipFont.setPointSizeF(m_browser->document()->defaultFont().pointSizeF() *
                        kLinkTipSize);
  const QFontMetrics font(tipFont);
  // One line, no wider than the page and no longer than is read at a glance.
  const int width = std::min(m_browser->viewport()->width() - 24,
                             90 * font.averageCharWidth());
  const mdv::LinkTarget target = mdv::linkTarget(QUrl(link), m_filePath);
  QString line;
  QString icon;
  switch(target.kind) {
  case mdv::LinkTarget::Kind::Outside:
    line = mdv::elidedAddress(target.url, font, width).toHtmlEscaped();
    // The mark of a link that leaves mdv, where the icon font is there.
    icon = toolTipIcon(Codicon::LinkExternal, tipFont,
                       m_browser->devicePixelRatioF());
    break;
  case mdv::LinkTarget::Kind::Place: {
    // A footnote's number says the note, as much of it as a line holds: the
    // notes may be behind their bar, and are at the end of the page if not.
    if(const mdv::Footnote *note = footnoteAt(target.place)) {
      // A few lines of it, and the last cut short if there is more: enough
      // to save the trip for most notes, and not a paragraph over the text.
      const QString whole = QTextDocumentFragment::fromHtml(note->html)
                                .toPlainText()
                                .simplified();
      constexpr int kLines = 4;
      QTextLayout wrapped(whole, tipFont);
      QStringList lines;
      wrapped.beginLayout();
      for(QTextLine one = wrapped.createLine(); one.isValid();
          one = wrapped.createLine()) {
        one.setLineWidth(width);
        if(lines.size() == kLines - 1) {
          // The last: all that is left, cut to fit.
          lines += font.elidedText(whole.mid(one.textStart()), Qt::ElideRight,
                                   width);
          break;
        }
        lines += whole.mid(one.textStart(), one.textLength()).trimmed();
      }
      wrapped.endLayout();
      line = lines.join(QLatin1Char('\n')).toHtmlEscaped();
      break;
    }
    // A note's arrow back says what it goes back to: the words that lead
    // up to that mark, after the bookmark of a place on this page. A note
    // marked twice has two arrows, and nothing else to tell them apart by.
    if(std::ranges::any_of(m_footnotes, [&target](const mdv::Footnote &note) {
         return note.marks.contains(target.place);
       })) {
      const QString before = textBeforeMark(target.place);
      if(before.isEmpty()) return {};
      line = font.elidedText(before, Qt::ElideLeft, width).toHtmlEscaped();
      icon = toolTipIcon(Codicon::Bookmark, tipFont,
                         m_browser->devicePixelRatioF());
      break;
    }
    const QString name = QLatin1Char('#') + target.place;
    // A bookmark, the mark of a place on this page as the box and arrow is
    // of one outside, and then the heading at that place.
    icon =
        toolTipIcon(Codicon::Bookmark, tipFont, m_browser->devicePixelRatioF());
    // A place that isn't on the page is its name, struck through, after a
    // bookmark that isn't: the link goes nowhere, and that says what was
    // meant and that it isn't there, without a sentence to read.
    if(!hasAnchor(target.place)) {
      line =
          QStringLiteral("<s>%1</s>")
              .arg(
                  font.elidedText(name, Qt::ElideRight, width).toHtmlEscaped());
      break;
    }
    const QString text = textAtPlace(target.place);
    line = font.elidedText(text.isEmpty() ? name : text, Qt::ElideRight, width)
               .toHtmlEscaped();
    break;
  }
  case mdv::LinkTarget::Kind::File:
    line = mdv::elidedPath(QDir::toNativeSeparators(target.path), font, width,
                           mdv::Keep::ShareAndName)
               .toHtmlEscaped();
    // A page, the mark of a file. One on another machine leaves this one
    // as a web address does, and has that mark, unless the document is on
    // that machine already.
    icon =
        toolTipIcon(!target.machine.isEmpty() &&
                            target.machine.compare(mdv::machineOf(m_filePath),
                                                   Qt::CaseInsensitive) != 0
                        ? Codicon::LinkExternal
                        : Codicon::File,
                    tipFont, m_browser->devicePixelRatioF());
    break;
  case mdv::LinkTarget::Kind::Internal:
  case mdv::LinkTarget::Kind::None:
    return {};
  }
  // Divisions, which have no space between them as paragraphs do, and each
  // one line: left to itself a tooltip wraps where it likes.
  const QString oneLine =
      QStringLiteral("<div style=\"white-space:pre; font-size:%1pt\">%2</div>")
          .arg(QString::number(tipFont.pointSizeF(), 'f', 1));
  QString goesTo = oneLine.arg(
      icon.isEmpty() ? line : icon + QStringLiteral("&nbsp;") + line);
  // What the document's author says of the link goes first, and where it
  // goes under that.
  const QPointF inPage(position.x() + m_browser->horizontalScrollBar()->value(),
                       position.y() + m_browser->verticalScrollBar()->value());
  const QString title = m_browser->document()
                            ->documentLayout()
                            ->formatAt(inPage)
                            .toCharFormat()
                            .toolTip();
  if(title.isEmpty()) return goesTo;
  // In italics, which the address never is: a title can say anything, an
  // address of its own included, and must not pass for where the link goes.
  QFont slanted = tipFont;
  slanted.setItalic(true);
  return oneLine.arg(
             QStringLiteral("<i>%1</i>")
                 .arg(QFontMetrics(slanted)
                          .elidedText(title.simplified(), Qt::ElideRight, width)
                          .toHtmlEscaped())) +
         goesTo;
}

bool DocumentView::hasAnchor(const QString &name) const {
  return anchorPosition(name) >= 0;
}

int DocumentView::anchorPosition(const QString &name) const {
  if(name.isEmpty()) return -1;
  const QTextDocument *doc = m_browser->document();
  for(QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
    for(auto it = b.begin(); !it.atEnd(); ++it) {
      const QTextCharFormat f = it.fragment().charFormat();
      if(f.isAnchor() && f.anchorNames().contains(name))
        return it.fragment().position();
    }
  }
  return -1;
}

bool DocumentView::goToPlace(const QString &name) {
  // A note is not on the page until the panel of notes is open. It is
  // opened first, as a link to the note from inside the page opens it.
  if(footnoteAt(name)) setFootnotesExpanded(true);
  const int position = anchorPosition(name);
  if(position < 0) return false;
  // By where it is in the text, which waits for the page to be laid out:
  // a document that was loaded a moment ago has no heights to scroll by.
  scrollToAnchor(position);
  m_pendingPlace = name;
  tryApplyAnchor();
  return true;
}

void DocumentView::scrollToHeading(const QString &anchorId) {
  // A name that isn't in the document (a stale [link](#old-name), an outline
  // entry from before a reload) leaves the reader where they are — without
  // the check, QTextBrowser::scrollToAnchor throws them back to the top.
  if(!hasAnchor(anchorId)) return;
  // Same path an in-document #anchor click takes; QTextBrowser brings the
  // named anchor to the top of the viewport.
  jumpToAnchor(anchorId);
}

void DocumentView::jumpToAnchor(const QString &name) {
  m_vbar->jumpBy([this, &name] {
    m_browser->scrollToAnchor(name);
  });
}

void DocumentView::rebuildHeadingPositions() const {
  m_headingY.clear();
  // The Properties panel opens the page, so it is what the reader is in until
  // the first heading.
  if(propertiesShown()) m_headingY.append({propertiesOutlineId(), 0});
  QTextDocument *doc = m_browser->document();
  QAbstractTextDocumentLayout *lay = doc->documentLayout();

  for(QTextBlock b = doc->begin(); b != doc->end(); b = b.next()) {
    if(b.blockFormat().headingLevel() <= 0) continue;
    // The slug we injected lands on the heading's first text fragment as an
    // anchor name (verified against Qt's rich-text importer).
    QString id;
    for(QTextBlock::iterator it = b.begin(); !it.atEnd(); ++it) {
      const QStringList names = it.fragment().charFormat().anchorNames();
      if(!names.isEmpty()) {
        id = names.first();
        break;
      }
    }
    if(id.isEmpty()) continue;
    m_headingY.append({id, lay->blockBoundingRect(b).y()});
  }
  // Blocks iterate top-to-bottom, so m_headingY is already sorted by y.
  m_headingYDirty = false;
}

QString DocumentView::currentHeadingId() const {
  if(m_headingYDirty) rebuildHeadingPositions();
  if(m_headingY.isEmpty()) return {};

  // The current section is the last heading above a reading line. In the
  // middle of a document the line sits a quarter of the way down the window,
  // so a heading takes over once its section is where the reader is looking.
  // At the ends the line slides to the edge, so the first and last headings
  // can be current even when the sections around them are too short to cross
  // a fixed line: at the top it starts at the top edge and moves down as the
  // page scrolls; near the end it moves down to the bottom edge as the
  // remaining scroll runs out.
  //
  // The scrollbar value maps to document-y, but laid-out blocks start at the
  // document's top margin, so offset by that margin too (plus 1 so a heading
  // exactly at the line counts).
  //
  // During a jump the reader is as good as at the far end of it.
  const qreal height = m_browser->viewport()->height();
  constexpr qreal kReadingLine = 0.25;
  // A document that overflows by less than a window has no middle: the line
  // goes straight from the top edge to the bottom edge across the scroll.
  // Otherwise it rises over the first quarter-window of scroll and falls
  // over the last three quarters, which never overlap.
  const qreal value = m_vbar->destination();
  const qreal max = m_vbar->maximum();
  const qreal quarter = height * kReadingLine;
  qreal line = 0;
  if(max > 0 && max < height) {
    line = height * value / max;
  } else if(max > 0) {
    line = qMin(value, quarter) +
           qMax<qreal>(0, value - (max - (height - quarter)));
  }
  const qreal probe =
      value + m_browser->document()->documentMargin() + 1.0 + line;
  QString current;
  for(const auto &[id, y] : std::as_const(m_headingY)) {
    if(y > probe) break;
    current = id;
  }
  return current;
}

void DocumentView::onScrolled() {
  if(!m_vbar->isJumping()) updateCurrentHeading();
}

void DocumentView::updateCurrentHeading() {
  m_headingCheckHeight = m_browser->viewport()->height();
  const QString id = currentHeadingId();
  if(id == m_lastHeadingId) return;
  m_lastHeadingId = id;
  emit currentHeadingChanged(id);
}

void DocumentView::applyOutlineArrangement() {
  // insertWidget moves an existing child, so calling it for both each time
  // re-establishes the left/right order. The browser stretches; the outline
  // keeps its width on resize (the user can still drag the handle).
  if(m_outlineSide == OutlineSide::Left) {
    m_splitter->insertWidget(0, m_outline);
    m_splitter->insertWidget(1, m_browser);
  } else {
    m_splitter->insertWidget(0, m_browser);
    m_splitter->insertWidget(1, m_outline);
  }
  const int outlineIdx = m_outlineSide == OutlineSide::Left ? 0 : 1;
  m_splitter->setStretchFactor(outlineIdx, 0);
  m_splitter->setStretchFactor(1 - outlineIdx, 1);
  m_splitter->setSizes(m_outlineSide == OutlineSide::Left
                           ? QList<int>{m_outlineWidth, 1 << 20}
                           : QList<int>{1 << 20, m_outlineWidth});
}

void DocumentView::setOutlineVisible(bool on) {
  if(m_outlineVisible == on) return;
  if(!on && m_outline->width() > 0) m_outlineWidth = m_outline->width();
  m_outlineVisible = on;
  m_outline->setVisible(on && !m_pageOnly);
  if(on) applyOutlineArrangement();  // restore the panel's splitter share

  // Visibility is per-document runtime state — the "show outline by default"
  // preference governs new documents, so a toggle here doesn't move it. The
  // dragged width is still worth remembering globally.
  QSettings().setValue(QStringLiteral("outline/width"), m_outlineWidth);

  emit outlineVisibilityChanged(on);
}

void DocumentView::setPageOnly(bool on) {
  if(m_pageOnly == on) return;
  if(on) m_frameShape = m_browser->frameShape();
  m_pageOnly = on;

  m_outline->setVisible(m_outlineVisible && !on);
  if(m_outlineVisible && !on) applyOutlineArrangement();
  m_browser->setFrameShape(on ? QFrame::NoFrame : QFrame::Shape(m_frameShape));
  const auto policy = on ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded;
  m_browser->setVerticalScrollBarPolicy(policy);
  m_browser->setHorizontalScrollBarPolicy(policy);
  for(OverlayScrollBar *bar : std::as_const(m_overlayBars)) bar->setActive(on);
}

void DocumentView::toggleOutlineSide() {
  // Capture the live (possibly user-dragged) width before re-arranging, so
  // applyOutlineArrangement() re-applies that width instead of snapping back
  // to the remembered default.
  if(m_outline->width() > 0) m_outlineWidth = m_outline->width();
  m_outlineSide = m_outlineSide == OutlineSide::Left ? OutlineSide::Right
                                                     : OutlineSide::Left;
  m_outline->setSide(m_outlineSide);
  applyOutlineArrangement();
  QSettings().setValue(QStringLiteral("outline/side"),
                       m_outlineSide == OutlineSide::Right ? 1 : 0);
}

void DocumentView::watchLayout() {
  m_laidOutSize = {};
  connect(m_browser->document()->documentLayout(),
          &QAbstractTextDocumentLayout::documentSizeChanged, this,
          &DocumentView::onLaidOut);
}

void DocumentView::onLaidOut() {
  m_headingYDirty = true;
  // What follows asks where things are, which has Qt finish the layout on the
  // spot. That is wasted on one about to be done over: a page with no tab to
  // give it a size yet, or in the middle of a zoom. A reload needs it finished
  // anyway, to keep the reader's place.
  m_layoutUnseen = m_restyling || !(m_shown || m_reloading);
  if(m_layoutUnseen) return;

  // Heading positions moved; recompute so the outline highlight tracks reflow
  // (and lands on the top section after first layout). Qt reports the size
  // again at the end of a layout. With nothing moved, a heading clicked in the
  // outline stays the current one.
  const QSizeF size = m_browser->document()->documentLayout()->documentSize();
  if(size != std::exchange(m_laidOutSize, size)) onScrolled();
  // Code blocks moved too; re-seat the copy button under the pointer.
  updateCopyButtonFromCursor();
  resyncScrollRange();
}

std::unique_ptr<QTextDocument>
DocumentView::makePage(const QString &html) const {
  // Put together out of sight and then swapped in, so that it is laid out once.
  // Changed in place, the page is laid out again for each step: as it is
  // filled, when the tab width is set, and when the headings are sized.
  const QTextDocument *now = m_browser->document();
  auto page = std::make_unique<QTextDocument>(m_browser);
  page->setUndoRedoEnabled(false);
  page->setDefaultStyleSheet(now->defaultStyleSheet());
  page->setDefaultFont(now->defaultFont());
  page->setDocumentMargin(now->documentMargin());
  page->setDefaultTextOption(now->defaultTextOption());
  page->setHtml(html);
  mdv::refuseRemoteImages(page.get());
  applyHeadingSizes(page.get());
  return page;
}

void DocumentView::showRendered(const mdv::RenderResult &rendered) {
  m_properties = rendered.properties;
  m_footnotes = rendered.footnotes;
  m_bodyHtml = m_properties.isEmpty() && m_footnotes.isEmpty() ? QString()
                                                               : rendered.html;
  m_pageHtml = pageHtml(rendered.html);
  flash(0, 0);  // it was in the old page

  const QPointer<QTextDocument> old = m_browser->document();
  QTextDocument *page = makePage(m_pageHtml).release();
  m_images.clear();
  noteImages(page);
  m_browser->setExtraSelections({});  // Find's, which point into the old one
  m_browser->setDocument(page);
  delete old;  // Qt only does this for the one the browser came with
  watchLayout();
  watchForCounting();
  m_propertiesLength = propertiesLength();
}

bool DocumentView::updateRendered(const mdv::RenderResult &rendered) {
  if(m_pageHtml.isEmpty()) return false;
  m_properties = rendered.properties;
  m_footnotes = rendered.footnotes;
  m_bodyHtml = m_properties.isEmpty() && m_footnotes.isEmpty() ? QString()
                                                               : rendered.html;
  const QString html = pageHtml(rendered.html);
  flash(0, 0);  // its place may be another now
  // A page keeps the images it has loaded, so one that is new on disk takes a
  // new page.
  if(imagesChanged()) return false;

  // Qt lays a long page out in steps, and takes a change made partway through
  // for the end of the job.
  QTextDocument *page = m_browser->document();
  page->documentLayout()->blockBoundingRect(page->lastBlock());
  const bool updated =
      mdv::patchPage(page, m_pageHtml, html, [this](const QString &part) {
        return makePage(part);
      });
  if(!updated) return false;
  m_pageHtml = html;
  noteImages(page);
  applyTabWidth(page);  // the first code block may have come or gone
  m_propertiesLength = propertiesLength();
  return true;
}

bool DocumentView::imagesChanged() const {
  for(auto it = m_images.cbegin(); it != m_images.cend(); ++it)
    if(versionOnDisk(it.key()) != it.value()) return true;
  return false;
}

void DocumentView::noteImages(const QTextDocument *page) {
  // From the page itself, which has every image it shows, however the HTML
  // spelled it. Those already noted stay: the page still has them, even if
  // they aren't on it just now.
  for(const auto all = page->allFormats(); const QTextFormat &format : all) {
    for(int property :
        {QTextFormat::ImageName, QTextFormat::BackgroundImageUrl}) {
      const QString name = format.stringProperty(property);
      if(!name.isEmpty() && !m_images.contains(name))
        m_images.insert(name, versionOnDisk(name));
    }
  }
}

QString DocumentView::versionOnDisk(const QString &image) const {
  const QDir folder = QFileInfo(m_filePath).dir();
  const QUrl url(image);
  // Never shown, so never looked for: asking about it would be the same
  // call on that machine.
  if(mdv::namesAnotherMachine(image)) return {};
  QString out;
  // As it stands, and as an address, with "%20" for a space.
  for(const QString &path :
      {image, url.isLocalFile() ? url.toLocalFile() : url.path()}) {
    const QFileInfo file(folder, path);
    out += QStringLiteral("%1 %2 ")
               .arg(file.lastModified().toMSecsSinceEpoch())
               .arg(file.size());
  }
  return out;
}

void DocumentView::updateOutline() {
  QList<mdv::Heading> rows = m_headings;
  // The panel scrolls away with the page, so it gets a row to come back by.
  // Its level is deeper than any heading's, so that none nests under it.
  if(propertiesShown())
    rows.prepend(
        {.level = 7, .text = tr("Properties"), .id = propertiesOutlineId()});
  m_outline->setHeadings(rows);
  // Rebuilding the tree drops its highlight, and the scroll-spy has usually
  // already announced the current heading for this content (during the
  // setHtml that preceded this) — to a tree that didn't have the row yet.
  // It won't announce the same id twice, so put the highlight back here;
  // otherwise the outline stays unmarked until the reader scrolls into a
  // different section.
  if(m_shown || m_reloading) {
    m_lastHeadingId = currentHeadingId();
    m_outline->setCurrentHeading(m_lastHeadingId);
    return;
  }
  // Just opened, that can wait for the page to be shown, at its real size.
  m_lastHeadingId.clear();
  m_laidOutSize = {};
  m_layoutUnseen = true;
}

namespace {

// One part of a path of keys. "/" and "%" are spelled out so that a key with
// them in it can't be mistaken for two.
QString pathPart(const QString &key) {
  return QString(key)
      .replace(u'%', QLatin1String("%25"))
      .replace(u'/', QLatin1String("%2F"));
}

// What a list item is called next to its expander: its first value.
QString itemLabel(const mdv::Property &item) {
  if(item.children.isEmpty()) return item.value;
  const mdv::Property &first = item.children.first();
  const bool plain =
      first.children.isEmpty() && !first.raw && !first.value.contains(u'\n');
  // An item that is itself a list has items with no keys: its first value
  // alone, with no ": " before it.
  if(first.key.isEmpty()) return plain ? first.value : QString();
  return plain ? first.key + QStringLiteral(": ") + first.value : first.key;
}

}  // namespace

QString DocumentView::propertyTreeHtml(const QList<mdv::Property> &properties,
                                       bool list, const QString &path,
                                       int depth) const {
  // One line each. An object, or an object in a list, is a line of its own
  // with an expander; open, its lines follow, one step in. A step is about
  // the width of the expander, so an object's lines start under its name, and
  // a plain value lines up with the names of objects beside it.
  constexpr double step = 1.45;
  const auto line = [](double em) {
    return QStringLiteral("<p style=\"margin-left:%1em\">").arg(em);
  };
  const QString indent = line(depth * step);
  const QString leaf = line((depth + 1) * step);
  QString html;
  for(qsizetype i = 0; i < properties.size(); ++i) {
    const mdv::Property &p = properties.at(i);
    const QString key = p.key.toHtmlEscaped();
    if(!p.children.isEmpty()) {
      const QString here =
          path + u'/' + (list ? QStringLiteral("#%1").arg(i) : pathPart(p.key));
      const bool open = m_openProperties.contains(here);
      const QString label =
          list ? itemLabel(p).toHtmlEscaped()
               : QStringLiteral("<span class=\"key\">%1</span>").arg(key);
      // All at once: the link is percent-encoded, and a later arg() would
      // take its "%2F" for a place to fill.
      html += indent +
              QStringLiteral("<a href=\"%1\">%2&nbsp;%3 (%4)</a></p>")
                  .arg(propertyToggleUrl(here).toString(QUrl::FullyEncoded),
                       chevronHtml(open), label,
                       QString::number(p.children.size()));
      if(open) html += propertyTreeHtml(p.children, p.list, here, depth + 1);
    } else if(list) {
      html += leaf + p.value.toHtmlEscaped() + QStringLiteral("</p>");
    } else if(p.raw) {
      html += leaf +
              QStringLiteral("<span class=\"key\">%1:</span></p>").arg(key) +
              QStringLiteral("<p class=\"raw\" style=\"margin-left:%1em\">")
                  .arg((depth + 2) * step) +
              p.value.toHtmlEscaped() + QStringLiteral("</p>");
    } else {
      html += leaf +
              QStringLiteral("<span class=\"key\">%1:</span> ").arg(key) +
              p.value.toHtmlEscaped() + QStringLiteral("</p>");
    }
  }
  return html;
}

QString DocumentView::propertiesHtml() const {
  if(!propertiesShown()) return {};

  // Part of the page rather than a widget above it, so it scrolls away with
  // the text and follows the theme, the fonts and the zoom. Styled by
  // table.properties in content.qss.template.
  // Front matter that couldn't be read is one keyless property, its text as
  // written: no count, and the text across both columns.
  const bool asWritten = m_properties.size() == 1 &&
                         m_properties.first().key.isEmpty() &&
                         m_properties.first().raw;
  QString html =
      QStringLiteral(
          "<table class=\"properties\" width=\"100%\"><tr>"
          "<th colspan=\"2\"><a href=\"%1\">%2&nbsp;%3</a></th></tr>")
          .arg(propertiesToggleUrl().toString(),
               chevronHtml(m_propertiesExpanded),
               (asWritten ? tr("Properties")
                          : tr("Properties (%1)").arg(m_properties.size()))
                   .toHtmlEscaped());
  if(m_propertiesExpanded) {
    for(const mdv::Property &p : m_properties) {
      if(asWritten) {
        html += QStringLiteral("<tr><td class=\"value\" colspan=\"2\">"
                               "<p class=\"raw\">") +
                p.value.toHtmlEscaped() + QStringLiteral("</p></td></tr>");
        continue;
      }
      if(!p.children.isEmpty()) {
        // A nested object, or a list of them: a tree across both columns.
        html += QStringLiteral("<tr><td class=\"tree\" colspan=\"2\">") +
                propertyTreeHtml({p}, false, QString(), 0) +
                QStringLiteral("</td></tr>");
        continue;
      }
      html +=
          QStringLiteral("<tr><td class=\"key\">") + p.key.toHtmlEscaped() +
          (p.raw ? QStringLiteral("</td><td class=\"value\"><p class=\"raw\">")
                 : QStringLiteral("</td><td class=\"value\"><p>")) +
          p.value.toHtmlEscaped() + QStringLiteral("</p></td></tr>");
    }
  }
  return html + QStringLiteral("</table>");
}

int DocumentView::propertiesLength() const {
  if(!propertiesShown()) return 0;
  const QList<QTextFrame *> frames =
      m_browser->document()->rootFrame()->childFrames();
  return frames.isEmpty() ? 0 : frames.first()->lastPosition() + 1;
}

void DocumentView::refreshProperties() {
  if(m_properties.isEmpty()) return;

  // The panel sits above the text, so a reader further down is moved along by
  // exactly as much as their text was. One who can still see the panel is at
  // the top: leave the scroll alone and the bar stays under the pointer.
  QTextDocument *doc = m_browser->document();
  QAbstractTextDocumentLayout *lay = doc->documentLayout();
  QScrollBar *vbar = m_browser->verticalScrollBar();
  const auto blockY = [doc, lay](int position) {
    return lay->blockBoundingRect(doc->findBlock(position)).y();
  };
  const int scroll = vbar->value();
  const int anchor = topAnchor();
  const bool inText = scroll > 0 && anchor >= m_propertiesLength;
  // Characters from the end of the page, which the panel doesn't change.
  const int fromEnd = doc->characterCount() - anchor;
  const qreal offset = inText ? scroll - blockY(anchor) : 0;

  hideCopyButton();
  flash(0, 0);
  m_pageHtml = pageHtml(m_bodyHtml);
  m_browser->setHtml(m_pageHtml);
  applyHeadingSizes(m_browser->document());
  m_headingYDirty = true;
  m_propertiesLength = propertiesLength();

  const int target =
      inText ? qRound(blockY(doc->characterCount() - fromEnd) + offset)
             : scroll;
  // Finish the layout and give the scrollbar its real range now, so the
  // position isn't clamped to an estimate (see resyncScrollRange).
  emit lay->documentSizeChanged(lay->documentSize());
  vbar->setValue(target);
  onScrolled();

  // Match offsets moved too; rebuild if searching, without scrolling to a
  // match the reader may have moved on from.
  if(m_findBar->isVisible()) runFind(/*reveal=*/false);
}

void DocumentView::setPropertiesVisible(bool on) {
  if(m_propertiesVisible == on) return;
  m_propertiesVisible = on;
  refreshProperties();
  if(hasProperties()) updateOutline();  // its row comes and goes with it
  emit propertiesChanged();
}

void DocumentView::setOpenProperties(const QSet<QString> &paths) {
  if(m_openProperties == paths) return;
  m_openProperties = paths;
  if(propertiesShown() && m_propertiesExpanded) refreshProperties();
}

void DocumentView::setPropertiesExpanded(bool on) {
  if(m_propertiesExpanded == on) return;
  m_propertiesExpanded = on;
  if(m_propertiesVisible) refreshProperties();
}

QString DocumentView::pageHtml(const QString &body) const {
  return propertiesHtml() + body + footnotesHtml();
}

QString DocumentView::footnotesHtml() const {
  if(m_footnotes.isEmpty()) return {};

  // Part of the page, as the Properties panel is, and at its other end: the
  // bar says the document has notes, and the notes are behind it. Styled by
  // table.footnotes in content.qss.template.
  QString html =
      QStringLiteral(
          "<table class=\"footnotes\" width=\"100%\"><tr>"
          "<th colspan=\"2\"><a href=\"%1\">%2&nbsp;%3</a></th></tr>")
          .arg(footnotesToggleUrl().toString(),
               chevronHtml(m_footnotesExpanded),
               tr("Footnotes (%1)").arg(m_footnotes.size()).toHtmlEscaped());
  if(m_footnotesExpanded) {
    for(const mdv::Footnote &note : m_footnotes) {
      // Each mark has its way back, after the note.
      QString back;
      for(const QString &mark : note.marks)
        back += QStringLiteral(" <a class=\"back\" href=\"#%1\">%2</a>")
                    .arg(mark, QStringLiteral("\u21A9\uFE0E"));
      html +=
          QStringLiteral(
              "<tr><td class=\"number\" width=\"1\"><a name=\"%1\">%2.</a></td>"
              "<td class=\"note\"><p>%3%4</p></td></tr>")
              .arg(note.id, QString::number(note.number), note.html, back);
    }
  }
  return html + QStringLiteral("</table>");
}

QTextTable *DocumentView::footnotesTable() const {
  if(m_footnotes.isEmpty()) return nullptr;
  const QList<QTextFrame *> frames =
      m_browser->document()->rootFrame()->childFrames();
  return frames.isEmpty() ? nullptr : qobject_cast<QTextTable *>(frames.last());
}

QString DocumentView::linkAt(const QPoint &viewportPos) const {
  QString under = m_browser->anchorAt(viewportPos);
  if(!under.isEmpty() || m_footnotes.isEmpty()) return under;
  // A footnote's number is a raised digit or two, a few pixels each way: a
  // small thing to point at. Around it, by a third of a line of the page's
  // text, is taken for it too.
  const int reach =
      qRound(QFontMetricsF(m_browser->document()->defaultFont()).height() / 3);
  for(const int dy : {0, -reach, reach})
    for(const int dx : {-reach, reach, 0}) {
      const QString near = m_browser->anchorAt(viewportPos + QPoint(dx, dy));
      if(near.startsWith(QLatin1Char('#')) && footnoteAt(near.mid(1)))
        return near;
    }
  return {};
}

const mdv::Footnote *DocumentView::footnoteAt(const QString &id) const {
  for(const mdv::Footnote &note : m_footnotes)
    if(note.id == id) return &note;
  return nullptr;
}

void DocumentView::refreshFootnotes() {
  if(m_footnotes.isEmpty()) return;
  QScrollBar *vbar = m_browser->verticalScrollBar();
  const int scroll = vbar->value();

  hideCopyButton();
  flash(0, 0);
  m_pageHtml = pageHtml(m_bodyHtml);
  m_browser->setHtml(m_pageHtml);
  QTextDocument *doc = m_browser->document();
  // A picture in a note is first loaded when its note is first shown: its
  // version on disk is noted now, for a reload to find it changed by.
  noteImages(doc);
  applyHeadingSizes(doc);
  m_headingYDirty = true;
  m_propertiesLength = propertiesLength();
  // Finish the layout and give the scrollbar its real range now, so the
  // position isn't clamped to an estimate (see resyncScrollRange).
  QAbstractTextDocumentLayout *lay = doc->documentLayout();
  emit lay->documentSizeChanged(lay->documentSize());
  vbar->setValue(scroll);
  onScrolled();
  if(m_findBar->isVisible()) runFind(/*reveal=*/false);
}

void DocumentView::setFootnotesExpanded(bool on) {
  if(m_footnotesExpanded == on) return;
  m_footnotesExpanded = on;
  refreshFootnotes();
}

std::pair<int, int> DocumentView::placeOf(const QString &name) const {
  const QTextDocument *doc = m_browser->document();
  for(QTextBlock b = doc->begin(); b.isValid(); b = b.next())
    for(auto it = b.begin(); !it.atEnd(); ++it)
      if(const QTextFragment part = it.fragment();
         part.charFormat().anchorNames().contains(name))
        return {part.position(), part.position() + part.length()};
  return {-1, -1};
}

QString DocumentView::textBeforeMark(const QString &mark) const {
  const int at = placeOf(mark).first;
  if(at < 0) return {};
  const QTextBlock block = m_browser->document()->findBlock(at);
  // Its paragraph up to the mark, without the numbers of other footnotes
  // and without mdv's icons, which are letters of a font of their own.
  QString before;
  for(auto it = block.begin(); !it.atEnd(); ++it) {
    const QTextFragment part = it.fragment();
    if(part.position() >= at) break;
    if(part.charFormat().isAnchor() &&
       footnoteAt(part.charFormat().anchorHref().mid(1)))
      continue;
    for(const QString all = part.text(); const QChar c : all)
      if(c.category() != QChar::Other_PrivateUse) before += c;
  }
  before = before.simplified();
  // The last of it: the words next to the mark are the ones that say which
  // mark it is.
  constexpr qsizetype kEnough = 60;
  if(before.size() <= kEnough) return before;
  const qsizetype from = before.indexOf(u' ', before.size() - kEnough);
  return QChar(0x2026) +
         before.mid(from < 0 ? before.size() - kEnough : from + 1);
}

bool DocumentView::goToFootnote(const QString &place) {
  const auto named = [this](const QString &name) {
    return placeOf(name);
  };

  if(footnoteAt(place)) {
    setFootnotesExpanded(true);
    const auto [from, to] = named(place);
    const QTextTable *notes = footnotesTable();
    if(from < 0 || !notes) return true;
    jumpToAnchor(place);
    // The whole note, number and all: its row of the panel.
    const int row = notes->cellAt(from).row();
    flash(notes->cellAt(row, 0).firstPosition(),
          notes->cellAt(row, 1).lastPosition(), row);
    return true;
  }
  // The way back, to a mark: only a note's own arrow goes to one.
  const bool isMark =
      std::ranges::any_of(m_footnotes, [&place](const mdv::Footnote &note) {
        return note.marks.contains(place);
      });
  if(!isMark) return false;
  if(const auto [from, to] = named(place); from >= 0) {
    jumpToAnchor(place);
    flash(from, to);
  }
  return true;
}

void DocumentView::flash(int from, int to, int row) {
  if(from == m_flashFrom && to == m_flashTo && row == m_flashRow) return;
  lightRow(false);
  m_flashFrom = from;
  m_flashTo = to;
  m_flashRow = row;
  if(to > from) m_flashTimer->start();
  else m_flashTimer->stop();
  lightRow(true);
  applyFindHighlights();
}

QColor DocumentView::flashColour() const {
  QColor lit(
      ContentTheme::active().color(QStringLiteral("heading.foreground")));
  if(!lit.isValid()) lit = m_browser->palette().color(QPalette::Highlight);
  lit.setAlpha(0x50);
  return lit;
}

void DocumentView::lightRow(bool on) {
  QTextTable *notes = footnotesTable();
  if(m_flashRow < 0 || !notes || m_flashRow >= notes->rows()) return;
  // The cells' own background, which fills the row from edge to edge; a
  // selection would light only the letters. It is the page's looks that
  // change and not its text, so nothing is counted or searched again.
  const QSignalBlocker quiet(m_browser->document());
  for(int column = 0; column < notes->columns(); ++column) {
    QTextTableCell cell = notes->cellAt(m_flashRow, column);
    QTextCharFormat format = cell.format();
    if(on) format.setBackground(flashColour());
    else format.clearBackground();
    cell.setFormat(format);
  }
  m_browser->viewport()->update();
}

int DocumentView::topAnchor() const {
  // cursorForPosition uses viewport coordinates; (0, 0) is the top-left
  // of the visible area, so its position is the character offset where
  // the user is currently scrolled to.
  return m_browser->cursorForPosition(QPoint(0, 0)).position();
}

void DocumentView::scrollToAnchor(int position) {
  m_pendingAnchor = position;
  m_pendingPlace.clear();

  if(m_pendingScrollConn) {
    QObject::disconnect(m_pendingScrollConn);
    m_pendingScrollConn = {};
  }

  // Listen to every rangeChanged until the window quiets — layout can
  // happen in multiple passes (initial estimate, then refinements once
  // tables/code blocks measure themselves), and the right block y is
  // whatever the *last* pass produces.
  m_pendingScrollConn =
      connect(m_browser->verticalScrollBar(), &QAbstractSlider::rangeChanged,
              this, [this](int, int) {
                tryApplyAnchor();
                m_pendingAnchorTimer->start(300);
              });

  tryApplyAnchor();
  m_pendingAnchorTimer->start(300);
}

void DocumentView::dropPendingAnchor() {
  m_pendingAnchorTimer->stop();
  if(m_pendingScrollConn) {
    QObject::disconnect(m_pendingScrollConn);
    m_pendingScrollConn = {};
  }
  m_pendingAnchor = -1;
  m_pendingPlace.clear();
}

bool DocumentView::tryApplyAnchor() {
  if(m_pendingAnchor < 0) return true;

  QTextDocument *doc = m_browser->document();
  const int charCount = doc->characterCount();
  if(charCount <= 1) return false;

  const int pos = std::min(m_pendingAnchor, std::max(0, charCount - 1));
  QTextCursor cursor(doc);
  cursor.setPosition(pos);
  QTextBlock block = cursor.block();
  if(!block.isValid()) return false;

  const QRectF rect = doc->documentLayout()->blockBoundingRect(block);
  const QSizeF docSize = doc->size();

  // QRectF::isValid accepts (0,0,0,0); explicitly require a non-zero
  // block height before trusting the geometry. An unlaid block returns
  // a zero rect and we'd otherwise snap to y=0.
  if(m_pendingAnchor > 0 && (docSize.height() <= 0 || rect.height() <= 0)) {
    return false;
  }

  // Move the text cursor to the anchor too, so Qt's "keep cursor
  // visible" behavior on focus / show events doesn't yank the scroll
  // back to wherever the cursor was previously parked. Selected text stays
  // selected, though: going full screen doesn't change the page.
  if(!m_browser->textCursor().hasSelection()) m_browser->setTextCursor(cursor);
  // blockBoundingRect is in document coordinates, where content starts at
  // y == documentMargin (the top margin sits above the first block). The
  // scrollbar value is the document-y shown at the top of the viewport, so a
  // block lands at the top when value == blockY - documentMargin — the same
  // relation currentHeadingId() inverts for scroll-spy. Without subtracting the
  // margin we overshoot by it on every restore; it's only visible at the very
  // top, where it scrolls the top margin out of view (restoring anchor 0 would
  // otherwise land at documentMargin instead of 0).
  if(m_pendingPlace.isEmpty()) {
    const int target = static_cast<int>(rect.y() - doc->documentMargin());
    m_browser->verticalScrollBar()->setValue(target);
  } else {
    // A named place goes where following a link to it would put it, which
    // is not quite where its block starts.
    m_browser->scrollToAnchor(m_pendingPlace);
  }

  // Do not clear m_pendingAnchor or disconnect here — the timer manages
  // the lifetime of the re-apply window so later layout passes can
  // refine the position.
  return true;
}

void DocumentView::onContextMenuRequested(const QPoint &pos) {
  // Start from QTextBrowser's standard menu (Copy / Select All / link
  // commands if pos is over a link). The Properties bar is a link only
  // internally, so there it's the menu for plain text.
  // `pos` is a point in the viewport. The menu is asked for by a point on
  // the page, which is further down by as much as the page is scrolled.
  const QPoint onPage = pos + QPoint(m_browser->horizontalScrollBar()->value(),
                                     m_browser->verticalScrollBar()->value());
  // A branch of the Properties tree is the same: its link opens and closes
  // it, and is nothing to copy.
  const bool ownLink =
      isOnPropertiesBar(pos) || isOnFootnotesBar(pos) ||
      QUrl(m_browser->anchorAt(pos)).scheme() == QLatin1String("mdv");
  QMenu *menu = ownLink ? m_browser->createStandardContextMenu()
                        : m_browser->createStandardContextMenu(onPage);

  // Walk up to find our containing group and let it append the same
  // Pin/Watch/Split/Close items the tab context menu shows.
  EditorGroup *group = nullptr;
  for(QWidget *w = parentWidget(); w; w = w->parentWidget()) {
    group = qobject_cast<EditorGroup *>(w);
    if(group) break;
  }
  if(group) {
    menu->addSeparator();
    group->populateTabContextMenu(menu, this);
  }
  // With the menu bar gone, a way back for anyone who doesn't know the key.
  if(window()->isFullScreen()) {
    menu->addSeparator();
    connect(menu->addAction(tr("Leave &Full Screen")), &QAction::triggered,
            window(), [w = window()] {
              w->setWindowState(w->windowState() & ~Qt::WindowFullScreen);
            });
  }

  menu->exec(m_browser->viewport()->mapToGlobal(pos));
  delete menu;
}

QString DocumentView::displayName() const {
  if(m_filePath.isEmpty()) return tr("(untitled)");
  if(m_filePath == QLatin1String(AboutDialog::noticesPath()))
    return tr("Third-party notices");
  if(isBundled()) return tr("Help");
  return QFileInfo(m_filePath).fileName();
}

void DocumentView::setPinned(bool on) {
  if(m_pinned == on) return;
  m_pinned = on;
  emit pinnedChanged(on);
}

void DocumentView::setWatching(bool on) {
  if(m_watching == on) return;
  m_watching = on;
  if(!on) {
    m_reloadTimer->stop();  // cancel any reload queued in the debounce
    m_changeWaiting.invalidate();
    setFileFlags(false, false);
  }
  armWatch();
}

DocumentView::FileState DocumentView::fileState() const {
  if(m_deleted) return FileState::Deleted;
  return m_updatedUnseen ? FileState::Updated : FileState::Normal;
}

void DocumentView::setFileFlags(bool updatedUnseen, bool deleted) {
  const FileState before = fileState();
  m_updatedUnseen = updatedUnseen;
  m_deleted = deleted;
  if(fileState() != before) emit fileStateChanged();
}

void DocumentView::noteText(const QString &text) {
  // A file saved without a change isn't an update.
  const bool changed = text != m_text;
  m_text = text;
  if(changed && m_watching && !isVisible()) setFileFlags(true, m_deleted);
}

void DocumentView::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  m_shown = true;
  if(m_layoutUnseen) onLaidOut();
  setFileFlags(false, m_deleted);
}

void DocumentView::hideEvent(QHideEvent *event) {
  QWidget::hideEvent(event);
  m_shown = false;
}

void DocumentView::armWatch() {
  if(!m_watcher) return;
  // Clear the current path, then re-add if we should be watching. (removePaths
  // on an empty list is a no-op; an atomic save drops the path, so re-arming
  // after each reload re-points us at the new inode.)
  const QStringList watched = m_watcher->files() + m_watcher->directories();
  if(!watched.isEmpty()) m_watcher->removePaths(watched);
  m_foldersAbove.clear();
  if(!m_watching || m_filePath.isEmpty() || isBundled()) return;

  const bool exists = QFileInfo::exists(m_filePath);
  setFileFlags(m_updatedUnseen, !exists);
  // The stamp first: a change between the two is then either reported by the
  // watch or shows as a stamp that no longer fits.
  m_watchedStamp = exists ? FileStamp::of(m_filePath) : FileStamp();
  if(exists) m_watcher->addPath(m_filePath);

  // The folders above the file are watched as well, all the way up, for two
  // things the watch on the file can't tell us.
  //
  // One is a folder above it being renamed or moved: the file is then gone
  // from its path, though nothing happened to the file itself, so no change
  // is reported for it. The folder that held the renamed one does report it.
  //
  // The other is the file coming back while it can't be watched. Either it is
  // gone — deleted, or between the "delete" and the "write a fresh one" of an
  // editor that saves that way — or it is there but unreadable (the system
  // refuses to watch a file we may not read). Without its folder under watch
  // the document never updated again.
  //
  // A third comes with those: a folder swapped for another of the same name.
  // The path leads to a file throughout, but to a different one, and the
  // watch stays with the one it was put on.
  //
  // onDirectoryChanged sorts out which of these, if any, a change was.
  m_foldersAbove = foldersAbove();
  if(!m_foldersAbove.isEmpty()) m_watcher->addPaths(m_foldersAbove);
}

DocumentView::FileStamp DocumentView::FileStamp::of(const QString &path) {
  const QFileInfo info(path);
  return {.size = info.size(),
          .modified = info.lastModified(QTimeZone::UTC),
          .changed = info.metadataChangeTime(QTimeZone::UTC),
          .born = info.birthTime(QTimeZone::UTC)};
}

QStringList DocumentView::foldersAbove() const {
  // Those that are there, and that we may read: the system refuses to watch
  // any other, and Qt says so on stderr every time it is asked.
  QStringList folders;
  QString dir = QFileInfo(m_filePath).absolutePath();
  while(true) {
    const QFileInfo info(dir);
    if(info.isDir() && info.isReadable()) folders << dir;
    const QString up = info.absolutePath();
    if(up.size() >= dir.size()) break;  // the top: it is its own parent
    dir = up;
  }
  return folders;
}

void DocumentView::onFileChanged(const QString &) {
  if(!m_watching) return;
  scheduleReload();
}

void DocumentView::scheduleReload() {
  m_reloadRetriesLeft = kReloadRetries;  // a real change: fresh retry budget

  // Coalesce the burst of events a save produces; reload once it settles. A
  // program that keeps writing never lets it settle, so don't hold out for
  // long.
  if(!m_changeWaiting.isValid()) m_changeWaiting.start();
  qint64 wait =
      std::clamp<qint64>(kReloadWithin - m_changeWaiting.elapsed(), 0, 120);

  // A document that is slow to draw gets twice that time off in between, so
  // that it can still be scrolled while it keeps changing.
  if(m_sinceRedraw.isValid())
    wait = std::max(wait, 2 * m_redrawTook - m_sinceRedraw.elapsed());
  m_reloadTimer->start(static_cast<int>(wait));
}

void DocumentView::onDirectoryChanged(const QString &path) {
  // Anything changing in any folder above the file fires this (see armWatch),
  // and most of it has nothing to do with the file.
  if(!m_watching || m_filePath.isEmpty()) return;

  if(!QFileInfo::exists(m_filePath)) {
    if(!m_deleted) {
      // Gone from its path. Not marked here, though: an editor that saves by
      // deleting the file and writing a new one is between the two right
      // now, and the tab would flash red at every save. The reload finds out
      // which it is, in its own time, and marks the file if it is gone.
      scheduleReload();
    } else if(foldersAbove() != m_foldersAbove) {
      // Known to be gone, and a folder on the way to it has come or gone:
      // watch what there is to watch now.
      armWatch();
    }
    return;
  }

  if(!m_watcher->files().isEmpty()) {
    // Under watch, and its own changes are reported for it. All that is left
    // to find out is whether the file there now is the one being watched.
    if(FileStamp::of(m_filePath) == m_watchedStamp) return;
  } else if(!m_deleted && path != QFileInfo(m_filePath).absolutePath()) {
    // There all along, but not to be read. Only its own folder says anything
    // about that.
    return;
  }
  armWatch();        // back to watching the file itself
  scheduleReload();  // and pick up its new content
}

void DocumentView::reloadFromDisk() {
  m_changeWaiting.invalidate();  // it has waited; this is its turn
  // Guard m_watching too: a reload queued in the debounce window must not fire
  // after watch was switched off (setWatching stops the timer, but this also
  // covers any other path that could leave it pending).
  if(!m_watching || m_filePath.isEmpty()) return;

  QFile file(m_filePath);
  if(!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    // Mid-save the file can be briefly unreadable (atomic rename in flight)
    // or missing altogether — bail quietly and re-arm. armWatch watches the
    // file if it exists and the folders above it either way, so a later change
    // brings us back. If the file is already there again (it reappeared
    // between the failed open and the re-arm), no further event is coming for
    // it: retry on the timer instead of waiting for one.
    //
    // Only a few times, though. A file that exists but stays unreadable (a
    // permissions change, another program holding it locked) would otherwise
    // be re-read every 120 ms for as long as the tab is open. Once the budget
    // is spent we stop and wait: armWatch has the file (and, for when it
    // can't be watched, its folder) under watch, so the next change starts
    // over with a fresh budget.
    armWatch();
    if(QFileInfo::exists(m_filePath) && m_reloadRetriesLeft > 0) {
      --m_reloadRetriesLeft;
      m_reloadTimer->start(120);
    }
    return;
  }
  // Empty, where there was text: most likely caught between the emptying and
  // the writing of a save. Give it a moment before believing it.
  if(file.size() == 0 && !m_text.isEmpty() && m_reloadRetriesLeft > 0) {
    --m_reloadRetriesLeft;
    m_reloadTimer->start(120);
    return;
  }
  showNewContent(file);
}

void DocumentView::reload() {
  if(m_filePath.isEmpty()) return;
  QFile file(m_filePath);
  if(!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    // Asked for, so say why nothing happened. The page stays as it was, and so
    // does any reload still waiting. A deleted file has dropped out of the
    // watcher, so arm it again to catch the file coming back.
    armWatch();
    QMessageBox::warning(
        this, tr("mdv"),
        tr("Couldn't reload %1:\n%2").arg(m_filePath, file.errorString()));
    return;
  }
  m_reloadTimer->stop();  // this covers any reload still waiting
  showNewContent(file);
}

void DocumentView::showNewContent(QFile &file) {
  m_reloadRetriesLeft = kReloadRetries;
  m_changeWaiting.invalidate();
  // Re-point the watcher (an atomic save dropped the path). Before reading, so
  // that a save from here on counts as a new change.
  armWatch();
  QTextStream in(&file);
  in.setEncoding(QStringConverter::Utf8);
  noteText(in.readAll());
  // Before drawing, as in loadFile(): a slow page would otherwise keep the
  // next save out for as long as it takes to draw.
  file.close();

  QElapsedTimer clock;
  clock.start();
  redraw();
  m_redrawTook = clock.elapsed();
  m_sinceRedraw.start();
}

void DocumentView::redraw(const std::function<void()> &restyle) {
  if(m_filePath.isEmpty()) {
    if(restyle) restyle();
    return;
  }

  // Capture the view state before swapping. The font — including any
  // Ctrl+wheel zoom — is left untouched, so a content-only setHtml() preserves
  // the zoom for free.
  dropPendingAnchor();
  const QScopedValueRollback reloading(m_reloading, true);
  const Place place = currentPlace();
  // A heading clicked in the outline stays the current one even where the page
  // can't scroll far enough to make it so, near the end for one.
  const QString chosen =
      m_lastHeadingId != currentHeadingId() ? m_lastHeadingId : QString();
  const int match =
      m_currentMatch < 0 ? -1 : m_matches.at(m_currentMatch).first;

  if(restyle) restyle();
  const mdv::RenderResult rendered = mdv::renderMarkdown(m_text);

  // Restate the image search path before this setHtml(), mirroring loadFile().
  // The path persists on m_browser across reloads (the same m_filePath is
  // always reloaded), so this is belt-and-suspenders today — but it keeps the
  // hot-reload self-contained, so a future change that clears or repoints the
  // search paths can't silently break image loading on reload only.
  m_browser->setSearchPaths({QFileInfo(m_filePath).absolutePath()});
  hideCopyButton();
  // Usually little has changed, and the page can be brought up to date where
  // it is. New settings change all of it.
  if(restyle || !updateRendered(rendered)) showRendered(rendered);
  m_zoomAccum = 0;  // content swap; drop any banked sub-notch zoom scroll
  m_headings = rendered.headings;
  m_headingYDirty = true;

  const QString text = m_browser->document()->toPlainText();
  const mdv::LineMap map(place.text, text);

  // If text in view went missing earlier and the reader hasn't moved since,
  // the place to go back to is the one from before that.
  bool found = false;
  if(m_lostPlace) {
    const mdv::LineMap back(m_lostPlace->text, text);
    const auto left =
        std::count_if(m_lostPlace->lines.cbegin(), m_lostPlace->lines.cend(),
                      [&](const Place::Line &l) {
                        return back.find(l.position).has_value();
                      });
    // Most of it, so that a stray line like it doesn't pull the reader away.
    if(left * 2 > m_lostPlace->lines.size()) {
      found = true;
      const Place lost = std::move(*m_lostPlace);
      m_lostPlace.reset();
      restorePlace(lost, back);
    }
  }
  if(!found) restorePlace(place, map);

  // Announced with the page in place, so the outline marks the right heading.
  emit headingsChanged();
  emit propertiesChanged();
  if(!chosen.isEmpty() && hasAnchor(chosen)) {
    m_lastHeadingId = chosen;
    m_outline->setCurrentHeading(chosen);
  }

  // Match offsets are stale against the new content; rebuild if searching,
  // staying on the same match and leaving the page where it is.
  if(m_findBar->isVisible())
    runFind(/*reveal=*/false, match < 0 ? -1 : map.nearest(match));
}

qreal DocumentView::lineY(int position) const {
  const QTextDocument *doc = m_browser->document();
  const QTextBlock block = doc->findBlock(position);
  if(!block.isValid()) return 0;
  // Asking for the rectangle lays the document out as far as this block.
  const qreal y = doc->documentLayout()->blockBoundingRect(block).y();
  const QTextLine line =
      block.layout()->lineForTextPosition(position - block.position());
  return line.isValid() ? y + line.y() : y;
}

DocumentView::Place DocumentView::currentPlace() const {
  const QTextDocument *doc = m_browser->document();
  Place place;
  place.text = doc->toPlainText();
  // In the middle of a jump, the place is where the reader asked to go.
  place.scroll = m_vbar->destination();
  place.sideways = m_browser->horizontalScrollBar()->value();
  if(const QTextCursor c = m_browser->textCursor(); c.hasSelection()) {
    place.selectionStart = c.anchor();
    place.selectionEnd = c.position();
  }

  const qreal top = place.scroll;
  const qreal bottom = top + m_browser->viewport()->height();
  for(QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
    const QRectF rect = doc->documentLayout()->blockBoundingRect(b);
    if(rect.bottom() <= top || rect.top() >= bottom) continue;
    const QTextLayout *layout = b.layout();
    for(int i = 0; i < layout->lineCount(); ++i) {
      const QTextLine line = layout->lineAt(i);
      const qreal y = rect.y() + line.y();
      if(y + line.height() <= top || y >= bottom) continue;
      place.lines.append(
          {.position = b.position() + line.textStart(), .y = y - top});
    }
  }
  return place;
}

std::optional<DocumentView::Place::Line>
DocumentView::survivor(const Place &place, const mdv::LineMap &map) {
  // A bare bracket or rule could be any of many like it, so a line with some
  // words in it is the better guide.
  const auto telling = [&](int position) {
    int letters = 0;
    for(int i = position; i < place.text.size() && letters < 3; ++i) {
      const QChar c = place.text.at(i);
      if(c == u'\n') break;
      if(c.isLetterOrNumber()) ++letters;
    }
    return letters == 3;
  };
  std::optional<Place::Line> fallback;
  for(const Place::Line &line : place.lines) {
    const auto now = map.find(line.position);
    if(!now) continue;
    if(telling(line.position))
      return Place::Line{.position = *now, .y = line.y};
    if(!fallback) fallback = Place::Line{.position = *now, .y = line.y};
  }
  return fallback;
}

void DocumentView::restorePlace(const Place &place, const mdv::LineMap &map) {
  QTextDocument *doc = m_browser->document();
  QAbstractTextDocumentLayout *lay = doc->documentLayout();
  const int end = doc->characterCount() - 1;

  const std::optional<Place::Line> line = survivor(place, map);
  const Place::Line at = line.value_or(Place::Line{
      .position =
          place.lines.isEmpty() ? 0 : map.nearest(place.lines.first().position),
      .y = 0});

  // Finish the layout and give the scrollbar its real range now, so the
  // position isn't clamped to an estimate (see resyncScrollRange) and the page
  // is never drawn anywhere else. A scrollbar coming or going changes the
  // width, which moves everything: go round again until it holds still.
  int target = -1;
  for(int i = 0; i < 4; ++i) {
    lineY(end);
    emit lay->documentSizeChanged(lay->documentSize());
    const int now =
        !line && place.scroll == 0 ? 0 : qRound(lineY(at.position) - at.y);
    if(now == target) break;
    target = now;
  }

  // The text cursor goes along: Qt scrolls to it now and then, on showing the
  // page for one. Setting it can scroll too, so this comes before the scroll.
  const auto selectionStart =
      place.selectionStart < 0 ? std::nullopt : map.find(place.selectionStart);
  const auto selectionEnd =
      place.selectionEnd < 0 ? std::nullopt : map.find(place.selectionEnd);
  QTextCursor cursor(doc);
  if(selectionStart && selectionEnd) {
    cursor.setPosition(std::min(*selectionStart, end));
    cursor.setPosition(std::min(*selectionEnd, end), QTextCursor::KeepAnchor);
  } else {
    cursor.setPosition(std::min(at.position, end));
  }
  m_browser->setTextCursor(cursor);
  m_browser->horizontalScrollBar()->setValue(place.sideways);
  m_vbar->setValue(target);
  onScrolled();

  // Nothing left of what was in view, or the page now ends partway through it:
  // remember it, in case this is a file caught halfway through being written.
  const bool cutShort = target > m_vbar->maximum() && !place.lines.isEmpty() &&
                        !map.find(place.lines.last().position);
  if(!place.lines.isEmpty() && (!line || cutShort)) {
    if(!m_lostPlace) m_lostPlace = place;
  }
}

void DocumentView::showFindBar() {
  // Seed from the current selection (single-line, reasonably short) the way VS
  // Code does, so "select a word, Ctrl+F" searches it immediately.
  QString seed;
  if(const QTextCursor cur = m_browser->textCursor(); cur.hasSelection()) {
    const QString sel = cur.selectedText();
    if(!sel.contains(QChar::ParagraphSeparator) && sel.length() <= 200) {
      seed = sel;
    }
  }
  m_findBar->activate(seed);
  positionFindBar();
  // activate() only emits queryChanged() when the text actually changes, so
  // run explicitly to (re)highlight when reopening on an unchanged query.
  runFind();
}

void DocumentView::runFind(bool reveal, int from) {
  const QString text = m_findBar->query();
  m_matches.clear();
  m_currentMatch = -1;

  if(text.isEmpty()) {
    applyFindHighlights();
    m_findBar->setMatchInfo(0, 0);
    return;
  }

  QTextDocument *doc = m_browser->document();
  const bool cs = m_findBar->caseSensitive();
  const bool ww = m_findBar->wholeWord();
  const bool useRe = m_findBar->useRegex();

  // Plain-text path uses QTextDocument's find flags; regex path drives a
  // QRegularExpression (whole-word folded into the pattern). Case is a find
  // FLAG on both paths: QTextDocument::find(QRegularExpression) takes case
  // sensitivity from the flags and overrides the pattern's own option, so
  // setting it only on the pattern left every regex search case-insensitive.
  QTextDocument::FindFlags flags;
  if(cs) flags |= QTextDocument::FindCaseSensitively;
  QRegularExpression re;
  if(useRe) {
    QString pattern = ww ? QStringLiteral("\\b(?:%1)\\b").arg(text) : text;
    re.setPattern(pattern);
    re.setPatternOptions(cs ? QRegularExpression::NoPatternOption
                            : QRegularExpression::CaseInsensitiveOption);
    if(!re.isValid()) {
      m_findBar->setRegexError(true);
      applyFindHighlights();  // clears
      return;
    }
  } else {
    if(ww) flags |= QTextDocument::FindWholeWords;
  }

  // Footnotes behind their bar are not in the page, and are the document's
  // text all the same: a match in one opens the bar, so that nothing the
  // document says is missed for being put away. For a search the reader
  // made, that is: one run again because the page was redrawn leaves the bar
  // as it is, or it could not be closed while its match was searched for.
  if(reveal && hasFootnotes() && !m_footnotesExpanded) {
    QString notes;
    for(const mdv::Footnote &note : std::as_const(m_footnotes))
      notes += QStringLiteral("<p>") + note.html + QStringLiteral("</p>");
    QTextDocument closed;
    closed.setHtml(notes);
    const QTextCursor start(&closed);
    const QTextCursor found =
        useRe ? closed.find(re, start, flags) : closed.find(text, start, flags);
    if(!found.isNull()) {
      setFootnotesExpanded(true);
      runFind(reveal, from);
      return;
    }
  }

  QTextCursor c(doc);  // starts at position 0
  const int charCount = doc->characterCount();
  while(true) {
    const QTextCursor found =
        useRe ? doc->find(re, c, flags) : doc->find(text, c, flags);
    if(found.isNull()) break;

    const int start = found.selectionStart();
    const int end = found.selectionEnd();
    if(end <= start) {
      // Zero-width regex match (^, $, \b): advance one char so we don't spin.
      if(start + 1 >= charCount) break;
      c.setPosition(start + 1);
      continue;
    }
    m_matches.append({start, end - start});
    c.setPosition(end);
  }

  if(m_matches.isEmpty()) {
    applyFindHighlights();
    m_findBar->setMatchInfo(0, 0);
    return;
  }

  // Current match = the first at or after the top of the viewport, so the
  // selection lands on something the reader can already (almost) see.
  const int anchorPos = from < 0 ? topAnchor() : from;
  m_currentMatch = 0;
  for(int i = 0; i < m_matches.size(); ++i) {
    if(m_matches[i].first >= anchorPos) {
      m_currentMatch = i;
      break;
    }
  }
  applyFindHighlights();
  m_findBar->setMatchInfo(m_currentMatch + 1,
                          static_cast<int>(m_matches.size()));
  if(reveal) revealMatch(m_currentMatch);
}

void DocumentView::stepMatch(int delta) {
  // F3 / Shift+F3 reach here even when the bar is closed; ignore them then.
  if(!m_findBar->isVisible() || m_matches.isEmpty()) return;

  const int n = static_cast<int>(m_matches.size());
  m_currentMatch = (m_currentMatch + delta + n) % n;
  applyFindHighlights();
  m_findBar->setMatchInfo(m_currentMatch + 1, n);
  revealMatch(m_currentMatch);
}

void DocumentView::applyFindHighlights() {
  QList<QTextEdit::ExtraSelection> sels;
  if(!m_matches.isEmpty()) {
    // Both colors derive from the theme accent; the current match gets a
    // stronger alpha so it stands out among the dimmer all-match highlights.
    QColor accent(
        ContentTheme::active().color(QStringLiteral("heading.foreground")));
    if(!accent.isValid()) {
      accent = m_browser->palette().color(QPalette::Highlight);
    }
    QColor allBg = accent;
    allBg.setAlpha(0x40);
    QColor curBg = accent;
    curBg.setAlpha(0xB0);

    QTextDocument *doc = m_browser->document();
    for(int i = 0; i < m_matches.size(); ++i) {
      QTextEdit::ExtraSelection sel;
      sel.cursor = QTextCursor(doc);
      sel.cursor.setPosition(m_matches[i].first);
      sel.cursor.setPosition(m_matches[i].first + m_matches[i].second,
                             QTextCursor::KeepAnchor);
      sel.format.setBackground(i == m_currentMatch ? curBg : allBg);
      sels.append(sel);
    }
  }
  // Where a jump back from a footnote put the reader: its mark. A note is
  // lit as a row (see lightRow()).
  if(m_flashTo > m_flashFrom && m_flashRow < 0) {
    const QColor lit = flashColour();
    QTextEdit::ExtraSelection sel;
    sel.cursor = QTextCursor(m_browser->document());
    sel.cursor.setPosition(m_flashFrom);
    sel.cursor.setPosition(m_flashTo, QTextCursor::KeepAnchor);
    sel.format.setBackground(lit);
    sels.append(sel);
  }
  m_browser->setExtraSelections(sels);
}

void DocumentView::revealMatch(int i) {
  if(i < 0 || i >= m_matches.size()) return;

  QTextCursor cur(m_browser->document());
  cur.setPosition(m_matches[i].first);
  // cursorRect is viewport-relative to the current scroll offset.
  const QRect r = m_browser->cursorRect(cur);
  const int viewH = m_browser->viewport()->height();
  // Judge it from where the page will be if it is still on its way somewhere.
  const int top = m_vbar->value() + r.top();
  const int bottom = m_vbar->value() + r.bottom();
  const int shown = m_vbar->destination();
  if(top < shown || bottom > shown + viewH) m_vbar->jumpTo(top - (viewH / 3));
}

bool DocumentView::closeFindBar() {
  if(!m_findBar->isVisible()) return false;
  m_findBar->deactivate();
  return true;
}

void DocumentView::clearFind() {
  m_matches.clear();
  m_currentMatch = -1;
  m_browser->setExtraSelections({});
  m_browser->setFocus();
}

void DocumentView::positionFindBar() {
  m_findBar->adjustSize();
  constexpr int margin = 12;
  QScrollBar *vbar = m_browser->verticalScrollBar();
  const int sbw = (vbar && vbar->isVisible()) ? vbar->width() : 0;
  const int x =
      std::max(margin, m_browser->width() - m_findBar->width() - sbw - margin);
  m_findBar->move(x, margin);
}

namespace {

// The rectangle a wrapper table visibly paints (border, background), in
// document coordinates. Qt reports a table frame at its full outer size —
// margins included — but with the origin already pushed in by the left/top
// margin, so the reported rect sits one margin down and right of the painted
// box. Pull it back and take the margins off the size.
QRectF paintedTableRect(const QTextDocument *doc, QTextTable *table) {
  const QRectF outer = doc->documentLayout()->frameBoundingRect(table);
  const QTextFrameFormat fmt = table->frameFormat();
  return {outer.x() - fmt.leftMargin(), outer.y() - fmt.topMargin(),
          outer.width() - fmt.leftMargin() - fmt.rightMargin(),
          outer.height() - fmt.topMargin() - fmt.bottomMargin()};
}

}  // namespace

QString DocumentView::countedText(int from, int to) const {
  const QTextDocument *doc = m_browser->document();
  const QString icons = Codicon::family();
  QString text;
  for(QTextBlock block = doc->findBlock(from);
      block.isValid() && block.position() < to; block = block.next()) {
    // Code is set in lines that don't wrap (a <pre>), and nothing else is.
    const bool code = block.blockFormat().nonBreakableLines();
    const qsizetype blockStart = text.size();
    // An icon, and the space that sets it off from its label, are mdv's and
    // not the document's.
    bool afterIcon = false;
    for(auto it = block.begin(); !it.atEnd(); ++it) {
      const QTextFragment piece = it.fragment();
      const int start = std::max(piece.position(), from);
      const int end = std::min(piece.position() + piece.length(), to);
      // Noted before looking at what is selected: the icon may be just
      // outside a selection that starts with its space.
      if(!icons.isEmpty() &&
         piece.charFormat().fontFamilies().toStringList().contains(icons)) {
        afterIcon = true;
        continue;
      }
      const bool startsAfterIcon = afterIcon && start == piece.position();
      afterIcon = false;
      if(start >= end) continue;
      // Kept in a name of its own: a view of it outlives the statement.
      const QString whole = piece.text();
      QStringView part =
          QStringView(whole).sliced(start - piece.position(), end - start);
      if(startsAfterIcon &&
         (part.startsWith(QChar::Nbsp) || part.startsWith(u' ')))
        part = part.sliced(1);
      text += part;
    }
    // A paragraph's last line can end in a space that was the line break in
    // the file. It is not on the page, and in HTML's terms not there at all.
    // In code a space at the end of a line is the code's, and stays.
    if(!code && block.position() + block.length() - 1 <= to)
      while(text.size() > blockStart && text.back() == u' ') text.chop(1);
    text += u'\n';
  }
  return text;
}

void DocumentView::watchForCounting() {
  // Each page is a document of its own; one edited in place tells of it, and
  // what is selected may have changed with the page under it.
  connect(m_browser->document(), &QTextDocument::contentsChanged,
          m_selectionCountTimer, qOverload<>(&QTimer::start));
  m_selectionCountTimer->start();
}

void DocumentView::countSelection() {
  const QTextCursor cursor = m_browser->textCursor();
  std::optional<mdv::TextCount> count;
  if(cursor.hasSelection())
    count = mdv::countText(
        countedText(cursor.selectionStart(), cursor.selectionEnd()));
  if(count == m_selectionCount) return;
  m_selectionCount = count;
  emit countsChanged();
}

bool DocumentView::isOnPropertiesBar(const QPoint &viewportPos) const {
  if(!propertiesShown()) return false;
  const QList<QTextFrame *> frames =
      m_browser->document()->rootFrame()->childFrames();
  return isOnBarOf(
      frames.isEmpty() ? nullptr : qobject_cast<QTextTable *>(frames.first()),
      viewportPos);
}

bool DocumentView::isOnFootnotesBar(const QPoint &viewportPos) const {
  return isOnBarOf(footnotesTable(), viewportPos);
}

bool DocumentView::isOnBarOf(const QTextTable *table,
                             const QPoint &viewportPos) const {
  if(!table) return false;
  const QTextDocument *doc = m_browser->document();
  // The bar is the table's first row: its line of text, which runs the width of
  // the cell, and the padding around that. The list is below it.
  const QTextTableCell cell = table->cellAt(0, 0);
  const QTextTableCellFormat format = cell.format().toTableCellFormat();
  const QRectF bar =
      doc->documentLayout()
          ->blockBoundingRect(cell.firstCursorPosition().block())
          .adjusted(-format.leftPadding(), -format.topPadding(),
                    format.rightPadding(), format.bottomPadding());
  return bar.contains(viewportPos +
                      QPoint(m_browser->horizontalScrollBar()->value(),
                             m_browser->verticalScrollBar()->value()));
}

QTextTable *DocumentView::codeBlockAt(QTextFrame *frame,
                                      const QPointF &docPos) const {
  for(const auto all = frame->childFrames(); QTextFrame *child : all) {
    // Deepest match first: a code block inside a blockquote is a table nested
    // in the blockquote's own wrapper table.
    if(QTextTable *nested = codeBlockAt(child, docPos)) return nested;
    // highlightCodeBlocks() wraps each block in a single-cell table around a
    // <pre>, and <pre> is what marks a block non-breakable. Blockquote
    // wrappers and real tables don't open with one.
    auto *table = qobject_cast<QTextTable *>(child);
    if(table && table->rows() == 1 && table->columns() == 1 &&
       table->cellAt(0, 0)
           .firstCursorPosition()
           .blockFormat()
           .nonBreakableLines() &&
       paintedTableRect(m_browser->document(), table).contains(docPos))
      return table;
  }
  return nullptr;
}

void DocumentView::updateCopyButton(const QPoint &viewportPos) {
  QWidget *viewport = m_browser->viewport();
  const QPoint scroll(m_browser->horizontalScrollBar()->value(),
                      m_browser->verticalScrollBar()->value());
  QTextTable *table = nullptr;
  if(viewport->rect().contains(viewportPos))
    table = codeBlockAt(m_browser->document()->rootFrame(),
                        QPointF(viewportPos + scroll));
  if(!table) {
    hideCopyButton();
    return;
  }

  const QTextTableCell cell = table->cellAt(0, 0);
  const int first = cell.firstCursorPosition().position();
  if(first != m_copyFirst) {
    // A different block: drop any check mark left from the previous one.
    m_copyFeedbackTimer->stop();
    if(!Codicon::family().isEmpty())
      m_copyButton->setText(QString(QChar(Codicon::Copy)));
  }
  m_copyFirst = first;
  m_copyLast = cell.lastCursorPosition().position();

  // Top-right of the part of the block that's on screen, inset from its
  // border: when the block's top (or right edge) is scrolled out of view the
  // button rides the viewport edge instead, so it stays reachable on a block
  // bigger than the window. If the visible part is too small to hold the
  // button — just a sliver of the block peeking in at an edge — there's
  // nowhere on the block to put it, so it stays hidden until more shows.
  constexpr int margin = 6;
  const QRect visible = paintedTableRect(m_browser->document(), table)
                            .toAlignedRect()
                            .translated(-scroll)
                            .intersected(viewport->rect());
  if(visible.width() < m_copyButton->width() + 2 * margin ||
     visible.height() < m_copyButton->height() + 2 * margin) {
    hideCopyButton();
    return;
  }
  const int x = visible.right() - margin - m_copyButton->width();
  const int y = visible.top() + margin;
  m_copyButton->move(x, y);
  m_copyButton->show();
  m_copyButton->raise();
}

void DocumentView::updateCopyButtonFromCursor() {
  if(!m_copyButton) return;  // signals can fire before the button exists
  updateCopyButton(m_browser->viewport()->mapFromGlobal(QCursor::pos()));
}

void DocumentView::hideCopyButton() {
  if(!m_copyButton) return;
  m_copyButton->hide();
  m_copyFirst = m_copyLast = -1;
}

void DocumentView::copyHoveredCode() {
  if(m_copyFirst < 0) return;
  QTextCursor cur(m_browser->document());
  cur.setPosition(m_copyFirst);
  cur.setPosition(m_copyLast, QTextCursor::KeepAnchor);
  // The cell's text is the code as written (indentation and all), with Qt's
  // paragraph / line separators standing in for the newlines.
  QString code = cur.selectedText();
  code.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
  code.replace(QChar::LineSeparator, QLatin1Char('\n'));
  QGuiApplication::clipboard()->setText(code);

  if(!Codicon::family().isEmpty()) {
    m_copyButton->setText(QString(QChar(Codicon::Check)));
    m_copyFeedbackTimer->start();
  }
}

void DocumentView::restyleCopyButton() {
  const ContentTheme &theme = ContentTheme::active();
  // Opaque block background so the code scrolling underneath doesn't show
  // through; the border and hover tint reuse the block's own frame colours.
  m_copyButton->setStyleSheet(
      QStringLiteral("QToolButton { color: %1; background-color: %2;"
                     " border: 1px solid %3; border-radius: 4px; }"
                     "QToolButton:hover { color: %4; border-color: %4; }")
          .arg(theme.renderedColor(QStringLiteral("text.foreground")),
               theme.renderedColor(QStringLiteral("code.background")),
               theme.renderedColor(QStringLiteral("code.border")),
               theme.renderedColor(QStringLiteral("link.foreground"))));
}
