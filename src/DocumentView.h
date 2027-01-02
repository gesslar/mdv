#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QPair>
#include <QPoint>
#include <QSet>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QWidget>

#include "Markdown.h"
#include "OutlinePanel.h"  // OutlineSide
#include "TextCount.h"

class FindBar;
class JumpScrollBar;
class OutlinePanel;
class OverlayScrollBar;
class QFile;
class QFileSystemWatcher;
class QSplitter;
class QTextBrowser;
class QTextFrame;
class QTextTable;
class QTextDocument;
class QTimer;
class QToolButton;
class QUrl;

namespace mdv {
class LineMap;
}

class DocumentView : public QWidget {
  Q_OBJECT

public:
  explicit DocumentView(QWidget *parent = nullptr);

  bool loadFile(const QString &path);

  // Take up the current theme and Preferences: redraw the page in them, from
  // the text it already has. The reader's place stays.
  void refresh();

  // Read fonts/prose and fonts/prose.size from QSettings and apply via
  // QTextDocument::setDefaultFont. Mono font/size live in the CSS
  // (font-family on pre/code, font-size: 0.92em relative). Called on
  // construction and on Preferences-applied. `zoom` is how many points over
  // or under the size in Preferences the text is to be: the reader's zoom,
  // carried over by refresh().
  void applyDocumentFont(qreal zoom = 0);

  // Take up the "smooth jumping" preference: whether jumps (the outline,
  // links, Find, Page Up/Down, track clicks) glide or cut to their target.
  void applySmoothJumping();

  // Zoom: steps the document's prose size one point at a time, as Ctrl+wheel
  // does. 100% is the size set in Preferences; resetZoom() returns to it.
  // zoomPercent() is the current size relative to it, rounded.
  void zoomIn() { zoomBy(1); }
  void zoomOut() { zoomBy(-1); }
  void resetZoom();
  int zoomPercent() const;

  // Push text.background / text.foreground from the active theme into
  // the QTextBrowser's QPalette. The viewport background is the
  // widget's palette Base role, not the document's CSS, so we have to
  // apply it here for the page color to take effect.
  void applyDocumentPalette();

  // Canonical (symlink-resolved) absolute path, or empty if no file is loaded.
  QString filePath() const { return m_filePath; }

  // Heading outline of the current document, in document order. Each id
  // matches an anchor in the rendered HTML, so the outline panel can jump
  // to it via the same path as an in-document #anchor click. Refreshed on
  // load and on hot-reload; headingsChanged() fires after each refresh.
  const QList<mdv::Heading> &headings() const { return m_headings; }

  // Scroll so the heading carrying `anchorId` sits at the top of the
  // viewport. No-op if the id isn't a known heading anchor.
  void scrollToHeading(const QString &anchorId);

  // Show the page from the place called <name>: a heading by its id, or
  // any other named place in it. Says whether there is one; with none the
  // page stays where it is. Unlike scrollToHeading() this may be asked of
  // a document that has only just been loaded and not yet laid out.
  bool goToPlace(const QString &name);

  // Anchor id of the last heading at or above the top of the viewport — the
  // section the reader is currently in — or empty if scrolled above the first
  // heading. Drives the outline's scroll-spy highlight.
  QString currentHeadingId() const;

  // This document's own outline panel: each DocumentView owns one, so split
  // groups can independently show or hide their outline. The side and the
  // shown/hidden default are seeded from (and written back to) QSettings, so a
  // newly opened document inherits the last choice.
  bool outlineVisible() const { return m_outlineVisible; }
  void setOutlineVisible(bool on);
  void toggleOutline() { setOutlineVisible(!m_outlineVisible); }

  // Nothing but the page, for full screen: no outline, no frame, and scrollbars
  // only while scrolling. outlineVisible() keeps its answer for afterwards.
  void setPageOnly(bool on);

  // Properties panel: the document's front matter, drawn at the top of the
  // page as a bar that expands to the list. Two independent states, both per
  // document and both starting from their preference: whether the panel is
  // there at all, and whether it is expanded. A document without front matter
  // never shows one.
  bool hasProperties() const { return !m_properties.isEmpty(); }
  bool propertiesVisible() const { return m_propertiesVisible; }
  void setPropertiesVisible(bool on);
  bool propertiesExpanded() const { return m_propertiesExpanded; }
  void setPropertiesExpanded(bool on);
  // The branches of the Properties tree that are open, each by its path of
  // keys. For a second view of the same file to open the same ones.
  QSet<QString> openProperties() const { return m_openProperties; }
  void setOpenProperties(const QSet<QString> &paths);

  // Footnotes panel: the document's notes, at the end of the page as a bar
  // that expands to the list. Per document, starting from its preference. A
  // document without footnotes never shows one.
  bool hasFootnotes() const { return !m_footnotes.isEmpty(); }
  bool footnotesExpanded() const { return m_footnotesExpanded; }
  void setFootnotesExpanded(bool on);

  // How long the selection is, if there is one, for the status bar: all of
  // it, code included, but for mdv's own icons. Worked out a moment after
  // the selection or the page under it changes, and countsChanged() says
  // when. The document as a whole is not counted: no one rule for that
  // (with its code or without) agrees with what selecting all of it says.

  // What the tooltip of the link at <position> in the page says, as rich
  // text: where a click there goes. Empty where there is no link, or the
  // link is one of mdv's own controls.
  QString linkToolTip(const QPoint &position) const;
  std::optional<mdv::TextCount> selectionCount() const {
    return m_selectionCount;
  }

  // Basename of the loaded file, or a placeholder if none.
  QString displayName() const;
  // True for mdv's own help page, which is built into the app: it has no place
  // on disk to show, watch or remember.
  bool isBundled() const { return m_filePath.startsWith(QLatin1String(":/")); }

  // Document-relative scroll anchor: the character offset at the top of
  // the visible viewport. Stable across viewport-size changes (a wider
  // or narrower group reflows the text, so raw scrollbar values aren't
  // meaningful — but the position of "this character" in the document
  // is). Used by "Split" actions to land the new group at the same place
  // in the document as the source, regardless of group width.
  int topAnchor() const;

  // Scroll so the given character position is at the top of the viewport.
  // Deferred until the document's layout has been computed.
  void scrollToAnchor(int position);

  // Tab metadata — toggled via the tab context menu.
  bool isPinned() const { return m_pinned; }
  // Emits pinnedChanged() so the owning group can mark the tab with its pin
  // sash and keep pinned tabs clustered. No-op if the state is unchanged.
  void setPinned(bool on);

  // Open the find bar (Ctrl+F). Seeds the query from the current selection
  // when there is one, VS Code-style. Re-running while already open just
  // refocuses and re-selects the field.
  void showFindBar();
  // Close it if it is open. Returns whether it was.
  bool closeFindBar();

  bool isWatching() const { return m_watching; }
  // Start/stop watching the file on disk. While watching, an external write
  // triggers an in-place reload that preserves zoom and scroll position.
  void setWatching(bool on);

  // What has happened to a watched file that its tab should tell about.
  enum class FileState {
    Normal,
    Updated,  // changed while the page was out of sight, and not looked at yet
    Deleted,  // gone from disk; the page shows what it last held
  };
  FileState fileState() const;

  // Read the file again now, watched or not. Says so if it can't be read.
  void reload();

signals:
  void fileLoaded(const QString &canonicalPath);

  // The heading outline was (re)built — on load and on every hot-reload.
  // headings() reflects the new outline by the time this fires.
  void headingsChanged();

  // The section the reader is in changed as the document scrolled. Carries
  // the anchor id of the current heading (empty above the first heading, or
  // the outline id of the Properties panel if the page opens with one).
  void currentHeadingChanged(const QString &anchorId);

  // This document's outline was shown/hidden. Lets the View-menu toggle track
  // the active document's state.
  void outlineVisibilityChanged(bool visible);

  // What the Show Properties toggle reflects may have changed: the panel was
  // shown or hidden, or a (re)load found or lost the front matter.
  void propertiesChanged();

  // The zoom changed (Ctrl+wheel, zoomIn/zoomOut/resetZoom, or Preferences
  // resetting it); percent is zoomPercent().
  void zoomChanged(int percent);

  // fileState() changed.
  void fileStateChanged();

  // selectionCount() changed.
  void countsChanged();

  // The pinned state changed — the owning EditorGroup repaints the tab's pin
  // sash and (next step) repositions it within the pinned cluster.
  void pinnedChanged(bool pinned);

  // A local-file link was clicked. The path is resolved (absolute, cleaned)
  // against this document's directory; the owner opens it as a new tab.
  void openFileRequested(const QString &path, const QString &place);

  // The page was clicked with the middle button, which asks for the document
  // in a program that can change it. Not sent for a page that isn't a file.
  void editRequested(const QString &path);

protected:
  // Intercept Ctrl+wheel on the browser viewport to zoom and then re-apply
  // heading sizes (which don't scale with the default font on their own).
  bool eventFilter(QObject *watched, QEvent *event) override;
  // Coming into view is what counts as having seen an update.
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;

private slots:
  void onContextMenuRequested(const QPoint &pos);
  void onAnchorClicked(const QUrl &url);
  // The watched file changed on disk — debounced before reloadFromDisk().
  void onFileChanged(const QString &path);
  void onDirectoryChanged(const QString &path);
  // Vertical scroll moved — recompute the current section and emit
  // currentHeadingChanged() only when it actually changes.
  void onScrolled();

private:
  // Make the scrollbar match the finished layout (see the .cpp).
  void resyncScrollRange();
  QTextBrowser *m_browser = nullptr;
  // The browser's vertical scrollbar, which glides when the page jumps.
  JumpScrollBar *m_vbar = nullptr;
  // What shows instead of the scrollbars in full screen.
  QList<OverlayScrollBar *> m_overlayBars;
  bool m_pageOnly = false;
  int m_frameShape = 0;  // the browser's, outside full screen
  QSplitter *m_splitter = nullptr;
  OutlinePanel *m_outline = nullptr;
  FindBar *m_findBar = nullptr;
  bool m_outlineVisible = true;
  OutlineSide m_outlineSide = OutlineSide::Left;
  int m_outlineWidth = 240;

  QString m_filePath;
  QList<mdv::Heading> m_headings;

  bool m_propertiesVisible = true;
  bool m_propertiesExpanded = false;
  QList<mdv::Property> m_properties;
  // Nested objects in the panel that are open, by their path of keys. Kept
  // while the same file is shown, so a reload leaves them as they were.
  QSet<QString> m_openProperties;
  // The page without its panels, kept so that they can change without
  // re-reading the file. Only held when there is a panel to change.
  QString m_bodyHtml;

  bool m_footnotesExpanded = false;
  QList<mdv::Footnote> m_footnotes;
  QString footnotesHtml() const;
  // The whole page: the Properties panel, the text, the Footnotes panel.
  QString pageHtml(const QString &body) const;
  bool isOnFootnotesBar(const QPoint &viewportPos) const;
  // Whether a point in the viewport is on the first row of <table>.
  bool isOnBarOf(const QTextTable *table, const QPoint &viewportPos) const;
  // The Footnotes panel as it is in the page, if it is.
  QTextTable *footnotesTable() const;
  // Redraw the page after the panel changed. It is at the end, so nothing
  // the reader is looking at moves.
  void refreshFootnotes();
  // Go to a note, opening the panel for it, or back to one of its marks; and
  // show which for a moment. False if <place> is neither.
  bool goToFootnote(const QString &place);
  const mdv::Footnote *footnoteAt(const QString &id) const;
  // Where the place called <name> is in the page: the characters that carry
  // it, from the first to past the last. Both -1 if it isn't there.
  std::pair<int, int> placeOf(const QString &name) const;
  // The words that lead up to a footnote's mark, the last of its line or
  // so: what a note's arrow goes back to.
  QString textBeforeMark(const QString &mark) const;
  // The link at a point in the viewport. A footnote's number is small, and
  // is taken for one from a little way off as well.
  QString linkAt(const QPoint &viewportPos) const;
  // A part of the page lit up for a moment, so the reader sees where a jump
  // put them. In document positions; nothing if the two are equal.
  // A note is lit as a row of its panel, edge to edge, and not as the text
  // in it: <row>, of the Footnotes panel.
  int m_flashFrom = 0;
  int m_flashTo = 0;
  int m_flashRow = -1;
  QTimer *m_flashTimer = nullptr;
  void flash(int from, int to, int row = -1);
  QColor flashColour() const;
  // Light the cells of the row that is lit, or put them back as they were.
  void lightRow(bool on);

  // The lines of a nested part of the Properties panel: <properties> are an
  // object's, or a list's items if <list>. <path> names where they are.
  QString propertyTreeHtml(const QList<mdv::Property> &properties, bool list,
                           const QString &path, int depth) const;

  // Put a rendered document, with its Properties panel, into the browser.
  // Change the page in the browser to show this, where only part of it is
  // different. False if it takes a new page.
  bool updateRendered(const mdv::RenderResult &rendered);
  // A document of this HTML, with the looks of the one in the browser.
  std::unique_ptr<QTextDocument> makePage(const QString &html) const;
  // The images the page has loaded, with the version of each that was on disk.
  QHash<QString, QString> m_images;
  void noteImages(const QTextDocument *page);
  bool imagesChanged() const;
  QString versionOnDisk(const QString &image) const;
  QString m_pageHtml;  // what the page in the browser was made from
  // Keep up with the layout of the document in the browser, which is a new one
  // for every page shown.
  void watchLayout();
  QSizeF m_laidOutSize;  // as it last reported
  void onLaidOut();
  bool m_shown = false;         // unlike isVisible(), not until it has its size
  bool m_restyling = false;     // between the steps of a zoom
  bool m_layoutUnseen = false;  // laid out, and not looked into yet
  void showRendered(const mdv::RenderResult &rendered);
  QString propertiesHtml() const;
  bool propertiesShown() const {
    return hasProperties() && m_propertiesVisible;
  }
  // Whether a point in the viewport is on the Properties bar, the row that
  // expands and collapses the panel.
  bool isOnPropertiesBar(const QPoint &viewportPos) const;
  // Fill the outline: the headings, under a row for the Properties panel when
  // it is shown.
  void updateOutline();
  // Character length of the Properties panel in the laid-out document.
  int propertiesLength() const;
  int m_propertiesLength = 0;  // the same, for the page as last drawn
  // Redraw the page after the panel changed, with the reader kept in place.
  void refreshProperties();

  // Scroll-spy cache: each heading anchor id paired with its laid-out y, in
  // document order. Rebuilt lazily (positions move on reflow/zoom) — dirtied
  // on re-render and whenever the document layout resizes. m_lastHeadingId
  // debounces currentHeadingChanged() to actual transitions.
  mutable QList<QPair<QString, qreal>> m_headingY;
  mutable bool m_headingYDirty = true;
  // True while a resyncScrollRange() check is queued.
  bool m_resyncQueued = false;
  QString m_lastHeadingId;
  int m_headingCheckHeight = -1;  // viewport height it was worked out for

  bool m_pinned = false;
  bool m_watching = true;

  // Behind fileState().
  bool m_updatedUnseen = false;
  bool m_deleted = false;
  void setFileFlags(bool updatedUnseen, bool deleted);
  // The Markdown the page shows, as last read from the file. Kept so that the
  // page can be redrawn for new settings without going back to the file, which
  // may be gone, or changed while it isn't being watched.
  QString m_text;
  // A reload is about to show this text, just read from the file.
  void noteText(const QString &text);

  // Banked Ctrl+wheel delta so sub-notch (<120) scroll events from trackpads
  // and hi-res mice accumulate into whole zoom steps instead of flooring to 0.
  int m_zoomAccum = 0;

  // Prose point size from Preferences: the 100% zoom level.
  int m_baseFontSize = 14;

  // Step the document's prose size by `steps` points (never below 1).
  void zoomBy(int steps);

  // Hot reload: m_watcher fires on external writes; m_reloadTimer debounces
  // the burst of events editors emit before we re-render in place.
  QFileSystemWatcher *m_watcher = nullptr;
  QTimer *m_reloadTimer = nullptr;
  // The folders above the file, nearest first, that are there to be watched;
  // and what that was when the watch was last armed.
  QStringList foldersAbove() const;
  QStringList m_foldersAbove;
  // What tells the file the watch was put on from another that has taken its
  // place at the same path.
  struct FileStamp {
    qint64 size = -1;
    QDateTime modified;
    QDateTime changed;
    QDateTime born;
    bool operator==(const FileStamp &) const = default;
    static FileStamp of(const QString &path);
  };
  FileStamp m_watchedStamp;

  // The text between two places in the page, as it is counted: without mdv's
  // own icons.
  QString countedText(int from, int to) const;
  void watchForCounting();
  void countSelection();
  std::optional<mdv::TextCount> m_selectionCount;
  QTimer *m_selectionCountTimer = nullptr;
  // Quick retries left for a reload that found the file there but unreadable.
  // Refilled by every real change event and by a successful reload; when it
  // runs out we stop polling and wait for the next change event instead.
  static constexpr int kReloadRetries = 5;
  int m_reloadRetriesLeft = kReloadRetries;
  // The longest a change waits for the file to settle, in milliseconds.
  static constexpr int kReloadWithin = 250;
  QElapsedTimer m_changeWaiting;  // since the first change not yet shown
  QElapsedTimer m_sinceRedraw;    // since the last reload, which took:
  qint64 m_redrawTook = 0;
  void scheduleReload();

  // Pending scroll anchor state used by scrollToAnchor() to defer until
  // QTextDocument has laid out enough to know each block's geometry.
  // -1 = no pending anchor.
  int m_pendingAnchor = -1;
  // The named place that the pending anchor stands for, when it is one:
  // see goToPlace().
  QString m_pendingPlace;
  QMetaObject::Connection m_pendingScrollConn;
  class QTimer *m_pendingAnchorTimer = nullptr;

  bool tryApplyAnchor();
  // Stop holding the page at the pending anchor.
  void dropPendingAnchor();

  // Scroll to a named anchor, which must exist.
  void jumpToAnchor(const QString &name);

  // Announce the current heading if it has changed.
  void updateCurrentHeading();

  // Walk the laid-out document and record (anchor id, y) for every heading
  // block, sorted by y. Fills m_headingY and clears m_headingYDirty.
  void rebuildHeadingPositions() const;

  // (Re)order the outline/browser splitter for m_outlineSide and restore the
  // outline's share of the width.
  void applyOutlineArrangement();
  // Flip the dock side and remember it as the new default.
  void toggleOutlineSide();

  // (Re)point the watcher at m_filePath when watching is on; clears it
  // otherwise. Safe to call repeatedly (used after load and after each reload,
  // since an atomic save drops the watched path).
  // Whether the rendered document has a link target with this name (a
  // heading id, or a raw <a name>).
  bool hasAnchor(const QString &name) const;
  // Where in the text the place called <name> is, or -1 for nowhere.
  int anchorPosition(const QString &name) const;
  // The text of the block that the place <name> is in: a heading's, mostly.
  QString textAtPlace(const QString &name) const;
  // The link whose tooltip is showing, so that it goes when the pointer does.
  QString m_tipLink;
  void armWatch();

  // Re-render the file in place, preserving zoom (the font is left untouched)
  // and the reader's place.
  void reloadFromDisk();
  // Show what `file` (this document's, opened again) holds now, keeping the
  // reader's place and zoom.
  void showNewContent(QFile &file);
  // Build the page again from m_text, keeping the reader's place. `restyle`
  // changes how it looks, once the place has been noted.
  void redraw(const std::function<void()> &restyle = {});

  // Size <h1>..<h6> from the document's default font. Qt's HTML importer
  // stamps a relative FontSizeAdjustment on headings that overrides any
  // explicit/CSS font-size (and orders h5 < h6); this clears that and sets an
  // absolute point size per level. Re-run after every setHtml and after zoom,
  // since absolute sizes don't track the default font the way the adjustment
  // did.
  void applyHeadingSizes(QTextDocument *doc) const;
  // Draw a tab as four columns of the code font. Follows the document font,
  // so it is re-applied whenever that changes (Preferences, theme, zoom).
  static void applyTabWidth(QTextDocument *doc);

  // === The reader's place across a reload ===
  // As in a shared document, text being read stays where it is on screen
  // whatever is edited around it. A place is the lines in view, with how far
  // down the viewport each one is, so that any of them can be put back.
  struct Place {
    struct Line {
      int position;  // of the line's first character
      qreal y;       // from the top of the viewport
    };
    QString text;  // the whole page, which positions count into
    QList<Line> lines;
    int scroll = 0;
    int sideways = 0;
    int selectionStart = -1;  // where the selection was begun; -1 = none
    int selectionEnd = -1;
  };
  Place currentPlace() const;
  // Put the place back in the page as it is now. `map` goes from its text to
  // the page's. If none of its lines are left, shows where they were.
  void restorePlace(const Place &place, const mdv::LineMap &map);
  // The first of the place's lines that is still on the page, as it is now.
  static std::optional<Place::Line> survivor(const Place &place,
                                             const mdv::LineMap &map);
  // Document y of the line of text holding a character.
  qreal lineY(int position) const;

  // A place whose text went missing: a program may empty the file and take its
  // time writing it again. Kept for when the text returns, or until the reader
  // scrolls: any movement that isn't the reload's own.
  std::optional<Place> m_lostPlace;
  bool m_reloading = false;

  // === Find ===
  // Re-scan the document for the find bar's current query/flags, rebuild the
  // match list and highlights, pick the current match (nearest to the prior
  // one, else the first), and report the count back to the bar. Empty query or
  // invalid regex clears everything. `reveal` scrolls to the current match;
  // without it only the highlights and the count change. The current match is
  // the first at or after `from`, or after the top of the page if negative.
  void runFind(bool reveal = true, int from = -1);

  // Move the current match by delta (+1 next, -1 previous), wrapping around,
  // and reveal it. No-op with no matches.
  void stepMatch(int delta);

  // Paint all matches with a subtle accent background and the current match
  // with a stronger one, via QTextEdit extra selections. Read by runFind() and
  // stepMatch(); also re-applied on theme refresh so the colors track.
  void applyFindHighlights();

  // Scroll the viewport so match index <i> is comfortably in view without
  // disturbing the user's own text selection.
  void revealMatch(int i);

  // Hide the bar, drop the match list, and clear the highlights.
  void clearFind();

  // Park the bar at the top-right of the browser (inside any vertical
  // scrollbar). Called on show and on browser resize. The bar themes itself
  // (system palette), so there's no restyle hook here.
  void positionFindBar();

  // Matches as (start, length) character offsets in document order, and the
  // index of the current one (-1 when there are none).
  QList<QPair<int, int>> m_matches;
  int m_currentMatch = -1;

  // === Code-block copy button ===
  // One button, floated over the viewport at the top-right of whichever code
  // block the pointer is over, and hidden everywhere else.
  QToolButton *m_copyButton = nullptr;
  // Restores the copy glyph a moment after a click swapped in the check mark.
  QTimer *m_copyFeedbackTimer = nullptr;
  // Character range of the hovered code block's cell (-1 = none hovered).
  int m_copyFirst = -1;
  int m_copyLast = -1;

  // The innermost code-block table (as wrapped by highlightCodeBlocks())
  // whose frame contains docPos, searching `frame` and its children; null
  // when the point isn't over one.
  QTextTable *codeBlockAt(QTextFrame *frame, const QPointF &docPos) const;

  // Show the button on the code block under viewportPos, or hide it.
  void updateCopyButton(const QPoint &viewportPos);
  // Same, for wherever the pointer currently is — used when the content moves
  // under a still pointer (scroll, reflow) or the pointer leaves.
  void updateCopyButtonFromCursor();
  // Hide the button and forget the hovered block. Called before the document
  // is replaced, since the stored range doesn't survive a re-render.
  void hideCopyButton();
  // Put the hovered block's text on the clipboard and flash the check mark.
  void copyHoveredCode();
  // Colour the button from the active content theme, so it sits on the code
  // block like part of the page rather than like window chrome.
  void restyleCopyButton();
};
