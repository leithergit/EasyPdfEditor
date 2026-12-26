// Unit tests for the EasyPdf Editor core library. Self-contained: all input
// documents are generated on the fly.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

#include "easypdf/document.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#include "test_support.h"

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

TEST(unicode_file_names) {
  // Paths are UTF-8 on every platform; on Windows the core converts them.
  auto d = makeTextDoc(2);
  CHECK(d->save("测试 文档.pdf"));
  auto d2 = Document::open("测试 文档.pdf");
  CHECK(d2 && d2->pageCount() == 2);
  Document::WriteOptions o;
  o.optimize = true;
  std::string err;
  CHECK(d->saveWithQpdf("压缩_文档.pdf", o, &err));
  auto d3 = Document::open("压缩_文档.pdf");
  CHECK(d3 && d3->pageCount() == 2);
  Image img;
  img.width = img.height = 10;
  img.stride = 40;
  img.pixels.assign(400, 128);
  CHECK(img.savePng("图片.png"));
  CHECK(!Image::fromFile("图片.png").isNull());
  auto n = Document::createNew();
  CHECK(n->appendImagePage("图片.png", false) && n->pageCount() == 1);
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

TEST(undo_history_byte_cap) {
  History h(50, 1000);
  auto snap = [](size_t n, uint8_t v) { return std::vector<uint8_t>(n, v); };
  h.push(snap(400, 1));
  h.push(snap(400, 2));
  CHECK(h.undoSteps() == 2 && h.bytes() == 800);
  h.push(snap(400, 3));  // 1200 > 1000: the oldest goes
  CHECK(h.undoSteps() == 2 && h.bytes() == 800);
  h.push(snap(5000, 4));  // bigger than the cap alone: still kept, everything older goes
  CHECK(h.undoSteps() == 1 && h.bytes() == 5000);
  auto u = h.undo(snap(300, 5));
  CHECK(u.size() == 5000 && u[0] == 4 && !h.canUndo() && h.canRedo() && h.bytes() == 300);
  auto r = h.redo(snap(5000, 4));
  CHECK(r.size() == 300 && r[0] == 5 && h.canUndo() && !h.canRedo() && h.bytes() == 5000);
  h.clear();
  CHECK(h.bytes() == 0 && !h.canUndo());
  History steps(3);  // the step limit still applies
  for (int i = 0; i < 5; ++i) steps.push(snap(10, uint8_t(i)));
  CHECK(steps.undoSteps() == 3 && steps.bytes() == 30);
  CHECK(steps.undo({})[0] == 4);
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

// --------------------------------------------------------------- streamed (big) files
static void setStreamMinMb(const char* v) {
#ifdef _WIN32
  _putenv_s("EASYPDF_STREAM_MIN_MB", v ? v : "");
#else
  if (v) setenv("EASYPDF_STREAM_MIN_MB", v, 1);
  else unsetenv("EASYPDF_STREAM_MIN_MB");
#endif
}

static std::vector<uint8_t> fileBytes(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

TEST(stream_threshold) {
  auto d = makeTextDoc(2);
  CHECK(d->save("t_small.pdf"));
  setStreamMinMb("32");  // under the limit: read into memory
  auto m = Document::open("t_small.pdf");
  CHECK(m && !m->isStreamed() && m->sourcePath() == "t_small.pdf");
  CHECK(m && !m->streamsFrom("t_small.pdf"));
  setStreamMinMb(nullptr);  // default: 32 MB on Windows, every file streamed elsewhere (0.5)
  auto def = Document::open("t_small.pdf");
#ifdef _WIN32
  CHECK(def && !def->isStreamed());
#else
  CHECK(def && def->isStreamed());
#endif
  setStreamMinMb("0");
  auto s = Document::open("t_small.pdf");
  CHECK(s && s->isStreamed() && s->streamsFrom("t_small.pdf") && !s->streamsFrom("t_text.pdf"));
  CHECK(s && s->streamsFrom("./t_small.pdf"));  // the same file under another name
  CHECK(!Document::open("t_missing.pdf"));
  setStreamMinMb(nullptr);
  CHECK(Document::openMemory(d->saveToMemory())->sourcePath().empty());
}

TEST(stream_open_render_text_save) {
  auto src = makeTextDoc(3);
  CHECK(src->save("t_stream.pdf"));
  setStreamMinMb("0");
  auto d = Document::open("t_stream.pdf");
  setStreamMinMb(nullptr);
  CHECK(d && d->isStreamed());
  if (!d) return;
  CHECK(d->pageCount() == 3);
  CHECK(d->pageText(2).find("Hello World page 3") != std::string::npos);
  CHECK(darkPixels(d->renderPage(1, 1.0f)) > 300);
  CHECK(d->search("quick").size() == 3);
  CHECK(d->sourceBytes() == fileBytes("t_stream.pdf"));
  // Edit and save to another file: the source stays as it was.
  CHECK(d->addNote(0, {100, 100}, "Hello World"));
  CHECK(d->save("t_stream_copy.pdf"));
  CHECK(d->isStreamed());
  auto c = Document::open("t_stream_copy.pdf");
  CHECK(c && c->pageCount() == 3 && c->annotations(0).size() == 1);
  CHECK(Document::open("t_stream.pdf")->annotations(0).empty());
  // clone() and an incremental save read the original bytes through the file.
  auto cl = d->clone();
  CHECK(cl && cl->annotations(0).size() == 1 && !cl->isStreamed());
  const auto orig = fileBytes("t_stream.pdf");
  const auto inc = d->saveToMemory(true);
  CHECK(inc.size() > orig.size() && std::equal(orig.begin(), orig.end(), inc.begin()));
  CHECK(Document::openMemory(inc)->annotations(0).size() == 1);
}

// A file of many 16 KB blocks whose last block is short: PDFium reads the trailer and the
// last page through the block cache, the whole file in one read.
TEST(stream_block_cache_tail) {
  CHECK(makeTextDoc(80)->save("t_stream_tail.pdf"));
  const auto bytes = fileBytes("t_stream_tail.pdf");
  CHECK(bytes.size() > 3 * 16384 && bytes.size() % 16384 != 0);
  setStreamMinMb("0");
  auto d = Document::open("t_stream_tail.pdf");
  setStreamMinMb(nullptr);
  CHECK(d && d->isStreamed());
  if (!d) return;
  CHECK(d->pageCount() == 80);
  for (int p : {79, 0, 40, 79})
    CHECK(d->pageText(p).find("Hello World page " + std::to_string(p + 1)) != std::string::npos);
  CHECK(d->sourceBytes() == bytes);
  CHECK(d->search("lazy dog").size() == 80);
}

TEST(stream_save_over_itself) {
  CHECK(makeTextDoc(2)->save("t_stream_self.pdf"));
  setStreamMinMb("0");
  auto d = Document::open("t_stream_self.pdf");
  setStreamMinMb(nullptr);
  CHECK(d && d->isStreamed());
  if (!d) return;
  const auto before = fileBytes("t_stream_self.pdf");
  CHECK(d->detachFromFile());
  CHECK(!d->isStreamed() && !d->streamsFrom("t_stream_self.pdf"));
  CHECK(d->detachFromFile());  // idempotent
  CHECK(d->sourceBytes() == before);
  CHECK(d->addNote(1, {100, 100}, "Hello World"));
  CHECK(d->save("t_stream_self.pdf"));
  CHECK(d->pageText(0).find("Hello World page 1") != std::string::npos);
  auto r = Document::open("t_stream_self.pdf");
  CHECK(r && r->pageCount() == 2 && r->annotations(1).size() == 1);
  r.reset();
  // Saving over the open file without detaching first (save() takes care of it).
  setStreamMinMb("0");
  auto e = Document::open("t_stream_self.pdf");
  setStreamMinMb(nullptr);
  CHECK(e && e->isStreamed());
  if (!e) return;
#ifdef _WIN32
  // While streamed, other writers are shut out: the file can be neither changed nor replaced.
  CHECK(!std::ofstream("t_stream_self.pdf", std::ios::binary | std::ios::app));
  CHECK(makeTextDoc(1)->save("t_stream_tmp.pdf"));
  CHECK(!MoveFileExW(L"t_stream_tmp.pdf", L"t_stream_self.pdf", MOVEFILE_REPLACE_EXISTING));
  CHECK(std::ifstream("t_stream_self.pdf", std::ios::binary).good());  // readers are welcome
#endif
  CHECK(e->rotatePage(0, 1));
  CHECK(e->save("t_stream_self.pdf"));
  CHECK(e->pageText(1).find("Hello World page 2") != std::string::npos);  // still readable
  CHECK(e->save("t_stream_self.pdf"));  // and again
  auto r2 = Document::open("t_stream_self.pdf");
  CHECK(r2 && r2->pageRotation(0) == 1 && r2->annotations(1).size() == 1);
}

TEST(stream_release_before_rewrite_in_place) {
  CHECK(makeTextDoc(2)->save("t_stream_inplace.pdf"));
  CHECK(makeTextDoc(1)->save("t_stream_other.pdf"));
  setStreamMinMb("0");
  auto d = Document::open("t_stream_inplace.pdf");
  auto other = Document::open("t_stream_other.pdf");
  setStreamMinMb(nullptr);
  CHECK(d && d->isStreamed() && other && other->isStreamed());
  if (!d || !other) return;
  Document::releaseFile("t_stream_inplace.pdf", true);
  CHECK(!d->isStreamed());
  CHECK(other->isStreamed());  // another file: untouched
  // The file is now overwritten in place (truncated first); the document no longer reads it.
  {
    std::ofstream f("t_stream_inplace.pdf", std::ios::binary | std::ios::trunc);
    f << "not a pdf";
  }
  CHECK(d->pageCount() == 2 && d->pageText(1).find("Hello World page 2") != std::string::npos);
  CHECK(darkPixels(d->renderPage(1, 1.0f)) > 300);
  CHECK(Document::openMemory(d->saveToMemory())->pageCount() == 2);
}

// A save that cannot replace its target leaves no temporary file behind.
TEST(save_failure_leaves_no_temp_file) {
  const std::string dir = "t_dir_target.pdf";  // a directory where the file would go
#ifdef _WIN32
  CreateDirectoryA(dir.c_str(), nullptr);
#else
  ::mkdir(dir.c_str(), 0755);
#endif
  auto d = makeTextDoc(1);
  std::string err;
  CHECK(!d->save(dir, false, &err));
  CHECK(!std::ifstream(dir + ".easypdf-tmp").good());
#if EASYPDF_WITH_QPDF_TEST
  CHECK(!d->saveWithQpdf(dir, Document::WriteOptions(), &err));
  CHECK(!std::ifstream(dir + ".easypdf-tmp").good());
#endif
}

#ifdef _WIN32
// A file another program has open for writing opens as fopen() would open it; it cannot be
// streamed (writers cannot be shut out), so it is read into memory.
TEST(stream_open_while_another_program_writes) {
  CHECK(makeTextDoc(2)->save("t_busy.pdf"));
  HANDLE w = CreateFileW(L"t_busy.pdf", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(w != INVALID_HANDLE_VALUE);
  auto m = Document::open("t_busy.pdf");
  CHECK(m && m->pageCount() == 2);
  setStreamMinMb("0");
  auto s = Document::open("t_busy.pdf");
  setStreamMinMb(nullptr);
  CHECK(s && !s->isStreamed() && s->pageCount() == 2);
  CloseHandle(w);
  setStreamMinMb("0");
  auto t = Document::open("t_busy.pdf");  // no writer now: streamed
  setStreamMinMb(nullptr);
  CHECK(t && t->isStreamed());
}
#endif

#if EASYPDF_WITH_QPDF_TEST
TEST(stream_encrypted) {
  auto d = makeTextDoc(2);
  Document::WriteOptions o;
  o.encrypt = true;
  o.userPassword = "secret";
  std::string err;
  CHECK(d->saveWithQpdf("t_stream_enc.pdf", o, &err));
  setStreamMinMb("0");
  bool needPw = false;
  CHECK(!Document::open("t_stream_enc.pdf", {}, &err, &needPw));
  CHECK(needPw);
  CHECK(!Document::open("t_stream_enc.pdf", "wrong", &err, &needPw) && needPw);
  auto e = Document::open("t_stream_enc.pdf", "secret", &err, &needPw);
  setStreamMinMb(nullptr);
  CHECK(e && e->isStreamed() && e->isEncrypted() && !needPw);
  if (!e) return;
  CHECK(e->pageText(1).find("Hello World page 2") != std::string::npos);
  CHECK(darkPixels(e->renderPage(0, 1.0f)) > 300);
  auto c = e->clone();
  CHECK(c && c->pageCount() == 2);
  CHECK(e->addNote(0, {100, 100}, "Hello World"));
  const auto inc = e->saveToMemory(true);
  const auto orig = fileBytes("t_stream_enc.pdf");
  CHECK(inc.size() > orig.size() && std::equal(orig.begin(), orig.end(), inc.begin()));
  auto r = Document::openMemory(inc, "secret");
  CHECK(r && r->annotations(0).size() == 1);
  // Saving over itself: qpdf rewrites the file, the document keeps working.
  Document::WriteOptions plain;
  CHECK(e->saveWithQpdf("t_stream_enc.pdf", plain, &err));
  CHECK(e->pageText(0).find("Hello World page 1") != std::string::npos);
  auto p = Document::open("t_stream_enc.pdf");
  CHECK(p && !p->isEncrypted() && p->annotations(0).size() == 1);
}
#endif

// --------------------------------------------------------------- reload (0.5, memory)
// 3 pages; bookmarks A (A1, A2 (A2a)), B, C (C1).
static std::string outlinePdf() {
  return buildPdf({
      "<< /Type /Catalog /Pages 2 0 R /Outlines 9 0 R >>",
      "<< /Type /Pages /Kids [3 0 R 5 0 R 7 0 R] /Count 3 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R "
      "/Resources << /Font << /F1 17 0 R >> >> >>",
      stream("", "BT /F1 24 Tf 72 700 Td (Alpha page one) Tj ET"),
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 6 0 R "
      "/Resources << /Font << /F1 17 0 R >> >> >>",
      stream("", "BT /F1 24 Tf 72 700 Td (Alpha page two) Tj ET"),
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 8 0 R "
      "/Resources << /Font << /F1 17 0 R >> >> >>",
      stream("", "BT /F1 24 Tf 72 700 Td (Alpha page three) Tj ET"),
      "<< /Type /Outlines /First 10 0 R /Last 12 0 R /Count 3 >>",
      "<< /Title (A) /Parent 9 0 R /Next 11 0 R /First 13 0 R /Last 14 0 R /Count 2 "
      "/Dest [3 0 R /Fit] >>",
      "<< /Title (B) /Parent 9 0 R /Prev 10 0 R /Next 12 0 R /Dest [5 0 R /Fit] >>",
      "<< /Title (C) /Parent 9 0 R /Prev 11 0 R /First 16 0 R /Last 16 0 R /Count 1 "
      "/Dest [7 0 R /Fit] >>",
      "<< /Title (A1) /Parent 10 0 R /Next 14 0 R /Dest [3 0 R /Fit] >>",
      "<< /Title (A2) /Parent 10 0 R /Prev 13 0 R /First 15 0 R /Last 15 0 R /Count 1 "
      "/Dest [5 0 R /Fit] >>",
      "<< /Title (A2a) /Parent 14 0 R /Dest [7 0 R /Fit] >>",
      "<< /Title (C1) /Parent 12 0 R /Dest [7 0 R /Fit] >>",
      "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
  });
}

static void writeText(const std::string& path, const std::string& s) {
  std::ofstream(path, std::ios::binary) << s;
}

TEST(reload_keeps_content_and_frees) {
  writeText("t_reload.pdf", outlinePdf());
  setStreamMinMb("0");
  auto d = Document::open("t_reload.pdf");
  setStreamMinMb(nullptr);
  CHECK(d && d->isStreamed());
  if (!d) return;
  CHECK(d->canReload() && d->reloadCount() == 0);
  for (int i = 0; i < 3; ++i) CHECK(!d->pageText(i).empty());
  const uint64_t scanned = d->parsedBytes();
  CHECK(scanned > 0 && d->loadedPageCount() == 3);
  std::string err;
  CHECK(d->reload(&err));
  CHECK(d->reloadCount() == 1 && d->loadedPageCount() == 0);
  CHECK(d->parsedBytes() < scanned);  // only what reopening read
  CHECK(d->pageCount() == 3);
  CHECK(d->pageText(2).find("Alpha page three") != std::string::npos);
  CHECK(darkPixels(d->renderPage(1, 1.0f)) > 100);
  auto top = d->outlineChildren();
  CHECK(top.size() == 3 && top[0].title == "A" && top[2].page == -2);
  CHECK(d->bookmarkPage(top[2].handle) == 2 && d->bookmarkPage(nullptr) == -1);
  {  // 0.7.6: the size cache follows page edits page by page
    auto z = Document::createNew();
    z->insertBlankPage(0, 100, 200);
    z->insertBlankPage(1, 300, 400);
    z->insertBlankPage(2, 500, 600);
    CHECK(z->pageSize(1).width == 300 && z->knownPageSize(2, {-1, -1}).width < 0 && z->pageSize(2).width == 500);
    CHECK(z->insertBlankPage(0, 700, 800) && z->pageSize(0).width == 700 && z->pageSize(2).width == 300);
    CHECK(z->deletePages({1}) && z->pageSize(1).width == 300 && z->pageSize(2).width == 500);
    CHECK(z->rotatePage(1, 1) && z->pageSize(1).width == 400);
    CHECK(z->pageSize(9).width == 0);
  }
  // Handles found again without titles, in the same order as outlineChildren.
  auto handles = d->outlineChildHandles(nullptr);
  CHECK(handles.size() == 3 && handles[0] == top[0].handle && handles[2] == top[2].handle);
  auto a = d->outlineChildren(handles[0]);
  CHECK(a.size() == 2 && a[1].title == "A2" && a[1].hasChildren);
  CHECK(d->outlineChildHandles(a[1].handle).size() == 1);
  CHECK(d->outlineChildHandles(handles[1]).empty());
  // In memory, from the bytes it was opened from.
  auto m = Document::openMemory(fileBytes("t_reload.pdf"));
  CHECK(m && m->canReload() && m->parsedBytes() == 0);
  CHECK(m && m->pageText(0).find("Alpha page one") != std::string::npos);
  CHECK(m && m->reload() && m->pageText(1).find("Alpha page two") != std::string::npos);
  CHECK(!Document::createNew()->canReload());
}

TEST(reload_refused_after_any_change) {
  writeText("t_reload2.pdf", outlinePdf());
  setStreamMinMb("0");
  auto e = Document::open("t_reload2.pdf");  // an edit
  auto s = Document::open("t_reload2.pdf");  // an edit, then saved: no longer modified()
  auto f = Document::open("t_reload2.pdf");  // modified, then marked unmodified
  auto g = Document::open("t_reload2.pdf");  // marked by the GUI
  setStreamMinMb(nullptr);
  CHECK(e && s && f && g);
  if (!e || !s || !f || !g) return;
  CHECK(e->addNote(0, {100, 100}, "kept"));
  CHECK(!e->canReload() && !e->reload());
  CHECK(e->annotations(0).size() == 1 && e->reloadCount() == 0);
  CHECK(s->addNote(0, {100, 100}, "saved"));
  CHECK(s->save("t_reload2_copy.pdf") && !s->modified());
  CHECK(!s->canReload());
  CHECK(f->rotatePage(0, 1));
  f->setModified(false);
  CHECK(!f->canReload());
  g->markEdited();
  CHECK(!g->canReload());
  // Form input: a focused field may hold typed text that is not in the document yet.
  auto form = makeFormDoc();
  CHECK(form && form->canReload());
  if (form) form->formMouseDown(0, {200, 710});
  CHECK(form && !form->canReload() && !form->reload());
#ifndef _WIN32
  // Another program rewrites the streamed file in place (same inode): not reopened, since the
  // file no longer holds what the bookmarks and pages shown came from. (Windows: it cannot.)
  writeText("t_reload4.pdf", outlinePdf());
  setStreamMinMb("0");
  auto r = Document::open("t_reload4.pdf");
  setStreamMinMb(nullptr);
  CHECK(r && r->isStreamed() && r->canReload());
  if (!r) return;
  r->pageText(0);
  writeText("t_reload4.pdf", outlinePdf() + "\n% rewritten\n");
  CHECK(!r->canReload() && !r->reload() && r->reloadCount() == 0);
  CHECK(r->pageCount() == 3);  // goes on as it was
#endif
}

TEST(reload_budget) {
  writeText("t_reload3.pdf", outlinePdf());
  setStreamMinMb("0");
  auto d = Document::open("t_reload3.pdf");
  setStreamMinMb(nullptr);
  CHECK(d);
  if (!d) return;
  CHECK(Document::parseBudget() == 0);  // off unless a program sets it (the GUI does)
  for (int i = 0; i < 3; ++i) d->pageText(i);
  CHECK(!d->overParseBudget() && !d->reloadIfOverBudget());
  Document::setParseBudget(d->parsedBytes() + (uint64_t(1) << 20));
  CHECK(!d->overParseBudget());
  Document::setParseBudget(1);
  CHECK(d->overParseBudget() && d->reloadIfOverBudget() && d->reloadCount() == 1);
  // A search reloads between pages and still finds every hit, with its rectangles.
  const auto hits = d->search("Alpha");
  CHECK(hits.size() == 3 && d->reloadCount() > 1);
  for (const auto& h : hits) CHECK(!h.rects.empty() && h.charCount == 5);
  // Never for a changed document.
  CHECK(d->addNote(0, {100, 100}, "x"));
  const int n = d->reloadCount();
  CHECK(d->search("Alpha").size() == 3 && d->reloadCount() == n);
  CHECK(!d->overParseBudget() && d->annotations(0).size() == 1);
  Document::setParseBudget(0);
}

int main() {
  initLibrary();
  return runAllTests();
}

// ---------------------------------------------------------------- auto-save copies (0.7.9)
// The copy (with the file in front of it when it holds only the additions) opens as the
// document that was open, and asks for the same password.
static bool copyMatches(Document& d, const std::string& file, bool wantAdded, const std::string& pw = {}) {
  bool added = wantAdded;
  std::vector<uint8_t> copy = d.recoveryBytes(&added);
  if (copy.empty()) return false;
  if (added) {
    const auto base = fileBytes(file);
    copy.insert(copy.begin(), base.begin(), base.end());
  }
  std::string err;
  bool needPw = false;
  if (!pw.empty() && (Document::openMemory(copy, {}, &err, &needPw) || !needPw)) return false;
  auto r = Document::openMemory(copy, pw, &err);
  if (!r || r->pageCount() != d.pageCount()) return false;
  for (int i = 0; i < d.pageCount(); ++i)
    if (r->pageText(i) != d.pageText(i) || r->annotations(i).size() != d.annotations(i).size() ||
        r->pageSize(i).width != d.pageSize(i).width)
      return false;
  return true;
}

TEST(recovery_copy) {
  const std::string file = "t_recovery.pdf";
  CHECK(makeTextDoc(4)->save(file));
  for (const bool streamed : {false, true}) {
    setStreamMinMb(streamed ? "0" : "32");
    auto d = Document::open(file);
    setStreamMinMb(nullptr);
    CHECK(d && d->isStreamed() == streamed);
    if (!d) return;
    const auto before = fileBytes(file);
    CHECK(d->addNote(0, {100, 100}, "note"));
    bool added = true;
    const auto first = d->recoveryBytes(&added);
    CHECK(added == streamed && (added ? first.size() < before.size() + 4096 : first.size() > before.size()));
    CHECK(copyMatches(*d, file, true) && copyMatches(*d, file, false));
    d->addText(1, {72, 300}, "added later", 12, {0, 0, 0, 255});
    CHECK(copyMatches(*d, file, true));
    d->deletePages({2});
    d->insertBlankPage(1, 300, 400);
    CHECK(copyMatches(*d, file, true) && copyMatches(*d, file, false));
    CHECK(fileBytes(file) == before);
  }
  // Redacted: the copy must not hold the old objects, so it is never "additions only".
  setStreamMinMb("0");
  auto d = Document::open(file);
  setStreamMinMb(nullptr);
  d->requireFullSave();
  bool added = true;
  CHECK(!d->recoveryBytes(&added).empty() && !added);
  // Bytes before the header (mail gateways add some): PDFium leaves them out, so what it adds
  // does not start at the file's size and the copy must be a whole one.
  std::vector<uint8_t> lead(70, '\n');
  for (uint8_t b : fileBytes(file)) lead.push_back(b);
  const std::string led = "t_recovery_lead.pdf";
  std::ofstream(led, std::ios::binary).write(reinterpret_cast<const char*>(lead.data()), std::streamsize(lead.size()));
  setStreamMinMb("0");
  d = Document::open(led);
  setStreamMinMb(nullptr);
  CHECK(d && d->addNote(0, {100, 100}, "note"));
  added = true;
  CHECK(d && copyMatches(*d, led, true) && !d->recoveryBytes(&added).empty() && !added);
  // New, never saved.
  auto n = makeTextDoc(2);
  CHECK(copyMatches(*n, {}, true));
}

#if EASYPDF_WITH_QPDF_TEST
// The copy of a protected document is as protected as its file.
TEST(recovery_copy_stays_encrypted) {
  const std::string file = "t_recovery_enc.pdf";
  Document::WriteOptions o;
  o.encrypt = true;
  o.userPassword = "secret";
  CHECK(makeTextDoc(3)->saveWithQpdf(file, o));
  for (const bool streamed : {false, true})
    for (const bool full : {false, true}) {
      setStreamMinMb(streamed ? "0" : "32");
      auto d = Document::open(file, "secret");
      setStreamMinMb(nullptr);
      CHECK(d);
      if (!d) return;
      CHECK(d->addNote(0, {100, 100}, "note"));
      d->deletePages({1});
      if (full) d->requireFullSave();
      CHECK(copyMatches(*d, file, true, "secret"));
    }
}
#endif
