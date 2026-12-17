#include "pageview.h"
#include "ruler.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFileDialog>
#include <QInputDialog>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QScrollBar>
#include <QTimer>
#include <QWheelEvent>
#include <QtMath>

#include <algorithm>

#include "easypdf/annotprops.h"
#include "propertypanel.h"

using namespace easypdf;

namespace {
constexpr int kMargin = 16;
constexpr int kSpacing = 12;
constexpr int kCacheSize = 24;
// 0.5: rendered pages are also bounded by bytes (24 full-width pages were 120 MB on a 1280 px
// window, ~700 MB on a Retina screen); the pages on screen are always kept.
constexpr qint64 kCacheBytes = qint64(64) << 20;

// Qt key -> PDFium FWL virtual key code.
int toFwlKey(int key) {
  switch (key) {
    case Qt::Key_Backspace: return 0x08;
    case Qt::Key_Tab: return 0x09;
    case Qt::Key_Return:
    case Qt::Key_Enter: return 0x0D;
    case Qt::Key_Escape: return 0x1B;
    case Qt::Key_End: return 0x23;
    case Qt::Key_Home: return 0x24;
    case Qt::Key_Left: return 0x25;
    case Qt::Key_Up: return 0x26;
    case Qt::Key_Right: return 0x27;
    case Qt::Key_Down: return 0x28;
    case Qt::Key_Delete: return 0x2E;
    default: return -1;
  }
}
}  // namespace

PageView::PageView(QWidget* parent) : QAbstractScrollArea(parent) {
  setFocusPolicy(Qt::StrongFocus);
  viewport()->setMouseTracking(true);
  viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
  setAttribute(Qt::WA_InputMethodEnabled);
  verticalScrollBar()->setSingleStep(40);
  horizontalScrollBar()->setSingleStep(40);
}

void PageView::setDocument(Document* doc, bool keepPosition) {
  int v = verticalScrollBar()->value(), h = horizontalScrollBar()->value();
  doc_ = doc;
  cache_.clear();
  cacheOrder_.clear();
  clearSelection();
  setAnnotSelection(-1, -1);
  selObjPage_ = selObjIndex_ = -1;
  redactMarks_.clear();
  formActive_ = false;
  hits_.clear();
  currentHit_ = -1;
  if (doc_) installFormCallback();
  if (!doc_ && keepPosition) {  // detached while the document is replaced (undo): the layout
    viewport()->update();       // and position stay for the next setDocument(doc, true)
    return;
  }
  relayout();
  if (keepPosition) {
    verticalScrollBar()->setValue(v);
    horizontalScrollBar()->setValue(h);
  } else {
    verticalScrollBar()->setValue(0);
  }
  lastReportedPage_ = -1;
  viewport()->update();
  emit currentPageChanged(currentPage());
}

void PageView::setTool(Tool t) {
  tool_ = t;
  clearSelection();
  setAnnotSelection(-1, -1);  // a tool is for the next object; the panel shows its defaults
  selObjPage_ = selObjIndex_ = -1;
  switch (t) {
    case Tool::Hand: viewport()->setCursor(Qt::OpenHandCursor); break;
    case Tool::Select:
    case Tool::Highlight:
    case Tool::Underline:
    case Tool::StrikeOut:
    case Tool::Squiggly: viewport()->setCursor(Qt::IBeamCursor); break;
    case Tool::Eraser: viewport()->setCursor(Qt::PointingHandCursor); break;
    case Tool::EditObject: viewport()->setCursor(Qt::ArrowCursor); break;
    default: viewport()->setCursor(Qt::CrossCursor); break;
  }
  if (t != Tool::Image) pendingImage_.clear();
}

void PageView::setZoom(float z, FitMode fit) {
  int page = currentPage();
  QRect r = page >= 0 ? pageRectInViewport(page) : QRect();
  float relY = (page >= 0 && r.height() > 0) ? float(-r.top()) / r.height() : 0.f;
  fit_ = fit;
  zoom_ = qBound(0.1f, z, 8.0f);
  cache_.clear();
  cacheOrder_.clear();
  relayout();
  if (page >= 0) {
    QRect nr = layout_[page];
    verticalScrollBar()->setValue(nr.top() + int(relY * nr.height()));
  }
  viewport()->update();
  emit zoomChanged(zoom_);
}

void PageView::zoomIn() { setZoom(zoom_ * 1.25f); }
void PageView::zoomOut() { setZoom(zoom_ / 1.25f); }

void PageView::relayout() {
  layout_.clear();
  if (!doc_) {
    contentSize_ = QSize();
    verticalScrollBar()->setRange(0, 0);
    horizontalScrollBar()->setRange(0, 0);
    return;
  }
  const int n = doc_->pageCount();
  float maxW = 1, maxH = 1;
  for (int i = 0; i < n; ++i) {
    SizeF s = doc_->pageSize(i);
    maxW = std::max(maxW, s.width);
    maxH = std::max(maxH, s.height);
  }
  const int vw = viewport()->width(), vh = viewport()->height();
  const int cols = facing_ && n > 1 ? 2 : 1;  // facing pages: two per row, meeting at the spine
  const float availW = float(vw - 2 * kMargin - (cols - 1) * kSpacing) / cols;
  const float before = zoom_;
  if (fit_ == FitMode::Width) {
    zoom_ = qBound(0.1f, availW / maxW, 8.0f);
  } else if (fit_ == FitMode::Page) {
    zoom_ = qBound(0.1f, std::min(availW / maxW, (vh - 2 * kMargin) / maxH), 8.0f);
  }
  // Fitted to a view that got narrower or wider (the Properties panel, a split, the tools
  // pane): the zoom box follows.
  if (zoom_ != before) emit zoomChanged(zoom_);
  const int colW = int(maxW * zoom_);
  const int rowW = cols * colW + (cols - 1) * kSpacing;
  int contentW = std::max(vw, rowW + 2 * kMargin);
  const int x0 = (contentW - rowW) / 2;
  int y = kMargin;
  for (int i = 0; i < n; i += cols) {
    int rowH = 0;
    for (int c = 0; c < cols && i + c < n; ++c) {
      SizeF s = doc_->pageSize(i + c);
      int w = int(std::lround(s.width * zoom_)), h = int(std::lround(s.height * zoom_));
      int x = cols == 1 ? (contentW - w) / 2 : c == 0 ? x0 + colW - w : x0 + colW + kSpacing;
      layout_.push_back(QRect(x, y, w, h));
      rowH = std::max(rowH, h);
    }
    y += rowH + kSpacing;
  }
  contentSize_ = QSize(contentW, y - kSpacing + kMargin);
  maxPageH_ = int(std::lround(maxH * zoom_)) + 1;
  verticalScrollBar()->setPageStep(vh);
  horizontalScrollBar()->setPageStep(vw);
  verticalScrollBar()->setRange(0, std::max(0, contentSize_.height() - vh));
  horizontalScrollBar()->setRange(0, std::max(0, contentSize_.width() - vw));
}

void PageView::pagesInRows(int top, int bottom, int* first, int* last) const {
  // layout_ is in reading order, tops never decrease: a page starting more than one page
  // height above `top` ends above it.
  auto b = std::partition_point(layout_.begin(), layout_.end(),
                                [&](const QRect& r) { return r.top() + maxPageH_ < top; });
  auto e = std::partition_point(b, layout_.end(), [&](const QRect& r) { return r.top() < bottom; });
  *first = int(b - layout_.begin());
  *last = int(e - layout_.begin());
}

void PageView::pinnedPages(std::vector<int>* keep) const {
  const int v = verticalScrollBar()->value();
  int first, last;
  pagesInRows(v, v + viewport()->height(), &first, &last);
  for (int i = std::max(0, first - 2); i < std::min(int(layout_.size()), last + 2); ++i) keep->push_back(i);
  keep->insert(keep->end(), {selPage_, selAnnotPage_, selObjPage_, formActive_ ? formPage_ : -1,
                             pressPage_});
  if (currentHit_ >= 0 && currentHit_ < int(hits_.size())) keep->push_back(hits_[size_t(currentHit_)].page);
}

void PageView::trimLoadedPages() {
  if (!doc_ || doc_->loadedPageCount() <= kMaxLoadedPages) return;
  std::vector<int> keep;
  pinnedPages(&keep);
  if (peer_ && peer_->doc_ == doc_) peer_->pinnedPages(&keep);  // what the other pane shows
  doc_->releasePagesExcept(keep);
}

void PageView::setPeer(PageView* v) {
  peer_ = v;
  if (doc_) installFormCallback();
}

void PageView::installFormCallback() {
  doc_->onFormInvalidate = [this](int page) {
    invalidatePage(page);
    if (peer_ && peer_->doc_ == doc_) peer_->invalidatePage(page);
  };
}

QRect PageView::pageRectInViewport(int page) const {
  if (page < 0 || page >= layout_.size()) return {};
  return layout_[page].translated(-horizontalScrollBar()->value(), -verticalScrollBar()->value());
}

int PageView::pageAt(const QPoint& pos) const {
  const int y = pos.y() + verticalScrollBar()->value();
  int first, last;
  pagesInRows(y, y + 1, &first, &last);
  for (int i = first; i < last; ++i)
    if (pageRectInViewport(i).contains(pos)) return i;
  return -1;
}

int PageView::currentPage() const {
  if (layout_.isEmpty()) return -1;
  int y = verticalScrollBar()->value() + viewport()->height() / 3;
  int first, last;  // pages before `first` end more than kSpacing above y
  pagesInRows(y - kSpacing, y, &first, &last);
  for (int i = first; i < layout_.size(); ++i)
    if (layout_[i].bottom() + kSpacing >= y) return i;
  return int(layout_.size()) - 1;
}

void PageView::goToPage(int page, float pageY) {
  if (page < 0 || page >= layout_.size()) return;
  int y = layout_[page].top() - kMargin / 2;
  if (pageY >= 0 && doc_) {
    float dx, dy;
    doc_->pageToDevice(page, zoom_, {0, pageY}, &dx, &dy);
    y = layout_[page].top() + int(dy) - viewport()->height() / 3;
  }
  verticalScrollBar()->setValue(y);
}

PointF PageView::toPage(int page, const QPointF& pos) {
  QRect r = pageRectInViewport(page);
  return doc_->deviceToPage(page, zoom_, float(pos.x() - r.left()), float(pos.y() - r.top()));
}

QPointF PageView::toViewport(int page, PointF p) {
  QRect r = pageRectInViewport(page);
  float dx = 0, dy = 0;
  doc_->pageToDevice(page, zoom_, p, &dx, &dy);
  return QPointF(r.left() + dx, r.top() + dy);
}

QRectF PageView::toViewport(int page, const RectF& rr) {
  QPointF a = toViewport(page, PointF{rr.left, rr.top});
  QPointF b = toViewport(page, PointF{rr.right, rr.bottom});
  return QRectF(a, b).normalized();
}

bool PageView::reloadIfOverBudget(Document* doc) {
  if (!doc || !doc->reloadIfOverBudget()) return false;
  scheduleMemoryRelease();
  return true;
}

void PageView::scheduleMemoryRelease() {
  static QPointer<QTimer> timer;
  if (!timer) {
    timer = new QTimer(QCoreApplication::instance());
    timer->setSingleShot(true);
    timer->setInterval(1000);
    QObject::connect(timer, &QTimer::timeout, [] { releaseFreeMemory(); });
  }
  timer->start();  // restarts: once the scan or the scrolling pauses
}

qint64 PageView::cachedBytes() const {
  qint64 bytes = 0;
  for (const QPixmap& c : cache_) bytes += qint64(c.width()) * c.height() * 4;
  return bytes;
}

QPixmap PageView::pagePixmap(int page) {
  auto it = cache_.find(page);
  if (it != cache_.end()) {
    cacheOrder_.removeOne(page);
    cacheOrder_.append(page);
    return it.value();
  }
  const qreal dpr = devicePixelRatioF();
  QPixmap pm = QPixmap::fromImage(toPageImage(doc_->renderPage(page, float(zoom_ * dpr)), night_));
  pm.setDevicePixelRatio(dpr);
  cache_.insert(page, pm);
  cacheOrder_.append(page);
  // Oldest first, but never a page on screen (each paint asks for those again).
  qint64 bytes = cachedBytes();
  const QRect vis = viewport()->rect();
  for (int i = 0; i < cacheOrder_.size() && (cacheOrder_.size() > kCacheSize || bytes > kCacheBytes);) {
    const int old = cacheOrder_[i];
    if (old == page || pageRectInViewport(old).intersects(vis)) {
      ++i;
      continue;
    }
    const QPixmap& c = cache_[old];
    bytes -= qint64(c.width()) * c.height() * 4;
    cache_.remove(old);
    cacheOrder_.removeAt(i);
  }
  return pm;
}

bool PageView::isLatin(const QString& s) {
  for (QChar c : s)
    if (c.unicode() > 0xFF) return false;
  return true;
}

QImage PageView::toQImage(const Image& img, bool invert) {
  QImage qi = QImage(img.pixels.data(), img.width, img.height, img.stride, QImage::Format_ARGB32)
                  .copy();
  if (invert) invertBrightness(&qi);
  return qi;
}

QImage PageView::toPageImage(Image&& img, bool invert) {
  if (img.isNull()) return QImage();
  auto* px = new std::vector<uint8_t>(std::move(img.pixels));
  QImage qi(px->data(), img.width, img.height, img.stride, QImage::Format_RGB32,
            [](void* p) { delete static_cast<std::vector<uint8_t>*>(p); }, px);
  if (invert) invertBrightness(&qi);
  return qi;
}

void PageView::invertBrightness(QImage* qi) {
  // Night mode: invert the brightness but keep the hue ("smart invert"), so white paper turns
  // black while a blue link stays blue. Done once per render, never per paint.
  for (int y = 0; y < qi->height(); ++y) {
    auto* px = reinterpret_cast<QRgb*>(qi->scanLine(y));
    for (int x = 0; x < qi->width(); ++x) {
      const int r = qRed(px[x]), g = qGreen(px[x]), b = qBlue(px[x]);
      const int d = 255 - 2 * ((r * 77 + g * 150 + b * 29) >> 8);
      px[x] = qRgba(qBound(0, r + d, 255), qBound(0, g + d, 255), qBound(0, b + d, 255),
                    qAlpha(px[x]));
    }
  }
}

void PageView::setNightMode(bool on) {
  if (night_ == on) return;
  night_ = on;
  cache_.clear();
  cacheOrder_.clear();
  viewport()->update();
}

void PageView::setFacingPages(bool on) {
  if (facing_ == on) return;
  int page = currentPage();
  facing_ = on;
  cache_.clear();
  cacheOrder_.clear();
  relayout();
  goToPage(page);
  viewport()->update();
}

QString PageView::measureLabel(float pt) { return ruler::measureText(pt); }

void PageView::invalidatePage(int page) {
  if (page < 0) {
    invalidateAll();
    return;
  }
  cache_.remove(page);
  cacheOrder_.removeOne(page);
  // Edited from the panel: new bounds. Removed or shifted (another pane deleted one before
  // it): the selection goes, and the panel with it.
  if (page == selAnnotPage_ && !refreshAnnotRect()) emit annotationSelected(-1, -1, false);
  viewport()->update();
}

void PageView::invalidateAll() {
  cache_.clear();
  cacheOrder_.clear();
  relayout();
  if (selAnnotPage_ >= 0 && !refreshAnnotRect()) emit annotationSelected(-1, -1, false);
  viewport()->update();
}

void PageView::paintEvent(QPaintEvent*) {
  QPainter p(viewport());
  const QPalette& pal = palette();
  QColor bg = pal.color(QPalette::Window);
  p.fillRect(viewport()->rect(), bg.lightness() < 128 ? bg.darker(135) : bg.darker(108));
  const QColor accent = pal.color(QPalette::Highlight);
  const QColor redact(255, 59, 48);
  if (!doc_) {
    p.setPen(pal.color(QPalette::PlaceholderText));
    p.drawText(viewport()->rect(), Qt::AlignCenter,
               tr("Open a PDF (Ctrl+O) or drop a file here"));
    return;
  }
  const QRect vr = viewport()->rect();
  int first, last;
  pagesInRows(verticalScrollBar()->value(), verticalScrollBar()->value() + vr.height(), &first, &last);
  for (int i = first; i < last; ++i) {
    QRect r = pageRectInViewport(i);
    if (!r.intersects(vr)) continue;
    // Soft, Apple-like page shadow.
    QColor sh = pal.color(QPalette::Shadow);
    sh.setAlpha(sh.alpha() / 3);
    p.fillRect(r.adjusted(-1, -1, 1, 1), sh);
    p.fillRect(r.adjusted(-1, 1, 1, 3), sh);
    p.drawPixmap(r.topLeft(), pagePixmap(i));
    for (const RectF& rr : redactMarks_.value(i)) {
      QColor f = redact;
      f.setAlpha(70);
      p.fillRect(toViewport(i, rr), f);
      p.setPen(QPen(redact, 1.5));
      p.setBrush(Qt::NoBrush);
      p.drawRect(toViewport(i, rr));
    }
    if (selObjPage_ == i) {
      QRectF b = toViewport(i, selObjBounds_).adjusted(-2, -2, 2, 2);
      if (dragging_ && tool_ == Tool::EditObject) b.translate(lastPos_ - pressPos_);
      p.setPen(QPen(accent, 1.5, Qt::DashLine));
      p.setBrush(Qt::NoBrush);
      p.drawRect(b);
    }

    // Search hits
    for (int h = 0; h < int(hits_.size()); ++h) {
      if (hits_[h].page != i) continue;
      QColor c = h == currentHit_ ? QColor(255, 120, 0, 110) : QColor(255, 230, 0, 90);
      for (const auto& rr : hits_[h].rects) p.fillRect(toViewport(i, rr), c);
    }
    // Text selection
    if (selPage_ == i && selCount_ > 0) {
      for (const auto& rr : doc_->textRects(i, selStart_, selCount_))
        p.fillRect(toViewport(i, rr), QColor(30, 110, 255, 80));
    }
    // Selected annotation: outline and corner handles (moving / resizing: the new place).
    if (selAnnotPage_ == i) {
      const bool moving = dragging_ && annotDrag_ >= 0 && lastPos_ != pressPos_;
      const QRectF b = toViewport(i, moving ? draggedAnnotRect(lastPos_) : selAnnotRect_).adjusted(-3, -3, 3, 3);
      p.setPen(QPen(accent, 1.5, Qt::DashLine));
      p.setBrush(Qt::NoBrush);
      p.drawRect(b);
      p.setPen(QPen(accent, 1.2));
      p.setBrush(pal.color(QPalette::Base));
      for (const QPointF& c : {b.topLeft(), b.topRight(), b.bottomRight(), b.bottomLeft()})
        p.drawRect(QRectF(c - QPointF(3.5, 3.5), QSizeF(7, 7)));
    }
  }
  // In-progress drawing feedback
  if (dragging_ && pressPage_ >= 0) {
    QColor c = annotColor_;
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(c, std::max(1.0f, strokeWidth_ * zoom_), Qt::SolidLine, Qt::RoundCap,
                  Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    if (tool_ == Tool::Ink && inkViewport_.size() > 1) {
      QPainterPath path(inkViewport_.first());
      for (int k = 1; k < inkViewport_.size(); ++k) path.lineTo(inkViewport_[k]);
      p.drawPath(path);
    } else if (tool_ == Tool::Rect) {
      p.drawRect(QRectF(pressPos_, lastPos_).normalized());
    } else if (tool_ == Tool::Ellipse) {
      p.drawEllipse(QRectF(pressPos_, lastPos_).normalized());
    } else if (tool_ == Tool::Line || tool_ == Tool::Arrow || tool_ == Tool::Measure) {
      QLineF l(pressPos_, lastPos_);
      if (tool_ == Tool::Measure) p.setPen(QPen(accent, 1.5));
      p.drawLine(l);
      if (tool_ == Tool::Arrow && l.length() > 2) {
        const qreal len = std::max(8.0, strokeWidth_ * zoom_ * 4.0);
        for (qreal da : {150.0, -150.0}) {
          QLineF h = QLineF::fromPolar(len, l.angle() + da).translated(l.p2());
          p.drawLine(h);
        }
      }
      if (tool_ == Tool::Measure) {
        const QString t = measureLabel(lastMeasure_);
        QRectF tr = QRectF(p.fontMetrics().boundingRect(t)).adjusted(-6, -3, 6, 3);
        tr.moveTopLeft(lastPos_ + QPointF(12, 8));
        p.setPen(Qt::NoPen);
        p.setBrush(pal.color(QPalette::ToolTipBase));
        p.drawRoundedRect(tr, 5, 5);
        p.setPen(pal.color(QPalette::ToolTipText));
        p.drawText(tr, Qt::AlignCenter, t);
      }
    } else if (tool_ == Tool::Redact) {
      QColor f = redact;
      f.setAlpha(70);
      p.setPen(QPen(redact, 1.5));
      p.setBrush(f);
      p.drawRect(QRectF(pressPos_, lastPos_).normalized());
    } else if (tool_ == Tool::Crop || tool_ == Tool::TextBox || tool_ == Tool::Link ||
               tool_ == Tool::FormField) {
      p.setPen(QPen(accent, 1.5, Qt::DashLine));
      p.drawRect(QRectF(pressPos_, lastPos_).normalized());
    }
  }
  // Bound PDFium's page memory on long documents; not from inside the paint (closing a page
  // can call back into the view), and once per batch of paints.
  if (doc_->loadedPageCount() > kMaxLoadedPages && !trimQueued_) {
    trimQueued_ = true;
    QMetaObject::invokeMethod(this, [this] {
      trimQueued_ = false;
      trimLoadedPages();
    }, Qt::QueuedConnection);
  }
  // 0.5: an untouched document that PDFium has parsed too much of is reopened (frees it all);
  // queued like the trim, and outside the paint.
  if (!reloadQueued_ && doc_->overParseBudget()) {
    reloadQueued_ = true;
    QMetaObject::invokeMethod(this, [this] {
      reloadQueued_ = false;
      reloadIfOverBudget(doc_);
    }, Qt::QueuedConnection);
  }
  int cp = currentPage();
  if (cp != lastReportedPage_) {
    lastReportedPage_ = cp;
    // Defer: emitting from paintEvent may trigger widget updates.
    QMetaObject::invokeMethod(this, [this, cp] { emit currentPageChanged(cp); },
                              Qt::QueuedConnection);
  }
}

void PageView::resizeEvent(QResizeEvent* e) {
  QAbstractScrollArea::resizeEvent(e);
  if (fit_ != FitMode::None) cache_.clear(), cacheOrder_.clear();
  relayout();
}

void PageView::hideEvent(QHideEvent* e) {
  QAbstractScrollArea::hideEvent(e);
  // A tab sent to the background: drop all but the visible pages (shown at once on return).
  const QRect vis = viewport()->rect();
  for (int i = int(cacheOrder_.size()) - 1; i >= 0; --i)
    if (!pageRectInViewport(cacheOrder_[i]).intersects(vis)) cache_.remove(cacheOrder_.takeAt(i));
}

void PageView::scrollContentsBy(int, int) { viewport()->update(); }

Color PageView::color() const {
  return {uint8_t(annotColor_.red()), uint8_t(annotColor_.green()), uint8_t(annotColor_.blue()),
          255};
}

void PageView::beginEdit() { emit aboutToModify(); }

void PageView::endEdit(int page) {
  invalidatePage(page);
  emit modified(page);
}

void PageView::clearSelection() {
  bool had = selPage_ >= 0;
  selPage_ = -1;
  selCount_ = 0;
  selAnchor_ = -1;
  if (had) emit selectionChanged();
  viewport()->update();
}

QString PageView::selectedText() const {
  if (!hasSelection()) return {};
  return QString::fromStdString(doc_->textRange(selPage_, selStart_, selCount_));
}

void PageView::updateTextSelection(const QPoint& pos) {
  if (selPage_ < 0 || selAnchor_ < 0) return;
  PointF pt = toPage(selPage_, pos);
  int ci = doc_->charIndexAt(selPage_, pt, 8.f / zoom_ + 2);
  if (ci < 0) return;
  selStart_ = std::min(selAnchor_, ci);
  selCount_ = std::abs(ci - selAnchor_) + 1;
  viewport()->update();
}

bool PageView::markupSelection(AnnotType t, const QColor& c, const QString& comment) {
  if (!hasSelection()) return false;
  auto rects = doc_->textRects(selPage_, selStart_, selCount_);
  int page = selPage_;
  const Tool tool = t == AnnotType::Highlight   ? Tool::Highlight
                    : t == AnnotType::Underline ? Tool::Underline
                    : t == AnnotType::Squiggly  ? Tool::Squiggly
                                                : Tool::StrikeOut;
  // An invalid colour: the tool's (the Properties panel's defaults). A given one stays: the
  // defaults that follow are the other fields (opacity, width).
  const Color col = newProps(tool, c).color;
  beginEdit();
  bool ok = doc_->addMarkup(page, t, rects, col, comment.toStdString());
  if (ok) applyToolDefaults(page, tool, c);
  clearSelection();
  endEdit(page);
  return ok;
}

void PageView::redactSelection() {
  if (!hasSelection()) return;
  for (const RectF& r : doc_->textRects(selPage_, selStart_, selCount_)) addRedactMark(selPage_, r);
  emit statusMessage(tr("%n area(s) marked - choose Document > Apply Redactions to remove "
                        "the content", nullptr, redactionCount()));
}

void PageView::setSearchHits(const std::vector<SearchHit>& hits, int current) {
  hits_ = hits;
  currentHit_ = current;
  if (current >= 0 && current < int(hits_.size()) && !hits_[current].rects.empty()) {
    const auto& h = hits_[current];
    QRect pr = pageRectInViewport(h.page);
    QRectF r = toViewport(h.page, h.rects.front());
    if (!viewport()->rect().contains(r.toRect())) {
      int y = verticalScrollBar()->value() + int(r.top()) - viewport()->height() / 3;
      verticalScrollBar()->setValue(y);
      int x = horizontalScrollBar()->value() + int(r.left()) - viewport()->width() / 3;
      if (pr.width() > viewport()->width()) horizontalScrollBar()->setValue(x);
    }
  }
  viewport()->update();
}

int TextSearch::step(Document& doc, const QString& q, bool forward, int fromPage) {
  if (q != query) {
    query = q;
    const int reloads = doc.reloadCount();
    hits = doc.search(q.toStdString());
    if (doc.reloadCount() != reloads) PageView::scheduleMemoryRelease();  // the search reloaded
    index = -1;
    for (int i = 0; i < int(hits.size()); ++i)
      if (hits[i].page >= fromPage) {
        index = i;
        break;
      }
    if (index < 0 && !hits.empty()) index = 0;
  } else if (!hits.empty()) {
    index = (index + (forward ? 1 : -1) + int(hits.size())) % int(hits.size());
  }
  return hits.empty() ? -1 : index;
}

void PageView::clearSearch() {
  hits_.clear();
  currentHit_ = -1;
  viewport()->update();
}

void PageView::selectAnnotation(int page, int index) { setAnnotSelection(page, index); }

void PageView::editAnnotation(int page, int ai) {
  QString cur;
  for (const auto& a : doc_->annotations(page))
    if (a.index == ai) cur = QString::fromStdString(a.contents);
  bool ok = false;
  QString text =
      QInputDialog::getMultiLineText(this, tr("Edit Comment"), tr("Comment:"), cur, &ok);
  if (!ok) return;
  beginEdit();
  doc_->setAnnotationContents(page, ai, text.toStdString());
  endEdit(page);
}

void PageView::deleteSelectedAnnotation() {
  if (selAnnotPage_ < 0) return;
  int page = selAnnotPage_;
  beginEdit();
  doc_->removeAnnotation(page, selAnnotIndex_);
  setAnnotSelection(-1, -1);
  endEdit(page);
}

bool PageView::fontFor(const QString& text, const QString& title, std::string* font) {
  font->clear();
  if (isLatin(text)) return true;
  if (cjkFont_.isEmpty()) {
    QMessageBox::warning(this, title,
                         tr("No TrueType CJK font was found on this system. Choose one in "
                            "Tools > Text Font."));
    return false;
  }
  *font = cjkFont_.toStdString();
  return true;
}

RectF PageView::dragRect(int page, const QPoint& a, const QPoint& b) {
  PointF pa = toPage(page, a), pb = toPage(page, b);
  return RectF{pa.x, pa.y, pb.x, pb.y}.normalized();
}

bool PageView::addTextBox(int page, const RectF& r, const QString& text, float fontSize) {
  std::string font, err;
  if (text.isEmpty() || !fontFor(text, tr("Text Box"), &font)) return false;
  beginEdit();
  bool ok = doc_->addTextBox(page, r, text.toStdString(), fontSize, color(), font, true, &err);
  endEdit(page);
  if (!ok) QMessageBox::warning(this, tr("Text Box"), QString::fromStdString(err));
  return ok;
}

bool PageView::addStamp(int page, PointF center, const QString& text) {
  std::string font, err;
  if (text.isEmpty() || !fontFor(text, tr("Stamp"), &font)) return false;
  beginEdit();
  bool ok = doc_->addStamp(page, center, text.toStdString(), color(), font, 22, &err);
  endEdit(page);
  if (!ok) QMessageBox::warning(this, tr("Stamp"), QString::fromStdString(err));
  return ok;
}

bool PageView::addLink(int page, const RectF& r, const QString& url) {
  if (url.trimmed().isEmpty()) return false;
  beginEdit();
  bool ok = doc_->addLink(page, r, url.trimmed().toStdString());
  endEdit(page);
  return ok;
}

bool PageView::cropPages(int page, const RectF& r, bool allPages) {
  if (!doc_ || page < 0) return false;
  beginEdit();
  bool ok = true;
  for (int i = allPages ? 0 : page; i <= (allPages ? doc_->pageCount() - 1 : page); ++i)
    ok &= doc_->setCropBox(i, r);
  endEdit(-1);  // page sizes change
  return ok;
}

void PageView::addRedactMark(int page, const RectF& r) {
  redactMarks_[page].push_back(r.normalized());
  viewport()->update();
}

void PageView::addRedactMarks(const std::vector<SearchHit>& hits) {
  for (const auto& h : hits)
    for (const auto& r : h.rects) redactMarks_[h.page].push_back(r.normalized());
  viewport()->update();
}

void PageView::removeRedactMarks(const std::vector<SearchHit>& hits) {
  for (const auto& h : hits) {
    auto it = redactMarks_.find(h.page);
    if (it == redactMarks_.end()) continue;
    for (const auto& r : h.rects) {
      const RectF n = r.normalized();
      for (int i = int(it->size()) - 1; i >= 0; --i) {  // newest first: the search added it last
        const RectF& m = (*it)[i];
        if (m.left == n.left && m.top == n.top && m.right == n.right && m.bottom == n.bottom) {
          it->remove(i);
          break;
        }
      }
    }
    if (it->isEmpty()) redactMarks_.erase(it);
  }
  viewport()->update();
}

int PageView::redactionCount() const {
  int n = 0;
  for (const auto& v : redactMarks_) n += int(v.size());
  return n;
}

void PageView::clearRedactions() {
  redactMarks_.clear();
  viewport()->update();
}

int PageView::applyRedactions() {
  if (!doc_ || redactMarks_.isEmpty()) return 0;
  beginEdit();
  int total = 0;
  for (auto it = redactMarks_.cbegin(); it != redactMarks_.cend(); ++it) {
    int n = doc_->redact(it.key(), std::vector<RectF>(it.value().begin(), it.value().end()));
    total = (n < 0 || total < 0) ? -1 : total + n;
  }
  redactMarks_.clear();
  endEdit(-1);
  return total;
}

void PageView::refreshSelectedObject() {
  if (selObjPage_ < 0) return;
  for (const auto& o : doc_->pageObjects(selObjPage_))
    if (o.index == selObjIndex_) {
      selObjBounds_ = o.bounds.normalized();
      selObjIsText_ = o.type == PageObjectInfo::Text;
      return;
    }
  selObjPage_ = selObjIndex_ = -1;  // gone
}

bool PageView::selectObjectAt(int page, PointF pt) {
  selObjIndex_ = doc_ ? doc_->pageObjectAt(page, pt) : -1;
  selObjPage_ = selObjIndex_ >= 0 ? page : -1;
  refreshSelectedObject();
  viewport()->update();
  return selObjPage_ >= 0;
}

bool PageView::moveSelectedObject(float dx, float dy) {
  if (selObjPage_ < 0) return false;
  int page = selObjPage_;
  beginEdit();
  bool ok = doc_->movePageObject(page, selObjIndex_, dx, dy);
  refreshSelectedObject();
  endEdit(page);
  return ok;
}

bool PageView::deleteSelectedObject() {
  if (selObjPage_ < 0) return false;
  int page = selObjPage_;
  beginEdit();
  bool ok = doc_->removePageObject(page, selObjIndex_);
  selObjPage_ = selObjIndex_ = -1;
  endEdit(page);
  return ok;
}

bool PageView::setSelectedObjectText(const QString& text) {
  if (selObjPage_ < 0 || !selObjIsText_ || text.isEmpty()) return false;
  int page = selObjPage_;
  std::string font, err;
  if (!isLatin(text) && !cjkFont_.isEmpty()) font = cjkFont_.toStdString();
  beginEdit();
  bool ok = doc_->setTextObjectText(page, selObjIndex_, text.toStdString(), font, &err);
  selObjPage_ = selObjIndex_ = -1;  // the object may have been re-created
  endEdit(page);
  if (!ok) QMessageBox::warning(this, tr("Edit Text"), QString::fromStdString(err));
  return ok;
}

void PageView::placeAt(Tool t, int page, const QPoint& a, const QPoint& b, const QColor& c) {
  if (!doc_ || page < 0) return;
  struct Keep {  // `c` is for this item only: the window's colour comes back afterwards
    QColor& ref;
    QColor old;
    ~Keep() { ref = old; }
  } keep{annotColor_, annotColor_};
  if (c.isValid()) annotColor_ = c;
  bool ok = false;
  switch (t) {
    // 0.5: no dialog. The new object is selected and the Properties panel edits its text.
    case Tool::TextBox: {
      AnnotProps p = newProps(t, c);
      p.rect = dragRect(page, a, a == b ? a + QPoint(int(200 * zoom_), int(60 * zoom_)) : b);
      placeAnnot(page, std::move(p), {}, tr("Text Box"));
      return;
    }
    case Tool::Stamp:
      placeAnnot(page, newProps(t, c), toPage(page, b), tr("Stamp"));
      return;
    case Tool::Note: {
      const AnnotProps p = newProps(t, c);
      beginEdit();
      const bool done = doc_->addNote(page, toPage(page, a), p.text, p.color,
                    qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME")).toStdString());
      const int idx = done ? int(doc_->annotations(page).size()) - 1 : -1;
      if (done) applyToolDefaults(page, t);
      endEdit(page);
      if (idx >= 0) setAnnotSelection(page, idx, true);
      return;
    }
    case Tool::Text: {
      QString text = QInputDialog::getText(this, tr("Add Text"), tr("Text:"), QLineEdit::Normal,
                                           {}, &ok);
      if (!ok || text.isEmpty()) return;
      static int size = 14;
      size = QInputDialog::getInt(this, tr("Add Text"), tr("Font size (pt):"), size, 4, 400, 1, &ok);
      if (!ok) return;
      std::string font;
      if (!fontFor(text, tr("Add Text"), &font)) return;
      // The click marks the top-left of the text; convert to a baseline.
      PointF base = toPage(page, QPointF(a) + QPointF(0, size * 0.8 * zoom_));
      std::string err;
      beginEdit();
      bool done = doc_->addText(page, base, text.toStdString(), float(size), color(), font,
                                90.f * doc_->pageRotation(page), &err);
      endEdit(page);
      if (!done) QMessageBox::warning(this, tr("Add Text"), QString::fromStdString(err));
      return;
    }
    default:
      return;
  }
}

void PageView::mousePressEvent(QMouseEvent* e) {
  if (!doc_) return;
  setFocus();
  // Only the left button draws or selects: a right click opens the context menu and keeps the
  // selection and any drag in progress as they are.
  if (e->button() != Qt::LeftButton) return;
  pressPos_ = lastPos_ = e->position().toPoint();
  pressPage_ = pageAt(pressPos_);
  dragging_ = true;

  if (tool_ == Tool::Hand || e->modifiers() & Qt::AltModifier) {
    viewport()->setCursor(Qt::ClosedHandCursor);
    return;
  }
  if (pressPage_ < 0) return;
  PointF pt = toPage(pressPage_, pressPos_);

  switch (tool_) {
    case Tool::Select: {
      if (doc_->formHasFieldAt(pressPage_, pt)) {
        if (!formActive_ || formPage_ != pressPage_) beginEdit();
        formActive_ = true;
        formPage_ = pressPage_;
        doc_->formMouseDown(pressPage_, pt);
        invalidatePage(pressPage_);
        return;
      }
      if (formActive_) {
        doc_->formKillFocus();
        invalidatePage(formPage_);
        formActive_ = false;
      }
      // The selected annotation: a press on it or on a corner handle moves / resizes it.
      annotDrag_ = selAnnotPage_ == pressPage_ ? annotHandleAt(pressPos_) : -1;
      pendingAnnot_ = -1;
      if (annotDrag_ >= 0) {
        clearSelection();
        return;
      }
      int ai = doc_->annotationAt(pressPage_, pt);
      int ci = doc_->charIndexAt(pressPage_, pt, 4.f / zoom_ + 1);
      clearSelection();
      setAnnotSelection(-1, -1);
      if (ci >= 0) {
        selPage_ = pressPage_;
        selAnchor_ = ci;
        pendingAnnot_ = ai;  // over text (a highlight, a stamp on text): a click selects it
      } else if (ai >= 0) {
        setAnnotSelection(pressPage_, ai);
        annotDrag_ = 4;  // and dragging moves it
        emit statusMessage(tr("Annotation selected - drag to move, Delete to remove, "
                              "double-click to edit"));
      } else {
        // Start a selection anyway so dragging from a margin works.
        selPage_ = pressPage_;
        selAnchor_ = -1;
      }
      viewport()->update();
      return;
    }
    case Tool::Highlight:
    case Tool::Underline:
    case Tool::StrikeOut:
    case Tool::Squiggly: {
      clearSelection();
      selPage_ = pressPage_;
      selAnchor_ = doc_->charIndexAt(pressPage_, pt, 8.f / zoom_ + 2);
      return;
    }
    case Tool::Ink:
      inkPoints_ = {pt};
      inkViewport_ = {e->position()};
      return;
    case Tool::EditObject:
      if (!selectObjectAt(pressPage_, pt)) emit statusMessage(tr("No object here"));
      else
        emit statusMessage(selObjIsText_
                               ? tr("Drag to move, Delete to remove, double-click to edit text")
                               : tr("Drag to move, Delete to remove"));
      return;
    default:
      return;
  }
}

void PageView::mouseMoveEvent(QMouseEvent* e) {
  if (!doc_) return;
  QPoint pos = e->position().toPoint();
  if (!dragging_) {
    if (tool_ == Tool::Select) {
      int pg = pageAt(pos);
      if (pg >= 0) {
        PointF pt = toPage(pg, pos);
        const int h = pg == selAnnotPage_ ? annotHandleAt(pos) : -1;
        if (h >= 0)
          viewport()->setCursor(h == 4 ? Qt::SizeAllCursor
                                : h % 2 ? Qt::SizeBDiagCursor : Qt::SizeFDiagCursor);
        else if (doc_->formHasFieldAt(pg, pt))
          viewport()->setCursor(Qt::PointingHandCursor);
        else
          viewport()->setCursor(Qt::IBeamCursor);
      }
    }
    return;
  }
  QPoint delta = pos - lastPos_;
  lastPos_ = pos;
  if (tool_ == Tool::Hand || e->modifiers() & Qt::AltModifier) {
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
    return;
  }
  if (pressPage_ < 0) return;
  switch (tool_) {
    case Tool::Select:
      if (formActive_) {
        doc_->formMouseMove(pressPage_, toPage(pressPage_, pos));
        return;
      }
      if (annotDrag_ >= 0) {  // the outline follows; the annotation changes on release
        viewport()->update();
        return;
      }
      if (selPage_ >= 0 && selAnchor_ < 0) {
        int ci = doc_->charIndexAt(selPage_, toPage(selPage_, pos), 8.f / zoom_ + 2);
        if (ci >= 0) selAnchor_ = ci;
      }
      updateTextSelection(pos);
      return;
    case Tool::Highlight:
    case Tool::Underline:
    case Tool::StrikeOut:
    case Tool::Squiggly:
      if (selAnchor_ < 0) {
        int ci = doc_->charIndexAt(selPage_, toPage(selPage_, pos), 8.f / zoom_ + 2);
        if (ci >= 0) selAnchor_ = ci;
      }
      updateTextSelection(pos);
      return;
    case Tool::Ink:
      inkPoints_.push_back(toPage(pressPage_, pos));
      inkViewport_.push_back(e->position());
      viewport()->update();
      return;
    case Tool::Measure: {
      PointF a = toPage(pressPage_, pressPos_), b = toPage(pressPage_, pos);
      lastMeasure_ = std::hypot(b.x - a.x, b.y - a.y);
      viewport()->update();
      return;
    }
    case Tool::Hand:
    case Tool::Note:
    case Tool::Text:
    case Tool::Stamp:
    case Tool::Image:
    case Tool::Eraser:
      return;
    default:  // rectangle and line drags
      viewport()->update();
      return;
  }
}

void PageView::mouseReleaseEvent(QMouseEvent* e) {
  if (!doc_ || !dragging_ || e->button() != Qt::LeftButton) return;
  dragging_ = false;
  QPoint pos = e->position().toPoint();
  if (tool_ == Tool::Hand) {
    viewport()->setCursor(Qt::OpenHandCursor);
    return;
  }
  if (e->modifiers() & Qt::AltModifier) {
    setTool(tool_);
    return;
  }
  const int page = pressPage_;
  if (page < 0) return;
  const bool click = (pos - pressPos_).manhattanLength() < 4;

  switch (tool_) {
    case Tool::Select:
      if (formActive_) {
        doc_->formMouseUp(page, toPage(page, pos));
        invalidatePage(page);
        emit modified(page);
        return;
      }
      if (annotDrag_ >= 0) {
        if (!click) setSelectedAnnotationRect(draggedAnnotRect(pos));
        annotDrag_ = -1;
        viewport()->update();
        return;
      }
      if (click && selCount_ <= 1) {
        clearSelection();
        if (pendingAnnot_ >= 0) setAnnotSelection(page, pendingAnnot_);
      }
      pendingAnnot_ = -1;
      emit selectionChanged();
      return;
    case Tool::Highlight:
    case Tool::Underline:
    case Tool::StrikeOut:
    case Tool::Squiggly:
      if (!markupSelection(tool_ == Tool::Highlight   ? AnnotType::Highlight
                           : tool_ == Tool::Underline ? AnnotType::Underline
                           : tool_ == Tool::Squiggly  ? AnnotType::Squiggly
                                                      : AnnotType::StrikeOut,
                           annotColor_))
        emit statusMessage(tr("Drag across text to mark it up"));
      return;
    case Tool::Ink:
      if (inkPoints_.size() > 1) {
        beginEdit();
        if (doc_->addInk(page, {std::vector<PointF>(inkPoints_.begin(), inkPoints_.end())}, color(),
                         strokeWidth_))
          applyToolDefaults(page, tool_);
        endEdit(page);
      }
      inkPoints_.clear();
      inkViewport_.clear();
      viewport()->update();
      return;
    case Tool::Rect:
    case Tool::Ellipse: {
      if (click) {
        viewport()->update();
        return;
      }
      PointF a = toPage(page, pressPos_), b = toPage(page, pos);
      beginEdit();
      if (doc_->addShape(page, tool_ == Tool::Rect ? AnnotType::Square : AnnotType::Circle,
                         {a.x, a.y, b.x, b.y}, color(), strokeWidth_))
        applyToolDefaults(page, tool_);
      endEdit(page);
      return;
    }
    case Tool::Line:
    case Tool::Arrow: {
      viewport()->update();
      if (click) return;
      beginEdit();
      if (doc_->addLine(page, toPage(page, pressPos_), toPage(page, pos), color(), strokeWidth_,
                        tool_ == Tool::Arrow))
        applyToolDefaults(page, tool_);
      endEdit(page);
      return;
    }
    case Tool::Measure: {
      viewport()->update();
      PointF a = toPage(page, pressPos_), b = toPage(page, pos);
      lastMeasure_ = std::hypot(b.x - a.x, b.y - a.y);
      if (!click) emit statusMessage(tr("Distance: %1").arg(measureLabel(lastMeasure_)));
      return;
    }
    case Tool::Redact:
      if (!click) addRedactMark(page, dragRect(page, pressPos_, pos));
      emit statusMessage(tr("%n area(s) marked - choose Document > Apply Redactions to remove "
                            "the content", nullptr, redactionCount()));
      return;
    case Tool::Crop:
    case Tool::FormField: {
      viewport()->update();
      RectF r = dragRect(page, pressPos_, pos);
      if (tool_ == Tool::FormField && click)  // a click gives a default-sized field
        r = dragRect(page, pressPos_, pressPos_ + QPoint(int(150 * zoom_), int(22 * zoom_)));
      if (!click || tool_ == Tool::FormField) emit rectDrawn(tool_, page, r);
      return;
    }
    case Tool::Link: {
      viewport()->update();
      if (click) {
        emit statusMessage(tr("Drag a rectangle over the area that should open the link"));
        return;
      }
      bool ok = false;
      QString url = QInputDialog::getText(this, tr("Add Link"), tr("Web address (URL):"),
                                          QLineEdit::Normal, "https://", &ok);
      if (ok) addLink(page, dragRect(page, pressPos_, pos), url);
      return;
    }
    case Tool::EditObject:
      if (!click && selObjPage_ == page) {
        PointF a = toPage(page, pressPos_), b = toPage(page, pos);
        moveSelectedObject(b.x - a.x, b.y - a.y);
      }
      viewport()->update();
      return;
    case Tool::TextBox:
    case Tool::Stamp:
    case Tool::Note:
    case Tool::Text:
      viewport()->update();
      placeAt(tool_, page, pressPos_, click ? pressPos_ : pos);
      return;
    case Tool::Image: {
      QString path = pendingImage_;
      if (path.isEmpty())
        path = QFileDialog::getOpenFileName(this, tr("Choose image or signature"), {},
                                            tr("Images (*.png *.jpg *.jpeg *.bmp *.gif)"));
      if (path.isEmpty()) return;
      std::string err;
      Image img = Image::fromFile(path.toStdString(), &err);
      if (img.isNull()) {
        QMessageBox::warning(this, tr("Insert Image"), QString::fromStdString(err));
        return;
      }
      PointF a = toPage(page, pressPos_);
      float w, h;
      if (click) {
        w = std::min(150.f, img.width * 0.75f);
        h = w * img.height / img.width;
      } else {
        PointF b = toPage(page, pos);
        w = std::abs(b.x - a.x);
        h = w * img.height / img.width;
        a.x = std::min(a.x, b.x);
        a.y = std::max(a.y, b.y);
      }
      beginEdit();
      doc_->addImage(page, {a.x, a.y, a.x + w, a.y - h}, img);
      endEdit(page);
      return;
    }
    case Tool::Eraser: {
      int ai = doc_->annotationAt(page, toPage(page, pos));
      if (ai < 0) {
        emit statusMessage(tr("No annotation here"));
        return;
      }
      beginEdit();
      doc_->removeAnnotation(page, ai);
      if (page == selAnnotPage_) setAnnotSelection(-1, -1);  // the indices after it moved
      endEdit(page);
      return;
    }
    default:
      return;
  }
}

void PageView::editSelectedObjectText() {
  if (!doc_ || selObjPage_ < 0 || !selObjIsText_) return;
  QString cur;
  for (const auto& o : doc_->pageObjects(selObjPage_))
    if (o.index == selObjIndex_) cur = QString::fromStdString(o.text);
  bool ok = false;
  QString text = QInputDialog::getText(this, tr("Edit Text"), tr("Text:"), QLineEdit::Normal,
                                       cur, &ok);
  if (ok && text != cur) setSelectedObjectText(text);
}

void PageView::mouseDoubleClickEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  if (doc_ && tool_ == Tool::EditObject && selObjPage_ >= 0 && selObjIsText_)
    return editSelectedObjectText();
  if (!doc_ || tool_ != Tool::Select) return;
  QPoint pos = e->position().toPoint();
  int page = pageAt(pos);
  if (page < 0) return;
  PointF pt = toPage(page, pos);
  if (doc_->formHasFieldAt(page, pt)) return;
  int ai = doc_->annotationAt(page, pt);
  if (ai >= 0) editAnnotation(page, ai);
}

void PageView::contextMenuEvent(QContextMenuEvent* e) {
  QPoint pos = e->pos();  // viewport coordinates (QAbstractScrollArea forwards them)
  if (e->reason() != QContextMenuEvent::Mouse) {
    // Keyboard: at the selected text when it is in view, otherwise the middle of the view.
    pos = viewport()->rect().center();
    if (hasSelection())
      for (const RectF& r : doc_->textRects(selPage_, selStart_, selCount_)) {
        const QPoint c = toViewport(selPage_, r).center().toPoint();
        if (viewport()->rect().contains(c)) pos = c;
        break;
      }
  }
  e->accept();
  emit contextMenuRequested(pos, viewport()->mapToGlobal(pos));
}

void PageView::wheelEvent(QWheelEvent* e) {
  if (e->modifiers() & Qt::ControlModifier) {
    if (e->angleDelta().y() > 0)
      zoomIn();
    else if (e->angleDelta().y() < 0)
      zoomOut();
    e->accept();
    return;
  }
  QAbstractScrollArea::wheelEvent(e);
}

void PageView::keyPressEvent(QKeyEvent* e) {
  if (e->key() == Qt::Key_F10 && e->modifiers() == Qt::ShiftModifier) {  // Qt maps only the Menu key
    QContextMenuEvent ce(QContextMenuEvent::Keyboard, {}, mapToGlobal(QPoint()));
    return contextMenuEvent(&ce);
  }
  if (!doc_) return QAbstractScrollArea::keyPressEvent(e);
  if (formActive_) {
    int fwl = toFwlKey(e->key());
    int mods = 0;
    if (e->modifiers() & Qt::ShiftModifier) mods |= 1;
    if (e->modifiers() & Qt::ControlModifier) mods |= 2;
    if (e->key() == Qt::Key_Escape) {
      doc_->formKillFocus();
      formActive_ = false;
      invalidatePage(formPage_);
      return;
    }
    if (fwl >= 0) doc_->formKeyDown(formPage_, fwl, mods);
    if (fwl == 0x08 || fwl == 0x09 || fwl == 0x0D) {
      doc_->formChar(formPage_, uint32_t(fwl));
    } else if (!e->text().isEmpty() && !(e->modifiers() & Qt::ControlModifier)) {
      for (uint c : e->text().toUcs4())
        if (c >= 0x20) doc_->formChar(formPage_, c);
    }
    invalidatePage(formPage_);
    emit modified(formPage_);
    return;
  }
  if (e->key() == Qt::Key_Escape && (selObjPage_ >= 0 || hasSelectedAnnotation())) {
    selObjPage_ = selObjIndex_ = -1;
    setAnnotSelection(-1, -1);
    viewport()->update();
    return;
  }
  if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) {
    if (tool_ == Tool::EditObject && hasSelectedObject()) {
      deleteSelectedObject();
      return;
    }
    if (hasSelectedAnnotation()) {
      deleteSelectedAnnotation();
      return;
    }
  }
  if (e->matches(QKeySequence::Copy) && hasSelection()) {
    QApplication::clipboard()->setText(selectedText());
    return;
  }
  if (e->key() == Qt::Key_Home && e->modifiers() & Qt::ControlModifier) return goToPage(0);
  if (e->key() == Qt::Key_End && e->modifiers() & Qt::ControlModifier)
    return goToPage(int(layout_.size()) - 1);
  QAbstractScrollArea::keyPressEvent(e);
}

void PageView::inputMethodEvent(QInputMethodEvent* e) {
  if (formActive_ && doc_ && !e->commitString().isEmpty()) {
    for (uint c : e->commitString().toUcs4()) doc_->formChar(formPage_, c);
    invalidatePage(formPage_);
    emit modified(formPage_);
  }
  e->accept();
}

QVariant PageView::inputMethodQuery(Qt::InputMethodQuery q) const {
  if (q == Qt::ImEnabled) return formActive_;
  return QAbstractScrollArea::inputMethodQuery(q);
}

// ---------------------------------------------------------------- annotation selection (0.5)
void PageView::setAnnotSelection(int page, int index, bool placed) {
  if (index < 0) page = -1;
  const bool same = page == selAnnotPage_ && index == selAnnotIndex_;
  selAnnotPage_ = page;
  selAnnotIndex_ = page >= 0 ? index : -1;
  selAnnotCount_ = -1;  // counted again below
  refreshAnnotRect();
  viewport()->update();
  if (!same || placed) emit annotationSelected(selAnnotPage_, selAnnotIndex_, placed);
}

bool PageView::refreshAnnotRect() {
  selAnnotRect_ = {};
  if (!doc_ || selAnnotPage_ < 0) return true;
  const std::vector<AnnotInfo> list = doc_->annotations(selAnnotPage_);
  // Another count than at selection time: one was added or removed (maybe before it, which
  // moves its index to another annotation), so the index is not trusted any more.
  if (selAnnotCount_ < 0 || selAnnotCount_ == int(list.size()))
    for (const AnnotInfo& a : list)
      if (a.index == selAnnotIndex_) {
        selAnnotRect_ = a.rect.normalized();
        selAnnotCount_ = int(list.size());
        return true;
      }
  selAnnotPage_ = selAnnotIndex_ = selAnnotCount_ = -1;  // gone (e.g. after a page was rebuilt)
  return false;
}

int PageView::annotHandleAt(const QPoint& pos) {
  if (selAnnotPage_ < 0) return -1;
  const QRectF b = toViewport(selAnnotPage_, selAnnotRect_).adjusted(-3, -3, 3, 3);
  const QPointF corners[] = {b.topLeft(), b.topRight(), b.bottomRight(), b.bottomLeft()};
  for (int i = 0; i < 4; ++i)
    if (std::abs(pos.x() - corners[i].x()) <= 5 && std::abs(pos.y() - corners[i].y()) <= 5) return i;
  return b.contains(pos) ? 4 : -1;
}

RectF PageView::draggedAnnotRect(const QPoint& pos) {
  const int page = selAnnotPage_;
  if (page < 0 || annotDrag_ < 0) return selAnnotRect_;
  if (annotDrag_ == 4) {  // move
    const PointF a = toPage(page, pressPos_), b = toPage(page, pos);
    RectF r = selAnnotRect_;
    r.left += b.x - a.x, r.right += b.x - a.x, r.top += b.y - a.y, r.bottom += b.y - a.y;
    return r;
  }
  // Resize: the opposite corner stays. Done in view space, so rotated pages work too.
  const QRectF v = toViewport(page, selAnnotRect_);
  const QPointF corners[] = {v.topLeft(), v.topRight(), v.bottomRight(), v.bottomLeft()};
  const PointF fixed = toPage(page, corners[(annotDrag_ + 2) % 4]);
  const PointF moved = toPage(page, corners[annotDrag_] + QPointF(pos - pressPos_));
  RectF r = RectF{fixed.x, fixed.y, moved.x, moved.y}.normalized();
  if (r.width() < 4 || r.height() < 4) return selAnnotRect_;  // too small to grab again
  return r;
}

bool PageView::setSelectedAnnotationRect(const RectF& r) {
  if (!doc_ || selAnnotPage_ < 0) return false;
  const int page = selAnnotPage_, index = selAnnotIndex_;
  AnnotProps p;
  if (!doc_->annotProps(page, index, &p)) {
    emit statusMessage(tr("This annotation was not made with EasyPdf Editor tools and cannot be "
                          "moved here"));
    return false;
  }
  p.rect = r.normalized();
  std::string err;
  beginEdit();
  const bool ok = doc_->setAnnotProps(page, index, p, &err);
  endEdit(page);  // also refreshes the outline
  if (!ok) emit statusMessage(QString::fromStdString(err));
  emit annotationSelected(page, index, false);  // the panel reads the new values
  return ok;
}

AnnotProps PageView::newProps(Tool t, const QColor& c) const {
  AnnotProps p = PropertyPanel::toolDefaults(t);
  if (t == tool_) {  // the toolbar's colour and width (the window keeps them in step)
    p.color = color();
    p.width = strokeWidth_;
  }
  if (c.isValid()) p.color = {uint8_t(c.red()), uint8_t(c.green()), uint8_t(c.blue()), 255};
  return p;
}

void PageView::applyToolDefaults(int page, Tool t, const QColor& c) {
  const uint32_t fields = PropertyPanel::toolFields(t);
  if (!fields) return;
  const auto list = doc_->annotations(page);
  AnnotProps p;
  if (list.empty() || !doc_->annotProps(page, list.back().index, &p)) return;
  if (PropertyPanel::mergeStyle(&p, newProps(t, c), fields))
    doc_->setAnnotProps(page, list.back().index, p);
}

namespace {
// A first size for a new stamp around its text (the core may fit it more closely).
RectF stampRect(PointF c, const AnnotProps& p) {
  auto width = [&](const std::string& s, float size) {
    float w = 0;
    for (QChar ch : QString::fromStdString(s)) w += size * (ch.unicode() > 0x2e80 ? 1.0f : 0.62f);
    return w;
  };
  float w = std::max({width(p.text, p.fontSize), width(p.subText, p.fontSize * 0.5f), p.fontSize * 2}) +
            p.fontSize * 1.2f;
  float h = p.fontSize * (p.subText.empty() ? 1.9f : 2.6f);
  if (p.shape == StampShape::Circle || p.shape == StampShape::Triangle) w = h = std::max(w, h) * 1.35f;
  else if (p.shape == StampShape::Ellipse) w *= 1.3f, h *= 1.6f;
  return {c.x - w / 2, c.y + h / 2, c.x + w / 2, c.y - h / 2};
}
}  // namespace

int PageView::placeAnnot(int page, AnnotProps p, PointF center, const QString& title) {
  if (p.type == AnnotType::Stamp && !p.isTextBox) p.rect = stampRect(center, p);
  const QString text = QString::fromStdString(p.text + p.ringText + p.subText);
  if (p.fontFile.empty()) {  // Latin: the built-in font; otherwise the CJK font (or a warning)
    if (!fontFor(text, title, &p.fontFile)) return -1;
  }
  std::string err;
  beginEdit();
  int idx = doc_->addAnnot(page, p, &err);
  if (idx < 0) {  // a core without addAnnot for this kind: the 0.4 call, then the other values
    err.clear();
    const bool ok = p.isTextBox
                        ? doc_->addTextBox(page, p.rect, p.text, p.fontSize, p.color, p.fontFile, true, &err)
                        : doc_->addStamp(page, center, p.text, p.color, p.fontFile, p.fontSize, &err);
    if (ok) {
      idx = int(doc_->annotations(page).size()) - 1;
      AnnotProps q;
      if (doc_->annotProps(page, idx, &q) && PropertyPanel::mergeStyle(&q, p, q.fields))
        doc_->setAnnotProps(page, idx, q);
    }
  }
  endEdit(page);
  if (idx < 0) {
    QMessageBox::warning(this, title, QString::fromStdString(err));
    return -1;
  }
  setAnnotSelection(page, idx, true);
  return idx;
}
