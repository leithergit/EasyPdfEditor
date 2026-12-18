#include "propertypanel.h"

#include <QAbstractItemView>
#include <QColorDialog>
#include <QComboBox>
#include <QDial>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMetaEnum>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <map>

#include "dialogs.h"
#include "icons.h"
#include "mainwindow.h"
#include "sealdialogs.h"

using namespace easypdf;
using T = PageView::Tool;

namespace {

QColor toQColor(const Color& c) { return QColor(c.r, c.g, c.b, c.a); }

// The toolbar's colours (Apple system colours), shared by every colour row.
struct Swatch {
  QRgb rgb;
  const char* name;
};
const Swatch kSwatches[] = {{0xffff3b30, QT_TRANSLATE_NOOP("PropertyPanel", "Red")},
                            {0xffff9500, QT_TRANSLATE_NOOP("PropertyPanel", "Orange")},
                            {0xffffcc00, QT_TRANSLATE_NOOP("PropertyPanel", "Yellow")},
                            {0xff34c759, QT_TRANSLATE_NOOP("PropertyPanel", "Green")},
                            {0xff007aff, QT_TRANSLATE_NOOP("PropertyPanel", "Blue")},
                            {0xffaf52de, QT_TRANSLATE_NOOP("PropertyPanel", "Purple")},
                            {0xff000000, QT_TRANSLATE_NOOP("PropertyPanel", "Black")},
                            {0xffffffff, QT_TRANSLATE_NOOP("PropertyPanel", "White")}};
constexpr int kSwatchCount = int(sizeof(kSwatches) / sizeof(kSwatches[0]));

QString toolKey(T t) {
  return QString::fromLatin1(QMetaEnum::fromType<T>().valueToKey(int(t)));
}

// Small previews for the line style, line end and stamp shape lists (drawn, no images).
QIcon preview(int kind, int value, bool start, const QColor& ink) {
  const QSize sz = kind == 2 ? QSize(18, 14) : QSize(36, 14);
  QPixmap pm(sz * 2);
  pm.setDevicePixelRatio(2);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing);
  QPen pen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
  p.setBrush(Qt::NoBrush);
  if (kind == 0) {  // line style
    if (value == int(LineStyle::Dashed)) pen.setDashPattern({3, 2});
    if (value == int(LineStyle::Dotted)) pen.setDashPattern({0.1, 2.2});
    p.setPen(pen);
    p.drawLine(QPointF(3, 7), QPointF(33, 7));
  } else if (kind == 1) {  // line end, at the right (end) or left (start)
    p.setPen(pen);
    const qreal tip = start ? 5 : 31, dir = start ? 1 : -1;
    p.drawLine(QPointF(3, 7), QPointF(33, 7));
    QPainterPath m;
    switch (LineEnd(value)) {
      case LineEnd::OpenArrow:
        m.moveTo(tip + dir * 6, 3);
        m.lineTo(tip, 7);
        m.lineTo(tip + dir * 6, 11);
        p.drawPath(m);
        break;
      case LineEnd::ClosedArrow:
        m.moveTo(tip + dir * 7, 3);
        m.lineTo(tip, 7);
        m.lineTo(tip + dir * 7, 11);
        m.closeSubpath();
        p.setBrush(ink);
        p.drawPath(m);
        break;
      case LineEnd::Circle: p.setBrush(ink); p.drawEllipse(QPointF(tip + dir * 2, 7), 3, 3); break;
      case LineEnd::Square: p.setBrush(ink); p.drawRect(QRectF(tip + dir * 2 - 3, 4, 6, 6)); break;
      case LineEnd::Diamond:
        m.moveTo(tip, 7);
        m.lineTo(tip + dir * 4, 3);
        m.lineTo(tip + dir * 8, 7);
        m.lineTo(tip + dir * 4, 11);
        m.closeSubpath();
        p.setBrush(ink);
        p.drawPath(m);
        break;
      case LineEnd::None: break;
    }
  } else {  // stamp shape
    p.setPen(pen);
    const QRectF r(2, 2, 14, 10);
    switch (StampShape(value)) {
      case StampShape::Rect: p.drawRect(r); break;
      case StampShape::RoundRect: p.drawRoundedRect(r, 3, 3); break;
      case StampShape::Circle: p.drawEllipse(QRectF(4, 1, 12, 12)); break;
      case StampShape::Ellipse: p.drawEllipse(QRectF(1, 2, 16, 10)); break;
      case StampShape::Triangle: {
        QPainterPath t;
        t.moveTo(9, 1.5);
        t.lineTo(16.5, 12.5);
        t.lineTo(1.5, 12.5);
        t.closeSubpath();
        p.drawPath(t);
        break;
      }
    }
  }
  return QIcon(pm);
}

// The lock beside a template that needs a password (drawn, no image): closed, or open once
// its password was given in this session.
QIcon padlock(bool open, const QColor& ink) {
  QPixmap pm(QSize(14, 14) * 2);
  pm.setDevicePixelRatio(2);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap));
  QPainterPath shackle;
  const qreal x0 = open ? 5.5 : 4, x1 = open ? 12.5 : 10;
  shackle.moveTo(x0, open ? 4.5 : 6.5);
  shackle.arcTo(QRectF(x0, 1.2, x1 - x0, x1 - x0), 180, -180);
  shackle.lineTo(x1, open ? 4.2 : 6.5);
  if (open) shackle.moveTo(x0, 4.5), shackle.lineTo(x0, 6.5);
  p.drawPath(shackle);
  p.setPen(Qt::NoPen);
  p.setBrush(ink);
  p.drawRoundedRect(QRectF(2.5, 6.5, 9, 6.5), 1.6, 1.6);
  p.setCompositionMode(QPainter::CompositionMode_Clear);
  p.setBrush(Qt::black);
  p.drawEllipse(QPointF(7, 9.4), 1.05, 1.05);
  return QIcon(pm);
}

// Name and/or password fields for saving a template or changing its password. Empty new
// password: none. OK only when the two new passwords match.
struct TemplateDialog {
  QDialog dlg;
  QLineEdit *name = nullptr, *old = nullptr, *pw, *again;
  TemplateDialog(QWidget* parent, const QString& title, const QString& nameText, bool askName, bool askOld)
      : dlg(parent) {
    dlg.setObjectName("templateDialog");
    dlg.setWindowTitle(title);
    auto* form = new QFormLayout(&dlg);
    auto edit = [&](const char* id, bool secret) {
      auto* e = new QLineEdit(&dlg);
      e->setObjectName(QLatin1String(id));
      if (secret) e->setEchoMode(QLineEdit::Password);
      return e;
    };
    if (askName) {
      name = edit("templateName", false);
      name->setText(nameText);
      name->selectAll();
      form->addRow(PropertyPanel::tr("Template name:"), name);
    }
    if (askOld) form->addRow(PropertyPanel::tr("Current password:"), old = edit("templateOldPassword", true));
    pw = edit("templatePassword", true);
    pw->setPlaceholderText(PropertyPanel::tr("Optional"));
    again = edit("templatePasswordAgain", true);
    form->addRow(askOld ? PropertyPanel::tr("New password:") : PropertyPanel::tr("Password:"), pw);
    form->addRow(PropertyPanel::tr("Confirm password:"), again);
    auto* note = new QLabel(PropertyPanel::tr("Templates open only on this computer. With a password, it is "
                                              "asked once each time EasyPdf Editor starts."),
                            &dlg);
    note->setWordWrap(true);
    note->setForegroundRole(QPalette::PlaceholderText);
    form->addRow(note);
    auto* mismatch = new QLabel(PropertyPanel::tr("The passwords do not match."), &dlg);
    mismatch->setObjectName("templatePasswordMismatch");
    mismatch->setStyleSheet("color: #ff3b30");
    form->addRow(mismatch);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    buttons->button(QDialogButtonBox::Ok)->setText(PropertyPanel::tr("OK"));
    buttons->button(QDialogButtonBox::Cancel)->setText(PropertyPanel::tr("Cancel"));
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto check = [this, buttons, mismatch] {
      const bool same = pw->text() == again->text();
      mismatch->setVisible(!same);
      buttons->button(QDialogButtonBox::Ok)->setEnabled(same && (!name || !name->text().trimmed().isEmpty()));
    };
    for (QLineEdit* e : {name, pw, again})
      if (e) QObject::connect(e, &QLineEdit::textChanged, &dlg, check);
    check();
  }
  ~TemplateDialog() {  // do not leave the passwords in the widgets' memory longer than needed
    for (QLineEdit* e : {old, pw, again})
      if (e) e->setText(QString(e->text().size(), QChar(' '))), e->clear();
  }
  static std::string text(QLineEdit* e) { return e ? e->text().toStdString() : std::string(); }
};

// Defaults that came from a stamp template stay in memory for this session only: the settings
// file is plain text and would let the template's look be used without the template (another
// computer, no password). Locking the templates drops them.
std::map<int, AnnotProps>& templateDefaults() {
  static std::map<int, AnnotProps> m;
  return m;
}

void wipeString(std::string& s) {
  volatile char* p = s.empty() ? nullptr : &s[0];
  for (size_t i = 0; i < s.size(); ++i) p[i] = 0;
  s.clear();
}

// A few common fonts, when installed (checked once, when the panel is built).
QStringList fontCandidates() {
  const char* const list[] = {
#if defined(Q_OS_WIN)
      "C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/times.ttf", "C:/Windows/Fonts/simhei.ttf",
      "C:/Windows/Fonts/simsun.ttc", "C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/Deng.ttf",
#elif defined(Q_OS_MACOS)
      "/System/Library/Fonts/Supplemental/Arial.ttf",
      "/System/Library/Fonts/Supplemental/Times New Roman.ttf",
      "/System/Library/Fonts/STHeiti Medium.ttc", "/System/Library/Fonts/Hiragino Sans GB.ttc",
#else
      "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
      "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
      "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
      "/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf",
      "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
      "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
#endif
  };
  QStringList out;
  for (const char* f : list)
    if (PropertyPanel::isTrueTypeFont(QString::fromUtf8(f))) out << QString::fromUtf8(f);
  return out;
}

}  // namespace

// The core embeds TrueType outlines only: a CFF-flavoured OpenType font (Noto CJK .ttc,
// Hiragino) would fail every edit. Reads the sfnt tag of the file (the first face of a .ttc).
bool PropertyPanel::isTrueTypeFont(const QString& path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return false;
  auto be32 = [](const QByteArray& b, int at) {
    return quint32(uchar(b[at])) << 24 | quint32(uchar(b[at + 1])) << 16 | quint32(uchar(b[at + 2])) << 8 |
           quint32(uchar(b[at + 3]));
  };
  QByteArray head = f.read(16);
  if (head.size() < 4) return false;
  if (head.startsWith("ttcf")) {
    if (head.size() < 16 || !f.seek(be32(head, 12))) return false;
    head = f.read(4);
    if (head.size() < 4) return false;
  }
  const quint32 tag = be32(head, 0);
  return tag == 0x00010000u || tag == 0x74727565u;  // 1.0 or 'true'
}

namespace {

bool sameColor(const Color& a, const Color& b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool sameProps(const AnnotProps& a, const AnnotProps& b) {
  return sameColor(a.color, b.color) && sameColor(a.fill, b.fill) && a.opacity == b.opacity &&
         a.width == b.width && a.lineStyle == b.lineStyle && a.startEnd == b.startEnd &&
         a.endEnd == b.endEnd && a.text == b.text && a.fontFile == b.fontFile &&
         a.fontSize == b.fontSize && a.rotation == b.rotation && a.shape == b.shape &&
         a.ringText == b.ringText && a.subText == b.subText;
}

// Burst keys for fields that have more than one widget.
constexpr uint32_t kKeyEndStart = kFieldLineEnds | (1u << 20), kKeyEndEnd = kFieldLineEnds | (2u << 20),
                   kKeyFontSize = kFieldFont | (1u << 20), kKeyRing = kFieldStamp | (1u << 20),
                   kKeySub = kFieldStamp | (2u << 20), kKeyTemplate = kFieldStamp | (3u << 20);

}  // namespace

// ------------------------------------------------------------------------------- ColorRow
// One row of round swatches (optionally "none" first) and a "custom colour" slot at the end.
class ColorRow : public QWidget {
 public:
  ColorRow(bool allowNone, QWidget* parent) : QWidget(parent), none_(allowNone) {
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
  }
  std::function<void(const QColor&)> onPick;  // invalid colour: none
  void setColor(const QColor& c) {
    cur_ = c;
    update();
  }
  QSize sizeHint() const override { return QSize(slotCount() * kStep, kStep); }
  QSize minimumSizeHint() const override { return sizeHint(); }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ring = palette().color(QPalette::Highlight);
    const QColor edge(0, 0, 0, 60);
    bool matched = false;
    for (int i = 0; i < slotCount(); ++i) {
      const QRectF r(i * kStep + 3, 3, kStep - 6, kStep - 6);
      const int s = swatchOf(i);
      bool sel = false;
      if (i == 0 && none_) {
        p.setPen(QPen(edge, 1));
        p.setBrush(Qt::white);
        p.drawEllipse(r);
        p.setPen(QPen(QColor(0xff3b30), 1.5));
        p.drawLine(r.bottomLeft() + QPointF(3, -3), r.topRight() + QPointF(-3, 3));
        sel = !cur_.isValid() || cur_.alpha() == 0;
      } else if (s >= 0) {
        p.setPen(QPen(edge, 1));
        p.setBrush(QColor::fromRgb(kSwatches[s].rgb));
        p.drawEllipse(r);
        sel = cur_.isValid() && cur_.alpha() > 0 && cur_.rgb() == kSwatches[s].rgb;
      } else {  // custom: a colour wheel, or the current colour when it is not a swatch
        const bool custom = !matched && cur_.isValid() && cur_.alpha() > 0;
        if (custom) {
          p.setPen(QPen(edge, 1));
          p.setBrush(QColor(cur_.rgb()));
        } else {
          QConicalGradient g(r.center(), 90);
          for (int k = 0; k <= 6; ++k) g.setColorAt(k / 6.0, QColor::fromHsv((k * 60) % 360, 200, 255));
          p.setPen(Qt::NoPen);
          p.setBrush(g);
        }
        p.drawEllipse(r);
        sel = custom;
      }
      matched |= sel;
      if (sel) {
        p.setPen(QPen(ring, 2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(r.adjusted(-2.5, -2.5, 2.5, 2.5));
      }
    }
  }
  void mousePressEvent(QMouseEvent* e) override {
    const int i = int(e->position().x()) / kStep;
    if (i < 0 || i >= slotCount() || !onPick) return;
    QColor c;
    if (i == 0 && none_) {
      c = QColor();
    } else if (swatchOf(i) >= 0) {
      c = QColor::fromRgb(kSwatches[swatchOf(i)].rgb);
    } else {
      c = QColorDialog::getColor(cur_.isValid() ? cur_ : Qt::red, this, PropertyPanel::tr("Colour"));
      if (!c.isValid()) return;
      c.setAlpha(255);
    }
    setColor(c);
    onPick(c);
  }
  bool event(QEvent* e) override {
    if (e->type() == QEvent::ToolTip) {
      auto* h = static_cast<QHelpEvent*>(e);
      const int i = h->pos().x() / kStep;
      QString tip;
      if (i == 0 && none_) tip = PropertyPanel::tr("None");
      else if (swatchOf(i) >= 0) tip = PropertyPanel::tr(kSwatches[swatchOf(i)].name);
      else if (i < slotCount()) tip = PropertyPanel::tr("Other Colour...");
      QToolTip::showText(h->globalPos(), tip, this);
      return true;
    }
    return QWidget::event(e);
  }

 private:
  static constexpr int kStep = 20;
  int slotCount() const { return (none_ ? 1 : 0) + kSwatchCount + 1; }
  int swatchOf(int i) const {  // index into kSwatches, -1 for "none" / "custom"
    const int s = i - (none_ ? 1 : 0);
    return s >= 0 && s < kSwatchCount ? s : -1;
  }
  bool none_;
  QColor cur_;
};

// ------------------------------------------------------------------------------- panel
PropertyPanel::PropertyPanel(QWidget* parent) : QWidget(parent), templateDir_(defaultTemplateDir()) {
  build();
  showNothing();
}

void PropertyPanel::build() {
  setObjectName("propertyPanel");
  auto* box = new QVBoxLayout(this);
  box->setContentsMargins(12, 10, 12, 10);
  box->setSpacing(6);
  title_ = new QLabel(this);
  QFont tf = title_->font();
  tf.setBold(true);
  tf.setPointSizeF(tf.pointSizeF() * 1.1);
  title_->setFont(tf);
  box->addWidget(title_);
  hint_ = new QLabel(this);
  hint_->setWordWrap(true);
  hint_->setForegroundRole(QPalette::PlaceholderText);
  box->addWidget(hint_);
  auto* formHost = new QWidget(this);
  box->addWidget(formHost);
  form_ = new QFormLayout(formHost);
  form_->setContentsMargins(0, 6, 0, 0);
  form_->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  status_ = new QLabel(this);
  status_->setWordWrap(true);
  status_->setForegroundRole(QPalette::PlaceholderText);
  box->addWidget(status_);
  box->addStretch(1);
  const QColor ink = palette().color(QPalette::WindowText);

  auto row = [&](uint32_t field, const QString& label, QWidget* w) {
    form_->addRow(label, w);
    rows_.push_back({field, w});
  };
  auto combo = [&](int kind, std::initializer_list<std::pair<int, const char*>> items, bool start = false) {
    auto* c = new QComboBox(formHost);
    c->setIconSize(kind == 2 ? QSize(18, 14) : QSize(36, 14));
    for (const auto& [v, name] : items) c->addItem(preview(kind, v, start, ink), tr(name), v);
    return c;
  };

  color_ = new ColorRow(false, formHost);
  row(kFieldColor, tr("Colour"), color_);
  color_->onPick = [this](const QColor& c) {
    props_.color = {uint8_t(c.red()), uint8_t(c.green()), uint8_t(c.blue()), 255};
    commit(kFieldColor);
  };
  fill_ = new ColorRow(true, formHost);
  row(kFieldFill, tr("Fill"), fill_);
  fill_->onPick = [this](const QColor& c) {
    props_.fill = c.isValid() ? Color{uint8_t(c.red()), uint8_t(c.green()), uint8_t(c.blue()), 255}
                              : Color{0, 0, 0, 0};
    commit(kFieldFill);
  };
  opacity_ = new QSpinBox(formHost);
  opacity_->setRange(5, 100);
  opacity_->setSingleStep(5);
  opacity_->setSuffix(" %");
  row(kFieldOpacity, tr("Opacity"), opacity_);
  connect(opacity_, &QSpinBox::valueChanged, this, [this](int v) {
    props_.opacity = v / 100.f;
    commit(kFieldOpacity);
  });
  width_ = new QDoubleSpinBox(formHost);
  width_->setRange(0.25, 50);
  width_->setDecimals(2);
  width_->setSingleStep(0.5);
  width_->setSuffix(" pt");
  row(kFieldWidth, tr("Line width"), width_);
  connect(width_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
    props_.width = float(v);
    commit(kFieldWidth);
  });
  lineStyle_ = combo(0, {{int(LineStyle::Solid), QT_TR_NOOP("Solid")},
                         {int(LineStyle::Dashed), QT_TR_NOOP("Dashed")},
                         {int(LineStyle::Dotted), QT_TR_NOOP("Dotted")}});
  row(kFieldLineStyle, tr("Line style"), lineStyle_);
  connect(lineStyle_, &QComboBox::currentIndexChanged, this, [this] {
    props_.lineStyle = LineStyle(lineStyle_->currentData().toInt());
    commit(kFieldLineStyle);
  });
  for (int which = 0; which < 2; ++which) {
    QComboBox* c = combo(1, {{int(LineEnd::None), QT_TR_NOOP("None")},
                             {int(LineEnd::OpenArrow), QT_TR_NOOP("Open arrow")},
                             {int(LineEnd::ClosedArrow), QT_TR_NOOP("Closed arrow")},
                             {int(LineEnd::Circle), QT_TR_NOOP("Circle")},
                             {int(LineEnd::Square), QT_TR_NOOP("Square")},
                             {int(LineEnd::Diamond), QT_TR_NOOP("Diamond")}},
                         which == 0);
    (which == 0 ? startEnd_ : endEnd_) = c;
    row(kFieldLineEnds, which == 0 ? tr("Line start") : tr("Line end"), c);
    connect(c, &QComboBox::currentIndexChanged, this, [this, c, which] {
      (which == 0 ? props_.startEnd : props_.endEnd) = LineEnd(c->currentData().toInt());
      commit(kFieldLineEnds, which == 0 ? kKeyEndStart : kKeyEndEnd);
    });
  }
  text_ = new QPlainTextEdit(formHost);
  text_->setTabChangesFocus(true);
  text_->setFixedHeight(text_->fontMetrics().lineSpacing() * 3 + 14);
  row(kFieldText, tr("Text"), text_);
  connect(text_, &QPlainTextEdit::textChanged, this, [this] {
    props_.text = text_->toPlainText().toStdString();
    commit(kFieldText);
  });
  font_ = new QComboBox(formHost);
  font_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  font_->setMinimumContentsLength(10);
  row(kFieldFont, tr("Font"), font_);
  fillFonts();
  connect(font_, &QComboBox::currentIndexChanged, this, [this] {
    if (loading_) return;
    QString f = font_->currentData().toString();
    if (f == QLatin1String("?")) {  // Other...: a TrueType file
      f = QFileDialog::getOpenFileName(this, tr("Choose a font"),
                                       props_.fontFile.empty() ? QString() : QFileInfo(QString::fromStdString(props_.fontFile)).absolutePath(),
                                       tr("TrueType fonts (*.ttf *.ttc *.otf)"));
      setFontCombo(f.isEmpty() ? props_.fontFile : f.toStdString());
      if (f.isEmpty()) return;
    }
    props_.fontFile = f.toStdString();
    commit(kFieldFont);
  });
  fontSize_ = new QDoubleSpinBox(formHost);
  fontSize_->setRange(4, 400);
  fontSize_->setDecimals(1);
  fontSize_->setSuffix(" pt");
  row(kFieldFont, tr("Font size"), fontSize_);
  connect(fontSize_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
    props_.fontSize = float(v);
    commit(kFieldFont, kKeyFontSize);
  });
  rotationRow_ = new QWidget(formHost);
  auto* rot = new QHBoxLayout(rotationRow_);
  rot->setContentsMargins(0, 0, 0, 0);
  dial_ = new QDial(rotationRow_);
  dial_->setRange(-180, 180);
  dial_->setWrapping(true);  // 0 at the top
  dial_->setInvertedAppearance(true);  // counter-clockwise, like the PDF angle
  dial_->setFixedSize(36, 36);
  dial_->setToolTip(tr("Drag to rotate"));
  rotation_ = new QSpinBox(rotationRow_);
  rotation_->setRange(-180, 180);
  rotation_->setSuffix(QString::fromUtf8("°"));
  rotation_->setWrapping(true);
  rot->addWidget(dial_);
  rot->addWidget(rotation_, 1);
  row(kFieldRotation, tr("Rotation"), rotationRow_);
  connect(dial_, &QDial::valueChanged, rotation_, &QSpinBox::setValue);
  connect(rotation_, &QSpinBox::valueChanged, this, [this](int v) {
    QSignalBlocker b(dial_);
    dial_->setValue(v);
    props_.rotation = float(v);
    commit(kFieldRotation);
  });
  shape_ = combo(2, {{int(StampShape::Rect), QT_TR_NOOP("Rectangle")},
                     {int(StampShape::RoundRect), QT_TR_NOOP("Rounded rectangle")},
                     {int(StampShape::Circle), QT_TR_NOOP("Round")},
                     {int(StampShape::Ellipse), QT_TR_NOOP("Oval")},
                     {int(StampShape::Triangle), QT_TR_NOOP("Triangle")}});
  row(kFieldStamp, tr("Shape"), shape_);
  connect(shape_, &QComboBox::currentIndexChanged, this, [this] {
    props_.shape = StampShape(shape_->currentData().toInt());
    ringText_->setEnabled(props_.shape >= StampShape::Circle);
    commit(kFieldStamp);
  });
  ringText_ = new QLineEdit(formHost);
  ringText_->setPlaceholderText(tr("Text along the edge"));
  row(kFieldStamp, tr("Edge text"), ringText_);
  connect(ringText_, &QLineEdit::textEdited, this, [this](const QString& s) {
    props_.ringText = s.toStdString();
    commit(kFieldStamp, kKeyRing);
  });
  subText_ = new QLineEdit(formHost);
  subText_->setPlaceholderText(tr("Smaller line, e.g. a date"));
  row(kFieldStamp, tr("Second line"), subText_);
  connect(subText_, &QLineEdit::textEdited, this, [this](const QString& s) {
    props_.subText = s.toStdString();
    commit(kFieldStamp, kKeySub);
  });
  templateRow_ = new QWidget(formHost);
  auto* tl = new QHBoxLayout(templateRow_);
  tl->setContentsMargins(0, 0, 0, 0);
  tl->setSpacing(2);
  templates_ = new QComboBox(templateRow_);
  templates_->setToolTip(tr("Apply a saved stamp template"));
  tl->addWidget(templates_, 1);
  saveTemplate_ = new QToolButton(templateRow_);
  saveTemplate_->setText("+");
  saveTemplate_->setToolTip(tr("Save as Template..."));
  deleteTemplate_ = new QToolButton(templateRow_);
  deleteTemplate_->setText(QString::fromUtf8("−"));
  deleteTemplate_->setToolTip(tr("Delete Template"));
  templateMenu_ = new QToolButton(templateRow_);
  templateMenu_->setText(QString::fromUtf8("⋯"));
  templateMenu_->setToolTip(tr("More Template Actions"));
  templateMenu_->setPopupMode(QToolButton::InstantPopup);
  templateMenu_->setStyleSheet("QToolButton::menu-indicator { image: none; width: 0; }");
  auto* more = new QMenu(templateMenu_);
  lockTemplates_ = more->addAction(tr("Lock Templates"), this, &PropertyPanel::lockTemplates);
  lockTemplates_->setObjectName("lockTemplates");
  lockTemplates_->setToolTip(tr("Ask again for the passwords of protected templates"));
  changePassword_ = more->addAction(tr("Change Template Password..."), this, &PropertyPanel::changeTemplatePassword);
  changePassword_->setObjectName("changeTemplatePassword");
  more->addSeparator();
  newSeal_ = more->addAction(tr("New Protected Seal..."), this, &PropertyPanel::newSeal);
  newSeal_->setObjectName("newProtectedSeal");
  newSeal_->setToolTip(tr("A seal from this stamp that only the people you name can use, each time with their key "
                          "and a code from a phone"));
  importSeal_ = more->addAction(tr("Import Protected Seal..."), this, &PropertyPanel::importSeal);
  importSeal_->setObjectName("importProtectedSeal");
  templateMenu_->setMenu(more);
  connect(more, &QMenu::aboutToShow, this, &PropertyPanel::updateTemplateActions);
  tl->addWidget(saveTemplate_);
  tl->addWidget(deleteTemplate_);
  tl->addWidget(templateMenu_);
  row(kFieldStamp, tr("Templates"), templateRow_);
  connect(templates_, &QComboBox::currentIndexChanged, this, [this](int i) {
    deleteTemplate_->setEnabled(i > 0);
    updateTemplateActions();
    if (!loading_ && i > 0) applyTemplate(templates_->itemData(i).toString());
  });
  connect(saveTemplate_, &QToolButton::clicked, this, &PropertyPanel::saveTemplate);
  connect(deleteTemplate_, &QToolButton::clicked, this, &PropertyPanel::deleteTemplate);
  const std::pair<QWidget*, const char*> names[] = {
      {color_, "color"}, {fill_, "fill"}, {opacity_, "opacity"}, {width_, "width"},
      {lineStyle_, "lineStyle"}, {startEnd_, "startEnd"}, {endEnd_, "endEnd"}, {text_, "text"},
      {font_, "font"}, {fontSize_, "fontSize"}, {rotation_, "rotation"}, {dial_, "dial"},
      {shape_, "shape"}, {ringText_, "ringText"}, {subText_, "subText"}, {templates_, "templates"},
      {saveTemplate_, "saveTemplate"}, {deleteTemplate_, "deleteTemplate"}, {templateMenu_, "templateMenu"},
      {status_, "status"}};
  for (const auto& [w, n] : names) w->setObjectName(QLatin1String(n));  // tests find them by name
}

void PropertyPanel::fillFonts() {
  const bool was = loading_;
  loading_ = true;
  font_->clear();
  font_->addItem(tr("Built-in (Latin)"), QString());
  QStringList files = fontCandidates();
  if (!cjkFont_.isEmpty()) {
    files.removeAll(cjkFont_);
    font_->addItem(tr("CJK font (%1)").arg(QFileInfo(cjkFont_).completeBaseName()), cjkFont_);
  }
  for (const QString& f : files) font_->addItem(QFileInfo(f).completeBaseName(), f);
  font_->addItem(tr("Other..."), QStringLiteral("?"));
  loading_ = was;
}

void PropertyPanel::setFontCombo(const std::string& file) {
  const bool was = loading_;
  loading_ = true;
  const QString f = QString::fromStdString(file);
  int i = font_->findData(f);
  if (i < 0) {
    i = font_->count() - 1;  // before "Other..."
    font_->insertItem(i, QFileInfo(f).completeBaseName(), f);
  }
  font_->setCurrentIndex(i);
  loading_ = was;
}

void PropertyPanel::setCjkFont(const QString& path) {
  if (path == cjkFont_) return;
  cjkFont_ = path;
  fillFonts();
  setFontCombo(props_.fontFile);
}

bool PropertyPanel::fieldShown(uint32_t field) const { return field && (shown_ & field) == field; }

void PropertyPanel::setProps(const AnnotProps& p) {
  loading_ = true;
  props_ = p;
  color_->setColor(toQColor(p.color));
  fill_->setColor(p.fill.a ? toQColor(p.fill) : QColor());
  opacity_->setValue(qRound(p.opacity * 100));
  width_->setValue(p.width);
  auto pick = [](QComboBox* c, int v) { c->setCurrentIndex(std::max(0, c->findData(v))); };
  pick(lineStyle_, int(p.lineStyle));
  pick(startEnd_, int(p.startEnd));
  pick(endEnd_, int(p.endEnd));
  pick(shape_, int(p.shape));
  const QString text = QString::fromStdString(p.text);
  if (text_->toPlainText() != text) text_->setPlainText(text);
  setFontCombo(p.fontFile);
  fontSize_->setValue(p.fontSize);
  int r = qRound(p.rotation) % 360;
  if (r > 180) r -= 360;
  if (r < -180) r += 360;
  rotation_->setValue(r);
  dial_->setValue(r);
  ringText_->setText(QString::fromStdString(p.ringText));
  ringText_->setEnabled(p.shape >= StampShape::Circle);
  subText_->setText(QString::fromStdString(p.subText));
  shown_ = 0;
  for (const auto& [field, w] : rows_) {
    const bool on = (p.fields & field) != 0;
    form_->setRowVisible(w, on);
    if (on) shown_ |= field;
  }
  if (p.fields & kFieldStamp) reloadTemplates();
  status_->clear();
  loading_ = false;
}

void PropertyPanel::showAnnotation(int page, int index) {
  if (mode_ != Mode::Annotation || page != page_ || index != index_) endBurst();
  page_ = page;
  index_ = index;
  AnnotProps p;
  if (hooks_.get && hooks_.get(page, index, &p) && p.fields) {
    mode_ = Mode::Annotation;
    setProps(p);
    title_->setText(kindName(p));
    hint_->setText(tr("Changes apply to the selected annotation at once."));
  } else {
    mode_ = Mode::NotEditable;
    setProps(AnnotProps{});
    title_->setText(tr("Annotation"));
    hint_->setText(tr("This annotation was not made with EasyPdf Editor tools, so its "
                      "properties cannot be changed here."));
  }
}

void PropertyPanel::showToolDefaults(T t) {
  endBurst();
  mode_ = Mode::Defaults;
  page_ = index_ = -1;
  tool_ = t;
  const AnnotProps p = toolDefaults(t);
  setProps(p);
  title_->setText(tr("New %1").arg(kindName(p)));
  hint_->setText(tr("Used for the next one you add. Select an annotation to change it."));
}

void PropertyPanel::showNothing() {
  endBurst();
  mode_ = Mode::None;
  page_ = index_ = -1;
  setProps(AnnotProps{});
  title_->setText(tr("Properties"));
  hint_->setText(tr("Select an annotation to change it, or choose a drawing tool to set up "
                    "the next one."));
}

void PropertyPanel::focusText() {
  if (!fieldShown(kFieldText)) return;
  text_->setFocus();
  text_->selectAll();
}

void PropertyPanel::commit(uint32_t field, uint32_t key) {
  if (loading_) return;
  if (!key) key = field;
  status_->clear();
  if (mode_ == Mode::Defaults) {
    saveToolDefaults(tool_, props_);
    if (hooks_.defaultsChanged) hooks_.defaultsChanged(tool_, props_);
    emit applied(field);
    return;
  }
  if (mode_ != Mode::Annotation || !hooks_.set) return;
  AnnotProps p = props_;
  // No font chosen and the text needs more than Latin: the app's CJK font.
  if (p.fontFile.empty() && !cjkFont_.isEmpty() &&
      !PageView::isLatin(QString::fromStdString(p.text + p.ringText + p.subText)))
    p.fontFile = cjkFont_.toStdString();
  // One undo step per editing burst: a snapshot of a big document is slow, so not per keystroke.
  const bool merge = key == burstField_ && page_ == burstPage_ && index_ == burstIndex_ &&
                     burstClock_.isValid() && burstClock_.elapsed() < kBurstMs;
  if (!merge && hooks_.snapshot) hooks_.snapshot();
  burstField_ = key;
  burstPage_ = page_;
  burstIndex_ = index_;
  burstClock_.start();
  QString err;
  if (!hooks_.set(page_, index_, p, &err)) {
    status_->setText(err.isEmpty() ? tr("The annotation could not be changed.") : err);
    return;
  }
  if (hooks_.changed) hooks_.changed(page_);
  emit applied(field);
}

// ------------------------------------------------------------------------------- templates
// Templates are encrypted and bound to this computer (0.6); a protected one also needs its
// password, asked once per session (the core remembers it until lockStampTemplates or exit).
void PropertyPanel::reloadTemplates() {
  const bool was = loading_;
  loading_ = true;
  templates_->clear();
  templates_->addItem(tr("Apply template..."), QString());
  const std::string dir = templateDir_.toStdString();
  const QColor ink = palette().color(QPalette::Text);
  std::vector<std::pair<QString, StampTemplateInfo>> items;
  bool anyLocked = false;
  for (const std::string& n : stampTemplateNames(dir)) {
    items.emplace_back(QString::fromStdString(n), stampTemplateInfo(dir, n));
    anyLocked |= items.back().second.hasPassword || items.back().second.protectedSeal;
  }
  QPixmap blank(QSize(14, 14) * 2);  // keeps the names lined up beside the locks
  blank.setDevicePixelRatio(2);
  blank.fill(Qt::transparent);
  for (const auto& [name, info] : items) {
    if (info.protectedSeal) {  // the shield, and who may use it until when (read without the key)
      templates_->addItem(sealIcon(ink), name, name);
      SealInfo si;
      const QString tip = readSealInfo(sealFile(dir, name.toStdString()), sealAdminsDir(dir), false, &si) == SealStatus::Ok
                              ? sealToolTip(si) : sealProblem(SealStatus::Damaged);
      templates_->setItemData(templates_->count() - 1, tip, Qt::ToolTipRole);
      templates_->setItemData(templates_->count() - 1, tip, Qt::AccessibleDescriptionRole);
      continue;
    }
    if (!info.hasPassword) {
      if (anyLocked) templates_->addItem(QIcon(blank), name, name);
      else templates_->addItem(name, name);
      continue;
    }
    templates_->addItem(padlock(info.unlocked, ink), name, name);
    const QString tip = info.unlocked ? tr("Protected by a password (unlocked until you lock the templates or quit)")
                                      : tr("Protected by a password");
    templates_->setItemData(templates_->count() - 1, tip, Qt::ToolTipRole);
    templates_->setItemData(templates_->count() - 1, tip, Qt::AccessibleDescriptionRole);
  }
  // The list can be wider than the narrow box beside the buttons: whole names, not "合…章".
  int wide = 0;
  for (int i = 0; i < templates_->count(); ++i)
    wide = std::max(wide, templates_->fontMetrics().horizontalAdvance(templates_->itemText(i)));
  templates_->view()->setTextElideMode(Qt::ElideNone);
  templates_->view()->setMinimumWidth(wide + (anyLocked ? 14 + 12 : 0) + 36);
  templates_->setCurrentIndex(0);
  deleteTemplate_->setEnabled(false);
  updateTemplateActions();
  loading_ = was;
}

void PropertyPanel::updateTemplateActions() {
  lockTemplates_->setEnabled(unlockedStampTemplateCount() > 0);
  const QString n = templates_->currentData().toString();
  changePassword_->setEnabled(!n.isEmpty() && !stampTemplateInfo(templateDir_.toStdString(), n.toStdString()).protectedSeal);
}

void PropertyPanel::newSeal() {
  QDir().mkpath(templateDir_);
  AnnotProps look = props_;
  QString name;
  if (!newProtectedSealDialog(this, templateDir_, look, &name)) return;
  reloadTemplates();
  status_->setText(tr("Created the protected seal “%1”.").arg(name));
}

void PropertyPanel::importSeal() {
  QString name;
  if (!importProtectedSealDialog(this, templateDir_, &name)) return;
  reloadTemplates();
  status_->setText(tr("Imported the protected seal “%1”.").arg(name));
}

QString PropertyPanel::templateProblem(TemplateStatus s, const QString& name) {
  switch (s) {
    case TemplateStatus::WrongMachine:
      return tr("The template “%1” was made on another computer or by another user account, so it "
                "cannot be used here.").arg(name);
    case TemplateStatus::Damaged:
      return tr("The template “%1” is damaged or was changed, so it cannot be used.").arg(name);
    case TemplateStatus::Unsupported:
      return tr("The template “%1” needs a newer version of EasyPdf Editor.").arg(name);
    case TemplateStatus::WrongPassword: return tr("Wrong password for the template “%1”.").arg(name);
    case TemplateStatus::NeedsPassword: return tr("The template “%1” needs its password.").arg(name);
    default: return tr("Cannot read the template “%1”.").arg(name);
  }
}

void PropertyPanel::applyTemplate(const QString& name) {
  AnnotProps t;
  const std::string dir = templateDir_.toStdString(), n = name.toStdString();
  if (stampTemplateInfo(dir, n).protectedSeal) {  // never a plain stamp: checked, then signed
    const bool was = loading_;
    loading_ = true;
    templates_->setCurrentIndex(0);
    deleteTemplate_->setEnabled(false);
    loading_ = was;
    const bool onStamp = mode_ == Mode::Annotation;
    if (hooks_.useSeal) hooks_.useSeal(name, onStamp ? page_ : -1, onStamp ? index_ : -1);
    return;
  }
  TemplateStatus st = loadStampTemplate(dir, n, &t, std::string());
  QString ask = tr("The template “%1” is protected. Password:").arg(name);
  while (st == TemplateStatus::NeedsPassword || st == TemplateStatus::WrongPassword) {
    if (st == TemplateStatus::WrongPassword) ask = tr("Wrong password. Password for “%1”:").arg(name);
    bool ok = false;
    QInputDialog dlg(this);
    dlg.setWindowTitle(tr("Template Password"));
    dlg.setLabelText(ask);
    dlg.setTextEchoMode(QLineEdit::Password);
    dlg.setOkButtonText(tr("OK"));
    dlg.setCancelButtonText(tr("Cancel"));
    ok = dlg.exec() == QDialog::Accepted;
    QString pw = dlg.textValue();
    dlg.setTextValue(QString(pw.size(), QChar(' ')));
    if (!ok) {
      st = TemplateStatus::NeedsPassword;
      break;
    }
    std::string p = pw.toStdString();
    pw.fill(QChar(' '));
    st = loadStampTemplate(dir, n, &t, p);
    wipeString(p);
  }
  if (st != TemplateStatus::Ok) {
    status_->setText(templateProblem(st, name));
    const bool was = loading_;
    loading_ = true;
    templates_->setCurrentIndex(0);
    deleteTemplate_->setEnabled(false);
    loading_ = was;
    return;
  }
  AnnotProps p = props_;
  mergeStyle(&p, t, ~0u, true);
  p.templateId = t.templateId;  // the stamp remembers which template it came from
  const int keep = templates_->currentIndex();
  setProps(p);  // also refreshes the list (the lock now shows open)
  {
    const bool was = loading_;
    loading_ = true;
    templates_->setCurrentIndex(keep);  // so Delete knows which one
    deleteTemplate_->setEnabled(keep > 0);
    loading_ = was;
  }
  updateTemplateActions();
  endBurst();  // a template is one undo step of its own
  commit(kFieldStamp, kKeyTemplate);
  endBurst();
}

void PropertyPanel::saveTemplate() {
  TemplateDialog d(this, tr("Save Stamp Template"), QString::fromStdString(props_.text), true, false);
  if (d.dlg.exec() != QDialog::Accepted) return;
  const QString name = d.name->text().trimmed();
  if (name.isEmpty()) return;
  std::string password = TemplateDialog::text(d.pw);
  const std::string dir = templateDir_.toStdString();
  // The name it is listed under: "a/b" is saved as "a_b", and on Windows and macOS "Paid"
  // replaces "paid". Ask whenever a file of that name is there.
  const QString listed = QString::fromStdString(stampTemplateName(name.toStdString()));
  if (listed.isEmpty()) {
    wipeString(password);
    status_->setText(tr("Choose another name for the template."));
    return;
  }
  if (stampTemplateInfo(dir, name.toStdString()).exists &&
      QMessageBox::question(this, tr("Save Stamp Template"), tr("Replace the template “%1”?").arg(listed)) !=
          QMessageBox::Yes) {
    wipeString(password);
    return;
  }
  QDir().mkpath(templateDir_);
  AnnotProps p = props_;
  p.rect = {};
  std::string err;
  const bool saved = saveStampTemplate(dir, name.toStdString(), p, password, &err);
  const bool locked = !password.empty();
  wipeString(password);
  if (!saved) {
    status_->setText(err.empty() ? tr("Cannot save the template.") : QString::fromStdString(err));
    return;
  }
  reloadTemplates();
  const bool was = loading_;
  loading_ = true;
  int at = templates_->findData(listed);
  if (at < 0) at = templates_->findText(listed, Qt::MatchFixedString);  // kept the old case
  templates_->setCurrentIndex(std::max(0, at));
  deleteTemplate_->setEnabled(templates_->currentIndex() > 0);
  updateTemplateActions();
  loading_ = was;
  status_->setText(locked ? tr("Saved the template “%1” with a password.").arg(listed)
                          : tr("Saved the template “%1”.").arg(listed));
}

void PropertyPanel::changeTemplatePassword() {
  const QString name = templates_->currentData().toString();
  if (name.isEmpty()) return;
  const std::string dir = templateDir_.toStdString(), n = name.toStdString();
  const bool had = stampTemplateInfo(dir, n).hasPassword;
  TemplateDialog d(this, tr("Template Password"), QString(), false, had);
  d.pw->setPlaceholderText(had ? tr("Leave empty to remove the password") : tr("Optional"));
  if (d.dlg.exec() != QDialog::Accepted) return;
  std::string oldPw = TemplateDialog::text(d.old), newPw = TemplateDialog::text(d.pw);
  const bool locked = !newPw.empty();
  const TemplateStatus st = changeStampTemplatePassword(dir, n, oldPw, newPw);
  wipeString(oldPw);
  wipeString(newPw);
  const int keep = templates_->currentIndex();
  reloadTemplates();
  const bool was = loading_;
  loading_ = true;
  templates_->setCurrentIndex(keep < templates_->count() ? keep : 0);
  deleteTemplate_->setEnabled(templates_->currentIndex() > 0);
  updateTemplateActions();
  loading_ = was;
  if (st != TemplateStatus::Ok) status_->setText(templateProblem(st, name));
  else status_->setText(locked ? tr("The template “%1” now has a new password.").arg(name)
                               : tr("The template “%1” no longer has a password.").arg(name));
}

void PropertyPanel::lockTemplates() {
  lockStampTemplates();
  templateDefaults().clear();
  if (mode_ == Mode::Defaults) {  // the panel shows them: back to the saved defaults
    showToolDefaults(tool_);
    if (hooks_.defaultsChanged) hooks_.defaultsChanged(tool_, props_);
  }
  const int keep = templates_->currentIndex();
  reloadTemplates();
  const bool was = loading_;
  loading_ = true;
  templates_->setCurrentIndex(keep < templates_->count() ? keep : 0);
  deleteTemplate_->setEnabled(templates_->currentIndex() > 0);
  updateTemplateActions();
  loading_ = was;
  status_->setText(tr("Templates locked: protected templates ask for their passwords again."));
}

void PropertyPanel::deleteTemplate() {
  const QString name = templates_->currentData().toString();
  if (name.isEmpty() ||
      QMessageBox::question(this, tr("Delete Template"), tr("Delete the template “%1”?").arg(name)) !=
          QMessageBox::Yes)
    return;
  removeStampTemplate(templateDir_.toStdString(), name.toStdString());
  reloadTemplates();
}

// ------------------------------------------------------------------------------- defaults
uint32_t PropertyPanel::toolFields(T t) {
  const uint32_t line = kFieldColor | kFieldOpacity | kFieldWidth | kFieldLineStyle;
  switch (t) {
    case T::Highlight: return kFieldColor | kFieldOpacity;
    case T::Underline:
    case T::StrikeOut:
    case T::Squiggly: return kFieldColor | kFieldOpacity | kFieldWidth;
    case T::Ink: return line;
    case T::Rect:
    case T::Ellipse: return line | kFieldFill;
    case T::Line:
    case T::Arrow: return line | kFieldLineEnds;
    case T::TextBox: return kFieldColor | kFieldFill | kFieldOpacity | kFieldWidth | kFieldFont;
    case T::Stamp:
      return kFieldColor | kFieldFill | kFieldOpacity | kFieldWidth | kFieldText | kFieldFont |
             kFieldRotation | kFieldStamp;
    case T::Note: return kFieldColor | kFieldOpacity;
    default: return 0;
  }
}

AnnotProps PropertyPanel::toolDefaults(T t) {
  if (auto it = templateDefaults().find(int(t)); it != templateDefaults().end()) return it->second;
  AnnotProps p;
  p.fields = toolFields(t);
  if (!p.fields) return p;
  const Color red{255, 59, 48, 255}, yellow{255, 204, 0, 255}, blue{0, 122, 255, 255},
      black{0, 0, 0, 255};
  p.color = red;
  p.width = 2;
  switch (t) {
    case T::Highlight: p.type = AnnotType::Highlight; p.color = yellow; break;
    case T::Underline: p.type = AnnotType::Underline; p.width = 1; break;
    case T::StrikeOut: p.type = AnnotType::StrikeOut; p.width = 1; break;
    case T::Squiggly: p.type = AnnotType::Squiggly; p.width = 1; break;
    case T::Ink: p.type = AnnotType::Ink; p.color = blue; break;
    case T::Rect: p.type = AnnotType::Square; break;
    case T::Ellipse: p.type = AnnotType::Circle; break;
    case T::Line: p.type = AnnotType::Line; break;
    case T::Arrow:
      p.type = AnnotType::Line;
      p.isArrow = true;
      p.endEnd = LineEnd::OpenArrow;
      break;
    case T::TextBox:
      p.type = AnnotType::Stamp;
      p.isTextBox = true;
      p.color = black;
      p.width = 1;
      p.text = tr("Text").toStdString();
      break;
    case T::Stamp:
      p.type = AnnotType::Stamp;
      p.text = tr("APPROVED").toStdString();
      p.fontSize = 22;
      p.shape = StampShape::RoundRect;
      break;
    case T::Note: p.type = AnnotType::Text; p.color = yellow; break;
    default: break;
  }
  QSettings s;
  s.beginGroup("annotDefaults/" + toolKey(t));
  if (s.childKeys().isEmpty()) return p;  // nothing saved: no more lookups
  auto col = [&](const char* k, Color* c) {
    const QColor q = QColor::fromString(s.value(k).toString());
    if (q.isValid()) *c = {uint8_t(q.red()), uint8_t(q.green()), uint8_t(q.blue()), uint8_t(q.alpha())};
  };
  auto num = [&](const char* k, float* v) { *v = s.value(k, *v).toFloat(); };
  auto str = [&](const char* k, std::string* v) {
    if (s.contains(k)) *v = s.value(k).toString().toStdString();
  };
  col("color", &p.color);
  col("fill", &p.fill);
  num("opacity", &p.opacity);
  num("width", &p.width);
  num("fontSize", &p.fontSize);
  num("rotation", &p.rotation);
  p.lineStyle = LineStyle(std::clamp(s.value("lineStyle", int(p.lineStyle)).toInt(), 0, 2));
  p.startEnd = LineEnd(std::clamp(s.value("startEnd", int(p.startEnd)).toInt(), 0, 5));
  p.endEnd = LineEnd(std::clamp(s.value("endEnd", int(p.endEnd)).toInt(), 0, 5));
  p.shape = StampShape(std::clamp(s.value("shape", int(p.shape)).toInt(), 0, 4));
  str("text", &p.text);
  str("fontFile", &p.fontFile);
  str("ringText", &p.ringText);
  str("subText", &p.subText);
  p.opacity = std::clamp(p.opacity, 0.05f, 1.f);
  p.width = std::clamp(p.width, 0.25f, 50.f);
  p.fontSize = std::clamp(p.fontSize, 4.f, 400.f);
  return p;
}

void PropertyPanel::saveToolDefaults(T t, const AnnotProps& p) {
  const uint32_t f = toolFields(t);
  if (!f) return;
  if (!p.templateId.empty()) {
    AnnotProps& d = templateDefaults()[int(t)];
    d = p;
    d.fields = f;
    return;
  }
  templateDefaults().erase(int(t));
  const AnnotProps builtIn = [&] {
    QSettings s;
    s.remove("annotDefaults/" + toolKey(t));
    return toolDefaults(t);
  }();
  QSettings s;
  s.beginGroup("annotDefaults/" + toolKey(t));
  auto col = [&](const char* k, const Color& c) { s.setValue(k, toQColor(c).name(QColor::HexArgb)); };
  if (f & kFieldColor) col("color", p.color);
  if (f & kFieldFill) col("fill", p.fill);
  if (f & kFieldOpacity) s.setValue("opacity", p.opacity);
  if (f & kFieldWidth) s.setValue("width", p.width);
  if (f & kFieldLineStyle) s.setValue("lineStyle", int(p.lineStyle));
  if (f & kFieldLineEnds) {
    s.setValue("startEnd", int(p.startEnd));
    s.setValue("endEnd", int(p.endEnd));
  }
  // The default text follows the UI language until the user changes it.
  if ((f & kFieldText) && p.text != builtIn.text) s.setValue("text", QString::fromStdString(p.text));
  if (f & kFieldFont) {
    s.setValue("fontFile", QString::fromStdString(p.fontFile));
    s.setValue("fontSize", p.fontSize);
  }
  if (f & kFieldRotation) s.setValue("rotation", p.rotation);
  if (f & kFieldStamp) {
    s.setValue("shape", int(p.shape));
    s.setValue("ringText", QString::fromStdString(p.ringText));
    s.setValue("subText", QString::fromStdString(p.subText));
  }
}

bool PropertyPanel::mergeStyle(AnnotProps* to, const AnnotProps& from, uint32_t fields, bool withText) {
  const uint32_t f = fields & to->fields;
  const AnnotProps old = *to;
  if (f & kFieldColor) to->color = from.color;
  if (f & kFieldFill) to->fill = from.fill;
  if (f & kFieldOpacity) to->opacity = from.opacity;
  if (f & kFieldWidth) to->width = from.width;
  if (f & kFieldLineStyle) to->lineStyle = from.lineStyle;
  if (f & kFieldLineEnds) {
    to->startEnd = from.startEnd;
    to->endEnd = from.endEnd;
  }
  if (withText && (f & kFieldText)) to->text = from.text;
  if (f & kFieldFont) {
    to->fontFile = from.fontFile;
    to->fontSize = from.fontSize;
  }
  if (f & kFieldRotation) to->rotation = from.rotation;
  if (f & kFieldStamp) {
    to->shape = from.shape;
    to->ringText = from.ringText;
    to->subText = from.subText;
  }
  return !sameProps(old, *to);
}

QString PropertyPanel::defaultTemplateDir() {
  return QFileInfo(QSettings().fileName()).absolutePath() + QStringLiteral("/stamps");
}

QString PropertyPanel::kindName(const AnnotProps& p) {
  switch (p.type) {
    case AnnotType::Highlight: return tr("Highlight");
    case AnnotType::Underline: return tr("Underline");
    case AnnotType::StrikeOut: return tr("Strikeout");
    case AnnotType::Squiggly: return tr("Squiggly Underline");
    case AnnotType::Ink: return tr("Pen");
    case AnnotType::Square: return tr("Rectangle");
    case AnnotType::Circle: return tr("Ellipse");
    case AnnotType::Line: return p.isArrow ? tr("Arrow") : tr("Line");
    case AnnotType::Polygon:
    case AnnotType::PolyLine: return tr("Shape");
    case AnnotType::Text: return tr("Sticky Note");
    case AnnotType::FreeText: return tr("Text Box");
    case AnnotType::Stamp: return p.isTextBox ? tr("Text Box") : tr("Stamp");
    default: return tr("Annotation");
  }
}

// ------------------------------------------------------------------------------- MainWindow
// The window's side of the panel, kept here so mainwindow.cpp only calls these.
void MainWindow::createPanelAction(QMenu* viewMenu) {
  panelAct_ = viewMenu->addAction(makeIcon("inspector"), tr("P&roperties"));
  panelAct_->setCheckable(true);
  panelAct_->setShortcut(QKeySequence(tr("Ctrl+Alt+I")));
  panelAct_->setToolTip(tr("Show or hide the properties of the selected annotation (Ctrl+Alt+I)"));
  connect(panelAct_, &QAction::toggled, this, [this](bool on) {
    panelAuto_ = on;  // hidden by the user: stays hidden until shown again
    if (on) {
      ensurePanel();
      panelDock_->show();
      updatePanel();
    } else if (panelDock_) {
      panelDock_->hide();
    }
  });
}

void MainWindow::ensurePanel() {
  if (panel_) return;
  // Parent first (docs/DEV_RULES.md): the dock and the panel are made inside the window.
  panelDock_ = new QDockWidget(tr("Properties"), this);
  panelDock_->setObjectName("properties");
  panelDock_->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
  panelDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
  panelDock_->hide();
  addDockWidget(Qt::RightDockWidgetArea, panelDock_);
  panel_ = new PropertyPanel(panelDock_);
  panelDock_->setWidget(panel_);
  resizeDocks({panelDock_}, {panel_->minimumSizeHint().width()}, Qt::Horizontal);  // narrow
  panel_->setCjkFont(cjkFont_);
  PropertyPanel::Hooks h;
  h.get = [this](int page, int index, AnnotProps* out) {
    return currentDoc() && currentDoc()->annotProps(page, index, out);
  };
  h.set = [this](int page, int index, const AnnotProps& p, QString* error) {
    std::string e;
    const bool ok = currentDoc() && currentDoc()->setAnnotProps(page, index, p, &e);
    if (error) *error = QString::fromStdString(e);
    return ok;
  };
  h.snapshot = [this] { snapshot(); };
  h.changed = [this](int page) {
    view_->invalidatePage(page);
    afterEdit(page);
  };
  h.defaultsChanged = [this](PageView::Tool t, const AnnotProps& p) {
    if (t != view_->tool()) return;
    syncingStyle_ = true;  // the toolbar follows the panel, and must not write back
    setAnnotColor(toQColor(p.color));
    strokeWidth_ = p.width;
    view_->setStrokeWidth(p.width);
    syncingStyle_ = false;
  };
  h.useSeal = [this](const QString& name, int page, int index) { useProtectedSeal(name, page, index); };
  panel_->setHooks(std::move(h));
  connect(panelDock_, &QDockWidget::visibilityChanged, this, [this](bool on) {
    if (!isVisible() || isMinimized()) return;
    QSignalBlocker b(panelAct_);
    panelAct_->setChecked(on);
    if (!on && panelDock_->isHidden()) panelAuto_ = false;  // closed with its button
  });
}

void MainWindow::updatePanel(bool placed) {
  if (!panelAct_) return;
  const PageView::Tool t = view_->tool();
  const int page = cur_ ? view_->selectedAnnotPage() : -1;
  const bool target = page >= 0 || (cur_ && PropertyPanel::toolFields(t));
  if (!panel_ && !(target && panelAuto_)) return;  // not built yet, nothing to show: stay lazy
  ensurePanel();
  if (target && panelAuto_ && panelDock_->isHidden()) {
    panelDock_->show();
    QSignalBlocker b(panelAct_);
    panelAct_->setChecked(true);
  }
  if (page >= 0)
    panel_->showAnnotation(page, view_->selectedAnnotIndex());
  else if (target)
    panel_->showToolDefaults(t);
  else
    panel_->showNothing();
  if (placed) panel_->focusText();
}

void MainWindow::applyToolStyle(PageView::Tool t, const QColor& fallback) {
  syncingStyle_ = true;
  if (PropertyPanel::toolFields(t)) {
    const AnnotProps d = PropertyPanel::toolDefaults(t);
    setAnnotColor(toQColor(d.color));
    strokeWidth_ = d.width;
    view_->setStrokeWidth(d.width);
  } else if (fallback.isValid()) {
    setAnnotColor(fallback);
  }
  syncingStyle_ = false;
  updatePanel();
}

void MainWindow::toolStyleChanged() {
  if (syncingStyle_) return;
  const PageView::Tool t = view_->tool();
  if (!PropertyPanel::toolFields(t)) return;
  AnnotProps d = PropertyPanel::toolDefaults(t);
  d.color = toColor(view_->annotColor());
  d.width = strokeWidth_;
  PropertyPanel::saveToolDefaults(t, d);
  if (panel_ && panel_->mode() == PropertyPanel::Mode::Defaults) panel_->showToolDefaults(t);
}
