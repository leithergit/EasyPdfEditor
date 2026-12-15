// Unit tests for the EasyPdf Editor core library. Self-contained: all input
// documents are generated on the fly.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "easypdf/document.h"

using namespace easypdf;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                              \
  do {                                                                           \
    ++g_checks;                                                                  \
    if (!(cond)) {                                                               \
      ++g_failures;                                                              \
      std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << ": " #cond "\n"; \
    }                                                                            \
  } while (0)

static std::vector<std::pair<std::string, std::function<void()>>>& registry() {
  static std::vector<std::pair<std::string, std::function<void()>>> r;
  return r;
}
struct Reg {
  Reg(const char* n, std::function<void()> f) { registry().emplace_back(n, std::move(f)); }
};
#define TEST(name)                         \
  static void name();                      \
  static Reg reg_##name(#name, name);      \
  static void name()

// --------------------------------------------------------------- fixtures
static std::unique_ptr<Document> makeTextDoc(int pages = 3) {
  auto d = Document::createNew();
  for (int i = 0; i < pages; ++i) {
    d->insertBlankPage(i, 612, 792);
    d->addText(i, {72, 700}, "Hello World page " + std::to_string(i + 1), 24, {0, 0, 0, 255});
    d->addText(i, {72, 650}, "The quick brown fox jumps over the lazy dog", 14, {0, 0, 0, 255});
  }
  return Document::openMemory(d->saveToMemory());
}

static std::string buildPdf(const std::vector<std::string>& objs) {
  std::string out = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
  std::vector<size_t> offs;
  for (size_t i = 0; i < objs.size(); ++i) {
    offs.push_back(out.size());
    out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
  }
  size_t xref = out.size();
  out += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
  for (size_t o : offs) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%010zu 00000 n \n", o);
    out += buf;
  }
  out += "trailer\n<< /Size " + std::to_string(objs.size() + 1) +
         " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
  return out;
}

static std::string stream(const std::string& dict, const std::string& data) {
  return "<< " + dict + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data +
         "\nendstream";
}

static std::unique_ptr<Document> makeFormDoc() {
  std::string pdf = buildPdf({
      "<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [4 0 R 5 0 R] /DA (/Helv 0 Tf 0 g) "
      "/DR << /Font << /Helv 6 0 R >> >> >> >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Annots [4 0 R 5 0 R] >>",
      "<< /Type /Annot /Subtype /Widget /FT /Tx /T (name) /Rect [100 700 300 720] /P 3 0 R "
      "/DA (/Helv 12 Tf 0 g) /F 4 /MK << /BC [0 0 0] >> >>",
      "<< /Type /Annot /Subtype /Widget /FT /Btn /T (agree) /Rect [100 650 115 665] /P 3 0 R "
      "/F 4 /AS /Off /V /Off /MK << /CA (4) >> /AP << /N << /Yes 7 0 R /Off 8 0 R >> >> >>",
      "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>",
      stream("/Type /XObject /Subtype /Form /BBox [0 0 15 15]", "0 0 1 rg 2 2 11 11 re f"),
      stream("/Type /XObject /Subtype /Form /BBox [0 0 15 15]", ""),
  });
  std::vector<uint8_t> bytes(pdf.begin(), pdf.end());
  return Document::openMemory(bytes);
}

static void pixelAt(const Image& img, int x, int y, int* r, int* g, int* b) {
  const uint8_t* p = img.pixels.data() + static_cast<size_t>(y) * img.stride + x * 4;
  *b = p[0];
  *g = p[1];
  *r = p[2];
}

static int darkPixels(const Image& img) {
  int n = 0;
  for (int y = 0; y < img.height; ++y)
    for (int x = 0; x < img.width; ++x) {
      int r, g, b;
      pixelAt(img, x, y, &r, &g, &b);
      if (r + g + b < 200) ++n;
    }
  return n;
}

static std::unique_ptr<Document> roundTrip(Document& d) {
  return Document::openMemory(d.saveToMemory());
}

// --------------------------------------------------------------- tests
TEST(utf_and_ranges) {
  std::string s = "Hello 你好 😀";
  CHECK(utf16ToUtf8(utf8ToUtf16(s)) == s);
  std::vector<int> v;
  CHECK(parsePageRange("1-3,5", 10, &v) && v == std::vector<int>({0, 1, 2, 4}));
  CHECK(parsePageRange("8-", 10, &v) && v == std::vector<int>({7, 8, 9}));
  CHECK(parsePageRange("all", 2, &v) && v.size() == 2);
  CHECK(!parsePageRange("0", 10, &v));
  CHECK(!parsePageRange("3-1", 10, &v));
  CHECK(!parsePageRange("11", 10, &v));
}

TEST(create_save_open_text) {
  auto d = makeTextDoc(3);
  CHECK(d);
  CHECK(d->pageCount() == 3);
  CHECK(std::abs(d->pageSize(0).width - 612) < 0.5);
  CHECK(d->pageText(1).find("Hello World page 2") != std::string::npos);
  CHECK(d->save("t_text.pdf"));
  auto d2 = Document::open("t_text.pdf");
  CHECK(d2 && d2->pageCount() == 3);
  std::string err;
  CHECK(!Document::open("does-not-exist.pdf", {}, &err));
  CHECK(!err.empty());
}

TEST(render) {
  auto d = makeTextDoc(1);
  Image img = d->renderPage(0, 1.0f);
  CHECK(img.width == 612 && img.height == 792);
  CHECK(darkPixels(img) > 300);
  Image th = d->renderThumbnail(0, 128);
  CHECK(th.height == 128);
  CHECK(img.savePng("t_render.png"));
}

TEST(search_and_select) {
  auto d = makeTextDoc(3);
  auto hits = d->search("quick");
  CHECK(hits.size() == 3);
  CHECK(!hits.empty() && !hits[0].rects.empty());
  CHECK(d->search("QUICK", true).empty());
  CHECK(d->search("QUICK", false).size() == 3);
  // Hit-test a character inside the first hit rect.
  if (!hits.empty() && !hits[0].rects.empty()) {
    RectF r = hits[0].rects[0];
    int ci = d->charIndexAt(0, {(r.left + r.right) / 2, (r.top + r.bottom) / 2});
    CHECK(ci >= hits[0].charIndex && ci < hits[0].charIndex + hits[0].charCount);
  }
  // Device <-> page round trip.
  float dx, dy;
  d->pageToDevice(0, 2.0f, {100, 700}, &dx, &dy);
  CHECK(std::abs(dx - 200) < 1 && std::abs(dy - 184) < 1);
  PointF p = d->deviceToPage(0, 2.0f, dx, dy);
  CHECK(std::abs(p.x - 100) < 1 && std::abs(p.y - 700) < 1);
}

TEST(page_operations) {
  auto d = makeTextDoc(3);
  CHECK(d->rotatePage(0, 1));
  CHECK(d->pageRotation(0) == 1);
  CHECK(std::abs(d->pageSize(0).width - 792) < 0.5);
  CHECK(d->insertBlankPage(1));
  CHECK(d->pageCount() == 4);
  CHECK(d->deletePages({1}));
  CHECK(d->pageCount() == 3);
  // Move page 3 to the front.
  CHECK(d->movePages({2}, 0));
  CHECK(d->pageText(0).find("page 3") != std::string::npos);
  auto r = roundTrip(*d);
  CHECK(r->pageCount() == 3);
  CHECK(r->pageRotation(1) == 1);
  CHECK(r->pageText(0).find("page 3") != std::string::npos);
}

TEST(merge_and_extract) {
  auto a = makeTextDoc(2);
  auto b = makeTextDoc(3);
  CHECK(a->importPages(*b, {}, -1));
  CHECK(a->pageCount() == 5);
  CHECK(a->importPages(*b, {0}, 0));
  CHECK(a->pageCount() == 6);
  auto e = a->extractPages({1, 2});
  CHECK(e && e->pageCount() == 2);
  auto r = roundTrip(*e);
  CHECK(r->pageText(1).find("page 2") != std::string::npos);
  auto n = b->nUp(842, 595, 2, 1);
  CHECK(n && n->pageCount() == 2);
}

TEST(annotations) {
  auto d = makeTextDoc(1);
  auto hits = d->search("quick");
  CHECK(!hits.empty());
  CHECK(d->addMarkup(0, AnnotType::Highlight, hits[0].rects, {255, 230, 0, 255}, "note"));
  CHECK(d->addMarkup(0, AnnotType::Underline, d->search("lazy")[0].rects, {255, 0, 0, 255}));
  CHECK(d->addMarkup(0, AnnotType::StrikeOut, d->search("fox")[0].rects, {255, 0, 0, 255}));
  CHECK(d->addInk(0, {{{100, 300}, {150, 350}, {200, 300}}}, {0, 0, 255, 255}, 3));
  CHECK(d->addShape(0, AnnotType::Square, {300, 500, 400, 400}, {255, 0, 0, 255}, 2));
  CHECK(d->addShape(0, AnnotType::Circle, {420, 500, 520, 400}, {0, 128, 0, 255}, 2));
  CHECK(d->addNote(0, {500, 700}, "Sticky 便签", {255, 220, 0, 255}, "Lee"));
  CHECK(!d->addMarkup(0, AnnotType::Ink, hits[0].rects, {}));
  auto r = roundTrip(*d);
  auto list = r->annotations(0);
  CHECK(list.size() == 7);
  int hl = 0, ink = 0, sq = 0, ci = 0, tx = 0;
  for (auto& a : list) {
    hl += a.type == AnnotType::Highlight;
    ink += a.type == AnnotType::Ink;
    sq += a.type == AnnotType::Square;
    ci += a.type == AnnotType::Circle;
    tx += a.type == AnnotType::Text;
    if (a.type == AnnotType::Text) CHECK(a.contents == "Sticky 便签" && a.author == "Lee");
  }
  CHECK(hl == 1 && ink == 1 && sq == 1 && ci == 1 && tx == 1);
  // The highlight must be visible when rendered: look for yellow inside the hit rect.
  Image img = r->renderPage(0, 1.0f);
  RectF h = hits[0].rects[0];
  float x0, y0, x1, y1;
  r->pageToDevice(0, 1.0f, {h.left, h.top}, &x0, &y0);
  r->pageToDevice(0, 1.0f, {h.right, h.bottom}, &x1, &y1);
  int R, G, B, yellow = 0;
  for (int y = static_cast<int>(y0); y < static_cast<int>(y1); ++y)
    for (int x = static_cast<int>(x0); x < static_cast<int>(x1); ++x) {
      pixelAt(img, x, y, &R, &G, &B);
      yellow += R > 200 && G > 180 && B < 120;
    }
  CHECK(yellow > 50);
  float dx, dy;
  // Square border pixel is red.
  r->pageToDevice(0, 1.0f, {350, 500}, &dx, &dy);
  bool red = false;
  for (int k = -3; k <= 3; ++k) {
    pixelAt(img, static_cast<int>(dx), static_cast<int>(dy) + k, &R, &G, &B);
    red |= R > 180 && G < 80 && B < 80;
  }
  CHECK(red);
  // Hit testing and removal.
  int idx = r->annotationAt(0, {350, 450});
  CHECK(idx >= 0);
  CHECK(r->removeAnnotation(0, idx));
  CHECK(roundTrip(*r)->annotations(0).size() == 6);
  CHECK(r->setAnnotationContents(0, 0, "changed"));
}

TEST(content_text_image) {
  auto d = makeTextDoc(1);
  int before = d->pageObjectCount(0);
  CHECK(d->addText(0, {72, 400}, "Inserted text", 18, {0, 0, 200, 255}));
  CHECK(d->pageObjectCount(0) == before + 1);
  std::string err;
  CHECK(!d->addText(0, {72, 380}, "中文", 18, {0, 0, 0, 255}, {}, 0, &err));
  CHECK(!err.empty());
  Image red;
  red.width = red.height = 40;
  red.stride = 160;
  red.pixels.assign(160 * 40, 0);
  for (size_t i = 0; i < red.pixels.size(); i += 4) {
    red.pixels[i + 2] = 255;
    red.pixels[i + 3] = 255;
  }
  CHECK(d->addImage(0, {300, 300, 400, 200}, red));
  CHECK(d->addRect(0, {450, 300, 550, 200}, {0, 200, 0, 255}));
  auto r = roundTrip(*d);
  CHECK(r->pageText(0).find("Inserted text") != std::string::npos);
  Image img = r->renderPage(0, 1.0f);
  int R, G, B;
  pixelAt(img, 350, 792 - 250, &R, &G, &B);
  CHECK(R > 240 && G < 20 && B < 20);
  pixelAt(img, 500, 792 - 250, &R, &G, &B);
  CHECK(G > 180 && R < 20);
}

TEST(cjk_text_with_font) {
  const char* candidates[] = {"/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
                              "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
                              "C:/Windows/Fonts/simhei.ttf"};
  std::string font;
  for (auto c : candidates)
    if (std::ifstream(c).good()) {
      font = c;
      break;
    }
  if (font.empty()) {
    std::cout << "  (skipped: no CJK .ttf font found)\n";
    return;
  }
  auto d = makeTextDoc(1);
  std::string err;
  CHECK(d->addText(0, {72, 500}, "你好，世界 EasyPdf", 20, {0, 0, 0, 255}, font, 0, &err));
  auto r = roundTrip(*d);
  CHECK(r->pageText(0).find("你好") != std::string::npos);
  // The font must have been subset: whole CJK fonts are several MB.
  CHECK(r->saveToMemory().size() < 200 * 1024);
}

TEST(watermark_and_page_numbers) {
  auto d = makeTextDoc(3);
  d->rotatePage(2, 1);
  CHECK(d->addWatermark("CONFIDENTIAL", 60, {255, 0, 0, 64}, 45));
  CHECK(d->addPageNumbers("Page {n} of {N}", 10));
  auto r = roundTrip(*d);
  for (int i = 0; i < 3; ++i) {
    std::string t = r->pageText(i);
    CHECK(t.find("CONFIDENTIAL") != std::string::npos);
    CHECK(t.find("Page " + std::to_string(i + 1) + " of 3") != std::string::npos);
  }
  // On the rotated page the number must be near the displayed bottom edge.
  auto hits = r->search("Page 3 of 3");
  CHECK(hits.size() == 1);
  if (!hits.empty()) {
    float dx, dy;
    RectF h = hits[0].rects[0];
    r->pageToDevice(2, 1.0f, {h.left, h.bottom}, &dx, &dy);
    SizeF s = r->pageSize(2);
    CHECK(dy > s.height - 60);
  }
}

TEST(images_to_pdf) {
  Image img;
  img.width = 200;
  img.height = 100;
  img.stride = 800;
  img.pixels.assign(800 * 100, 255);
  for (int y = 0; y < 100; ++y)
    for (int x = 0; x < 100; ++x) img.pixels[y * 800 + x * 4 + 0] = 0;  // yellow left half
  CHECK(img.savePng("t_img.png"));
  auto d = Document::createNew();
  CHECK(d->appendImagePage("t_img.png", false));
  CHECK(d->appendImagePage("t_img.png", true));
  CHECK(d->pageCount() == 2);
  CHECK(std::abs(d->pageSize(0).width - 150) < 0.5);
  CHECK(std::abs(d->pageSize(1).width - 842) < 0.5);  // landscape A4
  auto r = roundTrip(*d);
  Image out = r->renderPage(0, 1.0f);
  int R, G, B;
  pixelAt(out, 20, 20, &R, &G, &B);
  CHECK(R > 240 && G > 240 && B < 20);
}

TEST(forms) {
  auto d = makeFormDoc();
  CHECK(d);
  if (!d) return;
  CHECK(d->hasForm());
  auto f = d->formFields();
  CHECK(f.size() == 2);
  CHECK(d->setFormFieldValue("name", "Lee 李"));
  CHECK(d->setFormFieldValue("agree", "on"));
  CHECK(!d->setFormFieldValue("missing", "x"));
  auto r = roundTrip(*d);
  bool nameOk = false, agreeOk = false;
  for (auto& x : r->formFields()) {
    if (x.name == "name") nameOk = x.value == "Lee 李";
    if (x.name == "agree") agreeOk = x.value == "on";
  }
  CHECK(nameOk);
  CHECK(agreeOk);
  // Interactive typing through the form handler.
  auto i = makeFormDoc();
  CHECK(i->formHasFieldAt(0, {200, 710}));
  CHECK(!i->formHasFieldAt(0, {500, 100}));
  i->formMouseDown(0, {200, 710});
  i->formMouseUp(0, {200, 710});
  for (char c : std::string("Typed")) i->formChar(0, static_cast<uint32_t>(c));
  i->formKillFocus();
  auto ri = roundTrip(*i);
  bool typed = false;
  for (auto& x : ri->formFields())
    if (x.name == "name") typed = x.value == "Typed";
  CHECK(typed);
}

TEST(flatten) {
  auto d = makeTextDoc(1);
  d->addShape(0, AnnotType::Square, {300, 500, 400, 400}, {255, 0, 0, 255}, 2);
  int objs = d->pageObjectCount(0);
  CHECK(d->flattenPage(0));
  auto r = roundTrip(*d);
  CHECK(r->annotations(0).empty());
  CHECK(r->pageObjectCount(0) > objs);
}

TEST(undo_history) {
  auto d = makeTextDoc(2);
  History h;
  CHECK(!h.canUndo());
  h.push(d->saveToMemory());
  d->deletePages({0});
  CHECK(d->pageCount() == 1);
  auto prev = h.undo(d->saveToMemory());
  auto u = Document::openMemory(prev);
  CHECK(u->pageCount() == 2);
  CHECK(h.canRedo());
  auto next = h.redo(u->saveToMemory());
  CHECK(Document::openMemory(next)->pageCount() == 1);
}

TEST(incremental_save) {
  auto d = makeTextDoc(1);
  auto full = d->saveToMemory(false);
  auto o = Document::openMemory(full);
  o->addNote(0, {100, 100}, "inc");
  auto inc = o->saveToMemory(true);
  CHECK(inc.size() > full.size());
  CHECK(std::equal(full.begin(), full.begin() + 100, inc.begin()));
  CHECK(Document::openMemory(inc)->annotations(0).size() == 1);
}

#if EASYPDF_WITH_QPDF_TEST
TEST(encrypt_decrypt_compress) {
  auto d = makeTextDoc(3);
  Document::WriteOptions o;
  o.encrypt = true;
  o.userPassword = "secret";
  o.ownerPassword = "owner";
  std::string err;
  CHECK(d->saveWithQpdf("t_enc.pdf", o, &err));
  bool needPw = false;
  CHECK(!Document::open("t_enc.pdf", {}, &err, &needPw));
  CHECK(needPw);
  auto e = Document::open("t_enc.pdf", "secret");
  CHECK(e && e->isEncrypted() && e->pageCount() == 3);
  if (!e) return;
  Document::WriteOptions plain;
  CHECK(e->saveWithQpdf("t_dec.pdf", plain, &err));
  auto p = Document::open("t_dec.pdf");
  CHECK(p && !p->isEncrypted());
  CHECK(p && p->pageText(0).find("Hello") != std::string::npos);
  // Compression should never grow a raw PDFium output.
  auto raw = d->saveToMemory();
  CHECK(d->saveWithQpdf("t_comp.pdf", plain, &err));
  std::ifstream f("t_comp.pdf", std::ios::binary | std::ios::ate);
  CHECK(static_cast<size_t>(f.tellg()) <= raw.size());
}
#endif

int main() {
  initLibrary();
  for (auto& [name, fn] : registry()) {
    int before = g_failures;
    std::cout << "[ RUN  ] " << name << "\n";
    fn();
    std::cout << (g_failures == before ? "[  OK  ] " : "[ FAIL ] ") << name << "\n";
  }
  std::cout << "\n" << g_checks << " checks, " << g_failures << " failures, " << registry().size()
            << " tests\n";
  return g_failures == 0 ? 0 : 1;
}
