#include "pageview.h"

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QInputDialog>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QWheelEvent>
#include <QtMath>

using namespace easypdf;

namespace {
constexpr int kMargin = 16;
constexpr int kSpacing = 12;
constexpr int kCacheSize = 24;

bool isLatin(const QString& s) {
  for (QChar c : s)
    if (c.unicode() > 0xFF) return false;
  return true;
}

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
  selAnnotPage_ = selAnnotIndex_ = -1;
  formActive_ = false;
  hits_.clear();
  currentHit_ = -1;
  if (doc_) {
    doc_->onFormInvalidate = [this](int page) { invalidatePage(page); };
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
  switch (t) {
    case Tool::Hand: viewport()->setCursor(Qt::OpenHandCursor); break;
    case Tool::Select:
    case Tool::Highlight:
    case Tool::Underline:
    case Tool::StrikeOut: viewport()->setCursor(Qt::IBeamCursor); break;
    case Tool::Eraser: viewport()->setCursor(Qt::PointingHandCursor); break;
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
  if (fit_ == FitMode::Width) {
    zoom_ = qBound(0.1f, (vw - 2 * kMargin) / maxW, 8.0f);
  } else if (fit_ == FitMode::Page) {
    zoom_ = qBound(0.1f, std::min((vw - 2 * kMargin) / maxW, (vh - 2 * kMargin) / maxH), 8.0f);
  }
  int contentW = std::max(vw, int(maxW * zoom_) + 2 * kMargin);
  int y = kMargin;
  for (int i = 0; i < n; ++i) {
    SizeF s = doc_->pageSize(i);
    int w = int(std::lround(s.width * zoom_)), h = int(std::lround(s.height * zoom_));
    layout_.push_back(QRect((contentW - w) / 2, y, w, h));
    y += h + kSpacing;
  }
  contentSize_ = QSize(contentW, y - kSpacing + kMargin);
  verticalScrollBar()->setPageStep(vh);
  horizontalScrollBar()->setPageStep(vw);
  verticalScrollBar()->setRange(0, std::max(0, contentSize_.height() - vh));
  horizontalScrollBar()->setRange(0, std::max(0, contentSize_.width() - vw));
}

QRect PageView::pageRectInViewport(int page) const {
  if (page < 0 || page >= layout_.size()) return {};
  return layout_[page].translated(-horizontalScrollBar()->value(), -verticalScrollBar()->value());
}

int PageView::pageAt(const QPoint& pos) const {
  for (int i = 0; i < layout_.size(); ++i)
    if (pageRectInViewport(i).contains(pos)) return i;
  return -1;
}

int PageView::currentPage() const {
  if (layout_.isEmpty()) return -1;
  int y = verticalScrollBar()->value() + viewport()->height() / 3;
  for (int i = 0; i < layout_.size(); ++i)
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

QPixmap PageView::pagePixmap(int page) {
  auto it = cache_.find(page);
  if (it != cache_.end()) {
    cacheOrder_.removeOne(page);
    cacheOrder_.append(page);
    return it.value();
  }
  const qreal dpr = devicePixelRatioF();
  Image img = doc_->renderPage(page, float(zoom_ * dpr));
  QImage qi(img.pixels.data(), img.width, img.height, img.stride, QImage::Format_ARGB32);
  QPixmap pm = QPixmap::fromImage(qi.copy());
  pm.setDevicePixelRatio(dpr);
  cache_.insert(page, pm);
  cacheOrder_.append(page);
  while (cacheOrder_.size() > kCacheSize) cache_.remove(cacheOrder_.takeFirst());
  return pm;
}

void PageView::invalidatePage(int page) {
  if (page < 0) {
    invalidateAll();
    return;
  }
  cache_.remove(page);
  cacheOrder_.removeOne(page);
  viewport()->update();
}

void PageView::invalidateAll() {
  cache_.clear();
  cacheOrder_.clear();
  relayout();
  viewport()->update();
}

void PageView::paintEvent(QPaintEvent*) {
  QPainter p(viewport());
  p.fillRect(viewport()->rect(), QColor(0x52, 0x56, 0x5c));
  if (!doc_) {
    p.setPen(QColor(220, 220, 220));
    p.drawText(viewport()->rect(), Qt::AlignCenter,
               tr("Open a PDF (Ctrl+O) or drop a file here"));
    return;
  }
  const QRect vr = viewport()->rect();
  for (int i = 0; i < layout_.size(); ++i) {
    QRect r = pageRectInViewport(i);
    if (!r.intersects(vr)) continue;
    p.fillRect(r.translated(3, 3), QColor(0, 0, 0, 70));
    p.drawPixmap(r.topLeft(), pagePixmap(i));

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
    // Selected annotation
    if (selAnnotPage_ == i) {
      auto list = doc_->annotations(i);
      for (const auto& a : list)
        if (a.index == selAnnotIndex_) {
          p.setPen(QPen(QColor(30, 110, 255), 1.5, Qt::DashLine));
          p.setBrush(Qt::NoBrush);
          p.drawRect(toViewport(i, a.rect).adjusted(-3, -3, 3, 3));
        }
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
    }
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

void PageView::commitMarkup() {
  if (!hasSelection()) {
    emit statusMessage(tr("Drag across text to mark it up"));
    return;
  }
  AnnotType t = tool_ == Tool::Highlight   ? AnnotType::Highlight
                : tool_ == Tool::Underline ? AnnotType::Underline
                                           : AnnotType::StrikeOut;
  auto rects = doc_->textRects(selPage_, selStart_, selCount_);
  int page = selPage_;
  beginEdit();
  doc_->addMarkup(page, t, rects, color());
  clearSelection();
  endEdit(page);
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

void PageView::clearSearch() {
  hits_.clear();
  currentHit_ = -1;
  viewport()->update();
}

void PageView::deleteSelectedAnnotation() {
  if (selAnnotPage_ < 0) return;
  int page = selAnnotPage_;
  beginEdit();
  doc_->removeAnnotation(page, selAnnotIndex_);
  selAnnotPage_ = selAnnotIndex_ = -1;
  endEdit(page);
}

void PageView::mousePressEvent(QMouseEvent* e) {
  if (!doc_) return;
  setFocus();
  pressPos_ = lastPos_ = e->position().toPoint();
  pressPage_ = pageAt(pressPos_);
  if (e->button() != Qt::LeftButton) return;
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
      int ai = doc_->annotationAt(pressPage_, pt);
      int ci = doc_->charIndexAt(pressPage_, pt, 4.f / zoom_ + 1);
      clearSelection();
      selAnnotPage_ = selAnnotIndex_ = -1;
      if (ci >= 0) {
        selPage_ = pressPage_;
        selAnchor_ = ci;
      } else if (ai >= 0) {
        selAnnotPage_ = pressPage_;
        selAnnotIndex_ = ai;
        emit statusMessage(tr("Annotation selected - press Delete to remove, double-click to edit"));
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
    case Tool::StrikeOut: {
      clearSelection();
      selPage_ = pressPage_;
      selAnchor_ = doc_->charIndexAt(pressPage_, pt, 8.f / zoom_ + 2);
      return;
    }
    case Tool::Ink:
      inkPoints_ = {pt};
      inkViewport_ = {e->position()};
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
        if (doc_->formHasFieldAt(pg, pt))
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
      if (selPage_ >= 0 && selAnchor_ < 0) {
        int ci = doc_->charIndexAt(selPage_, toPage(selPage_, pos), 8.f / zoom_ + 2);
        if (ci >= 0) selAnchor_ = ci;
      }
      updateTextSelection(pos);
      return;
    case Tool::Highlight:
    case Tool::Underline:
    case Tool::StrikeOut:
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
    case Tool::Rect:
    case Tool::Ellipse:
      viewport()->update();
      return;
    default:
      return;
  }
}

void PageView::mouseReleaseEvent(QMouseEvent* e) {
  if (!doc_ || !dragging_) return;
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
      if (click && selCount_ <= 1) clearSelection();
      emit selectionChanged();
      return;
    case Tool::Highlight:
    case Tool::Underline:
    case Tool::StrikeOut:
      commitMarkup();
      return;
    case Tool::Ink:
      if (inkPoints_.size() > 1) {
        beginEdit();
        doc_->addInk(page, {std::vector<PointF>(inkPoints_.begin(), inkPoints_.end())}, color(),
                     strokeWidth_);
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
      doc_->addShape(page, tool_ == Tool::Rect ? AnnotType::Square : AnnotType::Circle,
                     {a.x, a.y, b.x, b.y}, color(), strokeWidth_);
      endEdit(page);
      return;
    }
    case Tool::Note: {
      bool ok = false;
      QString text = QInputDialog::getMultiLineText(this, tr("Add Note"), tr("Comment:"), {}, &ok);
      if (!ok || text.isEmpty()) return;
      beginEdit();
      doc_->addNote(page, toPage(page, pressPos_), text.toStdString(), {255, 220, 0, 255},
                    qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME")).toStdString());
      endEdit(page);
      return;
    }
    case Tool::Text: {
      bool ok = false;
      QString text = QInputDialog::getText(this, tr("Add Text"), tr("Text:"), QLineEdit::Normal,
                                           {}, &ok);
      if (!ok || text.isEmpty()) return;
      static int size = 14;
      size = QInputDialog::getInt(this, tr("Add Text"), tr("Font size (pt):"), size, 4, 400, 1, &ok);
      if (!ok) return;
      std::string font;
      if (!isLatin(text)) {
        if (cjkFont_.isEmpty()) {
          QMessageBox::warning(this, tr("Add Text"),
                               tr("No TrueType CJK font was found on this system. Choose one in "
                                  "Tools > Text Font."));
          return;
        }
        font = cjkFont_.toStdString();
      }
      // The click marks the top-left of the text; convert to a baseline.
      PointF base = toPage(page, QPointF(pressPos_) + QPointF(0, size * 0.8 * zoom_));
      std::string err;
      beginEdit();
      bool done = doc_->addText(page, base, text.toStdString(), float(size), color(), font,
                                90.f * doc_->pageRotation(page), &err);
      endEdit(page);
      if (!done) QMessageBox::warning(this, tr("Add Text"), QString::fromStdString(err));
      return;
    }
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
      endEdit(page);
      return;
    }
    default:
      return;
  }
}

void PageView::mouseDoubleClickEvent(QMouseEvent* e) {
  if (!doc_ || tool_ != Tool::Select) return;
  QPoint pos = e->position().toPoint();
  int page = pageAt(pos);
  if (page < 0) return;
  PointF pt = toPage(page, pos);
  if (doc_->formHasFieldAt(page, pt)) return;
  int ai = doc_->annotationAt(page, pt);
  if (ai < 0) return;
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
  if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) {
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
