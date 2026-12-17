#pragma once

#include <QString>
#include <QWidget>
#include <vector>

class PageView;
class QMenu;

// Document rulers (View > Rulers): a strip along the top and the left of a PageView showing
// positions on the page under the mouse (or the current page), its top-left corner being 0,
// with a marker line at the cursor. Built only when switched on; each pane of a split has its
// own. Only the visible ticks are computed and painted, no widget per tick.
namespace ruler {

enum class Unit { Points, Millimetres, Centimetres, Inches };

struct Tick {
  double pos;     // px along the ruler
  int level;      // 0 = major (labelled), 1 = half, 2 = minor
  QString label;  // majors only
};

// The ticks of a ruler `length` px long whose zero (the page's edge) is at px `origin`, at
// `zoom` px per point: only those inside [0, length]. Majors are at least ~40 px apart.
std::vector<Tick> ticks(double origin, double length, double zoom, Unit unit);
double pointsPerUnit(Unit u);
QString unitSymbol(Unit u);  // "pt", "mm", "cm", "in"
QString unitName(Unit u);    // translated: "Points", "Millimetres", ...

// Unit of all rulers and of the Measure readout ("rulerUnit" in the settings; by default
// inches in the US, millimetres elsewhere). setUnit repaints every ruler.
Unit unit();
void setUnit(Unit u);
// "12.3 pt   4.3 mm   0.17 in", the ruler unit first (Measure tool).
QString measureText(float points);

// Rulers shown ("rulers" in the settings, off by default). setEnabled only records it:
// MainWindow attaches or detaches the views.
bool enabled();
void setEnabled(bool on);
// Adds rulers to `v` (once), removes them; apply() attaches when enabled, else does nothing.
void attach(PageView* v);
void detach(PageView* v);
void apply(PageView* v);
// The unit choices as radio items (the ruler's context menu, View > Ruler Units).
void addUnitActions(QMenu* m);

constexpr int kThickness = 18;

// One strip. Paints from its view's layout (never the document), so it is cheap to repaint.
// Positions (origin, marker, ticks) are in viewport coordinates.
class Ruler : public QWidget {
 public:
  Ruler(PageView* view, Qt::Orientation o);
  Qt::Orientation orientation() const { return o_; }
  // The page the origin belongs to and the origin itself, in ruler px.
  int originPage() const;
  double origin() const;
  std::vector<Tick> currentTicks() const;
  int marker() const { return marker_; }  // cursor position along the ruler, -1 = none
  // The mouse over the viewport (viewport coordinates; outside = none): moves the marker.
  void setHover(const QPoint& viewportPos);

 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void contextMenuEvent(QContextMenuEvent*) override;

 private:
  int offset() const;  // the top strip begins with the corner square (unit), kThickness wide
  PageView* view_;
  Qt::Orientation o_;
  int marker_ = -1;
  QPoint hover_{-1, -1};
  int lastPage_ = -2;  // origin page of the last full repaint
};

// The rulers of `v` (nullptr when it has none).
Ruler* of(const PageView* v, Qt::Orientation o);

}  // namespace ruler
