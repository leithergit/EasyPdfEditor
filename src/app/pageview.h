#pragma once

#include <QAbstractScrollArea>
#include <QColor>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QPolygonF>
#include <QTimer>
#include <QVector>

#include "easypdf/document.h"

namespace easypdf { struct AnnotProps; }

// Find-bar state. A new query, or the first step after reset() (new document, undo, transform),
// searches the document again; later steps cycle through the hits.
struct TextSearch {
  std::vector<easypdf::SearchHit> hits;
  int index = -1;
  QString query;
  void reset() { hits.clear(); index = -1; query.clear(); }
  // A new search starts at the first hit on or after `fromPage`. Returns the hit index, -1 = none.
  int step(easypdf::Document& doc, const QString& q, bool forward, int fromPage);
};

// What the selection handles act on (0.7.1), in page space: an annotation or an image.
struct SelFrame {
  enum Kind { Box, Rotatable, Line };
  Kind kind = Box;
  easypdf::RectF box;       // Box: /Rect; Rotatable: the unrotated box (top > bottom)
  float rot = 0;            // degrees, counter-clockwise about the box centre
  easypdf::PointF a, b;     // Line: its two ends
  bool locked = false;      // shown, but not moved, resized, rotated or deleted
  bool moveOnly = false;    // no handles (e.g. a mirrored image)
};

class PageView : public QAbstractScrollArea {
  Q_OBJECT
 public:
  // Performance log: note how long after `startUs` (perf::nowUs()) the next paint ends. -1: off.
  void notePaintAfter(long long startUs) { paintNoteUs_ = startUs; }

  enum class Tool {
    Select, Hand, Highlight, Underline, StrikeOut, Squiggly, Ink, Rect, Ellipse, Line, Arrow,
    Note, Text, TextBox, Stamp, Link, Image, Eraser, Redact, Crop, Measure, EditObject, FormField
  };
  Q_ENUM(Tool)
  enum class FitMode { None, Width, Page };

  explicit PageView(QWidget* parent = nullptr);

  // keepPosition: stay where the view is (also across setDocument(nullptr, true), which only
  // detaches the old document).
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
  int selectionPage() const { return hasSelection() ? selPage_ : -1; }
  void clearSelection();
  // Marks up the selected text (Highlight / Underline / StrikeOut / Squiggly) in colour `c`
  // (invalid: the tool's default colour), with an optional comment; the selection goes.
  // False when nothing is selected.
  bool markupSelection(easypdf::AnnotType type, const QColor& c, const QString& comment = {});
  void redactSelection();  // marks the selected text for redaction (applied later)
  bool hasSelectedAnnotation() const { return selAnnotPage_ >= 0; }
  bool hasSelectedImage() const { return selImage_ && selObjPage_ >= 0; }
  const SelFrame& selectionFrame() const { return frame_; }
  // Locks / unlocks the selected annotation (0.7.1); a locked one can't be moved or deleted.
  bool setSelectedAnnotationLocked(bool locked);
  void selectAnnotation(int page, int index);  // index from Document::annotationAt
  void deleteSelectedAnnotation();
  void editAnnotation(int page, int index);    // asks for its comment

  // Tool actions (the mouse handlers ask for input, then call these; tests call them directly).
  bool addTextBox(int page, const easypdf::RectF& r, const QString& text, float fontSize = 12);
  bool addStamp(int page, easypdf::PointF center, const QString& text);
  bool addLink(int page, const easypdf::RectF& r, const QString& url);
  // Note, Text, TextBox and Stamp tools: asks for the text and places it as a click (a = b) or
  // drag from a to b (viewport points) would. `c` overrides the colour for this one item.
  void placeAt(Tool t, int page, const QPoint& a, const QPoint& b, const QColor& c = {});
  bool cropPages(int page, const easypdf::RectF& r, bool allPages);
  // Redaction marks: collected with the Redact tool (or search), applied in one go.
  void addRedactMark(int page, const easypdf::RectF& r);
  void addRedactMarks(const std::vector<easypdf::SearchHit>& hits);
  // Takes back marks added by addRedactMarks (one equal mark per rect; other marks stay).
  void removeRedactMarks(const std::vector<easypdf::SearchHit>& hits);
  int redactionCount() const;
  void clearRedactions();
  int applyRedactions();  // objects removed or changed, -1 on failure
  // Edit Object tool: the selected page object.
  bool selectObjectAt(int page, easypdf::PointF p);
  bool hasSelectedObject() const { return selObjPage_ >= 0; }
  easypdf::RectF selectedObjectBounds() const { return selObjBounds_; }
  bool moveSelectedObject(float dx, float dy);
  bool deleteSelectedObject();
  bool setSelectedObjectText(const QString& text);
  void editSelectedObjectText();  // asks for the new text of the selected text object
  // Measure tool: last measured distance in points; label "12.3 pt  4.3 mm  0.17 in", the
  // ruler unit first (ruler::measureText).
  float lastMeasurement() const { return lastMeasure_; }
  static QString measureLabel(float points);

  // Display.
  void setNightMode(bool on);
  bool nightMode() const { return night_; }
  void setFacingPages(bool on);
  bool facingPages() const { return facing_; }
  // BGRA page image -> QImage (deep copy); `invert` = night mode (brightness inverted, hue kept).
  static QImage toQImage(const easypdf::Image& img, bool invert = false);
  // Night mode, in place; the rects in `keep` (pixels: photos, pictures) keep their colours.
  static void invertBrightness(QImage* image, const QVector<QRect>& keep = {});
  // A rendered page or thumbnail (opaque) without a copy: the QImage keeps img's pixels. RGB32,
  // so QPixmap::fromImage takes it as it is (ARGB32 would be converted, pixel by pixel).
  static QImage toPageImage(easypdf::Image&& img, bool invert = false,
                            const QVector<QRect>& keep = {});
  // True when the built-in Helvetica can show `s` (Latin-1 only); otherwise a CJK font is needed.
  static bool isLatin(const QString& s);

  // Coordinate helpers (viewport <-> PDF page space).
  easypdf::PointF toPage(int page, const QPointF& viewportPos);
  QPointF toViewport(int page, easypdf::PointF p);
  QRectF toViewport(int page, const easypdf::RectF& r);
  QRect pageRectInViewport(int page) const;
  int pageAt(const QPoint& viewportPos) const;  // -1 = outside the pages

  void invalidatePage(int page);
  void invalidateAll();
  // Rendered pages held (at most 24 and 64 MB while shown, more only if that many are on
  // screen; a hidden view keeps only the pages it showed,
  // so tabs in the background cost about one screenful each).
  int cachedPages() const { return int(cache_.size()); }
  qint64 cachedBytes() const;  // pixels held by those pages
  // Parsed pages (PDFium) are dropped after a paint once more than this many are loaded,
  // keeping the visible ones +-2 and those holding a selection, form focus or search hit.
  static constexpr int kMaxLoadedPages = 32;
  void trimLoadedPages();
  // 0.5: Document::reloadIfOverBudget, then easypdf::releaseFreeMemory() once nothing has been
  // reloaded for a second (at once, the next pages of a scan would fault in fresh memory).
  static bool reloadIfOverBudget(easypdf::Document* doc);
  static void scheduleMemoryRelease();
  // Pages this view needs parsed: the visible ones +-2 and those holding its state.
  void pinnedPages(std::vector<int>* keep) const;
  // Split view: the other view on the same document. Trimming keeps its pinned pages too, and
  // form repaints reach both. nullptr = no split.
  void setPeer(PageView* v);
  PageView* peer() const { return peer_; }
  bool typingInForm() const { return formActive_; }  // a form field has the focus
  // Room for rulers along the top and left (ruler.h); 0 = none.
  void setRulerMargins(int px) { setViewportMargins(px, px, 0, 0); }

  // ---- Annotation selection (0.5, Properties panel). Kept as page + index, so it survives
  // page trimming; each tab's view keeps its own.
  int selectedAnnotPage() const { return selAnnotPage_; }
  int selectedAnnotIndex() const { return selAnnotIndex_; }
  easypdf::RectF selectedAnnotRect() const { return selAnnotRect_; }
  // Moves / resizes the selected annotation (drag on it or its corner handles). False when
  // nothing is selected or EasyPdf can't edit it.
  bool setSelectedAnnotationRect(const easypdf::RectF& r);
  // Properties of a new annotation made with tool `t`: the Properties panel's defaults, with
  // the window's colour and line width when `t` is the active tool; `c` overrides the colour.
  easypdf::AnnotProps newProps(Tool t, const QColor& c = {}) const;

 signals:
  void currentPageChanged(int page);
  void zoomChanged(float zoom);
  void aboutToModify();          // take an undo snapshot now
  void modified(int page);       // page content changed (-1 = all)
  void selectionChanged();
  void statusMessage(const QString& msg);
  // Crop and FormField tools: a rectangle (page space) was dragged; the window decides.
  void rectDrawn(PageView::Tool tool, int page, easypdf::RectF r);
  // Right click, Menu key or Shift+F10 (then at the selection, or the view's centre).
  void contextMenuRequested(const QPoint& viewportPos, const QPoint& globalPos);
  // The selected annotation changed (index -1: none). `placed`: it was just added by a click.
  void annotationSelected(int page, int index, bool placed);

 protected:
  void paintEvent(QPaintEvent*) override;
  void paintPages(QPaintEvent*);
  void resizeEvent(QResizeEvent*) override;
  void hideEvent(QHideEvent*) override;
  void scrollContentsBy(int dx, int dy) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void mouseDoubleClickEvent(QMouseEvent*) override;
  void wheelEvent(QWheelEvent*) override;
  bool event(QEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void contextMenuEvent(QContextMenuEvent*) override;
  void inputMethodEvent(QInputMethodEvent*) override;
  QVariant inputMethodQuery(Qt::InputMethodQuery q) const override;

 private:
  long long paintNoteUs_ = -1;
  void relayout();
  // 0.7.6: big files (Document::lazyPageSizes) lay out unread pages at the first page's size.
  // This reads the pages on screen first, then the rest a slice at a time, and lays the pages
  // out again with the page at the top of the view kept where it is.
  void readSomeSizes();
  void relayoutKeepingView();
  void viewAnchor(int* page, float* frac) const;
  void scrollToAnchor(int page, float frac);
  bool sizeKnown(int page) const { return doc_->knownPageSize(page, {-1, -1}).width >= 0; }
  // Pages whose rects may meet content rows [top, bottom): [*first, *last), by binary search.
  void pagesInRows(int top, int bottom, int* first, int* last) const;
  QPixmap pagePixmap(int page);
  void updateTextSelection(const QPoint& pos);
  void beginEdit();
  void endEdit(int page);
  easypdf::Color color() const;
  // Font file for `text`: empty = built-in Helvetica. False (after a warning) when none fits.
  bool fontFor(const QString& text, const QString& title, std::string* font);
  easypdf::RectF dragRect(int page, const QPoint& a, const QPoint& b);
  void refreshSelectedObject();
  void installFormCallback();
  // ---- annotation selection / placement (0.5)
  void setAnnotSelection(int page, int index, bool placed = false);
  bool refreshAnnotRect();  // false: the selected annotation is gone (selection cleared)
  // Handle under pos: 0-3 corners (TL, TR, BR, BL), 4 body, 5 rotate, 6 / 7 line ends, -1 none.
  int annotHandleAt(const QPoint& pos);
  int framePage() const;  // page of the selected annotation or image, -1 none
  void loadImageFrame();
  SelFrame draggedFrame(const QPoint& pos) const;  // while moving / resizing / rotating
  QPolygonF framePolygon(int page, const SelFrame& f, qreal grow) const;  // viewport
  QPointF rotateHandle(int page, const QPolygonF& poly) const;
  bool applyFrame(const SelFrame& f);
  // The newest annotation on `page` (just added by tool `t`) gets the panel's other defaults
  // (fill, line style, ends, opacity...), when the core can edit it.
  void applyToolDefaults(int page, Tool t, const QColor& c = {});  // c: colour override
  // Adds a text box or stamp from `p` (Document::addAnnot, else the 0.4 calls) and selects it.
  int placeAnnot(int page, easypdf::AnnotProps p, easypdf::PointF center, const QString& title);

  easypdf::Document* doc_ = nullptr;
  Tool tool_ = Tool::Select;
  float zoom_ = 1.0f;
  FitMode fit_ = FitMode::Width;
  QVector<QRect> layout_;  // page rects in content coordinates (logical px)
  QSize contentSize_;
  int maxPageH_ = 0;  // tallest page rect in layout_
  QTimer sizeTimer_;    // readSomeSizes
  int sizeCursor_ = 0;  // next page it reads in file order
  bool layoutStale_ = false;  // sizes read that the layout does not show yet
  qint64 laidOutMs_ = 0;      // when relayoutKeepingView last ran (sizeClock_)
  bool trimQueued_ = false;
  bool reloadQueued_ = false;  // Document::reloadIfOverBudget after this paint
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
  int selAnnotCount_ = -1;  // annotations on that page when it was selected
  easypdf::RectF selAnnotRect_;
  int annotDrag_ = -1;     // handle being dragged (see annotHandleAt)
  SelFrame frame_;         // of the selected annotation or image
  Qt::KeyboardModifiers dragMods_;
  bool selImage_ = false;  // selObj* is an image or added text picked with the Select tool
  int pendingAnnot_ = -1;  // annotation under a press that also hit text: a click selects it
  int pendingObj_ = -1;    // added text under a press: a click picks it, a drag selects text
  void pickObject(int page, int index);
  // page object selection (Edit Object tool)
  int selObjPage_ = -1, selObjIndex_ = -1;
  easypdf::RectF selObjBounds_;
  bool selObjIsText_ = false;
  QHash<int, QVector<easypdf::RectF>> redactMarks_;
  float lastMeasure_ = 0;
  bool night_ = false, facing_ = false;

  std::vector<easypdf::SearchHit> hits_;
  int currentHit_ = -1;

  QColor annotColor_ = QColor(255, 220, 0);
  float strokeWidth_ = 2.0f;
  QString cjkFont_;
  QString pendingImage_;
  QPointer<PageView> peer_;
};
