#include "doctabs.h"

#include <QCoreApplication>
#include <QHoverEvent>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleOptionTab>
#include <QToolBar>

#include "icons.h"
#include "theme.h"

namespace {

constexpr int kRadius = 8;   // top corners of a tab
constexpr int kFoot = 6;     // the current tab flares out into the toolbar below
constexpr int kClose = 18;   // close button
constexpr int kPad = 10;     // left padding before the icon, right padding after the button

struct TabColors {
  QColor strip, current, hover, sep, text, text2, closeInk, red, redDown;
};

// The current tab uses the toolbar's colour (theme.cpp @win) so the two read as one surface;
// the strip is theme.cpp's @strip.
const TabColors& colors() {
  static const TabColors light{QColor(0xdf, 0xdf, 0xe4), QColor(0xf5, 0xf5, 0xf7), QColor(0xea, 0xea, 0xee),
                               QColor(0, 0, 0, 40),      QColor(0x1d, 0x1d, 0x1f), QColor(0x4f, 0x4f, 0x55),
                               QColor(0x6e, 0x6e, 0x73), QColor(0xff, 0x3b, 0x30), QColor(0xd7, 0x00, 0x15)};
  static const TabColors dark{QColor(0x1b, 0x1b, 0x1d), QColor(0x2a, 0x2a, 0x2c), QColor(0x24, 0x24, 0x26),
                              QColor(255, 255, 255, 38), QColor(0xf5, 0xf5, 0xf7), QColor(0xb4, 0xb4, 0xb9),
                              QColor(0x98, 0x98, 0x9d), QColor(0xff, 0x45, 0x3a), QColor(0xc9, 0x1d, 0x14)};
  return theme::isDark() ? dark : light;
}

// Where things go inside a tab rectangle (the full bar height).
QRect shapeRect(const QRect& r) { return r.adjusted(0, DocTabBar::kTop, 0, 0); }
QRect closeRect(const QRect& r) {
  const QRect s = shapeRect(r);
  return QRect(s.right() + 1 - kPad - kClose, s.top() + (s.height() - kClose) / 2, kClose, kClose);
}
QRect iconRect(const QRect& r) {
  const QRect s = shapeRect(r);
  return QRect(s.left() + kPad + 2, s.top() + (s.height() - 16) / 2, 16, 16);
}
QRect textRect(const QRect& r) {
  const QRect i = iconRect(r), c = closeRect(r);
  return QRect(i.right() + 8, shapeRect(r).top(), qMax(0, c.left() - 4 - (i.right() + 8)), shapeRect(r).height());
}

// The current tab: rounded top corners, and feet that curve out into the surface below.
QPainterPath currentShape(const QRectF& s) {
  const qreal l = s.left(), r = s.right(), t = s.top(), b = s.bottom();
  QPainterPath p;
  p.moveTo(l - kFoot, b);
  p.quadTo(l, b, l, b - kFoot);
  p.lineTo(l, t + kRadius);
  p.quadTo(l, t, l + kRadius, t);
  p.lineTo(r - kRadius, t);
  p.quadTo(r, t, r, t + kRadius);
  p.lineTo(r, b - kFoot);
  p.quadTo(r, b, r + kFoot, b);
  p.closeSubpath();
  return p;
}

const QIcon& pdfIcon() {
  static const QIcon icon = makeIcon(QStringLiteral("pdf"));
  return icon;
}

// One tab. Used by the bar's own paint and by the pixmap Qt takes of a tab being dragged.
void paintTab(QPainter* p, const QStyleOptionTab* o, const QWidget* w) {
  const TabColors& c = colors();
  const bool current = o->state & QStyle::State_Selected;
  const bool hover = (o->state & QStyle::State_MouseOver) && !current;
  const QRect s = shapeRect(o->rect);
  p->save();
  p->setRenderHint(QPainter::Antialiasing);
  if (current) {
    p->setPen(Qt::NoPen);
    p->setBrush(c.current);
    p->drawPath(currentShape(QRectF(s)));
  } else if (hover) {
    p->setPen(Qt::NoPen);
    p->setBrush(c.hover);
    p->drawRoundedRect(QRectF(s).adjusted(2, 2, -2, -4), kRadius - 1, kRadius - 1);
  }
  // A thin separator between two tabs that are neither current nor under the mouse.
  const auto* bar = dynamic_cast<const DocTabBar*>(w);
  const int i = o->tabIndex;
  if (bar && !current && !hover && o->position != QStyleOptionTab::Moving && i >= 0 &&
      i + 1 < bar->count() && o->selectedPosition != QStyleOptionTab::NextIsSelected &&
      bar->hoveredTab() != i + 1) {
    p->setRenderHint(QPainter::Antialiasing, false);
    p->setPen(QPen(c.sep, 1));
    const int x = s.right();
    p->drawLine(x, s.top() + 8, x, s.bottom() - 7);
    p->setRenderHint(QPainter::Antialiasing);
  }
  pdfIcon().paint(p, iconRect(o->rect));
  const QRect tr = textRect(o->rect);
  if (tr.width() > 4) {
    p->setPen(current || hover ? c.text : c.text2);
    const Qt::TextElideMode mode = bar ? bar->elideMode() : Qt::ElideRight;
    const QString text = o->fontMetrics.elidedText(o->text, mode, tr.width(), Qt::TextShowMnemonic);
    p->drawText(tr, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine | Qt::TextHideMnemonic, text);
  }
  p->restore();
}

// The tab bar's own style: Fusion (built in, nothing loaded) with the tabs drawn above. The
// app style sheet leaves this bar alone (its tab rules apply inside QTabWidgets only).
class DocTabStyle : public QProxyStyle {
 public:
  DocTabStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {}
  void drawControl(ControlElement e, const QStyleOption* o, QPainter* p, const QWidget* w) const override {
    if (e == CE_TabBarTab) {
      if (auto* t = qstyleoption_cast<const QStyleOptionTab*>(o)) paintTab(p, t, w);
      return;
    }
    if (e == CE_TabBarTabShape || e == CE_TabBarTabLabel) return;
    QProxyStyle::drawControl(e, o, p, w);
  }
  void drawPrimitive(PrimitiveElement pe, const QStyleOption* o, QPainter* p, const QWidget* w) const override {
    if (pe == PE_FrameTabBarBase || pe == PE_IndicatorTabTearLeft || pe == PE_IndicatorTabTearRight) return;
    QProxyStyle::drawPrimitive(pe, o, p, w);
  }
  QRect subElementRect(SubElement se, const QStyleOption* o, const QWidget* w) const override {
    switch (se) {
      case SE_TabBarTabText: return textRect(o->rect);
      case SE_TabBarTabRightButton: return closeRect(o->rect);
      case SE_TabBarTabLeftButton: return {};
      default: return QProxyStyle::subElementRect(se, o, w);
    }
  }
  int pixelMetric(PixelMetric m, const QStyleOption* o, const QWidget* w) const override {
    if (m == PM_TabBarTabOverlap) return kFoot;  // the dragged tab's pixmap keeps its feet
    if (m == PM_TabBarBaseOverlap) return 0;
    return QProxyStyle::pixelMetric(m, o, w);
  }
  int styleHint(StyleHint h, const QStyleOption* o, const QWidget* w, QStyleHintReturn* r) const override {
    if (h == SH_TabBar_CloseButtonPosition) return QTabBar::RightSide;
    if (h == SH_TabBar_Alignment) return Qt::AlignLeft;
    return QProxyStyle::styleHint(h, o, w, r);
  }
};

// The "x" of a tab: grey, on a red round background with a white cross under the mouse.
class TabCloseButton : public QAbstractButton {
 public:
  TabCloseButton() {
    setFixedSize(kClose, kClose);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setAttribute(Qt::WA_Hover);  // repaint on enter / leave
    setToolTip(QCoreApplication::translate("MainWindow", "Close Tab"));
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    const TabColors& c = colors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QColor ink = c.closeInk;
    if (underMouse()) {
      p.setPen(Qt::NoPen);
      p.setBrush(isDown() ? c.redDown : c.red);
      p.drawEllipse(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
      ink = Qt::white;
    }
    p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap));
    const qreal a = 6, b = kClose - 6;
    p.drawLine(QPointF(a, a), QPointF(b, b));
    p.drawLine(QPointF(b, a), QPointF(a, b));
  }
};

}  // namespace

DocTabBar::DocTabBar(QWidget* parent) : QTabBar(parent) {
  setAttribute(Qt::WA_Hover);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void DocTabBar::attachTo(QToolBar* strip) {
  strip_ = strip;
  setAutoHide(false);  // the strip shows and hides instead
  strip->setMovable(false);
  strip->setFloatable(false);
  strip->setContextMenuPolicy(Qt::PreventContextMenu);
  strip->toggleViewAction()->setVisible(false);
  strip->addWidget(this);
  // The toolbar took its margins from the style sheet when it was made, before it had the
  // name the theme's zero-padding rule matches; later style changes keep them at zero.
  if (QLayout* l = strip->layout()) {
    l->setContentsMargins(8, 0, 0, 0);
    l->setSpacing(0);
  }
  updateStrip();
}

QAbstractButton* DocTabBar::makeCloseButton() { return new TabCloseButton; }

bool DocTabBar::closeButtonHovered(int index) const {
  const QWidget* b = tabButton(index, RightSide);
  return b && b->underMouse();
}

QSize DocTabBar::tabSizeHint(int) const { return {kMaxWidth, kTop + kHeight}; }
QSize DocTabBar::minimumTabSizeHint(int) const { return {kMinWidth, kTop + kHeight}; }

void DocTabBar::updateStrip() {
  // The style is set when the bar first shows (from two tabs on): the empty window pays nothing.
  if (!styled_ && count() > 1) {
    styled_ = true;
    auto* st = new DocTabStyle;
    st->setParent(this);
    setStyle(st);
  }
  if (strip_) strip_->setVisible(count() > 1);
}

void DocTabBar::tabInserted(int index) {
  QTabBar::tabInserted(index);
  updateStrip();
}

void DocTabBar::tabRemoved(int index) {
  QTabBar::tabRemoved(index);
  setHover(-1);
  updateStrip();
}

void DocTabBar::setHover(int index) {
  if (index == hover_) return;
  hover_ = index;
  update();  // the separators next to the tab change too
}

bool DocTabBar::event(QEvent* e) {
  switch (e->type()) {
    case QEvent::HoverEnter:
    case QEvent::HoverMove:
      setHover(tabAt(static_cast<QHoverEvent*>(e)->position().toPoint()));
      break;
    case QEvent::HoverLeave:
      setHover(-1);
      break;
    default:
      break;
  }
  return QTabBar::event(e);
}

void DocTabBar::paintEvent(QPaintEvent* e) {
  {
    QPainter p(this);
    p.fillRect(rect(), colors().strip);
  }
  QTabBar::paintEvent(e);
}

void DocTabBar::mouseReleaseEvent(QMouseEvent* e) {
  const int i = e->button() == Qt::MiddleButton ? tabAt(e->position().toPoint()) : -1;
  if (i >= 0) emit tabCloseRequested(i);
  else QTabBar::mouseReleaseEvent(e);
}
