#include "EditorGroup.h"

#include <QAbstractButton>
#include <QAction>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QEnterEvent>
#include <QFocusEvent>
#include <QFont>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPalette>
#include <QSettings>
#include <QStyle>
#include <QTabBar>
#include <QTimer>
#include <QUrl>

#include "ChromeStyle.h"
#include "CodiconFont.h"
#include "DocumentView.h"
#include "EditorArea.h"
#include "Labels.h"
#include "TabBar.h"

namespace {

// Translucent overlay painted on top of a group to preview where a tab
// drop will land. Mouse-transparent so it never intercepts drag events.
// Color is sourced from QPalette::Accent so it tracks the user's system
// accent, with a defensive Highlight fallback if a platform leaves Accent
// unset.
class DropOverlay : public QWidget {
public:
  explicit DropOverlay(QWidget *parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
  }

protected:
  void paintEvent(QPaintEvent *) override {
    QColor accent = palette().color(QPalette::Accent);
    if(!accent.isValid()) accent = palette().color(QPalette::Highlight);
    QColor fill = accent;
    fill.setAlpha(80);

    QPainter p(this);
    p.fillRect(rect(), fill);
    p.setPen(QPen(accent, 2));
    p.drawRect(rect().adjusted(1, 1, -1, -1));
  }
};

// A frameless icon button for a tab's trailing slot. It paints only its icon
// (plus a faint rounded hover), so none of QToolButton's style chrome leaks
// through — used as the close (×) / pin (Unpin) affordance.
class TabActionButton : public QAbstractButton {
public:
  explicit TabActionButton(QWidget *parent) : QAbstractButton(parent) {
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
  }

  QSize sizeHint() const override {
    const int s = iconSize().width() + 6;
    return {s, s};
  }

  void setGlyph(char16_t cp) {
    m_glyph = cp;
    update();
  }

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if(underMouse()) {
      p.setPen(Qt::NoPen);
      p.setBrush(QColor(127, 127, 127, 64));
      p.drawRoundedRect(rect(), 3, 3);
    }
    if(m_glyph) {
      QFont f(Codicon::family());
      f.setPixelSize(iconSize().width());
      p.setFont(f);
      p.setPen(palette().color(QPalette::WindowText));
      p.drawText(rect(), Qt::AlignCenter, QString(QChar(m_glyph)));
    }
  }

  void enterEvent(QEnterEvent *e) override {
    QAbstractButton::enterEvent(e);
    update();
  }
  void leaveEvent(QEvent *e) override {
    QAbstractButton::leaveEvent(e);
    update();
  }

private:
  char16_t m_glyph = 0;
};

EditorArea *findArea(QWidget *start) {
  for(QWidget *w = start; w; w = w->parentWidget()) {
    if(auto *a = qobject_cast<EditorArea *>(w)) return a;
  }
  return nullptr;
}

EditorArea::SplitSide sideForZone(EditorGroup::DropZone z) {
  switch(z) {
  case EditorGroup::ZoneLeft:
    return EditorArea::Left;
  case EditorGroup::ZoneRight:
    return EditorArea::Right;
  case EditorGroup::ZoneTop:
    return EditorArea::Top;
  case EditorGroup::ZoneBottom:
    return EditorArea::Bottom;
  default:
    return EditorArea::Right;  // unused
  }
}

}  // namespace

EditorGroup::EditorGroup(QWidget *parent) : QTabWidget(parent) {
  // Install our custom tab bar before any other setup so movability and
  // close buttons are bound to it.
  setTabBar(new TabBar(this));

  setTabsClosable(true);
  setMovable(true);
  setDocumentMode(true);
  setAcceptDrops(true);

  // ClickFocus so any click inside the group (tab bar or document area)
  // routes a focusInEvent to us, which is how EditorArea learns which
  // group is active.
  setFocusPolicy(Qt::ClickFocus);

  connect(this, &QTabWidget::tabCloseRequested, this, &EditorGroup::closeTab);
  connect(this, &QTabWidget::currentChanged, this,
          &EditorGroup::onCurrentChanged);
  // Clicking a tab focuses the tab bar, where the arrow and page keys do
  // nothing. Hand focus on to the document the tab shows, so the keys move
  // through it straight away. Queued: the click switches tabs after this
  // signal. The group stays active, since that follows focus anywhere in it.
  connect(this, &QTabWidget::tabBarClicked, this, [this] {
    QTimer::singleShot(0, this, [this] {
      if(DocumentView *doc = currentDocument())
        doc->setFocus(Qt::MouseFocusReason);
    });
  });

  tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tabBar(), &QWidget::customContextMenuRequested, this,
          &EditorGroup::onTabContextMenu);

  // Keep pinned tabs clustered at the left even after a manual drag reorders
  // them across the boundary.
  connect(tabBar(), &QTabBar::tabMoved, this,
          &EditorGroup::enforcePinPartition);

  m_watermark = new Watermark(this);
  m_dropOverlay = new DropOverlay(this);
}

int EditorGroup::addDocument(DocumentView *doc, int at) {
  // Relay link-driven opens up toward the window. UniqueConnection because a
  // tab can pass through addDocument again when dragged between groups.
  connect(doc, &DocumentView::openFileRequested, this,
          &EditorGroup::openFileRequested, Qt::UniqueConnection);
  connect(doc, &DocumentView::editRequested, this, &EditorGroup::editRequested,
          Qt::UniqueConnection);

  // Swap the tab's close/pin button when a contained doc's pin flips.
  // UniqueConnection requires a PMF slot — it asserts on a lambda.
  connect(doc, &DocumentView::pinnedChanged, this,
          &EditorGroup::onDocPinnedChanged, Qt::UniqueConnection);

  connect(doc, &DocumentView::fileStateChanged, this,
          &EditorGroup::refreshFileStates, Qt::UniqueConnection);

  const QString label = literalLabel(doc->displayName());
  const int idx = at < 0 ? addTab(doc, label) : insertTab(at, doc, label);
  installTabButton(idx, doc);
  refreshFileStates();
  setCurrentIndex(idx);
  return idx;
}

DocumentView *EditorGroup::takeDocument(int index) {
  if(index < 0 || index >= count()) return nullptr;
  auto *doc = qobject_cast<DocumentView *>(widget(index));
  if(!doc) return nullptr;
  removeTab(index);  // does not delete; caller takes ownership
  // The doc is leaving this group for good: drop everything addDocument wired
  // from it to us. Otherwise a tab dragged to another group stays connected
  // to both, and each link click is relayed once per group it has lived in.
  doc->disconnect(this);
  if(count() == 0) emit becameEmpty();
  return doc;
}

int EditorGroup::indexOfFile(const QString &canonicalPath) const {
  for(int i = 0; i < count(); ++i) {
    auto *doc = documentAt(i);
    if(doc && doc->filePath() == canonicalPath) return i;
  }
  return -1;
}

DocumentView *EditorGroup::documentAt(int index) const {
  return qobject_cast<DocumentView *>(widget(index));
}

DocumentView *EditorGroup::currentDocument() const {
  return documentAt(currentIndex());
}

void EditorGroup::setHints(const QList<Watermark::Hint> &hints) {
  m_watermark->setHints(hints);
}

void EditorGroup::refreshFileStates() {
  const bool colors =
      QSettings().value(QStringLiteral("view/tabStatusColors"), true).toBool();
  // VS Code's own colours, for dark and for light tabs.
  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  for(int i = 0; i < count(); ++i) {
    const DocumentView *doc = documentAt(i);
    if(!doc) continue;
    QColor color;  // invalid: whatever the style uses
    QString tip = doc->isBundled() ? doc->displayName() : doc->filePath();
    switch(doc->fileState()) {
    case DocumentView::FileState::Normal:
      break;
    case DocumentView::FileState::Updated:
      color = dark ? QColor(0x73, 0xc9, 0x91) : QColor(0x58, 0x7c, 0x0c);
      tip += QLatin1Char('\n') + tr("Updated since you last looked");
      break;
    case DocumentView::FileState::Deleted:
      color = deletedFileColor(palette());
      tip += QLatin1Char('\n') + tr("Deleted from disk");
      break;
    }
    tabBar()->setTabTextColor(i, colors ? color : QColor());
    setTabToolTip(i, tip);
  }
}

void EditorGroup::changeEvent(QEvent *e) {
  QTabWidget::changeEvent(e);
  if(e->type() == QEvent::PaletteChange) refreshFileStates();
}

void EditorGroup::resizeEvent(QResizeEvent *e) {
  QTabWidget::resizeEvent(e);
  m_watermark->setGeometry(rect());
}

void EditorGroup::tabInserted(int index) {
  QTabWidget::tabInserted(index);
  m_watermark->hide();
  emit tabCountChanged();
}

void EditorGroup::tabRemoved(int index) {
  QTabWidget::tabRemoved(index);
  m_watermark->setVisible(count() == 0);
  emit tabCountChanged();
}

void EditorGroup::focusInEvent(QFocusEvent *e) {
  QTabWidget::focusInEvent(e);
  emit activated();
}

void EditorGroup::mousePressEvent(QMouseEvent *e) {
  // QTabWidget itself rarely receives mouse presses (its children do),
  // but if the user clicks the empty area to the right of the tab bar
  // we still want to claim focus.
  emit activated();
  QTabWidget::mousePressEvent(e);
}

void EditorGroup::removeAndDelete(int index) {
  QWidget *w = widget(index);
  if(auto *doc = qobject_cast<DocumentView *>(w)) {
    const QString path = doc->filePath();
    if(!path.isEmpty()) emit tabClosed(path);
  }
  removeTab(index);  // does not delete the page widget
  if(w) w->deleteLater();
  if(count() == 0) emit becameEmpty();
}

void EditorGroup::closeTab(int index) { removeAndDelete(index); }

void EditorGroup::closeAll() {
  // Bulk close — pinned tabs survive (only an explicit Close/X removes one).
  // Walk from the end so each removal leaves lower indices valid; if any
  // pinned tabs remain, the group stays alive instead of collapsing.
  for(int i = count() - 1; i >= 0; --i) {
    auto *doc = documentAt(i);
    if(doc && doc->isPinned()) continue;
    removeAndDelete(i);
  }
}

void EditorGroup::closeOthers(int index) {
  QWidget *keep = widget(index);
  if(!keep) return;
  // Walk from the end so each removal leaves lower indices valid; skip the
  // kept tab (pointer-based, robust to shuffling) and any pinned tab.
  for(int i = count() - 1; i >= 0; --i) {
    if(widget(i) == keep) continue;
    auto *doc = documentAt(i);
    if(doc && doc->isPinned()) continue;
    removeAndDelete(i);
  }
}

void EditorGroup::closeToRight(int index) {
  // Close from the last tab down to just past `index`. Closing a higher index
  // never shifts `index` or anything left of it. Pinned tabs survive.
  for(int i = count() - 1; i > index; --i) {
    auto *doc = documentAt(i);
    if(doc && doc->isPinned()) continue;
    removeAndDelete(i);
  }
}

bool EditorGroup::hasUnpinnedTabs() const {
  for(int i = 0; i < count(); ++i) {
    auto *doc = documentAt(i);
    if(doc && !doc->isPinned()) return true;
  }
  return false;
}

void EditorGroup::nextTab() {
  if(count() <= 1) return;
  setCurrentIndex((currentIndex() + 1) % count());
}

void EditorGroup::previousTab() {
  if(count() <= 1) return;
  setCurrentIndex((currentIndex() - 1 + count()) % count());
}

void EditorGroup::moveCurrentTabRight() {
  const int idx = currentIndex();
  if(idx < 0 || idx >= count() - 1) return;
  // QTabBar::moveTab emits tabMoved, which QTabWidget hooks to keep the
  // page widgets in lockstep with the bar — no separate widget shuffle
  // needed.
  tabBar()->moveTab(idx, idx + 1);
}

void EditorGroup::moveCurrentTabLeft() {
  const int idx = currentIndex();
  if(idx <= 0) return;
  tabBar()->moveTab(idx, idx - 1);
}

void EditorGroup::onCurrentChanged(int index) {
  emit currentDocumentChanged(documentAt(index));
}

void EditorGroup::onDocPinnedChanged() {
  // Swap the affected tab's button between the close and pin roles, then slide
  // it into the pinned cluster (or back out to the unpinned region).
  refreshTabButton(qobject_cast<DocumentView *>(sender()));
  enforcePinPartition();
  // Bulk closes skip pinned tabs, so a pin/unpin can flip whether they're
  // no-ops — let the window re-evaluate the menu/shortcut enable-state.
  emit pinStateChanged();
}

void EditorGroup::enforcePinPartition() {
  if(m_reordering) return;
  m_reordering = true;
  // Stable partition: walk left-to-right, pulling each pinned tab to the next
  // pinned slot. Relative order within each zone is preserved, so a legal
  // reorder sticks while a tab dragged across the boundary snaps back.
  int target = 0;
  for(int i = 0; i < count(); ++i) {
    auto *doc = documentAt(i);
    if(doc && doc->isPinned()) {
      if(i != target) tabBar()->moveTab(i, target);
      ++target;
    }
  }
  m_reordering = false;
}

void EditorGroup::installTabButton(int index, DocumentView *doc) {
  const auto side = QTabBar::ButtonPosition(style()->styleHint(
      QStyle::SH_TabBar_CloseButtonPosition, nullptr, tabBar()));
  const int sz = style()->pixelMetric(QStyle::PM_TabCloseIndicatorWidth,
                                      nullptr, tabBar());

  auto *btn = new TabActionButton(tabBar());
  btn->setIconSize(QSize(sz, sz));

  // One handler serves both roles: a pinned tab's button unpins, otherwise it
  // closes. refreshTabButton() sets the icon/tooltip to match the live role.
  connect(btn, &QAbstractButton::clicked, this, [this, doc] {
    if(doc->isPinned()) {
      doc->setPinned(false);
    } else {
      const int i = indexOf(doc);
      if(i >= 0) closeTab(i);
    }
  });

  // QTabBar auto-created a native close button on insert (setTabsClosable);
  // setTabButton only *hides* the old one, so delete it first or it lingers as
  // an orphaned hidden child of the tab bar until the group is destroyed.
  if(auto *old =
         qobject_cast<QAbstractButton *>(tabBar()->tabButton(index, side)))
    old->deleteLater();
  tabBar()->setTabButton(index, side, btn);
  refreshTabButton(doc);
}

void EditorGroup::refreshTabButton(DocumentView *doc) {
  if(!doc) return;
  const int index = indexOf(doc);
  if(index < 0) return;  // not a tab of this group (e.g. dragged away)

  const auto side = QTabBar::ButtonPosition(style()->styleHint(
      QStyle::SH_TabBar_CloseButtonPosition, nullptr, tabBar()));
  // installTabButton always parents a TabActionButton here, and it stays put
  // for the lifetime of the tab — a plain static_cast is safe.
  auto *btn = static_cast<TabActionButton *>(tabBar()->tabButton(index, side));
  if(!btn) return;

  // Pinned tab shows the pinned codicon (click unpins); else the close glyph.
  if(doc->isPinned()) {
    btn->setGlyph(Codicon::Pinned);
    btn->setToolTip(tr("Unpin"));
  } else {
    btn->setGlyph(Codicon::Close);
    btn->setToolTip(tr("Close"));
  }
}

bool EditorGroup::acceptFileDrop(QDropEvent *e) {
  for(const Qt::DropAction action : {Qt::CopyAction, Qt::LinkAction}) {
    if(!(e->possibleActions() & action)) continue;
    e->setDropAction(action);
    e->accept();
    return true;
  }
  e->ignore();
  return false;
}

void EditorGroup::dragEnterEvent(QDragEnterEvent *e) {
  if(e->mimeData()->hasFormat(TabBar::mimeType())) {
    // Null for a tab that isn't this mdv's: not accepted.
    m_dragSource = TabBar::draggedGroup(e->mimeData());
    if(m_dragSource) e->acceptProposedAction();
    return;
  }

  // OS file drag — accept anything that carries local file URLs. We
  // don't show the split-zone overlay for OS drops; the entire group
  // is the drop target.
  if(e->mimeData()->hasUrls()) {
    for(const auto all = e->mimeData()->urls(); const QUrl &url : all) {
      if(url.isLocalFile()) {
        acceptFileDrop(e);
        return;
      }
    }
  }
}

void EditorGroup::dragMoveEvent(QDragMoveEvent *e) {
  if(e->mimeData()->hasFormat(TabBar::mimeType())) {
    // Pinned tabs can't change groups, and a tab of another mdv can't come
    // here — reject so the OS shows the forbidden cursor and the drop no-ops.
    if(!TabBar::draggedGroup(e->mimeData()) ||
       TabBar::draggedTabIsPinned(e->mimeData())) {
      hideDropOverlay();
      e->ignore();
      return;
    }
    const DropZone zone = zoneAt(e->position().toPoint());
    // Same-group center: tab is already here. Same for an edge when the
    // tab is this group's only one: the split would be what is here now.
    // No overlay; ignore the move so the OS shows a "no-drop" cursor.
    const bool noop = zone == ZoneNone || (m_dragSource == this &&
                                           (zone == ZoneTab || count() == 1));
    if(noop) {
      hideDropOverlay();
      e->ignore();
      return;
    }
    showDropOverlay(zone);
    e->acceptProposedAction();
    return;
  }

  if(e->mimeData()->hasUrls()) acceptFileDrop(e);
}

void EditorGroup::dragLeaveEvent(QDragLeaveEvent *) {
  hideDropOverlay();
  m_dragSource = nullptr;
}

void EditorGroup::dropEvent(QDropEvent *e) {
  hideDropOverlay();

  // OS file drop — handled separately from internal tab drags.
  if(e->mimeData()->hasUrls() &&
     !e->mimeData()->hasFormat(TabBar::mimeType())) {
    QStringList paths;
    for(const auto all = e->mimeData()->urls(); const QUrl &url : all) {
      if(url.isLocalFile()) paths << url.toLocalFile();
    }
    if(!paths.isEmpty() && acceptFileDrop(e)) {
      // Make this group the active one before the open routes through
      // openFile(), so the file opens in the group it was dropped on.
      // Taking the focus isn't enough to do that: a drag from a file
      // manager arrives while mdv's window is inactive, where setFocus()
      // only notes who gets the focus later and no focus-in is delivered.
      setFocus();
      emit activated();
      emit filesDropped(paths);
    }
    return;
  }

  if(!e->mimeData()->hasFormat(TabBar::mimeType())) return;
  // Pinned tabs never cross groups (dragMoveEvent already rejects, but guard
  // the drop too).
  if(TabBar::draggedTabIsPinned(e->mimeData())) return;

  int idx = -1;
  EditorGroup *source = TabBar::draggedGroup(e->mimeData(), &idx);
  if(!source) return;

  const DropZone zone = zoneAt(e->position().toPoint());
  if(zone == ZoneNone) return;
  // The tab is already here. For this group's only tab that goes for the
  // edges too: taking it out to split would empty the group, which is then
  // removed, leaving nowhere for the tab to go.
  if(source == this && (zone == ZoneTab || count() == 1)) return;

  DocumentView *doc = source->takeDocument(idx);
  if(!doc) return;

  if(zone == ZoneTab) {
    addDocument(doc);
  } else {
    EditorArea *area = findArea(this);
    if(area) {
      area->splitWith(this, sideForZone(zone), doc);
    } else {
      // Defensive — shouldn't happen given how groups are constructed.
      addDocument(doc);
    }
  }

  m_dragSource = nullptr;
  e->acceptProposedAction();
}

QRect EditorGroup::bodyRect() const {
  QRect r = rect();
  if(tabBar()->isVisible()) {
    r.setTop(tabBar()->geometry().bottom() + 1);
  }
  return r;
}

EditorGroup::DropZone EditorGroup::zoneAt(const QPoint &pos) const {
  const QRect body = bodyRect();
  if(!body.contains(pos)) return ZoneNone;

  const int x = pos.x() - body.left();
  const int y = pos.y() - body.top();
  const int w = body.width();
  const int h = body.height();

  // Left/right strips: outer ~25% of width, full body height.
  if(x < w * 25 / 100) return ZoneLeft;
  if(x > w * 75 / 100) return ZoneRight;

  // Central column (~middle 50% of width): top/bottom 25% of height
  // are vertical splits; middle 50% is the tab-append zone.
  if(y < h * 25 / 100) return ZoneTop;
  if(y > h * 75 / 100) return ZoneBottom;
  return ZoneTab;
}

QRect EditorGroup::zoneRect(DropZone z) const {
  const QRect body = bodyRect();
  const int w = body.width();
  const int h = body.height();
  switch(z) {
  case ZoneLeft:
    return {body.left(), body.top(), w / 2, h};
  case ZoneRight:
    return {body.left() + w / 2, body.top(), w - w / 2, h};
  case ZoneTop:
    return {body.left(), body.top(), w, h / 2};
  case ZoneBottom:
    return {body.left(), body.top() + h / 2, w, h - h / 2};
  case ZoneTab:
    // Inset slightly so the indicator reads as "land in this group"
    // rather than "occupy the whole group."
    return body.adjusted(w / 10, h / 10, -w / 10, -h / 10);
  default:
    return {};
  }
}

void EditorGroup::showDropOverlay(DropZone z) {
  const QRect r = zoneRect(z);
  if(!r.isValid()) {
    hideDropOverlay();
    return;
  }
  m_dropOverlay->setGeometry(r);
  m_dropOverlay->raise();
  m_dropOverlay->show();
}

void EditorGroup::hideDropOverlay() { m_dropOverlay->hide(); }

void EditorGroup::onTabContextMenu(const QPoint &pos) {
  const int index = tabBar()->tabAt(pos);
  if(index < 0) return;

  auto *doc = documentAt(index);
  if(!doc) return;

  QMenu menu(this);
  populateTabContextMenu(&menu, doc);
  menu.exec(tabBar()->mapToGlobal(pos));
}

void EditorGroup::populateTabContextMenu(QMenu *menu, DocumentView *doc) {
  if(!doc) return;
  const int index = indexOf(doc);
  if(index < 0) return;  // doc isn't a tab of this group

  auto *pinAction = menu->addAction(tr("&Pin"));
  pinAction->setCheckable(true);
  pinAction->setChecked(doc->isPinned());
  connect(pinAction, &QAction::toggled, doc, &DocumentView::setPinned);

  auto *watchAction = menu->addAction(tr("&Watch for changes"));
  watchAction->setCheckable(true);
  watchAction->setEnabled(!doc->isBundled());
  watchAction->setChecked(doc->isWatching());
  connect(watchAction, &QAction::toggled, doc, &DocumentView::setWatching);

  auto *outlineAction = menu->addAction(tr("Show &Outline"));
  outlineAction->setCheckable(true);
  outlineAction->setChecked(doc->outlineVisible());
  connect(outlineAction, &QAction::toggled, doc,
          &DocumentView::setOutlineVisible);

  auto *propertiesAction = menu->addAction(tr("Show Prop&erties"));
  propertiesAction->setCheckable(true);
  propertiesAction->setEnabled(doc->hasProperties());
  propertiesAction->setChecked(doc->hasProperties() &&
                               doc->propertiesVisible());
  connect(propertiesAction, &QAction::toggled, doc,
          &DocumentView::setPropertiesVisible);

  menu->addSeparator();

  // "Split" entries open a fresh DocumentView for the same file in a
  // new group on the chosen side, with the source group's scroll position
  // carried over — useful for side-by-side viewing of a single document.
  auto splitOpen = [this, doc](EditorArea::SplitSide side) {
    EditorArea *area = findArea(this);
    if(!area) return;
    // Capture a document-relative anchor (character offset) rather than
    // the raw scrollbar value — the new group has a different width and
    // the markdown reflows, so absolute scrollbar values don't carry
    // meaning across groups. Both source and clone need to re-anchor
    // after the split because both groups' widths change.
    const int anchor = doc->topAnchor();
    auto *clone = new DocumentView;
    // The same page, so the same Properties panel: the anchor counts it.
    clone->setPropertiesVisible(doc->propertiesVisible());
    clone->setPropertiesExpanded(doc->propertiesExpanded());
    clone->setFootnotesExpanded(doc->footnotesExpanded());
    if(!clone->loadFile(doc->filePath())) {
      delete clone;
      return;
    }
    // And the same branches of it open, or the page above the anchor would
    // be shorter here than there.
    clone->setOpenProperties(doc->openProperties());
    clone->scrollToAnchor(anchor);
    area->splitWith(this, side, clone);
    // Source's layout changed too (it just got narrower) — re-anchor it
    // so both groups show the same character at the top.
    doc->scrollToAnchor(anchor);
  };

  auto *splitRightAction = menu->addAction(tr("Split &Right"));
  connect(splitRightAction, &QAction::triggered, this, [splitOpen] {
    splitOpen(EditorArea::Right);
  });

  auto *splitDownAction = menu->addAction(tr("Split &Down"));
  connect(splitDownAction, &QAction::triggered, this, [splitOpen] {
    splitOpen(EditorArea::Bottom);
  });

  menu->addSeparator();

  auto *closeAction = menu->addAction(tr("&Close"));
  connect(closeAction, &QAction::triggered, this, [this, index] {
    closeTab(index);
  });

  // Pin-aware enable states: the bulk closes skip pinned tabs, so each greys
  // out when nothing it would touch is unpinned. One pass computes both.
  bool unpinnedOther = false;
  bool unpinnedRight = false;
  for(int i = 0; i < count(); ++i) {
    auto *d = documentAt(i);
    if(!d || d->isPinned()) continue;
    if(i != index) unpinnedOther = true;
    if(i > index) unpinnedRight = true;
  }

  auto *closeOthersAction = menu->addAction(tr("Close &Others"));
  closeOthersAction->setEnabled(unpinnedOther);
  connect(closeOthersAction, &QAction::triggered, this, [this, index] {
    closeOthers(index);
  });

  auto *closeRightAction = menu->addAction(tr("Close to the &Right"));
  closeRightAction->setEnabled(unpinnedRight);
  connect(closeRightAction, &QAction::triggered, this, [this, index] {
    closeToRight(index);
  });

  // Closes every unpinned tab in this group; the group collapses if nothing
  // is left (unless it's the last one). Greyed when all tabs are pinned.
  auto *closeGroupAction = menu->addAction(tr("Close &Group"));
  closeGroupAction->setEnabled(hasUnpinnedTabs());
  connect(closeGroupAction, &QAction::triggered, this, [this] {
    closeAll();
  });
}
