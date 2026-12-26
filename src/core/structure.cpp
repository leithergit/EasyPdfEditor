// EasyPdf Editor - document-structure features. See easypdf/structure.h.
#include "easypdf/structure.h"
#include "easypdf/perflog.h"

#include "glyphless_font.h"

#include <fpdf_structtree.h>
#include <fpdf_text.h>
#include <fpdfview.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <set>
#include <sstream>

#ifdef EASYPDF_WITH_QPDF
#include <qpdf/BufferInputSource.hh>
#include <qpdf/Pl_String.hh>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFEmbeddedFileDocumentHelper.hh>
#include <qpdf/QPDFNameTreeObjectHelper.hh>
#include <qpdf/QPDFNumberTreeObjectHelper.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFTokenizer.hh>
#include <qpdf/QPDFWriter.hh>
#endif

namespace easypdf {

bool hasStructureSupport() {
#ifdef EASYPDF_WITH_QPDF
  return true;
#else
  return false;
#endif
}

std::unique_ptr<Document> applyTransform(Document& doc, const Transform& fn, std::string* error) {
  Bytes in = doc.saveToMemory(false);
  if (in.empty()) {
    if (error) *error = "cannot serialise the document";
    return nullptr;
  }
  Bytes out;
  if (!fn(in, doc.password(), &out, error)) return nullptr;
  std::string err;
  auto d = Document::openMemory(std::move(out), doc.password(), &err);
  if (!d && error) *error = err;
  return d;
}

// ------------------------------------------------------------------ PDFium read-back helpers
namespace {
std::string wideAttr(unsigned long (*fn)(FPDF_STRUCTELEMENT, void*, unsigned long),
                     FPDF_STRUCTELEMENT e) {
  unsigned long n = fn(e, nullptr, 0);
  if (n <= 2) return {};
  std::vector<unsigned short> buf(n / 2 + 1);
  fn(e, buf.data(), n);
  return utf16ToUtf8(buf.data(), n / 2 - 1);
}

void walkTag(FPDF_STRUCTELEMENT e, int depth, int page, std::vector<TagNode>* out) {
  if (!e || depth > 256) return;  // hostile files: bound the recursion
  TagNode n;
  n.type = wideAttr(FPDF_StructElement_GetType, e);
  n.title = wideAttr(FPDF_StructElement_GetAltText, e);
  if (n.title.empty()) n.title = wideAttr(FPDF_StructElement_GetTitle, e);
  n.depth = depth;
  n.page = page;
  int mc = FPDF_StructElement_GetMarkedContentIdCount(e);
  for (int i = 0; i < mc; ++i) {
    int id = FPDF_StructElement_GetMarkedContentIdAtIndex(e, i);
    if (id >= 0) n.mcids.push_back(id);  // -1 = the kid is a child element, not content
  }
  int kids = FPDF_StructElement_CountChildren(e);
  // PDFium yields the tree once per page; a top-level grouping element such as
  // /Document (no content of its own) is listed once, page -1, with each
  // page's children under it.
  const bool group = depth == 0 && n.mcids.empty() && kids > 0;
  const bool repeated = group && !out->empty() && (*out)[0].depth == 0 && (*out)[0].page == -1 &&
                        (*out)[0].type == n.type;
  if (group) n.page = -1;
  if (!repeated) out->push_back(n);
  for (int i = 0; i < kids; ++i) walkTag(FPDF_StructElement_GetChildAtIndex(e, i), depth + 1, page, out);
}
}  // namespace

std::vector<TagNode> readTags(Document& doc) {
  std::vector<TagNode> out;
  for (int p = 0; p < doc.pageCount(); ++p) {
    FPDF_PAGE page = doc.page(p);
    if (!page) continue;
    FPDF_STRUCTTREE tree = FPDF_StructTree_GetForPage(page);
    if (!tree) continue;
    int n = FPDF_StructTree_CountChildren(tree);
    for (int i = 0; i < n; ++i) walkTag(FPDF_StructTree_GetChildAtIndex(tree, i), 0, p, &out);
    FPDF_StructTree_Close(tree);
  }
  return out;
}

// ------------------------------------------------------------------ heading detection (PDFium)
namespace {
// 0.7.6: only lines that may be headings are kept (HeadingScan::Line), and the font sizes of
// all the text go into a histogram, so 42 638 pages scan with flat memory (they kept every
// line and one float per character: hundreds of MB).
using Line = HeadingScan::Line;
float medianSize(const std::map<int64_t, int64_t>& h, int64_t count) {  // the middle character size
  int64_t k = count / 2;
  for (const auto& [sz, n] : h)
    if ((k -= n) < 0) return float(sz) / 1000.f;
  return 0.f;
}

bool isSpace16(char16_t c) { return c == ' ' || c == '\t' || c == 0xA0 || c == 0x3000; }
bool isCjk(char16_t c) { return c >= 0x2E80 && c <= 0x9FFF; }
bool hasWordChar(const std::u16string& s) {
  for (char16_t c : s)
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x00C0) return true;
  return false;
}
std::u16string trim16(const std::u16string& s) {
  size_t a = 0, b = s.size();
  while (a < b && isSpace16(s[a])) ++a;
  while (b > a && isSpace16(s[b - 1])) --b;
  return s.substr(a, b - a);
}
float roundHalf(float v) { return std::round(v * 2.f) / 2.f; }
}  // namespace

bool scanHeadings(Document& doc, int first, int end, float ratio, HeadingScan* out,
                  const std::function<bool(int, int)>& progress) {
  std::vector<Line>& lines = out->lines;
  std::map<int64_t, int64_t>& hist = out->hist;
  int64_t& chars = out->chars;
  std::map<int64_t, int64_t> recent;  // the same as hist for this window of 256 pages
  int64_t recentChars = 0;
  size_t windowStart = lines.size();  // its first line
  // Drop what can no longer be a heading: lines of the window that is complete smaller than
  // its own body size, with some slack. Each window is judged by its own pages alone (0.7.6
  // used the size of all pages so far), so blocks of pages scanned apart, in other processes,
  // keep exactly what one scan keeps (blocks start on a window).
  auto closeWindow = [&] {
    if (recentChars > 0) {
      const float minSize = 0.9f * ratio * medianSize(recent, recentChars);
      lines.erase(std::remove_if(lines.begin() + std::ptrdiff_t(windowStart), lines.end(),
                                 [&](const Line& l) { return l.size < minSize; }),
                  lines.end());
    }
    recent.clear();
    recentChars = 0;
    windowStart = lines.size();
  };
  {
    std::lock_guard<std::recursive_mutex> lock(engineMutex());
    end = std::min(end, doc.pageCount());
  }
  first = std::max(0, first);
  std::vector<float> lineSizes;  // of the line being read
  bool reloaded = false;
  // Perf log: where the scan's time goes (page parse, text extraction, reading the characters,
  // releasing, reopening past the budget). Off: one flag test per page.
  const bool timed = perf::enabled();
  int64_t tPage = 0, tText = 0, tChars = 0, tRelease = 0, tReload = 0, t0 = timed ? perf::nowUs() : 0;
  int64_t nChars = 0;
  auto tick = [&](int64_t& acc, int64_t& mark) {
    if (!timed) return;
    const int64_t now = perf::nowUs();
    acc += now - mark;
    mark = now;
  };
  const int pages = std::max(0, end - first);
  for (int p = first; p < end; ++p) {
    if (progress && p > first && !progress(p - first, pages)) return false;
    if (p % 256 == 0) closeWindow();  // 0.7.7: windows of 256 pages counted from page 1
    std::lock_guard<std::recursive_mutex> lock(engineMutex());  // one page at a time
    const bool had = doc.isPageLoaded(p);  // the view's pages stay loaded
    int64_t mark = timed ? perf::nowUs() : 0;
    doc.page(p);
    tick(tPage, mark);
    FPDF_TEXTPAGE tp = doc.textPage(p);
    tick(tText, mark);
    if (!tp) continue;
    int n = FPDFText_CountChars(tp);
    nChars += n;
    Line cur;
    cur.page = p;
    bool open = false;
    auto flush = [&] {
      if (open && !lineSizes.empty()) {
        for (size_t a = 0, b; a < lineSizes.size(); a = b) {  // one map update per run of a size
          for (b = a + 1; b < lineSizes.size() && lineSizes[b] == lineSizes[a]; ++b) {}
          const int64_t key = std::lround(double(lineSizes[a]) * 1000), run = int64_t(b - a);
          hist[key] += run;
          recent[key] += run;
          chars += run, recentChars += run;
        }
        std::nth_element(lineSizes.begin(), lineSizes.begin() + std::ptrdiff_t(lineSizes.size() / 2), lineSizes.end());
        cur.size = lineSizes[lineSizes.size() / 2];
        cur.text = trim16(cur.text);
        if (!cur.text.empty() && cur.text.size() <= 80 && hasWordChar(cur.text))
          lines.push_back(std::move(cur));
      }
      cur = Line();
      cur.page = p;
      lineSizes.clear();
      open = false;
    };
    for (int i = 0; i < n; ++i) {
      unsigned int u = FPDFText_GetUnicode(tp, i);
      if (u == '\r' || u == '\n' || u == 0xFFFE || u == 2) {
        flush();
        continue;
      }
      double ox = 0, oy = 0;
      FPDFText_GetCharOrigin(tp, i, &ox, &oy);
      float size = float(FPDFText_GetFontSize(tp, i));
      if (open && !lineSizes.empty() && std::fabs(oy - cur.baseline) > 0.5f * std::max(size, 1.f)) flush();
      if (!open) {
        open = true;
        cur.baseline = float(oy);
        cur.top = float(oy);
      }
      double l, r, b, t;
      if (FPDFText_GetCharBox(tp, i, &l, &r, &b, &t)) cur.top = std::max(cur.top, float(t));
      if (u < 0x10000 && cur.text.size() < 200) cur.text.push_back(char16_t(u));
      if (!isSpace16(char16_t(u)) && size > 0) {
        lineSizes.push_back(size);
      }
    }
    flush();
    tick(tChars, mark);
    if (!had) doc.releasePage(p);  // a bulk scan keeps no page cached (DEV_RULES rule 4)
    tick(tRelease, mark);
    // What PDFium parsed for the pages read so far stays in memory until the document is
    // reopened (0.5): an untouched document is, past the budget, as the comment scan does.
    reloaded |= doc.reloadIfOverBudget();
    tick(tReload, mark);
  }
  if (end % 256 == 0) closeWindow();  // the same window closes in a scan that goes on
  if (reloaded) releaseFreeMemory();
  if (timed) {
    const std::string pg = std::to_string(pages) + " pages";
    perf::note("headings: parse pages", perf::nowUs() - tPage, pg);
    perf::note("headings: extract text", perf::nowUs() - tText, pg);
    perf::note("headings: read characters", perf::nowUs() - tChars, std::to_string(nChars) + " chars");
    perf::note("headings: release pages", perf::nowUs() - tRelease, pg);
    perf::note("headings: reopen past budget", perf::nowUs() - tReload, std::to_string(doc.reloadCount()) + " reopens");
    perf::note("headings: scan", t0, std::to_string(lines.size()) + " candidate lines");
  }
  return !progress || progress(pages, pages);
}

void appendHeadingScan(HeadingScan* into, HeadingScan&& later) {
  if (into->lines.empty()) into->lines = std::move(later.lines);
  else into->lines.insert(into->lines.end(), std::make_move_iterator(later.lines.begin()),
                          std::make_move_iterator(later.lines.end()));
  for (const auto& [k, n] : later.hist) into->hist[k] += n;
  into->chars += later.chars;
}

std::vector<OutlineItem> detectHeadings(Document& doc, int maxLevels, float ratio,
                                        const std::function<bool(int, int)>& progress) {
  HeadingScan scan;
  if (!scanHeadings(doc, 0, INT32_MAX, ratio, &scan, progress)) return {};
  return finishHeadings(scan, maxLevels, ratio);
}

// Little-endian: "EPH1", line count, then page, size, top, baseline, text length, UTF-16
// units per line, then the histogram (count, key and count pairs) and the character total.
namespace {
template <class T> void put(std::string* o, T v) { o->append(reinterpret_cast<const char*>(&v), sizeof v); }
template <class T> bool get(const std::string& s, size_t* at, T* v) {
  if (s.size() - *at < sizeof *v) return false;
  std::memcpy(v, s.data() + *at, sizeof *v);
  *at += sizeof *v;
  return true;
}
}  // namespace

std::string encodeHeadingScan(const HeadingScan& scan) {
  std::string o = "EPH1";
  put(&o, uint32_t(scan.lines.size()));
  for (const Line& l : scan.lines) {
    put(&o, int32_t(l.page));
    put(&o, l.size), put(&o, l.top), put(&o, l.baseline);
    put(&o, uint16_t(l.text.size()));
    o.append(reinterpret_cast<const char*>(l.text.data()), l.text.size() * 2);
  }
  put(&o, uint32_t(scan.hist.size()));
  for (const auto& [k, n] : scan.hist) put(&o, int64_t(k)), put(&o, int64_t(n));
  put(&o, int64_t(scan.chars));
  return o;
}

bool decodeHeadingScan(const std::string& s, HeadingScan* out) {
  *out = HeadingScan();
  if (s.compare(0, 4, "EPH1") != 0) return false;
  size_t at = 4;
  uint32_t n = 0;
  if (!get(s, &at, &n) || n > s.size() / 18) return false;
  out->lines.resize(n);
  for (Line& l : out->lines) {
    int32_t page;
    uint16_t len;
    if (!get(s, &at, &page) || !get(s, &at, &l.size) || !get(s, &at, &l.top) || !get(s, &at, &l.baseline) ||
        !get(s, &at, &len) || s.size() - at < size_t(len) * 2)
      return false;
    l.page = page;
    l.text.resize(len);
    std::memcpy(l.text.data(), s.data() + at, size_t(len) * 2);
    at += size_t(len) * 2;
  }
  if (!get(s, &at, &n) || n > s.size() / 16) return false;
  for (uint32_t i = 0; i < n; ++i) {
    int64_t k, c;
    if (!get(s, &at, &k) || !get(s, &at, &c)) return false;
    out->hist[k] = c;
  }
  int64_t chars;
  if (!get(s, &at, &chars) || at != s.size()) return false;
  out->chars = chars;
  return true;
}

std::vector<OutlineItem> finishHeadings(const HeadingScan& scan, int maxLevels, float ratio) {
  if (scan.chars == 0) return {};
  const float body = medianSize(scan.hist, scan.chars);
  const std::vector<Line>& lines = scan.lines;

  struct Heading {
    int page;
    float size, top, bottom;
    std::u16string text;
  };
  std::vector<Heading> heads;
  for (const Line& ln : lines) {
    const float s = ln.size;
    const std::u16string& t = ln.text;
    if (s < ratio * body) continue;
    // Merge with the previous heading line when it continues it (same size, next line).
    if (!heads.empty()) {
      Heading& h = heads.back();
      if (h.page == ln.page && std::fabs(h.size - s) < 0.6f && h.bottom - ln.baseline < 1.8f * s &&
          h.bottom > ln.baseline && h.text.size() + t.size() < 160) {
        bool cjk = isCjk(h.text.back()) || isCjk(t.front());
        if (!cjk) h.text.push_back(u' ');
        h.text += t;
        h.bottom = ln.baseline;
        continue;
      }
    }
    heads.push_back({ln.page, roundHalf(s), ln.top, ln.baseline, t});
  }
  if (heads.empty()) return {};
  std::set<float, std::greater<float>> sizes;
  for (const auto& h : heads) sizes.insert(h.size);
  std::vector<float> order(sizes.begin(), sizes.end());
  auto levelOf = [&](float s) {
    int i = int(std::find(order.begin(), order.end(), s) - order.begin());
    return std::min(i, std::max(0, maxLevels - 1));
  };
  std::vector<OutlineItem> roots;
  std::vector<std::pair<int, OutlineItem*>> stack;  // level, item
  for (const auto& h : heads) {
    int lvl = levelOf(h.size);
    OutlineItem item;
    item.title = utf16ToUtf8(h.text);
    item.page = h.page;
    item.top = h.top + 2;
    while (!stack.empty() && stack.back().first >= lvl) stack.pop_back();
    std::vector<OutlineItem>* list = stack.empty() ? &roots : &stack.back().second->children;
    list->push_back(item);
    stack.push_back({lvl, &list->back()});
  }
  return roots;
}

bool parsePageLabelSpec(const std::string& spec, std::vector<PageLabelRange>* out) {
  out->clear();
  std::string s = spec;
  for (char& c : s)
    if (c == ';') c = ',';
  std::stringstream ss(s);
  std::string part;
  while (std::getline(ss, part, ',')) {
    if (part.empty()) continue;
    std::vector<std::string> f;
    std::stringstream ps(part);
    std::string x;
    while (std::getline(ps, x, ':')) f.push_back(x);
    if (f.empty()) return false;
    PageLabelRange r;
    try {
      r.startPage = std::stoi(f[0]) - 1;
      if (f.size() > 1) {
        const std::string& st = f[1];
        if (st.empty() || st == "-" || st == "0" || st == "none")
          r.style = 0;
        else if (st.size() == 1 && std::strchr("DRrAa", st[0]))
          r.style = st[0];
        else
          return false;
      }
      if (f.size() > 2) r.prefix = f[2];
      if (f.size() > 3) r.firstNumber = std::stoi(f[3]);
    } catch (...) {
      return false;
    }
    if (r.startPage < 0 || r.firstNumber < 1) return false;
    out->push_back(r);
  }
  return !out->empty();
}

#ifdef EASYPDF_WITH_QPDF
// =================================================================== qpdf part
namespace {
using QOH = QPDFObjectHandle;

void openQ(QPDF& q, const Bytes& in, const std::string& pw) {
  q.setSuppressWarnings(true);
  q.processMemoryFile("document", reinterpret_cast<const char*>(in.data()), in.size(),
                      pw.empty() ? nullptr : pw.c_str());
}

void writeQ(QPDF& q, Bytes* out) {
  QPDFWriter w(q);
  w.setOutputMemory();
  w.write();
  auto buf = w.getBufferSharedPointer();
  out->assign(buf->getBuffer(), buf->getBuffer() + buf->getSize());
}

bool guarded(std::string* error, const std::function<bool()>& f) {
  try {
    return f();
  } catch (std::exception& e) {
    if (error) *error = std::string("qpdf: ") + e.what();
    return false;
  }
}

std::string pdfDateNow() {
  std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[32];
  std::strftime(buf, sizeof buf, "D:%Y%m%d%H%M%SZ", &tm);
  return buf;
}

std::string pageContents(QPDFPageObjectHelper& ph) {
  std::string s;
  Pl_String pl("contents", nullptr, s);
  ph.pipeContents(&pl);
  return s;
}

// ---- matrices (PDF row-vector convention)
struct M {
  double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
};
M mul(const M& A, const M& B) {  // A then B
  return {A.a * B.a + A.b * B.c, A.a * B.b + A.b * B.d, A.c * B.a + A.d * B.c,
          A.c * B.b + A.d * B.d, A.e * B.a + A.f * B.c + B.e, A.e * B.b + A.f * B.d + B.f};
}
double scaleOf(const M& m) { return std::sqrt(std::fabs(m.a * m.d - m.b * m.c)); }

double num(const QPDFTokenizer::Token& t) {
  try {
    return std::stod(t.getValue());
  } catch (...) {
    return 0;
  }
}

bool isPathConstruction(const std::string& op) {
  return op == "m" || op == "l" || op == "c" || op == "v" || op == "y" || op == "h" || op == "re";
}
bool isPathPaint(const std::string& op) {
  return op == "S" || op == "s" || op == "f" || op == "F" || op == "f*" || op == "B" ||
         op == "B*" || op == "b" || op == "b*" || op == "n";
}

// A rewritten content stream token-by-token. `onOp` receives the operator and its raw operand
// tokens and appends whatever should be written (possibly nothing).
struct ContentWriter {
  std::string out;
  void raw(const std::string& s) { out += s; }
  void op(const std::vector<std::string>& operands, const std::string& o) {
    for (const auto& x : operands) {
      out += x;
      out += ' ';
    }
    out += o;
    out += '\n';
  }
};

// Walk a content stream: calls handler(operator, operandTokens, operandRaw) for each operator.
// Inline images are passed as operator "BI" with the complete raw "BI ... ID data EI" in raw[0].
void walkContent(const std::string& content,
                 const std::function<void(const std::string& op,
                                          const std::vector<QPDFTokenizer::Token>& operands,
                                          const std::vector<std::string>& raw)>& handler) {
  auto is = std::make_shared<BufferInputSource>("content", content);
  QPDFTokenizer tok;
  tok.allowEOF();
  std::vector<QPDFTokenizer::Token> operands;
  std::vector<std::string> raw;
  while (true) {
    QPDFTokenizer::Token t = tok.readToken(is, "content", true);
    auto type = t.getType();
    if (type == QPDFTokenizer::tt_eof) break;
    if (type == QPDFTokenizer::tt_bad) continue;
    if (type == QPDFTokenizer::tt_word) {
      std::string w = t.getValue();
      if (w == "BI") {
        // Collect the inline image: dictionary tokens up to ID, then the data.
        std::string img = "BI";
        while (true) {
          QPDFTokenizer::Token k = tok.readToken(is, "content", true);
          if (k.getType() == QPDFTokenizer::tt_eof) break;
          if (k.getType() == QPDFTokenizer::tt_word && k.getValue() == "ID") {
            img += " ID";
            tok.expectInlineImage(is);
            QPDFTokenizer::Token data = tok.readToken(is, "content", true);
            img += data.getRawValue();
            std::string rv = data.getRawValue();
            if (rv.size() < 2 || rv.compare(rv.size() - 2, 2, "EI") != 0) {
              QPDFTokenizer::Token ei = tok.readToken(is, "content", true);
              img += ' ';
              img += ei.getRawValue();
            }
            break;
          }
          img += ' ';
          img += k.getRawValue();
        }
        handler("BI", {}, {img});
        operands.clear();
        raw.clear();
        continue;
      }
      handler(w, operands, raw);
      operands.clear();
      raw.clear();
      continue;
    }
    operands.push_back(t);
    raw.push_back(t.getRawValue());
  }
}

QOH xobjectFor(QPDFPageObjectHelper& ph, const std::string& name) {
  QOH res = ph.getAttribute("/Resources", false);
  if (!res.isDictionary()) return QOH::newNull();
  QOH xo = res.getKey("/XObject");
  if (!xo.isDictionary()) return QOH::newNull();
  return xo.getKey(name);
}

std::string streamString(QOH s) {
  auto buf = s.getStreamData(qpdf_dl_generalized);
  return std::string(reinterpret_cast<const char*>(buf->getBuffer()), buf->getSize());
}

bool isShowText(const std::string& op) {
  return op == "Tj" || op == "TJ" || op == "'" || op == "\"";
}

// Does a form XObject show text? Cached per run: a form is often drawn on every page.
using TextCache = std::map<QPDFObjGen, bool>;
bool streamHasText(QOH s, TextCache& cache) {
  if (!s.isStream()) return false;
  auto it = cache.find(s.getObjGen());
  if (it != cache.end()) return it->second;
  bool text = false;
  try {
    std::string d = streamString(s);
    if (d.find("Tj") != std::string::npos || d.find("TJ") != std::string::npos ||
        d.find('\'') != std::string::npos || d.find('"') != std::string::npos)
      walkContent(d, [&](const std::string& op, const std::vector<QPDFTokenizer::Token>&,
                         const std::vector<std::string>&) { text = text || isShowText(op); });
  } catch (...) {
  }
  cache[s.getObjGen()] = text;
  return text;
}

// A BDC whose properties (inline or a /Properties resource) carry an /MCID.
bool hasMcid(const std::vector<QPDFTokenizer::Token>& o, QOH props) {
  for (size_t i = 1; i < o.size(); ++i)
    if (o[i].getType() == QPDFTokenizer::tt_name && o[i].getValue() == "/MCID") return true;
  if (o.size() == 2 && o[1].getType() == QPDFTokenizer::tt_name && props.isDictionary()) {
    QOH p = props.getKey(o[1].getValue());
    return p.isDictionary() && p.hasKey("/MCID");
  }
  return false;
}

QOH resourceDict(QOH res, const char* key) {
  return res.isDictionary() ? res.getKey(key) : QOH::newNull();
}

// ---- autotag
enum class McKind { Text, Figure, FormText };
struct Mc {
  McKind kind = McKind::Text;
  int mcid = 0;
  double size = 0, y = 0, x = 0;
  size_t textLen = 0;
};

struct PageTagger {
  QPDFPageObjectHelper& ph;
  bool retag;
  TextCache* textCache;
  QOH props;  // the page's /Properties resources
  std::vector<Mc> mcs;
  ContentWriter w;

  // graphics/text state
  std::vector<M> ctmStack;
  M ctm, tm, tlm;
  double fontSize = 0, leading = 0;
  bool inText = false;
  // marked content: source sequences (kept?) and whether we are inside an artifact / OC.
  struct Src {
    bool kept;
    bool artifact;
  };
  std::vector<Src> srcStack;
  int artifactDepth = 0;
  bool ourOpen = false;      // our text MC open
  bool pathArtifact = false;  // our /Artifact around a path open
  double curSize = 0, curY = 0;

  int nextMcid() const { return int(mcs.size()); }
  void closeOurs() {
    if (ourOpen) {
      w.raw("EMC\n");
      ourOpen = false;
    }
  }
  void openText(double size, double y, double x) {
    Mc m;
    m.kind = McKind::Text;
    m.mcid = nextMcid();
    m.size = size;
    m.y = y;
    m.x = x;
    mcs.push_back(m);
    w.raw("/P <</MCID " + std::to_string(m.mcid) + ">> BDC\n");
    ourOpen = true;
    curSize = size;
    curY = y;
  }
  void lineMove(double tx, double ty) {
    M t;
    t.e = tx;
    t.f = ty;
    tlm = mul(t, tlm);
    tm = tlm;
  }

  void handle(const std::string& op, const std::vector<QPDFTokenizer::Token>& o,
              const std::vector<std::string>& raw) {
    // Existing marked content
    if (op == "BMC" || op == "BDC") {
      std::string tag = o.empty() ? "" : o.front().getValue();
      bool artifact = tag == "/Artifact";
      bool oc = tag == "/OC";
      // Old MCIDs would nest inside ours and point into a parent tree that no longer exists.
      bool keep = artifact || oc || (!retag && !(op == "BDC" && hasMcid(o, props)));
      closeOurs();
      srcStack.push_back({keep, artifact});
      if (artifact) ++artifactDepth;
      if (keep) w.op(raw, op);
      return;
    }
    if (op == "EMC") {
      closeOurs();
      if (pathArtifact) {  // malformed nesting: end ours first
        w.raw("EMC\n");
        pathArtifact = false;
      }
      if (srcStack.empty()) return;  // unbalanced EMC: drop it
      Src s = srcStack.back();
      srcStack.pop_back();
      if (s.artifact) --artifactDepth;
      if (s.kept) w.op(raw, op);
      return;
    }
    if (op == "q") {
      ctmStack.push_back(ctm);
    } else if (op == "Q") {
      if (!ctmStack.empty()) {
        ctm = ctmStack.back();
        ctmStack.pop_back();
      }
    } else if (op == "cm" && o.size() == 6) {
      M m{num(o[0]), num(o[1]), num(o[2]), num(o[3]), num(o[4]), num(o[5])};
      ctm = mul(m, ctm);
    } else if (op == "BT") {
      inText = true;
      tm = tlm = M();
    } else if (op == "ET") {
      closeOurs();
      inText = false;
    } else if (op == "Tf" && o.size() == 2) {
      fontSize = num(o[1]);
    } else if (op == "TL" && o.size() == 1) {
      leading = num(o[0]);
    } else if (op == "Td" && o.size() == 2) {
      lineMove(num(o[0]), num(o[1]));
    } else if (op == "TD" && o.size() == 2) {
      leading = -num(o[1]);
      lineMove(num(o[0]), num(o[1]));
    } else if (op == "Tm" && o.size() == 6) {
      tm = tlm = M{num(o[0]), num(o[1]), num(o[2]), num(o[3]), num(o[4]), num(o[5])};
    } else if (op == "T*") {
      lineMove(0, -leading);
    }

    if (isShowText(op) && inText && artifactDepth == 0) {
      if (op == "'" || op == "\"") lineMove(0, -leading);
      M full = mul(tm, ctm);
      double size = std::fabs(fontSize) * scaleOf(full);
      double y = full.f, x = full.e;
      bool newLine = std::fabs(y - curY) > 0.3 * std::max(size, 1.0);
      if (!ourOpen || std::fabs(size - curSize) > 0.5 || newLine) {
        closeOurs();
        openText(size, y, x);
      }
      size_t len = 0;
      for (const auto& t : o)
        if (t.getType() == QPDFTokenizer::tt_string) len += t.getValue().size();
      mcs.back().textLen += len;
      w.op(raw, op);  // for ' and " the line move is already applied
      return;
    }

    // Images and form XObjects
    if (op == "Do" && o.size() == 1 && artifactDepth == 0 && !inText) {
      QOH xo = xobjectFor(ph, o[0].getValue());
      std::string sub = xo.isStream() ? xo.getDict().getKey("/Subtype").getName() : "";
      if (sub == "/Image" || sub == "/Form") {
        Mc m;
        m.kind = sub == "/Image" || !streamHasText(xo, *textCache) ? McKind::Figure : McKind::FormText;
        m.mcid = nextMcid();
        M full = ctm;
        m.y = full.f;
        m.x = full.e;
        m.size = 0;
        mcs.push_back(m);
        w.raw(std::string(m.kind == McKind::Figure ? "/Figure" : "/P") + " <</MCID " +
              std::to_string(m.mcid) + ">> BDC\n");
        w.op(raw, op);
        w.raw("EMC\n");
        return;
      }
    }
    if (op == "BI") {
      if (artifactDepth == 0 && !inText) {
        Mc m;
        m.kind = McKind::Figure;
        m.mcid = nextMcid();
        m.y = ctm.f;
        m.x = ctm.e;
        mcs.push_back(m);
        w.raw("/Figure <</MCID " + std::to_string(m.mcid) + ">> BDC\n");
        w.raw(raw[0] + "\nEMC\n");
      } else {
        w.raw(raw[0] + "\n");
      }
      return;
    }
    // Paths and shadings outside text become artifacts so that all content is accounted for.
    if (!inText && artifactDepth == 0) {
      if (isPathConstruction(op) && !pathArtifact) {
        w.raw("/Artifact BMC\n");
        pathArtifact = true;
      }
      if (op == "sh") {
        w.raw("/Artifact BMC\n");
        w.op(raw, op);
        w.raw("EMC\n");
        return;
      }
    }
    w.op(raw, op);
    if (pathArtifact && isPathPaint(op)) {
      w.raw("EMC\n");
      pathArtifact = false;
    }
  }

  void finish() {
    closeOurs();
    if (pathArtifact) w.raw("EMC\n");
    // Close source sequences left open (unbalanced input).
    for (const auto& s : srcStack)
      if (s.kept) w.raw("EMC\n");
  }
};

QOH structElem(QPDF& q, const std::string& type, QOH parent) {
  QOH e = q.makeIndirectObject(QOH::newDictionary());
  e.replaceKey("/Type", QOH::newName("/StructElem"));
  e.replaceKey("/S", QOH::newName("/" + type));
  e.replaceKey("/P", parent);
  return e;
}

void stripStructParents(QPDF& q) {
  for (auto& ph : QPDFPageDocumentHelper(q).getAllPages()) {
    QOH p = ph.getObjectHandle();
    p.removeKey("/StructParents");
    QOH annots = p.getKey("/Annots");
    if (annots.isArray())
      for (int i = 0; i < annots.getArrayNItems(); ++i) {
        QOH a = annots.getArrayItem(i);
        if (a.isDictionary()) a.removeKey("/StructParent");
      }
  }
}

// Remove old MCIDs (and /StructParent(s)) from the form XObjects reachable from the pages: they
// would point into a structure tree that is being replaced. Iterative, each form once.
void stripFormMcids(std::vector<QPDFPageObjectHelper>& pages) {
  std::set<QPDFObjGen> seen;
  std::vector<QOH> todo;
  auto addFrom = [&](QOH res) {
    QOH xo = resourceDict(res, "/XObject");
    if (!xo.isDictionary()) return;
    for (const auto& k : xo.getKeys()) {
      QOH x = xo.getKey(k);
      if (x.isStream() && x.getDict().getKey("/Subtype").isNameAndEquals("/Form") &&
          seen.insert(x.getObjGen()).second && seen.size() < 100000)
        todo.push_back(x);
    }
  };
  for (auto& ph : pages) addFrom(ph.getAttribute("/Resources", false));
  while (!todo.empty()) {
    QOH x = todo.back();
    todo.pop_back();
    QOH d = x.getDict();
    d.removeKey("/StructParents");
    d.removeKey("/StructParent");
    QOH res = d.getKey("/Resources");
    addFrom(res);
    std::string c;
    try {
      c = streamString(x);
    } catch (...) {
      continue;
    }
    if (c.find("BDC") == std::string::npos) continue;
    QOH props = resourceDict(res, "/Properties");
    ContentWriter w;
    std::string kept;  // one flag per open sequence: 1 = written
    bool changed = false;
    walkContent(c, [&](const std::string& op, const std::vector<QPDFTokenizer::Token>& o,
                       const std::vector<std::string>& raw) {
      if (op == "BMC" || op == "BDC") {
        std::string tag = o.empty() ? "" : o[0].getValue();
        bool drop = op == "BDC" && tag != "/Artifact" && tag != "/OC" && hasMcid(o, props);
        kept.push_back(drop ? 0 : 1);
        changed = changed || drop;
        if (!drop) w.op(raw, op);
      } else if (op == "EMC") {
        if (kept.empty()) return;
        if (kept.back()) w.op(raw, op);
        kept.pop_back();
      } else if (op == "BI") {
        w.raw(raw[0] + "\n");
      } else {
        w.op(raw, op);
      }
    });
    if (changed) x.replaceStreamData(w.out, QOH::newNull(), QOH::newNull());
  }
}
}  // namespace

bool autotag(const Bytes& in, const std::string& password, const AutotagOptions& opt, Bytes* out,
             AutotagReport* report, std::string* error) {
  return guarded(error, [&] {
    QPDF q;
    openQ(q, in, password);
    QOH root = q.getRoot();
    if (root.hasKey("/StructTreeRoot") && !opt.retag) {
      if (error) *error = "already tagged";
      return false;
    }
    // A new tree is built: drop every trace of an old (or orphaned) one.
    root.removeKey("/StructTreeRoot");
    stripStructParents(q);
    AutotagReport rep;
    auto pages = QPDFPageDocumentHelper(q).getAllPages();
    stripFormMcids(pages);
    TextCache textCache;
    std::vector<std::vector<Mc>> all;
    for (auto& ph : pages) {
      PageTagger t{ph, opt.retag, &textCache,
                   resourceDict(ph.getAttribute("/Resources", false), "/Properties"), {}, {}};
      walkContent(pageContents(ph), [&](const std::string& op,
                                        const std::vector<QPDFTokenizer::Token>& o,
                                        const std::vector<std::string>& raw) {
        t.handle(op, o, raw);
      });
      t.finish();
      ph.getObjectHandle().replaceKey("/Contents", QOH::newStream(&q, t.w.out));
      all.push_back(std::move(t.mcs));
    }

    // Body size: median of text sizes weighted by length.
    std::vector<std::pair<double, size_t>> sized;
    size_t totalLen = 0;
    for (const auto& pm : all)
      for (const auto& m : pm)
        if (m.kind == McKind::Text && m.textLen > 0) {
          sized.push_back({m.size, m.textLen});
          totalLen += m.textLen;
        }
    std::sort(sized.begin(), sized.end());
    double body = 0;
    size_t acc = 0;
    for (const auto& s : sized) {
      acc += s.second;
      if (acc * 2 >= totalLen) {
        body = s.first;
        break;
      }
    }
    std::set<double, std::greater<double>> headSizes;
    auto isHeading = [&](const Mc& m) {
      return m.kind == McKind::Text && body > 0 && m.size >= opt.headingRatio * body &&
             m.textLen > 0 && m.textLen <= 200;
    };
    for (const auto& pm : all)
      for (const auto& m : pm)
        if (isHeading(m)) headSizes.insert(std::round(m.size * 2) / 2);
    std::vector<double> hs(headSizes.begin(), headSizes.end());
    auto roleOf = [&](const Mc& m) -> std::string {
      if (m.kind == McKind::Figure) return "Figure";
      if (!isHeading(m)) return "P";
      double r = std::round(m.size * 2) / 2;
      int lvl = int(std::find(hs.begin(), hs.end(), r) - hs.begin());
      return "H" + std::to_string(std::min(lvl, 5) + 1);
    };

    QOH treeRoot = q.makeIndirectObject(QOH::newDictionary());
    treeRoot.replaceKey("/Type", QOH::newName("/StructTreeRoot"));
    QOH docElem = structElem(q, "Document", treeRoot);
    if (!opt.lang.empty()) docElem.replaceKey("/Lang", QOH::newUnicodeString(opt.lang));
    QOH kids = QOH::newArray();
    QOH nums = QOH::newArray();

    for (size_t pi = 0; pi < pages.size(); ++pi) {
      QOH pageObj = pages[pi].getObjectHandle();
      const auto& pm = all[pi];
      if (pm.empty()) continue;
      QOH parents = QOH::newArray();
      std::vector<QOH> byMcid(pm.size());
      QOH cur;
      std::string curRole;
      double lastY = 0, lastSize = 0;
      for (const Mc& m : pm) {
        std::string role = roleOf(m);
        bool join = false;
        if (cur.isInitialized() && role == curRole && role != "Figure") {
          double s = std::max(m.size, lastSize);
          double gap = lastY - m.y;  // positive when moving down
          bool sameLine = std::fabs(gap) < 0.3 * std::max(s, 1.0);
          bool nextLine = gap > 0 && gap < 1.7 * std::max(s, 1.0);
          bool sizeOk = std::fabs(m.size - lastSize) < 0.6 || m.kind == McKind::FormText;
          join = (sameLine || nextLine) && sizeOk;
        }
        if (!join) {
          cur = structElem(q, role, docElem);
          cur.replaceKey("/Pg", pageObj);
          cur.replaceKey("/K", QOH::newArray());
          if (role == "Figure") {
            cur.replaceKey("/Alt", QOH::newUnicodeString(opt.figureAlt));
            ++rep.figures;
          } else if (role == "P") {
            ++rep.paragraphs;
          } else {
            ++rep.headings;
          }
          kids.appendItem(cur);
          curRole = role;
        }
        cur.getKey("/K").appendItem(QOH::newInteger(m.mcid));
        byMcid[m.mcid] = cur;
        lastY = m.y;
        lastSize = m.size;
        ++rep.markedContent;
      }
      for (auto& e : byMcid) parents.appendItem(e);
      nums.appendItem(QOH::newInteger(static_cast<long long>(pi)));
      nums.appendItem(q.makeIndirectObject(parents));
      pageObj.replaceKey("/StructParents", QOH::newInteger(static_cast<long long>(pi)));
      if (pageObj.hasKey("/Annots")) pageObj.replaceKey("/Tabs", QOH::newName("/S"));
    }
    docElem.replaceKey("/K", kids);
    treeRoot.replaceKey("/K", docElem);
    QOH parentTree = q.makeIndirectObject(QOH::newDictionary());
    parentTree.replaceKey("/Nums", nums);
    treeRoot.replaceKey("/ParentTree", parentTree);
    treeRoot.replaceKey("/ParentTreeNextKey", QOH::newInteger(static_cast<long long>(pages.size())));
    root.replaceKey("/StructTreeRoot", treeRoot);

    QOH mark = QOH::newDictionary();
    mark.replaceKey("/Marked", QOH::newBool(true));
    root.replaceKey("/MarkInfo", mark);
    if (!opt.lang.empty()) root.replaceKey("/Lang", QOH::newUnicodeString(opt.lang));
    QOH vp = root.getKey("/ViewerPreferences");
    if (!vp.isDictionary()) {
      vp = QOH::newDictionary();
      root.replaceKey("/ViewerPreferences", vp);
    }
    vp.replaceKey("/DisplayDocTitle", QOH::newBool(true));
    if (!opt.title.empty()) {
      QOH info = q.getTrailer().getKey("/Info");
      if (!info.isDictionary()) {
        info = q.makeIndirectObject(QOH::newDictionary());
        q.getTrailer().replaceKey("/Info", info);
      }
      QOH t = info.getKey("/Title");
      if (!t.isString() || t.getUTF8Value().empty())
        info.replaceKey("/Title", QOH::newUnicodeString(opt.title));
    }
    rep.pages = int(pages.size());
    writeQ(q, out);
    if (report) *report = rep;
    return true;
  });
}

// ------------------------------------------------------------------ outline
namespace {
QOH outlineDest(QOH page, float top) {
  QOH dest = QOH::newArray();
  dest.appendItem(page);
  if (top >= 0) {
    dest.appendItem(QOH::newName("/XYZ"));
    dest.appendItem(QOH::newNull());
    dest.appendItem(QOH::newReal(top, 2));
    dest.appendItem(QOH::newNull());
  } else {
    dest.appendItem(QOH::newName("/Fit"));
  }
  return dest;
}

// Child `index` of an outline node (null when there is none); *prev gets the child before it.
// False when the list is shorter than `index` (or loops).
bool outlineChild(QOH parent, int index, QOH* child, QOH* prev) {
  std::set<QPDFObjGen> seen;
  QOH p = QOH::newNull(), c = parent.getKey("/First");
  for (int k = 0; k < index; ++k) {
    if (!c.isDictionary() || !seen.insert(c.getObjGen()).second) return false;
    p = c;
    c = c.getKey("/Next");
  }
  *child = c.isDictionary() ? c : QOH::newNull();
  *prev = p;
  return index >= 0;
}

// Add `delta` visible items under `node` and fix the /Count of it and its ancestors: open items
// (Count > 0, or none yet) pass the change up, a closed one (Count < 0) absorbs it.
void outlineAddCount(QOH node, long long delta) {
  std::set<QPDFObjGen> seen;
  for (QOH p = node; p.isDictionary() && seen.insert(p.getObjGen()).second; p = p.getKey("/Parent")) {
    QOH c = p.getKey("/Count");
    long long n = c.isInteger() ? c.getIntValue() : 0;
    const bool closed = n < 0 && p.hasKey("/Parent");
    n = closed ? n - delta : n + delta;
    if (closed ? n < 0 : n > 0)
      p.replaceKey("/Count", QOH::newInteger(n));
    else
      p.removeKey("/Count");
    if (closed) break;
  }
}
}  // namespace

bool editOutline(const Bytes& in, const std::string& password, const OutlineEdit& ed, Bytes* out,
                 std::string* error) {
  return guarded(error, [&] {
    auto fail = [&](const char* m) {
      if (error) *error = m;
      return false;
    };
    if (ed.path.empty()) return fail("empty bookmark path");
    QPDF q;
    openQ(q, in, password);
    QOH root = q.getRoot();
    QOH ol = root.getKey("/Outlines");
    const bool insert = ed.op == OutlineEdit::Op::Insert;
    if (!ol.isDictionary()) {
      if (!insert || ed.path.size() != 1 || ed.path[0] != 0) return fail("no such bookmark");
      ol = q.makeIndirectObject(QOH::newDictionary());
      ol.replaceKey("/Type", QOH::newName("/Outlines"));
      root.replaceKey("/Outlines", ol);
    }
    QOH parent = ol, node, prev;
    for (size_t k = 0; k + 1 < ed.path.size(); ++k) {
      if (!outlineChild(parent, ed.path[k], &node, &prev) || node.isNull()) return fail("no such bookmark");
      parent = node;
    }
    if (!outlineChild(parent, ed.path.back(), &node, &prev) || (!insert && node.isNull()))
      return fail("no such bookmark");
    if (ed.op == OutlineEdit::Op::Rename) {
      node.replaceKey("/Title", QOH::newUnicodeString(ed.title));
    } else if (ed.op == OutlineEdit::Op::Remove) {
      QOH c = node.getKey("/Count");
      long long sub = c.isInteger() && c.getIntValue() > 0 ? c.getIntValue() : 0;
      QOH next = node.getKey("/Next");
      if (!next.isDictionary()) next = QOH::newNull();
      auto link = [](QOH o, const char* key, QOH v) {
        if (v.isNull()) o.removeKey(key); else o.replaceKey(key, v);
      };
      link(prev.isNull() ? parent : prev, prev.isNull() ? "/First" : "/Next", next);
      link(next.isNull() ? parent : next, next.isNull() ? "/Last" : "/Prev", prev);
      outlineAddCount(parent, -(1 + sub));
      if (!ol.getKey("/First").isDictionary()) {
        root.removeKey("/Outlines");
        if (root.getKey("/PageMode").isNameAndEquals("/UseOutlines")) root.removeKey("/PageMode");
      }
    } else {
      auto pages = QPDFPageDocumentHelper(q).getAllPages();
      if (ed.page < 0 || ed.page >= int(pages.size())) return fail("page out of range");
      QOH n = q.makeIndirectObject(QOH::newDictionary());
      n.replaceKey("/Title", QOH::newUnicodeString(ed.title));
      n.replaceKey("/Parent", parent);
      n.replaceKey("/Dest", outlineDest(pages[ed.page].getObjectHandle(), ed.top));
      if (prev.isNull()) {
        parent.replaceKey("/First", n);
      } else {
        prev.replaceKey("/Next", n);
        n.replaceKey("/Prev", prev);
      }
      if (node.isNull()) {
        parent.replaceKey("/Last", n);
      } else {
        node.replaceKey("/Prev", n);
        n.replaceKey("/Next", node);
      }
      outlineAddCount(parent, 1);
    }
    writeQ(q, out);
    return true;
  });
}

bool writeOutline(const Bytes& in, const std::string& password,
                  const std::vector<OutlineItem>& items, Bytes* out, std::string* error) {
  return guarded(error, [&] {
    QPDF q;
    openQ(q, in, password);
    QOH root = q.getRoot();
    root.removeKey("/Outlines");
    auto pages = QPDFPageDocumentHelper(q).getAllPages();
    if (items.empty() || pages.empty()) {
      if (root.getKey("/PageMode").isNameAndEquals("/UseOutlines")) root.removeKey("/PageMode");
      writeQ(q, out);
      return true;
    }
    QOH outlines = q.makeIndirectObject(QOH::newDictionary());
    outlines.replaceKey("/Type", QOH::newName("/Outlines"));
    std::function<int(QOH, const std::vector<OutlineItem>&)> build =
        [&](QOH parent, const std::vector<OutlineItem>& list) -> int {
      int count = 0;
      QOH prev;
      for (const auto& it : list) {
        QOH node = q.makeIndirectObject(QOH::newDictionary());
        node.replaceKey("/Title", QOH::newUnicodeString(it.title));
        node.replaceKey("/Parent", parent);
        if (it.page >= 0)  // page < 0: an item without destination (e.g. a former web link)
          node.replaceKey("/Dest", outlineDest(pages[std::min(it.page, int(pages.size()) - 1)]
                                                   .getObjectHandle(), it.top));
        if (prev.isInitialized()) {
          prev.replaceKey("/Next", node);
          node.replaceKey("/Prev", prev);
        } else {
          parent.replaceKey("/First", node);
        }
        parent.replaceKey("/Last", node);
        int sub = build(node, it.children);
        if (sub > 0) node.replaceKey("/Count", QOH::newInteger(sub));
        count += 1 + sub;
        prev = node;
      }
      return count;
    };
    int total = build(outlines, items);
    outlines.replaceKey("/Count", QOH::newInteger(total));
    root.replaceKey("/Outlines", outlines);
    root.replaceKey("/PageMode", QOH::newName("/UseOutlines"));
    writeQ(q, out);
    return true;
  });
}

// ------------------------------------------------------------------ metadata
namespace {
std::string xmlEscape(const std::string& v) {
  std::string o;
  for (char c : v) {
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

// Set (empty v: remove) one property of an XMP packet, written as an element or an attribute.
// kind: 0 simple text, 'A' language alternative, 'S' ordered list. False when the packet is not
// simple enough to edit safely (other prefix for the namespace, duplicates, no rdf:Description).
bool xmpSet(std::string& x, const std::string& name, const char* ns, char kind,
            const std::string& v, bool addIfMissing = true) {
  const std::string prefix = name.substr(0, name.find(':'));
  const std::string decl = "xmlns:" + prefix + "=";
  const size_t d = x.find(decl), u = d + decl.size() + 1;
  if (d == std::string::npos ? x.find(ns) != std::string::npos
                             : u > x.size() || x.compare(u, std::strlen(ns), ns) != 0)
    return false;  // the namespace uses another prefix, or the prefix another namespace
  std::string val = xmlEscape(v), body = val;
  if (kind == 'A') body = "<rdf:Alt><rdf:li xml:lang=\"x-default\">" + val + "</rdf:li></rdf:Alt>";
  if (kind == 'S') body = "<rdf:Seq><rdf:li>" + val + "</rdf:li></rdf:Seq>";
  auto at = [&](const std::string& what, size_t from) {  // `what` followed by a delimiter
    for (size_t p = x.find(what, from); p != std::string::npos; p = x.find(what, p + 1)) {
      char c = p + what.size() < x.size() ? x[p + what.size()] : 0;
      if (std::strchr(" \t\r\n/>=", c) && c) return p;
    }
    return std::string::npos;
  };
  size_t s = at("<" + name, 0);
  if (s != std::string::npos) {  // element form
    if (at("<" + name, s + 1) != std::string::npos) return false;
    size_t gt = x.find('>', s);
    if (gt == std::string::npos) return false;
    size_t end = gt + 1;
    if (x[gt - 1] != '/') {
      size_t close = x.find("</" + name + ">", gt);
      if (close == std::string::npos) return false;
      end = close + name.size() + 3;
    }
    x.replace(s, end - s, v.empty() ? "" : "<" + name + ">" + body + "</" + name + ">");
    return true;
  }
  size_t a = at(name, 0);
  if (a != std::string::npos && a > 0 && std::isspace(static_cast<unsigned char>(x[a - 1]))) {
    if (kind) return false;  // a structured value cannot be an attribute
    size_t q = a + name.size() + 1;
    if (q >= x.size() || (x[q] != '"' && x[q] != '\'')) return false;
    size_t qe = x.find(x[q], q + 1);
    if (qe == std::string::npos) return false;
    if (v.empty())
      x.erase(a - 1, qe + 2 - a);
    else
      x.replace(q + 1, qe - q - 1, val);
    return true;
  }
  if (v.empty() || !addIfMissing) return true;
  size_t e = x.find("</rdf:Description>");
  if (e == std::string::npos) return false;
  x.insert(e, "<" + name + " xmlns:" + prefix + "=\"" + ns + "\">" + body + "</" + name + ">");
  return true;
}

// Bring an XMP packet in line with new Info values. False: drop the packet instead.
bool updateXmp(std::string& x, const std::map<std::string, std::string>& kv) {
  if (x.find("xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\"") == std::string::npos)
    return false;
  static const char* dc = "http://purl.org/dc/elements/1.1/";
  static const char* pdf = "http://ns.adobe.com/pdf/1.3/";
  static const char* xmp = "http://ns.adobe.com/xap/1.0/";
  struct P {
    const char *key, *name, *ns;
    char kind;
  };
  const P props[] = {{"Title", "dc:title", dc, 'A'},          {"Author", "dc:creator", dc, 'S'},
                     {"Subject", "dc:description", dc, 'A'},  {"Keywords", "pdf:Keywords", pdf, 0},
                     {"Creator", "xmp:CreatorTool", xmp, 0},  {"Producer", "pdf:Producer", pdf, 0}};
  for (const P& p : props) {
    auto it = kv.find(p.key);
    if (it != kv.end() && !xmpSet(x, p.name, p.ns, p.kind, it->second)) return false;
  }
  std::string now = pdfDateNow();  // D:YYYYMMDDHHMMSSZ -> YYYY-MM-DDTHH:MM:SSZ
  now = now.substr(2, 4) + "-" + now.substr(6, 2) + "-" + now.substr(8, 2) + "T" + now.substr(10, 2) +
        ":" + now.substr(12, 2) + ":" + now.substr(14, 2) + "Z";
  return xmpSet(x, "xmp:ModifyDate", xmp, 0, now) &&
         xmpSet(x, "xmp:MetadataDate", xmp, 0, now, false);
}
}  // namespace

bool setMetadata(const Bytes& in, const std::string& password,
                 const std::map<std::string, std::string>& kv, Bytes* out, std::string* error) {
  return guarded(error, [&] {
    QPDF q;
    openQ(q, in, password);
    QOH trailer = q.getTrailer();
    QOH info = trailer.getKey("/Info");
    if (!info.isDictionary()) {
      info = q.makeIndirectObject(QOH::newDictionary());
      trailer.replaceKey("/Info", info);
    }
    for (const auto& [k, v] : kv) {
      std::string key = "/" + k;
      if (v.empty())
        info.removeKey(key);
      else
        info.replaceKey(key, QOH::newUnicodeString(v));
    }
    info.replaceKey("/ModDate", QOH::newString(pdfDateNow()));
    QOH meta = q.getRoot().getKey("/Metadata");
    bool keep = false;
    if (meta.isStream()) {
      try {
        std::string x = streamString(meta);
        keep = updateXmp(x, kv);
        if (keep) meta.replaceStreamData(x, QOH::newNull(), QOH::newNull());
      } catch (...) {
      }
    }
    // A packet we cannot edit would contradict the new values: drop it.
    if (!keep) q.getRoot().removeKey("/Metadata");
    writeQ(q, out);
    return true;
  });
}

// ------------------------------------------------------------------ page labels
bool setPageLabels(const Bytes& in, const std::string& password,
                   const std::vector<PageLabelRange>& ranges, Bytes* out, std::string* error) {
  return guarded(error, [&] {
    QPDF q;
    openQ(q, in, password);
    QOH root = q.getRoot();
    if (ranges.empty()) {
      root.removeKey("/PageLabels");
      writeQ(q, out);
      return true;
    }
    std::vector<PageLabelRange> rs = ranges;
    std::sort(rs.begin(), rs.end(),
              [](const PageLabelRange& a, const PageLabelRange& b) { return a.startPage < b.startPage; });
    const int pages = q.getRoot().getKey("/Pages").getKey("/Count").getIntValueAsInt();
    if (rs.back().startPage < 0 || rs.back().startPage >= pages) {
      if (error) *error = "page label range starts after the last page (" + std::to_string(pages) + ")";
      return false;
    }
    if (rs.front().startPage != 0) rs.insert(rs.begin(), PageLabelRange{});
    QOH nums = QOH::newArray();
    int last = -1;
    for (const auto& r : rs) {
      if (r.startPage == last) continue;
      last = r.startPage;
      QOH d = QOH::newDictionary();
      if (r.style) d.replaceKey("/S", QOH::newName(std::string("/") + r.style));
      if (!r.prefix.empty()) d.replaceKey("/P", QOH::newUnicodeString(r.prefix));
      if (r.firstNumber != 1) d.replaceKey("/St", QOH::newInteger(r.firstNumber));
      nums.appendItem(QOH::newInteger(r.startPage));
      nums.appendItem(d);
    }
    QOH labels = QOH::newDictionary();
    labels.replaceKey("/Nums", nums);
    root.replaceKey("/PageLabels", labels);
    writeQ(q, out);
    return true;
  });
}

// ------------------------------------------------------------------ sanitize
namespace {
int countNameTree(QOH tree, QPDF& q) {
  if (!tree.isDictionary()) return 0;
  int n = 0;
  try {
    QPDFNameTreeObjectHelper h(tree, q);
    for (auto it = h.begin(); it != h.end(); ++it) ++n;
  } catch (...) {
  }
  return n;
}

// Hostile files can nest outlines and fields 100,000 deep or in loops: these walks are
// iterative, visit each object once and stop after a million nodes.
const size_t kMaxNodes = 1000000;
void forEachOutlineItem(QOH outlines, const std::function<void(QOH)>& f) {
  std::set<QPDFObjGen> seen;
  std::vector<QOH> todo{outlines.getKey("/First")};
  while (!todo.empty() && seen.size() < kMaxNodes) {
    QOH it = todo.back();
    todo.pop_back();
    for (; it.isDictionary() && seen.insert(it.getObjGen()).second; it = it.getKey("/Next")) {
      f(it);
      todo.push_back(it.getKey("/First"));
    }
  }
}
void forEachField(QOH acro, const std::function<void(QOH)>& f) {
  std::set<QPDFObjGen> seen;
  std::vector<QOH> todo;
  QOH kids = acro.getKey("/Fields");
  for (size_t n = 0; n < kMaxNodes; ++n) {
    if (kids.isArray())
      for (int i = kids.getArrayNItems(); i-- > 0;) todo.push_back(kids.getArrayItem(i));
    kids = QOH::newNull();
    if (todo.empty()) break;
    QOH x = todo.back();
    todo.pop_back();
    if (!x.isDictionary() || (x.isIndirect() && !seen.insert(x.getObjGen()).second)) continue;
    f(x);
    kids = x.getKey("/Kids");
  }
}
int countOutline(QOH node) {
  int n = 0;
  forEachOutlineItem(node, [&](QOH) { ++n; });
  return n;
}

// Removes JavaScript actions from action chains, splicing their /Next actions in, and the
// script of rendition actions. Shared (indirect) actions are handled once.
struct JsStripper {
  std::map<QPDFObjGen, QOH> memo;  // action -> what replaces it (null: removed)
  int removed = 0;

  QOH strip(QOH a, int depth) {
    if (depth > 200) {  // absurdly long chains are cut
      ++removed;
      return QOH::newNull();
    }
    if (a.isArray()) {
      QOH r = QOH::newArray();
      for (int i = 0; i < a.getArrayNItems(); ++i) {
        QOH x = strip(a.getArrayItem(i), depth + 1);
        if (x.isArray())
          for (int k = 0; k < x.getArrayNItems(); ++k) r.appendItem(x.getArrayItem(k));
        else if (!x.isNull())
          r.appendItem(x);
      }
      int n = r.getArrayNItems();
      return n == 0 ? QOH::newNull() : n == 1 ? r.getArrayItem(0) : r;
    }
    if (!a.isDictionary()) return a;
    const bool ind = a.isIndirect();
    if (ind) {
      auto it = memo.find(a.getObjGen());
      if (it != memo.end()) return it->second;
    }
    QOH next = a.getKey("/Next");
    if (a.getKey("/S").isNameAndEquals("/JavaScript")) {
      ++removed;
      if (ind) memo[a.getObjGen()] = QOH::newNull();
      QOH r = next.isNull() ? next : strip(next, depth + 1);
      if (ind) memo[a.getObjGen()] = r;
      return r;
    }
    if (ind) memo[a.getObjGen()] = a;
    if (a.hasKey("/JS")) {  // rendition action
      a.removeKey("/JS");
      ++removed;
    }
    if (!next.isNull()) {
      QOH r = strip(next, depth + 1);
      if (r.isNull()) a.removeKey("/Next"); else a.replaceKey("/Next", r);
    }
    return a;
  }
  // dict[key] holds one action.
  void field(QOH dict, const std::string& key) {
    QOH a = dict.getKey(key);
    if (!a.isDictionary()) return;  // e.g. an /OpenAction destination array
    QOH r = strip(a, 0);
    if (r.isArray()) {  // a slot takes one action: chain the rest behind the first
      QOH first = r.getArrayItem(0), rest = QOH::newArray(), fn = first.getKey("/Next");
      if (fn.isArray())
        for (int i = 0; i < fn.getArrayNItems(); ++i) rest.appendItem(fn.getArrayItem(i));
      else if (fn.isDictionary())
        rest.appendItem(fn);
      for (int i = 1; i < r.getArrayNItems(); ++i) rest.appendItem(r.getArrayItem(i));
      first.replaceKey("/Next", rest);
      r = first;
    }
    if (r.isNull()) dict.removeKey(key); else dict.replaceKey(key, r);
  }
  void aa(QOH dict) {
    QOH aa = dict.getKey("/AA");
    if (!aa.isDictionary()) return;
    for (const auto& k : aa.getKeys()) field(aa, k);
    if (aa.getKeys().empty()) dict.removeKey("/AA");
  }
  void holder(QOH dict) {
    field(dict, "/A");
    aa(dict);
  }
};

// ---- optional content (layers)
// Glyph widths of a font in thousandths of text space, enough to know how far a dropped
// text-showing operator would have moved the text position.
struct Metrics {
  bool ok = false, cid = false;
  int first = 0;
  std::vector<double> widths;  // simple fonts, from /FirstChar
  double missing = 0, scale = 1, dw = 1000;
  struct Range {
    int lo, hi;
    double w;
  };
  std::vector<Range> ranges;  // CID fonts (/W), sorted
  double width(int code) const {
    if (cid) {
      auto it = std::upper_bound(ranges.begin(), ranges.end(), code,
                                 [](int c, const Range& r) { return c < r.lo; });
      return it != ranges.begin() && (--it)->hi >= code ? it->w : dw;
    }
    size_t i = size_t(code - first);
    return (code >= first && i < widths.size() ? widths[i] : missing) * scale;
  }
};
Metrics loadMetrics(QOH f) {
  Metrics m;
  if (f.getKey("/Subtype").isNameAndEquals("/Type0")) {
    QOH df = f.getKey("/DescendantFonts");
    QOH d = df.isArray() && df.getArrayNItems() > 0 ? df.getArrayItem(0) : QOH::newNull();
    if (!f.getKey("/Encoding").isNameAndEquals("/Identity-H") || !d.isDictionary()) return m;
    m.cid = true;
    if (d.getKey("/DW").isNumber()) m.dw = d.getKey("/DW").getNumericValue();
    QOH w = d.getKey("/W");
    const int n = w.isArray() ? w.getArrayNItems() : 0;
    for (int i = 0; i + 1 < n;) {
      QOH a = w.getArrayItem(i), b = w.getArrayItem(i + 1);
      if (!a.isInteger()) return Metrics();
      int c = a.getIntValueAsInt();
      if (b.isArray()) {
        for (int k = 0; k < b.getArrayNItems(); ++k)
          if (b.getArrayItem(k).isNumber())
            m.ranges.push_back({c + k, c + k, b.getArrayItem(k).getNumericValue()});
        i += 2;
      } else if (i + 2 < n && b.isInteger() && w.getArrayItem(i + 2).isNumber()) {
        m.ranges.push_back({c, b.getIntValueAsInt(), w.getArrayItem(i + 2).getNumericValue()});
        i += 3;
      } else {
        return Metrics();
      }
    }
    std::sort(m.ranges.begin(), m.ranges.end(), [](const Metrics::Range& x, const Metrics::Range& y) {
      return x.lo < y.lo;
    });
    m.ok = true;
    return m;
  }
  QOH w = f.getKey("/Widths");
  if (!w.isArray()) {  // standard 14 font: only Courier's widths are known without tables
    QOH bf = f.getKey("/BaseFont");
    m.ok = bf.isName() && bf.getName().rfind("/Courier", 0) == 0;
    m.missing = 600;
    return m;
  }
  if (f.getKey("/FirstChar").isInteger()) m.first = f.getKey("/FirstChar").getIntValueAsInt();
  for (int i = 0; i < w.getArrayNItems(); ++i)
    m.widths.push_back(w.getArrayItem(i).isNumber() ? w.getArrayItem(i).getNumericValue() : 0);
  QOH fd = f.getKey("/FontDescriptor");
  if (fd.isDictionary() && fd.getKey("/MissingWidth").isNumber())
    m.missing = fd.getKey("/MissingWidth").getNumericValue();
  if (f.getKey("/Subtype").isNameAndEquals("/Type3")) {  // widths are in glyph space
    QOH fm = f.getKey("/FontMatrix");
    if (!fm.isArray() || fm.getArrayNItems() != 6 || !fm.getArrayItem(0).isNumber()) return Metrics();
    m.scale = fm.getArrayItem(0).getNumericValue() * 1000;
  }
  m.ok = true;
  return m;
}

struct TextSt {
  double tc = 0, tw = 0, tfs = 0;
  QOH font;
};

// Removes the content of optional-content groups that are hidden in the default view: marked
// content sequences, XObjects and annotations. Inside a hidden sequence the graphics and text
// state (and clipping) are kept and only painting is dropped; dropped text is replaced by a
// glyph-less TJ that moves the text position the same way.
struct OcCleaner {
  std::set<QPDFObjGen> off;  // OCGs hidden in the default configuration
  int removed = 0;
  int keptUnsafe = 0;  // > 0: something stays hidden only through /OCProperties
  std::set<QPDFObjGen> formsSeen;
  std::vector<std::pair<QOH, QOH>> forms;  // form XObject, resources it inherits
  std::map<QPDFObjGen, Metrics> fontCache;
  Metrics direct;

  bool hidden(QOH oc) {
    if (!oc.isDictionary()) return false;
    if (oc.getKey("/Type").isNameAndEquals("/OCMD") || oc.hasKey("/OCGs") || oc.hasKey("/VE")) {
      if (oc.hasKey("/VE")) {  // visibility expression: left to the viewer
        ++keptUnsafe;
        return false;
      }
      QOH g = oc.getKey("/OCGs");
      std::vector<QOH> list;
      if (g.isDictionary()) list.push_back(g);
      for (int i = 0; g.isArray() && i < g.getArrayNItems(); ++i)
        if (g.getArrayItem(i).isDictionary()) list.push_back(g.getArrayItem(i));
      if (list.empty()) return false;
      size_t offN = 0;
      for (QOH x : list) offN += x.isIndirect() && off.count(x.getObjGen());
      const size_t onN = list.size() - offN;
      QOH p = oc.getKey("/P");
      if (p.isNameAndEquals("/AllOn")) return offN > 0;
      if (p.isNameAndEquals("/AnyOff")) return offN == 0;
      if (p.isNameAndEquals("/AllOff")) return onN > 0;
      return onN == 0;  // /AnyOn
    }
    return oc.isIndirect() && off.count(oc.getObjGen());
  }
  void queueForm(QOH x, QOH res) {
    if (!x.isStream() || !formsSeen.insert(x.getObjGen()).second || formsSeen.size() > 100000) return;
    QOH own = x.getDict().getKey("/Resources");
    forms.push_back({x, own.isDictionary() ? own : res});
  }
  void queueAppearances(QOH annot) {
    QOH ap = annot.getKey("/AP");
    if (!ap.isDictionary()) return;
    for (const char* k : {"/N", "/R", "/D"}) {
      QOH v = ap.getKey(k);
      std::vector<QOH> list;
      if (v.isStream()) list.push_back(v);
      if (v.isDictionary())
        for (const auto& s : v.getKeys()) list.push_back(v.getKey(s));
      for (QOH s : list)
        if (s.isStream()) {
          if (hidden(s.getDict().getKey("/OC"))) ++keptUnsafe;
          queueForm(s, QOH::newNull());
        }
    }
  }
  const Metrics* metrics(QOH f) {
    if (!f.isDictionary()) return nullptr;
    if (!f.isIndirect()) return &(direct = loadMetrics(f));
    auto it = fontCache.find(f.getObjGen());
    if (it == fontCache.end()) it = fontCache.emplace(f.getObjGen(), loadMetrics(f)).first;
    return &it->second;
  }
  // TJ adjustment (thousandths of text space) that moves like showing the strings in `o`.
  bool advance(const TextSt& ts, const std::vector<QPDFTokenizer::Token>& o, double* adj) {
    const Metrics* m = metrics(ts.font);
    if (!m || !m->ok || ts.tfs == 0) return false;
    double t = 0;
    for (const auto& tok : o) {
      auto ty = tok.getType();
      if (ty == QPDFTokenizer::tt_integer || ty == QPDFTokenizer::tt_real) t -= num(tok);
      if (ty != QPDFTokenizer::tt_string) continue;
      const std::string& s = tok.getValue();
      const size_t step = m->cid ? 2 : 1;
      for (size_t i = 0; i + step <= s.size(); i += step) {
        int code = m->cid ? (uint8_t(s[i]) << 8 | uint8_t(s[i + 1])) : uint8_t(s[i]);
        t += m->width(code) + 1000 * (ts.tc + (!m->cid && code == 32 ? ts.tw : 0)) / ts.tfs;
      }
    }
    *adj = -t;
    return true;
  }

  // Returns the cleaned content; *changed is false when nothing was hidden.
  std::string clean(const std::string& content, QOH res, bool* changed) {
    QOH props = resourceDict(res, "/Properties"), xobjs = resourceDict(res, "/XObject"),
        fonts = resourceDict(res, "/Font");
    const int before = removed, keptBefore = keptUnsafe;
    ContentWriter w;
    int hide = 0;        // nesting depth inside a hidden sequence
    std::string opener;  // its BDC, re-used for text that has to stay
    std::string path;    // path built inside a hidden sequence (kept only when it clips)
    bool clip = false;
    struct Pending {
      size_t pos;
      std::string text;
    };
    std::vector<Pending> pending;  // dropped text of unknown width
    TextSt ts;
    std::vector<TextSt> stack;
    walkContent(content, [&](const std::string& op, const std::vector<QPDFTokenizer::Token>& o,
                             const std::vector<std::string>& raw) {
      if (op == "q") {
        stack.push_back(ts);
      } else if (op == "Q" && !stack.empty()) {
        ts = stack.back();
        stack.pop_back();
      } else if (op == "Tf" && o.size() == 2) {
        ts.tfs = num(o[1]);
        ts.font = fonts.isDictionary() ? fonts.getKey(o[0].getValue()) : QOH::newNull();
      } else if (op == "Tc" && o.size() == 1) {
        ts.tc = num(o[0]);
      } else if (op == "Tw" && o.size() == 1) {
        ts.tw = num(o[0]);
      } else if (op == "\"" && o.size() == 3) {
        ts.tw = num(o[0]);
        ts.tc = num(o[1]);
      }
      // A new text position makes the width of dropped text irrelevant.
      if (op == "BT" || op == "ET" || op == "Td" || op == "TD" || op == "Tm" || op == "T*" ||
          op == "'" || op == "\"")
        pending.clear();
      if (op == "BMC" || op == "BDC") {
        if (hide) {
          ++hide;
          return;
        }
        if (op == "BDC" && !o.empty() && o[0].getValue() == "/OC") {
          if (o.size() != 2 || o[1].getType() != QPDFTokenizer::tt_name) {
            ++keptUnsafe;  // inline properties: left to the viewer
          } else if (props.isDictionary() && hidden(props.getKey(o[1].getValue()))) {
            hide = 1;
            opener = raw[0] + " " + raw[1] + " BDC\n";
            path.clear();
            clip = false;
            ++removed;
            return;
          }
        }
        w.op(raw, op);
        return;
      }
      if (op == "EMC") {
        if (hide)
          --hide;
        else
          w.op(raw, op);
        return;
      }
      if (!hide) {
        if (isShowText(op) && !pending.empty()) {  // it needs the dropped text's width: keep it
          for (auto it = pending.rbegin(); it != pending.rend(); ++it) w.out.insert(it->pos, it->text);
          keptUnsafe += int(pending.size());
          pending.clear();
        }
        if (op == "Do" && o.size() == 1 && xobjs.isDictionary()) {
          QOH x = xobjs.getKey(o[0].getValue());
          if (x.isStream()) {
            QOH d = x.getDict();
            if (hidden(d.getKey("/OC"))) {
              ++removed;
              return;
            }
            if (d.getKey("/Subtype").isNameAndEquals("/Form")) queueForm(x, res);
          }
        }
        if (op == "BI") w.raw(raw[0] + "\n"); else w.op(raw, op);
        return;
      }
      // Inside a hidden sequence: keep the state, drop what paints.
      if (isPathConstruction(op) || op == "W" || op == "W*") {
        clip = clip || op[0] == 'W';
        for (const auto& x : raw) path += x + ' ';
        path += op + '\n';
      } else if (isPathPaint(op)) {
        if (clip) w.raw(path + "n\n");
        path.clear();
        clip = false;
      } else if (isShowText(op)) {
        std::vector<QPDFTokenizer::Token> str = o;
        std::string text = opener;
        if (op == "'" || op == "\"") {
          if (op == "\"" && o.size() == 3) w.raw(raw[0] + " Tw " + raw[1] + " Tc\n");
          w.raw("T*\n");
          str.assign(o.end() - std::min<size_t>(o.size(), 1), o.end());
          text += (raw.empty() ? "()" : raw.back()) + " Tj\nEMC\n";
        } else {
          for (const auto& x : raw) text += x + ' ';
          text += op + "\nEMC\n";
        }
        double adj = 0;
        if (!advance(ts, str, &adj)) {
          pending.push_back({w.out.size(), text});
        } else if (adj != 0) {
          char b[40];
          std::snprintf(b, sizeof b, "[%.3f] TJ\n", adj);
          w.raw(b);
        }
      } else if (op != "Do" && op != "sh" && op != "BI" && op != "MP" && op != "DP") {
        w.op(raw, op);  // state: q Q cm gs colours Tf Td Tm BT ET ...
      }
    });
    *changed = removed != before || keptUnsafe != keptBefore;
    return w.out;
  }
  void cleanForms() {
    while (!forms.empty()) {
      auto [x, res] = forms.back();
      forms.pop_back();
      std::string c;
      try {
        c = streamString(x);
      } catch (...) {
        ++keptUnsafe;  // cannot be read, so it cannot be cleaned either
        continue;
      }
      if (c.find("BDC") == std::string::npos && c.find("Do") == std::string::npos) continue;
      bool changed = false;
      std::string n = clean(c, res, &changed);
      if (changed) x.replaceStreamData(n, QOH::newNull(), QOH::newNull());
    }
  }
};
}  // namespace

bool sanitize(const Bytes& in, const std::string& password, const SanitizeOptions& o, Bytes* out,
              SanitizeReport* report, std::string* error) {
  return guarded(error, [&] {
    QPDF q;
    openQ(q, in, password);
    SanitizeReport r;
    QOH root = q.getRoot();
    QOH trailer = q.getTrailer();
    QOH names = root.getKey("/Names");
    auto pages = QPDFPageDocumentHelper(q).getAllPages();

    if (o.metadata) {
      if (trailer.hasKey("/Info")) {
        trailer.removeKey("/Info");
        ++r.metadata;
      }
      if (root.hasKey("/Metadata")) {
        root.removeKey("/Metadata");
        ++r.metadata;
      }
      for (auto& ph : pages)
        if (ph.getObjectHandle().hasKey("/Metadata")) {
          ph.getObjectHandle().removeKey("/Metadata");
          ++r.metadata;
        }
    }
    if (o.attachments && names.isDictionary() && names.hasKey("/EmbeddedFiles")) {
      r.attachments += countNameTree(names.getKey("/EmbeddedFiles"), q);
      names.removeKey("/EmbeddedFiles");
    }
    JsStripper js;
    if (o.javascript) {
      if (names.isDictionary() && names.hasKey("/JavaScript")) {
        r.javascript += std::max(1, countNameTree(names.getKey("/JavaScript"), q));
        names.removeKey("/JavaScript");
      }
      js.field(root, "/OpenAction");
      js.aa(root);
      QOH acro = root.getKey("/AcroForm");
      if (acro.isDictionary()) forEachField(acro, [&](QOH f) { js.holder(f); });
      QOH ol = root.getKey("/Outlines");
      if (ol.isDictionary()) forEachOutlineItem(ol, [&](QOH it) { js.field(it, "/A"); });
    }
    if (o.bookmarks && root.hasKey("/Outlines")) {
      r.bookmarks += std::max(1, countOutline(root.getKey("/Outlines")));
      root.removeKey("/Outlines");
      if (root.getKey("/PageMode").isNameAndEquals("/UseOutlines")) root.removeKey("/PageMode");
    }
    if (o.privateData) {
      if (root.hasKey("/PieceInfo")) {
        root.removeKey("/PieceInfo");
        ++r.privateData;
      }
      for (auto& ph : pages)
        if (ph.getObjectHandle().hasKey("/PieceInfo")) {
          ph.getObjectHandle().removeKey("/PieceInfo");
          ++r.privateData;
        }
    }
    std::unique_ptr<OcCleaner> oc;
    QOH ocp = root.getKey("/OCProperties");
    if (o.hiddenLayers && ocp.isDictionary()) {
      oc = std::make_unique<OcCleaner>();
      QOH d = ocp.getKey("/D"), ocgs = ocp.getKey("/OCGs");
      auto each = [](QOH a, const std::function<void(QPDFObjGen)>& f) {
        for (int i = 0; a.isArray() && i < a.getArrayNItems(); ++i)
          if (a.getArrayItem(i).isIndirect()) f(a.getArrayItem(i).getObjGen());
      };
      if (d.getKey("/BaseState").isNameAndEquals("/OFF"))  // /Unchanged counts as /ON
        each(ocgs, [&](QPDFObjGen g) { oc->off.insert(g); });
      each(d.getKey("/ON"), [&](QPDFObjGen g) { oc->off.erase(g); });
      each(d.getKey("/OFF"), [&](QPDFObjGen g) { oc->off.insert(g); });
      if (d.hasKey("/AS")) ++oc->keptUnsafe;  // print/export states differ from the view
      for (auto& ph : pages) {
        std::string c = pageContents(ph);
        if (c.find("BDC") == std::string::npos && c.find("Do") == std::string::npos) continue;
        bool changed = false;
        std::string n = oc->clean(c, ph.getAttribute("/Resources", false), &changed);
        if (changed) ph.getObjectHandle().replaceKey("/Contents", QOH::newStream(&q, n));
      }
    } else if (o.hiddenLayers && root.hasKey("/OCProperties")) {
      root.removeKey("/OCProperties");
    }
    // Annotations
    for (auto& ph : pages) {
      QOH p = ph.getObjectHandle();
      if (o.javascript) js.aa(p);
      QOH annots = p.getKey("/Annots");
      if (!annots.isArray()) continue;
      QOH kept = QOH::newArray();
      std::set<QPDFObjGen> removedParents;
      std::vector<QOH> list;
      for (int i = 0; i < annots.getArrayNItems(); ++i) list.push_back(annots.getArrayItem(i));
      for (QOH a : list) {
        if (!a.isDictionary()) continue;
        std::string st = a.getKey("/Subtype").isName() ? a.getKey("/Subtype").getName() : "";
        bool drop = false;
        if (o.attachments && st == "/FileAttachment") {
          drop = true;
          ++r.attachments;
        } else if (o.comments && st != "/Link" && st != "/Widget" && st != "/Popup") {
          drop = true;
          ++r.comments;
        } else if (o.formFields && st == "/Widget") {
          drop = true;
          ++r.formFields;
        } else if (oc && oc->hidden(a.getKey("/OC"))) {
          if (st == "/Widget") {
            ++oc->keptUnsafe;  // still a form field: removing only its widget would orphan it
          } else {
            drop = true;
            ++oc->removed;
          }
        }
        if (drop) {
          if (a.isIndirect()) removedParents.insert(a.getObjGen());
          continue;
        }
        if (o.javascript) js.holder(a);
        if (oc) oc->queueAppearances(a);
        kept.appendItem(a);
      }
      // Drop popups whose parent was removed.
      QOH final = QOH::newArray();
      for (int i = 0; i < kept.getArrayNItems(); ++i) {
        QOH a = kept.getArrayItem(i);
        QOH parent = a.getKey("/Parent");
        if (a.getKey("/Subtype").isNameAndEquals("/Popup") && parent.isIndirect() &&
            removedParents.count(parent.getObjGen()))
          continue;
        final.appendItem(a);
      }
      if (final.getArrayNItems() == 0)
        p.removeKey("/Annots");
      else
        p.replaceKey("/Annots", final);
    }
    if (oc) {
      oc->cleanForms();
      r.layers += oc->removed;
      r.keptUnsafe = oc->keptUnsafe;
      if (oc->keptUnsafe == 0) {  // nothing is left that only the layer settings hide
        QOH ocgs = ocp.getKey("/OCGs");
        r.layers += std::max(1, ocgs.isArray() ? ocgs.getArrayNItems() : 0);
        root.removeKey("/OCProperties");
      }
    }
    r.javascript += js.removed;
    if (o.formFields && root.hasKey("/AcroForm")) root.removeKey("/AcroForm");
    writeQ(q, out);
    if (report) *report = r;
    return true;
  });
}

// ------------------------------------------------------------------ form fields
namespace {
std::string fmt(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.2f", v);
  return b;
}
bool isAsciiPrintable(const std::string& s) {
  for (unsigned char c : s)
    if (c < 0x20 || c > 0x7E) return false;
  return true;
}
std::string pdfEscape(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (c == '(' || c == ')' || c == '\\') o += '\\';
    o += c;
  }
  return o;
}
QOH helvetica(QPDF& q) {
  QOH f = QOH::newDictionary();
  f.replaceKey("/Type", QOH::newName("/Font"));
  f.replaceKey("/Subtype", QOH::newName("/Type1"));
  f.replaceKey("/BaseFont", QOH::newName("/Helvetica"));
  f.replaceKey("/Encoding", QOH::newName("/WinAnsiEncoding"));
  return q.makeIndirectObject(f);
}
QOH appearance(QPDF& q, double w, double h, const std::string& content, QOH font) {
  QOH s = QOH::newStream(&q, content);
  QOH d = s.getDict();
  d.replaceKey("/Type", QOH::newName("/XObject"));
  d.replaceKey("/Subtype", QOH::newName("/Form"));
  QOH bbox = QOH::newArray();
  for (double v : {0.0, 0.0, w, h}) bbox.appendItem(QOH::newReal(v, 2));
  d.replaceKey("/BBox", bbox);
  if (font.isInitialized()) {
    QOH fonts = QOH::newDictionary();
    fonts.replaceKey("/Helv", font);
    QOH res = QOH::newDictionary();
    res.replaceKey("/Font", fonts);
    d.replaceKey("/Resources", res);
  }
  return s;
}
}  // namespace

bool addFormField(const Bytes& in, const std::string& password, const FieldSpec& spec, Bytes* out,
                  std::string* error) {
  return guarded(error, [&] {
    if (spec.name.empty()) {
      if (error) *error = "field name is empty";
      return false;
    }
    QPDF q;
    openQ(q, in, password);
    auto pages = QPDFPageDocumentHelper(q).getAllPages();
    if (spec.page < 0 || spec.page >= int(pages.size())) {
      if (error) *error = "page out of range";
      return false;
    }
    QOH root = q.getRoot();
    QOH acro = root.getKey("/AcroForm");
    if (!acro.isDictionary()) {
      acro = q.makeIndirectObject(QOH::newDictionary());
      root.replaceKey("/AcroForm", acro);
    }
    if (!acro.getKey("/Fields").isArray()) acro.replaceKey("/Fields", QOH::newArray());
    // Refuse duplicate top-level names.
    QOH fields = acro.getKey("/Fields");
    for (int i = 0; i < fields.getArrayNItems(); ++i) {
      QOH t = fields.getArrayItem(i).getKey("/T");
      if (t.isString() && t.getUTF8Value() == spec.name) {
        if (error) *error = "a field with this name already exists";
        return false;
      }
    }
    QOH font = helvetica(q);
    QOH dr = acro.getKey("/DR");
    if (!dr.isDictionary()) {
      dr = QOH::newDictionary();
      acro.replaceKey("/DR", dr);
    }
    if (!dr.getKey("/Font").isDictionary()) dr.replaceKey("/Font", QOH::newDictionary());
    if (!dr.getKey("/Font").hasKey("/Helv")) dr.getKey("/Font").replaceKey("/Helv", font);
    if (!acro.hasKey("/DA")) acro.replaceKey("/DA", QOH::newString("/Helv 0 Tf 0 g"));

    RectF r = spec.rect.normalized();
    double w = r.width(), h = r.height();
    QOH f = q.makeIndirectObject(QOH::newDictionary());
    f.replaceKey("/Type", QOH::newName("/Annot"));
    f.replaceKey("/Subtype", QOH::newName("/Widget"));
    f.replaceKey("/T", QOH::newUnicodeString(spec.name));
    QOH rect = QOH::newArray();
    for (double v : {double(r.left), double(r.bottom), double(r.right), double(r.top)})
      rect.appendItem(QOH::newReal(v, 2));
    f.replaceKey("/Rect", rect);
    f.replaceKey("/F", QOH::newInteger(4));
    f.replaceKey("/P", pages[spec.page].getObjectHandle());
    QOH mk = QOH::newDictionary();
    QOH bc = QOH::newArray();
    for (int i = 0; i < 3; ++i) bc.appendItem(QOH::newReal(0.4, 1));
    mk.replaceKey("/BC", bc);
    QOH bg = QOH::newArray();
    bg.appendItem(QOH::newReal(1, 1));
    mk.replaceKey("/BG", bg);
    std::string border = "q 0.4 0.4 0.4 RG 1 w 0.5 0.5 " + fmt(w - 1) + " " + fmt(h - 1) + " re S Q\n";
    if (spec.kind == FieldSpec::Kind::CheckBox) {
      bool on = !spec.value.empty() && spec.value != "Off";
      f.replaceKey("/FT", QOH::newName("/Btn"));
      f.replaceKey("/V", QOH::newName(on ? "/Yes" : "/Off"));
      f.replaceKey("/AS", QOH::newName(on ? "/Yes" : "/Off"));
      mk.replaceKey("/CA", QOH::newString("4"));
      std::string check = "q 0 g 0 G " + fmt(std::max(1.0, std::min(w, h) / 10)) + " w 1 J 1 j " +
                          fmt(w * 0.2) + " " + fmt(h * 0.5) + " m " + fmt(w * 0.42) + " " +
                          fmt(h * 0.22) + " l " + fmt(w * 0.82) + " " + fmt(h * 0.8) + " l S Q\n";
      QOH n = QOH::newDictionary();
      n.replaceKey("/Yes", appearance(q, w, h, border + check, QOH()));
      n.replaceKey("/Off", appearance(q, w, h, border, QOH()));
      QOH ap = QOH::newDictionary();
      ap.replaceKey("/N", n);
      f.replaceKey("/AP", ap);
    } else {
      double fs = spec.fontSize > 0 ? spec.fontSize
                                    : (spec.kind == FieldSpec::Kind::MultiLineText ? 10.0
                                                                                   : std::clamp(h * 0.6, 6.0, 14.0));
      f.replaceKey("/FT", QOH::newName("/Tx"));
      if (spec.kind == FieldSpec::Kind::MultiLineText) f.replaceKey("/Ff", QOH::newInteger(4096));
      std::string da = "/Helv " + fmt(fs) + " Tf 0 g";
      f.replaceKey("/DA", QOH::newString(da));
      if (!spec.value.empty()) f.replaceKey("/V", QOH::newUnicodeString(spec.value));
      std::string content = border + "/Tx BMC\n";
      if (!spec.value.empty() && isAsciiPrintable(spec.value)) {
        double y = spec.kind == FieldSpec::Kind::MultiLineText ? h - 2 - fs : (h - fs * 0.7) / 2;
        content += "q BT " + da + " 2 " + fmt(y) + " Td (" + pdfEscape(spec.value) + ") Tj ET Q\n";
      } else if (!spec.value.empty()) {
        acro.replaceKey("/NeedAppearances", QOH::newBool(true));
      }
      content += "EMC\n";
      QOH ap = QOH::newDictionary();
      ap.replaceKey("/N", appearance(q, w, h, content, font));
      f.replaceKey("/AP", ap);
    }
    f.replaceKey("/MK", mk);
    QOH page = pages[spec.page].getObjectHandle();
    QOH annots = page.getKey("/Annots");
    if (!annots.isArray()) {
      annots = QOH::newArray();
      page.replaceKey("/Annots", annots);
    }
    annots.appendItem(f);
    fields.appendItem(f);
    writeQ(q, out);
    return true;
  });
}

// ------------------------------------------------------------------ invisible text layer
namespace {
// Type0 font over the glyph-less TrueType: CID = UTF-16 code unit (Identity-H), every CID
// drawn with glyph 1 (CIDToGIDMap), widths 500/1000 em, ToUnicode = identity.
QOH glyphlessFont(QPDF& q) {
  const std::string ttf(reinterpret_cast<const char*>(kGlyphlessFont), sizeof kGlyphlessFont);
  QOH file = QOH::newStream(&q, ttf);
  file.getDict().replaceKey("/Length1", QOH::newInteger((long long)ttf.size()));
  QOH desc = QOH::parse(
      "<< /Type /FontDescriptor /FontName /GlyphLessFont /Flags 5 /FontBBox [0 0 500 1000] "
      "/ItalicAngle 0 /Ascent 1000 /Descent -1 /CapHeight 1000 /StemV 80 >>");
  desc.replaceKey("/FontFile2", file);
  std::string map(2u << 16, '\0');
  for (size_t i = 1; i < map.size(); i += 2) map[i] = 1;
  QOH cid = QOH::parse(
      "<< /Type /Font /Subtype /CIDFontType2 /BaseFont /GlyphLessFont "
      "/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> /DW 500 >>");
  cid.replaceKey("/FontDescriptor", q.makeIndirectObject(desc));
  cid.replaceKey("/CIDToGIDMap", QOH::newStream(&q, map));
  QOH toUnicode = QOH::newStream(&q,
      "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
      "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
      "/CMapName /Adobe-Identity-UCS def\n/CMapType 2 def\n"
      "1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n"
      "1 beginbfrange\n<0000> <FFFF> <0000>\nendbfrange\n"
      "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n");
  QOH font = QOH::parse("<< /Type /Font /Subtype /Type0 /BaseFont /GlyphLessFont /Encoding /Identity-H >>");
  QOH kids = QOH::newArray();
  kids.appendItem(q.makeIndirectObject(cid));
  font.replaceKey("/DescendantFonts", kids);
  font.replaceKey("/ToUnicode", toUnicode);
  return q.makeIndirectObject(font);
}

std::string fmt4(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.4f", v);
  return b;
}
}  // namespace

bool addTextLayer(const Bytes& in, const std::string& password, const std::vector<TextLayerPage>& layer,
                  Bytes* out, std::string* error) {
  return guarded(error, [&] {
    QPDF q;
    openQ(q, in, password);
    std::vector<QPDFPageObjectHelper> pages = QPDFPageDocumentHelper(q).getAllPages();
    QOH font;
    static const char kHex[] = "0123456789ABCDEF";
    for (const TextLayerPage& lp : layer) {
      if (lp.page < 0 || lp.page >= (int)pages.size() || lp.words.empty()) continue;
      if (!font.isInitialized()) font = glyphlessFont(q);
      QPDFPageObjectHelper& ph = pages[lp.page];
      QOH res = ph.getAttribute("/Resources", true);
      if (!res.isDictionary()) {
        res = QOH::newDictionary();
        ph.getObjectHandle().replaceKey("/Resources", res);
      }
      QOH fonts = res.getKey("/Font");
      if (!fonts.isDictionary()) {
        fonts = QOH::newDictionary();
        res.replaceKey("/Font", fonts);
      }
      // A free resource name, or one that already holds a glyph-less font (OCR run before).
      std::string name;
      for (int k = 0; name.empty(); ++k) {
        std::string n = "/EpOcr" + (k ? std::to_string(k) : std::string());
        QOH f = fonts.getKey(n);
        if (f.isNull()) {
          fonts.replaceKey(n, font);
          name = n;
        } else if (f.isDictionary() && f.getKey("/BaseFont").isName() &&
                   f.getKey("/BaseFont").getName() == "/GlyphLessFont") {
          name = n;
        }
      }
      std::string body = "BT\n3 Tr\n";
      for (const TextLayerWord& w : lp.words) {
        std::u16string u = utf8ToUtf16(w.text);
        double dx = w.end.x - w.origin.x, dy = w.end.y - w.origin.y;
        double ux = w.top.x - w.origin.x, uy = w.top.y - w.origin.y;
        double len = std::sqrt(dx * dx + dy * dy), size = std::sqrt(ux * ux + uy * uy);
        if (u.empty() || len < 0.01 || size < 0.01) continue;
        std::string hex;
        for (char16_t c : u)
          for (int sh = 12; sh >= 0; sh -= 4) hex += kHex[(c >> sh) & 15];
        if (w.spaceAfter) hex += "0020";
        double tz = 100.0 * len / (u.size() * 0.5 * size);  // glyph advance: 500/1000 em
        body += fmt4(dx / len) + " " + fmt4(dy / len) + " " + fmt4(ux / size) + " " + fmt4(uy / size) +
                " " + fmt(w.origin.x) + " " + fmt(w.origin.y) + " Tm " + name + " " + fmt(size) + " Tf " +
                fmt(tz) + " Tz <" + hex + "> Tj\n";
      }
      body += "ET\n";
      // Wrap the old content in q/Q so a changed graphics state cannot move our text.
      ph.addPageContents(QOH::newStream(&q, "q\n"), true);
      ph.addPageContents(QOH::newStream(&q, "Q\n" + body), false);
    }
    writeQ(q, out);
    return true;
  });
}

#else  // !EASYPDF_WITH_QPDF
namespace {
bool noQpdf(std::string* error) {
  if (error) *error = "built without qpdf support";
  return false;
}
}  // namespace
bool autotag(const Bytes&, const std::string&, const AutotagOptions&, Bytes*, AutotagReport*,
             std::string* e) { return noQpdf(e); }
bool writeOutline(const Bytes&, const std::string&, const std::vector<OutlineItem>&, Bytes*,
                  std::string* e) { return noQpdf(e); }
bool editOutline(const Bytes&, const std::string&, const OutlineEdit&, Bytes*, std::string* e) {
  return noQpdf(e);
}
bool setMetadata(const Bytes&, const std::string&, const std::map<std::string, std::string>&,
                 Bytes*, std::string* e) { return noQpdf(e); }
bool setPageLabels(const Bytes&, const std::string&, const std::vector<PageLabelRange>&, Bytes*,
                   std::string* e) { return noQpdf(e); }
bool sanitize(const Bytes&, const std::string&, const SanitizeOptions&, Bytes*, SanitizeReport*,
              std::string* e) { return noQpdf(e); }
bool addFormField(const Bytes&, const std::string&, const FieldSpec&, Bytes*, std::string* e) {
  return noQpdf(e);
}
bool addTextLayer(const Bytes&, const std::string&, const std::vector<TextLayerPage>&, Bytes*,
                  std::string* e) {
  return noQpdf(e);
}
#endif

}  // namespace easypdf
