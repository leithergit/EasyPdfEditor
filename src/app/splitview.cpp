// Split viewing and rulers: the split helpers and the MainWindow parts that create, switch
// and remove splits (kept out of mainwindow.cpp, which only calls in here).
#include "splitview.h"

#include <QEvent>
#include <QLayout>
#include <QMenu>
#include <QSplitter>
#include <QStackedWidget>
#include <functional>

#include "mainwindow.h"
#include "pageview.h"
#include "ruler.h"

namespace {

const char kSplitName[] = "easypdfSplit";

// Reports the pane a press or the focus lands in (before the view handles the press, so the
// tool moves to the pane first). A child of the splitter: it goes with it.
class PaneWatcher : public QObject {
 public:
  PaneWatcher(QSplitter* s, std::function<void(PageView*)> fn) : QObject(s), fn_(std::move(fn)) {}
  void watch(PageView* v) {
    v->installEventFilter(this);
    v->viewport()->installEventFilter(this);
  }
  void unwatch(PageView* v) {
    v->removeEventFilter(this);
    v->viewport()->removeEventFilter(this);
  }

 protected:
  bool eventFilter(QObject* o, QEvent* e) override {
    if (e->type() == QEvent::FocusIn || e->type() == QEvent::MouseButtonPress) {
      auto* w = static_cast<QWidget*>(o);
      // The view itself, or its viewport.
      PageView* v = static_cast<PageView*>(w->parent() == parent() ? w : w->parentWidget());
      fn_(v);
    }
    return false;
  }

 private:
  std::function<void(PageView*)> fn_;
};

PaneWatcher* watcherOf(QSplitter* s) {
  return static_cast<PaneWatcher*>(s->findChild<QObject*>(QStringLiteral("paneWatcher"), Qt::FindDirectChildrenOnly));
}

}  // namespace

namespace split {

QSplitter* of(const PageView* v) {
  QWidget* p = v && v->peer() ? v->parentWidget() : nullptr;
  return p && p->objectName() == QLatin1String(kSplitName) ? static_cast<QSplitter*>(p) : nullptr;
}

QWidget* host(PageView* v) {
  QSplitter* s = of(v);
  return s ? static_cast<QWidget*>(s) : v;
}

}  // namespace split

// ---------------------------------------------------------------- MainWindow parts
void MainWindow::addSplitActions(QMenu* view) {
  view->addSeparator();
  splitHAct_ = view->addAction(tr("Split &Horizontally"));
  splitHAct_->setToolTip(tr("Show the document twice, one pane above the other"));
  splitHAct_->setStatusTip(splitHAct_->toolTip());
  connect(splitHAct_, &QAction::triggered, this, [this] { splitView(Qt::Vertical); });
  splitVAct_ = view->addAction(tr("Split &Vertically"));
  splitVAct_->setToolTip(tr("Show the document twice, the panes side by side"));
  splitVAct_->setStatusTip(splitVAct_->toolTip());
  connect(splitVAct_, &QAction::triggered, this, [this] { splitView(Qt::Horizontal); });
  unsplitAct_ = view->addAction(tr("Re&move Split"));
  connect(unsplitAct_, &QAction::triggered, this, [this] { removeSplit(); });
  docActions_ << splitHAct_ << splitVAct_;
  rulersAct_ = view->addAction(tr("&Rulers"));
  rulersAct_->setCheckable(true);
  rulersAct_->setShortcut(QKeySequence(tr("Ctrl+R")));
  rulersAct_->setChecked(ruler::enabled());
  connect(rulersAct_, &QAction::toggled, this, &MainWindow::setRulers);
  // Filled when first opened: nothing of it is built at start-up.
  QMenu* units = view->addMenu(tr("Ruler &Units"));
  connect(units, &QMenu::aboutToShow, units, [units] { ruler::addUnitActions(units); });
  ruler::apply(view_);  // the spare view of the empty window
}

void MainWindow::setRulers(bool on) {
  ruler::setEnabled(on);
  if (rulersAct_->isChecked() != on) rulersAct_->setChecked(on);
  for (PageView* v : pages_->findChildren<PageView*>()) on ? ruler::attach(v) : ruler::detach(v);
}

void MainWindow::updateSplitActions() {
  if (unsplitAct_) unsplitAct_->setEnabled(cur_ && split::of(cur_->view));
}

void MainWindow::splitView(Qt::Orientation o) {
  if (!cur_) return;
  DocumentTab* t = cur_;
  if (QSplitter* s = split::of(t->view)) {  // already split: only turn it
    s->setOrientation(o);
    const int half = (o == Qt::Horizontal ? s->width() : s->height()) / 2;
    s->setSizes({half, half});
    return;
  }
  PageView* a = t->view;
  const int page = a->currentPage();
  auto* s = new QSplitter(o, pages_);
  s->setObjectName(QLatin1String(kSplitName));
  s->setChildrenCollapsible(false);
  s->setHandleWidth(1);
  auto* watch = new PaneWatcher(s, [this](PageView* v) { setActivePane(v); });
  watch->setObjectName(QStringLiteral("paneWatcher"));
  pages_->insertWidget(pages_->indexOf(a), s);
  pages_->removeWidget(a);  // (which hides it)
  s->addWidget(a);
  a->show();
  // The second pane is made in its final parent (the style sheet is resolved once) and set up
  // like a tab's view: same tool, colour, display options; its own position and zoom.
  auto* b = new PageView(s);
  b->setCjkFont(cjkFont_);
  b->setNightMode(nightAct_->isChecked());
  b->setFacingPages(facingAct_->isChecked());
  b->setTool(a->tool());
  b->setAnnotColor(a->annotColor());
  b->setStrokeWidth(strokeWidth_);
  wireView(b);
  s->addWidget(b);
  ruler::apply(b);
  b->setDocument(t->doc.get());
  a->setPeer(b);
  b->setPeer(a);  // b's form callback (installed last) repaints both
  watch->watch(a);
  watch->watch(b);
  pages_->setCurrentWidget(s);
  pages_->layout()->activate();  // sizes now, so both panes open on the page shown
  const int half = (o == Qt::Horizontal ? s->width() : s->height()) / 2;
  s->setSizes({half, half});
  b->setZoom(a->zoom(), a->fitMode());
  a->goToPage(page);
  b->goToPage(page);
  a->setFocus();
  updateSplitActions();
}

void MainWindow::removeSplit(DocumentTab* t) {
  if (!t) t = cur_;
  QSplitter* s = t ? split::of(t->view) : nullptr;
  if (!s) return;
  // The active pane (the tab's view) stays, with its position, zoom, selection and marks.
  PageView* keep = t->view;
  PageView* drop = keep->peer();
  const int page = keep->currentPage();
  drop->setPeer(nullptr);
  drop->setDocument(nullptr);
  keep->setPeer(nullptr);  // the document's form callback is keep's alone again
  const bool shown = pages_->currentWidget() == s;
  if (PaneWatcher* w = watcherOf(s)) w->unwatch(keep);
  pages_->insertWidget(pages_->indexOf(s), keep);  // out of the splitter
  pages_->removeWidget(s);
  s->hide();
  s->deleteLater();  // `drop` may be inside its own event handler (its context menu)
  if (shown) {
    pages_->setCurrentWidget(keep);
    pages_->layout()->activate();
    if (page >= 0) keep->goToPage(page);
    keep->setFocus();
  }
  updateSplitActions();
}

void MainWindow::setActivePane(PageView* v) {
  DocumentTab* t = tabOf(v);
  if (!t || t != cur_ || v == view_) return;
  PageView* old = view_;
  // Tool, colour and line width belong to the window; a text selection to one pane.
  if (v->tool() != old->tool()) v->setTool(old->tool());
  v->setAnnotColor(old->annotColor());
  v->setStrokeWidth(strokeWidth_);
  old->clearSelection();
  view_ = t->view = v;  // the tab's view is its active pane
  // One panel: it shows the active pane's selection. The pane left behind drops its own, as
  // the active one may delete or add annotations and so shift the indices it holds.
  old->selectAnnotation(-1, -1);
  zoomCombo_->setEditText(QString("%1%").arg(qRound(v->zoom() * 100)));
  const int p = v->currentPage();
  if (p >= 0) {
    QSignalBlocker b(pageSpin_);
    pageSpin_->setValue(p + 1);
    sidebar_->setCurrentPage(p);
    updatePageIndicator(p);
  }
  updatePanel();
}
