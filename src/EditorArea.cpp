
#include "EditorArea.h"

#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QSplitter>
#include <QTabBar>
#include <QVBoxLayout>
#include <algorithm>

#include "DocumentView.h"
#include "EditorGroup.h"
#include "FilePath.h"

namespace {
constexpr int kClosedStackLimit = 50;
}

EditorArea::EditorArea(QWidget *parent) : QWidget(parent) {
  m_layout = new QVBoxLayout(this);
  m_layout->setContentsMargins(0, 0, 0, 0);

  // The per-group focusInEvent only fires when the QTabWidget itself is
  // focused. Click into a child QTextBrowser and focus lands there
  // instead, leaving the active group stale. Listening to the global
  // focus signal lets us find whichever group actually contains the
  // newly focused widget.
  connect(qApp, &QApplication::focusChanged, this, &EditorArea::onFocusChanged);

  auto *initial = makeGroup();
  setRoot(initial);
  setActive(initial);
}

EditorArea::~EditorArea() {
  // Deleted while it has the focus, it would otherwise be told half gone that
  // the focus moved.
  disconnect(qApp, nullptr, this, nullptr);
}

DocumentView *EditorArea::openFile(const QString &path) {
  const QString canonical = mdv::canonicalPath(path);

  if(const int existing = m_active->indexOfFile(canonical); existing >= 0) {
    m_active->setCurrentIndex(existing);
    DocumentView *doc = m_active->documentAt(existing);
    // Focus the content on every open path (menu, recent, reopen, drop), not
    // just the ones that incidentally restore focus to the tab widget. Keeps
    // keyboard scrolling and Ctrl+F live without a click into the document.
    if(doc) doc->setFocus();
    return doc;
  }

  auto *doc = new DocumentView(m_active);
  if(!doc->loadFile(path)) {
    delete doc;
    return nullptr;
  }

  m_active->addDocument(doc);
  doc->setFocus();
  return doc;
}

void EditorArea::splitActive(SplitSide side) {
  EditorGroup *newGroup = splitInternal(m_active, side);
  if(newGroup) {
    setActive(newGroup);
    newGroup->setFocus();
  }
}

void EditorArea::splitWith(EditorGroup *target, SplitSide side,
                           DocumentView *doc) {
  EditorGroup *newGroup = splitInternal(target, side);
  if(!newGroup) {
    // Fall back to adding to the target so we don't drop the doc on the
    // floor.
    if(doc) target->addDocument(doc);
    return;
  }
  if(doc) newGroup->addDocument(doc);
  setActive(newGroup);
  newGroup->setFocus();
}

EditorGroup *EditorArea::splitInternal(EditorGroup *target, SplitSide side) {
  if(!target) return nullptr;

  const Qt::Orientation wanted =
      (side == Left || side == Right) ? Qt::Horizontal : Qt::Vertical;
  const bool newGroupAfter = (side == Right || side == Bottom);

  // Capture target's current dimension *before* any reparenting — the
  // new splitter won't have a valid width/height until Qt lays it out
  // again, which hasn't happened yet at this point in the call.
  const int targetDim =
      (wanted == Qt::Horizontal) ? target->width() : target->height();
  const int half = targetDim / 2;
  const int otherHalf = targetDim - half;

  auto *newGroup = makeGroup();

  // Same-orientation parent splitter → insert in place, no extra nesting.
  // Split target's slice between target and the new group so both end up
  // half the size target used to occupy.
  if(auto *parentSplit = qobject_cast<QSplitter *>(target->parentWidget());
     parentSplit && parentSplit->orientation() == wanted) {
    const int idx = parentSplit->indexOf(target);
    QList<int> sizes = parentSplit->sizes();

    parentSplit->insertWidget(newGroupAfter ? idx + 1 : idx, newGroup);

    sizes[idx] = otherHalf;                             // target's new size
    sizes.insert(newGroupAfter ? idx + 1 : idx, half);  // new group's size
    parentSplit->setSizes(sizes);
    return newGroup;
  }

  // Wrap target in a new splitter of the wanted orientation. The new
  // splitter takes target's old position in the layout (or replaces
  // root if target was root).
  auto *split = new QSplitter(wanted, this);
  split->setChildrenCollapsible(false);

  auto installChildren = [&] {
    if(newGroupAfter) {
      split->addWidget(target);
      split->addWidget(newGroup);
    } else {
      split->addWidget(newGroup);
      split->addWidget(target);
    }
  };

  if(target == m_root) {
    m_layout->removeWidget(target);
    installChildren();
    setRoot(split);
  } else {
    auto *parentSplit = qobject_cast<QSplitter *>(target->parentWidget());
    Q_ASSERT(parentSplit);
    const int idx = parentSplit->indexOf(target);
    QWidget *displaced = parentSplit->replaceWidget(idx, split);
    Q_ASSERT(displaced == target);
    installChildren();
  }

  // Sizes are positional in the splitter's child list; both arrangements
  // (target@0 + newGroup@1, or newGroup@0 + target@1) need half/half so
  // the literal pair {half, otherHalf} is correct either way.
  split->setSizes({half, otherHalf});

  return newGroup;
}

DocumentView *EditorArea::currentDocument() const {
  return m_active ? m_active->currentDocument() : nullptr;
}

void EditorArea::onGroupActivated() {
  auto *group = qobject_cast<EditorGroup *>(sender());
  if(group) setActive(group);
}

void EditorArea::onGroupEmpty() {
  auto *group = qobject_cast<EditorGroup *>(sender());
  if(!group) return;

  // The last surviving group is preserved as an empty placeholder; we
  // never end up with zero groups in the area.
  const auto groups = allGroups();
  if(groups.size() <= 1) return;

  auto *parentSplit = qobject_cast<QSplitter *>(group->parentWidget());
  if(!parentSplit) {
    // group is the root yet there's another group somewhere? Shouldn't
    // happen given our tree shape — bail safely.
    return;
  }

  // Only a collapse of the ACTIVE group needs a new active group. If the
  // user is working in a different group that is still open, that one stays
  // active — closing some other group's last tab must not move it.
  const bool wasActive = (group == m_active);

  group->setParent(nullptr);
  group->deleteLater();
  updateTabBars();

  // If the splitter now has only one child, collapse it into its parent.
  if(parentSplit->count() == 1) {
    QWidget *survivor = parentSplit->widget(0);
    survivor->setParent(nullptr);  // detach from parentSplit
    replaceInParent(parentSplit, survivor);
    parentSplit->deleteLater();
    m_sizesBefore.remove(parentSplit);
  }

  // The active group is gone: promote a surviving group so File→Open has a
  // target (and m_active never dangles).
  if(wasActive) {
    const auto remaining = allGroups();
    if(!remaining.isEmpty()) {
      setActive(remaining.first());
      remaining.first()->setFocus();
    }
  }
}

void EditorArea::onGroupCurrentDocumentChanged(DocumentView *doc) {
  // Only the active group's current-doc changes surface upward.
  if(sender() != m_active) return;
  if(m_fullScreen) applyFullScreen();  // it may be a new one
  emit currentDocumentChanged(doc);
}

void EditorArea::onFocusChanged(QWidget *, QWidget *now) {
  if(!now || !isAncestorOf(now)) return;

  for(QWidget *w = now; w && w != this; w = w->parentWidget()) {
    if(auto *group = qobject_cast<EditorGroup *>(w)) {
      setActive(group);
      return;
    }
  }
}

void EditorArea::setRoot(QWidget *w) {
  if(m_root && m_root != w) {
    m_layout->removeWidget(m_root);
  }
  m_root = w;
  if(w->parentWidget() != this) w->setParent(this);
  m_layout->addWidget(w);
}

void EditorArea::setActive(EditorGroup *group) {
  if(m_active == group) return;
  m_active = group;
  if(m_fullScreen) applyFullScreen();
  emit currentDocumentChanged(group ? group->currentDocument() : nullptr);
}

void EditorArea::setFullScreen(bool on) {
  if(m_fullScreen == on) return;
  m_fullScreen = on;
  applyFullScreen();
}

void EditorArea::applyFullScreen() {
  // The active group first, and the focus in it: hiding a group that has the
  // focus would pass it on to some other one.
  if(m_active) {
    m_active->show();
    const QWidget *focus = QApplication::focusWidget();
    if(m_fullScreen && focus && isAncestorOf(focus) &&
       !m_active->isAncestorOf(focus)) {
      if(DocumentView *doc = m_active->currentDocument()) doc->setFocus();
      else m_active->setFocus();
    }
  }
  showGroups(m_root);
  if(!m_fullScreen) m_sizesBefore.clear();
  updateTabBars();

  const auto groups = allGroups();
  for(EditorGroup *group : groups) {
    for(int i = 0; i < group->count(); ++i)
      if(DocumentView *doc = group->documentAt(i))
        doc->setPageOnly(m_fullScreen);
  }
}

void EditorArea::showGroups(QWidget *w) {
  auto *split = qobject_cast<QSplitter *>(w);
  if(!split) return;
  if(m_fullScreen && !m_sizesBefore.contains(split))
    m_sizesBefore.insert(split, split->sizes());
  for(int i = 0; i < split->count(); ++i) {
    QWidget *child = split->widget(i);
    if(!child) continue;
    child->setVisible(!m_fullScreen || child == m_active ||
                      child->isAncestorOf(m_active));
    showGroups(child);
  }
  if(m_fullScreen) return;
  // Evenly, if it came about or changed in full screen.
  const QList<int> sizes = m_sizesBefore.value(split);
  split->setSizes(sizes.size() == split->count()
                      ? sizes
                      : QList<int>(split->count(), 1 << 16));
}

void EditorArea::registerGroup(EditorGroup *group) const {
  connect(group, &EditorGroup::activated, this, &EditorArea::onGroupActivated);
  connect(group, &EditorGroup::tabCountChanged, this,
          &EditorArea::updateTabBars);
  connect(group, &EditorGroup::becameEmpty, this, &EditorArea::onGroupEmpty);
  connect(group, &EditorGroup::currentDocumentChanged, this,
          &EditorArea::onGroupCurrentDocumentChanged);
  connect(group, &EditorGroup::tabClosed, this, &EditorArea::onTabClosed);
  connect(group, &EditorGroup::filesDropped, this, &EditorArea::filesDropped);
  connect(group, &EditorGroup::openFileRequested, this,
          &EditorArea::openFileRequested);
  connect(group, &EditorGroup::editRequested, this, &EditorArea::editRequested);
  connect(group, &EditorGroup::pinStateChanged, this,
          &EditorArea::pinStateChanged);
}

void EditorArea::onTabClosed(const QString &filePath) {
  if(filePath.isEmpty()) return;
  m_closedStack.removeAll(filePath);  // dedupe; most-recent wins
  m_closedStack.prepend(filePath);
  while(m_closedStack.size() > kClosedStackLimit) m_closedStack.removeLast();
  emit closedTabsChanged();
}

bool EditorArea::reopenLastClosed() {
  if(m_closedStack.isEmpty()) return false;
  // Walk past any entries that no longer exist on disk.
  while(!m_closedStack.isEmpty()) {
    const QString path = m_closedStack.takeFirst();
    if(QFile::exists(path)) {
      emit closedTabsChanged();
      openFile(path);
      return true;
    }
  }
  emit closedTabsChanged();  // every entry was stale; the stack is empty now
  return false;
}

void EditorArea::closeAllInActive() {
  if(m_active) m_active->closeAll();
}

void EditorArea::closeAllEverywhere() {
  // Snapshot the groups before iterating — group destruction during the
  // loop would otherwise invalidate live iteration over allGroups().
  const auto groups = allGroups();
  for(EditorGroup *group : groups) group->closeAll();
}

void EditorArea::replaceInParent(QWidget *child, QWidget *replacement) {
  if(child == m_root) {
    setRoot(replacement);
    return;
  }
  auto *parentSplit = qobject_cast<QSplitter *>(child->parentWidget());
  if(!parentSplit) return;
  const int idx = parentSplit->indexOf(child);
  parentSplit->replaceWidget(idx, replacement);
}

EditorGroup *EditorArea::makeGroup() {
  auto *group = new EditorGroup(this);
  group->setHints(m_hints);
  registerGroup(group);
  updateTabBars();
  return group;
}

void EditorArea::updateTabBars() {
  const auto groups = allGroups();
  const bool show = !m_fullScreen && (groups.size() > 1 || documentCount() > 1);
  for(EditorGroup *group : groups) group->tabBar()->setVisible(show);
}

QList<EditorGroup *> EditorArea::allGroups() const {
  return findChildren<EditorGroup *>();
}

void EditorArea::setHints(const QList<Watermark::Hint> &hints) {
  m_hints = hints;
  const auto groups = allGroups();
  for(EditorGroup *group : groups) group->setHints(hints);
}

int EditorArea::documentCount() const {
  int count = 0;
  const auto groups = allGroups();
  for(const EditorGroup *group : groups) count += group->count();
  return count;
}

bool EditorArea::isOpen(const QString &canonicalPath) const {
  const auto groups = allGroups();
  return std::ranges::any_of(groups, [&](const EditorGroup *group) {
    return group->indexOfFile(canonicalPath) >= 0;
  });
}

bool EditorArea::hasUnpinnedTabs() const {
  const auto groups = allGroups();
  return std::ranges::any_of(groups, [](const EditorGroup *group) {
    return group->hasUnpinnedTabs();
  });
}
