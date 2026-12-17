#include "icons.h"

#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPixmapCache>

#include <cmath>
#include <initializer_list>

// Line icons in a calm, HIG-like style: one stroke weight (~1.5 px at 16 px,
// growing gently with size), round caps/joins, rounded corners, neutral grey;
// colour only where it carries meaning. All glyphs are drawn on a 24x24 grid.

namespace {

bool g_dark = false;

const char* const kNames[] = {
    "open", "save", "undo", "redo", "select", "hand", "highlight", "underline", "strikeout",
    "squiggly", "ink", "rect", "ellipse", "line", "arrow", "note", "comment", "text", "textbox",
    "edit-text", "image", "sign", "stamp", "eraser", "link", "redact", "crop", "measure",
    "edit-object", "tag", "bookmark", "bookmark-auto", "attachment", "info", "sanitize",
    "compare", "header-footer", "background", "watermark", "form-field", "rotate-left",
    "rotate-right", "delete-page", "insert-page", "zoom-in", "zoom-out", "fit-width",
    "fullscreen", "facing-pages", "night", "search", "find-replace", "print", "export", "merge",
    "split", "extract", "ocr", "lock", "unlock", "sidebar", "settings", "app", "pdf", "create-pdf",
    "organize", "compress", "certificate", "accessibility", "tools", "inspector"};

struct Painter {
  QPainter& p;
  qreal w;  // stroke width in grid units
  QColor ink, accent, red, yellow, paper;

  QPen pen(const QColor& c, qreal f) const {
    return QPen(c, w * f, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
  }
  void stroke(const QPainterPath& path, const QColor& c = {}, qreal f = 1) {
    p.setBrush(Qt::NoBrush);
    p.setPen(pen(c.isValid() ? c : ink, f));
    p.drawPath(path);
  }
  void fill(const QPainterPath& path, const QColor& c) {
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawPath(path);
  }
  void line(qreal x1, qreal y1, qreal x2, qreal y2, const QColor& c = {}, qreal f = 1) {
    p.setPen(pen(c.isValid() ? c : ink, f));
    p.drawLine(QPointF(x1, y1), QPointF(x2, y2));
  }
  void poly(std::initializer_list<QPointF> pts, bool closed = false, const QColor& c = {}) {
    QPainterPath path;
    bool first = true;
    for (const QPointF& pt : pts) {
      if (first) path.moveTo(pt); else path.lineTo(pt);
      first = false;
    }
    if (closed) path.closeSubpath();
    stroke(path, c);
  }
  // Erase a halo around a shape so it reads cleanly where it overlaps another.
  void knock(const QPainterPath& path, qreal f = 3) {
    p.save();
    p.setCompositionMode(QPainter::CompositionMode_Clear);
    p.setPen(pen(Qt::black, f));
    p.setBrush(Qt::black);
    p.drawPath(path);
    p.restore();
  }
};

QPainterPath rr(qreal x, qreal y, qreal w, qreal h, qreal r) {
  QPainterPath p;
  p.addRoundedRect(QRectF(x, y, w, h), r, r);
  return p;
}

QPainterPath circle(qreal cx, qreal cy, qreal r) {
  QPainterPath p;
  p.addEllipse(QPointF(cx, cy), r, r);
  return p;
}

// Page with a folded top-right corner.
QPainterPath docOutline(qreal l, qreal t, qreal r, qreal b, qreal fold) {
  QPainterPath p;
  p.moveTo(r - fold, t);
  p.lineTo(l + 2, t);
  p.quadTo(l, t, l, t + 2);
  p.lineTo(l, b - 2);
  p.quadTo(l, b, l + 2, b);
  p.lineTo(r - 2, b);
  p.quadTo(r, b, r, b - 2);
  p.lineTo(r, t + fold);
  p.closeSubpath();
  p.moveTo(r - fold, t);
  p.lineTo(r - fold, t + fold - 1.5);
  p.quadTo(r - fold, t + fold, r - fold + 1.5, t + fold);
  p.lineTo(r, t + fold);
  return p;
}

QPainterPath tray() {
  QPainterPath p;
  p.moveTo(4, 13.5);
  p.lineTo(4, 18);
  p.quadTo(4, 20, 6, 20);
  p.lineTo(18, 20);
  p.quadTo(20, 20, 20, 18);
  p.lineTo(20, 13.5);
  return p;
}

QPainterPath sparkle(qreal cx, qreal cy, qreal r) {
  QPainterPath p;
  const qreal k = r * 0.12;
  p.moveTo(cx, cy - r);
  p.quadTo(cx + k, cy - k, cx + r, cy);
  p.quadTo(cx + k, cy + k, cx, cy + r);
  p.quadTo(cx - k, cy + k, cx - r, cy);
  p.quadTo(cx - k, cy - k, cx, cy - r);
  return p;
}

void magnifier(Painter& g, qreal cx, qreal cy, qreal r, qreal handleEnd) {
  g.stroke(circle(cx, cy, r));
  const qreal d = r * 0.7071 + g.w * 0.4;
  g.line(cx + d, cy + d, handleEnd, handleEnd);
}

void bookmarkShape(Painter& g, qreal l, qreal r) {
  QPainterPath b;
  b.moveTo(l, 20.5);
  b.lineTo(l, 5.5);
  b.quadTo(l, 3.5, l + 2, 3.5);
  b.lineTo(r - 2, 3.5);
  b.quadTo(r, 3.5, r, 5.5);
  b.lineTo(r, 20.5);
  b.lineTo((l + r) / 2, 16.5);
  b.closeSubpath();
  g.stroke(b);
}

bool drawGlyph(Painter& g, const QString& n) {
  QPainter& p = g.p;
  if (n == "open") {
    QPainterPath f;
    f.moveTo(3, 17.5);
    f.lineTo(3, 6.5);
    f.quadTo(3, 5, 4.5, 5);
    f.lineTo(8.8, 5);
    f.lineTo(10.8, 7);
    f.lineTo(19.5, 7);
    f.quadTo(21, 7, 21, 8.5);
    f.lineTo(21, 17.5);
    f.quadTo(21, 19, 19.5, 19);
    f.lineTo(4.5, 19);
    f.quadTo(3, 19, 3, 17.5);
    f.closeSubpath();
    g.stroke(f);
    g.line(3, 10.5, 21, 10.5);
  } else if (n == "save") {
    g.stroke(tray());
    g.line(12, 3.5, 12, 14.5);
    g.poly({{8, 10.5}, {12, 14.5}, {16, 10.5}});
  } else if (n == "export") {
    g.stroke(tray());
    g.line(12, 4, 12, 14.5);
    g.poly({{8, 8}, {12, 4}, {16, 8}});
  } else if (n == "undo" || n == "redo") {
    if (n == "redo") {
      p.translate(24, 0);
      p.scale(-1, 1);
    }
    QPainterPath a;
    a.moveTo(5, 9);
    a.lineTo(14.5, 9);
    a.arcTo(QRectF(10, 9, 9, 9), 90, -180);
    a.lineTo(10, 18);
    g.stroke(a);
    g.poly({{9, 5}, {5, 9}, {9, 13}});
  } else if (n == "select") {
    g.poly({{6.5, 3.5}, {6.5, 18.5}, {10.3, 15}, {12.8, 20.5}, {15, 19.5}, {12.6, 14.2}, {17.5, 14}},
           true);
  } else if (n == "hand") {
    QPainterPath h;
    h.moveTo(6.5, 13.5);
    h.lineTo(6.5, 7.5);
    h.arcTo(QRectF(6.5, 6, 3, 3), 180, -180);
    h.lineTo(9.5, 5.5);
    h.arcTo(QRectF(9.5, 4, 3, 3), 180, -180);
    h.lineTo(12.5, 6.5);
    h.arcTo(QRectF(12.5, 5, 3, 3), 180, -180);
    h.lineTo(15.5, 9);
    h.arcTo(QRectF(15.5, 7.5, 3, 3), 180, -180);
    h.lineTo(18.5, 14.5);
    h.cubicTo(18.5, 18.5, 16, 21, 12.5, 21);
    h.cubicTo(10.2, 21, 8.8, 20, 7.6, 18.3);
    h.lineTo(4.6, 14.6);
    h.cubicTo(3.9, 13.5, 5.2, 12.2, 6.5, 13.5);
    g.stroke(h);
    g.line(9.5, 7.5, 9.5, 12);
    g.line(12.5, 6.5, 12.5, 12);
    g.line(15.5, 9, 15.5, 12.5);
  } else if (n == "highlight") {
    g.fill(rr(3, 17.5, 18, 3.5, 1.2), g.yellow);
    p.save();
    p.translate(14.5, 10);
    p.rotate(40);
    g.stroke(rr(-2.6, -8.5, 5.2, 10, 1.4));
    g.poly({{-2.6, 1.5}, {-1.3, 5.5}, {1.3, 5.5}, {2.6, 1.5}});
    p.restore();
  } else if (n == "underline") {
    QPainterPath u;
    u.moveTo(7.5, 4);
    u.lineTo(7.5, 11);
    u.arcTo(QRectF(7.5, 6.5, 9, 9), 180, 180);
    u.lineTo(16.5, 4);
    g.stroke(u);
    g.line(5.5, 19.5, 18.5, 19.5, g.accent);
  } else if (n == "strikeout") {
    QPainterPath s;
    s.moveTo(16.5, 6.5);
    s.cubicTo(15.6, 4.9, 14, 4, 12, 4);
    s.cubicTo(9.5, 4, 7.5, 5.3, 7.5, 7.6);
    s.cubicTo(7.5, 12.4, 16.8, 10.8, 16.8, 15.9);
    s.cubicTo(16.8, 18.5, 14.6, 20, 12, 20);
    s.cubicTo(9.8, 20, 8.1, 19, 7.2, 17.3);
    g.stroke(s);
    g.knock([] { QPainterPath l; l.moveTo(5, 12); l.lineTo(19, 12); return l; }(), 2.0);
    g.line(4.5, 12, 19.5, 12, g.red);
  } else if (n == "squiggly") {
    g.line(5, 6.5, 19, 6.5);
    g.line(5, 11.5, 15, 11.5);
    QPainterPath w;
    w.moveTo(4, 17.5);
    for (int i = 0; i < 8; ++i) {
      const qreal x = 4 + 2 * i, s = (i % 2) ? -1 : 1;
      w.cubicTo(x + 0.7, 17.5 - 2.2 * s, x + 1.3, 17.5 - 2.2 * s, x + 2, 17.5);
    }
    g.stroke(w, g.accent);
  } else if (n == "ink") {
    p.save();
    p.translate(14.5, 9.5);
    p.rotate(45);
    QPainterPath pen;
    pen.moveTo(-2.3, 3.5);
    pen.lineTo(-2.3, -6.5);
    pen.quadTo(-2.3, -8.5, 0, -8.5);
    pen.quadTo(2.3, -8.5, 2.3, -6.5);
    pen.lineTo(2.3, 3.5);
    pen.lineTo(0, 8);
    pen.closeSubpath();
    g.stroke(pen);
    g.line(-2.3, 3.5, 2.3, 3.5);
    p.restore();
    QPainterPath w;
    w.moveTo(11.5, 19.5);
    w.cubicTo(13.3, 17.3, 14.8, 21.7, 16.6, 19.5);
    w.cubicTo(17.6, 18.3, 18.9, 18.6, 20.5, 19.5);
    g.stroke(w);
  } else if (n == "rect") {
    g.stroke(rr(4, 6, 16, 12, 2.5));
  } else if (n == "ellipse") {
    QPainterPath e;
    e.addEllipse(QRectF(3.5, 6, 17, 12));
    g.stroke(e);
  } else if (n == "line") {
    g.line(5, 19, 19, 5);
  } else if (n == "arrow") {
    g.line(5, 19, 18.5, 5.5);
    g.poly({{11.5, 5}, {19, 5}, {19, 12.5}});
  } else if (n == "note") {
    QPainterPath s;
    s.moveTo(6, 4);
    s.lineTo(18, 4);
    s.quadTo(20, 4, 20, 6);
    s.lineTo(20, 14);
    s.lineTo(14, 20);
    s.lineTo(6, 20);
    s.quadTo(4, 20, 4, 18);
    s.lineTo(4, 6);
    s.quadTo(4, 4, 6, 4);
    s.closeSubpath();
    // Strokes stay dark on the yellow paper in both schemes.
    const QColor on = g.ink.lightness() > 128 && g.ink != Qt::white ? QColor(58, 58, 60) : g.ink;
    g.fill(s, g.yellow);
    g.stroke(s, on);
    QPainterPath f;
    f.moveTo(20, 14);
    f.lineTo(16, 14);
    f.quadTo(14, 14, 14, 16);
    f.lineTo(14, 20);
    g.stroke(f, on);
    g.line(8, 8.5, 16, 8.5, on);
    g.line(8, 12, 12.5, 12, on);
  } else if (n == "comment") {
    QPainterPath b;
    b.moveTo(11, 16.5);
    b.lineTo(17, 16.5);
    b.quadTo(20.5, 16.5, 20.5, 13);
    b.lineTo(20.5, 8);
    b.quadTo(20.5, 4.5, 17, 4.5);
    b.lineTo(7, 4.5);
    b.quadTo(3.5, 4.5, 3.5, 8);
    b.lineTo(3.5, 13);
    b.quadTo(3.5, 16.5, 7, 16.5);
    b.lineTo(7, 20);
    b.closeSubpath();
    g.stroke(b);
  } else if (n == "text") {
    g.line(6, 5, 18, 5);
    g.line(12, 5, 12, 19);
  } else if (n == "textbox") {
    g.stroke(rr(3.5, 4, 17, 16, 2.5));
    g.line(8.5, 8.5, 15.5, 8.5);
    g.line(12, 8.5, 12, 16);
  } else if (n == "edit-text") {
    g.line(4, 5.5, 13.5, 5.5);
    g.line(8.75, 5.5, 8.75, 18.5);
    g.line(18, 5, 18, 19);
    g.line(16, 4.5, 20, 4.5, {}, 0.9);
    g.line(16, 19.5, 20, 19.5, {}, 0.9);
  } else if (n == "image") {
    g.stroke(rr(3, 5, 18, 14, 2.5));
    g.stroke(circle(8.5, 9.5, 1.6));
    QPainterPath m;
    m.moveTo(3.5, 16.8);
    m.lineTo(8.5, 12.5);
    m.lineTo(12.5, 16);
    m.moveTo(11, 14.7);
    m.lineTo(14.8, 11.5);
    m.lineTo(20.5, 16.5);
    g.stroke(m);
  } else if (n == "sign") {
    QPainterPath s;
    s.moveTo(3.5, 16);
    s.cubicTo(5, 10.5, 6.5, 5.5, 8.5, 6.5);
    s.cubicTo(10.5, 7.5, 8, 15.5, 9.2, 16);
    s.cubicTo(10.4, 16.5, 11.5, 11.5, 13, 11.8);
    s.cubicTo(14.3, 12.1, 13.3, 15.3, 14.6, 15.4);
    s.cubicTo(15.6, 15.5, 16.5, 13.6, 17.6, 13.6);
    s.lineTo(20.5, 13.6);
    g.stroke(s);
    g.line(3.5, 19.5, 20.5, 19.5);
  } else if (n == "stamp") {
    g.stroke(circle(12, 6.3, 2.8));
    g.line(10.5, 9, 10.5, 12.5);
    g.line(13.5, 9, 13.5, 12.5);
    g.stroke(rr(4.5, 12.5, 15, 4.5, 1.5));
    g.line(5.5, 20, 18.5, 20);
  } else if (n == "eraser") {
    p.save();
    p.translate(13, 10.5);
    p.rotate(45);
    g.stroke(rr(-4, -8.5, 8, 15, 2.2));
    g.line(-4, 1.5, 4, 1.5);
    p.restore();
    g.line(11.5, 20.5, 20, 20.5);
  } else if (n == "link") {
    p.save();
    p.translate(12, 12);
    p.rotate(-45);
    QPainterPath l;
    l.moveTo(-1.5, -3.25);
    l.lineTo(-5.5, -3.25);
    l.arcTo(QRectF(-8.75, -3.25, 6.5, 6.5), 90, 180);
    l.lineTo(-1.5, 3.25);
    l.moveTo(1.5, -3.25);
    l.lineTo(5.5, -3.25);
    l.arcTo(QRectF(2.25, -3.25, 6.5, 6.5), 90, -180);
    l.lineTo(1.5, 3.25);
    g.stroke(l);
    g.line(-3.5, 0, 3.5, 0);
    p.restore();
  } else if (n == "redact") {
    g.line(4, 6, 20, 6);
    QPainterPath bar = rr(3.5, 10, 17, 4.5, 1.2);
    g.fill(bar, Qt::black);
    if (g.ink.lightness() > 128) g.stroke(bar, {}, 0.6);
    g.line(4, 18.5, 14, 18.5);
  } else if (n == "crop") {
    QPainterPath c;
    c.moveTo(7, 3.5);
    c.lineTo(7, 15.5);
    c.quadTo(7, 17, 8.5, 17);
    c.lineTo(20.5, 17);
    c.moveTo(3.5, 7);
    c.lineTo(15.5, 7);
    c.quadTo(17, 7, 17, 8.5);
    c.lineTo(17, 20.5);
    g.stroke(c);
  } else if (n == "measure") {
    p.save();
    p.translate(12, 12);
    p.rotate(-45);
    g.stroke(rr(-9.5, -3.5, 19, 7, 1.5));
    for (int i = -2; i <= 2; ++i) g.line(i * 3.2, -3.5, i * 3.2, (i % 2) ? -1.3 : 0.3, {}, 0.85);
    p.restore();
  } else if (n == "edit-object") {
    g.stroke(rr(6, 6, 12, 12, 0.5), {}, 0.9);
    for (qreal x : {6.0, 18.0})
      for (qreal y : {6.0, 18.0}) {
        QPainterPath h = rr(x - 1.9, y - 1.9, 3.8, 3.8, 0.8);
        g.knock(h, 1.6);
        g.fill(h, g.ink);
      }
  } else if (n == "tag") {
    QPainterPath t;
    t.moveTo(3.5, 5.5);
    t.quadTo(3.5, 3.5, 5.5, 3.5);
    t.lineTo(11.2, 3.5);
    t.quadTo(12, 3.5, 12.6, 4.1);
    t.lineTo(20, 11.5);
    t.quadTo(21, 12.5, 20, 13.5);
    t.lineTo(13.5, 20);
    t.quadTo(12.5, 21, 11.5, 20);
    t.lineTo(4.1, 12.6);
    t.quadTo(3.5, 12, 3.5, 11.2);
    t.closeSubpath();
    g.stroke(t);
    g.stroke(circle(8, 8, 1.4));
  } else if (n == "bookmark") {
    bookmarkShape(g, 6.5, 17.5);
  } else if (n == "bookmark-auto") {
    bookmarkShape(g, 3.5, 13.5);
    g.fill(sparkle(18, 7.5, 4.2), g.accent);
    g.fill(sparkle(19.5, 15, 2.2), g.accent);
  } else if (n == "attachment") {
    p.save();
    p.translate(12, 12);
    p.rotate(40);
    p.translate(-12, -12);
    QPainterPath c;
    c.moveTo(16, 8);
    c.lineTo(16, 15);
    c.arcTo(QRectF(8, 11, 8, 8), 0, -180);
    c.lineTo(8, 6.5);
    c.arcTo(QRectF(8, 4, 5, 5), 180, -180);
    c.lineTo(13, 14.5);
    c.arcTo(QRectF(11, 13.5, 2, 2), 0, -180);
    c.lineTo(11, 8);
    g.stroke(c);
    p.restore();
  } else if (n == "info") {
    g.stroke(circle(12, 12, 8.5));
    g.fill(circle(12, 7.9, 1.15), g.ink);
    g.line(12, 11, 12, 16.5);
  } else if (n == "sanitize") {
    p.save();
    p.translate(12.5, 12.5);
    p.rotate(35);
    g.line(0, -11, 0, -3);
    QPainterPath h;
    h.moveTo(-3, -3);
    h.lineTo(3, -3);
    h.lineTo(5, 5.5);
    h.quadTo(5.3, 7, 3.8, 7);
    h.lineTo(-3.8, 7);
    h.quadTo(-5.3, 7, -5, 5.5);
    h.closeSubpath();
    g.stroke(h);
    g.line(-1.7, 1.5, -2.2, 7, {}, 0.8);
    g.line(1.7, 1.5, 2.2, 7, {}, 0.8);
    p.restore();
    g.fill(sparkle(6, 5.5, 2.8), g.ink);
  } else if (n == "compare") {
    g.stroke(rr(3.5, 4.5, 17, 15, 2.5));
    g.line(12, 4.5, 12, 19.5);
    g.line(6, 9.5, 9.5, 9.5, {}, 0.9);
    g.line(6, 14, 9.5, 14, {}, 0.9);
    g.line(14.5, 9.5, 18, 9.5, {}, 0.9);
    g.line(14.5, 14, 18, 14, g.accent, 0.9);
  } else if (n == "header-footer" || n == "background" || n == "watermark") {
    QPainterPath page = rr(5, 3.5, 14, 17, 2);
    if (n == "header-footer") {
      p.save();
      p.setClipPath(page);
      QColor band = g.ink;
      band.setAlphaF(0.3);
      p.fillRect(QRectF(5, 3.5, 14, 4), band);
      p.fillRect(QRectF(5, 16.5, 14, 4), band);
      p.restore();
      g.line(5, 7.5, 19, 7.5, {}, 0.8);
      g.line(5, 16.5, 19, 16.5, {}, 0.8);
    } else if (n == "background") {
      p.save();
      p.setClipPath(page);
      QColor hatch = g.ink;
      hatch.setAlphaF(0.55);
      for (qreal c = 8; c <= 40; c += 4) g.line(c - 20, 20, c, 0, hatch, 0.7);
      p.restore();
    } else {
      QPainterPath d;
      d.moveTo(12, 8);
      d.cubicTo(10.5, 10, 8.8, 12, 8.8, 14);
      d.cubicTo(8.8, 15.9, 10.2, 17.2, 12, 17.2);
      d.cubicTo(13.8, 17.2, 15.2, 15.9, 15.2, 14);
      d.cubicTo(15.2, 12, 13.5, 10, 12, 8);
      d.closeSubpath();
      g.stroke(d, {}, 0.9);
    }
    g.stroke(page);
  } else if (n == "form-field") {
    g.stroke(rr(3, 7, 18, 10, 2.5));
    g.line(7, 10, 7, 14);
  } else if (n == "rotate-left" || n == "rotate-right") {
    if (n == "rotate-right") {
      p.translate(24, 0);
      p.scale(-1, 1);
    }
    g.stroke(rr(3.5, 10, 10, 10.5, 2));
    QPainterPath a;
    a.moveTo(19.5, 16);
    a.cubicTo(19.5, 9.5, 15.5, 5.5, 10, 5.5);
    g.stroke(a);
    g.poly({{12.5, 3}, {10, 5.5}, {12.5, 8}});
  } else if (n == "delete-page" || n == "insert-page") {
    g.stroke(docOutline(5.5, 3.5, 18.5, 20.5, 5));
    if (n == "delete-page") {
      g.line(9, 14.5, 15, 14.5, g.red);
    } else {
      g.line(9, 14.5, 15, 14.5);
      g.line(12, 11.5, 12, 17.5);
    }
  } else if (n == "zoom-in" || n == "zoom-out") {
    magnifier(g, 10.5, 10.5, 6.75, 20.5);
    g.line(7.5, 10.5, 13.5, 10.5);
    if (n == "zoom-in") g.line(10.5, 7.5, 10.5, 13.5);
  } else if (n == "search") {
    magnifier(g, 10.5, 10.5, 6.75, 20.5);
  } else if (n == "find-replace") {
    magnifier(g, 9, 8.5, 5, 14.8);
    g.line(5, 19.5, 19.5, 19.5);
    g.poly({{16.8, 16.8}, {19.5, 19.5}, {16.8, 22.2}});
  } else if (n == "fit-width") {
    g.stroke(rr(3, 5, 18, 14, 2.5));
    g.line(6.5, 12, 17.5, 12);
    g.poly({{9, 9.5}, {6.5, 12}, {9, 14.5}});
    g.poly({{15, 9.5}, {17.5, 12}, {15, 14.5}});
  } else if (n == "fullscreen") {
    g.line(14, 10, 20, 4);
    g.poly({{15, 4}, {20, 4}, {20, 9}});
    g.line(10, 14, 4, 20);
    g.poly({{4, 15}, {4, 20}, {9, 20}});
  } else if (n == "facing-pages") {
    QPainterPath b;
    b.moveTo(12, 6.5);
    b.cubicTo(10, 5, 7, 4.5, 3.5, 5);
    b.lineTo(3.5, 18.5);
    b.cubicTo(7, 18, 10, 18.5, 12, 20);
    b.cubicTo(14, 18.5, 17, 18, 20.5, 18.5);
    b.lineTo(20.5, 5);
    b.cubicTo(17, 4.5, 14, 5, 12, 6.5);
    b.closeSubpath();
    g.stroke(b);
    g.line(12, 6.5, 12, 20);
  } else if (n == "night") {
    QPainterPath a = circle(11.5, 12.5, 8);
    g.stroke(a.subtracted(circle(17, 7.5, 6.5)));
  } else if (n == "print") {
    QPainterPath t;
    t.moveTo(7, 8.5);
    t.lineTo(7, 4.5);
    t.quadTo(7, 3.5, 8, 3.5);
    t.lineTo(16, 3.5);
    t.quadTo(17, 3.5, 17, 4.5);
    t.lineTo(17, 8.5);
    g.stroke(t);
    QPainterPath b;
    b.moveTo(7, 16.5);
    b.lineTo(5.5, 16.5);
    b.quadTo(3.5, 16.5, 3.5, 14.5);
    b.lineTo(3.5, 10.5);
    b.quadTo(3.5, 8.5, 5.5, 8.5);
    b.lineTo(18.5, 8.5);
    b.quadTo(20.5, 8.5, 20.5, 10.5);
    b.lineTo(20.5, 14.5);
    b.quadTo(20.5, 16.5, 18.5, 16.5);
    b.lineTo(17, 16.5);
    g.stroke(b);
    g.stroke(rr(7, 13.5, 10, 7, 1));
    g.fill(circle(17, 11.3, 0.9), g.ink);
  } else if (n == "merge") {
    QPainterPath m;
    m.moveTo(6, 3.5);
    m.lineTo(6, 7.5);
    m.cubicTo(6, 11, 12, 11.5, 12, 15);
    m.lineTo(12, 20.5);
    m.moveTo(18, 3.5);
    m.lineTo(18, 7.5);
    m.cubicTo(18, 11, 12, 11.5, 12, 15);
    g.stroke(m);
    g.poly({{9, 17.5}, {12, 20.5}, {15, 17.5}});
  } else if (n == "split") {
    QPainterPath m;
    m.moveTo(12, 3.5);
    m.lineTo(12, 9);
    m.cubicTo(12, 12.5, 6, 12.5, 6, 16);
    m.lineTo(6, 20);
    m.moveTo(12, 9);
    m.cubicTo(12, 12.5, 18, 12.5, 18, 16);
    m.lineTo(18, 20);
    g.stroke(m);
    g.poly({{3.5, 17.5}, {6, 20}, {8.5, 17.5}});
    g.poly({{15.5, 17.5}, {18, 20}, {20.5, 17.5}});
  } else if (n == "extract") {
    g.stroke(docOutline(3.5, 3.5, 15.5, 20.5, 4.5));
    QPainterPath a;
    a.moveTo(9.5, 13);
    a.lineTo(20.5, 13);
    a.moveTo(17, 9.5);
    a.lineTo(20.5, 13);
    a.lineTo(17, 16.5);
    g.knock(a);
    g.stroke(a);
  } else if (n == "ocr") {
    QPainterPath c;
    c.moveTo(3.5, 8);
    c.lineTo(3.5, 5.5);
    c.quadTo(3.5, 3.5, 5.5, 3.5);
    c.lineTo(8, 3.5);
    c.moveTo(16, 3.5);
    c.lineTo(18.5, 3.5);
    c.quadTo(20.5, 3.5, 20.5, 5.5);
    c.lineTo(20.5, 8);
    c.moveTo(20.5, 16);
    c.lineTo(20.5, 18.5);
    c.quadTo(20.5, 20.5, 18.5, 20.5);
    c.lineTo(16, 20.5);
    c.moveTo(8, 20.5);
    c.lineTo(5.5, 20.5);
    c.quadTo(3.5, 20.5, 3.5, 18.5);
    c.lineTo(3.5, 16);
    g.stroke(c);
    g.line(8, 10, 16, 10);
    g.line(8, 14, 13.5, 14);
  } else if (n == "lock" || n == "unlock") {
    g.stroke(rr(5, 10.5, 14, 10, 2.5));
    QPainterPath s;
    s.moveTo(8, 10.5);
    s.lineTo(8, 7.5);
    s.arcTo(QRectF(8, 3.5, 8, 8), 180, -180);
    if (n == "lock") s.lineTo(16, 10.5);
    g.stroke(s);
    g.fill(circle(12, 15.5, 1.3), g.ink);
  } else if (n == "sidebar") {
    g.stroke(rr(3, 4.5, 18, 15, 3));
    g.line(9.5, 4.5, 9.5, 19.5);
    g.line(5.5, 8.5, 7, 8.5, {}, 0.8);
    g.line(5.5, 11.5, 7, 11.5, {}, 0.8);
  } else if (n == "inspector") {  // right-side property panel: the sidebar glyph, mirrored
    g.stroke(rr(3, 4.5, 18, 15, 3));
    g.line(14.5, 4.5, 14.5, 19.5);
    g.line(17, 8.5, 18.5, 8.5, {}, 0.8);
    g.line(17, 11.5, 18.5, 11.5, {}, 0.8);
    g.line(17, 14.5, 18.5, 14.5, {}, 0.8);
  } else if (n == "settings") {
    QPainterPath gear;
    const qreal R = 9, r = 6.6;
    auto pt = [](qreal rad, qreal deg) {
      const qreal a = deg * 3.14159265358979 / 180;
      return QPointF(12 + rad * std::cos(a), 12 + rad * std::sin(a));
    };
    for (int k = 0; k < 8; ++k) {
      const qreal a = k * 45;
      if (k == 0) gear.moveTo(pt(r, a - 13)); else gear.lineTo(pt(r, a - 13));
      gear.lineTo(pt(R, a - 7));
      gear.lineTo(pt(R, a + 7));
      gear.lineTo(pt(r, a + 13));
    }
    gear.closeSubpath();
    g.stroke(gear);
    g.stroke(circle(12, 12, 2.8));
  } else if (n == "pdf") {  // a document tab: page outline with a red band
    QPainterPath d = docOutline(5, 2.5, 19, 21.5, 5);
    g.fill(d, g.paper);
    g.stroke(d, {}, 0.9);
    g.fill(rr(3, 12, 13, 6.5, 1.6), g.red);
    g.line(6, 15.25, 13, 15.25, g.paper, 0.9);
  } else if (n == "create-pdf") {
    g.stroke(docOutline(4.5, 2.5, 17.5, 21.5, 4.5));
    g.knock(circle(17.5, 17.5, 4.2), 1);
    g.stroke(circle(17.5, 17.5, 4.2));
    g.line(17.5, 15.5, 17.5, 19.5);
    g.line(15.5, 17.5, 19.5, 17.5);
  } else if (n == "organize") {  // four pages in a grid
    g.stroke(rr(3.5, 3.5, 7, 7, 1.5));
    g.stroke(rr(13.5, 3.5, 7, 7, 1.5));
    g.stroke(rr(3.5, 13.5, 7, 7, 1.5));
    g.stroke(rr(13.5, 13.5, 7, 7, 1.5));
  } else if (n == "compress") {  // page squeezed between two arrows
    g.stroke(rr(6, 8.5, 12, 7, 1.5));
    g.line(12, 2.5, 12, 6);
    g.poly({{9.8, 4}, {12, 6.2}, {14.2, 4}});
    g.line(12, 21.5, 12, 18);
    g.poly({{9.8, 20}, {12, 17.8}, {14.2, 20}});
  } else if (n == "certificate") {  // document with a rosette
    QPainterPath d;
    d.moveTo(13, 20.5);
    d.lineTo(5.5, 20.5);
    d.quadTo(3.5, 20.5, 3.5, 18.5);
    d.lineTo(3.5, 5.5);
    d.quadTo(3.5, 3.5, 5.5, 3.5);
    d.lineTo(18.5, 3.5);
    d.quadTo(20.5, 3.5, 20.5, 5.5);
    d.lineTo(20.5, 9);
    g.stroke(d);
    g.line(7, 8, 14, 8);
    g.line(7, 11.5, 11, 11.5);
    g.stroke(circle(17, 14, 3.2));
    g.poly({{15.2, 16.8}, {14.6, 21}, {17, 19.8}, {19.4, 21}, {18.8, 16.8}});
  } else if (n == "accessibility") {  // a figure in a circle
    g.stroke(circle(12, 12, 9));
    g.fill(circle(12, 7.4, 1.5), g.ink);
    g.line(7.5, 10.2, 16.5, 10.2);
    g.poly({{9.6, 18}, {12, 13.2}, {14.4, 18}});
    g.line(12, 10.2, 12, 13.2);
  } else if (n == "tools") {  // four rounded tiles, one tinted
    g.stroke(rr(3.5, 3.5, 7, 7, 2));
    g.stroke(rr(13.5, 3.5, 7, 7, 2));
    g.stroke(rr(3.5, 13.5, 7, 7, 2));
    g.fill(rr(13.5, 13.5, 7, 7, 2), g.accent);
  } else if (n == "app") {
    QPainterPath d = docOutline(5, 2.5, 19, 21.5, 5);
    g.fill(d, g.paper);
    g.stroke(d, {}, 0.9);
    g.line(8.5, 12, 15.5, 12, g.accent);
    g.line(8.5, 15, 15.5, 15, g.accent);
    g.line(8.5, 18, 12.5, 18, g.accent);
  } else {
    return false;
  }
  return true;
}

void paintGlyph(QPainter& p, const QString& name, qreal size, bool dark, QIcon::Mode mode,
                QRgb tint = 0) {
  // ~1.5 px at 16 px, a little heavier as the icon grows (Apple-like optical scaling).
  const qreal px = 1.5 * std::pow(size / 16.0, 0.4);
  Painter g{p, px * 24.0 / size, {}, {}, {}, {}, {}};
  if (dark) {
    g.ink = QColor(229, 229, 234);
    g.accent = QColor(10, 132, 255);
    g.red = QColor(255, 69, 58);
    g.yellow = QColor(255, 214, 10);
    g.paper = QColor(44, 44, 46);
  } else {
    g.ink = QColor(58, 58, 60);
    g.accent = QColor(0, 122, 255);
    g.red = QColor(255, 59, 48);
    g.yellow = QColor(255, 204, 0);
    g.paper = Qt::white;
  }
  if (tint) {  // one colour for the whole glyph, a little lighter on dark backgrounds
    const QColor t = dark ? QColor::fromRgb(tint).lighter(125) : QColor::fromRgb(tint);
    g.ink = g.accent = g.red = t;
  }
  if (mode == QIcon::Selected && name != "app")  // on an accent-coloured selection
    g.ink = g.accent = g.red = g.paper = Qt::white, g.yellow = QColor(255, 255, 255, 150);
  p.save();
  p.scale(size / 24.0, size / 24.0);
  drawGlyph(g, name);
  p.restore();
}

class LineIconEngine : public QIconEngine {
 public:
  LineIconEngine(const QString& name, int scheme, QRgb tint = 0)
      : name_(name), scheme_(scheme), tint_(tint) {}

  void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
    const qreal dpr = painter->device() ? painter->device()->devicePixelRatio() : 1.0;
    painter->drawPixmap(rect, scaledPixmap(rect.size(), mode, state, dpr));
  }
  QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
    return scaledPixmap(size, mode, state, 1.0);
  }
  QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State, qreal scale) override {
    if (size.isEmpty()) return {};
    if (scale <= 0) scale = 1;
    const bool dark = scheme_ < 0 ? g_dark : scheme_ == 1;
    const QString key = QStringLiteral("epicon:%1:%2x%3:%4:%5:%6:%7")
                            .arg(name_)
                            .arg(size.width())
                            .arg(size.height())
                            .arg(int(mode))
                            .arg(int(dark))
                            .arg(scale)
                            .arg(tint_);
    QPixmap pm;
    if (QPixmapCache::find(key, &pm)) return pm;
    pm = QPixmap((QSizeF(size) * scale).toSize());
    pm.fill(Qt::transparent);
    pm.setDevicePixelRatio(scale);
    {
      QPainter p(&pm);
      p.setRenderHint(QPainter::Antialiasing);
      const qreal s = qMin(size.width(), size.height());
      p.translate((size.width() - s) / 2.0, (size.height() - s) / 2.0);
      paintGlyph(p, name_, s, dark, mode, tint_);
      if (mode == QIcon::Disabled) {
        p.resetTransform();
        p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        p.fillRect(QRect(QPoint(0, 0), pm.size()), QColor(0, 0, 0, dark ? 80 : 95));
      }
    }
    QPixmapCache::insert(key, pm);
    return pm;
  }
  QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override { return size; }
  QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override {
    return {{16, 16}, {20, 20}, {24, 24}, {32, 32}, {48, 48}, {64, 64}};
  }
  QString key() const override { return QStringLiteral("EasyPdfLineIcon"); }
  QString iconName() override { return name_; }
  bool isNull() override { return false; }
  QIconEngine* clone() const override { return new LineIconEngine(name_, scheme_, tint_); }

 private:
  QString name_;
  int scheme_;  // -1 follow global, 0 light, 1 dark
  QRgb tint_;   // 0 = the usual neutral ink
};

}  // namespace

QIcon makeIcon(const QString& name) { return QIcon(new LineIconEngine(name, -1)); }

QIcon makeIcon(const QString& name, bool dark) {
  return QIcon(new LineIconEngine(name, dark ? 1 : 0));
}

QIcon makeIcon(const QString& name, QRgb tint) { return QIcon(new LineIconEngine(name, -1, tint)); }

void setIconDarkMode(bool dark) { g_dark = dark; }

bool iconDarkMode() { return g_dark; }

QStringList iconNames() {
  QStringList l;
  for (const char* n : kNames) l << QLatin1String(n);
  return l;
}
