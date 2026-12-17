// make-icons: paints the EasyPdf Editor application icon at every size we ship.
//
//   make-icons <outdir> [--preview <png>] [--zoom <dir>] [--font <ttf>]
//
// Writes <outdir>/easypdf-{16,24,32,48,64,128,256,512,1024}.png and the
// master <outdir>/easypdf.svg (same geometry, letters as outlines).
//
// Design, in the style of current macOS app icons: a blue continuous-corner
// rounded square ("squircle", 824/1024 of the canvas with a soft drop shadow),
// a white sheet with a folded top-right corner and a gentle shadow, two grey
// text lines, a large blue "PDF" and an orange pencil laid across the lower
// right corner of the sheet. No dark outlines; depth comes from gradients and
// blurred shadows only. All of it is original artwork; letters are DejaVu Sans
// Bold (free licence).
//
// 64 px and up are painted from the 1024-unit master geometry. 48 px uses the
// same geometry on a squircle with a 2 px margin and no outer shadow.
// 16/24/32 px are hand-tuned: the squircle is (nearly) full-bleed, the sheet
// sits on whole pixels, "PDF" is pixel lettering and the pencil is drawn on
// the pixel diagonal. Everything is deterministic (no randomness, no system
// font lookup beyond the given TTF).
// Needs only QtGui; run with QT_QPA_PLATFORM=offscreen.
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QStringList>
#include <QTransform>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

// ------------------------------------------------------------ palette
// Keep in sync with writeSvg().
const QColor kBaseTop(0x5c, 0xb3, 0xff);
const QColor kBaseBottom(0x1a, 0x6c, 0xe8);
const QColor kSheetTop(0xff, 0xff, 0xff);
const QColor kSheetBottom(0xf1, 0xf5, 0xfa);
const QColor kFoldLight(0xf7, 0xf9, 0xfc);
const QColor kFoldDark(0xc3, 0xce, 0xdc);
const QColor kFoldSmall(0xdc, 0xe3, 0xec);  // flap fill at 24/32 px
const QColor kLine(0xcf, 0xd8, 0xe3);
const QColor kInkTop(0x2b, 0x80, 0xf5);
const QColor kInkBottom(0x15, 0x5e, 0xd6);
const QColor kShadow(0x05, 0x1f, 0x4d);   // navy, used with alpha
// Pencil: three body facets, wood, graphite, ferrule, eraser.
const QColor kBodyLight(0xff, 0xcc, 0x5c);
const QColor kBodyMid(0xff, 0xad, 0x2a);
const QColor kBodyDark(0xef, 0x8c, 0x12);
const QColor kWoodLight(0xf8, 0xdf, 0xb8);
const QColor kWoodDark(0xe8, 0xc3, 0x90);
const QColor kLead(0x3b, 0x41, 0x4d);
const QColor kFerLight(0xee, 0xf1, 0xf5);
const QColor kFerMid(0xc9, 0xd0, 0xd9);
const QColor kFerDark(0xa2, 0xad, 0xba);
const QColor kEraser(0xff, 0x8f, 0x9e);
const QColor kEraserLight(0xff, 0xb3, 0xbe);

QColor withAlpha(QColor c, int a) { c.setAlpha(a); return c; }

// ------------------------------------------------------------ master geometry
// 1024-unit canvas, squircle 100..924 (the macOS icon grid).
constexpr double kSqMin = 100, kSqMax = 924, kSqRadius = 185.4, kSmoothing = 0.6;
const QRectF kSheet(262, 176, 500, 636);   // x 262..762, y 176..812
constexpr double kSheetRadius = 40, kFold = 150;
struct Bar { double x0, x1, y, h; };
const Bar kBars[2] = {{322, 560, 296, 30}, {322, 700, 362, 30}};
const QRectF kLetterBox(304, 426, 416, 156);
// Pencil: tip position, length along its axis, width; it runs up-right at 45 deg.
constexpr double kPenTipX = 560, kPenTipY = 800, kPenLen = 420, kPenW = 86;
constexpr double kPenLead = 40, kPenCone = 110, kPenBody = 330, kPenFer = 376, kPenEndR = 18;

// Continuous-curvature rounded square (corner smoothing as in Figma's
// "iOS corners"): each corner is cubic - circular arc - cubic. The arc is
// itself written as a cubic so the path holds only lines and cubics.
QPainterPath squircle(const QRectF& r, double R, double xi = kSmoothing) {
  const double p = (1 + xi) * R;
  const double arcDeg = 90 * (1 - xi);
  const double arcLen = std::sin(arcDeg / 2 * M_PI / 180) * R * std::sqrt(2.0);
  const double alpha = (90 - arcDeg) / 2;
  const double p3p4 = R * std::tan(alpha / 2 * M_PI / 180);
  const double beta = 45 * xi;
  const double c = p3p4 * std::cos(beta * M_PI / 180);
  const double d = c * std::tan(beta * M_PI / 180);
  const double b = (p - arcLen - c - d) / 3, a = 2 * b;

  // Top-right corner in coordinates relative to the corner point.
  const QPointF s(-p, 0);
  const QPointF c1 = s + QPointF(a, 0), c2 = s + QPointF(a + b, 0), e1 = s + QPointF(a + b + c, d);
  const QPointF e2 = e1 + QPointF(arcLen, arcLen);
  const QPointF ctr(-R, R);
  const double kk = 4.0 / 3.0 * std::tan(arcDeg * M_PI / 180 / 4) * R;
  auto perp = [&](QPointF v) {  // unit tangent at radius v, oriented from e1 to e2
    QPointF t(-v.y(), v.x());
    const double l = std::hypot(t.x(), t.y());
    t /= l;
    const QPointF chord = e2 - e1;
    if (t.x() * chord.x() + t.y() * chord.y() < 0) t = -t;
    return t;
  };
  const QPointF a1 = e1 + kk * perp(e1 - ctr), a2 = e2 - kk * perp(e2 - ctr);
  const QPointF c3 = e2 + QPointF(d, c), c4 = e2 + QPointF(d, b + c), end = e2 + QPointF(d, a + b + c);

  // Corner frames: origin and the images of local x and y.
  struct F { QPointF o; QPointF ux, uy; };
  const F frames[4] = {
      {r.topRight(), {1, 0}, {0, 1}},
      {r.bottomRight(), {0, 1}, {-1, 0}},
      {r.bottomLeft(), {-1, 0}, {0, -1}},
      {r.topLeft(), {0, -1}, {1, 0}},
  };
  QPainterPath path;
  for (int i = 0; i < 4; ++i) {
    const F& f = frames[i];
    auto M = [&](QPointF q) { return f.o + q.x() * f.ux + q.y() * f.uy; };
    if (i == 0) path.moveTo(M(s)); else path.lineTo(M(s));
    path.cubicTo(M(c1), M(c2), M(e1));
    path.cubicTo(M(a1), M(a2), M(e2));
    path.cubicTo(M(c3), M(c4), M(end));
  }
  path.closeSubpath();
  return path;
}

// Sheet outline with the top-right corner cut off along the fold.
QPainterPath sheetPath(const QRectF& r, double rad, double fold) {
  const double x0 = r.left(), y0 = r.top(), x1 = r.right(), y1 = r.bottom();
  QPainterPath p;
  p.moveTo(x0 + rad, y0);
  p.lineTo(x1 - fold, y0);
  p.lineTo(x1, y0 + fold);
  p.lineTo(x1, y1 - rad);
  p.quadTo(x1, y1, x1 - rad, y1);
  p.lineTo(x0 + rad, y1);
  p.quadTo(x0, y1, x0, y1 - rad);
  p.lineTo(x0, y0 + rad);
  p.quadTo(x0, y0, x0 + rad, y0);
  p.closeSubpath();
  return p;
}

// The folded-down flap: right triangle whose inner corner is softly rounded.
QPainterPath flapPath(const QRectF& r, double fold, double rr) {
  const double x1 = r.right(), y0 = r.top();
  QPainterPath p;
  p.moveTo(x1 - fold, y0);
  p.lineTo(x1 - fold, y0 + fold - rr);
  p.quadTo(x1 - fold, y0 + fold, x1 - fold + rr, y0 + fold);
  p.lineTo(x1, y0 + fold);
  p.closeSubpath();
  return p;
}

// Pencil parts in local coordinates: tip at the origin, axis along +x,
// width kPenW centred on y = 0. Upper (-y) facets are lit.
struct Part { QPainterPath path; QColor color; };
QPainterPath pencilOutline() {
  const double h = kPenW / 2, E = kPenLen, rr = kPenEndR;
  QPainterPath p;
  p.moveTo(0, 0);
  p.lineTo(kPenCone, -h);
  p.lineTo(E - rr, -h);
  p.quadTo(E, -h, E, -h + rr);
  p.lineTo(E, h - rr);
  p.quadTo(E, h, E - rr, h);
  p.lineTo(kPenCone, h);
  p.closeSubpath();
  return p;
}
std::vector<Part> pencilParts() {
  const double h = kPenW / 2, t = kPenW / 6, E = kPenLen, rr = kPenEndR;
  auto rect = [](double x0, double y0, double x1, double y1) {
    QPainterPath p;
    p.addRect(QRectF(x0, y0, x1 - x0, y1 - y0));
    return p;
  };
  auto tri = [](QPointF a, QPointF b, QPointF c) {
    QPainterPath p;
    p.moveTo(a); p.lineTo(b); p.lineTo(c); p.closeSubpath();
    return p;
  };
  std::vector<Part> v;
  v.push_back({tri({0, 0}, {kPenCone, -h}, {kPenCone, 0}), kWoodLight});
  v.push_back({tri({0, 0}, {kPenCone, 0}, {kPenCone, h}), kWoodDark});
  const double lh = h * kPenLead / kPenCone;
  v.push_back({tri({0, 0}, {kPenLead, -lh}, {kPenLead, lh}), kLead});
  v.push_back({rect(kPenCone, -h, kPenBody, -t), kBodyLight});
  v.push_back({rect(kPenCone, -t, kPenBody, t), kBodyMid});
  v.push_back({rect(kPenCone, t, kPenBody, h), kBodyDark});
  v.push_back({rect(kPenBody, -h, kPenFer, -t), kFerLight});
  v.push_back({rect(kPenBody, -t, kPenFer, t), kFerMid});
  v.push_back({rect(kPenBody, t, kPenFer, h), kFerDark});
  QPainterPath er;
  er.moveTo(kPenFer, -h);
  er.lineTo(E - rr, -h);
  er.quadTo(E, -h, E, -h + rr);
  er.lineTo(E, h - rr);
  er.quadTo(E, h, E - rr, h);
  er.lineTo(kPenFer, h);
  er.closeSubpath();
  v.push_back({er, kEraser});
  v.push_back({rect(kPenFer, -h + 2, E - rr, -t), kEraserLight});
  return v;
}

// ------------------------------------------------------------ text
QString gFontFamily;

QPainterPath textPath(const QString& text) {
  QFont f(gFontFamily);
  f.setPixelSize(200);
  f.setWeight(QFont::Bold);
  QPainterPath path;
  path.addText(0, 0, f, text);
  return path;
}

// "PDF" fitted (centred, aspect kept) into `box`. With snap, the letter
// height is a whole number of pixels and sits on pixel edges so horizontal
// strokes stay crisp at small sizes.
QPainterPath fittedText(const QRectF& box, bool snap) {
  QPainterPath path = textPath("PDF");
  const QRectF br = path.boundingRect();
  double k = std::min(box.width() / br.width(), box.height() / br.height());
  double top = box.center().y() - br.height() * k / 2;
  if (snap) {
    const double h = std::max(1.0, std::floor(br.height() * k));
    k = h / br.height();
    top = std::round(box.center().y() - h / 2);
  }
  QTransform t;
  t.translate(box.center().x(), top);
  t.scale(k, k);
  t.translate(-br.center().x(), -br.top());
  return t.map(path);
}

// ------------------------------------------------------------ blur
// Three box-blur passes (close to a Gaussian with sigma^2 = r(r+1)) on a
// premultiplied ARGB image, in place.
void boxBlur(QImage& img, int r) {
  if (r <= 0) return;
  const int w = img.width(), h = img.height();
  std::vector<int> buf(std::max(w, h) * 4);
  for (int pass = 0; pass < 3; ++pass) {
    for (int dir = 0; dir < 2; ++dir) {
      const int len = dir == 0 ? w : h, lines = dir == 0 ? h : w;
      for (int l = 0; l < lines; ++l) {
        auto px = [&](int i) -> QRgb& {
          return dir == 0 ? reinterpret_cast<QRgb*>(img.scanLine(l))[i]
                          : reinterpret_cast<QRgb*>(img.scanLine(i))[l];
        };
        for (int i = 0; i < len; ++i) {
          const QRgb c = px(i);
          buf[4 * i] = qAlpha(c); buf[4 * i + 1] = qRed(c);
          buf[4 * i + 2] = qGreen(c); buf[4 * i + 3] = qBlue(c);
        }
        const int div = 2 * r + 1;
        int sum[4] = {0, 0, 0, 0};
        auto at = [&](int i, int ch) { return (i < 0 || i >= len) ? 0 : buf[4 * i + ch]; };
        for (int i = -r; i <= r; ++i)
          for (int ch = 0; ch < 4; ++ch) sum[ch] += at(i, ch);
        for (int i = 0; i < len; ++i) {
          px(i) = qRgba((sum[1] + div / 2) / div, (sum[2] + div / 2) / div, (sum[3] + div / 2) / div,
                        (sum[0] + div / 2) / div);
          for (int ch = 0; ch < 4; ++ch) sum[ch] += at(i + r + 1, ch) - at(i - r, ch);
        }
      }
    }
  }
}

int blurRadiusFor(double sigma) {
  return int(std::lround(std::sqrt(sigma * sigma + 0.25) - 0.5));
}

// Paints a blurred, offset copy of `path` (device coordinates).
void dropShadow(QPainter& p, int n, const QPainterPath& path, QPointF offset, double sigma, int alpha) {
  QImage layer(n, n, QImage::Format_ARGB32_Premultiplied);
  layer.fill(Qt::transparent);
  {
    QPainter q(&layer);
    q.setRenderHint(QPainter::Antialiasing);
    q.setPen(Qt::NoPen);
    q.setBrush(withAlpha(kShadow, alpha));
    q.drawPath(path.translated(offset));
  }
  boxBlur(layer, blurRadiusFor(sigma));
  p.drawImage(0, 0, layer);
}

QLinearGradient vgrad(double y0, double y1, const QColor& a, const QColor& b) {
  QLinearGradient g(0, y0, 0, y1);
  g.setColorAt(0, a);
  g.setColorAt(1, b);
  return g;
}

// ------------------------------------------------------------ vector sizes
// Paints the master design. `sq` is the squircle rectangle in device pixels;
// every other master coordinate is placed relative to it.
QImage paintVector(int n, const QRectF& sq, bool outerShadow) {
  QImage img(n, n, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::transparent);
  QPainter p(&img);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(Qt::NoPen);
  const double k = sq.width() / (kSqMax - kSqMin);
  auto X = [&](double v) { return sq.left() + (v - kSqMin) * k; };
  auto Y = [&](double v) { return sq.top() + (v - kSqMin) * k; };
  auto SX = [&](double v) { return std::round(X(v)); };
  auto SY = [&](double v) { return std::round(Y(v)); };

  // Base.
  const QPainterPath base = squircle(sq, kSqRadius * k);
  if (outerShadow) {
    dropShadow(p, n, base, QPointF(0, 10 * k), 14 * k, 70);
    dropShadow(p, n, base, QPointF(0, 2 * k), 2.5 * k, 50);
  }
  p.setBrush(vgrad(sq.top(), sq.bottom(), kBaseTop, kBaseBottom));
  p.drawPath(base);

  // Sheet (edges on whole pixels).
  const QRectF sheet(QPointF(SX(kSheet.left()), SY(kSheet.top())),
                     QPointF(SX(kSheet.right()), SY(kSheet.bottom())));
  const double fold = std::round(kFold * k), rad = std::max(1.0, kSheetRadius * k);
  const QPainterPath sp = sheetPath(sheet, rad, fold);
  dropShadow(p, n, sp, QPointF(0, 16 * k), 22 * k, 95);
  dropShadow(p, n, sp, QPointF(0, 3 * k), 3.5 * k, 45);
  p.setBrush(vgrad(sheet.top(), sheet.bottom(), kSheetTop, kSheetBottom));
  p.drawPath(sp);

  // Fold flap with a faint shadow on the sheet.
  const QPainterPath fp = flapPath(sheet, fold, std::max(1.0, 14 * k));
  p.save();
  p.setClipPath(sp);
  dropShadow(p, n, fp, QPointF(-5 * k, 9 * k), 9 * k, 55);
  p.restore();
  QLinearGradient fg(sheet.right() - fold, sheet.top() + fold, sheet.right() - fold / 2,
                     sheet.top() + fold / 2);
  fg.setColorAt(0, kFoldLight);
  fg.setColorAt(1, kFoldDark);
  p.setBrush(fg);
  p.drawPath(fp);

  // Text lines.
  p.setBrush(kLine);
  for (const Bar& b : kBars) {
    const double h = std::max(1.0, std::round(b.h * k));
    const double y = std::round(Y(b.y) - h / 2);
    p.drawRoundedRect(QRectF(SX(b.x0), y, SX(b.x1) - SX(b.x0), h), h / 2, h / 2);
  }

  // "PDF".
  const QRectF lb(X(kLetterBox.left()), Y(kLetterBox.top()), kLetterBox.width() * k,
                  kLetterBox.height() * k);
  const QPainterPath letters = fittedText(lb, true);
  const QRectF lr = letters.boundingRect();
  p.setBrush(vgrad(lr.top(), lr.bottom(), kInkTop, kInkBottom));
  p.drawPath(letters);

  // Pencil, with its shadow falling down-right onto the sheet and base.
  QTransform pt;
  pt.translate(X(kPenTipX), Y(kPenTipY));
  pt.rotate(-45);
  pt.scale(k, k);
  p.save();
  p.setClipPath(base);
  dropShadow(p, n, pt.map(pencilOutline()), QPointF(9 * k, 15 * k), 11 * k, 80);
  p.restore();
  p.save();
  p.setTransform(pt);
  p.setClipPath(pencilOutline());
  for (const Part& part : pencilParts()) {
    p.setBrush(part.color);
    p.drawPath(part.path);
  }
  p.restore();
  p.end();
  QImage out = img.convertToFormat(QImage::Format_ARGB32);
  // Outside the base only the outer shadow shows: give those pixels the exact
  // shadow colour, so un-premultiply rounding adds no noise (smaller PNGs).
  QImage mask(n, n, QImage::Format_Alpha8);
  mask.fill(0);
  QPainter m(&mask);
  m.setRenderHint(QPainter::Antialiasing);
  m.fillPath(base, Qt::black);
  m.end();
  const QRgb navy = kShadow.rgb() & 0xffffff;
  for (int y = 0; y < n; ++y) {
    QRgb* row = reinterpret_cast<QRgb*>(out.scanLine(y));
    const uchar* mr = mask.constScanLine(y);
    for (int x = 0; x < n; ++x)
      if (mr[x] == 0) row[x] = qAlpha(row[x]) ? (row[x] & 0xff000000u) | navy : 0;
  }
  return out;
}

// ------------------------------------------------------------ small sizes
// Pixel glyphs for "PDF". 3x5 (16 px), 4x6 with 2-px stems (24 px),
// 5x7 with 2-px stems (32 px).
const char* const kP3[] = {"###", "#.#", "###", "#..", "#.."};
const char* const kD3[] = {"##.", "#.#", "#.#", "#.#", "##."};
const char* const kF3[] = {"###", "#..", "##.", "#..", "#.."};
const char* const kP4[] = {"###.", "##.#", "##.#", "###.", "##..", "##.."};
const char* const kD4[] = {"###.", "##.#", "##.#", "##.#", "##.#", "###."};
const char* const kF4[] = {"####", "##..", "###.", "##..", "##..", "##.."};
const char* const kP5[] = {"####.", "##.##", "##.##", "####.", "##...", "##...", "##..."};
const char* const kD5[] = {"####.", "##.##", "##.##", "##.##", "##.##", "##.##", "####."};
const char* const kF5[] = {"#####", "##...", "##...", "####.", "##...", "##...", "##..."};

struct Small {
  int n;
  QRectF sq;              // squircle
  QRect sheet;            // whole pixels, inclusive-exclusive like QRect(x, y, w, h)
  int fold;               // fold size in pixels
  double sheetRadius;
  std::vector<QRect> bars;
  const char* const* glyphs[3];
  int gw, gh, gx, gy;     // glyph width/height, first glyph position
  bool pencil;
  int penTipX, penTipY, penW;              // tip pixel, width in pixel diagonals (odd)
  double penLead, penCone, penBody, penFer, penEnd;  // lengths in diagonal steps
};

void putPixel(QImage& img, int x, int y, const QColor& c) {
  if (x < 0 || y < 0 || x >= img.width() || y >= img.height()) return;
  QPainter p(&img);
  p.setCompositionMode(QPainter::CompositionMode_SourceAtop);  // stay inside the base
  p.fillRect(x, y, 1, 1, c);
}

// Pencil on the pixel diagonal: pixels with x+y within the band and x-y
// within the length. Upper-left diagonals are lit, lower-right ones shaded.
void pixelPencil(QImage& img, const Small& s) {
  const int half = s.penW / 2;
  const int q0 = s.penTipX + s.penTipY, a0 = s.penTipX - s.penTipY;
  for (int y = 0; y < s.n; ++y) {
    for (int x = 0; x < s.n; ++x) {
      const int q = x + y - q0, a = x - y - a0;
      if (a < 0) continue;
      const double d = a / 2.0;  // diagonal steps from the tip
      if (d > s.penEnd - 0.5 * std::abs(q)) continue;  // rounded end
      if (q == half + 1 && d >= s.penCone && d < s.penEnd) {  // cast shadow
        putPixel(img, x, y, withAlpha(kShadow, 70));
        continue;
      }
      if (std::abs(q) > half) continue;
      const int i = q + half;  // 0 = lit side
      QColor c;
      if (d < s.penCone) {
        if (std::abs(q) > d + 0.5) continue;  // taper
        c = d < s.penLead ? kLead : (q < 0 ? kWoodLight : (q > 0 ? kWoodDark : kWoodLight));
      } else if (d < s.penBody) {
        c = i == 0 ? kBodyLight : (i == s.penW - 1 ? kBodyDark : kBodyMid);
      } else if (d < s.penFer) {
        c = i == 0 ? kFerLight : (i == s.penW - 1 ? kFerDark : kFerMid);
      } else {
        c = i == 0 ? kEraserLight : kEraser;
      }
      putPixel(img, x, y, c);
    }
  }
}

QImage paintSmall(const Small& s) {
  QImage img(s.n, s.n, QImage::Format_ARGB32_Premultiplied);
  img.fill(Qt::transparent);
  {
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    const QPainterPath base = squircle(s.sq, 0.225 * s.sq.width());
    p.setBrush(vgrad(s.sq.top(), s.sq.bottom(), kBaseTop, kBaseBottom));
    p.drawPath(base);
    p.setClipPath(base);
    const QRectF sh(s.sheet);
    // One-pixel contact shadow under the sheet, a lighter one below it.
    p.fillRect(QRectF(sh.left() + 1, sh.bottom(), sh.width() - 2, 1), withAlpha(kShadow, 90));
    p.fillRect(QRectF(sh.left() + 1, sh.bottom() + 1, sh.width() - 2, 1), withAlpha(kShadow, 35));
    p.setClipping(false);
    const QPainterPath sp = sheetPath(sh, s.sheetRadius, s.fold);
    p.setBrush(vgrad(sh.top(), sh.bottom(), kSheetTop, kSheetBottom));
    p.drawPath(sp);
    // Flap: whole pixels below/left of the diagonal, the diagonal itself darker.
    const int fx = s.sheet.x() + s.sheet.width() - s.fold, fy = s.sheet.y();
    for (int k = 0; k < s.fold; ++k) {
      for (int j = 0; j <= k; ++j) {
        const QColor c = j == k ? kFoldDark : kFoldSmall;
        p.fillRect(fx + j, fy + k, 1, 1, c);
      }
    }
    for (const QRect& b : s.bars) p.fillRect(b, kLine);
  }
  // Letters.
  for (int g = 0; g < 3; ++g)
    for (int r = 0; r < s.gh; ++r)
      for (int c = 0; c < s.gw; ++c)
        if (s.glyphs[g][r][c] == '#') {
          const double t = s.gh > 1 ? double(r) / (s.gh - 1) : 0;
          QColor col = QColor::fromRgbF(kInkTop.redF() + (kInkBottom.redF() - kInkTop.redF()) * t,
                                        kInkTop.greenF() + (kInkBottom.greenF() - kInkTop.greenF()) * t,
                                        kInkTop.blueF() + (kInkBottom.blueF() - kInkTop.blueF()) * t);
          img.setPixelColor(s.gx + g * (s.gw + 1) + c, s.gy + r, col);
        }
  if (s.pencil) pixelPencil(img, s);
  return img.convertToFormat(QImage::Format_ARGB32);
}

Small small16() {
  Small s{};
  s.n = 16;
  s.sq = QRectF(0, 0, 16, 16);
  s.sheet = QRect(1, 1, 13, 14);
  s.fold = 3;
  s.sheetRadius = 1.5;
  s.bars = {QRect(3, 4, 6, 1)};
  s.glyphs[0] = kP3; s.glyphs[1] = kD3; s.glyphs[2] = kF3;
  s.gw = 3; s.gh = 5; s.gx = 2; s.gy = 7;
  s.pencil = false;
  return s;
}

Small small24() {
  Small s{};
  s.n = 24;
  s.sq = QRectF(1, 1, 22, 22);
  s.sheet = QRect(4, 3, 16, 18);
  s.fold = 5;
  s.sheetRadius = 1;
  s.bars = {QRect(6, 6, 7, 1), QRect(6, 8, 11, 1)};
  s.glyphs[0] = kP4; s.glyphs[1] = kD4; s.glyphs[2] = kF4;
  s.gw = 4; s.gh = 6; s.gx = 5; s.gy = 10;
  s.pencil = true;
  s.penTipX = 14; s.penTipY = 20; s.penW = 3;
  s.penLead = 0.5; s.penCone = 2; s.penBody = 5.5; s.penFer = 6.5; s.penEnd = 7.5;
  return s;
}

Small small32() {
  Small s{};
  s.n = 32;
  s.sq = QRectF(1, 1, 30, 30);
  s.sheet = QRect(5, 3, 22, 25);
  s.fold = 7;
  s.sheetRadius = 1.5;
  s.bars = {QRect(8, 7, 10, 2), QRect(8, 11, 15, 2)};
  s.glyphs[0] = kP5; s.glyphs[1] = kD5; s.glyphs[2] = kF5;
  s.gw = 5; s.gh = 7; s.gx = 7; s.gy = 14;
  s.pencil = true;
  s.penTipX = 18; s.penTipY = 27; s.penW = 5;
  s.penLead = 1; s.penCone = 3; s.penBody = 8; s.penFer = 9; s.penEnd = 11;
  return s;
}

QImage makeIcon(int n) {
  if (n == 16) return paintSmall(small16());
  if (n == 24) return paintSmall(small24());
  if (n == 32) return paintSmall(small32());
  if (n == 48) return paintVector(n, QRectF(2, 2, 44, 44), false);
  const double a = std::round(kSqMin * n / 1024.0), b = std::round(kSqMax * n / 1024.0);
  return paintVector(n, QRectF(a, a, b - a, b - a), true);
}

// ------------------------------------------------------------ SVG
QString num(double v) { return QString::number(std::round(v * 100) / 100, 'g', 7); }

QString pathData(const QPainterPath& path) {
  QString d;
  for (int i = 0; i < path.elementCount(); ++i) {
    const QPainterPath::Element e = path.elementAt(i);
    if (e.isMoveTo()) {
      if (!d.isEmpty()) d += "Z";
      d += "M" + num(e.x) + " " + num(e.y);
    } else if (e.isLineTo()) {
      d += "L" + num(e.x) + " " + num(e.y);
    } else if (e.isCurveTo()) {
      const auto c2 = path.elementAt(i + 1), q = path.elementAt(i + 2);
      d += "C" + num(e.x) + " " + num(e.y) + " " + num(c2.x) + " " + num(c2.y) + " " + num(q.x) + " " +
           num(q.y);
      i += 2;
    }
  }
  return d + "Z";
}

QString hex(const QColor& c) { return c.name(QColor::HexRgb); }

// Master SVG of the vector design (1024 units, letters as outlines). The
// blurred shadows use feGaussianBlur with the same sigmas as the PNGs.
bool writeSvg(const QString& file) {
  const QRectF sq(kSqMin, kSqMin, kSqMax - kSqMin, kSqMax - kSqMin);
  const QString base = pathData(squircle(sq, kSqRadius));
  const QString sheet = pathData(sheetPath(kSheet, kSheetRadius, kFold));
  const QString flap = pathData(flapPath(kSheet, kFold, 14));
  const QString letters = pathData(fittedText(kLetterBox, false));
  const QRectF lr = fittedText(kLetterBox, false).boundingRect();
  QString bars;
  for (const Bar& b : kBars)
    bars += QString(R"~(<rect x="%1" y="%2" width="%3" height="%4" rx="%5"/>)~")
                .arg(num(b.x0), num(b.y - b.h / 2), num(b.x1 - b.x0), num(b.h), num(b.h / 2));
  QString pencil;
  for (const Part& part : pencilParts())
    pencil += QString(R"~(<path fill="%1" d="%2"/>)~").arg(hex(part.color), pathData(part.path));
  const QString outline = pathData(pencilOutline());
  auto shadowFilter = [](const char* id, double sigma) {
    return QString(R"~(<filter id="%1" x="-50%" y="-50%" width="200%" height="200%" color-interpolation-filters="sRGB"><feGaussianBlur stdDeviation="%2"/></filter>)~")
        .arg(id, num(sigma));
  };
  const QString navy = hex(kShadow);
  QString svg;
  svg += R"~(<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024" viewBox="0 0 1024 1024">
<title>EasyPdf Editor</title>
<!-- Generated by tools/make-icons (16/24/32 px PNGs are hand-tuned pixel versions). -->
<defs>
)~";
  svg += QString(R"~(<linearGradient id="base" x1="0" y1="%1" x2="0" y2="%2" gradientUnits="userSpaceOnUse"><stop offset="0" stop-color="%3"/><stop offset="1" stop-color="%4"/></linearGradient>
)~").arg(num(kSqMin), num(kSqMax), hex(kBaseTop), hex(kBaseBottom));
  svg += QString(R"~(<linearGradient id="sheet" x1="0" y1="%1" x2="0" y2="%2" gradientUnits="userSpaceOnUse"><stop offset="0" stop-color="%3"/><stop offset="1" stop-color="%4"/></linearGradient>
)~").arg(num(kSheet.top()), num(kSheet.bottom()), hex(kSheetTop), hex(kSheetBottom));
  svg += QString(R"~(<linearGradient id="fold" x1="%1" y1="%2" x2="%3" y2="%4" gradientUnits="userSpaceOnUse"><stop offset="0" stop-color="%5"/><stop offset="1" stop-color="%6"/></linearGradient>
)~").arg(num(kSheet.right() - kFold), num(kSheet.top() + kFold), num(kSheet.right() - kFold / 2),
        num(kSheet.top() + kFold / 2), hex(kFoldLight), hex(kFoldDark));
  svg += QString(R"~(<linearGradient id="ink" x1="0" y1="%1" x2="0" y2="%2" gradientUnits="userSpaceOnUse"><stop offset="0" stop-color="%3"/><stop offset="1" stop-color="%4"/></linearGradient>
)~").arg(num(lr.top()), num(lr.bottom()), hex(kInkTop), hex(kInkBottom));
  svg += shadowFilter("s14", 14) + "\n" + shadowFilter("s2", 2.5) + "\n" + shadowFilter("s22", 22) + "\n" +
         shadowFilter("s3", 3.5) + "\n" + shadowFilter("s9", 9) + "\n" + shadowFilter("s11", 11) + "\n";
  svg += QString(R"~(<clipPath id="clipSheet"><path d="%1"/></clipPath>
<clipPath id="clipBase"><path d="%2"/></clipPath>
</defs>
)~").arg(sheet, base);
  auto sh = [&](const QString& d, double dx, double dy, const char* filter, int alpha, const QString& extra = {}) {
    return QString(R"~(<path d="%1" fill="%2" fill-opacity="%3" transform="translate(%4 %5)%6" filter="url(#%7)"/>)~")
        .arg(d, navy, num(alpha / 255.0), num(dx), num(dy), extra, filter) + "\n";
  };
  svg += sh(base, 0, 10, "s14", 70) + sh(base, 0, 2, "s2", 50);
  svg += QString(R"~(<path d="%1" fill="url(#base)"/>
)~").arg(base);
  svg += sh(sheet, 0, 16, "s22", 95) + sh(sheet, 0, 3, "s3", 45);
  svg += QString(R"~(<path d="%1" fill="url(#sheet)"/>
<g clip-path="url(#clipSheet)">)~").arg(sheet);
  svg += sh(flap, -5, 9, "s9", 55).trimmed();
  svg += QString(R"~(</g>
<path d="%1" fill="url(#fold)"/>
<g fill="%2">%3</g>
<path d="%4" fill="url(#ink)"/>
<g clip-path="url(#clipBase)">)~").arg(flap, hex(kLine), bars, letters);
  svg += sh(outline, 9, 15, "s11", 80, QString(" translate(%1 %2) rotate(-45)").arg(num(kPenTipX), num(kPenTipY)))
             .trimmed();
  svg += QString(R"~(</g>
<g transform="translate(%1 %2) rotate(-45)">%3</g>
</svg>
)~").arg(num(kPenTipX), num(kPenTipY), pencil);
  QFile f(file);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
  f.write(svg.toUtf8());
  return true;
}

// ------------------------------------------------------------ preview
QImage scaled(const QImage& img, int k) {
  return img.scaled(img.width() * k, img.height() * k, Qt::IgnoreAspectRatio, Qt::FastTransformation);
}

void writePreview(const QString& path, const QList<int>& sizes) {
  const int gap = 16;
  int w = gap, h = 0;
  for (int n : sizes) { w += n + gap; h = std::max(h, n); }
  const int rowH = h + 2 * gap;
  QImage out(w, 2 * rowH, QImage::Format_RGB32);
  QPainter p(&out);
  p.fillRect(0, 0, w, rowH, QColor(0xf5, 0xf5, 0xf7));
  p.fillRect(0, rowH, w, rowH, QColor(0x1e, 0x1e, 0x20));
  for (int row = 0; row < 2; ++row) {
    int x = gap;
    for (int n : sizes) {
      p.drawImage(x, row * rowH + gap + (h - n), makeIcon(n));
      x += n + gap;
    }
  }
  p.end();
  out.save(path, "PNG", 0);
}

}  // namespace

int main(int argc, char** argv) {
  QGuiApplication app(argc, argv);
  QStringList args = app.arguments();
  if (args.size() < 2) {
    std::fprintf(stderr, "usage: make-icons <outdir> [--preview <png>] [--zoom <dir>] [--font <ttf>]\n");
    return 1;
  }
  QString outDir = args[1], preview, zoomDir;
  QString fontFile = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";
  for (int i = 2; i + 1 < args.size(); ++i) {
    if (args[i] == "--preview") preview = args[i + 1];
    if (args[i] == "--zoom") zoomDir = args[i + 1];
    if (args[i] == "--font") fontFile = args[i + 1];
  }
  int id = QFontDatabase::addApplicationFont(fontFile);
  gFontFamily = id >= 0 ? QFontDatabase::applicationFontFamilies(id).value(0) : QString("DejaVu Sans");
  std::printf("font: %s\n", qPrintable(gFontFamily));

  QDir().mkpath(outDir);
  for (int n : {16, 24, 32, 48, 64, 128, 256, 512, 1024}) {
    QString f = QString("%1/easypdf-%2.png").arg(outDir).arg(n);
    if (!makeIcon(n).save(f, "PNG", 0)) {  // 0 = smallest zlib output
      std::fprintf(stderr, "cannot write %s\n", qPrintable(f));
      return 1;
    }
  }
  if (!writeSvg(outDir + "/easypdf.svg")) {
    std::fprintf(stderr, "cannot write easypdf.svg\n");
    return 1;
  }
  if (!preview.isEmpty()) writePreview(preview, {16, 24, 32, 48, 64, 128, 256});
  if (!zoomDir.isEmpty()) {
    QDir().mkpath(zoomDir);
    for (int n : {16, 24, 32, 48, 64})
      scaled(makeIcon(n), std::max(1, 384 / n)).save(QString("%1/zoom-%2.png").arg(zoomDir).arg(n));
  }
  return 0;
}
