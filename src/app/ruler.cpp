#include "ruler.h"

#include <QActionGroup>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QScrollBar>
#include <QSettings>

#include <cmath>

#include "pageview.h"
#include "theme.h"

namespace ruler {
namespace {

const char* const kSymbols[] = {"pt", "mm", "cm", "in"};
int g_unit = -1;     // Unit, -1 = not read from the settings yet
int g_enabled = -1;  // bool, -1 = not read yet

QString tr(const char* s) { return QCoreApplication::translate("Ruler", s); }

struct Colors {
  QColor bg, page, tick, text, border, accent;
};
Colors colors() {
  if (theme::isDark())
    return {QColor(0x25, 0x25, 0x27), QColor(0x33, 0x33, 0x36), QColor(0x98, 0x98, 0x9d),
            QColor(0xc7, 0xc7, 0xcc), QColor(0x3a, 0x3a, 0x3d), QColor(0x0a, 0x84, 0xff)};
  return {QColor(0xf2, 0xf2, 0xf5), QColor(0xff, 0xff, 0xff), QColor(0x8e, 0x8e, 0x93),
          QColor(0x3a, 0x3a, 0x3c), QColor(0xd2, 0xd2, 0xd7), QColor(0x00, 0x7a, 0xff)};
}

void popupUnits(QWidget* w, const QPoint& global) {
  QMenu m(w);
  addUnitActions(&m);
  m.exec(global);
}

// The rulers of one view: owns the two strips, places them in the view's margins and follows
// the mouse over the viewport. The top strip also covers the corner, where it shows the unit.
class RulerSet : public QObject {
 public:
  explicit RulerSet(PageView* v) : QObject(v), view_(v), viewport_(v->viewport()) {
    setObjectName(QStringLiteral("easypdfRulers"));
    top_ = new Ruler(v, Qt::Horizontal);
    left_ = new Ruler(v, Qt::Vertical);
    viewport_->installEventFilter(this);
  }
  // Also runs while the view dies, after its viewport (an older sibling) is gone: guarded.
  ~RulerSet() override {
    if (viewport_) viewport_->removeEventFilter(this);
    delete top_.data();
    delete left_.data();
  }
  void place() {
    const QRect g = viewport_->geometry();
    top_->setGeometry(g.left() - kThickness, g.top() - kThickness, g.width() + kThickness, kThickness);
    left_->setGeometry(g.left() - kThickness, g.top(), kThickness, g.height());
    for (Ruler* r : {top_, left_}) {
      r->raise();
      r->show();
    }
  }
  void repaintAll() {
    top_->update();
    left_->update();
  }
  QPointer<Ruler> top_, left_;

 protected:
  bool eventFilter(QObject*, QEvent* e) override {
    switch (e->type()) {
      case QEvent::Resize:
      case QEvent::Move: place(); break;
      case QEvent::MouseMove: hover(static_cast<QMouseEvent*>(e)->position().toPoint()); break;
      case QEvent::Leave: hover({-1, -1}); break;
      case QEvent::Paint: {  // scrolled, zoomed, relaid out: repaint when the origin moved
        const int page = top_->originPage();
        const QRect r = view_->pageRectInViewport(page);
        const QPoint key = r.topLeft();
        if (page != lastPage_ || key != lastOrigin_ || r.size() != lastSize_) {
          lastPage_ = page;
          lastOrigin_ = key;
          lastSize_ = r.size();
          top_->update();
          left_->update();
        }
        break;
      }
      default: break;
    }
    return false;
  }

 private:
  void hover(const QPoint& p) {
    top_->setHover(p);
    left_->setHover(p);
  }
  PageView* view_;
  QPointer<QWidget> viewport_;
  int lastPage_ = -2;
  QPoint lastOrigin_;
  QSize lastSize_;
};

RulerSet* setOf(const PageView* v) {
  return v ? static_cast<RulerSet*>(v->findChild<QObject*>(QStringLiteral("easypdfRulers"),
                                                          Qt::FindDirectChildrenOnly))
           : nullptr;
}

// Keeps the view on its page while the rulers take or give back room.
void keepPage(PageView* v, bool on) {
  const int page = v->document() ? v->currentPage() : -1;
  v->setRulerMargins(on ? kThickness : 0);
  if (page >= 0) v->goToPage(page);
}

}  // namespace

double pointsPerUnit(Unit u) {
  switch (u) {
    case Unit::Points: return 1.0;
    case Unit::Millimetres: return 72.0 / 25.4;
    case Unit::Centimetres: return 72.0 / 2.54;
    case Unit::Inches: return 72.0;
  }
  return 1.0;
}

QString unitSymbol(Unit u) { return QLatin1String(kSymbols[int(u)]); }

QString unitName(Unit u) {
  switch (u) {
    case Unit::Points: return tr("Points");
    case Unit::Millimetres: return tr("Millimetres");
    case Unit::Centimetres: return tr("Centimetres");
    case Unit::Inches: return tr("Inches");
  }
  return {};
}

std::vector<Tick> ticks(double origin, double length, double zoom, Unit u) {
  std::vector<Tick> out;
  const double ppu = zoom * pointsPerUnit(u);  // px per unit
  if (!(ppu > 0) || !(length > 0) || !std::isfinite(origin)) return out;
  constexpr double kMinMajor = 40, kMinMinor = 5;  // px
  // Major step: the smallest 1-2-5 step (inches: also 1/8, 1/4, 1/2) at least kMinMajor wide.
  double step = 0;
  int lead = 1;
  if (u == Unit::Inches)
    for (double s : {0.125, 0.25, 0.5})
      if (s * ppu >= kMinMajor) {
        step = s;
        break;
      }
  for (double mag = u == Unit::Inches ? 1 : 0.01; !step && mag < 1e9; mag *= 10)
    for (int m : {1, 2, 5})
      if (m * mag * ppu >= kMinMajor) {
        step = m * mag;
        lead = m;
        break;
      }
  if (!step) return out;
  // Minor ticks: the finest subdivision whose ticks stay kMinMinor apart.
  static const int kInch[] = {8, 4, 2, 0}, kOne[] = {10, 5, 2, 0}, kTwo[] = {4, 2, 0},
                   kFive[] = {5, 0};
  const int* subs = u == Unit::Inches ? (step >= 1 && lead == 1 ? kInch : kTwo)
                    : lead == 1      ? kOne
                    : lead == 2      ? kTwo
                                     : kFive;
  int sub = 1;
  for (const int* s = subs; *s; ++s)
    if (step / *s * ppu >= kMinMinor) {
      sub = *s;
      break;
    }
  const double minor = step / sub, minorPx = minor * ppu;
  const long long i0 = (long long)std::ceil((0 - origin) / minorPx - 1e-9);
  const long long i1 = (long long)std::floor((length - origin) / minorPx + 1e-9);
  if (i1 < i0 || i1 - i0 > 20000) return out;
  int decimals = 0;  // enough to show the major step exactly (0.125 in: 3)
  for (double s = step; decimals < 3 && std::abs(s - std::round(s)) > 1e-9; s *= 10) ++decimals;
  out.reserve(size_t(i1 - i0 + 1));
  for (long long i = i0; i <= i1; ++i) {
    const int k = int(((i % sub) + sub) % sub);
    Tick t{origin + double(i) * minorPx, k == 0 ? 0 : (sub % 2 == 0 && k == sub / 2) ? 1 : 2, {}};
    if (k == 0) {
      t.label = QString::number(double(i / sub) * step, 'f', decimals);
      if (decimals) {  // "0.50" -> "0.5", "1.000" -> "1"
        while (t.label.endsWith(QLatin1Char('0'))) t.label.chop(1);
        if (t.label.endsWith(QLatin1Char('.'))) t.label.chop(1);
      }
      if (t.label == QLatin1String("-0")) t.label = QStringLiteral("0");
    }
    out.push_back(std::move(t));
  }
  return out;
}

Unit unit() {
  if (g_unit < 0) {
    QSettings s;
    const QString v = s.value(QStringLiteral("rulerUnit")).toString();
    g_unit = QLocale::system().measurementSystem() == QLocale::ImperialUSSystem
                 ? int(Unit::Inches)
                 : int(Unit::Millimetres);
    for (int i = 0; i < 4; ++i)
      if (v == QLatin1String(kSymbols[i])) g_unit = i;
  }
  return Unit(g_unit);
}

void setUnit(Unit u) {
  g_unit = int(u);
  QSettings().setValue(QStringLiteral("rulerUnit"), unitSymbol(u));
  for (QWidget* top : QApplication::topLevelWidgets())
    for (PageView* v : top->findChildren<PageView*>())
      if (RulerSet* s = setOf(v)) s->repaintAll();
}

QString measureText(float pt) {
  const Unit first = unit();
  QStringList parts;
  auto add = [&](Unit x) {
    const int dec = x == Unit::Points || x == Unit::Millimetres ? 1 : 2;
    parts << QString::number(pt / pointsPerUnit(x), 'f', dec) + QLatin1Char(' ') + unitSymbol(x);
  };
  add(first);
  for (Unit x : {Unit::Points, Unit::Millimetres, Unit::Inches})
    if (x != first && !(x == Unit::Millimetres && first == Unit::Centimetres)) add(x);
  return parts.join(QStringLiteral("   "));
}

bool enabled() {
  if (g_enabled < 0) g_enabled = QSettings().value(QStringLiteral("rulers")).toBool();
  return g_enabled;
}

void setEnabled(bool on) {
  g_enabled = on;
  QSettings().setValue(QStringLiteral("rulers"), on);
}

void attach(PageView* v) {
  if (!v || setOf(v)) return;
  auto* s = new RulerSet(v);
  keepPage(v, true);
  s->place();
}

void detach(PageView* v) {
  RulerSet* s = setOf(v);
  if (!s) return;
  delete s;
  keepPage(v, false);
}

void apply(PageView* v) {
  if (enabled()) attach(v);
}

void addUnitActions(QMenu* m) {
  auto* group = new QActionGroup(m);
  for (Unit u : {Unit::Points, Unit::Millimetres, Unit::Centimetres, Unit::Inches}) {
    QAction* a = m->addAction(unitName(u));
    a->setCheckable(true);
    a->setChecked(u == unit());
    group->addAction(a);
    QObject::connect(a, &QAction::triggered, m, [u] { setUnit(u); });
  }
}

Ruler* of(const PageView* v, Qt::Orientation o) {
  RulerSet* s = setOf(v);
  return s ? (o == Qt::Horizontal ? s->top_ : s->left_) : nullptr;
}

// ---------------------------------------------------------------- Ruler
Ruler::Ruler(PageView* view, Qt::Orientation o) : QWidget(view), view_(view), o_(o) {
  setAttribute(Qt::WA_OpaquePaintEvent);
}

int Ruler::offset() const { return o_ == Qt::Horizontal ? kThickness : 0; }

int Ruler::originPage() const {
  if (!view_->document()) return -1;
  const int p = hover_.x() >= 0 ? view_->pageAt(hover_) : -1;
  return p >= 0 ? p : view_->currentPage();
}

double Ruler::origin() const {
  const QRect r = view_->pageRectInViewport(originPage());
  return o_ == Qt::Horizontal ? r.left() : r.top();
}

std::vector<Tick> Ruler::currentTicks() const {
  if (originPage() < 0) return {};
  return ticks(origin(), (o_ == Qt::Horizontal ? width() : height()) - offset(), view_->zoom(), unit());
}

void Ruler::setHover(const QPoint& pos) {
  const bool in = view_->viewport()->rect().contains(pos);
  hover_ = in ? pos : QPoint(-1, -1);
  const int px = !in ? -1 : o_ == Qt::Horizontal ? pos.x() : pos.y();
  if (px == marker_ && originPage() == lastPage_) return;
  const int old = marker_;
  marker_ = px;
  const int page = originPage();
  if (page != lastPage_ || old < 0 || px < 0) {  // the origin moved with the cursor: all of it
    lastPage_ = page;
    update();
    return;
  }
  for (int x : {old + offset(), px + offset()})  // only the old and the new marker
    update(o_ == Qt::Horizontal ? QRect(x - 1, 0, 3, height()) : QRect(0, x - 1, width(), 3));
}

void Ruler::paintEvent(QPaintEvent* e) {
  QPainter p(this);
  const Colors c = colors();
  const bool horiz = o_ == Qt::Horizontal;
  const int off = offset();  // the top strip starts with the corner square
  const int len = (horiz ? width() : height()) - off, thick = horiz ? height() : width();
  p.fillRect(e->rect(), c.bg);
  QFont f = font();
  f.setPixelSize(9);
  p.setFont(f);
  const int ascent = p.fontMetrics().ascent();
  p.setPen(c.border);
  if (horiz) {
    p.drawLine(0, thick - 1, width(), thick - 1);
    p.drawLine(off - 1, 0, off - 1, thick - 1);
    p.setPen(c.text);
    p.drawText(QRect(0, 0, off - 1, thick - 1), Qt::AlignCenter, unitSymbol(unit()));
    p.setClipRect(QRect(off, 0, len, thick), Qt::IntersectClip);
    p.translate(off, 0);
  } else {
    p.drawLine(thick - 1, 0, thick - 1, len);
  }
  QRect dirty = e->rect().translated(-off, 0);
  const int page = originPage();
  if (page >= 0) {
    const QRect r = view_->pageRectInViewport(page);  // the page's span, in white
    p.fillRect(horiz ? QRect(r.left(), 0, r.width(), thick - 1) : QRect(0, r.top(), thick - 1, r.height()),
               c.page);
    const int lo = horiz ? dirty.left() : dirty.top();
    const int hi = horiz ? dirty.right() : dirty.bottom();
    for (const Tick& t : ticks(origin(), len, view_->zoom(), unit())) {
      const int at = int(std::lround(t.pos));
      // A label reaches ~40 px past its tick: skip only what cannot touch the dirty rect.
      if (at > hi + 1 || at < lo - (t.level ? 1 : 44)) continue;
      const int tl = t.level == 0 ? thick * 9 / 20 : t.level == 1 ? thick * 3 / 10 : thick / 5;
      p.setPen(c.tick);
      if (horiz) p.drawLine(at, thick - 1 - tl, at, thick - 1);
      else p.drawLine(thick - 1 - tl, at, thick - 1, at);
      if (t.level != 0) continue;
      p.setPen(c.text);
      if (horiz) {
        p.drawText(at + 2, 1 + ascent, t.label);
      } else {  // read from the bottom up, starting just below the tick
        const int w = p.fontMetrics().horizontalAdvance(t.label);
        p.save();
        p.translate(1, at + 2 + w);
        p.rotate(-90);
        p.drawText(0, ascent, t.label);
        p.restore();
      }
    }
  }
  if (marker_ >= 0 && marker_ < len) {
    p.setPen(QPen(c.accent, 1));
    if (horiz) p.drawLine(marker_, 0, marker_, thick - 1);
    else p.drawLine(0, marker_, thick - 1, marker_);
  }
}

void Ruler::mousePressEvent(QMouseEvent* e) {
  if (e->position().x() < offset()) popupUnits(this, mapToGlobal(QPoint(0, height())));  // the corner
}

void Ruler::contextMenuEvent(QContextMenuEvent* e) { popupUnits(this, e->globalPos()); }

}  // namespace ruler
