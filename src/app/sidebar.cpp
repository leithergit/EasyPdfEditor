#include "sidebar.h"

#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QSet>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

#include "easypdf/structure.h"
#include "icons.h"
#include "pageview.h"

using namespace easypdf;

namespace {
constexpr int kThumb = 120;

QIcon placeholder(const SizeF& s, const QColor& c) {
  float k = kThumb / std::max(s.width, s.height);
  QPixmap pm(std::max(1, int(s.width * k)), std::max(1, int(s.height * k)));
  pm.fill(c);
  return QIcon(pm);
}

enum { PageRole = Qt::UserRole, TopRole = Qt::UserRole + 1 };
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
  });

  connect(thumbs_, &QListWidget::currentRowChanged, this, [this](int row) {
    if (!syncing_ && row >= 0) emit pageActivated(row, -1);
  });
  connect(thumbs_->model(), &QAbstractItemModel::rowsMoved, this,
          [this](const QModelIndex&, int start, int, const QModelIndex&, int row) {
            int to = row > start ? row - 1 : row;
            emit pageMoveRequested(start, to);
          });
  connect(outline_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it, int) {
    int p = it->data(0, PageRole).toInt();
    if (p >= 0) emit pageActivated(p, -1);
  });
  connect(outline_, &QTreeWidget::itemClicked, outline_, &QTreeWidget::itemActivated);
  connect(comments_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it, int) {
    emit pageActivated(it->data(0, Qt::UserRole).toInt(), it->data(1, Qt::UserRole).toFloat());
  });

  thumbTimer_.setInterval(0);
  connect(&thumbTimer_, &QTimer::timeout, this, &Sidebar::renderSomeThumbnails);
  setMinimumWidth(170);
}

void Sidebar::setDocument(Document* doc) {
  if (doc != doc_) bookmarkEdits_.clear();  // edits of another document's tree no longer apply
  doc_ = doc;
  syncing_ = true;
  thumbs_->clear();
  outline_->clear();
  if (doc_) {
    const QColor paper = palette().color(QPalette::Base);
    for (int i = 0; i < doc_->pageCount(); ++i) {
      auto* it = new QListWidgetItem(placeholder(doc_->pageSize(i), paper), QString::number(i + 1));
      it->setTextAlignment(Qt::AlignCenter);
      thumbs_->addItem(it);
    }
    buildOutline(nullptr, doc_->outline());
    outline_->expandToDepth(0);
  }
  syncing_ = false;
  nextThumb_ = 0;
  thumbTimer_.start();
  refreshComments();
  refreshAttachments();
  tagsStale_ = true;
  if (currentWidget() == tags_) refreshTags();
}

void Sidebar::setPageActions(const QList<QAction*>& actions) { thumbs_->addActions(actions); }

void Sidebar::setNightMode(bool on) {
  night_ = on;
  nextThumb_ = 0;
  thumbTimer_.start();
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
  const std::vector<TagNode> nodes = readTags(*doc_);
  // The walk loaded every page: keep only the one on screen cached.
  for (int i = 0; i < doc_->pageCount(); ++i)
    if (i != currentPage_) doc_->releasePage(i);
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
    QFile f(path);
    if (path.isEmpty()) return;
    if (!f.open(QIODevice::WriteOnly) ||
        f.write(reinterpret_cast<const char*>(data.data()), qint64(data.size())) != qint64(data.size()))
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
static void collectOutline(QTreeWidgetItem* it, std::vector<OutlineItem>* out) {
  OutlineItem o;
  o.title = it->text(0).toStdString();
  o.page = it->data(0, PageRole).toInt();
  o.top = it->data(0, TopRole).isValid() ? it->data(0, TopRole).toFloat() : -1.f;
  for (int i = 0; i < it->childCount(); ++i) collectOutline(it->child(i), &o.children);
  out->push_back(std::move(o));
}

std::vector<OutlineItem> Sidebar::outlineItems() const {
  std::vector<OutlineItem> out;
  for (int i = 0; i < outline_->topLevelItemCount(); ++i)
    collectOutline(outline_->topLevelItem(i), &out);
  return out;
}

void Sidebar::recordEdit(OutlineEdit::Op op, QTreeWidgetItem* it) {
  OutlineEdit e;
  e.op = op;
  e.title = it->text(0).toStdString();
  e.page = it->data(0, PageRole).toInt();
  e.top = it->data(0, TopRole).isValid() ? it->data(0, TopRole).toFloat() : -1.f;
  for (QTreeWidgetItem* c = it; c; c = c->parent())
    e.path.insert(e.path.begin(), c->parent() ? c->parent()->indexOfChild(c)
                                              : outline_->indexOfTopLevelItem(c));
  bookmarkEdits_.push_back(std::move(e));
}

void Sidebar::addBookmark(const QString& title, int page, QTreeWidgetItem* after) {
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

void Sidebar::buildOutline(QTreeWidgetItem* parent, const std::vector<OutlineItem>& items) {
  for (const auto& o : items) {
    auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(outline_);
    it->setText(0, QString::fromStdString(o.title));
    it->setData(0, PageRole, o.page);
    if (o.top >= 0) it->setData(0, TopRole, o.top);
    it->setToolTip(0, it->text(0));
    buildOutline(it, o.children);
  }
}

void Sidebar::renderSomeThumbnails() {
  if (!doc_ || nextThumb_ >= thumbs_->count()) {
    thumbTimer_.stop();
    return;
  }
  // Render a few per event-loop turn so the UI stays responsive on big files.
  for (int k = 0; k < 3 && nextThumb_ < thumbs_->count(); ++k, ++nextThumb_) {
    QImage qi = PageView::toQImage(doc_->renderThumbnail(nextThumb_, kThumb), night_);
    thumbs_->item(nextThumb_)->setIcon(QIcon(QPixmap::fromImage(qi)));
  }
}

void Sidebar::refreshThumbnail(int page) {
  if (!doc_) return;
  if (page < 0 || thumbs_->count() != doc_->pageCount()) {
    setDocument(doc_);
    return;
  }
  QImage qi = PageView::toQImage(doc_->renderThumbnail(page, kThumb), night_);
  thumbs_->item(page)->setIcon(QIcon(QPixmap::fromImage(qi)));
}

void Sidebar::refreshComments() {
  comments_->clear();
  if (!doc_) return;
  for (int i = 0; i < doc_->pageCount(); ++i) {
    for (const auto& a : doc_->annotations(i)) {
      if (a.type == AnnotType::Widget || a.type == AnnotType::Link || a.type == AnnotType::Popup)
        continue;
      auto* it = new QTreeWidgetItem(comments_);
      it->setText(0, QString::number(i + 1));
      it->setText(1, QString::fromLatin1(annotTypeName(a.type)));
      it->setText(2, QString::fromStdString(a.contents));
      it->setData(0, Qt::UserRole, i);
      it->setData(1, Qt::UserRole, std::max(a.rect.top, a.rect.bottom));
    }
  }
  comments_->resizeColumnToContents(0);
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
