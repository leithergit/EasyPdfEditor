#pragma once

#include <QListWidget>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>

#include "easypdf/structure.h"

// Left panel: page thumbnails (drag to reorder), bookmarks (editable), comments, the tag tree
// (Tagged PDF) and embedded files.
class Sidebar : public QTabWidget {
  Q_OBJECT
 public:
  explicit Sidebar(QWidget* parent = nullptr);
  void setDocument(easypdf::Document* doc);
  void refreshThumbnail(int page);  // -1 = all
  void refreshComments();
  void refreshAttachments();
  void setCurrentPage(int page);
  std::vector<int> selectedPages() const;
  void setPageActions(const QList<QAction*>& actions);  // thumbnail context menu
  void setNightMode(bool on);

  // Bookmarks as shown in the tree (after Add / Rename / Delete).
  std::vector<easypdf::OutlineItem> outlineItems() const;
  // Bookmark editing without dialogs (the context menu prompts, then calls these).
  void addBookmark(const QString& title, int page, QTreeWidgetItem* after = nullptr);
  void renameBookmark(QTreeWidgetItem* item, const QString& title);
  void deleteBookmark(QTreeWidgetItem* item);
  QTreeWidget* bookmarkTree() const { return outline_; }
  // Edits made since the last call, oldest first, for easypdf::editOutline (in place, so other
  // bookmarks keep their actions and styles). outlineEdited() is queued: several can pile up.
  std::vector<easypdf::OutlineEdit> takeBookmarkEdits() { return std::move(bookmarkEdits_); }

  // Embeds a file: undo snapshot + modified() only on success. False (nothing changed) when the
  // name is empty or already used, or the document refuses it.
  bool addAttachment(const QString& name, const QByteArray& data);
  // `name` when no attachment uses it, otherwise "name (2).ext", "name (3).ext", ...
  QString freeAttachmentName(const QString& name) const;

 signals:
  void pageActivated(int page, float pageY);
  void pageMoveRequested(int from, int to);
  void outlineEdited();    // apply takeBookmarkEdits() to the document
  void aboutToModify();    // attachments: take an undo snapshot
  void modified();         // attachments changed

 private:
  void renderSomeThumbnails();
  void buildOutline(QTreeWidgetItem* parent, const std::vector<easypdf::OutlineItem>& items);
  void refreshTags();
  void outlineMenu(const QPoint& pos);
  QWidget* buildAttachments();
  void recordEdit(easypdf::OutlineEdit::Op op, QTreeWidgetItem* it);

  easypdf::Document* doc_ = nullptr;
  QListWidget* thumbs_;
  QTreeWidget* outline_;
  QTreeWidget* comments_;
  QTreeWidget* tags_;
  QListWidget* files_;
  QTimer thumbTimer_;
  int nextThumb_ = 0;
  int currentPage_ = 0;
  bool syncing_ = false;
  bool tagsStale_ = true;
  bool night_ = false;
  std::vector<easypdf::OutlineEdit> bookmarkEdits_;
};
