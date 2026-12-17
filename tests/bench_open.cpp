// Times opening a (large) PDF in the real main window: easypdf-bench file.pdf [more.pdf ...]
// Prints the time to open (synchronous part), to the first painted page, to show the bookmark
// tree, open its first level and read all of it, to jump to the middle page, to list every
// comment, and the resident memory before and after scrolling the thumbnails. Not shipped.
#include <algorithm>
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QListWidget>
#include <QScrollBar>
#include <QTreeWidget>
#include <cstdio>
#include <cstring>

#include "../src/app/mainwindow.h"
#include "../src/app/pageview.h"
#include "../src/app/sidebar.h"
#include "easypdf/document.h"

static long statusKb(const char* key) {
  QFile f("/proc/self/status");
  if (!f.open(QIODevice::ReadOnly)) return -1;
  const int n = int(std::strlen(key));
  for (const QByteArray& l : f.readAll().split('\n'))
    if (l.startsWith(key)) return l.mid(n).trimmed().split(' ').value(0).toLong();
  return -1;
}
static long rssKb() { return statusKb("VmRSS:"); }

static long pssKb() {  // proportional set size: shared library pages split between processes
  QFile f("/proc/self/smaps_rollup");
  if (!f.open(QIODevice::ReadOnly)) return -1;
  for (const QByteArray& l : f.readAll().split('\n'))
    if (l.startsWith("Pss:")) return l.mid(4).trimmed().split(' ').value(0).toLong();
  return -1;
}

static void settle(int ms = 0) {
  QElapsedTimer t;
  t.start();
  do QApplication::processEvents(QEventLoop::AllEvents, 5);
  while (t.elapsed() < ms);
}

int main(int argc, char** argv) {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
  for (int i = 1; i < argc; ++i) {
    const QString path = QString::fromLocal8Bit(argv[i]);
    std::printf("== %s\n", argv[i]);
    {  // core alone
      const long rss00 = rssKb();
      QElapsedTimer t;
      t.start();
      auto d = easypdf::Document::open(path.toStdString());
      const double tOpen = t.nsecsElapsed() / 1e6;
      if (!d) { std::printf("cannot open\n"); continue; }
      t.restart();
      size_t n = 0;
      std::function<void(const std::vector<easypdf::OutlineItem>&)> count =
          [&](const std::vector<easypdf::OutlineItem>& v) { for (auto& o : v) { ++n; count(o.children); } };
      count(d->outline());
      const double tOutline = t.nsecsElapsed() / 1e6;
      const long rssDoc = rssKb() - rss00;
      t.restart();
      for (int p = 0; p < d->pageCount(); ++p) d->pageSize(p);
      std::printf("core: open %.1f ms (+%.1f MB), outline %.1f ms (%zu items), page sizes %.1f ms "
                  "(%d pages)\n", tOpen, rssDoc / 1024.0, tOutline, n, t.nsecsElapsed() / 1e6,
                  d->pageCount());
    }
    const long rss0 = rssKb();
    MainWindow w;
    w.resize(1280, 800);
    w.show();
    settle(50);
    auto* view = w.findChild<PageView*>();
    auto* side = w.findChild<Sidebar*>();
    QElapsedTimer t;
    t.start();
    w.openFiles({path});
    const double tOpen = t.nsecsElapsed() / 1e6;
    view = w.findChildren<PageView*>().last();
    view->viewport()->repaint();
    const double tPaint = t.nsecsElapsed() / 1e6;
    settle();
    const double tIdle = t.nsecsElapsed() / 1e6;
    const long rssOpen = rssKb() - rss0;
    t.restart();
    side->setCurrentWidget(side->bookmarkTree());
    QApplication::processEvents();
    side->bookmarkTree()->repaint();
    const double tShow = t.nsecsElapsed() / 1e6;
    t.restart();
    QTreeWidget* tree = side->bookmarkTree();
    const int top = tree->topLevelItemCount();
    const int opened = std::min(top, 20);  // what a person clicks open, one at a time
    for (int k = 0; k < opened; ++k) {
      tree->topLevelItem(k)->setExpanded(true);  // loads the next level
      tree->repaint();
    }
    const double tExpand = t.nsecsElapsed() / 1e6 / std::max(1, opened);
    t.restart();
    size_t all = 0;
    std::function<void(const std::vector<easypdf::OutlineItem>&)> count =
        [&](const std::vector<easypdf::OutlineItem>& v) { for (auto& o : v) { ++all; count(o.children); } };
    count(side->outlineItems());  // every level
    const double tAll = t.nsecsElapsed() / 1e6;
    t.restart();
    view->goToPage(view->document()->pageCount() / 2);
    view->viewport()->repaint();
    const double tJump = t.nsecsElapsed() / 1e6;
    t.restart();
    side->setCurrentIndex(2);  // Comments (BENCH_NO_COMMENTS=1: skip, to see thumbnails alone)
    while (!qEnvironmentVariableIsSet("BENCH_NO_COMMENTS") && side->commentsPending())
      QApplication::processEvents();
    const double tComments = t.nsecsElapsed() / 1e6;
    const int nComments = qobject_cast<QTreeWidget*>(side->widget(2))->topLevelItemCount();
    const long rssComments = rssKb() - rss0;
    side->setCurrentIndex(0);  // Pages
    settle(300);  // let background work (thumbnails) run a little
    const double mem = (rssKb() - rss0) / 1024.0;
    auto* thumbs = qobject_cast<QListWidget*>(side->widget(0));
    t.restart();
    for (int k = 0; k < 40; ++k) {  // scroll through the whole thumbnail list
      thumbs->verticalScrollBar()->setValue(thumbs->verticalScrollBar()->maximum() * k / 39);
      settle(60);
    }
    const double tScroll = t.nsecsElapsed() / 1e6;
    const int nThumbs = side->renderedThumbnailCount();
    t.restart();
    side->setDocument(nullptr);  // what a tab switch away and back does
    side->setDocument(view->document());
    const double tSwitch = t.nsecsElapsed() / 1e6;
    std::printf("gui:  open %.1f ms, first page painted %.1f ms, events idle %.1f ms\n", tOpen,
                tPaint, tIdle);
    std::printf("      bookmarks shown %.1f ms (%d top level), opening one %.2f ms, "
                "all read %.1f ms (%zu items)\n", tShow, top, tExpand, tAll, all);
    std::printf("      jump to middle %.1f ms, comments listed %.1f ms (%d)\n", tJump, tComments,
                nComments);
    std::printf("      memory: opened +%.1f MB, comments listed +%.1f MB, pages tab +%.1f MB, "
                "after scrolling all thumbnails (%.0f ms) +%.1f MB, %d thumbnails, %d pages "
                "loaded\n", rssOpen / 1024.0, rssComments / 1024.0, mem, tScroll,
                (rssKb() - rss0) / 1024.0, nThumbs, view->document()->loadedPageCount());
    std::printf("      sidebar rebuilt (tab switch) %.1f ms; resident %.1f MB\n", tSwitch,
                rssKb() / 1024.0);
    // Scroll through up to 500 pages from the middle, one screen per step.
    t.restart();
    const int from = view->document()->pageCount() / 2;
    const int to = std::min(view->document()->pageCount(), from + 500);
    for (int p = from; p < to; ++p) {
      view->goToPage(p);
      view->viewport()->repaint();
      QApplication::processEvents();
    }
    settle(50);
    std::printf("      scrolled %d pages %.1f ms: memory +%.1f MB, %d pages parsed, %d rendered "
                "pages cached, %d reloads\n", to - from, t.nsecsElapsed() / 1e6,
                (rssKb() - rss0) / 1024.0, view->document()->loadedPageCount(), view->cachedPages(),
                view->document()->reloadCount());
    // 50 jumps to far-apart pages (a fixed sequence), each painted.
    t.restart();
    unsigned seed = 12345;
    const int pages = view->document()->pageCount();
    for (int k = 0; k < 50; ++k) {
      seed = seed * 1103515245u + 12345u;
      view->goToPage(int((seed >> 8) % unsigned(pages)));
      view->viewport()->repaint();
      QApplication::processEvents();
    }
    settle(50);
    std::printf("      50 page jumps %.1f ms: memory +%.1f MB (resident %.1f MB, Pss %.1f MB)\n",
                t.nsecsElapsed() / 1e6, (rssKb() - rss0) / 1024.0, rssKb() / 1024.0,
                pssKb() / 1024.0);
    settle(1300);  // idle: freed memory goes back to the system
    std::printf("      idle 1.3 s: memory +%.1f MB (resident %.1f MB, peak %.1f MB)\n",
                (rssKb() - rss0) / 1024.0, rssKb() / 1024.0, statusKb("VmHWM:") / 1024.0);
    std::fflush(stdout);
    if (qEnvironmentVariableIsSet("BENCH_NO_SNAPSHOT")) continue;
    if (view->document()->canReload()) {  // 0.5: the first snapshot of an untouched document
      t.restart();
      const size_t copy = view->document()->sourceBytes().size();
      std::printf("      first undo snapshot (file copy) %.1f ms (%.1f MB)\n",
                  t.nsecsElapsed() / 1e6, copy / 1048576.0);
    }
    t.restart();  // what a later undo snapshot costs (a rewrite)
    const size_t snap = view->document()->saveToMemory().size();
    std::printf("      undo snapshot %.1f ms (%.1f MB)\n", t.nsecsElapsed() / 1e6, snap / 1048576.0);
    std::fflush(stdout);
  }
  return 0;
}
