#include "toolspanel.h"

#include <QAction>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>

namespace {
constexpr int kHeader = 44;  // title row
constexpr int kFooter = 38;  // "Collapse" link
constexpr int kRow = 36;
constexpr int kIcon = 20;
constexpr int kMargin = 8;   // rows are inset from the pane's edges

QColor withAlpha(QColor c, int a) {
  c.setAlpha(a);
  return c;
}

// Thin chevron, pointing right (a group opens) or left (back).
void chevron(QPainter& p, QPointF c, bool left, const QColor& col) {
  const qreal s = left ? -3.5 : 3.5;
  p.setPen(QPen(col, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  p.setBrush(Qt::NoBrush);
  p.drawPolyline(QPolygonF() << c + QPointF(-s / 2, -3.5) << c + QPointF(s / 2, 0) << c + QPointF(-s / 2, 3.5));
}
}  // namespace

ToolsPanel::ToolsPanel(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("toolsPanel"));
  setMouseTracking(true);
  setFocusPolicy(Qt::TabFocus);  // keyboard users can tab in; a click does not take the view's focus
  setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
}

void ToolsPanel::setTools(std::vector<Tool> tools) {
  tools_ = std::move(tools);
  labels_.clear();
  open_ = -1;
  scroll_ = 0;
  focusRow_ = 0;
  update();
}

int ToolsPanel::rowCount() const {
  if (open_ >= 0) return int(tools_[open_].actions.size());
  return int(tools_.size());
}

QString ToolsPanel::rowText(int row) const {
  if (row < 0 || row >= rowCount()) return {};
  if (open_ >= 0) return tools_[open_].actions[row]->iconText();  // no "&", no "..."
  return tools_[row].text;
}

QAction* ToolsPanel::rowAction(int row) const {
  if (row < 0 || row >= rowCount()) return nullptr;
  if (open_ >= 0) return tools_[open_].actions[row];
  return tools_[row].actions.size() == 1 ? tools_[row].actions[0] : nullptr;
}

int ToolsPanel::listTop() const { return kHeader; }
int ToolsPanel::listHeight() const { return std::max(0, height() - kHeader - kFooter); }

QRect ToolsPanel::rowRect(int row) const {
  if (row < 0 || row >= rowCount()) return {};
  const QRect r(kMargin, listTop() + row * kRow - scroll_, width() - 2 * kMargin, kRow);
  return r.intersects(QRect(0, listTop(), width(), listHeight())) ? r : QRect();
}

QRect ToolsPanel::collapseRect() const {
  return QRect(kMargin, height() - kFooter, width() - 2 * kMargin, kFooter);
}

QRect ToolsPanel::headerButtonRect() const {
  if (open_ >= 0) return QRect(kMargin, 6, width() - 2 * kMargin, kHeader - 12);  // the whole title goes back
  return QRect(width() - kMargin - 28, (kHeader - 28) / 2, 28, 28);
}

int ToolsPanel::hitTest(const QPoint& p) const {
  if (headerButtonRect().contains(p)) return Header;
  if (collapseRect().contains(p)) {
    // Only the words are a link, not the empty space beside them.
    const int w = fontMetrics().horizontalAdvance(tr("Collapse")) + 16;
    return p.x() < kMargin + w ? Collapse : None;
  }
  if (p.y() < listTop() || p.y() >= listTop() + listHeight()) return None;
  const int row = (p.y() - listTop() + scroll_) / kRow;
  return row >= 0 && row < rowCount() ? row : None;
}

void ToolsPanel::setHover(int h) {
  if (h == hover_) return;
  hover_ = h;
  setCursor(h == None ? Qt::ArrowCursor : Qt::PointingHandCursor);
  update();
}

void ToolsPanel::scrollBy(int dy) {
  const int max = std::max(0, rowCount() * kRow - listHeight());
  const int s = std::clamp(scroll_ + dy, 0, max);
  if (s == scroll_) return;
  scroll_ = s;
  update();
}

void ToolsPanel::showAll() {
  if (open_ < 0) return;
  focusRow_ = open_;
  open_ = -1;
  labels_.clear();
  scroll_ = 0;
  scrollBy(0);
  update();
}

void ToolsPanel::activate(int row) {
  if (row < 0 || row >= rowCount()) return;
  if (QAction* a = rowAction(row)) {
    if (a->isEnabled() || (prepare_ && prepare_(a))) {
      if (a->isEnabled()) a->trigger();
    }
    update();  // checked tools show as selected
    return;
  }
  open_ = row;  // a group: show its actions
  labels_.clear();
  scroll_ = 0;
  focusRow_ = 0;
  update();
}

void ToolsPanel::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  const QPalette& pal = palette();
  const QColor text = pal.color(QPalette::WindowText), text2 = pal.color(QPalette::PlaceholderText);
  const QColor accent = pal.color(QPalette::Highlight);
  p.fillRect(rect(), pal.color(QPalette::Window));

  // Header: "All Tools" with a collapse button, or "< Tool" to go back.
  const QRect hb = headerButtonRect();
  if (hover_ == Header) {
    p.setPen(Qt::NoPen);
    p.setBrush(withAlpha(text, 16));
    p.drawRoundedRect(QRectF(hb), 6, 6);
  }
  // The window's font, not a bold one: a second face costs the first paint its glyphs.
  p.setPen(text);
  if (open_ < 0) {
    p.drawText(QRect(kMargin + 8, 0, hb.left() - kMargin - 12, kHeader), Qt::AlignVCenter | Qt::AlignLeft,
               tr("All Tools"));
    // Collapse: a double chevron pointing to the edge the pane folds into.
    const QPointF c = QRectF(hb).center();
    chevron(p, c + QPointF(-2.5, 0), true, text2);
    chevron(p, c + QPointF(2.5, 0), true, text2);
  } else {
    chevron(p, QPointF(kMargin + 14, kHeader / 2.0), true, text);
    const QRect tr(kMargin + 26, 0, width() - kMargin * 2 - 30, kHeader);
    p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft,
               p.fontMetrics().elidedText(tools_[open_].text, Qt::ElideRight, tr.width()));
  }

  // Rows.
  p.save();
  p.setClipRect(QRect(0, listTop(), width(), listHeight()));
  const QFontMetrics fm = fontMetrics();
  for (int i = 0; i < rowCount(); ++i) {
    const QRect r = rowRect(i);
    if (r.isEmpty()) continue;
    QAction* a = open_ >= 0 ? tools_[open_].actions[i] : nullptr;
    const bool checked = a && a->isCheckable() && a->isChecked();
    if (checked || hover_ == i || (hasFocus() && focusRow_ == i)) {
      p.setPen(Qt::NoPen);
      p.setBrush(checked ? withAlpha(accent, hover_ == i ? 56 : 40) : withAlpha(text, pressed_ == i ? 26 : 14));
      p.drawRoundedRect(QRectF(r).adjusted(0, 1, 0, -1), 7, 7);
    }
    const QIcon& icon = a ? a->icon() : tools_[i].icon;
    const QIcon& shown = icon.isNull() ? tools_[open_ >= 0 ? open_ : i].icon : icon;
    shown.paint(&p, QRect(r.left() + 8, r.top() + (kRow - kIcon) / 2, kIcon, kIcon));
    int right = r.right() - 8;
    if (open_ < 0 && tools_[i].actions.size() > 1) {  // opens a list
      chevron(p, QPointF(right - 3, r.center().y() + 0.5), false, text2);
      right -= 14;
    } else if (a && !a->shortcut().isEmpty()) {  // the shortcut, where the label still fits
      const QString k = a->shortcut().toString(QKeySequence::NativeText);
      const int kw = fm.horizontalAdvance(k);
      const int textLeft = r.left() + 8 + kIcon + 10;
      if (textLeft + fm.horizontalAdvance(rowText(i)) + 12 + kw <= right) {
        p.setPen(text2);
        p.drawText(QRect(right - kw, r.top(), kw, kRow), Qt::AlignVCenter | Qt::AlignRight, k);
        right -= kw + 8;
      }
    }
    const QRect tr(r.left() + 8 + kIcon + 10, r.top(), std::max(0, right - (r.left() + 8 + kIcon + 10)), kRow);
    const QStaticText& st = label(i, tr.width());
    p.setPen(text);
    p.drawStaticText(QPointF(tr.left(), tr.top() + (kRow - st.size().height()) / 2), st);
  }
  p.restore();

  // Footer: "Collapse".
  const QRect cr = collapseRect();
  p.setPen(QPen(withAlpha(text, 26), 1));
  p.setRenderHint(QPainter::Antialiasing, false);
  p.drawLine(cr.left(), cr.top(), cr.right(), cr.top());
  QFont link = font();
  link.setUnderline(hover_ == Collapse);
  p.setFont(link);
  p.setPen(accent);
  p.drawText(cr.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, tr("Collapse"));
}

void ToolsPanel::mouseMoveEvent(QMouseEvent* e) { setHover(hitTest(e->position().toPoint())); }

void ToolsPanel::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  pressed_ = hitTest(e->position().toPoint());
  update();
}

void ToolsPanel::mouseReleaseEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  const int h = hitTest(e->position().toPoint());
  const int was = std::exchange(pressed_, int(None));
  update();
  if (h != was) return;
  if (h == Collapse || (h == Header && open_ < 0)) emit collapseRequested();
  else if (h == Header) showAll();
  else if (h >= 0) {
    focusRow_ = h;
    activate(h);
  }
  setHover(hitTest(e->position().toPoint()));  // the rows may have changed
}

void ToolsPanel::leaveEvent(QEvent*) { setHover(None); }

void ToolsPanel::wheelEvent(QWheelEvent* e) {
  const QPoint px = e->pixelDelta();
  scrollBy(!px.isNull() ? -px.y() : -e->angleDelta().y() * kRow / 120);
  e->accept();
}

void ToolsPanel::keyPressEvent(QKeyEvent* e) {
  const int n = rowCount();
  switch (e->key()) {
    case Qt::Key_Up: focusRow_ = std::max(0, focusRow_ - 1); break;
    case Qt::Key_Down: focusRow_ = std::min(n - 1, focusRow_ + 1); break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
    case Qt::Key_Right: activate(focusRow_); break;
    case Qt::Key_Left:
    case Qt::Key_Backspace:
    case Qt::Key_Escape:
      if (open_ >= 0) showAll();
      else return QWidget::keyPressEvent(e);
      break;
    default: return QWidget::keyPressEvent(e);
  }
  // Keep the focused row in sight.
  const int top = focusRow_ * kRow - scroll_;
  if (top < 0) scrollBy(top);
  else if (top + kRow > listHeight()) scrollBy(top + kRow - listHeight());
  update();
}

void ToolsPanel::resizeEvent(QResizeEvent*) { scrollBy(0); }

void ToolsPanel::changeEvent(QEvent* e) {
  if (e->type() == QEvent::FontChange || e->type() == QEvent::LanguageChange) labels_.clear();
  QWidget::changeEvent(e);
}

// The first paint shapes each label once (drawText would shape it again for every paint, and
// eliding first would shape it twice); hover repaints reuse the layout.
const QStaticText& ToolsPanel::label(int row, int width) const {
  if (labels_.size() != size_t(rowCount())) labels_.assign(rowCount(), {});
  Label& l = labels_[row];
  if (l.width != width) {
    const QString t = rowText(row);
    l.text.setTextFormat(Qt::PlainText);
    l.text.setText(t);
    l.text.prepare(QTransform(), font());
    if (l.text.size().width() > width) {
      l.text.setText(fontMetrics().elidedText(t, Qt::ElideRight, width));
      l.text.prepare(QTransform(), font());
    }
    l.width = width;
  }
  return l.text;
}

bool ToolsPanel::event(QEvent* e) {
  if (e->type() == QEvent::ToolTip) {
    auto* he = static_cast<QHelpEvent*>(e);
    const int h = hitTest(he->pos());
    QString tip;
    if (QAction* a = h >= 0 ? rowAction(h) : nullptr) tip = a->toolTip();
    else if (h >= 0) tip = rowText(h);
    else if (h == Header && open_ < 0) tip = tr("Hide the tools pane");
    if (tip.isEmpty()) QToolTip::hideText();
    else QToolTip::showText(he->globalPos(), tip, this);
    return true;
  }
  if (e->type() == QEvent::FocusIn || e->type() == QEvent::FocusOut) update();
  return QWidget::event(e);
}
