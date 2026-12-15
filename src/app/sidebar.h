#pragma once

#include <QListWidget>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>

#include "easypdf/document.h"

// Left panel: page thumbnails (drag to reorder), outline and comment list.
class Sidebar : public QTabWidget {
  Q_OBJECT
 public:
  explicit Sidebar(QWidget* parent = nullptr);
  void setDocument(easypdf::Document* doc);
  void refreshThumbnail(int page);  // -1 = all
  void refreshComments();
  void setCurrentPage(int page);
  std::vector<int> selectedPages() const;

 signals:
  void pageActivated(int page, float pageY);
  void pageMoveRequested(int from, int to);

 private:
  void renderSomeThumbnails();
  void buildOutline(QTreeWidgetItem* parent, const std::vector<easypdf::OutlineItem>& items);

  easypdf::Document* doc_ = nullptr;
  QListWidget* thumbs_;
  QTreeWidget* outline_;
  QTreeWidget* comments_;
  QTimer thumbTimer_;
  int nextThumb_ = 0;
  bool syncing_ = false;
};
