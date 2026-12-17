#pragma once

class PageView;
class QSplitter;
class QWidget;

// Split viewing (View > Split Horizontally / Vertically): one document in two PageViews, one
// above the other or side by side, each with its own position, zoom, selection and form focus.
// A plain QSplitter takes the tab's view's place in the window's page stack; the two views are
// each other's peer (PageView::setPeer). The pane last clicked or focused is the active one:
// it is the tab's `view` and drives the toolbar, page box, sidebar and tools
// (MainWindow::setActivePane, splitview.cpp). Nothing of it exists until the user splits.
namespace split {

// The split showing `v` (nullptr without one), and the widget the page stack shows for a tab
// whose view is `v` (that split, or the view itself).
QSplitter* of(const PageView* v);
QWidget* host(PageView* v);

}  // namespace split
