#include "sidebar.h"

#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QSaveFile>
#include <QScrollBar>
#include <QSet>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

#include "easypdf/perflog.h"
#include "easypdf/structure.h"
#include "icons.h"
#include "pageview.h"

using namespace easypdf;

namespace {
constexpr int kThumb = 120;
constexpr int kMaxThumbs = 200;      // rendered thumbnails kept; the rest show a placeholder
constexpr int kThumbMargin = 6;      // rows rendered above and below the visible ones
constexpr int kThumbDebounceMs = 40; // wait for scrolling to settle
constexpr int kSliceMs = 12;         // work per event-loop turn (thumbnails, comment scan)
constexpr int kMaxStalePages = 64;   // more edited pages than this: rebuild the comment list
constexpr int kMaxOutlineDepth = 64; // as Document::outline()
constexpr int kExpandTopLevel = 30;  // open the first level only for a short top level

enum { PageRole = Qt::UserRole, TopRole = Qt::UserRole + 1, HandleRole = Qt::UserRole + 2,
       BookmarkRole = Qt::UserRole + 3 };  // bookmark handle while PageRole is -2 (not looked up)

// Which pages are loaded now: a bulk scan releases only the pages it loaded itself, so the page
// view keeps its cache.
std::vector<char> loadedPages(const Document& d) {
  std::vector<char> v(size_t(std::max(0, d.pageCount())));
  for (size_t i = 0; i < v.size(); ++i) v[i] = d.isPageLoaded(int(i));
  return v;
}
// Thumbnail with its page number underneath, centred.
class ThumbDelegate : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void initStyleOption(QStyleOptionViewItem* o, const QModelIndex& i) const override {
    QStyledItemDelegate::initStyleOption(o, i);
    o->decorationPosition = QStyleOptionViewItem::Top;
    o->decorationAlignment = Qt::AlignHCenter;
    o->displayAlignment = Qt::AlignHCenter;
  }
};
}  // namespace

Sidebar::Sidebar(QWidget* parent) : QTabWidget(parent) {
  thumbs_ = new QListWidget;
  thumbs_->setViewMode(QListView::ListMode);
  thumbs_->setFlow(QListView::TopToBottom);
  thumbs_->setIconSize(QSize(kThumb, kThumb));
  thumbs_->setUniformItemSizes(false);
  thumbs_->setSelectionMode(QAbstractItemView::ExtendedSelection);
  thumbs_->setDragDropMode(QAbstractItemView::InternalMove);
  thumbs_->setDefaultDropAction(Qt::MoveAction);
  thumbs_->setSpacing(6);
  thumbs_->setItemDelegate(new ThumbDelegate(thumbs_));
  thumbs_->setContextMenuPolicy(Qt::ActionsContextMenu);
  thumbs_->setFrameShape(QFrame::NoFrame);

  outline_ = new QTreeWidget;
  outline_->setHeaderHidden(true);
  outline_->setContextMenuPolicy(Qt::CustomContextMenu);
  outline_->setFrameShape(QFrame::NoFrame);
  connect(outline_, &QWidget::customContextMenuRequested, this, &Sidebar::outlineMenu);

  comments_ = new QTreeWidget;
  comments_->setHeaderLabels({tr("Page"), tr("Type"), tr("Comment")});
  comments_->setRootIsDecorated(false);
  comments_->header()->setStretchLastSection(true);
  comments_->setFrameShape(QFrame::NoFrame);

  tags_ = new QTreeWidget;
  tags_->setHeaderLabels({tr("Tag"), tr("Page")});
  tags_->header()->setStretchLastSection(false);
  tags_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  tags_->setFrameShape(QFrame::NoFrame);
  connect(tags_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it, int) {
    int p = it->data(0, PageRole).toInt();
    if (p >= 0) emit pageActivated(p, -1);
  });

  // Icon-only segments keep the narrow sidebar tidy (Apple style); names go in tooltips.
  const std::pair<QWidget*, std::pair<const char*, QString>> tabs[] = {
      {thumbs_, {"facing-pages", tr("Pages")}},      {outline_, {"bookmark", tr("Bookmarks")}},
      {comments_, {"comment", tr("Comments")}},     {tags_, {"tag", tr("Tags")}},
      {buildAttachments(), {"attachment", tr("Attachments")}}};
  for (const auto& [w, t] : tabs) {
    int i = addTab(w, makeIcon(t.first), QString());
    setTabToolTip(i, t.second);
  }
  setDocumentMode(false);  // documentMode ignores the centred tab-bar alignment
  tabBar()->setExpanding(false);
  tabBar()->setUsesScrollButtons(false);
  setIconSize(QSize(16, 16));
  // A centred, compact segmented control (layout only; colours come from the theme).
  setStyleSheet("QTabWidget::tab-bar{alignment:center} QTabBar::tab{width:26px;padding:3px 4px}");
  connect(this, &QTabWidget::currentChanged, this, [this] {
    if (currentWidget() == tags_ && tagsStale_) refreshTags();
    if (currentWidget() == outline_) ensureOutline();
    if (currentWidget() == comments_) updateComments();
  });
  // Thumbnails follow what is on screen; the viewport is shown and resized with the tab and
  // the sidebar.
  thumbs_->viewport()->installEventFilter(this);
  connect(thumbs_->verticalScrollBar(), &QScrollBar::valueChanged, this, &Sidebar::scheduleThumbnails);
  connect(outline_, &QTreeWidget::itemExpanded, this, &Sidebar::loadBookmarkChildren);

  connect(thumbs_, &QListWidget::currentRowChanged, this, [this](int row) {
    if (!syncing_ && row >= 0) emit pageActivated(row, -1);
  });
  connect(thumbs_->model(), &QAbstractItemModel::rowsMoved, this,
          [this](const QModelIndex&, int start, int, const QModelIndex&, int row) {
            // Rows no longer match pages until the window rebuilds the list: render nothing.
            thumbTimer_.stop();
            int to = row > start ? row - 1 : row;
            emit pageMoveRequested(start, to);
          });
  connect(outline_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it, int) {
    int p = bookmarkPage(it);
    if (p >= 0) emit pageActivated(p, -1);
  });
  connect(outline_, &QTreeWidget::itemClicked, outline_, &QTreeWidget::itemActivated);
  connect(comments_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it, int) {
    emit pageActivated(it->data(0, Qt::UserRole).toInt(), it->data(1, Qt::UserRole).toFloat());
  });

  connect(&thumbTimer_, &QTimer::timeout, this, &Sidebar::renderSomeThumbnails);
  connect(&commentTimer_, &QTimer::timeout, this, &Sidebar::scanSomeComments);
  setMinimumWidth(170);
}

Sidebar::~Sidebar() {
  // The list dies with the QTabWidget base, after the timers: it must not call back.
  thumbs_->viewport()->removeEventFilter(this);
  thumbs_->verticalScrollBar()->disconnect(this);
}

void Sidebar::setDocument(Document* doc) {
  if (doc != doc_) bookmarkEdits_.clear();  // edits of another document's tree no longer apply
  doc_ = doc;
  syncing_ = true;
  thumbTimer_.stop();
  thumbs_->clear();
  outline_->clear();
  loadedBookmarks_.clear();
  placeholders_.clear();  // the theme may have changed the paper colour
  thumbState_.assign(doc_ ? size_t(doc_->pageCount()) : 0, 0);
  thumbsRendered_ = 0;
  if (doc_) {
    perf::Scope ps("thumbnail list");
    if (perf::enabled()) ps.detail(std::to_string(doc_->pageCount()) + " items");
    // One shared placeholder per page size: no pixmap per page on 5000-page files. A big file
    // reads no page sizes for it (Document::knownPageSize: unread pages look like page 1).
    // 0.7.6: every row is one kThumb square (icons padded), so the list measures one row
    // instead of all of them on each scroll to a page or new thumbnail (42 638 mixed pages:
    // 1.8 s on Lee's PC).
    thumbs_->setUniformItemSizes(true);
    for (int i = 0; i < doc_->pageCount(); ++i) {
      auto* it = new QListWidgetItem(placeholderIcon(i), QString::number(i + 1));
      it->setTextAlignment(Qt::AlignCenter);
      thumbs_->addItem(it);
    }
  }
  syncing_ = false;
  outlineStale_ = true;
  if (currentWidget() == outline_) ensureOutline();
  scheduleThumbnails();
  {
    perf::Scope ps("comments list");
    refreshComments();
  }
  {
    perf::Scope ps("attachments list");
    refreshAttachments();
  }
  tagsStale_ = true;
  if (currentWidget() == tags_) refreshTags();
}

void Sidebar::setPageActions(const QList<QAction*>& actions) { thumbs_->addActions(actions); }

void Sidebar::setNightMode(bool on) {
  night_ = on;
  for (uint8_t& st : thumbState_)
    if (st) st = 1;  // re-rendered when next on screen; the old icon shows meanwhile
  scheduleThumbnails();
}

void Sidebar::refreshTags() {
  tags_->clear();
  tagsStale_ = false;
  if (!doc_) return;
  if (!doc_->isTagged()) {  // cheap catalog check: no walk over every page
    new QTreeWidgetItem(tags_, {tr("Not tagged - use Document > Autotag")});
    return;
  }
  // readTags gives a flat pre-order list with depths; rebuild the nesting.
  const std::vector<char> loaded = loadedPages(*doc_);
  const std::vector<TagNode> nodes = readTags(*doc_);
  // The walk loaded every page: release the ones nobody had loaded.
  for (int i = 0; i < int(loaded.size()); ++i)
    if (!loaded[i]) doc_->releasePage(i);
  PageView::reloadIfOverBudget(doc_);  // 0.5: frees what the walk parsed (an untouched document)
  std::vector<QTreeWidgetItem*> stack;
  for (const TagNode& n : nodes) {
    stack.resize(std::min<size_t>(stack.size(), size_t(std::max(0, n.depth))));
    auto* it = stack.empty() ? new QTreeWidgetItem(tags_) : new QTreeWidgetItem(stack.back());
    QString t = QString::fromStdString(n.type);
    if (!n.title.empty()) t += "  " + QString::fromStdString(n.title);
    it->setText(0, t);
    it->setToolTip(0, t);
    if (n.page >= 0) it->setText(1, QString::number(n.page + 1));
    it->setData(0, PageRole, n.page);
    stack.push_back(it);
  }
  tags_->expandToDepth(1);
  tags_->resizeColumnToContents(1);
  if (tags_->topLevelItemCount() == 0)
    new QTreeWidgetItem(tags_, {tr("Not tagged - use Document > Autotag")});
}

// ---------------------------------------------------------------- attachments
QWidget* Sidebar::buildAttachments() {
  auto* w = new QWidget;
  auto* v = new QVBoxLayout(w);
  v->setContentsMargins(0, 0, 0, 0);
  v->setSpacing(0);
  files_ = new QListWidget;
  files_->setFrameShape(QFrame::NoFrame);
  v->addWidget(files_);
  auto* bar = new QHBoxLayout;
  bar->setContentsMargins(4, 4, 4, 4);
  auto button = [&](const QString& text, const QString& tip, const std::function<void()>& fn) {
    auto* b = new QToolButton;
    b->setText(text);
    b->setToolTip(tip);
    connect(b, &QToolButton::clicked, this, fn);
    bar->addWidget(b);
    return b;
  };
  button("+", tr("Add attachment..."), [this] {
    if (!doc_) return;
    QString path = QFileDialog::getOpenFileName(this, tr("Add Attachment"));
    QFile f(path);
    if (path.isEmpty() || !f.open(QIODevice::ReadOnly)) return;
    const QByteArray data = f.readAll();
    QString name = QFileInfo(path).fileName();
    if (freeAttachmentName(name) != name) {  // names must be unique: offer a free one
      bool ok = false;
      name = QInputDialog::getText(this, tr("Add Attachment"),
                                   tr("An attachment named \"%1\" already exists. Attach it as:").arg(name),
                                   QLineEdit::Normal, freeAttachmentName(name), &ok).trimmed();
      if (!ok || name.isEmpty()) return;
    }
    if (!addAttachment(name, data))
      QMessageBox::warning(this, tr("Add Attachment"),
                           tr("Could not attach \"%1\".").arg(name));
  });
  QToolButton* minus = button(QString(QChar(0x2212)), tr("Remove attachment"), [this] {
    int row = files_->currentRow();
    if (!doc_ || row < 0) return;
    emit aboutToModify();
    doc_->removeAttachment(row);
    refreshAttachments();
    emit modified();
  });
  bar->addStretch();
  QToolButton* save = button(QString(), tr("Save attachment as..."), [this] {
    int row = files_->currentRow();
    std::vector<uint8_t> data;
    if (!doc_ || row < 0 || !doc_->attachmentData(row, &data)) return;
    QString path = QFileDialog::getSaveFileName(this, tr("Save Attachment"),
                                                files_->currentItem()->data(Qt::UserRole).toString());
    if (path.isEmpty()) return;
    // Possibly over an open PDF (this one, streamed from that file): read into memory first.
    Document::releaseFile(path.toStdString());
    QSaveFile f(path);  // a failed write leaves the old file as it was
    if (!f.open(QIODevice::WriteOnly) ||
        f.write(reinterpret_cast<const char*>(data.data()), qint64(data.size())) != qint64(data.size()) ||
        !f.commit())
      QMessageBox::warning(this, tr("Save Attachment"), f.errorString());
  });
  save->setIcon(makeIcon("export"));
  connect(files_, &QListWidget::currentRowChanged, this, [minus, save](int row) {
    minus->setEnabled(row >= 0);
    save->setEnabled(row >= 0);
  });
  minus->setEnabled(false);
  save->setEnabled(false);
  v->addLayout(bar);
  return w;
}

QString Sidebar::freeAttachmentName(const QString& name) const {
  if (!doc_) return name;
  QSet<QString> used;
  for (const auto& a : doc_->attachments()) used.insert(QString::fromStdString(a.name));
  if (!used.contains(name)) return name;
  const int dot = name.lastIndexOf('.');
  const QString base = dot > 0 ? name.left(dot) : name, ext = dot > 0 ? name.mid(dot) : QString();
  for (int n = 2;; ++n) {
    QString c = QString("%1 (%2)%3").arg(base).arg(n).arg(ext);
    if (!used.contains(c)) return c;
  }
}

bool Sidebar::addAttachment(const QString& name, const QByteArray& data) {
  // Check first: the undo snapshot must only be taken for a change that will happen.
  if (!doc_ || name.isEmpty() || freeAttachmentName(name) != name) return false;
  emit aboutToModify();
  if (!doc_->addAttachment(name.toStdString(), std::vector<uint8_t>(data.begin(), data.end())))
    return false;
  refreshAttachments();
  emit modified();
  return true;
}

void Sidebar::refreshAttachments() {
  files_->clear();
  if (!doc_) return;
  for (const auto& a : doc_->attachments()) {
    QString name = QString::fromStdString(a.name);
    auto* it = new QListWidgetItem(makeIcon("attachment"),
                                   QString("%1  (%2 KB)").arg(name).arg((a.size + 1023) / 1024));
    it->setData(Qt::UserRole, name);
    files_->addItem(it);
  }
}

// ---------------------------------------------------------------- bookmarks
void Sidebar::collectOutline(QTreeWidgetItem* it, std::vector<OutlineItem>* out) {
  OutlineItem o;
  o.title = it->text(0).toStdString();
  o.page = bookmarkPage(it);
  o.top = it->data(0, TopRole).isValid() ? it->data(0, TopRole).toFloat() : -1.f;
  for (int i = 0; i < it->childCount(); ++i) collectOutline(it->child(i), &o.children);
  out->push_back(std::move(o));
}

QTreeWidget* Sidebar::bookmarkTree() {
  ensureOutline();
  return outline_;
}

void Sidebar::ensureOutline() {
  if (!outlineStale_) return;
  outlineStale_ = false;
  if (!doc_) return;
  outlineGen_ = doc_->reloadCount();
  perf::Scope ps("bookmarks panel: first levels");
  addOutlineLevel(nullptr, nullptr);
  if (outline_->topLevelItemCount() <= kExpandTopLevel)
    for (int i = 0; i < outline_->topLevelItemCount(); ++i)
      if (outline_->topLevelItem(i)->data(0, HandleRole).isValid())
        outline_->topLevelItem(i)->setExpanded(true);  // loads the second level
}

std::vector<OutlineItem> Sidebar::outlineItems() {
  ensureOutline();
  loadAllBookmarks();
  std::vector<OutlineItem> out;
  for (int i = 0; i < outline_->topLevelItemCount(); ++i)
    collectOutline(outline_->topLevelItem(i), &out);
  return out;
}

void Sidebar::recordEdit(OutlineEdit::Op op, QTreeWidgetItem* it) {
  OutlineEdit e;
  e.op = op;
  e.title = it->text(0).toStdString();
  e.page = bookmarkPage(it);
  e.top = it->data(0, TopRole).isValid() ? it->data(0, TopRole).toFloat() : -1.f;
  for (QTreeWidgetItem* c = it; c; c = c->parent())
    e.path.insert(e.path.begin(), c->parent() ? c->parent()->indexOfChild(c)
                                              : outline_->indexOfTopLevelItem(c));
  bookmarkEdits_.push_back(std::move(e));
  if (doc_) doc_->markEdited();  // the tree no longer mirrors the file: no reload (handles)
}

void Sidebar::addBookmark(const QString& title, int page, QTreeWidgetItem* after) {
  ensureOutline();  // the new item's path counts the document's bookmarks
  QTreeWidgetItem* parent = after ? after->parent() : nullptr;
  auto* it = new QTreeWidgetItem;
  it->setText(0, title);
  it->setData(0, PageRole, page);
  it->setToolTip(0, title);
  if (parent)
    parent->insertChild(parent->indexOfChild(after) + 1, it);
  else
    outline_->insertTopLevelItem(after ? outline_->indexOfTopLevelItem(after) + 1
                                       : outline_->topLevelItemCount(), it);
  outline_->setCurrentItem(it);
  recordEdit(OutlineEdit::Op::Insert, it);
  emit outlineEdited();
}

void Sidebar::renameBookmark(QTreeWidgetItem* it, const QString& title) {
  if (!it || title.isEmpty()) return;
  it->setText(0, title);
  it->setToolTip(0, title);
  recordEdit(OutlineEdit::Op::Rename, it);
  emit outlineEdited();
}

void Sidebar::deleteBookmark(QTreeWidgetItem* it) {
  if (!it) return;
  recordEdit(OutlineEdit::Op::Remove, it);
  delete it;
  emit outlineEdited();
}

void Sidebar::outlineMenu(const QPoint& pos) {
  if (!doc_) return;
  QTreeWidgetItem* it = outline_->itemAt(pos);
  QMenu m;
  m.addAction(tr("Add Bookmark for Page %1...").arg(currentPage_ + 1), this, [this, it] {
    bool ok = false;
    QString t = QInputDialog::getText(this, tr("Add Bookmark"), tr("Title:"), QLineEdit::Normal,
                                      tr("Page %1").arg(currentPage_ + 1), &ok);
    if (ok && !t.isEmpty()) addBookmark(t, currentPage_, it);
  });
  if (it) {
    m.addAction(tr("Rename..."), this, [this, it] {
      bool ok = false;
      QString t = QInputDialog::getText(this, tr("Rename Bookmark"), tr("Title:"),
                                        QLineEdit::Normal, it->text(0), &ok);
      if (ok) renameBookmark(it, t);
    });
    m.addAction(tr("Delete"), this, [this, it] { deleteBookmark(it); });
  }
  m.exec(outline_->viewport()->mapToGlobal(pos));
}

// One level of the tree, read from the document on demand: files with 100 000 bookmarks open
// at once. Items with unread children keep their bookmark handle and show an expand arrow.
void Sidebar::addOutlineLevel(QTreeWidgetItem* parent, const void* handle) {
  const std::vector<OutlineNode> nodes = doc_->outlineChildren(handle);
  QList<QTreeWidgetItem*> items;
  items.reserve(int(nodes.size()));
  for (const OutlineNode& o : nodes) {
    auto* it = new QTreeWidgetItem;  // no parent yet: no model signals per field
    const QString title = QString::fromStdString(o.title);
    it->setText(0, title);
    it->setToolTip(0, title);
    it->setData(0, PageRole, o.page);
    if (o.page == -2) it->setData(0, BookmarkRole, QVariant::fromValue(quintptr(o.handle)));
    if (o.top >= 0) it->setData(0, TopRole, o.top);
    if (o.hasChildren && !loadedBookmarks_.count(o.handle)) {
      it->setData(0, HandleRole, QVariant::fromValue(quintptr(o.handle)));
      it->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    }
    items.push_back(it);
  }
  if (parent)
    parent->addChildren(items);
  else
    outline_->addTopLevelItems(items);
}

void Sidebar::loadBookmarkChildren(QTreeWidgetItem* it) {
  remapBookmarkHandles();
  const QVariant h = it ? it->data(0, HandleRole) : QVariant();
  if (!h.isValid() || !doc_) return;
  it->setData(0, HandleRole, QVariant());  // read once
  it->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
  const void* handle = reinterpret_cast<const void*>(h.value<quintptr>());
  if (loadedBookmarks_.insert(handle).second) addOutlineLevel(it, handle);  // else: a loop
}

// 0.5: the document was reopened (Document::reload) since the tree was read: its bookmark
// handles are gone. The tree still mirrors the file (a reload needs an untouched document), so
// walk the read levels again by position, without titles, and swap in the new handles.
void Sidebar::remapBookmarkHandles() {
  if (!doc_ || outlineGen_ == doc_->reloadCount()) return;
  outlineGen_ = doc_->reloadCount();
  loadedBookmarks_.clear();
  std::vector<std::pair<QTreeWidgetItem*, const void*>> stack{{nullptr, nullptr}};
  while (!stack.empty()) {  // explicit stack: only levels already read, so bounded depth
    const auto [parent, handle] = stack.back();
    stack.pop_back();
    const int n = parent ? parent->childCount() : outline_->topLevelItemCount();
    if (n == 0) continue;
    if (parent) loadedBookmarks_.insert(handle);
    const std::vector<const void*> kids = doc_->outlineChildHandles(handle);
    for (int i = 0; i < n; ++i) {
      QTreeWidgetItem* it = parent ? parent->child(i) : outline_->topLevelItem(i);
      const void* k = i < int(kids.size()) ? kids[size_t(i)] : nullptr;
      if (it->data(0, BookmarkRole).isValid())
        it->setData(0, BookmarkRole, k ? QVariant::fromValue(quintptr(k)) : QVariant());
      if (it->data(0, HandleRole).isValid())
        it->setData(0, HandleRole, k ? QVariant::fromValue(quintptr(k)) : QVariant());
      else if (k && it->childCount())
        stack.emplace_back(it, k);
    }
  }
}

int Sidebar::bookmarkPage(QTreeWidgetItem* it) {
  int p = it->data(0, PageRole).toInt();
  if (p != -2 || !doc_) return p;
  remapBookmarkHandles();  // handles change when the document is reopened (memory)
  const QVariant h = it->data(0, BookmarkRole);
  p = h.isValid() ? doc_->bookmarkPage(reinterpret_cast<const void*>(h.value<quintptr>())) : -1;
  it->setData(0, PageRole, p);
  it->setData(0, BookmarkRole, QVariant());
  return p;
}

void Sidebar::loadAllBookmarks() {
  // Explicit stack and depth limit: the tree comes from the file.
  std::vector<std::pair<QTreeWidgetItem*, int>> stack;
  for (int i = outline_->topLevelItemCount() - 1; i >= 0; --i)
    stack.emplace_back(outline_->topLevelItem(i), 0);
  while (!stack.empty()) {
    const auto [it, depth] = stack.back();
    stack.pop_back();
    if (depth >= kMaxOutlineDepth) continue;
    loadBookmarkChildren(it);
    for (int c = it->childCount() - 1; c >= 0; --c) stack.emplace_back(it->child(c), depth + 1);
  }
}

// ---------------------------------------------------------------- thumbnails
// A page picture centred on a transparent kThumb square: every row has the same size.
QIcon Sidebar::squareIcon(const QImage& page) const {
  const qreal dpr = devicePixelRatioF();
  QPixmap pm(QSize(kThumb, kThumb) * dpr);
  pm.setDevicePixelRatio(dpr);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  const QSizeF s = QSizeF(page.size()) / page.devicePixelRatio();
  p.drawImage(QRectF(QPointF((kThumb - s.width()) / 2, (kThumb - s.height()) / 2), s), page);
  return QIcon(pm);
}

QIcon Sidebar::placeholderIcon(int page) {
  // Same size as Document::renderThumbnail, so the page does not move when it arrives.
  const SizeF s = doc_->knownPageSize(page, doc_->pageSize(0));
  const float m = std::max(s.width, s.height);
  const float k = m > 0 ? kThumb / m : 1.f;
  const int w = std::clamp(int(std::lround(s.width * k)), 1, kThumb);
  const int h = std::clamp(int(std::lround(s.height * k)), 1, kThumb);
  const quint32 key = quint32(w) << 16 | quint32(h);
  auto it = placeholders_.constFind(key);
  if (it != placeholders_.cend()) return *it;
  QImage pm(w, h, QImage::Format_RGB32);
  pm.fill(palette().color(QPalette::Base));
  return *placeholders_.insert(key, squareIcon(pm));
}

bool Sidebar::eventFilter(QObject* o, QEvent* e) {
  if (o == thumbs_->viewport() && (e->type() == QEvent::Show || e->type() == QEvent::Resize))
    scheduleThumbnails();
  return QTabWidget::eventFilter(o, e);
}

void Sidebar::scheduleThumbnails() {
  if (doc_ && !thumbState_.empty()) thumbTimer_.start(kThumbDebounceMs);  // restarts: debounce
}

// Rows in the viewport (binary search: rows are laid out top to bottom).
bool Sidebar::visibleThumbRows(int* first, int* last) const {
  const int n = thumbs_->count(), h = thumbs_->viewport()->height();
  if (n == 0 || h <= 0) return false;
  auto rect = [this](int r) { return thumbs_->visualRect(thumbs_->model()->index(r, 0)); };
  int lo = 0, hi = n;
  while (lo < hi) {
    const int mid = (lo + hi) / 2;
    if (rect(mid).bottom() < 0) lo = mid + 1; else hi = mid;
  }
  if (lo >= n) return false;
  *first = lo;
  hi = n;
  int end = lo;
  while (end < hi) {
    const int mid = (end + hi) / 2;
    if (rect(mid).top() < h) end = mid + 1; else hi = mid;
  }
  *last = std::clamp(end - 1, lo, lo + kMaxThumbs / 2 - kThumbMargin);
  return true;
}

void Sidebar::renderThumbnail(int row) {
  const bool loaded = doc_->isPageLoaded(row);
  QImage qi = PageView::toPageImage(doc_->renderThumbnail(row, kThumb), night_);
  if (!loaded) doc_->releasePage(row);  // a thumbnail does not keep a parsed page in memory
  if (qi.isNull()) qi = QImage(1, 1, QImage::Format_RGB32);  // keep the row's size below
  if (!thumbState_[size_t(row)]) ++thumbsRendered_;
  thumbState_[size_t(row)] = 2;
  if (qi.width() > 1) thumbs_->item(row)->setIcon(squareIcon(qi));
}

// Keeps at most kMaxThumbs rendered icons: the ones farthest from `centre` go back to the
// shared placeholder.
void Sidebar::dropFarThumbnails(int centre) {
  std::vector<int> rows;
  rows.reserve(size_t(thumbsRendered_));
  for (int r = 0; r < int(thumbState_.size()); ++r)
    if (thumbState_[size_t(r)]) rows.push_back(r);
  if (int(rows.size()) <= kMaxThumbs) return;
  auto far = [centre](int a, int b) { return std::abs(a - centre) > std::abs(b - centre); };
  const size_t drop = rows.size() - kMaxThumbs;
  std::nth_element(rows.begin(), rows.begin() + std::ptrdiff_t(drop - 1), rows.end(), far);
  for (size_t i = 0; i < drop; ++i) {
    thumbState_[size_t(rows[i])] = 0;
    thumbs_->item(rows[i])->setIcon(placeholderIcon(rows[i]));
  }
  thumbsRendered_ = int(rows.size() - drop);
}

void Sidebar::renderSomeThumbnails() {
  thumbTimer_.setInterval(0);  // keep going until the rows on screen are done
  int first = 0, last = -1;
  const int n = thumbs_->count();
  if (!doc_ || n != int(thumbState_.size()) || currentWidget() != thumbs_ ||
      !thumbs_->isVisible() || !visibleThumbRows(&first, &last)) {
    thumbTimer_.stop();  // the Show event of the tab or the sidebar starts it again
    return;
  }
  QElapsedTimer t;
  t.start();
  const int64_t t0 = perf::enabled() ? perf::nowUs() : -1;
  int rendered = 0;
  // Visible rows top to bottom, then the margin, nearest first.
  auto want = [&](int r) { return r >= 0 && r < n && thumbState_[size_t(r)] != 2; };
  for (int k = 0; k <= last - first + 2 * kThumbMargin && t.elapsed() < kSliceMs; ++k) {
    int r = first + k;
    if (r > last) {
      const int d = (r - last + 1) / 2;
      r = (r - last) % 2 ? last + d : first - d;
    }
    if (!want(r)) continue;
    renderThumbnail(r);
    ++rendered;
  }
  if (rendered) perf::note("thumbnails rendered", t0, std::to_string(rendered));
  if (thumbsRendered_ > kMaxThumbs) dropFarThumbnails((first + last) / 2);
  PageView::reloadIfOverBudget(doc_);  // 0.5: between batches no page handle is in use
  if (!rendered) thumbTimer_.stop();  // everything near the view is current
}

void Sidebar::refreshThumbnail(int page) {
  if (!doc_) return;
  if (page < 0 || thumbs_->count() != doc_->pageCount()) {
    setDocument(doc_);
    return;
  }
  if (page >= int(thumbState_.size())) return;
  int first = 0, last = -1;
  const bool near = thumbs_->isVisible() && visibleThumbRows(&first, &last) &&
                    page >= first - kThumbMargin && page <= last + kThumbMargin;
  if (thumbState_[size_t(page)] || near) renderThumbnail(page);  // otherwise rendered when seen
}

// ---------------------------------------------------------------- comments
bool Sidebar::commentsPending() const {
  return doc_ && (commentsStale_ || nextCommentPage_ >= 0 || !staleCommentPages_.empty());
}

void Sidebar::refreshComments(int page) {
  if (!doc_) {
    comments_->clear();
    commentTimer_.stop();
    nextCommentPage_ = -1;
    staleCommentPages_.clear();
    commentsStale_ = false;
    return;
  }
  if (page < 0 || page >= doc_->pageCount()) {
    comments_->clear();  // rebuilt when the tab shows
    commentTimer_.stop();
    nextCommentPage_ = -1;
    commentsStale_ = true;
    staleCommentPages_.clear();
  } else if (!commentsStale_ && (nextCommentPage_ < 0 || page < nextCommentPage_)) {
    // Pages the running scan has not reached yet need nothing.
    if (std::find(staleCommentPages_.begin(), staleCommentPages_.end(), page) == staleCommentPages_.end())
      staleCommentPages_.push_back(page);
    if (int(staleCommentPages_.size()) > kMaxStalePages) {
      commentsStale_ = true;
      staleCommentPages_.clear();
    }
  }
  if (currentWidget() == comments_) updateComments();
}

void Sidebar::updateComments() {
  if (!doc_) return;
  if (commentsStale_) {  // start over, a slice per event-loop turn
    comments_->clear();
    commentsStale_ = false;
    staleCommentPages_.clear();
    nextCommentPage_ = 0;
  }
  // Rows are in page order: replace the rows of each edited page in place.
  for (int page : staleCommentPages_) {
    int lo = 0, hi = comments_->topLevelItemCount();
    auto pageOf = [this](int row) { return comments_->topLevelItem(row)->data(0, Qt::UserRole).toInt(); };
    while (lo < hi) {
      const int mid = (lo + hi) / 2;
      if (pageOf(mid) < page) lo = mid + 1; else hi = mid;
    }
    while (lo < comments_->topLevelItemCount() && pageOf(lo) == page) delete comments_->takeTopLevelItem(lo);
    addCommentRows(page, lo);
  }
  staleCommentPages_.clear();
  if (nextCommentPage_ >= 0) {
    scanSomeComments();
    if (nextCommentPage_ >= 0) commentTimer_.start(0);
  }
}

void Sidebar::scanSomeComments() {
  if (!doc_ || nextCommentPage_ < 0 || currentWidget() != comments_) {
    commentTimer_.stop();  // resumed when the tab shows again
    return;
  }
  QElapsedTimer t;
  t.start();
  const int n = doc_->pageCount();
  while (nextCommentPage_ < n && t.elapsed() < kSliceMs)
    addCommentRows(nextCommentPage_++, comments_->topLevelItemCount());
  PageView::reloadIfOverBudget(doc_);  // 0.5: frees the pages this scan parsed (if untouched)
  if (nextCommentPage_ >= n) {
    nextCommentPage_ = -1;
    commentTimer_.stop();
    comments_->resizeColumnToContents(0);
  }
}

// Inserts the comment rows of `page` at row `at`; returns how many.
int Sidebar::addCommentRows(int page, int at) {
  const bool loaded = doc_->isPageLoaded(page);
  const std::vector<AnnotInfo> annots = doc_->annotations(page);
  if (!loaded) doc_->releasePage(page);
  QList<QTreeWidgetItem*> rows;
  for (const auto& a : annots) {
    if (a.type == AnnotType::Widget || a.type == AnnotType::Link || a.type == AnnotType::Popup)
      continue;
    auto* it = new QTreeWidgetItem;
    it->setText(0, QString::number(page + 1));
    it->setText(1, QString::fromLatin1(annotTypeName(a.type)));
    it->setText(2, QString::fromStdString(a.contents));
    it->setData(0, Qt::UserRole, page);
    it->setData(1, Qt::UserRole, std::max(a.rect.top, a.rect.bottom));
    rows.push_back(it);
  }
  if (!rows.isEmpty()) comments_->insertTopLevelItems(at, rows);
  return int(rows.size());
}

void Sidebar::setCurrentPage(int page) {
  if (page < 0 || page >= thumbs_->count()) return;
  currentPage_ = page;
  syncing_ = true;
  if (thumbs_->selectedItems().size() <= 1) thumbs_->setCurrentRow(page);
  thumbs_->scrollToItem(thumbs_->item(page));
  syncing_ = false;
}

std::vector<int> Sidebar::selectedPages() const {
  std::vector<int> out;
  for (auto* it : thumbs_->selectedItems()) out.push_back(thumbs_->row(it));
  std::sort(out.begin(), out.end());
  return out;
}
