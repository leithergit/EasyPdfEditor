#include <QStyledItemDelegate>
#include "sidebar.h"

#include <QHeaderView>
#include <QPainter>

using namespace easypdf;

namespace {
constexpr int kThumb = 120;

QIcon placeholder(const SizeF& s) {
  float k = kThumb / std::max(s.width, s.height);
  QPixmap pm(std::max(1, int(s.width * k)), std::max(1, int(s.height * k)));
  pm.fill(QColor(245, 245, 245));
  return QIcon(pm);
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
  addTab(thumbs_, tr("Pages"));

  outline_ = new QTreeWidget;
  outline_->setHeaderHidden(true);
  addTab(outline_, tr("Bookmarks"));

  comments_ = new QTreeWidget;
  comments_->setHeaderLabels({tr("Page"), tr("Type"), tr("Comment")});
  comments_->setRootIsDecorated(false);
  comments_->header()->setStretchLastSection(true);
  addTab(comments_, tr("Comments"));

  connect(thumbs_, &QListWidget::currentRowChanged, this, [this](int row) {
    if (!syncing_ && row >= 0) emit pageActivated(row, -1);
  });
  connect(thumbs_->model(), &QAbstractItemModel::rowsMoved, this,
          [this](const QModelIndex&, int start, int, const QModelIndex&, int row) {
            int to = row > start ? row - 1 : row;
            emit pageMoveRequested(start, to);
          });
  connect(outline_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it, int) {
    int p = it->data(0, Qt::UserRole).toInt();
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
  doc_ = doc;
  syncing_ = true;
  thumbs_->clear();
  outline_->clear();
  if (doc_) {
    for (int i = 0; i < doc_->pageCount(); ++i) {
      auto* it = new QListWidgetItem(placeholder(doc_->pageSize(i)), QString::number(i + 1));
      it->setTextAlignment(Qt::AlignCenter);
      thumbs_->addItem(it);
    }
    buildOutline(nullptr, doc_->outline());
    outline_->expandToDepth(0);
  }
  syncing_ = false;
  setTabEnabled(1, outline_->topLevelItemCount() > 0);
  nextThumb_ = 0;
  thumbTimer_.start();
  refreshComments();
}

void Sidebar::buildOutline(QTreeWidgetItem* parent, const std::vector<OutlineItem>& items) {
  for (const auto& o : items) {
    auto* it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(outline_);
    it->setText(0, QString::fromStdString(o.title));
    it->setData(0, Qt::UserRole, o.page);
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
    Image img = doc_->renderThumbnail(nextThumb_, kThumb);
    QImage qi(img.pixels.data(), img.width, img.height, img.stride, QImage::Format_ARGB32);
    thumbs_->item(nextThumb_)->setIcon(QIcon(QPixmap::fromImage(qi.copy())));
  }
}

void Sidebar::refreshThumbnail(int page) {
  if (!doc_) return;
  if (page < 0 || thumbs_->count() != doc_->pageCount()) {
    setDocument(doc_);
    return;
  }
  Image img = doc_->renderThumbnail(page, kThumb);
  QImage qi(img.pixels.data(), img.width, img.height, img.stride, QImage::Format_ARGB32);
  thumbs_->item(page)->setIcon(QIcon(QPixmap::fromImage(qi.copy())));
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
