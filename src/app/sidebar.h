#pragma once

#include <QHash>
#include <QListWidget>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>

#include <unordered_set>

#include "easypdf/structure.h"

// Left panel: page thumbnails (drag to reorder), bookmarks (editable), comments, the tag tree
// (Tagged PDF) and embedded files. Built for big files: thumbnails are rendered only near the
// visible rows (and at most kMaxThumbs are kept), bookmarks load one level at a time when
// expanded, and the comment list is built only while its tab shows, a few pages per event-loop
// turn. Pages that these scans load are released again unless they were loaded before.
class Sidebar : public QTabWidget {
  Q_OBJECT
 public:
  explicit Sidebar(QWidget* parent = nullptr);
  ~Sidebar() override;
  void setDocument(easypdf::Document* doc);
  void refreshThumbnail(int page);  // -1 = all
  // Comments of one page after an edit (-1 = all). While the Comments tab is hidden this only
  // notes what is out of date; the list is brought up to date when the tab shows.
  void refreshComments(int page = -1);
  bool commentsPending() const;  // the comment list is not (yet) complete and current
  int renderedThumbnailCount() const { return thumbsRendered_; }  // thumbnails not placeholders
  void refreshAttachments();
  void setCurrentPage(int page);
  std::vector<int> selectedPages() const;
  void setPageActions(const QList<QAction*>& actions);  // thumbnail context menu
  void setNightMode(bool on);

  // Bookmarks as shown in the tree (after Add / Rename / Delete); loads every level first.
  std::vector<easypdf::OutlineItem> outlineItems();
  // Bookmark editing without dialogs (the context menu prompts, then calls these).
  void addBookmark(const QString& title, int page, QTreeWidgetItem* after = nullptr);
  void renameBookmark(QTreeWidgetItem* item, const QString& title);
  void deleteBookmark(QTreeWidgetItem* item);
  QTreeWidget* bookmarkTree();  // filled on first use (the tab shows, an edit, this call)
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
  bool eventFilter(QObject* o, QEvent* e) override;
  void scheduleThumbnails();  // debounced: after scrolling, resizing or showing
  void renderSomeThumbnails();
  bool visibleThumbRows(int* first, int* last) const;
  void renderThumbnail(int row);
  void dropFarThumbnails(int centre);
  QIcon placeholderIcon(int page);
  QIcon squareIcon(const QImage& page) const;
  void addOutlineLevel(QTreeWidgetItem* parent, const void* handle);
  void loadBookmarkChildren(QTreeWidgetItem* it);
  void loadAllBookmarks();
  int bookmarkPage(QTreeWidgetItem* it);  // PageRole, looked up on first use
  void collectOutline(QTreeWidgetItem* it, std::vector<easypdf::OutlineItem>* out);
  void remapBookmarkHandles();  // after Document::reload (reloadCount changed)
  void ensureOutline();  // the top level, when the Bookmarks tab first shows
  void updateComments();  // when the Comments tab shows
  void scanSomeComments();
  int addCommentRows(int page, int at);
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
  QTimer thumbTimer_, commentTimer_;
  std::vector<uint8_t> thumbState_;  // per row: 0 placeholder, 1 rendered but out of date, 2 current
  int thumbsRendered_ = 0;
  QHash<quint32, QIcon> placeholders_;  // shared by every page of the same thumbnail size
  std::unordered_set<const void*> loadedBookmarks_;  // levels already read (guards loops)
  int outlineGen_ = 0;  // Document::reloadCount() when the handles in the tree were read
  int nextCommentPage_ = -1;         // >= 0: the comment list is being built up to this page
  bool commentsStale_ = true;        // rebuild the whole list when the tab shows
  std::vector<int> staleCommentPages_;  // or only these pages
  int currentPage_ = 0;
  bool syncing_ = false;
  bool tagsStale_ = true;
  bool outlineStale_ = true;
  bool night_ = false;
  std::vector<easypdf::OutlineEdit> bookmarkEdits_;
};
