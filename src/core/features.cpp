// EasyPdf Editor - additional editing features (PDFium based): attachments, links, lines,
// text boxes, stamps, crop/background, header & footer, Bates numbers, object editing,
// redaction, form data exchange and text comparison.
#include <fpdf_annot.h>
#include <fpdf_attachment.h>
#include <fpdf_doc.h>
#include <fpdf_edit.h>
#include <fpdf_formfill.h>
#include <fpdf_ppo.h>
#include <fpdf_text.h>
#include <fpdf_transformpage.h>
#include <fpdfview.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

#include "easypdf/document.h"
#include "internal.h"
#include "easypdf/structure.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace easypdf {

namespace {
bool intersects(const RectF& a0, const RectF& b0) {
  RectF a = a0.normalized(), b = b0.normalized();
  return a.left < b.right && b.left < a.right && a.bottom < b.top && b.bottom < a.top;
}
bool contains(const RectF& outer0, const RectF& inner0, float tol = 0.5f) {
  RectF o = outer0.normalized(), i = inner0.normalized();
  return i.left >= o.left - tol && i.right <= o.right + tol && i.bottom >= o.bottom - tol &&
         i.top <= o.top + tol;
}
RectF objBounds(FPDF_PAGEOBJECT o) {
  float l = 0, b = 0, r = 0, t = 0;
  FPDFPageObj_GetBounds(o, &l, &b, &r, &t);
  return {l, t, r, b};
}
std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
  if (from.empty()) return s;
  for (size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size())
    s.replace(pos, from.size(), to);
  return s;
}
std::string today() {
  std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char buf[16];
  std::strftime(buf, sizeof buf, "%Y-%m-%d", &tm);
  return buf;
}
}  // namespace

// ------------------------------------------------------------------ labels, boxes, pages
std::string Document::pageLabel(int index) {
  return readUtf8([&](unsigned short* b, unsigned long n) {
    return FPDF_GetPageLabel(doc_, index, b, n);
  });
}

RectF Document::mediaBox(int index) {
  FPDF_PAGE p = page(index);
  float l = 0, b = 0, r = 0, t = 0;
  if (p && FPDFPage_GetMediaBox(p, &l, &b, &r, &t)) return {l, t, r, b};
  SizeF s = pageSize(index);
  return {0, s.height, s.width, 0};
}

RectF Document::cropBox(int index) {
  FPDF_PAGE p = page(index);
  float l = 0, b = 0, r = 0, t = 0;
  if (p && FPDFPage_GetCropBox(p, &l, &b, &r, &t)) return {l, t, r, b};
  return mediaBox(index);
}

bool Document::setCropBox(int index, RectF r) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  r = r.normalized();
  if (r.width() < 1 || r.height() < 1) r = mediaBox(index).normalized();
  FPDFPage_SetCropBox(p, r.left, r.bottom, r.right, r.top);
  closePages();  // page size changes
  modified_ = true;
  return true;
}

bool Document::reversePages() {
  const int n = pageCount();
  for (int i = 0; i + 1 < n; ++i)
    if (!movePages({n - 1}, i)) return false;
  return true;
}

bool Document::setBackground(Color c, const std::vector<int>& pagesIn) {
  std::vector<int> list = pagesIn;
  if (list.empty())
    for (int i = 0; i < pageCount(); ++i) list.push_back(i);
  for (int i : list) {
    FPDF_PAGE p = page(i);
    if (!p) return false;
    RectF m = mediaBox(i).normalized();
    FPDF_PAGEOBJECT r = FPDFPageObj_CreateNewRect(m.left, m.bottom, m.width(), m.height());
    if (!r) return false;
    FPDFPageObj_SetFillColor(r, c.r, c.g, c.b, c.a);
    FPDFPath_SetDrawMode(r, FPDF_FILLMODE_WINDING, false);
    FPDFPage_InsertObjectAtIndex(p, r, 0);
    if (!commitPage(i)) return false;
  }
  return true;
}

// ------------------------------------------------------------------ attachments
namespace {
// PDFium stores an empty file as an 8-byte zlib stream and hands that back
// undecoded; report it as the empty file it is. `out` null: size only (the data is read
// only for that 8-byte case).
bool attachmentBytes(FPDF_ATTACHMENT a, std::vector<uint8_t>* out, size_t* sizeOut = nullptr) {
  unsigned long size = 0;
  if (!FPDFAttachment_GetFile(a, nullptr, 0, &size)) return false;
  std::vector<uint8_t> local;
  std::vector<uint8_t>* buf = out ? out : &local;
  if (out || size == 8) {
    buf->resize(size);
    if (size && !FPDFAttachment_GetFile(a, buf->data(), size, &size)) return false;
    static const uint8_t kEmptyZlib[8] = {0x78, 0x9c, 0x03, 0x00, 0x00, 0x00, 0x00, 0x01};
    if (buf->size() == 8 && std::equal(buf->begin(), buf->end(), kEmptyZlib)) buf->clear();
    size = static_cast<unsigned long>(buf->size());
  }
  if (sizeOut) *sizeOut = size;
  return true;
}
std::string attachmentName(FPDF_ATTACHMENT a) {
  return readUtf8([&](unsigned short* b, unsigned long n) { return FPDFAttachment_GetName(a, b, n); });
}
}  // namespace

std::vector<AttachmentInfo> Document::attachments() {
  std::vector<AttachmentInfo> out;
  int n = FPDFDoc_GetAttachmentCount(doc_);
  for (int i = 0; i < n; ++i) {
    FPDF_ATTACHMENT a = FPDFDoc_GetAttachment(doc_, i);
    if (!a) continue;
    AttachmentInfo info;
    info.name = attachmentName(a);
    attachmentBytes(a, nullptr, &info.size);
    out.push_back(info);
  }
  return out;
}

bool Document::attachmentData(int index, std::vector<uint8_t>* out) {
  FPDF_ATTACHMENT a = FPDFDoc_GetAttachment(doc_, index);
  return a && attachmentBytes(a, out);
}

bool Document::addAttachment(const std::string& name, const std::vector<uint8_t>& data) {
  if (name.empty()) return false;
  for (const auto& a : attachments())
    if (a.name == name) return false;
  auto w = utf8ToUtf16(name);
  FPDF_ATTACHMENT a = FPDFDoc_AddAttachment(doc_, wide(w));
  if (!a) return false;
  if (!FPDFAttachment_SetFile(a, doc_, data.empty() ? static_cast<const void*>("") : static_cast<const void*>(data.data()),
                              static_cast<unsigned long>(data.size()))) {
    // PDFium keeps the name tree sorted: find the new entry by its name.
    for (int i = FPDFDoc_GetAttachmentCount(doc_) - 1; i >= 0; --i) {
      FPDF_ATTACHMENT e = FPDFDoc_GetAttachment(doc_, i);
      if (e && attachmentName(e) == name) {
        FPDFDoc_DeleteAttachment(doc_, i);
        break;
      }
    }
    return false;
  }
  modified_ = true;
  return true;
}

bool Document::removeAttachment(int index) {
  if (!FPDFDoc_DeleteAttachment(doc_, index)) return false;
  modified_ = true;
  return true;
}

// ------------------------------------------------------------------ more annotations
bool Document::addLink(int index, RectF r, const std::string& uri) {
  FPDF_PAGE p = page(index);
  if (!p || uri.empty()) return false;
  r = r.normalized();
  FPDF_ANNOTATION a = FPDFPage_CreateAnnot(p, FPDF_ANNOT_LINK);
  if (!a) return false;
  FS_RECTF fr{r.left, r.top, r.right, r.bottom};
  bool ok = FPDFAnnot_SetRect(a, &fr) && FPDFAnnot_SetURI(a, uri.c_str());
  FPDFAnnot_SetBorder(a, 0, 0, 0);
  FPDFAnnot_SetFlags(a, FPDF_ANNOT_FLAG_PRINT);
  FPDFPage_CloseAnnot(a);
  if (ok) modified_ = true;
  return ok;
}

int Document::linkAt(int index, PointF pt, std::string* uri, int* destPage) {
  if (uri) uri->clear();
  if (destPage) *destPage = -1;
  FPDF_PAGE p = page(index);
  if (!p) return -1;
  // Through the page's annotations, topmost first: FPDFLink_GetLinkAtPoint reads a list PDFium
  // builds once per page and document, so it would miss links added (and keep links removed)
  // since the first call.
  int at = -1;
  FPDF_LINK l = nullptr;
  for (int i = FPDFPage_GetAnnotCount(p) - 1; i >= 0 && !l; --i) {
    FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, i);
    if (!a) continue;
    FS_RECTF r;
    if (FPDFAnnot_GetSubtype(a) == FPDF_ANNOT_LINK && FPDFAnnot_GetRect(a, &r) &&
        pt.x >= std::min(r.left, r.right) && pt.x <= std::max(r.left, r.right) &&
        pt.y >= std::min(r.bottom, r.top) && pt.y <= std::max(r.bottom, r.top)) {
      l = FPDFAnnot_GetLink(a);  // the annotation's dictionary: lives with the document
      at = i;
    }
    FPDFPage_CloseAnnot(a);
  }
  if (!l) return -1;
  FPDF_ACTION act = FPDFLink_GetAction(l);
  const unsigned long type = act ? FPDFAction_GetType(act) : 0;
  if (uri && type == PDFACTION_URI) {
    unsigned long n = FPDFAction_GetURIPath(doc_, act, nullptr, 0);  // bytes incl. the NUL
    if (n > 1) {
      uri->resize(n);
      FPDFAction_GetURIPath(doc_, act, &(*uri)[0], n);
      uri->resize(n - 1);
    }
  }
  FPDF_DEST d = FPDFLink_GetDest(doc_, l);
  if (!d && type == PDFACTION_GOTO) d = FPDFAction_GetDest(doc_, act);
  if (destPage && d) *destPage = FPDFDest_GetDestPageIndex(doc_, d);
  return at;
}

bool Document::addLine(int index, PointF a, PointF b, Color c, float width, bool arrow,
                       const std::string& contents) {
  std::vector<std::vector<PointF>> strokes = {{a, b}};
  if (arrow) {
    double ang = std::atan2(b.y - a.y, b.x - a.x);
    double len = std::max(6.0, width * 4.0);
    for (double d : {M_PI * 5 / 6, -M_PI * 5 / 6}) {
      PointF tip{float(b.x + len * std::cos(ang + d)), float(b.y + len * std::sin(ang + d))};
      strokes.push_back({b, tip});
    }
  }
  if (!addInk(index, strokes, c, width)) return false;
  if (!contents.empty()) {
    int n = FPDFPage_GetAnnotCount(page(index));
    setAnnotationContents(index, n - 1, contents);
  }
  return true;
}

namespace {
// Greedy line breaking measured with real text objects.
std::vector<std::string> wrapText(FPDF_DOCUMENT doc, const std::string& text, float size,
                                  const std::string& fontFile, float maxWidth) {
  std::vector<std::string> lines;
  std::stringstream ss(text);
  std::string para;
  auto width = [&](const std::string& s) -> float {
    if (s.empty()) return 0;
    FPDF_PAGEOBJECT o = makeText(doc, s, size, {0, 0, 0, 255}, fontFile, nullptr);
    if (!o) return 0;
    RectF b = objBounds(o);
    FPDFPageObj_Destroy(o);
    return b.width();
  };
  while (std::getline(ss, para, '\n')) {
    if (!para.empty() && para.back() == '\r') para.pop_back();
    std::u16string w = utf8ToUtf16(para);
    // Tokens: words for Latin text, single characters for CJK.
    std::vector<std::u16string> tokens;
    std::u16string cur;
    for (char16_t ch : w) {
      bool cjk = ch >= 0x2E80;
      if (cjk) {
        if (!cur.empty()) tokens.push_back(cur), cur.clear();
        tokens.push_back(std::u16string(1, ch));
      } else if (ch == u' ') {
        cur.push_back(ch);
        tokens.push_back(cur);
        cur.clear();
      } else {
        cur.push_back(ch);
      }
    }
    if (!cur.empty()) tokens.push_back(cur);
    std::u16string line;
    for (const auto& t : tokens) {
      std::u16string next = line + t;
      if (!line.empty() && maxWidth > 0 && width(utf16ToUtf8(next)) > maxWidth) {
        lines.push_back(utf16ToUtf8(line));
        line = t;
        while (!line.empty() && line.front() == u' ') line.erase(line.begin());
      } else {
        line = next;
      }
    }
    lines.push_back(utf16ToUtf8(line));
  }
  return lines;
}
}  // namespace

bool Document::addTextBox(int index, RectF r, const std::string& text, float fontSize, Color c,
                          const std::string& fontFile, bool border, std::string* error) {
  FPDF_PAGE p = page(index);
  if (!p || text.empty()) return false;
  r = r.normalized();
  const float pad = 4;
  auto lines = wrapText(doc_, text, fontSize, fontFile, r.width() - 2 * pad);
  const float lineH = fontSize * 1.25f;
  float needH = lines.size() * lineH + 2 * pad;
  if (r.height() < needH) r.bottom = r.top - needH;
  FPDF_ANNOTATION a = FPDFPage_CreateAnnot(p, FPDF_ANNOT_STAMP);
  if (!a) return false;
  FS_RECTF fr{r.left, r.top, r.right, r.bottom};
  FPDFAnnot_SetRect(a, &fr);
  bool ok = true;
  if (border) {
    FPDF_PAGEOBJECT b = FPDFPageObj_CreateNewRect(r.left + 0.5f, r.bottom + 0.5f, r.width() - 1,
                                                  r.height() - 1);
    FPDFPageObj_SetFillColor(b, 255, 255, 255, 255);
    FPDFPageObj_SetStrokeColor(b, c.r, c.g, c.b, 255);
    FPDFPageObj_SetStrokeWidth(b, 1);
    FPDFPath_SetDrawMode(b, FPDF_FILLMODE_WINDING, true);
    ok &= bool(FPDFAnnot_AppendObject(a, b));
  }
  float y = r.top - pad - fontSize;
  for (const auto& ln : lines) {
    if (!ln.empty()) {
      FPDF_PAGEOBJECT o = makeText(doc_, ln, fontSize, c, fontFile, error);
      if (!o) {
        ok = false;
        break;
      }
      FPDFPageObj_Transform(o, 1, 0, 0, 1, r.left + pad, y + fontSize * 0.2f);
      ok &= bool(FPDFAnnot_AppendObject(a, o));
    }
    y -= lineH;
  }
  FPDFAnnot_SetColor(a, FPDFANNOT_COLORTYPE_Color, c.r, c.g, c.b, 255);
  FPDFAnnot_SetFlags(a, FPDF_ANNOT_FLAG_PRINT);
  auto w = utf8ToUtf16(text);
  FPDFAnnot_SetStringValue(a, "Contents", wide(w));
  FPDFAnnot_SetStringValue(a, "Subj", wide(u"Text Box"));
  FPDFPage_CloseAnnot(a);
  if (!ok) {
    removeAnnotation(index, FPDFPage_GetAnnotCount(p) - 1);
    return false;
  }
  modified_ = true;
  return true;
}

bool Document::addStamp(int index, PointF center, const std::string& text, Color c,
                        const std::string& fontFile, float fontSize, std::string* error) {
  FPDF_PAGE p = page(index);
  if (!p || text.empty()) {
    if (error) *error = text.empty() ? "stamp text is empty" : "invalid page";
    return false;
  }
  FPDF_PAGEOBJECT t = makeText(doc_, text, fontSize, c, fontFile, error);
  if (!t) return false;
  RectF tb = objBounds(t);
  const float padX = fontSize * 0.5f, padY = fontSize * 0.35f;
  float w = tb.width() + 2 * padX, h = fontSize + 2 * padY;
  RectF r{center.x - w / 2, center.y + h / 2, center.x + w / 2, center.y - h / 2};
  FPDF_ANNOTATION a = FPDFPage_CreateAnnot(p, FPDF_ANNOT_STAMP);
  if (!a) {
    FPDFPageObj_Destroy(t);
    return false;
  }
  FS_RECTF fr{r.left, r.top, r.right, r.bottom};
  FPDFAnnot_SetRect(a, &fr);
  for (float inset : {1.5f, 4.f}) {
    FPDF_PAGEOBJECT b = FPDFPageObj_CreateNewRect(r.left + inset, r.bottom + inset,
                                                  w - 2 * inset, h - 2 * inset);
    FPDFPageObj_SetStrokeColor(b, c.r, c.g, c.b, 255);
    FPDFPageObj_SetStrokeWidth(b, inset < 2 ? 2.5f : 0.8f);
    FPDFPath_SetDrawMode(b, FPDF_FILLMODE_NONE, true);
    FPDFAnnot_AppendObject(a, b);
  }
  FPDFPageObj_Transform(t, 1, 0, 0, 1, r.left + padX - tb.left, r.bottom + padY + fontSize * 0.18f - (tb.bottom > -1 ? 0 : 0));
  FPDFAnnot_AppendObject(a, t);
  FPDFAnnot_SetColor(a, FPDFANNOT_COLORTYPE_Color, c.r, c.g, c.b, 255);
  FPDFAnnot_SetFlags(a, FPDF_ANNOT_FLAG_PRINT);
  auto wt = utf8ToUtf16(text);
  FPDFAnnot_SetStringValue(a, "Contents", wide(wt));
  FPDFPage_CloseAnnot(a);
  modified_ = true;
  return true;
}

// ------------------------------------------------------------------ header / footer / Bates
bool Document::addHeaderFooter(const HeaderFooterOptions& o, std::string* error) {
  std::vector<int> list = o.pages;
  if (list.empty())
    for (int i = 0; i < pageCount(); ++i) list.push_back(i);
  const std::string date = o.date.empty() ? today() : o.date;
  const int total = pageCount();
  int k = 0;
  for (int i : list) {
    if (i < 0 || i >= total) continue;
    char bates[64];
    std::snprintf(bates, sizeof bates, "%0*d", std::clamp(o.batesDigits, 1, 12), o.batesStart + k);
    ++k;
    auto expand = [&](std::string s) {
      s = replaceAll(s, "{n}", std::to_string(o.startNumber + i));
      s = replaceAll(s, "{N}", std::to_string(total + o.startNumber - 1));
      s = replaceAll(s, "{date}", date);
      s = replaceAll(s, "{file}", o.fileName);
      s = replaceAll(s, "{bates}", o.batesPrefix + bates + o.batesSuffix);
      return s;
    };
    FPDF_PAGE p = page(i);
    if (!p) return false;
    SizeF s = pageSize(i);
    struct Slot {
      const std::string* text;
      int h;     // 0 left 1 centre 2 right
      bool top;
    } slots[] = {{&o.headerLeft, 0, true},  {&o.headerCenter, 1, true},  {&o.headerRight, 2, true},
                 {&o.footerLeft, 0, false}, {&o.footerCenter, 1, false}, {&o.footerRight, 2, false}};
    bool any = false;
    for (const Slot& sl : slots) {
      if (sl.text->empty()) continue;
      std::string label = expand(*sl.text);
      std::u16string w16 = utf8ToUtf16(label);
      std::string font = isLatin1Text(w16) ? std::string() : o.fontFile;
      if (!isLatin1Text(w16) && font.empty()) {
        if (error) *error = "non-Latin header/footer text needs a TrueType font";
        return false;
      }
      FPDF_PAGEOBJECT obj = makeText(doc_, label, o.fontSize, o.color, font, error);
      if (!obj) return false;
      RectF b = objBounds(obj);
      float w = b.width();
      float X = sl.h == 0 ? o.margin : sl.h == 1 ? (s.width - w) / 2 : s.width - o.margin - w;
      float Y = sl.top ? s.height - o.margin - o.fontSize * 0.8f : o.margin;
      PointF at = deviceToPage(i, 1.f, X, s.height - Y);
      double rad = 90.0 * pageRotation(i) * M_PI / 180.0;
      double cs = std::cos(rad), sn = std::sin(rad);
      FPDFPageObj_Transform(obj, cs, sn, -sn, cs, at.x, at.y);
      FPDFPage_InsertObject(p, obj);
      any = true;
    }
    if (any && !commitPage(i)) return false;
  }
  return true;
}

// ------------------------------------------------------------------ page objects
std::vector<PageObjectInfo> Document::pageObjects(int index) {
  std::vector<PageObjectInfo> out;
  FPDF_PAGE p = page(index);
  if (!p) return out;
  FPDF_TEXTPAGE tp = textPage(index);
  int n = FPDFPage_CountObjects(p);
  for (int i = 0; i < n; ++i) {
    FPDF_PAGEOBJECT o = FPDFPage_GetObject(p, i);
    PageObjectInfo info;
    info.index = i;
    info.type = FPDFPageObj_GetType(o);
    info.bounds = objBounds(o);
    if (info.type == PageObjectInfo::Text) {
      FPDFTextObj_GetFontSize(o, &info.fontSize);
      if (tp)
        info.text = readUtf8([&](unsigned short* b, unsigned long n) {
          return FPDFTextObj_GetText(o, tp, b, n);
        });
    }
    out.push_back(info);
  }
  return out;
}

int Document::pageObjectAt(int index, PointF pt, int* type) {
  if (type) *type = PageObjectInfo::Unknown;
  FPDF_PAGE p = page(index);
  if (!p) return -1;
  SizeF s = pageSize(index);
  const float pageArea = s.width * s.height;
  int best = -1;
  float bestArea = 0;
  for (int i = FPDFPage_CountObjects(p) - 1; i >= 0; --i) {
    FPDF_PAGEOBJECT o = FPDFPage_GetObject(p, i);
    RectF b = objBounds(o).normalized();
    const float tol = 2;
    if (pt.x < b.left - tol || pt.x > b.right + tol || pt.y < b.bottom - tol || pt.y > b.top + tol)
      continue;
    float area = std::max(1.f, b.width() * b.height());
    if (area > 0.85f * pageArea) continue;  // page backgrounds
    if (best < 0 || area < bestArea * 0.5f) {  // prefer clearly smaller objects underneath
      best = i;
      bestArea = area;
    }
  }
  if (type && best >= 0) *type = FPDFPageObj_GetType(FPDFPage_GetObject(p, best));
  return best;
}

Image Document::objectImage(int index, int obj) {
  Image img;
  FPDF_PAGE p = page(index);
  if (!p || obj < 0 || obj >= FPDFPage_CountObjects(p)) return img;
  FPDF_PAGEOBJECT o = FPDFPage_GetObject(p, obj);
  if (FPDFPageObj_GetType(o) != FPDF_PAGEOBJ_IMAGE) return img;
  FPDF_BITMAP bmp = FPDFImageObj_GetRenderedBitmap(doc_, p, o);
  if (!bmp) return img;
  const int w = FPDFBitmap_GetWidth(bmp), h = FPDFBitmap_GetHeight(bmp);
  const int stride = FPDFBitmap_GetStride(bmp), fmt = FPDFBitmap_GetFormat(bmp);
  const int bpp = fmt == FPDFBitmap_Gray ? 1 : fmt == FPDFBitmap_BGR ? 3 : 4;
  const auto* src = static_cast<const uint8_t*>(FPDFBitmap_GetBuffer(bmp));
  if (src && w > 0 && h > 0 && fmt != FPDFBitmap_Unknown) {
    img.width = w;
    img.height = h;
    img.stride = w * 4;
    img.pixels.resize(size_t(img.stride) * h);
    for (int y = 0; y < h; ++y) {  // to BGRA, one row at a time
      const uint8_t* s = src + size_t(y) * stride;
      uint8_t* d = img.pixels.data() + size_t(y) * img.stride;
      for (int x = 0; x < w; ++x, s += bpp, d += 4) {
        d[0] = s[0];
        d[1] = bpp == 1 ? s[0] : s[1];
        d[2] = bpp == 1 ? s[0] : s[2];
        d[3] = fmt >= FPDFBitmap_BGRA ? s[3] : 255;  // BGRA or premultiplied BGRA
      }
    }
  }
  FPDFBitmap_Destroy(bmp);
  return img;
}

bool Document::movePageObject(int index, int obj, float dx, float dy) {
  FPDF_PAGE p = page(index);
  if (!p || obj < 0 || obj >= FPDFPage_CountObjects(p)) return false;
  FPDFPageObj_Transform(FPDFPage_GetObject(p, obj), 1, 0, 0, 1, dx, dy);
  return commitPage(index);
}

bool Document::removePageObject(int index, int obj) {
  FPDF_PAGE p = page(index);
  if (!p || obj < 0 || obj >= FPDFPage_CountObjects(p)) return false;
  FPDF_PAGEOBJECT o = FPDFPage_GetObject(p, obj);
  if (!FPDFPage_RemoveObject(p, o)) return false;
  FPDFPageObj_Destroy(o);
  return commitPage(index);
}

bool Document::setTextObjectText(int index, int obj, const std::string& utf8,
                                 const std::string& fontFile, std::string* error) {
  FPDF_PAGE p = page(index);
  if (!p || obj < 0 || obj >= FPDFPage_CountObjects(p)) return false;
  FPDF_PAGEOBJECT o = FPDFPage_GetObject(p, obj);
  if (FPDFPageObj_GetType(o) != FPDF_PAGEOBJ_TEXT) {
    if (error) *error = "not a text object";
    return false;
  }
  std::u16string neu = utf8ToUtf16(utf8);
  std::u16string old;
  if (FPDF_TEXTPAGE tp = textPage(index))
    old = readUtf16([&](unsigned short* b, unsigned long n) { return FPDFTextObj_GetText(o, tp, b, n); });
  std::set<char16_t> have(old.begin(), old.end());
  bool keepFont = !neu.empty();
  for (char16_t ch : neu)
    if (ch != u' ' && !have.count(ch)) keepFont = false;
  if (keepFont) {
    if (!FPDFText_SetText(o, wide(neu))) return false;
    return commitPage(index);
  }
  // Re-create with a font we can embed, at the same place, size and colour.
  FS_MATRIX m;
  if (!FPDFPageObj_GetMatrix(o, &m)) return false;
  float size = 12;
  FPDFTextObj_GetFontSize(o, &size);
  unsigned int r = 0, g = 0, b = 0, a = 255;
  FPDFPageObj_GetFillColor(o, &r, &g, &b, &a);
  std::string font = isLatin1Text(neu) ? std::string() : fontFile;
  if (!isLatin1Text(neu) && font.empty()) {
    if (error) *error = "the new text needs a TrueType font with these characters";
    return false;
  }
  FPDF_PAGEOBJECT n = makeText(doc_, utf8, size,
                               {uint8_t(r), uint8_t(g), uint8_t(b), uint8_t(a)}, font, error);
  if (!n) return false;
  FPDFPageObj_SetMatrix(n, &m);
  FPDFPage_InsertObjectAtIndex(p, n, size_t(obj) + 1);
  FPDFPage_RemoveObject(p, o);
  FPDFPageObj_Destroy(o);
  return commitPage(index);
}

// ------------------------------------------------------------------ redaction
namespace {
// Moves the objects of a form XObject onto the page, in its place in the paint order, so
// redaction can edit them: PDFium cannot write an edited form XObject back.
bool inlineForm(FPDF_PAGE p, FPDF_PAGEOBJECT form) {
  int at = -1;
  for (int i = 0, n = FPDFPage_CountObjects(p); i < n && at < 0; ++i)
    if (FPDFPage_GetObject(p, i) == form) at = i;
  FS_MATRIX m;
  if (at < 0 || !FPDFPageObj_GetMatrix(form, &m)) return false;
  std::vector<FPDF_PAGEOBJECT> inner;
  for (int i = 0, n = FPDFFormObj_CountObjects(form); i < n; ++i)
    inner.push_back(FPDFFormObj_GetObject(form, static_cast<unsigned long>(i)));
  for (FPDF_PAGEOBJECT o : inner) {
    if (!o || !FPDFFormObj_RemoveObject(form, o)) return false;  // the rest goes with the form
    FPDFPageObj_TransformClipPath(o, m.a, m.b, m.c, m.d, m.e, m.f);
    FPDFPageObj_TransformF(o, &m);
    FPDFPage_InsertObjectAtIndex(p, o, static_cast<size_t>(++at));
  }
  if (FPDFPage_RemoveObject(p, form)) FPDFPageObj_Destroy(form);
  return true;
}

// Empties what an annotation shows or stores as text before it is removed: its dictionary
// may stay reachable (a form field in /AcroForm, a reply's /IRT, a popup's /Parent).
void scrubAnnot(FPDF_ANNOTATION a) {
  for (const char* key : {"Contents", "RC", "V", "DV"})
    if (FPDFAnnot_HasKey(a, key)) FPDFAnnot_SetStringValue(a, key, wide(u""));
  FPDFAnnot_SetAP(a, FPDF_ANNOT_APPEARANCEMODE_NORMAL, nullptr);  // clears every mode
}
}  // namespace

int Document::redact(int index, const std::vector<RectF>& rects, Color fill) {
  FPDF_PAGE p = page(index);
  if (!p || rects.empty()) return -1;
  fullSaveOnly_ = true;  // an incremental save would keep the original objects
  auto covered = [&](const RectF& box) {
    RectF b = box.normalized();
    float cx = (b.left + b.right) / 2, cy = (b.top + b.bottom) / 2;
    for (const auto& r0 : rects) {
      RectF r = r0.normalized();
      if (cx >= r.left && cx <= r.right && cy >= r.bottom && cy <= r.top) return true;
    }
    return false;
  };
  auto touches = [&](const RectF& box) {
    for (const auto& r : rects)
      if (intersects(r, box)) return true;
    return false;
  };
  auto inside = [&](const RectF& box) {
    for (const auto& r : rects)
      if (contains(r, box)) return true;
    return false;
  };
  auto dropTextPage = [&] {
    if (auto it = textPages_.find(index); it != textPages_.end()) {
      FPDFText_ClosePage(it->second);
      textPages_.erase(it);
    }
  };

  // 0. Form XObjects under the boxes: move their content onto the page (nested ones too).
  std::set<FPDF_PAGEOBJECT> keptForms;  // could not be opened: removed whole in step 2
  for (int pass = 0; pass < 8; ++pass) {
    std::vector<FPDF_PAGEOBJECT> forms;
    for (int i = 0; i < FPDFPage_CountObjects(p); ++i) {
      FPDF_PAGEOBJECT o = FPDFPage_GetObject(p, i);
      if (FPDFPageObj_GetType(o) == FPDF_PAGEOBJ_FORM && !keptForms.count(o) && touches(objBounds(o)))
        forms.push_back(o);
    }
    if (forms.empty()) break;
    dropTextPage();
    for (FPDF_PAGEOBJECT f : forms)
      if (!inlineForm(p, f)) keptForms.insert(f);
  }

  // 1. Text: find the covered characters of each text object.
  struct Ch {
    unsigned int u;
    bool hit;
    double x, y;
    FS_MATRIX m;  // effective text matrix (form /Matrix and CTM included)
  };
  std::map<FPDF_PAGEOBJECT, std::vector<Ch>> textChars;
  if (FPDF_TEXTPAGE tp = textPage(index)) {
    int n = FPDFText_CountChars(tp);
    for (int i = 0; i < n; ++i) {
      if (FPDFText_IsGenerated(tp, i) == 1) continue;  // spaces/line breaks PDFium added
      FPDF_PAGEOBJECT o = FPDFText_GetTextObject(tp, i);
      if (!o) continue;
      double l, r, b, t, x = 0, y = 0;
      if (!FPDFText_GetCharBox(tp, i, &l, &r, &b, &t)) continue;
      FPDFText_GetCharOrigin(tp, i, &x, &y);
      FS_MATRIX cm{1, 0, 0, 1, 0, 0};
      FPDFText_GetMatrix(tp, i, &cm);
      RectF box{float(l), float(t), float(r), float(b)};
      bool hit = covered(box) || (box.width() * box.height() > 0 && inside(box));
      textChars[o].push_back({FPDFText_GetUnicode(tp, i), hit, x, y, cm});
    }
  }
  int changed = 0;
  std::vector<FPDF_PAGEOBJECT> toRemove;
  struct NewRun {
    FPDF_PAGEOBJECT after;
    FPDF_PAGEOBJECT obj;
  };
  std::vector<NewRun> runs;
  for (auto& [o, chars] : textChars) {
    bool any = std::any_of(chars.begin(), chars.end(), [](const Ch& c) { return c.hit; });
    if (!any) continue;
    ++changed;
    toRemove.push_back(o);
    bool all = std::all_of(chars.begin(), chars.end(), [](const Ch& c) { return c.hit; });
    if (all) continue;
    // Keep the uncovered characters as runs in the same font, one per word, each at its
    // original origin: PDFium exposes no char/word spacing or Tz to copy, so placing every
    // word exactly keeps the layout.
    FPDF_FONT font = FPDFTextObj_GetFont(o);
    float size = 12;
    FPDFTextObj_GetFontSize(o, &size);
    unsigned int r = 0, g = 0, b = 0, a = 255, sr = 0, sg = 0, sb = 0, sa = 255;
    FPDFPageObj_GetFillColor(o, &r, &g, &b, &a);
    bool stroke = FPDFPageObj_GetStrokeColor(o, &sr, &sg, &sb, &sa);
    const FPDF_TEXT_RENDERMODE mode = FPDFTextObj_GetTextRenderMode(o);
    std::u16string run;
    const Ch* first = nullptr;
    auto flush = [&] {
      if (!run.empty() && font && first) {
        FPDF_PAGEOBJECT n = FPDFPageObj_CreateTextObj(doc_, font, size);
        if (n && FPDFText_SetText(n, wide(run))) {
          FS_MATRIX nm = first->m;
          nm.e = float(first->x);
          nm.f = float(first->y);
          FPDFPageObj_SetMatrix(n, &nm);
          FPDFPageObj_SetFillColor(n, r, g, b, a);
          if (stroke) FPDFPageObj_SetStrokeColor(n, sr, sg, sb, sa);
          FPDFTextObj_SetTextRenderMode(n, mode);
          runs.push_back({o, n});
        } else if (n) {
          FPDFPageObj_Destroy(n);
        }
      }
      run.clear();
      first = nullptr;
    };
    for (const Ch& c : chars) {
      if (c.hit || c.u == ' ' || c.u == 0) {
        flush();
        continue;
      }
      if (!first) first = &c;
      if (c.u >= 0x10000 && c.u <= 0x10FFFF) {  // keep astral characters as surrogate pairs
        run.push_back(char16_t(0xD800 + ((c.u - 0x10000) >> 10)));
        run.push_back(char16_t(0xDC00 + ((c.u - 0x10000) & 0x3FF)));
      } else {
        run.push_back(char16_t(c.u <= 0xFFFF ? c.u : 0xFFFD));
      }
    }
    flush();
  }
  // The text page refers to the objects we are about to change: drop it (the page stays).
  dropTextPage();
  for (const NewRun& nr : runs) {
    int at = FPDFPage_CountObjects(p);
    for (int i = 0; i < FPDFPage_CountObjects(p); ++i)
      if (FPDFPage_GetObject(p, i) == nr.after) at = i + 1;
    FPDFPage_InsertObjectAtIndex(p, nr.obj, size_t(at));
  }
  for (FPDF_PAGEOBJECT o : toRemove)
    if (FPDFPage_RemoveObject(p, o)) FPDFPageObj_Destroy(o);

  // 2. Other objects.
  std::vector<FPDF_PAGEOBJECT> drop;
  for (int i = 0; i < FPDFPage_CountObjects(p); ++i) {
    FPDF_PAGEOBJECT o = FPDFPage_GetObject(p, i);
    int type = FPDFPageObj_GetType(o);
    RectF b = objBounds(o);
    if (!touches(b)) continue;
    if (type == FPDF_PAGEOBJ_PATH) {
      if (inside(b)) drop.push_back(o);  // partly covered paths stay (hidden by the box)
    } else if (type == FPDF_PAGEOBJ_FORM) {
      drop.push_back(o);  // a form step 0 could not open: remove it entirely
    } else if (type == FPDF_PAGEOBJ_IMAGE) {
      if (inside(b)) {
        drop.push_back(o);
        continue;
      }
      FPDF_BITMAP bmp = FPDFImageObj_GetBitmap(o);
      FS_MATRIX m;
      if (!bmp || !FPDFPageObj_GetMatrix(o, &m)) {
        if (bmp) FPDFBitmap_Destroy(bmp);
        drop.push_back(o);
        continue;
      }
      int w = FPDFBitmap_GetWidth(bmp), h = FPDFBitmap_GetHeight(bmp);
      int stride = FPDFBitmap_GetStride(bmp);
      int fmt = FPDFBitmap_GetFormat(bmp);
      int bpp = fmt == FPDFBitmap_Gray ? 1 : fmt == FPDFBitmap_BGR ? 3 : 4;
      auto* px = static_cast<uint8_t*>(FPDFBitmap_GetBuffer(bmp));
      double det = m.a * m.d - m.b * m.c;
      if (std::fabs(det) < 1e-9 || !px) {
        FPDFBitmap_Destroy(bmp);
        drop.push_back(o);
        continue;
      }
      // page -> unit square: inverse matrix
      auto toUnit = [&](double x, double y, double* u, double* v) {
        double dx = x - m.e, dy = y - m.f;
        *u = (m.d * dx - m.c * dy) / det;
        *v = (-m.b * dx + m.a * dy) / det;
      };
      bool touched = false;
      for (const auto& r0 : rects) {
        RectF r = r0.normalized();
        double us[4], vs[4];
        toUnit(r.left, r.bottom, &us[0], &vs[0]);
        toUnit(r.right, r.bottom, &us[1], &vs[1]);
        toUnit(r.left, r.top, &us[2], &vs[2]);
        toUnit(r.right, r.top, &us[3], &vs[3]);
        double u0 = *std::min_element(us, us + 4), u1 = *std::max_element(us, us + 4);
        double v0 = *std::min_element(vs, vs + 4), v1 = *std::max_element(vs, vs + 4);
        int x0 = std::max(0, int(std::floor(u0 * w))), x1 = std::min(w, int(std::ceil(u1 * w)));
        int y0 = std::max(0, int(std::floor((1 - v1) * h))), y1 = std::min(h, int(std::ceil((1 - v0) * h)));
        for (int y = y0; y < y1; ++y)
          for (int x = x0; x < x1; ++x) {
            uint8_t* q = px + size_t(y) * stride + size_t(x) * bpp;
            if (bpp == 1) {
              q[0] = uint8_t((fill.r + fill.g + fill.b) / 3);
            } else {
              q[0] = fill.b;
              q[1] = fill.g;
              q[2] = fill.r;
              if (bpp == 4) q[3] = 255;
            }
            touched = true;
          }
      }
      if (touched) {
        if (FPDFImageObj_SetBitmap(&p, 1, o, bmp)) {
          FPDFPageObj_SetMatrix(o, &m);
          ++changed;
        } else {
          drop.push_back(o);
        }
      }
      FPDFBitmap_Destroy(bmp);
    }
  }
  for (FPDF_PAGEOBJECT o : drop)
    if (FPDFPage_RemoveObject(p, o)) {
      FPDFPageObj_Destroy(o);
      ++changed;
    }
  // 3. Boxes on top.
  for (const auto& r0 : rects) {
    RectF r = r0.normalized();
    FPDF_PAGEOBJECT box = FPDFPageObj_CreateNewRect(r.left, r.bottom, r.width(), r.height());
    FPDFPageObj_SetFillColor(box, fill.r, fill.g, fill.b, 255);
    FPDFPath_SetDrawMode(box, FPDF_FILLMODE_WINDING, false);
    FPDFPage_InsertObject(p, box);
  }
  if (!commitPage(index)) return -1;
  // 4. Annotations under the boxes (comments, links and form fields hold text too), with
  //    the popups of removed ones.
  const int na = std::max(0, FPDFPage_GetAnnotCount(p));
  std::vector<char> kill(size_t(na), 0);
  for (int i = 0; i < na; ++i) {
    FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, i);
    if (!a) continue;
    FS_RECTF fr;
    kill[i] = FPDFAnnot_GetRect(a, &fr) && touches(RectF{fr.left, fr.top, fr.right, fr.bottom});
    FPDFPage_CloseAnnot(a);
  }
  auto linked = [&](FPDF_ANNOTATION a, const char* key) {
    FPDF_ANNOTATION l = FPDFAnnot_GetLinkedAnnot(a, key);
    int j = l ? FPDFPage_GetAnnotIndex(p, l) : -1;
    if (l) FPDFPage_CloseAnnot(l);
    return j;
  };
  for (int i = 0; i < na; ++i) {
    FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, i);
    if (!a) continue;
    if (FPDFAnnot_GetSubtype(a) == FPDF_ANNOT_POPUP) {
      int j = linked(a, "Parent");
      if (j >= 0 && kill[j]) kill[i] = 1;
    } else if (kill[i]) {
      int j = linked(a, "Popup");
      if (j >= 0) kill[j] = 1;
    }
    FPDFPage_CloseAnnot(a);
  }
  bool widgets = false;
  for (int i = 0; i < na; ++i) {
    if (!kill[i]) continue;
    FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, i);
    if (!a) continue;
    if (FPDFAnnot_GetSubtype(a) == FPDF_ANNOT_WIDGET) {
      widgets = true;
      // The value may live in a parent field the widget dictionary does not hold: clear
      // it through the form (text and editable combo fields).
      int type = form_ ? FPDFAnnot_GetFormFieldType(form_, a) : -1;
      if ((type == FPDF_FORMFIELD_TEXTFIELD || type == FPDF_FORMFIELD_COMBOBOX) &&
          FORM_SetFocusedAnnot(form_, a)) {
        FORM_SelectAllText(form_, p);
        FORM_ReplaceSelection(form_, p, wide(u""));
        FORM_ForceToKillFocus(form_);
      }
    }
    scrubAnnot(a);
    FPDFPage_CloseAnnot(a);
  }
  if (widgets && form_) FORM_OnBeforeClosePage(p, form_);  // the form keeps widget lists
  for (int i = na - 1; i >= 0; --i)
    if (kill[i] && FPDFPage_RemoveAnnot(p, i)) ++changed;
  if (widgets && form_) FORM_OnAfterLoadPage(p, form_);
  modified_ = true;
  return changed;
}

// ------------------------------------------------------------------ form data (XFDF)
std::string xmlEscape(const std::string& s) {
  std::string o;
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      default: o += c;
    }
  }
  return o;
}
std::string xmlUnescape(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') {
      o += s[i];
      continue;
    }
    size_t e = s.find(';', i);
    if (e == std::string::npos) {
      o += s[i];
      continue;
    }
    std::string ent = s.substr(i + 1, e - i - 1);
    if (ent == "amp") o += '&';
    else if (ent == "lt") o += '<';
    else if (ent == "gt") o += '>';
    else if (ent == "quot") o += '"';
    else if (ent == "apos") o += '\'';
    else if (!ent.empty() && ent[0] == '#') {
      unsigned long cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')
                             ? std::strtoul(ent.c_str() + 2, nullptr, 16)
                             : std::strtoul(ent.c_str() + 1, nullptr, 10);
      std::u16string u;
      if (cp < 0x10000) {
        u.push_back(char16_t(cp));
      } else if (cp <= 0x10FFFF) {
        u.push_back(char16_t(0xD800 + ((cp - 0x10000) >> 10)));
        u.push_back(char16_t(0xDC00 + ((cp - 0x10000) & 0x3FF)));
      }
      o += utf16ToUtf8(u);
    } else {
      o += s.substr(i, e - i + 1);
    }
    i = e;
  }
  return o;
}
namespace {
bool isCheck(int type) { return type == FPDF_FORMFIELD_CHECKBOX || type == FPDF_FORMFIELD_RADIOBUTTON; }
}  // namespace

std::string Document::exportFormXfdf(const std::string& fileName) {
  std::string x = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  "<xfdf xmlns=\"http://ns.adobe.com/xfdf/\" xml:space=\"preserve\">\n<fields>\n";
  std::set<std::string> seen;
  for (const auto& f : formFields()) {
    if (f.name.empty() || !seen.insert(f.name).second) continue;
    std::string v = isCheck(f.type) ? (f.value == "on" ? "Yes" : "Off") : f.value;
    x += "<field name=\"" + xmlEscape(f.name) + "\"><value>" + xmlEscape(v) + "</value></field>\n";
  }
  x += "</fields>\n";
  if (!fileName.empty()) x += "<f href=\"" + xmlEscape(fileName) + "\"/>\n";
  x += "</xfdf>\n";
  return x;
}

int Document::importFormXfdf(const std::string& xml) {
  if (xml.find("<fields") == std::string::npos) return -1;
  std::map<std::string, int> types;
  for (const auto& f : formFields()) types[f.name] = f.type;
  std::vector<std::string> stack;
  int count = 0;
  size_t i = 0;
  while ((i = xml.find('<', i)) != std::string::npos) {
    size_t e = xml.find('>', i);
    if (e == std::string::npos) return -1;
    std::string tag = xml.substr(i + 1, e - i - 1);
    if (tag.rfind("field", 0) == 0 && (tag.size() == 5 || tag[5] == ' ')) {
      size_t q = tag.find("name=\"");
      std::string name;
      if (q != std::string::npos) {
        size_t q2 = tag.find('"', q + 6);
        name = xmlUnescape(tag.substr(q + 6, q2 - q - 6));
      }
      bool selfClosing = !tag.empty() && tag.back() == '/';
      if (!selfClosing) stack.push_back(name);
    } else if (tag == "/field") {
      if (!stack.empty()) stack.pop_back();
    } else if (tag == "value") {
      size_t end = xml.find("</value>", e);
      if (end == std::string::npos) return -1;
      std::string value = xmlUnescape(xml.substr(e + 1, end - e - 1));
      std::string full;
      for (const auto& s : stack) full += (full.empty() ? "" : ".") + s;
      auto it = types.find(full);
      if (it != types.end()) {
        if (isCheck(it->second)) value = (value == "Off" || value.empty()) ? "off" : "on";
        if (setFormFieldValue(full, value)) ++count;
      }
      i = end;
      continue;
    }
    i = e + 1;
  }
  return count;
}

int Document::resetForm() {
  int n = 0;
  std::set<std::string> done;
  for (const auto& f : formFields()) {
    if (!done.insert(f.name).second) continue;
    if (f.type == FPDF_FORMFIELD_TEXTFIELD || f.type == FPDF_FORMFIELD_COMBOBOX) {
      if (!f.value.empty() && setFormFieldValue(f.name, "")) ++n;
    } else if (isCheck(f.type) && f.value == "on") {
      if (setFormFieldValue(f.name, "off")) ++n;
    }
  }
  return n;
}

// ------------------------------------------------------------------ text comparison
namespace {
struct TLine {
  int page;
  int id;  // equal lines have equal ids
  std::string text;
};
std::vector<TLine> docLines(Document& d, std::unordered_map<std::string, int>* ids) {
  std::vector<TLine> out;
  for (int p = 0; p < d.pageCount(); ++p) {
    std::stringstream ss(d.pageText(p));
    std::string ln;
    while (std::getline(ss, ln)) {
      while (!ln.empty() && (ln.back() == '\r' || ln.back() == ' ')) ln.pop_back();
      size_t a = ln.find_first_not_of(' ');
      if (a == std::string::npos) continue;
      ln.erase(0, a);
      int id = ids->emplace(ln, int(ids->size())).first->second;
      out.push_back({p, id, std::move(ln)});
    }
    d.releasePage(p);  // a whole-document scan: do not keep every page cached
  }
  return out;
}

// Edit script for A[a0,a1) vs B[b0,b1): ' ' keep, '-' delete from A, '+' insert from B.
// LCS table when it is small, else Myers' O(ND) with a bound on D; either way no more than
// ~64 MB. Returns false when neither fits (the caller reports the range coarsely).
constexpr size_t kMaxCells = 16u * 1024 * 1024;  // 64 MB of uint32
constexpr int kMaxD = 4000;                     // (D+1)^2 ints = 64 MB of Myers history
bool editScript(const std::vector<TLine>& A, size_t a0, size_t a1, const std::vector<TLine>& B,
                size_t b0, size_t b1, std::string* ops) {
  const size_t n = a1 - a0, m = b1 - b0;
  auto eq = [&](size_t i, size_t j) { return A[a0 + i].id == B[b0 + j].id; };
  if ((n + 1) * (m + 1) <= kMaxCells) {
    std::vector<uint32_t> L((n + 1) * (m + 1), 0);
    auto at = [&](size_t i, size_t j) -> uint32_t& { return L[i * (m + 1) + j]; };
    for (size_t i = n; i-- > 0;)
      for (size_t j = m; j-- > 0;)
        at(i, j) = eq(i, j) ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    size_t i = 0, j = 0;
    while (i < n || j < m) {
      if (i < n && j < m && eq(i, j)) ops->push_back(' '), ++i, ++j;
      else if (j < m && (i == n || at(i, j + 1) >= at(i + 1, j))) ops->push_back('+'), ++j;
      else ops->push_back('-'), ++i;
    }
    return true;
  }
  // Myers: hist[d] holds V[-d..d] after step d.
  const int N = int(n), M = int(m);
  const int maxD = std::min<int>(N + M, kMaxD);
  std::vector<int> v(size_t(2 * maxD + 3), 0);
  const int off = maxD + 1;
  std::vector<std::vector<int>> hist;
  int D = -1;
  for (int d = 0; d <= maxD && D < 0; ++d) {
    for (int k = -d; k <= d; k += 2) {
      int x = (k == -d || (k != d && v[off + k - 1] < v[off + k + 1])) ? v[off + k + 1]
                                                                       : v[off + k - 1] + 1;
      int y = x - k;
      while (x < N && y < M && eq(size_t(x), size_t(y))) ++x, ++y;
      v[off + k] = x;
      if (x >= N && y >= M) D = d;
    }
    hist.emplace_back(v.begin() + (off - d), v.begin() + (off + d + 1));
  }
  if (D < 0) return false;
  std::string rev;
  int x = N, y = M;
  for (int d = D; d > 0; --d) {
    const std::vector<int>& pv = hist[size_t(d - 1)];  // V[-(d-1)..d-1]
    auto P = [&](int k) { return pv[size_t(k + d - 1)]; };
    int k = x - y;
    bool down = k == -d || (k != d && P(k - 1) < P(k + 1));
    int pk = down ? k + 1 : k - 1, px = P(pk), py = px - pk;
    int sx = down ? px : px + 1;  // start of the snake
    for (; x > sx; --x, --y) rev.push_back(' ');
    rev.push_back(down ? '+' : '-');
    x = px, y = py;
  }
  for (; x > 0; --x) rev.push_back(' ');
  ops->append(rev.rbegin(), rev.rend());
  return true;
}
}  // namespace

std::vector<TextDiffLine> compareText(Document& a, Document& b) {
  std::unordered_map<std::string, int> ids;
  std::vector<TLine> A = docLines(a, &ids), B = docLines(b, &ids);
  ids = {};
  std::vector<TextDiffLine> out;
  // Strip the common head and tail first (cheap, and keeps the middle small).
  size_t s = 0, ea = A.size(), eb = B.size();
  while (s < ea && s < eb && A[s].id == B[s].id) ++s;
  while (ea > s && eb > s && A[ea - 1].id == B[eb - 1].id) --ea, --eb;
  for (size_t k = 0; k < s; ++k) out.push_back({' ', A[k].page, B[k].page, A[k].text});
  std::string ops;
  bool exact = false;
  try {
    exact = editScript(A, s, ea, B, s, eb, &ops);
  } catch (const std::bad_alloc&) {
    exact = false;
  }
  if (!exact) ops = std::string(ea - s, '-') + std::string(eb - s, '+');  // coarse
  size_t i = s, j = s;
  for (char op : ops) {
    if (op == ' ') out.push_back({' ', A[i].page, B[j].page, A[i].text}), ++i, ++j;
    else if (op == '-') out.push_back({'-', A[i].page, -1, A[i].text}), ++i;
    else out.push_back({'+', -1, B[j].page, B[j].text}), ++j;
  }
  for (size_t k = 0; ea + k < A.size(); ++k)
    out.push_back({' ', A[ea + k].page, B[eb + k].page, A[ea + k].text});
  return out;
}


bool flattenFormPages(const Bytes& in, const std::string& password, bool dropComments, Bytes* out,
                      std::string* error) {
  auto d = Document::openMemory(in, password, error);
  if (!d) return false;
  for (int p = 0; p < d->pageCount(); ++p) {
    const auto annots = d->annotations(p);
    bool hasField = false;
    for (const auto& a : annots) hasField |= a.type == AnnotType::Widget;
    if (hasField) {
      if (dropComments)
        for (auto it = annots.rbegin(); it != annots.rend(); ++it)  // from the end: indices stay valid
          if (it->type != AnnotType::Widget && it->type != AnnotType::Link && it->type != AnnotType::Popup)
            d->removeAnnotation(p, it->index);
      if (!d->flattenPage(p)) {
        if (error) *error = "cannot flatten page " + std::to_string(p + 1);
        return false;
      }
    }
    d->releasePage(p);
  }
  *out = d->saveToMemory();
  return !out->empty();
}

}  // namespace easypdf
