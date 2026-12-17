// Times opening a (large) PDF in the real main window: easypdf-bench file.pdf [more.pdf ...]
// Prints the time to open (synchronous part), to the first painted page, to show and expand the
// bookmark tree, to jump to the middle page, and the resident memory. Not shipped.
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTreeWidget>
#include <cstdio>

#include "../src/app/mainwindow.h"
#include "../src/app/pageview.h"
#include "../src/app/sidebar.h"
#include "easypdf/document.h"

static long rssKb() {
  QFile f("/proc/self/status");
  if (!f.open(QIODevice::ReadOnly)) return -1;
  for (const QByteArray& l : f.readAll().split('\n'))
    if (l.startsWith("VmRSS:")) return l.mid(6).trimmed().split(' ').value(0).toLong();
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
      t.restart();
      for (int p = 0; p < d->pageCount(); ++p) d->pageSize(p);
      std::printf("core: open %.1f ms, outline %.1f ms (%zu items), page sizes %.1f ms (%d pages)\n",
                  tOpen, tOutline, n, t.nsecsElapsed() / 1e6, d->pageCount());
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
    t.restart();
    side->setCurrentWidget(side->bookmarkTree());
    QApplication::processEvents();
    side->bookmarkTree()->repaint();
    const double tShow = t.nsecsElapsed() / 1e6;
    t.restart();
    side->bookmarkTree()->expandAll();
    side->bookmarkTree()->repaint();
    const double tExpand = t.nsecsElapsed() / 1e6;
    t.restart();
    view->goToPage(view->document()->pageCount() / 2);
    view->viewport()->repaint();
    const double tJump = t.nsecsElapsed() / 1e6;
    settle(300);  // let background work (thumbnails) run a little
    std::printf("gui:  open %.1f ms, first page painted %.1f ms, events idle %.1f ms\n", tOpen,
                tPaint, tIdle);
    std::printf("      bookmarks shown %.1f ms, expanded all %.1f ms, jump to middle %.1f ms\n",
                tShow, tExpand, tJump);
    std::printf("      memory +%.1f MB\n", (rssKb() - rss0) / 1024.0);
    std::fflush(stdout);
  }
  return 0;
}
