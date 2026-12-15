#include "icons.h"

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace {

QPixmap draw(const QString& name, int s) {
  QPixmap pm(s, s);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing);
  p.scale(s / 24.0, s / 24.0);
  QPen pen(QColor(50, 50, 60), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
  p.setPen(pen);
  p.setBrush(Qt::NoBrush);
  auto text = [&](const QString& t, int px, bool bold = true, QColor c = QColor(50, 50, 60)) {
    QFont f;
    f.setPixelSize(px);
    f.setBold(bold);
    p.setFont(f);
    p.setPen(c);
    p.drawText(QRectF(0, 0, 24, 24), Qt::AlignCenter, t);
    p.setPen(pen);
  };

  if (name == "open") {
    p.drawRect(QRectF(3, 7, 18, 13));
    p.drawLine(QPointF(3, 7), QPointF(8, 4));
    p.drawLine(QPointF(8, 4), QPointF(12, 7));
  } else if (name == "save") {
    p.drawRoundedRect(QRectF(3.5, 3.5, 17, 17), 2, 2);
    p.drawRect(QRectF(7, 3.5, 10, 6));
    p.drawRect(QRectF(7, 13, 10, 7.5));
  } else if (name == "undo" || name == "redo") {
    QPainterPath path;
    if (name == "undo") {
      path.moveTo(19, 18);
      path.cubicTo(19, 9, 12, 8, 6, 9);
      p.drawPath(path);
      p.drawLine(QPointF(6, 9), QPointF(10, 5));
      p.drawLine(QPointF(6, 9), QPointF(10, 13));
    } else {
      path.moveTo(5, 18);
      path.cubicTo(5, 9, 12, 8, 18, 9);
      p.drawPath(path);
      p.drawLine(QPointF(18, 9), QPointF(14, 5));
      p.drawLine(QPointF(18, 9), QPointF(14, 13));
    }
  } else if (name == "select") {
    text("I", 18, false);
  } else if (name == "hand") {
    QPainterPath path;
    path.moveTo(8, 21);
    path.lineTo(5, 13);
    path.lineTo(7, 12);
    path.lineTo(9, 15);
    path.lineTo(9, 5);
    path.lineTo(11, 5);
    path.lineTo(11, 11);
    path.lineTo(11, 4);
    path.lineTo(13, 4);
    path.lineTo(13, 11);
    path.lineTo(13, 5);
    path.lineTo(15, 5);
    path.lineTo(15, 12);
    path.lineTo(15, 7);
    path.lineTo(17, 7);
    path.lineTo(17, 16);
    path.lineTo(15, 21);
    path.closeSubpath();
    p.drawPath(path);
  } else if (name == "highlight") {
    p.fillRect(QRectF(2, 13, 20, 7), QColor(255, 220, 0));
    text("ab", 13);
  } else if (name == "underline") {
    text("U", 16);
    p.setPen(QPen(QColor(220, 0, 0), 2));
    p.drawLine(QPointF(5, 21), QPointF(19, 21));
  } else if (name == "strikeout") {
    text("S", 16);
    p.setPen(QPen(QColor(220, 0, 0), 2));
    p.drawLine(QPointF(4, 12), QPointF(20, 12));
  } else if (name == "ink") {
    QPainterPath path;
    path.moveTo(3, 17);
    path.cubicTo(7, 5, 10, 22, 14, 10);
    path.cubicTo(16, 5, 19, 9, 21, 7);
    p.setPen(QPen(QColor(0, 80, 220), 2.2, Qt::SolidLine, Qt::RoundCap));
    p.drawPath(path);
  } else if (name == "rect") {
    p.setPen(QPen(QColor(220, 0, 0), 2));
    p.drawRect(QRectF(4, 6, 16, 12));
  } else if (name == "ellipse") {
    p.setPen(QPen(QColor(220, 0, 0), 2));
    p.drawEllipse(QRectF(3, 6, 18, 12));
  } else if (name == "note") {
    p.setBrush(QColor(255, 220, 0));
    p.drawRect(QRectF(4, 4, 16, 13));
    p.drawLine(QPointF(8, 17), QPointF(8, 21));
    p.drawLine(QPointF(8, 21), QPointF(12, 17));
  } else if (name == "text") {
    text("T", 18);
    p.drawRect(QRectF(2.5, 2.5, 19, 19));
  } else if (name == "image") {
    p.drawRect(QRectF(3, 5, 18, 14));
    p.drawEllipse(QRectF(6, 8, 4, 4));
    p.drawLine(QPointF(4, 18), QPointF(11, 12));
    p.drawLine(QPointF(11, 12), QPointF(15, 15));
    p.drawLine(QPointF(15, 15), QPointF(20, 10));
  } else if (name == "sign") {
    QPainterPath path;
    path.moveTo(3, 16);
    path.cubicTo(6, 4, 9, 22, 12, 12);
    path.cubicTo(13, 9, 15, 17, 18, 13);
    p.setPen(QPen(QColor(0, 0, 140), 1.8));
    p.drawPath(path);
    p.setPen(pen);
    p.drawLine(QPointF(3, 20), QPointF(21, 20));
  } else if (name == "eraser") {
    p.setBrush(QColor(255, 170, 180));
    QPolygonF poly;
    poly << QPointF(4, 15) << QPointF(13, 6) << QPointF(20, 13) << QPointF(13, 20) << QPointF(9, 20);
    p.drawPolygon(poly);
  } else if (name == "rotate-left" || name == "rotate-right") {
    bool left = name == "rotate-left";
    p.drawArc(QRectF(5, 5, 14, 14), left ? 30 * 16 : 150 * 16, left ? 280 * 16 : -280 * 16);
    QPointF tip = left ? QPointF(17, 5) : QPointF(7, 5);
    p.drawLine(tip, tip + QPointF(left ? -1 : 1, 5));
    p.drawLine(tip, tip + QPointF(left ? -5 : 5, 1));
  } else if (name == "delete-page") {
    p.drawRect(QRectF(5, 3, 14, 18));
    p.setPen(QPen(QColor(220, 0, 0), 2));
    p.drawLine(QPointF(8, 9), QPointF(16, 17));
    p.drawLine(QPointF(16, 9), QPointF(8, 17));
  } else if (name == "insert-page") {
    p.drawRect(QRectF(5, 3, 14, 18));
    p.setPen(QPen(QColor(0, 150, 0), 2));
    p.drawLine(QPointF(12, 8), QPointF(12, 16));
    p.drawLine(QPointF(8, 12), QPointF(16, 12));
  } else if (name == "zoom-in" || name == "zoom-out") {
    p.drawEllipse(QRectF(3, 3, 13, 13));
    p.drawLine(QPointF(14, 14), QPointF(21, 21));
    p.drawLine(QPointF(6.5, 9.5), QPointF(12.5, 9.5));
    if (name == "zoom-in") p.drawLine(QPointF(9.5, 6.5), QPointF(9.5, 12.5));
  } else if (name == "fit-width") {
    p.drawRect(QRectF(3, 5, 18, 14));
    p.drawLine(QPointF(6, 12), QPointF(18, 12));
    p.drawLine(QPointF(6, 12), QPointF(9, 9));
    p.drawLine(QPointF(6, 12), QPointF(9, 15));
    p.drawLine(QPointF(18, 12), QPointF(15, 9));
    p.drawLine(QPointF(18, 12), QPointF(15, 15));
  } else if (name == "search") {
    p.drawEllipse(QRectF(3, 3, 13, 13));
    p.drawLine(QPointF(14, 14), QPointF(21, 21));
  } else if (name == "app") {
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(214, 40, 40));
    p.drawRoundedRect(QRectF(2, 2, 20, 20), 4, 4);
    text("E", 15, true, Qt::white);
  }
  return pm;
}

}  // namespace

QIcon makeIcon(const QString& name) {
  QIcon icon;
  for (int s : {16, 24, 32, 48, 64}) icon.addPixmap(draw(name, s));
  return icon;
}
