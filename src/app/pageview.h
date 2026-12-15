#pragma once

#include <QAbstractScrollArea>
#include <QColor>
#include <QHash>
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QVector>

#include "easypdf/document.h"

class PageView : public QAbstractScrollArea {
  Q_OBJECT
 public:
  enum class Tool {
    Select, Hand, Highlight, Underline, StrikeOut, Ink, Rect, Ellipse, Note, Text, Image, Eraser
  };
  enum class FitMode { None, Width, Page };

  explicit PageView(QWidget* parent = nullptr);

  void setDocument(easypdf::Document* doc, bool keepPosition = false);
  easypdf::Document* document() const { return doc_; }

  void setTool(Tool t);
  Tool tool() const { return tool_; }
  void setAnnotColor(const QColor& c) { annotColor_ = c; }
  QColor annotColor() const { return annotColor_; }
  void setStrokeWidth(float w) { strokeWidth_ = w; }
  void setCjkFont(const QString& path) { cjkFont_ = path; }
  void setPendingImage(const QString& path) { pendingImage_ = path; }

  float zoom() const { return zoom_; }
  void setZoom(float z, FitMode fit = FitMode::None);
  FitMode fitMode() const { return fit_; }
  void zoomIn();
  void zoomOut();

  int currentPage() const;
  void goToPage(int page, float pageY = -1);

  // Search highlighting
  void setSearchHits(const std::vector<easypdf::SearchHit>& hits, int current);
  void clearSearch();

  QString selectedText() const;
  bool hasSelection() const { return selPage_ >= 0 && selCount_ > 0; }
  void clearSelection();
  bool hasSelectedAnnotation() const { return selAnnotPage_ >= 0; }
  void deleteSelectedAnnotation();

  // Coordinate helpers (viewport <-> PDF page space).
  easypdf::PointF toPage(int page, const QPointF& viewportPos);
  QPointF toViewport(int page, easypdf::PointF p);
  QRectF toViewport(int page, const easypdf::RectF& r);
  QRect pageRectInViewport(int page) const;

  void invalidatePage(int page);
  void invalidateAll();

 signals:
  void currentPageChanged(int page);
  void zoomChanged(float zoom);
  void aboutToModify();          // take an undo snapshot now
  void modified(int page);       // page content changed (-1 = all)
  void selectionChanged();
  void statusMessage(const QString& msg);

 protected:
  void paintEvent(QPaintEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void scrollContentsBy(int dx, int dy) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void mouseDoubleClickEvent(QMouseEvent*) override;
  void wheelEvent(QWheelEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void inputMethodEvent(QInputMethodEvent*) override;
  QVariant inputMethodQuery(Qt::InputMethodQuery q) const override;

 private:
  void relayout();
  int pageAt(const QPoint& viewportPos) const;
  QPixmap pagePixmap(int page);
  void updateTextSelection(const QPoint& pos);
  void commitMarkup();
  void beginEdit();
  void endEdit(int page);
  easypdf::Color color() const;

  easypdf::Document* doc_ = nullptr;
  Tool tool_ = Tool::Select;
  float zoom_ = 1.0f;
  FitMode fit_ = FitMode::Width;
  QVector<QRect> layout_;  // page rects in content coordinates (logical px)
  QSize contentSize_;
  QHash<int, QPixmap> cache_;
  QList<int> cacheOrder_;
  int lastReportedPage_ = -1;

  // interaction state
  bool dragging_ = false;
  QPoint pressPos_;
  QPoint lastPos_;
  int pressPage_ = -1;
  bool formActive_ = false;
  int formPage_ = -1;
  QVector<easypdf::PointF> inkPoints_;
  QVector<QPointF> inkViewport_;

  // text selection
  int selPage_ = -1, selAnchor_ = -1, selStart_ = 0, selCount_ = 0;
  // annotation selection
  int selAnnotPage_ = -1, selAnnotIndex_ = -1;

  std::vector<easypdf::SearchHit> hits_;
  int currentHit_ = -1;

  QColor annotColor_ = QColor(255, 220, 0);
  float strokeWidth_ = 2.0f;
  QString cjkFont_;
  QString pendingImage_;
};
