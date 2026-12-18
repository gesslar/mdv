// How long mdv takes over the things a reader waits for, and how much memory
// it uses doing them. Run with `make benchmark`; see DEVELOPMENT.md.
//
//     mdv_benchmark                        measure, and print a table
//     mdv_benchmark --save FILE            also keep the numbers
//     mdv_benchmark --compare OLD [NEW]    NEW, or a fresh run, next to OLD
//
// It reports, and never fails over a number: those depend on the machine. It
// does fail if what it timed didn't happen. Every time is the fastest of
// several passes, the one the rest of the machine disturbed least.

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QMap>
#include <QProcess>
#include <QSettings>
#include <QSysInfo>
#include <QTextBlock>
#include <QTextStream>
#include <QThread>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>

#include "ContentTheme.h"
#include "DocumentHarness.h"
#include "EditorArea.h"
#include "EditorGroup.h"
#include "EmojiFont.h"
#include "MainWindow.h"
#include "Markdown.h"
#include "TestSupport.h"

#ifdef Q_OS_WIN
// windows.h first: psapi.h needs it.
#include <windows.h>

#include <psapi.h>
#elif defined(Q_OS_MACOS)
#include <mach/mach.h>
#include <sys/resource.h>
#include <sys/sysctl.h>
#else
#include <malloc.h>
#include <unistd.h>
#endif

using namespace mdvtest;
using namespace std::chrono_literals;

namespace {

// Raise when a change here makes the numbers mean something else. Runs with
// different versions aren't compared.
constexpr int kVersion = 1;
constexpr int kPasses = 7;

// How long to let timers and deferred work run, between measurements...
constexpr auto kRest = 20ms;
// ...and where something slower has to finish first: a new window, the file
// watcher starting up, memory being given back.
constexpr auto kSettle = 200ms;
// How often to look at what the page shows.
constexpr auto kLookEvery = 2ms;
// When to give up on something that should have happened long ago.
constexpr auto kGiveUp = 10s;
constexpr int kGiveUpMs = std::chrono::milliseconds(kGiveUp).count();

[[noreturn]] void fail(const QString &why) {
  QTextStream(stderr) << "benchmark: " << why << '\n';
  std::exit(1);
}

void require(bool happened, const char *what) {
  if(!happened) fail(QStringLiteral("this did not happen: ") + what);
}

// === The machine =========================================================

QString firstLine(const QString &path) {
  QFile f(path);
  if(!f.open(QIODevice::ReadOnly)) return {};
  return QString::fromUtf8(f.readLine()).trimmed();
}

#ifdef Q_OS_MACOS
QString sysctlText(const char *name) {
  char text[256] = {};
  size_t size = sizeof(text) - 1;
  return sysctlbyname(name, text, &size, nullptr, 0) == 0
             ? QString::fromUtf8(text)
             : QString();
}
#endif

// The model, which also gives a virtual machine away. Never its name.
QString machine() {
#ifdef Q_OS_WIN
  const QSettings bios(
      QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\System\\BIOS"),
      QSettings::NativeFormat);
  return (bios.value(QStringLiteral("SystemManufacturer")).toString() + ' ' +
          bios.value(QStringLiteral("SystemProductName")).toString())
      .trimmed();
#elif defined(Q_OS_MACOS)
  return sysctlText("hw.model");
#else
  return (firstLine(QStringLiteral("/sys/class/dmi/id/sys_vendor")) + ' ' +
          firstLine(QStringLiteral("/sys/class/dmi/id/product_name")))
      .trimmed();
#endif
}

QString processor() {
  QString name;
#ifdef Q_OS_WIN
  name = QSettings(QStringLiteral("HKEY_LOCAL_MACHINE\\HARDWARE\\DESCRIPTION\\"
                                  "System\\CentralProcessor\\0"),
                   QSettings::NativeFormat)
             .value(QStringLiteral("ProcessorNameString"))
             .toString()
             .trimmed();
#elif defined(Q_OS_MACOS)
  name = sysctlText("machdep.cpu.brand_string");
#else
  QFile info(QStringLiteral("/proc/cpuinfo"));
  if(info.open(QIODevice::ReadOnly)) {
    for(const QByteArray &line : info.readAll().split('\n')) {
      if(!line.startsWith("model name")) continue;
      name = QString::fromUtf8(line.mid(line.indexOf(':') + 1)).trimmed();
      break;
    }
  }
#endif
  if(name.isEmpty()) name = QSysInfo::currentCpuArchitecture();
  return QStringLiteral("%1, %2 threads")
      .arg(name)
      .arg(QThread::idealThreadCount());
}

QString memoryFitted() {
  double bytes = 0;
#ifdef Q_OS_WIN
  MEMORYSTATUSEX status;
  status.dwLength = sizeof(status);
  if(GlobalMemoryStatusEx(&status)) bytes = double(status.ullTotalPhys);
#elif defined(Q_OS_MACOS)
  int64_t size = 0;
  size_t length = sizeof(size);
  if(sysctlbyname("hw.memsize", &size, &length, nullptr, 0) == 0)
    bytes = double(size);
#else
  bytes = static_cast<double>(sysconf(_SC_PHYS_PAGES)) *
          static_cast<double>(sysconf(_SC_PAGESIZE));
#endif
  return QString::number(bytes / (1 << 30), 'f', 1) + QStringLiteral(" GB");
}

QString powerSetting() {
#ifdef Q_OS_WIN
  const QString plan =
      QSettings(QStringLiteral("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\"
                               "Control\\Power\\User\\PowerSchemes"),
                QSettings::NativeFormat)
          .value(QStringLiteral("ActivePowerScheme"))
          .toString()
          .toLower();
  if(plan.startsWith(QLatin1String("381b4222")))
    return QStringLiteral("Balanced");
  if(plan.startsWith(QLatin1String("8c5e7fda")))
    return QStringLiteral("High performance");
  if(plan.startsWith(QLatin1String("a1841308")))
    return QStringLiteral("Power saver");
  return plan;
#elif defined(Q_OS_MACOS)
  // "powermode 2" on Macs with a choice of three, "lowpowermode 1" on others.
  QProcess pmset;
  pmset.start(QStringLiteral("/usr/bin/pmset"), {QStringLiteral("-g")});
  if(!pmset.waitForFinished(kGiveUpMs)) return {};
  for(const QByteArray &line : pmset.readAllStandardOutput().split('\n')) {
    const QByteArrayList part = line.simplified().split(' ');
    if(part.size() < 2 || !part[0].endsWith("powermode")) continue;
    if(part[1] == "1") return QStringLiteral("Low power");
    if(part[1] == "2") return QStringLiteral("High power");
    return QStringLiteral("Automatic");
  }
  return {};
#else
  return firstLine(
      QStringLiteral("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"));
#endif
}

QString compiler() {
#ifdef __clang__
  return QStringLiteral("Clang " __clang_version__);
#elif defined(__GNUC__)
  return QStringLiteral("GCC " __VERSION__);
#elif defined(_MSC_VER)
  return QStringLiteral("MSVC %1").arg(_MSC_VER);
#else
  return QStringLiteral("unknown");
#endif
}

// === Memory ==============================================================

// What this process holds right now, in MB.
double memoryNow() {
#ifdef Q_OS_WIN
  PROCESS_MEMORY_COUNTERS counters;
  GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
  return double(counters.WorkingSetSize) / (1 << 20);
#elif defined(Q_OS_MACOS)
  mach_task_basic_info info;
  mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
  task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
            reinterpret_cast<task_info_t>(&info), &count);
  return double(info.resident_size) / (1 << 20);
#else
#ifdef __GLIBC__
  malloc_trim(0);  // freed, but not handed back yet
#endif
  QFile f(QStringLiteral("/proc/self/statm"));
  if(!f.open(QIODevice::ReadOnly)) return 0;
  return f.readAll().split(' ').value(1).toDouble() *
         static_cast<double>(sysconf(_SC_PAGESIZE)) / (1 << 20);
#endif
}

double memoryPeak() {
#ifdef Q_OS_WIN
  PROCESS_MEMORY_COUNTERS counters;
  GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
  return double(counters.PeakWorkingSetSize) / (1 << 20);
#elif defined(Q_OS_MACOS)
  rusage usage;
  getrusage(RUSAGE_SELF, &usage);
  return double(usage.ru_maxrss) / (1 << 20);
#else
  QFile f(QStringLiteral("/proc/self/status"));
  if(!f.open(QIODevice::ReadOnly)) return 0;
  for(const QByteArray &line : f.readAll().split('\n'))
    if(line.startsWith("VmHWM:"))
      return line.mid(6).trimmed().split(' ').first().toDouble() / 1024;
  return 0;
#endif
}

// === Results =============================================================

struct Row {
  QString key;   // how a saved run names it
  QString what;  // how the table does
  QString unit;
  double value;
};

struct Run {
  QMap<QString, QString> about;
  QList<Row> rows;

  void add(const QString &key, const QString &what, const QString &unit,
           double value) {
    rows << Row{.key = key, .what = what, .unit = unit, .value = value};
    QTextStream(stderr) << '.' << Qt::flush;
  }
};

const QStringList &aboutKeys() {
  static const QStringList keys = {
      QStringLiteral("mdv"),       QStringLiteral("machine"),
      QStringLiteral("processor"), QStringLiteral("memory"),
      QStringLiteral("power"),     QStringLiteral("system"),
      QStringLiteral("qt"),        QStringLiteral("compiler"),
      QStringLiteral("build"),     QStringLiteral("window"),
      QStringLiteral("benchmark")};
  return keys;
}

// What has to match for two runs to be comparable.
const QStringList &sameKeys() {
  static const QStringList keys = {
      QStringLiteral("machine"),  QStringLiteral("processor"),
      QStringLiteral("memory"),   QStringLiteral("power"),
      QStringLiteral("build"),    QStringLiteral("window"),
      QStringLiteral("benchmark")};
  return keys;
}

void save(const Run &run, const QString &path) {
  QFile f(path);
  if(!f.open(QIODevice::WriteOnly | QIODevice::Text))
    fail(QStringLiteral("cannot write ") + path);
  QTextStream out(&f);
  for(const QString &key : aboutKeys())
    out << "about\t" << key << '\t' << run.about.value(key) << '\n';
  for(const Row &row : run.rows)
    out << "result\t" << row.key << '\t' << row.what << '\t' << row.unit << '\t'
        << QString::number(row.value, 'f', 3) << '\n';
}

Run load(const QString &path) {
  QFile f(path);
  if(!f.open(QIODevice::ReadOnly | QIODevice::Text))
    fail(QStringLiteral("cannot read ") + path);
  Run run;
  for(const QString &line : QString::fromUtf8(f.readAll()).split('\n')) {
    const QStringList part = line.split('\t');
    if(part.size() == 3 && part[0] == QLatin1String("about"))
      run.about.insert(part[1], part[2]);
    else if(part.size() == 5 && part[0] == QLatin1String("result"))
      run.rows << Row{.key = part[1],
                      .what = part[2],
                      .unit = part[3],
                      .value = part[4].toDouble()};
  }
  if(run.rows.isEmpty()) fail(path + QStringLiteral(" holds no saved run"));
  return run;
}

QString shown(const Row &row) {
  const int decimals = row.unit.isEmpty() || row.value >= 100 ? 0 : 1;
  return (QString::number(row.value, 'f', decimals) + ' ' + row.unit).trimmed();
}

void print(const Run &run, const std::optional<Run> &old = {}) {
  QTextStream out(stdout);
  out << '\n';
  for(const QString &key : aboutKeys()) {
    const QString now = run.about.value(key);
    const QString then = old ? old->about.value(key) : now;
    if(now.isEmpty() && then.isEmpty()) continue;
    out << key.leftJustified(11)
        << (then == now ? now : then + QStringLiteral("  ->  ") + now) << '\n';
  }
  out << '\n';
  if(old)
    out << QString().leftJustified(52)
        << QStringLiteral("before").rightJustified(12)
        << QStringLiteral("after").rightJustified(12) << '\n';
  QString group;
  for(const Row &row : run.rows) {
    if(const QString g = row.key.section('/', 0, 0); g != group) {
      if(!group.isEmpty()) out << '\n';
      group = g;
    }
    out << row.what.leftJustified(52);
    if(old) {
      const auto it =
          std::find_if(old->rows.cbegin(), old->rows.cend(), [&](const Row &r) {
            return r.key == row.key;
          });
      const bool known = it != old->rows.cend();
      out << (known ? shown(*it) : QStringLiteral("-")).rightJustified(12)
          << shown(row).rightJustified(12);
      // Two runs of the same code differ by up to a tenth, and by a
      // millisecond or two.
      if(known && row.unit == QLatin1String("ms") && row.value > 0 &&
         it->value > 0 && std::abs(it->value - row.value) >= 2) {
        const double times = it->value / row.value;
        if(times >= 1.15)
          out << "   " << QString::number(times, 'f', 1) << "x faster";
        else if(times <= 1 / 1.15)
          out << "   " << QString::number(1 / times, 'f', 1) << "x slower";
      }
    } else {
      out << shown(row).rightJustified(12);
    }
    out << '\n';
  }
}

// === Measuring ===========================================================

// The whole page laid out and painted, with nothing left for later.
void finish(QWidget *window, DocumentView *view) {
  QCoreApplication::sendPostedEvents();
  (void)browserOf(view)->document()->documentLayout()->documentSize();
  QCoreApplication::sendPostedEvents();
  window->repaint();
}

double timed(const std::function<void()> &work) {
  QElapsedTimer timer;
  timer.start();
  work();
  return static_cast<double>(timer.nsecsElapsed()) / 1e6;
}

// Let timers and deferred deletes run between two measurements.
void rest(std::chrono::milliseconds time = kRest) {
  QElapsedTimer timer;
  timer.start();
  do {
    QCoreApplication::processEvents(QEventLoop::AllEvents, kLookEvery);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  } while(timer.durationElapsed() < time);
}

QByteArray prose(int paragraphs) {
  QByteArray md;
  for(int i = 0; i < paragraphs; ++i) {
    const QByteArray n = QByteArray::number(i);
    if(i % 20 == 0) md += "## Section " + n + "\n\n";
    md += "Paragraph " + n +
          " has *some* words in it, with a [link](https://example.com) and "
          "`code`, long enough to wrap on a page of the usual width.\n\n";
  }
  return md;
}

QByteArray code(int blocks) {
  QByteArray md;
  for(int i = 0; i < blocks; ++i) {
    md += "## Block " + QByteArray::number(i) + "\n\nParagraph " +
          QByteArray::number(i) + " has the code below.\n\n```cpp\n";
    for(int j = 0; j < 12; ++j)
      md += "int value" + QByteArray::number(j) +
            " = compute(\"text\", 42);  // note\n";
    md += "```\n\n";
  }
  return md;
}

bool shows(DocumentView *view, const QString &text) {
  return !browserOf(view)->document()->find(text).isNull();
}

constexpr QSize kWindow(1300, 950);

// The times for one document, in a window of its own.
void measureDocument(Run &run, const QString &key, const QString &name,
                     const QByteArray &text, int middle) {
  resetState();
  const QString path =
      writeFile(sandbox().path(), key + QStringLiteral(".md"), text);
  const QString label =
      QStringLiteral("%1, %2 KB: ").arg(name).arg(text.size() / 1024);
  const QByteArray word = "Paragraph " + QByteArray::number(middle) + " has ";
  require(text.contains(word), "the test document has the line to change");

  QMap<QString, double> best;
  const auto note = [&best](const char *what, double ms) {
    const QString k = QString::fromLatin1(what);
    best[k] = best.contains(k) ? std::min(best[k], ms) : ms;
  };

  const QString source = QString::fromUtf8(text);
  for(int pass = 0; pass <= kPasses; ++pass) {
    const bool warmUp = pass == 0;  // highlighting rules and fonts load once
    const auto keep = [&](const char *what, double ms) {
      if(!warmUp) note(what, ms);
    };
    writeFile(sandbox().path(), key + QStringLiteral(".md"), text);

    keep("html", timed([&] {
           require(!mdv::renderMarkdown(source).html.isEmpty(), "rendering");
         }));

    EditorArea area;
    area.resize(kWindow);
    area.show();
    rest();

    DocumentView *view = nullptr;
    QElapsedTimer opening;
    opening.start();
    view = area.openFile(path);
    require(view != nullptr, "opening");
    QCoreApplication::sendPostedEvents();
    area.repaint();
    keep("seen", static_cast<double>(opening.nsecsElapsed()) / 1e6);
    finish(&area, view);
    keep("open", static_cast<double>(opening.nsecsElapsed()) / 1e6);
    require(shows(view, QString::fromUtf8(word).trimmed()), "opening");
    view->setWatching(false);  // reloads are timed by hand
    rest();

    // Read from the middle, like someone partway through.
    QScrollBar *bar = vbarOf(view);
    bar->setValue(bar->maximum() / 2);
    rest();

    QByteArray edited = text;
    edited.replace(word, "Paragraph " + QByteArray::number(middle) +
                             " changed" + QByteArray::number(pass) + " ");
    writeFile(sandbox().path(), key + QStringLiteral(".md"), edited);
    keep("word", timed([&] {
           view->reload();
           finish(&area, view);
         }));
    require(shows(view, QStringLiteral("changed%1").arg(pass)),
            "reloading after one word changed");
    rest();

    edited += "\nAdded" + QByteArray::number(pass) + " at the end.\n";
    writeFile(sandbox().path(), key + QStringLiteral(".md"), edited);
    keep("line", timed([&] {
           view->reload();
           finish(&area, view);
         }));
    require(shows(view, QStringLiteral("Added%1").arg(pass)),
            "reloading after a line was added");
    rest();

    // What Preferences does when a new theme, or a new size, is applied.
    const auto palette = browserOf(view)->palette();
    // The single theme, picked by hand: a fresh install follows the system,
    // and would take no notice of it.
    QSettings().setValue(QStringLiteral("theme/followSystem"), false);
    QSettings().setValue(QStringLiteral("theme/content"),
                         pass % 2 ? QStringLiteral("blackboard")
                                  : QStringLiteral("whiteboard"));
    keep("theme", timed([&] {
           ContentTheme::active().reload();
           view->refresh();
           finish(&area, view);
         }));
    if(pass > 0)
      require(browserOf(view)->palette() != palette, "changing the theme");
    rest();

    const qreal height = browserOf(view)->document()->size().height();
    QSettings().setValue(QStringLiteral("fonts/prose.size"), 20 + pass);
    keep("font", timed([&] {
           view->refresh();
           finish(&area, view);
         }));
    require(browserOf(view)->document()->size().height() != height,
            "changing the font size");
    QSettings().remove(QStringLiteral("fonts/prose.size"));
    view->refresh();
    rest();

    const int percent = view->zoomPercent();
    keep("zoom", timed([&] {
           view->zoomIn();
           finish(&area, view);
         }));
    require(view->zoomPercent() > percent, "zooming");
    view->resetZoom();
    rest();

    const QPointer<DocumentView> closing = view;
    keep("close", timed([&] {
           area.activeGroup()->closeTab(0);
           QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
           area.repaint();
         }));
    require(closing.isNull(), "closing");
  }

  const auto rows = std::to_array<std::pair<const char *, const char *>>({
      {"seen", "open, until the first screen shows"},
      {"open", "open, until the whole page is ready"},
      {"html", "  of which Markdown to HTML"},
      {"word", "reload, one word changed"},
      {"line", "reload, a line added at the end"},
      {"theme", "change the theme"},
      {"font", "change the font size"},
      {"zoom", "zoom in"},
      {"close", "close the tab"},
  });
  for(const auto &[id, what] : rows)
    run.add(key + '/' + QString::fromLatin1(id),
            label + QString::fromLatin1(what), QStringLiteral("ms"),
            best.value(QString::fromLatin1(id)));
}

// A program that writes the file ten times a second, while someone reads.
void measureLive(Run &run) {
  resetState();
  constexpr int kWrites = 40;
  constexpr auto kEvery = 100ms;
  const QByteArray body = prose(800);
  const auto content = [&](int version) {
    QByteArray md = "Status " + QByteArray::number(version) + "\n\n" + body;
    for(int i = 1; i <= version; ++i)
      md += "Logged " + QByteArray::number(i) + ".\n\n";
    return md;
  };
  const QString name = QStringLiteral("live.md");
  const QString path = writeFile(sandbox().path(), name, content(0));
  EditorArea area;
  area.resize(kWindow);
  area.show();
  DocumentView *view = area.openFile(path);
  require(view != nullptr, "opening the live file");
  finish(&area, view);
  vbarOf(view)->setValue(vbarOf(view)->maximum() / 2);
  rest(kSettle);

  QTextBrowser *browser = browserOf(view);
  const int reading = browser->cursorForPosition(QPoint(2, 40)).blockNumber();
  const auto y = [&] {
    return browser
        ->cursorRect(
            QTextCursor(browser->document()->findBlockByNumber(reading)))
        .top();
  };
  const int start = y();

  // On a thread of its own, as another program would be: a slow redraw holds
  // up the reader, never the writer.
  QElapsedTimer clock;
  clock.start();
  std::array<std::atomic<qint64>, kWrites + 1> writtenAt{};
  const std::unique_ptr<QThread> writer(QThread::create([&] {
    for(int version = 1; version <= kWrites; ++version) {
      const QByteArray next = content(version);
      const auto early = version * kEvery - clock.durationElapsed();
      if(early > 0ms) QThread::sleep(early);
      writtenAt[version] = clock.elapsed();
      writeFile(sandbox().path(), name, next);
    }
  }));
  writer->start();

  int seen = 0;
  int updates = 0;
  int moved = 0;
  double late = 0;
  while(seen < kWrites &&
        clock.durationElapsed() < kWrites * kEvery + kGiveUp) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, kLookEvery);
    QThread::sleep(200us);  // or this spins, and competes with the writer
    const int now =
        browser->document()->firstBlock().text().section(' ', 1).toInt();
    moved = std::max(moved, std::abs(y() - start));
    if(now <= seen) continue;
    // The oldest change that hadn't been shown waited the longest.
    late = std::max(late,
                    static_cast<double>(clock.elapsed() - writtenAt[seen + 1]));
    seen = now;
    ++updates;
  }
  writer->wait();
  require(seen == kWrites, "showing the last version of a live file");
  const QString label = QStringLiteral("file written 40 times in 4 s: ");
  run.add(QStringLiteral("live/updates"),
          label + QStringLiteral("updates seen"), {}, updates);
  run.add(QStringLiteral("live/late"), label + QStringLiteral("longest wait"),
          QStringLiteral("ms"), late);
  run.add(QStringLiteral("live/moved"), label + QStringLiteral("page moved by"),
          QStringLiteral("px"), moved);
}

// Memory, measured first, before anything else has used any.
void measureMemory(Run &run) {
  resetState();
  const QByteArray text = prose(800);
  const QString name = QStringLiteral("memory.md");
  const QString path = writeFile(sandbox().path(), name, text);
  EditorArea area;
  area.resize(kWindow);
  area.show();
  rest();
  // Once, so what is loaded on first use isn't counted against the document.
  finish(&area, area.openFile(path));
  area.activeGroup()->closeTab(0);
  rest(kSettle);

  const double empty = memoryNow();
  DocumentView *view = area.openFile(path);
  finish(&area, view);
  view->setWatching(false);
  rest(kSettle);
  const double one = memoryNow();
  const auto reloads = [&](int from, int count) {
    for(int i = from; i < from + count; ++i) {
      writeFile(sandbox().path(), name,
                "Version " + QByteArray::number(i) + "\n\n" + text);
      view->reload();
      finish(&area, view);
      rest(1ms);
    }
    rest(kSettle);
  };
  reloads(0, 10);
  const double before = memoryNow();
  reloads(10, 100);
  require(shows(view, QStringLiteral("Version 109")), "reloading 110 times");
  const double after = memoryNow();
  const QString mb = QStringLiteral("MB");
  run.add(QStringLiteral("memory/document"),
          QStringLiteral("memory for one open document, %1 KB")
              .arg(text.size() / 1024),
          mb, std::max(0.0, one - empty));
  run.add(QStringLiteral("memory/reloads"),
          QStringLiteral("memory gained over 100 reloads"), mb,
          std::max(0.0, after - before));
}

// mdv from nothing to a page on the screen: a fresh process each time.
void measureStart(Run &run) {
  const QString path =
      writeFile(sandbox().path(), QStringLiteral("start.md"), prose(75));
  double best = 0;
  for(int i = 0; i < kPasses; ++i) {
    QProcess child;
    child.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    const double ms = timed([&] {
      child.start(QCoreApplication::applicationFilePath(),
                  {QStringLiteral("--start"), path});
      require(child.waitForFinished(kGiveUpMs) && child.exitCode() == 0,
              "starting mdv");
    });
    if(i == 0 || ms < best) best = ms;
  }
  run.add(QStringLiteral("start/shown"),
          QStringLiteral("start mdv, show a 10 KB file, and quit"),
          QStringLiteral("ms"), best);
}

int startOnce(const QString &path) {
#ifndef Q_OS_MACOS
  EmojiFont::install();  // as main() does
#endif
  MainWindow window;
  window.resize(kWindow);
  window.show();
  DocumentView *view = window.openFile(path);
  require(view != nullptr, "opening");
  finish(&window, view);
  return 0;
}

Run measure() {
  Run run;
  const QString power = powerSetting();
  run.about = {
      {QStringLiteral("mdv"), qEnvironmentVariable("MDV_COMMIT", "unknown")},
      {QStringLiteral("machine"), machine()},
      {QStringLiteral("processor"), processor()},
      {QStringLiteral("memory"), memoryFitted()},
      {QStringLiteral("power"),
       power.isEmpty() ? QStringLiteral("unknown") : power},
      {QStringLiteral("system"), QSysInfo::prettyProductName() +
                                     QStringLiteral(", kernel ") +
                                     QSysInfo::kernelVersion()},
      {QStringLiteral("qt"), QString::fromLatin1(qVersion())},
      {QStringLiteral("compiler"), compiler()},
      {QStringLiteral("build"), QStringLiteral(MDV_BUILD_TYPE)},
      {QStringLiteral("window"), QStringLiteral("%1 x %2, %3")
                                     .arg(kWindow.width())
                                     .arg(kWindow.height())
                                     .arg(QGuiApplication::platformName())},
      {QStringLiteral("benchmark"), QString::number(kVersion)},
  };
  QTextStream(stderr) << "Measuring, for about a minute " << Qt::flush;
  measureMemory(run);
  measureStart(run);
  measureDocument(run, QStringLiteral("text"), QStringLiteral("text"),
                  prose(800), 400);
  measureDocument(run, QStringLiteral("long"), QStringLiteral("text"),
                  prose(8000), 4000);
  measureDocument(run, QStringLiteral("code"), QStringLiteral("code"),
                  code(480), 240);
  measureLive(run);
  run.add(QStringLiteral("peak/memory"),
          QStringLiteral("most memory used in this run"), QStringLiteral("MB"),
          memoryPeak());
  QTextStream(stderr) << '\n';
  return run;
}

}  // namespace

int main(int argc, char **argv) {
  prepareEnvironment("MdvBenchmark");
  QApplication app(argc, argv);
  useTestStyle();
  const QStringList args = QApplication::arguments().mid(1);
  const auto option = [&](const char *name) {
    const qsizetype i = args.indexOf(QLatin1String(name));
    return i < 0 ? QString() : args.value(i + 1);
  };

  int code = 0;
  if(const QString path = option("--start"); !path.isEmpty()) {
    code = startOnce(path);
  } else {
    const QString before = option("--compare");
    const qsizetype i = args.indexOf(QLatin1String("--compare"));
    const QString after = i < 0 ? QString() : args.value(i + 2);
    std::optional<Run> old;
    if(!before.isEmpty()) old = load(before);  // before a minute of measuring
    const Run run =
        after.isEmpty() || after.startsWith('-') ? measure() : load(after);
    if(const QString to = option("--save"); !to.isEmpty()) save(run, to);
    if(old) {
      for(const QString &key : sameKeys())
        if(old->about.value(key) != run.about.value(key))
          fail(QStringLiteral("these runs can't be compared, %1 differs: "
                              "\"%2\" and \"%3\"")
                   .arg(key, old->about.value(key), run.about.value(key)));
    }
    print(run, old);
  }
  removeLeftovers();
  return code;
}
