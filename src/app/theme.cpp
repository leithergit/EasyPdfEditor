#include "theme.h"

#include <QApplication>
#include <QIconEngine>
#include <QPainter>
#include <QStyleOption>
#include <QAbstractItemView>
#include <QComboBox>
#include <QAbstractSpinBox>
#include <QMenu>
#include <QPalette>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QStringList>

#include <algorithm>
#include <utility>
#include <vector>

#include "icons.h"

namespace theme {
namespace {

bool g_dark = false;
bool g_forced = false;   // we overrode the OS colour scheme (title bars follow it)
bool g_sysDark = false;  // OS preference captured when we overrode it

struct Colors {
  const char* win;
  const char* base;
  const char* alt;
  const char* text;
  const char* text2;
  const char* dis;
  const char* border;
  const char* sep;
  const char* hover;
  const char* press;
  const char* checked;
  const char* btn;
  const char* btnH;
  const char* btnP;
  const char* accent;
  const char* accP;
  const char* focus;
  const char* menu;
  const char* mborder;
  const char* seg;
  const char* segSel;
  const char* selI;
  const char* scroll;
  const char* scrollH;
};

const Colors kLight = {"#f5f5f7", "#ffffff", "#f7f7f9", "#1d1d1f", "#6e6e73", "#aeaeb2",
                       "#d2d2d7", "#e0e0e5", "rgba(0,0,0,0.055)", "rgba(0,0,0,0.12)",
                       "rgba(0,0,0,0.09)", "#ffffff", "#fafafc", "#ebebf0", "#007aff",
                       "#0062cc", "rgba(0,122,255,0.55)", "#fdfdfe", "rgba(0,0,0,0.13)",
                       "#e5e5ea", "#ffffff", "#dcdce1", "rgba(0,0,0,0.22)", "rgba(0,0,0,0.38)"};

const Colors kDark = {"#2a2a2c", "#1e1e20", "#252527", "#f5f5f7", "#98989d", "#636366",
                      "#454548", "#3a3a3d", "rgba(255,255,255,0.075)", "rgba(255,255,255,0.15)",
                      "rgba(255,255,255,0.12)", "#3a3a3c", "#434346", "#4c4c50", "#0a84ff",
                      "#0070e0", "rgba(10,132,255,0.6)", "#2e2e30", "rgba(255,255,255,0.14)",
                      "#38383b", "#636366", "#3a3a3c", "rgba(255,255,255,0.28)",
                      "rgba(255,255,255,0.45)"};

QColor cssColor(const char* css) {
  const QString s = QLatin1String(css);
  if (!s.startsWith(QLatin1String("rgba("))) return QColor(s);
  const QStringList v = s.mid(5, s.size() - 6).split(QLatin1Char(','));
  QColor c(v.value(0).toInt(), v.value(1).toInt(), v.value(2).toInt());
  c.setAlphaF(v.value(3).toDouble());
  return c;
}

void chevron(QPainter* p, const QRectF& r, Qt::ArrowType t, const QColor& col, qreal s) {
  QPolygonF v;
  switch (t) {
    case Qt::UpArrow: v << QPointF(-s, s / 2) << QPointF(0, -s / 2) << QPointF(s, s / 2); break;
    case Qt::LeftArrow: v << QPointF(s / 2, -s) << QPointF(-s / 2, 0) << QPointF(s / 2, s); break;
    case Qt::RightArrow: v << QPointF(-s / 2, -s) << QPointF(s / 2, 0) << QPointF(-s / 2, s); break;
    default: v << QPointF(-s, -s / 2) << QPointF(0, s / 2) << QPointF(s, -s / 2); break;
  }
  v.translate(r.center());
  p->save();
  p->setRenderHint(QPainter::Antialiasing);
  p->setPen(QPen(col, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  p->setBrush(Qt::NoBrush);
  p->drawPolyline(v);
  p->restore();
}

// Accent-filled rounded check boxes / radio buttons; a bare check mark in menus.
void drawCheck(QStyle::PrimitiveElement pe, const QStyleOption* o, QPainter* p, const QWidget* w) {
  const Colors& c = g_dark ? kDark : kLight;
  const bool inMenu = pe == QStyle::PE_IndicatorMenuCheckMark || qobject_cast<const QMenu*>(w);
  const bool checked = o->state & (QStyle::State_On | QStyle::State_NoChange);
  const bool on = o->state & QStyle::State_Enabled;
  const bool radio = pe == QStyle::PE_IndicatorRadioButton;
  const qreal d = qMin<qreal>(14, qMin(o->rect.width(), o->rect.height()));
  QRectF r(0, 0, d, d);
  r.moveCenter(QRectF(o->rect).center());
  p->save();
  p->setRenderHint(QPainter::Antialiasing);
  QColor mark = Qt::white;
  if (inMenu) {
    mark = o->palette.color(QPalette::WindowText);
  } else {
    QColor fill = checked ? cssColor(c.accent) : cssColor(c.base);
    if (!on) fill = cssColor(c.win);
    p->setPen(checked && on ? Qt::NoPen : QPen(cssColor(c.border), 1));
    p->setBrush(fill);
    const QRectF b = r.adjusted(0.5, 0.5, -0.5, -0.5);
    if (radio) p->drawEllipse(b); else p->drawRoundedRect(b, 3.5, 3.5);
    if (!on) mark = cssColor(c.dis);
  }
  if (checked) {
    if (radio && !inMenu) {
      p->setPen(Qt::NoPen);
      p->setBrush(mark);
      p->drawEllipse(r.center(), d * 0.2, d * 0.2);
    } else if (o->state & QStyle::State_NoChange) {
      p->setPen(QPen(mark, 1.6, Qt::SolidLine, Qt::RoundCap));
      p->drawLine(QPointF(r.left() + d * 0.28, r.center().y()), QPointF(r.right() - d * 0.28, r.center().y()));
    } else {
      p->setPen(QPen(mark, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p->setBrush(Qt::NoBrush);
      const QPointF a = r.topLeft();
      p->drawPolyline(QPolygonF() << a + QPointF(d * 0.26, d * 0.53) << a + QPointF(d * 0.43, d * 0.7)
                                  << a + QPointF(d * 0.75, d * 0.32));
    }
  }
  p->restore();
}

// Shows another icon in one fixed mode (Disabled still wins).
class ModeIcon : public QIconEngine {
 public:
  ModeIcon(const QIcon& icon, QIcon::Mode mode) : icon_(icon), mode_(mode) {}
  void paint(QPainter* p, const QRect& r, QIcon::Mode m, QIcon::State s) override {
    icon_.paint(p, r, Qt::AlignCenter, m == QIcon::Disabled ? m : mode_, s);
  }
  QPixmap scaledPixmap(const QSize& sz, QIcon::Mode m, QIcon::State s, qreal scale) override {
    return icon_.pixmap(sz, scale, m == QIcon::Disabled ? m : mode_, s);
  }
  QPixmap pixmap(const QSize& sz, QIcon::Mode m, QIcon::State s) override {
    return scaledPixmap(sz, m, s, 1.0);
  }
  QSize actualSize(const QSize& sz, QIcon::Mode m, QIcon::State s) override {
    return icon_.actualSize(sz, m, s);
  }
  QIconEngine* clone() const override { return new ModeIcon(icon_, mode_); }

 private:
  QIcon icon_;
  QIcon::Mode mode_;
};

// Fusion with a few HIG touches the style sheet cannot express: rounded popup
// menus with an accent highlight and white text/icons, rounded "pill" selection
// in item views, thin chevron arrows, no focus rectangles inside views.
class Style : public QProxyStyle {
 public:
  Style() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {}

  void polish(QWidget* w) override {
    QProxyStyle::polish(w);
    if (qobject_cast<QMenu*>(w) && !w->testAttribute(Qt::WA_WState_Created))
      w->setAttribute(Qt::WA_TranslucentBackground);  // let the rounded corners show
  }
  using QProxyStyle::polish;

  void drawPrimitive(PrimitiveElement pe, const QStyleOption* o, QPainter* p,
                     const QWidget* w) const override {
    switch (pe) {
      case PE_PanelItemViewItem:
        if (auto* v = qstyleoption_cast<const QStyleOptionViewItem*>(o)) {
          if (v->backgroundBrush.style() != Qt::NoBrush) p->fillRect(v->rect, v->backgroundBrush);
          const bool sel = v->state & State_Selected;
          if (!sel && !(v->state & State_MouseOver)) return;
          const auto cg = !(v->state & State_Enabled) ? QPalette::Disabled
                          : (v->state & State_Active) ? QPalette::Active : QPalette::Inactive;
          const QColor c = sel ? v->palette.color(cg, QPalette::Highlight)
                               : QColor(g_dark ? 255 : 0, g_dark ? 255 : 0, g_dark ? 255 : 0, 16);
          QRectF r = QRectF(v->rect).adjusted(0, 0.5, 0, -0.5);
          const auto pos = v->viewItemPosition;  // one pill across a row's cells
          if (pos == QStyleOptionViewItem::Middle || pos == QStyleOptionViewItem::End) r.adjust(-8, 0, 0, 0);
          if (pos == QStyleOptionViewItem::Middle || pos == QStyleOptionViewItem::Beginning) r.adjust(0, 0, 8, 0);
          p->save();
          p->setClipRect(v->rect);
          p->setRenderHint(QPainter::Antialiasing);
          p->setPen(Qt::NoPen);
          p->setBrush(c);
          p->drawRoundedRect(r, 5, 5);
          p->restore();
          return;
        }
        break;
      case PE_PanelMenu:
      case PE_FrameMenu:
        if (qobject_cast<const QMenu*>(w)) {
          if (pe == PE_PanelMenu) {
            const Colors& c = g_dark ? kDark : kLight;
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(QPen(cssColor(c.mborder), 1));
            p->setBrush(cssColor(c.menu));
            p->drawRoundedRect(QRectF(o->rect).adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);
            p->restore();
          }
          return;
        }
        break;
      case PE_IndicatorCheckBox:
      case PE_IndicatorRadioButton:
      case PE_IndicatorMenuCheckMark:
        drawCheck(pe, o, p, w);
        return;
      case PE_FrameFocusRect:
        if (qobject_cast<const QAbstractItemView*>(w)) return;
        break;
      case PE_IndicatorBranch:
        if (o->state & State_Children) {
          QColor col = o->palette.color(QPalette::Text);
          col.setAlphaF(0.55);
          chevron(p, o->rect, (o->state & State_Open) ? Qt::DownArrow : Qt::RightArrow, col, 3.5);
        }
        return;
      case PE_IndicatorArrowUp:
      case PE_IndicatorArrowDown:
      case PE_IndicatorArrowLeft:
      case PE_IndicatorArrowRight:
      case PE_IndicatorSpinUp:
      case PE_IndicatorSpinDown:
      case PE_IndicatorSpinPlus:
      case PE_IndicatorSpinMinus: {
        const Qt::ArrowType t = (pe == PE_IndicatorArrowUp || pe == PE_IndicatorSpinUp || pe == PE_IndicatorSpinPlus)
                                    ? Qt::UpArrow
                                : (pe == PE_IndicatorArrowLeft) ? Qt::LeftArrow
                                : (pe == PE_IndicatorArrowRight) ? Qt::RightArrow
                                                                 : Qt::DownArrow;
        const bool on = o->state & State_Enabled;
        chevron(p, o->rect, t, o->palette.color(on ? QPalette::Active : QPalette::Disabled, QPalette::ButtonText),
                qBound<qreal>(2.5, qMin(o->rect.width(), o->rect.height()) * 0.28, 4.5));
        return;
      }
      default:
        break;
    }
    QProxyStyle::drawPrimitive(pe, o, p, w);
  }

  // Rounded fields with chevrons for combo and spin boxes (kept out of the
  // style sheet, which would fall back to old Windows-style arrow buttons).
  void drawComplexControl(ComplexControl cc, const QStyleOptionComplex* o, QPainter* p,
                          const QWidget* w) const override {
    if (cc != CC_ComboBox && cc != CC_SpinBox) return QProxyStyle::drawComplexControl(cc, o, p, w);
    const Colors& c = g_dark ? kDark : kLight;
    const bool on = o->state & State_Enabled, focus = on && (o->state & State_HasFocus);
    auto* cb = qstyleoption_cast<const QStyleOptionComboBox*>(o);
    const bool field = cc == CC_SpinBox || (cb && cb->editable);
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(QPen(cssColor(c.border), 1));
    p->setBrush(on ? (field ? cssColor(c.base) : cssColor(c.btn)) : cssColor(c.win));
    p->drawRoundedRect(QRectF(o->rect).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    if (focus) {
      p->setPen(QPen(cssColor(c.focus), 2));
      p->setBrush(Qt::NoBrush);
      p->drawRoundedRect(QRectF(o->rect).adjusted(1, 1, -1, -1), 5.5, 5.5);
    }
    p->restore();
    QColor fg = o->palette.color(on ? QPalette::Active : QPalette::Disabled, QPalette::ButtonText);
    if (cb) {
      chevron(p, subControlRect(cc, o, SC_ComboBoxArrow, w), Qt::DownArrow, fg, 3.5);
    } else if (auto* sb = qstyleoption_cast<const QStyleOptionSpinBox*>(o)) {
      if (sb->buttonSymbols != QAbstractSpinBox::NoButtons) {
        QColor up = fg, down = fg;
        if (!(sb->stepEnabled & QAbstractSpinBox::StepUpEnabled)) up.setAlphaF(0.3);
        if (!(sb->stepEnabled & QAbstractSpinBox::StepDownEnabled)) down.setAlphaF(0.3);
        chevron(p, QRectF(subControlRect(cc, o, SC_SpinBoxUp, w)).translated(0, 1), Qt::UpArrow, up, 3);
        chevron(p, QRectF(subControlRect(cc, o, SC_SpinBoxDown, w)).translated(0, -1), Qt::DownArrow, down, 3);
      }
    }
  }

  void drawControl(ControlElement e, const QStyleOption* o, QPainter* p,
                   const QWidget* w) const override {
    if (e == CE_MenuItem) {
      if (auto* mi = qstyleoption_cast<const QStyleOptionMenuItem*>(o)) {
        if ((mi->state & State_Selected) && (mi->state & State_Enabled) &&
            mi->menuItemType != QStyleOptionMenuItem::Separator) {
          p->save();
          p->setRenderHint(QPainter::Antialiasing);
          p->setPen(Qt::NoPen);
          p->setBrush(mi->palette.color(QPalette::Active, QPalette::Highlight));
          p->drawRoundedRect(QRectF(mi->rect).adjusted(0, 0.5, 0, -0.5), 5, 5);
          p->restore();
          QStyleOptionMenuItem m(*mi);
          m.state &= ~State_Selected;  // we drew the highlight; Fusion draws the rest
          const QColor hi = mi->palette.color(QPalette::Active, QPalette::HighlightedText);
          for (auto r : {QPalette::Text, QPalette::ButtonText, QPalette::WindowText})
            m.palette.setColor(r, hi);
          if (!m.icon.isNull()) m.icon = QIcon(new ModeIcon(mi->icon, QIcon::Selected));
          QProxyStyle::drawControl(e, &m, p, w);
          return;
        }
      }
    } else if (e == CE_ItemViewItem) {
      // A grey, unfocused selection keeps normal (dark) icons.
      if (auto* v = qstyleoption_cast<const QStyleOptionViewItem*>(o)) {
        if ((v->state & State_Selected) && !(v->state & State_Active) && !v->icon.isNull()) {
          QStyleOptionViewItem c(*v);
          c.icon = QIcon(new ModeIcon(v->icon, QIcon::Normal));
          QProxyStyle::drawControl(e, &c, p, w);
          return;
        }
      }
    }
    QProxyStyle::drawControl(e, o, p, w);
  }

  QSize sizeFromContents(ContentsType t, const QStyleOption* o, const QSize& sz,
                         const QWidget* w) const override {
    QSize s = QProxyStyle::sizeFromContents(t, o, sz, w);
    if (t == CT_ItemViewItem) s.rheight() += 6;  // airier rows
    if (t == CT_MenuItem) {
      auto* mi = qstyleoption_cast<const QStyleOptionMenuItem*>(o);
      if (mi && mi->menuItemType != QStyleOptionMenuItem::Separator) s.rheight() += 2;
    }
    return s;
  }

  int styleHint(StyleHint h, const QStyleOption* o, const QWidget* w,
                QStyleHintReturn* r) const override {
    switch (h) {
      case SH_ItemView_ShowDecorationSelected:
      case SH_Menu_FlashTriggeredItem:
      case SH_ComboBox_Popup:  // plain list popup, not the Fusion overlay
        return 0;
      default:
        return QProxyStyle::styleHint(h, o, w, r);
    }
  }
};

// Compact macOS-flavoured sheet; @tokens are replaced with the scheme's colours.
const char* const kQss = R"(
QMainWindow,QDialog{background:@win}
QMainWindow::separator{background:@sep;width:1px;height:1px}
QAbstractScrollArea{border:none}
QAbstractItemView{outline:0}
QToolBar{background:@win;border:none;padding:3px 6px;spacing:2px}
QToolBar::separator{background:@sep;width:1px;height:1px;margin:6px 5px}
QToolButton{background:transparent;color:@text;border:none;border-radius:6px;padding:4px}
QToolButton:hover{background:@hover}
QToolButton:pressed,QToolButton:checked:hover{background:@press}
QToolButton:checked{background:@checked}
QToolButton:disabled{color:@dis}
QToolButton[popupMode="1"]{padding-right:14px}
QToolButton::menu-button{border:none;width:12px}
QPushButton{background:@btn;color:@text;border:1px solid @border;border-radius:6px;padding:4px 14px;min-width:52px}
QPushButton:hover{background:@btnH}
QPushButton:pressed,QPushButton:checked{background:@btnP}
QPushButton:default{background:@accent;color:#fff;border-color:@accent}
QPushButton:default:pressed{background:@accP}
QPushButton:disabled{background:@win;color:@dis;border-color:@sep}
QLineEdit,QTextEdit,QPlainTextEdit{background:@base;color:@text;border:1px solid @border;border-radius:6px;padding:3px 6px;selection-background-color:@accent;selection-color:#fff}
QLineEdit:focus{border:2px solid @focus;padding:2px 5px}
QTextEdit:focus,QPlainTextEdit:focus{border:2px solid @focus}
QLineEdit:disabled{background:@win;color:@dis}
QAbstractSpinBox QLineEdit,QComboBox QLineEdit,QAbstractSpinBox QLineEdit:focus,QComboBox QLineEdit:focus{background:transparent;border:none;padding:0}
QToolBar::handle{width:0;height:0;margin:0;padding:0;border:none;image:none}
QComboBox QAbstractItemView{background:@menu;border:1px solid @mborder;padding:4px}
QMenuBar{background:@win;color:@text;border:none;padding:2px 4px}
QMenuBar::item{background:transparent;padding:4px 9px;border-radius:5px}
QMenuBar::item:selected{background:@hover}
QMenuBar::item:pressed{background:@press}
QMenu{color:@text;padding:5px}
QMenu::separator{height:1px;background:@sep;margin:4px 8px}
QTabWidget::pane{border:none}
QTabWidget::tab-bar{alignment:center}
QTabBar{qproperty-drawBase:0}
QTabWidget>QTabBar::tab{background:@seg;color:@text;border:2px solid @seg;padding:2px 12px;margin:5px 0}
QTabWidget>QTabBar::tab:first{border-top-left-radius:7px;border-bottom-left-radius:7px}
QTabWidget>QTabBar::tab:last{border-top-right-radius:7px;border-bottom-right-radius:7px}
QTabWidget>QTabBar::tab:selected{background:@segSel;border-radius:7px}
QTabWidget>QTabBar::tab:!selected:hover{color:@accent}
QToolBar#tabStrip{background:@strip;padding:0;margin:0;spacing:0;border:none}
QTreeView,QListView,QTableView{background:@base;color:@text;alternate-background-color:@alt}
QTabWidget QTreeView,QTabWidget QListView,QDockWidget QTreeView,QDockWidget QListView{background:@win}
QHeaderView::section{background:@base;color:@text2;border:none;border-bottom:1px solid @sep;padding:4px 6px}
QScrollBar:vertical{background:transparent;width:11px;margin:0}
QScrollBar:horizontal{background:transparent;height:11px;margin:0}
QScrollBar::handle{background:@scroll;border-radius:3px}
QScrollBar::handle:hover{background:@scrollH}
QScrollBar::handle:vertical{min-height:32px;margin:2px 3px 2px 2px}
QScrollBar::handle:horizontal{min-width:32px;margin:2px 2px 3px 2px}
QScrollBar::add-line,QScrollBar::sub-line{width:0;height:0;border:none;background:none}
QScrollBar::add-page,QScrollBar::sub-page{background:none}
QAbstractScrollArea::corner{background:transparent}
QSplitter::handle{background:@sep}
QSplitter::handle:horizontal{width:1px}
QSplitter::handle:vertical{height:1px}
QDockWidget::title{background:@win;padding:5px 8px}
QStatusBar{background:@win;color:@text2;border-top:1px solid @sep}
QStatusBar::item{border:none}
QStatusBar QLabel{color:@text2;padding:0 4px}
QToolTip{background:@menu;color:@text;border:1px solid @mborder;padding:4px 7px}
QGroupBox{border:1px solid @sep;border-radius:8px;margin-top:1.4em;padding:8px 6px 6px 6px}
QGroupBox::title{subcontrol-origin:margin;left:10px;padding:0 4px;color:@text2}
QProgressBar{background:@seg;color:@text;border:none;border-radius:4px;text-align:center}
QProgressBar::chunk{background:@accent;border-radius:4px}
QSlider::groove:horizontal{height:4px;background:@seg;border-radius:2px}
QSlider::sub-page:horizontal{background:@accent;border-radius:2px}
QSlider::handle:horizontal{background:#fff;border:1px solid @border;width:16px;height:16px;margin:-7px 0;border-radius:9px}
)";

QString styleSheet(const Colors& c) {
  std::vector<std::pair<QString, const char*>> t = {
      {"@win", c.win},       {"@base", c.base},       {"@alt", c.alt},
      {"@text", c.text},     {"@text2", c.text2},     {"@dis", c.dis},
      {"@border", c.border}, {"@sep", c.sep},         {"@hover", c.hover},
      {"@press", c.press},   {"@checked", c.checked}, {"@btn", c.btn},
      {"@btnH", c.btnH},     {"@btnP", c.btnP},       {"@accent", c.accent},
      {"@accP", c.accP},     {"@focus", c.focus},     {"@menu", c.menu},
      {"@mborder", c.mborder}, {"@seg", c.seg},       {"@segSel", c.segSel},
      {"@selI", c.selI},     {"@scroll", c.scroll},   {"@scrollH", c.scrollH},
      {"@strip", &c == &kDark ? "#1b1b1d" : "#dfdfe4"}};  // document tab strip (doctabs.cpp)
  // Longest first, so "@text2" is not eaten by "@text".
  std::sort(t.begin(), t.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
  QString s = QString::fromLatin1(kQss);
  for (const auto& [k, v] : t) s.replace(k, QLatin1String(v));
  return s;
}

QPalette palette(bool dark) {
  const Colors& c = dark ? kDark : kLight;
  auto col = [](const char* hex) { return QColor(QLatin1String(hex)); };
  QPalette p;
  const QColor accent = col(c.accent), text = col(c.text), dis = col(c.dis);
  p.setColor(QPalette::Window, col(c.win));
  p.setColor(QPalette::WindowText, text);
  p.setColor(QPalette::Base, col(c.base));
  p.setColor(QPalette::AlternateBase, col(c.alt));
  p.setColor(QPalette::Text, text);
  p.setColor(QPalette::PlaceholderText, col(c.text2));
  p.setColor(QPalette::Button, col(c.btn));
  p.setColor(QPalette::ButtonText, text);
  p.setColor(QPalette::BrightText, Qt::white);
  p.setColor(QPalette::ToolTipBase, col(c.menu));
  p.setColor(QPalette::ToolTipText, text);
  p.setColor(QPalette::Highlight, accent);
  p.setColor(QPalette::HighlightedText, Qt::white);
  p.setColor(QPalette::Link, accent);
  p.setColor(QPalette::LinkVisited, accent.darker(120));
  p.setColor(QPalette::Light, dark ? QColor(0x55, 0x55, 0x58) : QColor(Qt::white));
  p.setColor(QPalette::Midlight, dark ? QColor(0x48, 0x48, 0x4a) : QColor(0xe8, 0xe8, 0xed));
  p.setColor(QPalette::Mid, col(c.border));
  p.setColor(QPalette::Dark, dark ? QColor(0x1c, 0x1c, 0x1e) : QColor(0xa1, 0xa1, 0xa6));
  p.setColor(QPalette::Shadow, QColor(0, 0, 0, dark ? 140 : 60));
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
  p.setColor(QPalette::Accent, accent);
#endif
  for (auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
    p.setColor(QPalette::Disabled, r, dis);
  p.setColor(QPalette::Disabled, QPalette::Highlight, col(c.selI));
  p.setColor(QPalette::Inactive, QPalette::Highlight, col(c.selI));
  p.setColor(QPalette::Inactive, QPalette::HighlightedText, text);
  return p;
}

}  // namespace

bool systemPrefersDark() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  if (g_forced) return g_sysDark;
  return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
  return false;
#endif
}

bool isDark() { return g_dark; }

void installStyle() {
  static bool installed = false;
  if (installed) return;
  installed = true;
  // Before QApplication exists this only stores the style (documented Qt
  // behaviour); QApplication's constructor then skips the default style.
  QApplication::setStyle(new Style);
}

void apply(QApplication& app, bool dark) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
  // Ask the platform for the matching scheme so native title bars follow
  // (Windows 10/11); hand control back to the OS when it already matches.
  const bool sys = systemPrefersDark();
  QStyleHints* hints = QGuiApplication::styleHints();
  if (dark == sys) {
    if (g_forced) {
      g_forced = false;
      hints->unsetColorScheme();
    }
  } else {
    if (!g_forced) g_sysDark = sys;
    g_forced = true;
    hints->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
  }
#endif
  installStyle();
  g_dark = dark;
  setIconDarkMode(dark);
  app.setPalette(palette(dark));
  app.setStyleSheet(styleSheet(dark ? kDark : kLight));
}

}  // namespace theme
