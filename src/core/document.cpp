// EasyPdf Editor - core library implementation.
#include "easypdf/document.h"

#include <fpdf_annot.h>
#include <fpdf_doc.h>
#include <fpdf_edit.h>
#include <fpdf_flatten.h>
#include <fpdf_formfill.h>
#include <fpdf_ppo.h>
#include <fpdf_save.h>
#include <fpdf_text.h>
#include <fpdfview.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>

#ifdef EASYPDF_WITH_HARFBUZZ
#include <hb-subset.h>
#include <hb.h>
#endif

#ifdef EASYPDF_WITH_QPDF
#include <qpdf/QPDF.hh>
#include <qpdf/Pl_Flate.hh>
#include <qpdf/QPDFWriter.hh>
#endif

namespace easypdf {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
RectF RectF::normalized() const {
  RectF r;
  r.left = std::min(left, right);
  r.right = std::max(left, right);
  r.bottom = std::min(top, bottom);
  r.top = std::max(top, bottom);
  return r;
}

RectF RectF::united(const RectF& o) const {
  RectF a = normalized(), b = o.normalized();
  return {std::min(a.left, b.left), std::max(a.top, b.top), std::max(a.right, b.right),
          std::min(a.bottom, b.bottom)};
}

std::u16string utf8ToUtf16(const std::string& s) {
  std::u16string out;
  out.reserve(s.size());
  size_t i = 0;
  while (i < s.size()) {
    uint32_t c = static_cast<unsigned char>(s[i]);
    int extra = 0;
    if (c < 0x80) {
      extra = 0;
    } else if ((c & 0xE0) == 0xC0) {
      c &= 0x1F;
      extra = 1;
    } else if ((c & 0xF0) == 0xE0) {
      c &= 0x0F;
      extra = 2;
    } else if ((c & 0xF8) == 0xF0) {
      c &= 0x07;
      extra = 3;
    } else {
      c = 0xFFFD;
    }
    ++i;
    for (int k = 0; k < extra; ++k, ++i) {
      if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
        c = 0xFFFD;
        break;
      }
      c = (c << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
    }
    if (c >= 0x10000) {
      c -= 0x10000;
      out.push_back(static_cast<char16_t>(0xD800 + (c >> 10)));
      out.push_back(static_cast<char16_t>(0xDC00 + (c & 0x3FF)));
    } else {
      out.push_back(static_cast<char16_t>(c));
    }
  }
  return out;
}

std::string utf16ToUtf8(const unsigned short* s, size_t len) {
  std::string out;
  out.reserve(len);
  for (size_t i = 0; i < len; ++i) {
    uint32_t c = s[i];
    if (c == 0) break;
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < len && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
      c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00);
      ++i;
    }
    if (c < 0x80) {
      out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (c >> 6)));
      out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
      out.push_back(static_cast<char>(0xE0 | (c >> 12)));
      out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | (c >> 18)));
      out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
  }
  return out;
}

std::string utf16ToUtf8(const std::u16string& s) {
  return utf16ToUtf8(reinterpret_cast<const unsigned short*>(s.data()), s.size());
}

static FPDF_WIDESTRING wide(const std::u16string& s) {
  return reinterpret_cast<FPDF_WIDESTRING>(s.c_str());
}

bool parsePageRange(const std::string& spec, int pageCount, std::vector<int>* out) {
  out->clear();
  std::string s;
  for (char ch : spec)
    if (ch != ' ') s.push_back(ch);
  if (s.empty() || s == "all") {
    for (int i = 0; i < pageCount; ++i) out->push_back(i);
    return true;
  }
  size_t pos = 0;
  while (pos <= s.size()) {
    size_t comma = s.find(',', pos);
    std::string part = s.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
    if (part.empty()) return false;
    size_t dash = part.find('-');
    try {
      int a, b;
      if (dash == std::string::npos) {
        a = b = std::stoi(part);
      } else {
        std::string lo = part.substr(0, dash), hi = part.substr(dash + 1);
        a = lo.empty() ? 1 : std::stoi(lo);
        b = hi.empty() ? pageCount : std::stoi(hi);
      }
      if (a < 1 || b > pageCount || a > b) return false;
      for (int i = a; i <= b; ++i) out->push_back(i - 1);
    } catch (...) {
      return false;
    }
    if (comma == std::string::npos) break;
    pos = comma + 1;
  }
  return true;
}

const char* annotTypeName(AnnotType t) {
  switch (t) {
    case AnnotType::Text: return "Text";
    case AnnotType::Link: return "Link";
    case AnnotType::FreeText: return "FreeText";
    case AnnotType::Line: return "Line";
    case AnnotType::Square: return "Square";
    case AnnotType::Circle: return "Circle";
    case AnnotType::Polygon: return "Polygon";
    case AnnotType::PolyLine: return "PolyLine";
    case AnnotType::Highlight: return "Highlight";
    case AnnotType::Underline: return "Underline";
    case AnnotType::Squiggly: return "Squiggly";
    case AnnotType::StrikeOut: return "StrikeOut";
    case AnnotType::Stamp: return "Stamp";
    case AnnotType::Ink: return "Ink";
    case AnnotType::Popup: return "Popup";
    case AnnotType::Widget: return "Widget";
    case AnnotType::Other: return "Other";
    default: return "Unknown";
  }
}

static AnnotType fromSubtype(FPDF_ANNOTATION_SUBTYPE st) {
  switch (st) {
    case FPDF_ANNOT_TEXT: return AnnotType::Text;
    case FPDF_ANNOT_LINK: return AnnotType::Link;
    case FPDF_ANNOT_FREETEXT: return AnnotType::FreeText;
    case FPDF_ANNOT_LINE: return AnnotType::Line;
    case FPDF_ANNOT_SQUARE: return AnnotType::Square;
    case FPDF_ANNOT_CIRCLE: return AnnotType::Circle;
    case FPDF_ANNOT_POLYGON: return AnnotType::Polygon;
    case FPDF_ANNOT_POLYLINE: return AnnotType::PolyLine;
    case FPDF_ANNOT_HIGHLIGHT: return AnnotType::Highlight;
    case FPDF_ANNOT_UNDERLINE: return AnnotType::Underline;
    case FPDF_ANNOT_SQUIGGLY: return AnnotType::Squiggly;
    case FPDF_ANNOT_STRIKEOUT: return AnnotType::StrikeOut;
    case FPDF_ANNOT_STAMP: return AnnotType::Stamp;
    case FPDF_ANNOT_INK: return AnnotType::Ink;
    case FPDF_ANNOT_POPUP: return AnnotType::Popup;
    case FPDF_ANNOT_WIDGET: return AnnotType::Widget;
    case FPDF_ANNOT_UNKNOWN: return AnnotType::Unknown;
    default: return AnnotType::Other;
  }
}

static FPDF_ANNOTATION_SUBTYPE toSubtype(AnnotType t) {
  switch (t) {
    case AnnotType::Text: return FPDF_ANNOT_TEXT;
    case AnnotType::FreeText: return FPDF_ANNOT_FREETEXT;
    case AnnotType::Square: return FPDF_ANNOT_SQUARE;
    case AnnotType::Circle: return FPDF_ANNOT_CIRCLE;
    case AnnotType::Highlight: return FPDF_ANNOT_HIGHLIGHT;
    case AnnotType::Underline: return FPDF_ANNOT_UNDERLINE;
    case AnnotType::Squiggly: return FPDF_ANNOT_SQUIGGLY;
    case AnnotType::StrikeOut: return FPDF_ANNOT_STRIKEOUT;
    case AnnotType::Ink: return FPDF_ANNOT_INK;
    case AnnotType::Stamp: return FPDF_ANNOT_STAMP;
    default: return FPDF_ANNOT_UNKNOWN;
  }
}

static bool readFile(const std::string& path, std::vector<uint8_t>* out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  f.seekg(0, std::ios::end);
  std::streamoff n = f.tellg();
  if (n < 0) return false;
  f.seekg(0, std::ios::beg);
  out->resize(static_cast<size_t>(n));
  if (n > 0) f.read(reinterpret_cast<char*>(out->data()), n);
  return static_cast<bool>(f);
}

static bool writeFile(const std::string& path, const std::vector<uint8_t>& data) {
  // Write to a temp file then rename, so a failed save never destroys the original.
  std::string tmp = path + ".easypdf-tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!f) return false;
  }
  std::remove(path.c_str());
  return std::rename(tmp.c_str(), path.c_str()) == 0;
}

static std::string lastErrorString() {
  switch (FPDF_GetLastError()) {
    case FPDF_ERR_SUCCESS: return "success";
    case FPDF_ERR_FILE: return "file not found or could not be opened";
    case FPDF_ERR_FORMAT: return "file is not a PDF or is corrupted";
    case FPDF_ERR_PASSWORD: return "password required or incorrect password";
    case FPDF_ERR_SECURITY: return "unsupported security scheme";
    case FPDF_ERR_PAGE: return "page not found or content error";
    default: return "unknown error";
  }
}

// ---------------------------------------------------------------------------
// Library
// ---------------------------------------------------------------------------
static std::once_flag g_initOnce;
static bool g_inited = false;

void initLibrary() {
  std::call_once(g_initOnce, [] {
    FPDF_LIBRARY_CONFIG cfg;
    std::memset(&cfg, 0, sizeof(cfg));
    cfg.version = 2;
    cfg.m_pUserFontPaths = nullptr;
    cfg.m_pIsolate = nullptr;
    cfg.m_v8EmbedderSlot = 0;
    FPDF_InitLibraryWithConfig(&cfg);
    g_inited = true;
  });
}

void shutdownLibrary() {
  if (g_inited) FPDF_DestroyLibrary();
  g_inited = false;
}

// ---------------------------------------------------------------------------
// Form fill environment
// ---------------------------------------------------------------------------
namespace {
struct FormInfo : FPDF_FORMFILLINFO {
  Document* owner = nullptr;
};

void ffiInvalidate(FPDF_FORMFILLINFO* info, FPDF_PAGE page, double, double, double, double) {
  auto* fi = static_cast<FormInfo*>(info);
  if (!fi->owner || !fi->owner->onFormInvalidate) return;
  // Find the page index for this handle.
  for (int i = 0; i < fi->owner->pageCount(); ++i) {
    if (fi->owner->page(i) == page) {
      fi->owner->onFormInvalidate(i);
      return;
    }
  }
}
void ffiOutputSelectedRect(FPDF_FORMFILLINFO*, FPDF_PAGE, double, double, double, double) {}
void ffiSetCursor(FPDF_FORMFILLINFO*, int) {}
int ffiSetTimer(FPDF_FORMFILLINFO*, int, TimerCallback) { return 0; }
void ffiKillTimer(FPDF_FORMFILLINFO*, int) {}
FPDF_SYSTEMTIME ffiGetLocalTime(FPDF_FORMFILLINFO*) {
  FPDF_SYSTEMTIME t;
  std::memset(&t, 0, sizeof(t));
  return t;
}
void ffiOnChange(FPDF_FORMFILLINFO* info) {
  auto* fi = static_cast<FormInfo*>(info);
  if (fi->owner) fi->owner->setModified(true);
}
FPDF_PAGE ffiGetPage(FPDF_FORMFILLINFO* info, FPDF_DOCUMENT, int index) {
  auto* fi = static_cast<FormInfo*>(info);
  return fi->owner ? fi->owner->page(index) : nullptr;
}
FPDF_PAGE ffiGetCurrentPage(FPDF_FORMFILLINFO* info, FPDF_DOCUMENT) {
  auto* fi = static_cast<FormInfo*>(info);
  return fi->owner ? fi->owner->page(0) : nullptr;
}
int ffiGetRotation(FPDF_FORMFILLINFO*, FPDF_PAGE) { return 0; }
void ffiExecuteNamedAction(FPDF_FORMFILLINFO*, FPDF_BYTESTRING) {}
void ffiSetTextFieldFocus(FPDF_FORMFILLINFO*, FPDF_WIDESTRING, FPDF_DWORD, FPDF_BOOL) {}
void ffiDoURIAction(FPDF_FORMFILLINFO*, FPDF_BYTESTRING) {}
void ffiDoGoToAction(FPDF_FORMFILLINFO*, int, int, float*, int) {}
}  // namespace

void Document::initForm() {
  if (form_ || !doc_) return;
  auto* fi = new FormInfo();
  std::memset(static_cast<FPDF_FORMFILLINFO*>(fi), 0, sizeof(FPDF_FORMFILLINFO));
  fi->version = 1;
  fi->owner = this;
  fi->FFI_Invalidate = ffiInvalidate;
  fi->FFI_OutputSelectedRect = ffiOutputSelectedRect;
  fi->FFI_SetCursor = ffiSetCursor;
  fi->FFI_SetTimer = ffiSetTimer;
  fi->FFI_KillTimer = ffiKillTimer;
  fi->FFI_GetLocalTime = ffiGetLocalTime;
  fi->FFI_OnChange = ffiOnChange;
  fi->FFI_GetPage = ffiGetPage;
  fi->FFI_GetCurrentPage = ffiGetCurrentPage;
  fi->FFI_GetRotation = ffiGetRotation;
  fi->FFI_ExecuteNamedAction = ffiExecuteNamedAction;
  fi->FFI_SetTextFieldFocus = ffiSetTextFieldFocus;
  fi->FFI_DoURIAction = ffiDoURIAction;
  fi->FFI_DoGoToAction = ffiDoGoToAction;
  formInfo_ = fi;
  form_ = FPDFDOC_InitFormFillEnvironment(doc_, fi);
  if (form_) {
    FPDF_SetFormFieldHighlightColor(form_, 0, 0xFFE4DD);
    FPDF_SetFormFieldHighlightAlpha(form_, 80);
  }
}

void Document::destroyForm() {
  closePages();
  if (form_) FPDFDOC_ExitFormFillEnvironment(form_);
  form_ = nullptr;
  delete static_cast<FormInfo*>(formInfo_);
  formInfo_ = nullptr;
}

// ---------------------------------------------------------------------------
// Document lifecycle
// ---------------------------------------------------------------------------
Document::~Document() {
  destroyForm();
  if (doc_) FPDF_CloseDocument(doc_);
}

std::unique_ptr<Document> Document::open(const std::string& path, const std::string& password,
                                         std::string* error, bool* needsPassword) {
  std::vector<uint8_t> data;
  if (!readFile(path, &data)) {
    if (error) *error = "cannot read file: " + path;
    return nullptr;
  }
  return openMemory(std::move(data), password, error, needsPassword);
}

std::unique_ptr<Document> Document::openMemory(std::vector<uint8_t> data,
                                               const std::string& password,
                                               std::string* error, bool* needsPassword) {
  initLibrary();
  std::unique_ptr<Document> d(new Document());
  d->data_ = std::move(data);
  d->doc_ = FPDF_LoadMemDocument64(d->data_.data(), d->data_.size(),
                                   password.empty() ? nullptr : password.c_str());
  if (!d->doc_) {
    if (needsPassword) *needsPassword = FPDF_GetLastError() == FPDF_ERR_PASSWORD;
    if (error) *error = lastErrorString();
    return nullptr;
  }
  d->encrypted_ = FPDF_GetSecurityHandlerRevision(d->doc_) >= 0;
  d->password_ = password;
  d->initForm();
  return d;
}

std::unique_ptr<Document> Document::createNew() {
  initLibrary();
  std::unique_ptr<Document> d(new Document());
  d->doc_ = FPDF_CreateNewDocument();
  d->initForm();
  return d;
}

fpdf_page_t__* Document::page(int index) {
  if (index < 0 || index >= pageCount()) return nullptr;
  auto it = pages_.find(index);
  if (it != pages_.end()) return it->second;
  FPDF_PAGE p = FPDF_LoadPage(doc_, index);
  if (!p) return nullptr;
  if (form_) {
    FORM_OnAfterLoadPage(p, form_);
  }
  pages_[index] = p;
  return p;
}

fpdf_textpage_t__* Document::textPage(int index) {
  auto it = textPages_.find(index);
  if (it != textPages_.end()) return it->second;
  FPDF_PAGE p = page(index);
  if (!p) return nullptr;
  FPDF_TEXTPAGE tp = FPDFText_LoadPage(p);
  if (tp) textPages_[index] = tp;
  return tp;
}

void Document::closePages() {
  for (auto& kv : textPages_) FPDFText_ClosePage(kv.second);
  textPages_.clear();
  for (auto& kv : pages_) {
    if (form_) FORM_OnBeforeClosePage(kv.second, form_);
    FPDF_ClosePage(kv.second);
  }
  pages_.clear();
}

namespace {
struct BufferWriter : FPDF_FILEWRITE {
  std::vector<uint8_t>* out;
};
int writeBlock(FPDF_FILEWRITE* self, const void* data, unsigned long size) {
  auto* w = static_cast<BufferWriter*>(self);
  const auto* p = static_cast<const uint8_t*>(data);
  w->out->insert(w->out->end(), p, p + size);
  return 1;
}
}  // namespace

std::vector<uint8_t> Document::saveToMemory(bool incremental) {
  // Make sure in-progress form edits are committed.
  if (form_) FORM_ForceToKillFocus(form_);
  std::vector<uint8_t> out;
  BufferWriter w;
  w.version = 1;
  w.WriteBlock = writeBlock;
  w.out = &out;
  if (!FPDF_SaveAsCopy(doc_, &w, incremental ? FPDF_INCREMENTAL : FPDF_NO_INCREMENTAL)) out.clear();
  return out;
}

bool Document::save(const std::string& path, bool incremental, std::string* error) {
  std::vector<uint8_t> bytes = saveToMemory(incremental);
  if (bytes.empty()) {
    if (error) *error = "PDFium failed to serialise the document";
    return false;
  }
  if (!writeFile(path, bytes)) {
    if (error) *error = "cannot write file: " + path;
    return false;
  }
  modified_ = false;
  return true;
}

std::unique_ptr<Document> Document::clone() {
  return openMemory(saveToMemory(false), password_);
}

// ---------------------------------------------------------------------------
// Info
// ---------------------------------------------------------------------------
int Document::pageCount() const { return doc_ ? FPDF_GetPageCount(doc_) : 0; }

SizeF Document::pageSize(int index) const {
  FS_SIZEF s{0, 0};
  if (doc_) FPDF_GetPageSizeByIndexF(doc_, index, &s);
  return {s.width, s.height};
}

int Document::pageRotation(int index) const {
  auto* self = const_cast<Document*>(this);
  FPDF_PAGE p = self->page(index);
  return p ? FPDFPage_GetRotation(p) : 0;
}

std::string Document::metadata(const std::string& key) const {
  unsigned long n = FPDF_GetMetaText(doc_, key.c_str(), nullptr, 0);
  if (n <= 2) return {};
  std::vector<unsigned short> buf(n / 2 + 1, 0);
  FPDF_GetMetaText(doc_, key.c_str(), buf.data(), n);
  return utf16ToUtf8(buf.data(), buf.size());
}

static void walkOutline(FPDF_DOCUMENT doc, FPDF_BOOKMARK parent, std::vector<OutlineItem>* out,
                        int depth, std::set<FPDF_BOOKMARK>* seen) {
  if (depth > 64) return;
  for (FPDF_BOOKMARK bm = FPDFBookmark_GetFirstChild(doc, parent); bm;
       bm = FPDFBookmark_GetNextSibling(doc, bm)) {
    if (!seen->insert(bm).second) break;  // cycle guard
    OutlineItem item;
    unsigned long n = FPDFBookmark_GetTitle(bm, nullptr, 0);
    if (n > 2) {
      std::vector<unsigned short> buf(n / 2 + 1, 0);
      FPDFBookmark_GetTitle(bm, buf.data(), n);
      item.title = utf16ToUtf8(buf.data(), buf.size());
    }
    FPDF_DEST dest = FPDFBookmark_GetDest(doc, bm);
    if (!dest) {
      FPDF_ACTION act = FPDFBookmark_GetAction(bm);
      if (act && FPDFAction_GetType(act) == PDFACTION_GOTO) dest = FPDFAction_GetDest(doc, act);
    }
    if (dest) item.page = FPDFDest_GetDestPageIndex(doc, dest);
    walkOutline(doc, bm, &item.children, depth + 1, seen);
    out->push_back(std::move(item));
  }
}

std::vector<OutlineItem> Document::outline() const {
  std::vector<OutlineItem> out;
  std::set<FPDF_BOOKMARK> seen;
  walkOutline(doc_, nullptr, &out, 0, &seen);
  return out;
}

int Document::fileVersion() const {
  int v = 0;
  FPDF_GetFileVersion(doc_, &v);
  return v;
}

bool Document::hasForm() const {
  int t = FPDF_GetFormType(doc_);
  return t == FORMTYPE_ACRO_FORM || t == FORMTYPE_XFA_FULL || t == FORMTYPE_XFA_FOREGROUND;
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------
Image Document::renderPage(int index, float scale, bool annotations, bool forms) {
  Image img;
  FPDF_PAGE p = page(index);
  if (!p) return img;
  SizeF s = pageSize(index);
  int w = std::max(1, static_cast<int>(std::lround(s.width * scale)));
  int h = std::max(1, static_cast<int>(std::lround(s.height * scale)));
  FPDF_BITMAP bmp = FPDFBitmap_Create(w, h, 1);
  if (!bmp) return img;
  FPDFBitmap_FillRect(bmp, 0, 0, w, h, 0xFFFFFFFF);
  int flags = annotations ? FPDF_ANNOT : 0;
  FPDF_RenderPageBitmap(bmp, p, 0, 0, w, h, 0, flags);
  if (forms && annotations && form_) FPDF_FFLDraw(form_, bmp, p, 0, 0, w, h, 0, flags);
  img.width = w;
  img.height = h;
  img.stride = FPDFBitmap_GetStride(bmp);
  const auto* buf = static_cast<const uint8_t*>(FPDFBitmap_GetBuffer(bmp));
  img.pixels.assign(buf, buf + static_cast<size_t>(img.stride) * h);
  FPDFBitmap_Destroy(bmp);
  return img;
}

Image Document::renderThumbnail(int index, int maxSide) {
  SizeF s = pageSize(index);
  float m = std::max(s.width, s.height);
  float scale = m > 0 ? maxSide / m : 1.f;
  return renderPage(index, scale, true, false);
}

PointF Document::deviceToPage(int index, float scale, float dx, float dy) {
  FPDF_PAGE p = page(index);
  PointF r;
  if (!p) return r;
  // Work at 8x precision since PDFium takes integer device coordinates.
  const float k = 8.f;
  SizeF s = pageSize(index);
  int w = static_cast<int>(std::lround(s.width * scale * k));
  int h = static_cast<int>(std::lround(s.height * scale * k));
  double x = 0, y = 0;
  FPDF_DeviceToPage(p, 0, 0, w, h, 0, static_cast<int>(std::lround(dx * k)),
                    static_cast<int>(std::lround(dy * k)), &x, &y);
  r.x = static_cast<float>(x);
  r.y = static_cast<float>(y);
  return r;
}

void Document::pageToDevice(int index, float scale, PointF pt, float* dx, float* dy) {
  FPDF_PAGE p = page(index);
  if (!p) return;
  const float k = 8.f;
  SizeF s = pageSize(index);
  int w = static_cast<int>(std::lround(s.width * scale * k));
  int h = static_cast<int>(std::lround(s.height * scale * k));
  int ix = 0, iy = 0;
  FPDF_PageToDevice(p, 0, 0, w, h, 0, pt.x, pt.y, &ix, &iy);
  *dx = ix / k;
  *dy = iy / k;
}

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------
int Document::charCount(int index) {
  FPDF_TEXTPAGE tp = textPage(index);
  return tp ? FPDFText_CountChars(tp) : 0;
}

std::string Document::textRange(int index, int start, int count) {
  FPDF_TEXTPAGE tp = textPage(index);
  if (!tp || count <= 0) return {};
  std::vector<unsigned short> buf(static_cast<size_t>(count) + 1, 0);
  int n = FPDFText_GetText(tp, start, count, buf.data());
  if (n <= 0) return {};
  return utf16ToUtf8(buf.data(), static_cast<size_t>(n));
}

std::string Document::pageText(int index) { return textRange(index, 0, charCount(index)); }

int Document::charIndexAt(int index, PointF p, float tol) {
  FPDF_TEXTPAGE tp = textPage(index);
  if (!tp) return -1;
  return FPDFText_GetCharIndexAtPos(tp, p.x, p.y, tol, tol);
}

std::vector<RectF> Document::textRects(int index, int start, int count) {
  std::vector<RectF> out;
  FPDF_TEXTPAGE tp = textPage(index);
  if (!tp || count <= 0) return out;
  int n = FPDFText_CountRects(tp, start, count);
  for (int i = 0; i < n; ++i) {
    double l, t, r, b;
    if (FPDFText_GetRect(tp, i, &l, &t, &r, &b))
      out.push_back({static_cast<float>(l), static_cast<float>(t), static_cast<float>(r),
                     static_cast<float>(b)});
  }
  return out;
}

std::vector<SearchHit> Document::search(const std::string& utf8, bool matchCase, bool wholeWord,
                                        int maxHits) {
  std::vector<SearchHit> hits;
  if (utf8.empty()) return hits;
  std::u16string q = utf8ToUtf16(utf8);
  unsigned long flags = (matchCase ? FPDF_MATCHCASE : 0) | (wholeWord ? FPDF_MATCHWHOLEWORD : 0);
  for (int i = 0; i < pageCount() && static_cast<int>(hits.size()) < maxHits; ++i) {
    FPDF_TEXTPAGE tp = textPage(i);
    if (!tp) continue;
    FPDF_SCHHANDLE sh = FPDFText_FindStart(tp, wide(q), flags, 0);
    if (!sh) continue;
    while (FPDFText_FindNext(sh) && static_cast<int>(hits.size()) < maxHits) {
      SearchHit h;
      h.page = i;
      h.charIndex = FPDFText_GetSchResultIndex(sh);
      h.charCount = FPDFText_GetSchCount(sh);
      h.rects = textRects(i, h.charIndex, h.charCount);
      hits.push_back(std::move(h));
    }
    FPDFText_FindClose(sh);
  }
  return hits;
}

// ---------------------------------------------------------------------------
// Page operations
// ---------------------------------------------------------------------------
bool Document::rotatePage(int index, int quarterTurnsCW) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  int r = ((FPDFPage_GetRotation(p) + quarterTurnsCW) % 4 + 4) % 4;
  FPDFPage_SetRotation(p, r);
  closePages();  // sizes changed
  modified_ = true;
  return true;
}

bool Document::deletePages(std::vector<int> pages) {
  std::sort(pages.begin(), pages.end());
  pages.erase(std::unique(pages.begin(), pages.end()), pages.end());
  if (pages.empty()) return false;
  closePages();
  int n = pageCount();
  for (auto it = pages.rbegin(); it != pages.rend(); ++it) {
    if (*it < 0 || *it >= n) return false;
    FPDFPage_Delete(doc_, *it);
  }
  modified_ = true;
  return true;
}

bool Document::insertBlankPage(int at, float width, float height) {
  closePages();
  if (at < 0 || at > pageCount()) at = pageCount();
  FPDF_PAGE p = FPDFPage_New(doc_, at, width, height);
  if (!p) return false;
  FPDFPage_GenerateContent(p);
  FPDF_ClosePage(p);
  modified_ = true;
  return true;
}

bool Document::movePages(const std::vector<int>& pages, int destIndex) {
  if (pages.empty()) return false;
  closePages();
  bool ok = FPDF_MovePages(doc_, pages.data(), static_cast<unsigned long>(pages.size()), destIndex);
  if (ok) modified_ = true;
  return ok;
}

bool Document::importPages(Document& src, const std::vector<int>& pages, int at) {
  closePages();
  if (at < 0 || at > pageCount()) at = pageCount();
  bool ok;
  if (pages.empty()) {
    ok = FPDF_ImportPagesByIndex(doc_, src.doc_, nullptr, 0, at);
  } else {
    ok = FPDF_ImportPagesByIndex(doc_, src.doc_, pages.data(),
                                 static_cast<unsigned long>(pages.size()), at);
  }
  if (ok) modified_ = true;
  return ok;
}

std::unique_ptr<Document> Document::extractPages(const std::vector<int>& pages) {
  auto out = createNew();
  if (!out->importPages(*this, pages, 0)) return nullptr;
  FPDF_CopyViewerPreferences(out->doc_, doc_);
  return out;
}

std::unique_ptr<Document> Document::nUp(float outW, float outH, int cols, int rows) {
  FPDF_DOCUMENT nd = FPDF_ImportNPagesToOne(doc_, outW, outH, cols, rows);
  if (!nd) return nullptr;
  std::unique_ptr<Document> d(new Document());
  d->doc_ = nd;
  // Round-trip so the new document owns a self-contained memory image.
  auto bytes = d->saveToMemory(false);
  return openMemory(std::move(bytes));
}

// ---------------------------------------------------------------------------
// Annotations
// ---------------------------------------------------------------------------
std::vector<AnnotInfo> Document::annotations(int index) {
  std::vector<AnnotInfo> out;
  FPDF_PAGE p = page(index);
  if (!p) return out;
  int n = FPDFPage_GetAnnotCount(p);
  for (int i = 0; i < n; ++i) {
    FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, i);
    if (!a) continue;
    AnnotInfo info;
    info.index = i;
    info.type = fromSubtype(FPDFAnnot_GetSubtype(a));
    FS_RECTF r;
    if (FPDFAnnot_GetRect(a, &r)) info.rect = {r.left, r.top, r.right, r.bottom};
    unsigned int R = 0, G = 0, B = 0, A = 255;
    if (FPDFAnnot_GetColor(a, FPDFANNOT_COLORTYPE_Color, &R, &G, &B, &A))
      info.color = {static_cast<uint8_t>(R), static_cast<uint8_t>(G), static_cast<uint8_t>(B),
                    static_cast<uint8_t>(A)};
    auto getStr = [&](const char* key) -> std::string {
      unsigned long len = FPDFAnnot_GetStringValue(a, key, nullptr, 0);
      if (len <= 2) return {};
      std::vector<unsigned short> buf(len / 2 + 1, 0);
      FPDFAnnot_GetStringValue(a, key, buf.data(), len);
      return utf16ToUtf8(buf.data(), buf.size());
    };
    info.contents = getStr("Contents");
    info.author = getStr("T");
    FPDFPage_CloseAnnot(a);
    out.push_back(std::move(info));
  }
  return out;
}

int Document::annotationAt(int index, PointF pt) {
  auto list = annotations(index);
  for (int i = static_cast<int>(list.size()) - 1; i >= 0; --i) {
    const auto& a = list[i];
    if (a.type == AnnotType::Widget || a.type == AnnotType::Link || a.type == AnnotType::Popup)
      continue;
    RectF r = a.rect.normalized();
    if (pt.x >= r.left - 2 && pt.x <= r.right + 2 && pt.y >= r.bottom - 2 && pt.y <= r.top + 2)
      return a.index;
  }
  return -1;
}

static void setCommon(FPDF_ANNOTATION a, Color c, const std::string& contents) {
  FPDFAnnot_SetColor(a, FPDFANNOT_COLORTYPE_Color, c.r, c.g, c.b, c.a);
  FPDFAnnot_SetFlags(a, FPDF_ANNOT_FLAG_PRINT);
  if (!contents.empty()) {
    auto w = utf8ToUtf16(contents);
    FPDFAnnot_SetStringValue(a, "Contents", wide(w));
  }
}

bool Document::addMarkup(int index, AnnotType type, const std::vector<RectF>& rects, Color c,
                         const std::string& contents) {
  FPDF_PAGE p = page(index);
  if (!p || rects.empty()) return false;
  if (type != AnnotType::Highlight && type != AnnotType::Underline &&
      type != AnnotType::StrikeOut && type != AnnotType::Squiggly)
    return false;
  FPDF_ANNOTATION a = FPDFPage_CreateAnnot(p, toSubtype(type));
  if (!a) return false;
  RectF bounds = rects.front().normalized();
  for (const auto& r0 : rects) {
    RectF r = r0.normalized();
    bounds = bounds.united(r);
    FS_QUADPOINTSF q{r.left, r.top, r.right, r.top, r.left, r.bottom, r.right, r.bottom};
    FPDFAnnot_AppendAttachmentPoints(a, &q);
  }
  FS_RECTF fr{bounds.left, bounds.top, bounds.right, bounds.bottom};
  FPDFAnnot_SetRect(a, &fr);
  setCommon(a, c, contents);
  FPDFPage_CloseAnnot(a);
  modified_ = true;
  return true;
}

bool Document::addInk(int index, const std::vector<std::vector<PointF>>& strokes, Color c,
                      float width) {
  FPDF_PAGE p = page(index);
  if (!p || strokes.empty()) return false;
  FPDF_ANNOTATION a = FPDFPage_CreateAnnot(p, FPDF_ANNOT_INK);
  if (!a) return false;
  bool first = true;
  RectF bounds;
  for (const auto& s : strokes) {
    if (s.empty()) continue;
    std::vector<FS_POINTF> pts;
    pts.reserve(s.size());
    for (const auto& pt : s) {
      pts.push_back({pt.x, pt.y});
      RectF r{pt.x, pt.y, pt.x, pt.y};
      bounds = first ? r : bounds.united(r);
      first = false;
    }
    FPDFAnnot_AddInkStroke(a, pts.data(), pts.size());
  }
  float pad = width;
  FS_RECTF fr{bounds.left - pad, bounds.top + pad, bounds.right + pad, bounds.bottom - pad};
  FPDFAnnot_SetRect(a, &fr);
  FPDFAnnot_SetBorder(a, 0, 0, width);
  setCommon(a, c, {});
  FPDFPage_CloseAnnot(a);
  modified_ = true;
  return true;
}

bool Document::addShape(int index, AnnotType type, RectF r, Color c, float width) {
  FPDF_PAGE p = page(index);
  if (!p || (type != AnnotType::Square && type != AnnotType::Circle)) return false;
  FPDF_ANNOTATION a = FPDFPage_CreateAnnot(p, toSubtype(type));
  if (!a) return false;
  r = r.normalized();
  FS_RECTF fr{r.left, r.top, r.right, r.bottom};
  FPDFAnnot_SetRect(a, &fr);
  FPDFAnnot_SetBorder(a, 0, 0, width);
  setCommon(a, c, {});
  FPDFPage_CloseAnnot(a);
  modified_ = true;
  return true;
}

bool Document::addNote(int index, PointF at, const std::string& text, Color c,
                       const std::string& author) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  FPDF_ANNOTATION a = FPDFPage_CreateAnnot(p, FPDF_ANNOT_TEXT);
  if (!a) return false;
  FS_RECTF fr{at.x, at.y, at.x + 20, at.y - 20};
  FPDFAnnot_SetRect(a, &fr);
  setCommon(a, c, text);
  if (!author.empty()) {
    auto w = utf8ToUtf16(author);
    FPDFAnnot_SetStringValue(a, "T", wide(w));
  }
  FPDFPage_CloseAnnot(a);
  modified_ = true;
  return true;
}

bool Document::setAnnotationContents(int index, int annotIndex, const std::string& text) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, annotIndex);
  if (!a) return false;
  auto w = utf8ToUtf16(text);
  bool ok = FPDFAnnot_SetStringValue(a, "Contents", wide(w));
  FPDFPage_CloseAnnot(a);
  if (ok) modified_ = true;
  return ok;
}

bool Document::removeAnnotation(int index, int annotIndex) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  // Remove an attached Popup as well, if any.
  bool ok = FPDFPage_RemoveAnnot(p, annotIndex);
  if (ok) modified_ = true;
  return ok;
}

// ---------------------------------------------------------------------------
// Page content
// ---------------------------------------------------------------------------
bool Document::commitPage(int index) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  bool ok = FPDFPage_GenerateContent(p);
  // Text pages cache glyph positions; refresh after content changes.
  auto it = textPages_.find(index);
  if (it != textPages_.end()) {
    FPDFText_ClosePage(it->second);
    textPages_.erase(it);
  }
  if (ok) modified_ = true;
  return ok;
}

int Document::pageObjectCount(int index) {
  FPDF_PAGE p = page(index);
  return p ? FPDFPage_CountObjects(p) : 0;
}

static bool isAsciiLatin(const std::u16string& s) {
  for (char16_t c : s)
    if (c > 0xFF) return false;
  return true;
}

// Reduce a TrueType font (or the first face of a .ttc collection) to the glyphs
// needed for `text`. Without this a single CJK label would embed a 5-20 MB font.
static bool prepareFont(std::vector<uint8_t>* data, const std::u16string& text,
                        std::string* error) {
#ifdef EASYPDF_WITH_HARFBUZZ
  hb_blob_t* blob = hb_blob_create(reinterpret_cast<const char*>(data->data()),
                                   static_cast<unsigned>(data->size()), HB_MEMORY_MODE_READONLY,
                                   nullptr, nullptr);
  hb_face_t* face = hb_face_create(blob, 0);
  hb_blob_destroy(blob);
  if (hb_face_get_glyph_count(face) == 0) {
    hb_face_destroy(face);
    if (error) *error = "not a valid font file";
    return false;
  }
  hb_blob_t* glyf = hb_face_reference_table(face, HB_TAG('g', 'l', 'y', 'f'));
  bool hasGlyf = hb_blob_get_length(glyf) > 0;
  hb_blob_destroy(glyf);
  if (!hasGlyf) {
    hb_face_destroy(face);
    if (error)
      *error = "PostScript-flavoured (CFF) OpenType fonts are not supported yet; "
               "choose a TrueType (.ttf/.ttc) font";
    return false;
  }
  hb_subset_input_t* in = hb_subset_input_create_or_fail();
  hb_set_t* uni = hb_subset_input_unicode_set(in);
  for (size_t i = 0; i < text.size(); ++i) {
    uint32_t c = text[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < text.size()) {
      c = 0x10000 + ((c - 0xD800) << 10) + (text[i + 1] - 0xDC00);
      ++i;
    }
    hb_set_add(uni, c);
  }
  hb_set_add(uni, ' ');
  // Layout tables are useless for PDF embedding.
  hb_set_t* drop = hb_subset_input_set(in, HB_SUBSET_SETS_DROP_TABLE_TAG);
  for (hb_tag_t t : {HB_TAG('G', 'S', 'U', 'B'), HB_TAG('G', 'P', 'O', 'S'),
                     HB_TAG('G', 'D', 'E', 'F'), HB_TAG('B', 'A', 'S', 'E'),
                     HB_TAG('J', 'S', 'T', 'F'), HB_TAG('D', 'S', 'I', 'G')})
    hb_set_add(drop, t);
  hb_face_t* sub = hb_subset_or_fail(face, in);
  hb_subset_input_destroy(in);
  hb_face_destroy(face);
  if (!sub) return true;  // fall back to embedding the whole font
  hb_blob_t* out = hb_face_reference_blob(sub);
  unsigned len = 0;
  const char* bytes = hb_blob_get_data(out, &len);
  if (len > 0) data->assign(bytes, bytes + len);
  hb_blob_destroy(out);
  hb_face_destroy(sub);
  return true;
#else
  (void)data;
  (void)text;
  (void)error;
  return true;
#endif
}

// Creates a text object; returns nullptr on failure.
static FPDF_PAGEOBJECT makeText(FPDF_DOCUMENT doc, const std::string& utf8, float size, Color c,
                                const std::string& fontFile, std::string* error) {
  std::u16string w = utf8ToUtf16(utf8);
  FPDF_FONT font = nullptr;
  if (fontFile.empty()) {
    if (!isAsciiLatin(w)) {
      if (error) *error = "text contains non-Latin characters; please choose a font file (.ttf/.otf)";
      return nullptr;
    }
    font = FPDFText_LoadStandardFont(doc, "Helvetica");
  } else {
    std::vector<uint8_t> data;
    if (!readFile(fontFile, &data)) {
      if (error) *error = "cannot read font file " + fontFile;
      return nullptr;
    }
    if (!prepareFont(&data, w, error)) return nullptr;
    font = FPDFText_LoadFont(doc, data.data(), static_cast<uint32_t>(data.size()),
                             FPDF_FONT_TRUETYPE, /*cid=*/1);
  }
  if (!font) {
    if (error) *error = "font could not be loaded (TrueType/OpenType .ttf/.otf required)";
    return nullptr;
  }
  FPDF_PAGEOBJECT obj = FPDFPageObj_CreateTextObj(doc, font, size);
  FPDFFont_Close(font);
  if (!obj) return nullptr;
  FPDFText_SetText(obj, wide(w));
  FPDFPageObj_SetFillColor(obj, c.r, c.g, c.b, c.a);
  return obj;
}

bool Document::addText(int index, PointF baseline, const std::string& utf8, float fontSize, Color c,
                       const std::string& fontFile, float rotationDeg, std::string* error) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  FPDF_PAGEOBJECT obj = makeText(doc_, utf8, fontSize, c, fontFile, error);
  if (!obj) return false;
  double rad = rotationDeg * M_PI / 180.0;
  double cs = std::cos(rad), sn = std::sin(rad);
  FPDFPageObj_Transform(obj, cs, sn, -sn, cs, baseline.x, baseline.y);
  FPDFPage_InsertObject(p, obj);
  return commitPage(index);
}

static FPDF_BITMAP toBitmap(const Image& img, float opacity, std::vector<uint8_t>* storage) {
  *storage = img.pixels;
  if (opacity < 1.f) {
    for (int y = 0; y < img.height; ++y) {
      uint8_t* row = storage->data() + static_cast<size_t>(y) * img.stride;
      for (int x = 0; x < img.width; ++x) row[x * 4 + 3] = static_cast<uint8_t>(row[x * 4 + 3] * opacity);
    }
  }
  bool hasAlpha = false;
  for (int y = 0; y < img.height && !hasAlpha; ++y) {
    const uint8_t* row = storage->data() + static_cast<size_t>(y) * img.stride;
    for (int x = 0; x < img.width; ++x)
      if (row[x * 4 + 3] != 255) {
        hasAlpha = true;
        break;
      }
  }
  return FPDFBitmap_CreateEx(img.width, img.height, hasAlpha ? FPDFBitmap_BGRA : FPDFBitmap_BGRx,
                             storage->data(), img.stride);
}

bool Document::addImage(int index, RectF r, const Image& img, float opacity) {
  FPDF_PAGE p = page(index);
  if (!p || img.isNull()) return false;
  r = r.normalized();
  std::vector<uint8_t> storage;
  FPDF_BITMAP bmp = toBitmap(img, opacity, &storage);
  if (!bmp) return false;
  FPDF_PAGEOBJECT obj = FPDFPageObj_NewImageObj(doc_);
  bool ok = obj && FPDFImageObj_SetBitmap(&p, 1, obj, bmp);
  FPDFBitmap_Destroy(bmp);
  if (!ok) {
    if (obj) FPDFPageObj_Destroy(obj);
    return false;
  }
  FPDFImageObj_SetMatrix(obj, r.width(), 0, 0, r.height(), r.left, r.bottom);
  FPDFPage_InsertObject(p, obj);
  return commitPage(index);
}

namespace {
struct MemAccess {
  const std::vector<uint8_t>* data;
};
int getBlock(void* param, unsigned long pos, unsigned char* buf, unsigned long size) {
  auto* m = static_cast<MemAccess*>(param);
  if (pos + size > m->data->size()) return 0;
  std::memcpy(buf, m->data->data() + pos, size);
  return 1;
}
}  // namespace

bool Document::addJpeg(int index, RectF r, const std::string& jpegPath) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  std::vector<uint8_t> data;
  if (!readFile(jpegPath, &data) || data.size() < 4) return false;
  MemAccess m{&data};
  FPDF_FILEACCESS fa;
  fa.m_FileLen = static_cast<unsigned long>(data.size());
  fa.m_GetBlock = getBlock;
  fa.m_Param = &m;
  FPDF_PAGEOBJECT obj = FPDFPageObj_NewImageObj(doc_);
  if (!obj || !FPDFImageObj_LoadJpegFileInline(&p, 1, obj, &fa)) {
    if (obj) FPDFPageObj_Destroy(obj);
    return false;
  }
  r = r.normalized();
  FPDFImageObj_SetMatrix(obj, r.width(), 0, 0, r.height(), r.left, r.bottom);
  FPDFPage_InsertObject(p, obj);
  return commitPage(index);
}

bool Document::addRect(int index, RectF r, Color fill, Color stroke, float strokeWidth) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  r = r.normalized();
  FPDF_PAGEOBJECT obj = FPDFPageObj_CreateNewRect(r.left, r.bottom, r.width(), r.height());
  if (!obj) return false;
  FPDFPageObj_SetFillColor(obj, fill.r, fill.g, fill.b, fill.a);
  bool doStroke = strokeWidth > 0 && stroke.a > 0;
  if (doStroke) {
    FPDFPageObj_SetStrokeColor(obj, stroke.r, stroke.g, stroke.b, stroke.a);
    FPDFPageObj_SetStrokeWidth(obj, strokeWidth);
  }
  FPDFPath_SetDrawMode(obj, fill.a > 0 ? FPDF_FILLMODE_WINDING : FPDF_FILLMODE_NONE, doStroke);
  FPDFPage_InsertObject(p, obj);
  return commitPage(index);
}

bool Document::flattenPage(int index) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  int r = FPDFPage_Flatten(p, FLAT_NORMALDISPLAY);
  closePages();  // page must be reloaded after flattening
  if (r == FLATTEN_SUCCESS) modified_ = true;
  return r != FLATTEN_FAIL;
}

// Map a point given in the *displayed* page frame (origin bottom-left, rotation applied)
// into raw page space.
static PointF displayToRaw(Document& d, int index, float X, float Y) {
  SizeF s = d.pageSize(index);
  // device coords at scale 1: y grows downward
  return d.deviceToPage(index, 1.f, X, s.height - Y);
}

bool Document::addWatermark(const std::string& text, float fontSize, Color c, float rotationDeg,
                            const std::string& fontFile) {
  for (int i = 0; i < pageCount(); ++i) {
    FPDF_PAGE p = page(i);
    if (!p) return false;
    FPDF_PAGEOBJECT obj = makeText(doc_, text, fontSize, c, fontFile, nullptr);
    if (!obj) return false;
    float l, b, r, t;
    FPDFPageObj_GetBounds(obj, &l, &b, &r, &t);
    float w = r - l, h = t - b;
    SizeF s = pageSize(i);
    PointF centre = displayToRaw(*this, i, s.width / 2, s.height / 2);
    double rad = (rotationDeg + 90.0 * pageRotation(i)) * M_PI / 180.0;
    double cs = std::cos(rad), sn = std::sin(rad);
    FPDFPageObj_Transform(obj, 1, 0, 0, 1, -w / 2 - l, -h / 2 - b);
    FPDFPageObj_Transform(obj, cs, sn, -sn, cs, centre.x, centre.y);
    FPDFPage_InsertObject(p, obj);
    if (!commitPage(i)) return false;
  }
  return true;
}

bool Document::addPageNumbers(const std::string& pattern, float fontSize, int position, Color c) {
  const int n = pageCount();
  for (int i = 0; i < n; ++i) {
    std::string label = pattern;
    auto replaceAll = [&](const std::string& from, const std::string& to) {
      for (size_t pos = 0; (pos = label.find(from, pos)) != std::string::npos; pos += to.size())
        label.replace(pos, from.size(), to);
    };
    replaceAll("{n}", std::to_string(i + 1));
    replaceAll("{N}", std::to_string(n));
    FPDF_PAGE p = page(i);
    FPDF_PAGEOBJECT obj = makeText(doc_, label, fontSize, c, {}, nullptr);
    if (!p || !obj) return false;
    float l, b, r, t;
    FPDFPageObj_GetBounds(obj, &l, &b, &r, &t);
    float w = r - l;
    SizeF s = pageSize(i);
    const float margin = 24.f;
    float X = 0, Y = 0;  // displayed frame, text baseline-left
    switch (position) {
      case 1: X = s.width - margin - w; Y = margin; break;
      case 2: X = s.width - margin - w; Y = s.height - margin - fontSize; break;
      default: X = (s.width - w) / 2; Y = margin; break;
    }
    PointF at = displayToRaw(*this, i, X, Y);
    double rad = 90.0 * pageRotation(i) * M_PI / 180.0;
    double cs = std::cos(rad), sn = std::sin(rad);
    FPDFPageObj_Transform(obj, cs, sn, -sn, cs, at.x, at.y);
    FPDFPage_InsertObject(p, obj);
    if (!commitPage(i)) return false;
  }
  return true;
}

bool Document::appendImagePage(const std::string& imagePath, bool fitA4, std::string* error) {
  bool isJpeg = false;
  {
    std::ifstream f(imagePath, std::ios::binary);
    unsigned char m[3] = {0, 0, 0};
    f.read(reinterpret_cast<char*>(m), 3);
    isJpeg = f && m[0] == 0xFF && m[1] == 0xD8 && m[2] == 0xFF;
  }
  Image img = Image::fromFile(imagePath, error);
  if (img.isNull()) return false;
  float iw = img.width * 0.75f, ih = img.height * 0.75f;  // 96 dpi -> pt
  float pw = iw, ph = ih;
  RectF dst{0, ih, iw, 0};
  if (fitA4) {
    bool landscape = iw > ih;
    pw = landscape ? 842.f : 595.f;
    ph = landscape ? 595.f : 842.f;
    const float margin = 18.f;
    float k = std::min((pw - 2 * margin) / iw, (ph - 2 * margin) / ih);
    k = std::min(k, 1.f);  // never upscale
    float w = iw * k, h = ih * k;
    dst = {(pw - w) / 2, (ph + h) / 2, (pw + w) / 2, (ph - h) / 2};
  }
  int at = pageCount();
  if (!insertBlankPage(at, pw, ph)) return false;
  bool ok = isJpeg ? addJpeg(at, dst, imagePath) : addImage(at, dst, img);
  if (!ok && error) *error = "failed to place image";
  return ok;
}

// ---------------------------------------------------------------------------
// Forms
// ---------------------------------------------------------------------------
std::vector<FormFieldInfo> Document::formFields() {
  std::vector<FormFieldInfo> out;
  if (!form_) return out;
  for (int i = 0; i < pageCount(); ++i) {
    FPDF_PAGE p = page(i);
    int n = FPDFPage_GetAnnotCount(p);
    for (int k = 0; k < n; ++k) {
      FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, k);
      if (!a) continue;
      if (FPDFAnnot_GetSubtype(a) == FPDF_ANNOT_WIDGET) {
        FormFieldInfo f;
        f.page = i;
        unsigned long len = FPDFAnnot_GetFormFieldName(form_, a, nullptr, 0);
        if (len > 2) {
          std::vector<unsigned short> buf(len / 2 + 1, 0);
          FPDFAnnot_GetFormFieldName(form_, a, buf.data(), len);
          f.name = utf16ToUtf8(buf.data(), buf.size());
        }
        len = FPDFAnnot_GetFormFieldValue(form_, a, nullptr, 0);
        if (len > 2) {
          std::vector<unsigned short> buf(len / 2 + 1, 0);
          FPDFAnnot_GetFormFieldValue(form_, a, buf.data(), len);
          f.value = utf16ToUtf8(buf.data(), buf.size());
        }
        f.type = FPDFAnnot_GetFormFieldType(form_, a);
        if (f.type == FPDF_FORMFIELD_CHECKBOX || f.type == FPDF_FORMFIELD_RADIOBUTTON)
          f.value = FPDFAnnot_IsChecked(form_, a) ? "on" : "off";
        FS_RECTF r;
        if (FPDFAnnot_GetRect(a, &r)) f.rect = {r.left, r.top, r.right, r.bottom};
        out.push_back(std::move(f));
      }
      FPDFPage_CloseAnnot(a);
    }
  }
  return out;
}

bool Document::setFormFieldValue(const std::string& name, const std::string& value) {
  if (!form_) return false;
  bool done = false;
  for (int i = 0; i < pageCount() && !done; ++i) {
    FPDF_PAGE p = page(i);
    int n = FPDFPage_GetAnnotCount(p);
    for (int k = 0; k < n && !done; ++k) {
      FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, k);
      if (!a) continue;
      if (FPDFAnnot_GetSubtype(a) == FPDF_ANNOT_WIDGET) {
        unsigned long len = FPDFAnnot_GetFormFieldName(form_, a, nullptr, 0);
        std::vector<unsigned short> buf(len / 2 + 1, 0);
        if (len > 2) FPDFAnnot_GetFormFieldName(form_, a, buf.data(), len);
        if (utf16ToUtf8(buf.data(), buf.size()) == name) {
          int type = FPDFAnnot_GetFormFieldType(form_, a);
          FS_RECTF r;
          FPDFAnnot_GetRect(a, &r);
          double cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
          if (type == FPDF_FORMFIELD_TEXTFIELD || type == FPDF_FORMFIELD_COMBOBOX) {
            if (type == FPDF_FORMFIELD_COMBOBOX) {
              int cnt = FPDFAnnot_GetOptionCount(form_, a);
              for (int o = 0; o < cnt; ++o) {
                unsigned long ol = FPDFAnnot_GetOptionLabel(form_, a, o, nullptr, 0);
                std::vector<unsigned short> ob(ol / 2 + 1, 0);
                FPDFAnnot_GetOptionLabel(form_, a, o, ob.data(), ol);
                if (utf16ToUtf8(ob.data(), ob.size()) == value) {
                  FORM_SetFocusedAnnot(form_, a);
                  done = FORM_SetIndexSelected(form_, p, o, true);
                  break;
                }
              }
            }
            if (!done) {
              FORM_SetFocusedAnnot(form_, a);
              FORM_SelectAllText(form_, p);
              auto w = utf8ToUtf16(value);
              FORM_ReplaceSelection(form_, p, wide(w));
              done = true;
            }
            FORM_ForceToKillFocus(form_);
          } else if (type == FPDF_FORMFIELD_CHECKBOX || type == FPDF_FORMFIELD_RADIOBUTTON) {
            bool want = value == "on" || value == "true" || value == "1" || value == "yes";
            if (FPDFAnnot_IsChecked(form_, a) != want) {
              FORM_OnLButtonDown(form_, p, 0, cx, cy);
              FORM_OnLButtonUp(form_, p, 0, cx, cy);
            }
            FORM_ForceToKillFocus(form_);
            done = true;
          }
        }
      }
      FPDFPage_CloseAnnot(a);
    }
  }
  if (done) modified_ = true;
  return done;
}

bool Document::formMouseDown(int index, PointF p) {
  return form_ && FORM_OnLButtonDown(form_, page(index), 0, p.x, p.y);
}
bool Document::formMouseUp(int index, PointF p) {
  return form_ && FORM_OnLButtonUp(form_, page(index), 0, p.x, p.y);
}
bool Document::formMouseMove(int index, PointF p) {
  return form_ && FORM_OnMouseMove(form_, page(index), 0, p.x, p.y);
}
bool Document::formChar(int index, uint32_t cp) {
  return form_ && FORM_OnChar(form_, page(index), static_cast<int>(cp), 0);
}
bool Document::formKeyDown(int index, int key, int mods) {
  return form_ && FORM_OnKeyDown(form_, page(index), key, mods);
}
bool Document::formHasFieldAt(int index, PointF p) {
  return form_ && FPDFPage_HasFormFieldAtPoint(form_, page(index), p.x, p.y) >= 0;
}
void Document::formKillFocus() {
  if (form_) FORM_ForceToKillFocus(form_);
}

// ---------------------------------------------------------------------------
// qpdf
// ---------------------------------------------------------------------------
bool Document::saveWithQpdf(const std::string& path, const WriteOptions& opt, std::string* error) {
#ifdef EASYPDF_WITH_QPDF
  std::vector<uint8_t> bytes = saveToMemory(false);
  if (bytes.empty()) {
    if (error) *error = "PDFium failed to serialise the document";
    return false;
  }
  try {
    QPDF q;
    q.processMemoryFile("document", reinterpret_cast<const char*>(bytes.data()), bytes.size(),
                        password_.empty() ? nullptr : password_.c_str());
    std::string tmp = path + ".easypdf-tmp";
    {
      QPDFWriter w(q, tmp.c_str());
      if (opt.encrypt) {
        std::string owner = opt.ownerPassword.empty() ? opt.userPassword : opt.ownerPassword;
        w.setR6EncryptionParameters(opt.userPassword.c_str(), owner.c_str(),
                                    /*accessibility*/ true, opt.allowCopy,
                                    /*assemble*/ opt.allowModify, /*annotate*/ opt.allowModify,
                                    /*form filling*/ true, opt.allowModify,
                                    opt.allowPrint ? qpdf_r3p_full : qpdf_r3p_none,
                                    /*encrypt metadata*/ true);
      } else {
        w.setPreserveEncryption(false);
      }
      if (opt.optimize) {
        w.setObjectStreamMode(qpdf_o_generate);
        w.setCompressStreams(true);
        w.setRecompressFlate(true);
        Pl_Flate::setCompressionLevel(9);
      }
      if (opt.linearize) w.setLinearization(true);
      w.write();
    }
    std::remove(path.c_str());
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
      if (error) *error = "cannot write file: " + path;
      return false;
    }
    return true;
  } catch (std::exception& e) {
    if (error) *error = std::string("qpdf: ") + e.what();
    return false;
  }
#else
  (void)path;
  (void)opt;
  if (error) *error = "built without qpdf support";
  return false;
#endif
}

// ---------------------------------------------------------------------------
// History
// ---------------------------------------------------------------------------
void History::push(std::vector<uint8_t> snapshot) {
  undo_.push_back(std::move(snapshot));
  if (undo_.size() > max_) undo_.erase(undo_.begin());
  redo_.clear();
}

std::vector<uint8_t> History::undo(std::vector<uint8_t> current) {
  if (undo_.empty()) return {};
  auto s = std::move(undo_.back());
  undo_.pop_back();
  redo_.push_back(std::move(current));
  return s;
}

std::vector<uint8_t> History::redo(std::vector<uint8_t> current) {
  if (redo_.empty()) return {};
  auto s = std::move(redo_.back());
  redo_.pop_back();
  undo_.push_back(std::move(current));
  return s;
}

}  // namespace easypdf
