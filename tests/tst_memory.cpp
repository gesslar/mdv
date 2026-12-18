// What a long session does over and over must not leave a little more memory
// in use each time. A leak checker can't see that: whatever piles up is still
// held by something, and freed when the window closes.

#include <QPixmapCache>
#include <QSettings>
#include <QTabWidget>
#include <QTest>

#include <functional>

#include "ContentTheme.h"
#include "DocumentHarness.h"
#include "EditorArea.h"
#include "EditorGroup.h"
#include "TestSupport.h"

#ifdef __has_feature
#if __has_feature(address_sanitizer)
#define MDV_ASAN
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) && !defined(MDV_ASAN)
#define MDV_ASAN
#endif

#ifdef MDV_ASAN
#include <sanitizer/allocator_interface.h>
#elif defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

using namespace mdvtest;

// Bytes handed out and not given back. Exact, unlike what the system says the
// process holds, which keeps some of what was freed.
static qint64 inUse() {
#ifdef MDV_ASAN
  return qint64(__sanitizer_get_current_allocated_bytes());
#elif defined(Q_OS_WIN)
  // A program has several heaps here, and Qt's is not always the first.
  HANDLE heaps[256];
  const DWORD count = GetProcessHeaps(256, heaps);
  if(count == 0 || count > 256) return -1;
  qint64 total = 0;
  for(DWORD i = 0; i < count; ++i) {
    HeapLock(heaps[i]);
    PROCESS_HEAP_ENTRY entry = {};
    while(HeapWalk(heaps[i], &entry))
      if(entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) total += entry.cbData;
    HeapUnlock(heaps[i]);
  }
  return total;
#elif defined(Q_OS_MACOS)
  malloc_statistics_t stats = {};
  malloc_zone_statistics(nullptr, &stats);
  return qint64(stats.size_in_use);
#elif defined(__GLIBC__)
  const struct mallinfo2 info = mallinfo2();
  return static_cast<qint64>(info.uordblks) + static_cast<qint64>(info.hblkhd);
#else
  return -1;
#endif
}

class TestMemory : public QObject {
  Q_OBJECT

  QString m_path;
  std::unique_ptr<EditorArea> m_area;

  DocumentView *view() const { return m_area->currentDocument(); }

  static void settle() {
    for(int i = 0; i < 3; ++i) {
      QCoreApplication::processEvents();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
  }

  void write(const QByteArray &text) const {
    writeFile(sandbox().path(), QStringLiteral("memory.md"), text);
  }

private slots:
  // Qt keeps pictures of scroll bars and the like, up to 10 MB of them, and
  // would still be filling that up.
  void initTestCase() { QPixmapCache::setCacheLimit(0); }

  void init() {
    resetState();
    m_path = writeFile(sandbox().path(), QStringLiteral("memory.md"), page());
    m_area = std::make_unique<EditorArea>();
    m_area->resize(900, 600);
    m_area->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_area.get()));
    QVERIFY(m_area->openFile(m_path));
    view()->setWatching(false);
    settle();
  }

  void cleanup() {
    m_area.reset();
    settle();
  }

  static QByteArray page() {
    return longDocument(6, 4) +
           "\n```cpp\nint main() { return 0; }\n```\n\n| a | b |\n| - | - |\n"
           "| 1 | 2 |\n";
  }

  void doingItAgainAndAgainAddsNothing_data() {
    using Step = std::function<void(int)>;
    QTest::addColumn<Step>("step");

    QTest::newRow("reload, nothing changed") << Step([this](int) {
      view()->reload();
    });
    // Same length every time, so that the text itself takes the same room.
    const auto edit = [this](const QByteArray &from, const QByteArray &to,
                             int round) {
      QByteArray text = page();
      text.replace(from, to + QByteArray::number(1000 + round));
      write(text);
      view()->reload();
    };
    QTest::newRow("reload, one word changed") << Step([edit](int round) {
      edit("Paragraph 3.3", "Paragraph ", round);
    });
    QTest::newRow("reload, all of it changed") << Step([edit](int round) {
      edit("lorem", "lorem", round);
    });
    QTest::newRow("change the theme") << Step([this](int round) {
      // The single theme, picked by hand: a fresh install follows the system,
      // and would take no notice of it.
      QSettings().setValue(QStringLiteral("theme/followSystem"), false);
      QSettings().setValue(QStringLiteral("theme/content"),
                           round % 2 ? QStringLiteral("blackboard")
                                     : QStringLiteral("whiteboard"));
      ContentTheme::active().reload();
      view()->refresh();
    });
    QTest::newRow("change the font size") << Step([this](int round) {
      QSettings().setValue(QStringLiteral("fonts/prose.size"),
                           round % 2 ? 14 : 18);
      view()->refresh();
    });
    QTest::newRow("zoom in and out") << Step([this](int round) {
      round % 2 ? view()->zoomIn() : view()->zoomOut();
    });
    QTest::newRow("show and hide the outline") << Step([this](int) {
      view()->toggleOutline();
    });
    QTest::newRow("search, and reload") << Step([this, edit](int round) {
      view()->showFindBar();
      findInputOf(view())->setText(round % 2 ? QStringLiteral("lorem")
                                             : QStringLiteral("ipsum"));
      edit("Paragraph 3.3", "Paragraph ", round);
    });
    QTest::newRow("open and close a tab") << Step([this](int) {
      const QString other =
          writeFile(sandbox().path(), QStringLiteral("other.md"), page());
      QVERIFY(m_area->openFile(other));
      settle();
      m_area->activeGroup()->closeTab(m_area->activeGroup()->currentIndex());
    });
    QTest::newRow("split and close the split") << Step([this](int) {
      m_area->splitActive(EditorArea::Right);
      QVERIFY(m_area->openFile(m_path));
      settle();
      m_area->closeAllInActive();
    });
  }

  void doingItAgainAndAgainAddsNothing() {
    using Step = std::function<void(int)>;
    QFETCH(Step, step);
    if(inUse() < 0) QSKIP("no way to count memory on this system");

    // Counts on from one call to the next, so that an edit is always a new one:
    // something kept for every version of a page would go unseen otherwise.
    int round = 0;
    const auto rounds = [&](int count) {
      for(const int end = round + count; round < end; ++round) {
        step(round);
        settle();
        if(QTest::currentTestFailed()) return;
      }
    };
    // Fonts, themes and the like are kept once used, and Qt keeps room for the
    // text of a page that is edited. Let all that happen first.
    rounds(kRounds);
    const qint64 before = inUse();
    rounds(kRounds);
    const qint64 each = (inUse() - before) / kRounds;
    if(qEnvironmentVariableIsSet("MDV_SHOW_MEMORY"))
      qInfo("%lld bytes a time", static_cast<long long>(each));
    QVERIFY2(each < kAllowed,
             qPrintable(QStringLiteral("%1 bytes more each time").arg(each)));
  }

private:
  static constexpr int kRounds = 250;
  // Some of what Qt keeps still shows. Its room for text can grow by 64 KB,
  // once, which is 262 bytes a round. On Windows it also remembers the names of
  // the pictures it drew, about 500 bytes for each new theme or tab. A small
  // page left behind is 58 KB a round.
  static constexpr int kAllowed = 1024;
};

MDV_TEST_MAIN(TestMemory)
#include "tst_memory.moc"
