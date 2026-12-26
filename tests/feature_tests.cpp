// Feature tests: structure features (autotag, outline, metadata, page labels, sanitise, form
// fields) and the editing features in features.cpp (attachments, links, lines, text boxes,
// stamps, boxes, header/footer, object editing, redaction, comparison).
#include <thread>
#include <fpdf_formfill.h>

#include "easypdf/annotprops.h"
#include "easypdf/sealauth.h"
#include "easypdf/seallog.h"
#include "easypdf/signature.h"
#include "fileio.h"
#include "stampvault.h"

#include <cctype>
#include <cstring>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <algorithm>
#include <iterator>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include "../src/plugin/easypdf_plugin.h"
#include "easypdf/ocr.h"
#include "easypdf/perflog.h"
#include "easypdf/pluginstore.h"
#include "easypdf/plugins.h"
#include "easypdf/structure.h"
#include "easypdf/xfa.h"
#include "test_support.h"
#include "mock_sign.h"

// --------------------------------------------------------------- helpers
static std::unique_ptr<Document> roundTrip(Document& d) { return Document::openMemory(d.saveToMemory()); }

// applyTransform with the error printed on failure.
static std::unique_ptr<Document> xf(Document& d, const Transform& fn) {
  std::string err;
  auto r = applyTransform(d, fn, &err);
  if (!r) std::cerr << "  transform error: " << err << "\n";
  return r;
}
#define XF(doc, call) \
  xf(doc, [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) { return call; })

static std::unique_ptr<Document> encryptedCopy(Document& d, const std::string& pw) {
  Document::WriteOptions o;
  o.encrypt = true;
  o.userPassword = pw;
  o.optimize = false;
  std::string err;
  if (!d.saveWithQpdf("f_enc.pdf", o, &err)) return nullptr;
  return Document::open("f_enc.pdf", pw);
}
static bool needsPassword(Document& d) {
  bool np = false;
  auto x = Document::openMemory(d.saveToMemory(), {}, nullptr, &np);
  return !x && np;
}

static Image solidImage(int w, int h, Color c) {
  Image img;
  img.width = w;
  img.height = h;
  img.stride = w * 4;
  img.pixels.resize(size_t(img.stride) * h);
  for (size_t i = 0; i < img.pixels.size(); i += 4) {
    img.pixels[i] = c.b;
    img.pixels[i + 1] = c.g;
    img.pixels[i + 2] = c.r;
    img.pixels[i + 3] = 255;
  }
  return img;
}
static Color pixel(const Image& img, int x, int y) {
  const uint8_t* p = img.pixels.data() + size_t(y) * img.stride + x * 4;
  return {p[2], p[1], p[0], 255};
}
// Colour at a page-space point, rendered at scale 1.
static Color pixelAtPage(Document& d, int page, PointF pt) {
  Image img = d.renderPage(page, 1.f);
  float dx, dy;
  d.pageToDevice(page, 1.f, pt, &dx, &dy);
  return pixel(img, int(dx), int(dy));
}
static bool colorNear(Color a, Color b, int tol = 8) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol && std::abs(a.b - b.b) <= tol;
}
// Number of dark pixels inside a page-space rectangle.
static int darkIn(Document& d, int page, RectF r, int below = 300) {
  Image img = d.renderPage(page, 1.f);
  r = r.normalized();
  float x0, y0, x1, y1;
  d.pageToDevice(page, 1.f, {r.left, r.top}, &x0, &y0);
  d.pageToDevice(page, 1.f, {r.right, r.bottom}, &x1, &y1);
  int n = 0;
  for (int y = std::max(0, int(y0)); y < std::min(img.height, int(y1)); ++y)
    for (int x = std::max(0, int(x0)); x < std::min(img.width, int(x1)); ++x) {
      Color c = pixel(img, x, y);
      n += c.r + c.g + c.b < below;
    }
  return n;
}
static int pixelDiff(const Image& a, const Image& b) {
  if (a.width != b.width || a.height != b.height) return -1;
  int n = 0;
  for (int y = 0; y < a.height; ++y)
    for (int x = 0; x < a.width; ++x) {
      Color p = pixel(a, x, y), q = pixel(b, x, y);
      n += !colorNear(p, q, 2);
    }
  return n;
}
static bool has(const std::string& hay, const std::string& needle) {
  return hay.find(needle) != std::string::npos;
}
static int countTag(const std::vector<TagNode>& t, const std::string& type) {
  int n = 0;
  for (const auto& x : t) n += x.type == type;
  return n;
}
static int countAnnot(const std::vector<AnnotInfo>& v, AnnotType t) {
  int n = 0;
  for (const auto& a : v) n += a.type == t;
  return n;
}
static const FormFieldInfo* field(const std::vector<FormFieldInfo>& v, const std::string& name) {
  for (const auto& f : v)
    if (f.name == name) return &f;
  return nullptr;
}
static std::string cjkFont() {
  for (const char* c : {"/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
                        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
                        "C:/Windows/Fonts/simhei.ttf"})
    if (std::ifstream(c).good()) return c;
  return {};
}
static double msSince(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
#define NEED_QPDF                                         \
  if (!hasStructureSupport()) {                           \
    std::cout << "  (skipped: built without qpdf)\n";     \
    return;                                               \
  }

// Checks the tag tree of an autotagged document against its report.
static void checkTags(Document& d, const AutotagReport& rep) {
  auto tags = readTags(d);
  CHECK(!tags.empty() && tags[0].type == "Document" && tags[0].page == -1 && tags[0].depth == 0);
  CHECK(countTag(tags, "Document") == 1);
  int heads = 0;
  for (const auto& t : tags) heads += t.type.size() == 2 && t.type[0] == 'H' && isdigit(t.type[1]);
  CHECK(heads == rep.headings);
  CHECK(countTag(tags, "P") == rep.paragraphs);
  CHECK(countTag(tags, "Figure") == rep.figures);
  std::map<int, std::set<int>> perPage;
  int mcids = 0;
  for (const auto& t : tags)
    for (int id : t.mcids) {
      CHECK(id >= 0);
      CHECK(t.page >= 0);
      CHECK(perPage[t.page].insert(id).second);  // unique per page
      ++mcids;
    }
  CHECK(mcids == rep.markedContent);
}

// --------------------------------------------------------------- autotag
TEST(autotag_headings_paragraphs_figure) {
  NEED_QPDF
  auto d = makeHeadingDoc(2);
  CHECK(d->addImage(0, {400, 500, 500, 400}, solidImage(20, 20, {255, 0, 0, 255})));
  d = roundTrip(*d);
  std::vector<std::string> text;
  std::vector<Image> look;
  for (int p = 0; p < 2; ++p) text.push_back(d->pageText(p)), look.push_back(d->renderPage(p, 1.f));

  AutotagReport rep;
  AutotagOptions opt;
  opt.title = "Hello World";
  auto t = XF(*d, autotag(in, pw, opt, out, &rep, e));
  CHECK(t);
  if (!t) return;
  CHECK(rep.pages == 2);
  CHECK(rep.headings == 4);    // Chapter + Section per page
  CHECK(rep.paragraphs == 2);  // the three body lines join
  CHECK(rep.figures == 1);
  CHECK(rep.markedContent == 2 * 5 + 1);
  auto tags = readTags(*t);
  checkTags(*t, rep);
  CHECK(countTag(tags, "H1") == 2 && countTag(tags, "H2") == 2);
  for (const auto& n : tags)
    if (n.type == "Figure") CHECK(n.page == 0 && n.title == "Figure");
  CHECK(t->metadata("Title") == "Hello World");
  for (int p = 0; p < 2; ++p) {
    CHECK(t->pageText(p) == text[p]);
    int diff = pixelDiff(look[p], t->renderPage(p, 1.f));
    CHECK(diff >= 0 && diff < 20);
  }

  // Already tagged: refused without retag, replaced (not duplicated) with it.
  AutotagReport rep2;
  std::string err;
  Bytes in = t->saveToMemory(), out;
  CHECK(!autotag(in, {}, AutotagOptions{}, &out, &rep2, &err) && !err.empty());
  AutotagOptions re;
  re.retag = true;
  auto t2 = XF(*t, autotag(in, pw, re, out, &rep2, e));
  CHECK(t2);
  if (!t2) return;
  CHECK(rep2.headings == rep.headings && rep2.paragraphs == rep.paragraphs &&
        rep2.figures == rep.figures && rep2.markedContent == rep.markedContent);
  CHECK(readTags(*t2).size() == tags.size());
  checkTags(*t2, rep2);
  CHECK(t2->pageText(0) == text[0]);
  int diff = pixelDiff(look[0], t2->renderPage(0, 1.f));
  CHECK(diff >= 0 && diff < 20);
}

TEST(autotag_encrypted_input) {
  NEED_QPDF
  auto plain = makeHeadingDoc(1);
  auto d = encryptedCopy(*plain, "pw123");
  CHECK(d && d->isEncrypted());
  if (!d) return;
  AutotagReport rep;
  auto t = XF(*d, autotag(in, pw, AutotagOptions{}, out, &rep, e));
  CHECK(t);
  if (!t) return;
  CHECK(t->isEncrypted());
  CHECK(needsPassword(*t));
  CHECK(rep.headings == 2 && rep.paragraphs == 1);
  checkTags(*t, rep);
  CHECK(t->pageText(0) == plain->pageText(0));
}

// --------------------------------------------------------------- outline
TEST(detect_headings_levels) {
  auto d = makeHeadingDoc(2);
  auto h = detectHeadings(*d);
  CHECK(h.size() == 2);
  if (h.size() != 2) return;
  for (int i = 0; i < 2; ++i) {
    std::string n = std::to_string(i + 1);
    CHECK(h[i].title == "Chapter " + n);
    CHECK(h[i].page == i);
    CHECK(h[i].top > 720 && h[i].top < 750);  // baseline 720 + cap height
    CHECK(h[i].children.size() == 1);
    if (h[i].children.size() != 1) continue;
    CHECK(h[i].children[0].title == "Section " + n + ".1");
    CHECK(h[i].children[0].page == i);
    CHECK(h[i].children[0].top > 690 && h[i].children[0].top < 715);
    CHECK(h[i].children[0].children.empty());
  }
  // One level only: everything flat.
  auto flat = detectHeadings(*d, 1);
  CHECK(flat.size() == 4);
  // Uniform text has no headings.
  CHECK(detectHeadings(*makeTextDoc(1), 3, 2.0f).empty());
}

// 0.7.4: the performance log is off by default, and when on writes one indented line per step
// with its counts, appended to <temp>/easypdf-perf.log.
TEST(perf_log_steps) {
  CHECK(!perf::enabled() || std::getenv("EASYPDF_PERF_LOG"));
  const std::string path = perf::logPath();
  auto size = [&] {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return std::string();
    std::string s;
    char buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
    std::fclose(f);
    return s;
  };
  const size_t before = size().size();
  { perf::Scope off("perf test: not logged"); }
  CHECK(size().size() == before);
  perf::setEnabled(true);
  {
    perf::Scope outer("perf test: outer");
    outer.detail("7 pages");
    { perf::Scope inner("perf test: inner"); }
  }
  perf::setEnabled(false);
  const std::string log = size().substr(before);
  CHECK(log.find("ms    perf test: inner") != std::string::npos);
  CHECK(log.find("ms  perf test: outer  (7 pages)") != std::string::npos);
  CHECK(log.find("perf test: inner") < log.find("perf test: outer"));  // a step ends first
  CHECK(log.find("not logged") == std::string::npos);
}

// 0.7.6: candidates are pruned every 256 pages against the body size so far; when the text
// gets smaller further on, the headings there are still found.
TEST(detect_headings_body_size_shrinks_later) {
  auto d = Document::createNew();
  for (int i = 0; i < 600; ++i) {
    d->insertBlankPage(i, 612, 792);
    const float body = i < 200 ? 12 : 9;  // most of the text is small
    if (i == 450) d->addText(i, {72, 740}, "Late chapter", 11, {0, 0, 0, 255});
    for (int l = 0; l < 6; ++l)
      d->addText(i, {72, float(700 - l * 16)}, "plain body text line number " + std::to_string(l), body, {0, 0, 0, 255});
  }
  auto h = detectHeadings(*d, 1, 1.15f);
  bool found = false;
  for (const auto& o : h) found |= o.title == "Late chapter" && o.page == 450;
  CHECK(found);
}

// 0.7.7: blocks of pages (on 256-page windows) scanned apart, as by worker processes, and
// joined give the bookmarks of one scan, also when the body text gets smaller in a later block; a part survives being
// encoded, and broken bytes are refused.
TEST(detect_headings_in_blocks_matches_one_scan) {
  auto d = Document::createNew();
  for (int i = 0; i < 700; ++i) {
    d->insertBlankPage(i, 612, 792);
    const float body = i < 200 ? 12 : 9;
    if (i % 50 == 7) d->addText(i, {72, 740}, "Chapter " + std::to_string(i), i % 100 == 7 ? 16 : 13, {0, 0, 0, 255});
    if (i == 450) d->addText(i, {72, 760}, "Late chapter", 11, {0, 0, 0, 255});
    for (int l = 0; l < 6; ++l)
      d->addText(i, {72, float(700 - l * 16)}, "plain body text line number " + std::to_string(l), body, {0, 0, 0, 255});
  }
  auto flat = [](const std::vector<OutlineItem>& v) {
    std::string o;
    std::function<void(const std::vector<OutlineItem>&, int)> walk = [&](const std::vector<OutlineItem>& l, int dep) {
      for (const auto& i : l) o += std::to_string(dep) + "|" + std::to_string(i.page) + "|" + i.title + "\n", walk(i.children, dep + 1);
    };
    walk(v, 0);
    return o;
  };
  const std::string one = flat(detectHeadings(*d, 3, 1.15f));
  CHECK(one.find("Late chapter") != std::string::npos && one.find("Chapter 657") != std::string::npos);
  for (std::vector<int> cuts : {std::vector<int>{0, 256, 700}, {0, 256, 512, 700}, {0, 512, 700}}) {
    HeadingScan all;
    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
      HeadingScan part, back;
      CHECK(scanHeadings(*d, cuts[i], cuts[i + 1], 1.15f, &part));
      CHECK(decodeHeadingScan(encodeHeadingScan(part), &back) && back.lines.size() == part.lines.size());
      appendHeadingScan(&all, std::move(back));
    }
    CHECK(flat(finishHeadings(all, 3, 1.15f)) == one);
  }
  HeadingScan bad;
  std::string bytes = encodeHeadingScan(HeadingScan());
  CHECK(decodeHeadingScan(bytes, &bad));
  CHECK(!decodeHeadingScan(bytes.substr(0, bytes.size() - 1), &bad) && !decodeHeadingScan("XXXX", &bad));
}

TEST(detect_headings_progress_cancel_and_worker_thread) {
  auto d = makeHeadingDoc(3);
  std::vector<std::pair<int, int>> calls;
  auto h = detectHeadings(*d, 3, 1.2f, [&](int done, int total) {
    calls.push_back({done, total});
    return true;
  });
  CHECK(h.size() == 3);
  CHECK(calls.size() == 3 && calls.front() == std::make_pair(1, 3) && calls.back() == std::make_pair(3, 3));
  // Cancel after the first page: nothing.
  CHECK(detectHeadings(*d, 3, 1.2f, [](int done, int) { return done < 1; }).empty());
  // On a worker thread, with the page the viewer holds left loaded.
  d->page(1);
  std::vector<OutlineItem> w;
  std::thread([&] { w = detectHeadings(*d); }).join();
  CHECK(w.size() == 3 && d->isPageLoaded(1) && !d->isPageLoaded(0));
}

TEST(write_outline_round_trip) {
  NEED_QPDF
  auto d = makeTextDoc(3);
  std::vector<OutlineItem> items(2);
  items[0].title = "第一章";
  items[0].page = 0;
  items[0].top = 500;
  OutlineItem child;
  child.title = "Alice 123";
  child.page = 1;
  child.top = 300;
  items[0].children.push_back(child);
  items[1].title = "Hello World";
  items[1].page = 2;  // top -1: fit page
  auto r = XF(*d, writeOutline(in, pw, items, out, e));
  CHECK(r);
  if (!r) return;
  auto o = r->outline();
  CHECK(o.size() == 2);
  if (o.size() != 2) return;
  CHECK(o[0].title == "第一章" && o[0].page == 0 && std::abs(o[0].top - 500) < 1);
  CHECK(o[0].children.size() == 1);
  if (!o[0].children.empty())
    CHECK(o[0].children[0].title == "Alice 123" && o[0].children[0].page == 1 &&
          std::abs(o[0].children[0].top - 300) < 1);
  CHECK(o[1].title == "Hello World" && o[1].page == 2 && o[1].top < 0 && o[1].children.empty());
  // Detected headings feed straight in.
  auto hd = makeHeadingDoc(2);
  auto det = detectHeadings(*hd);
  auto r2 = XF(*hd, writeOutline(in, pw, det, out, e));
  CHECK(r2 && r2->outline().size() == 2 && r2->outline()[1].children.size() == 1);
  // Empty list removes the outline.
  auto r3 = XF(*r, writeOutline(in, pw, {}, out, e));
  CHECK(r3 && r3->outline().empty());
}

// --------------------------------------------------------------- metadata
TEST(set_metadata) {
  NEED_QPDF
  auto d = makeTextDoc(1);
  std::map<std::string, std::string> kv = {{"Title", "Hello World"}, {"Author", "Alice 123"},
                                           {"Subject", "第一章"}, {"Keywords", "a, b"}};
  auto r = XF(*d, setMetadata(in, pw, kv, out, e));
  CHECK(r);
  if (!r) return;
  CHECK(r->metadata("Title") == "Hello World");
  CHECK(r->metadata("Author") == "Alice 123");
  CHECK(r->metadata("Subject") == "第一章");
  CHECK(r->metadata("Keywords") == "a, b");
  auto r2 = XF(*r, setMetadata(in, pw, {{"Author", ""}}, out, e));
  CHECK(r2 && r2->metadata("Author").empty() && r2->metadata("Title") == "Hello World");
  // Encryption is kept.
  auto enc = encryptedCopy(*d, "pw123");
  CHECK(enc);
  if (!enc) return;
  auto r3 = XF(*enc, setMetadata(in, pw, {{"Title", "Bob 456"}}, out, e));
  CHECK(r3 && r3->isEncrypted() && needsPassword(*r3) && r3->metadata("Title") == "Bob 456");
}

// --------------------------------------------------------------- page labels
TEST(page_labels) {
  std::vector<PageLabelRange> rs;
  CHECK(parsePageLabelSpec("1:r,4:D", &rs));
  CHECK(rs.size() == 2 && rs[0].startPage == 0 && rs[0].style == 'r' && rs[1].startPage == 3 &&
        rs[1].style == 'D' && rs[1].firstNumber == 1 && rs[1].prefix.empty());
  CHECK(parsePageLabelSpec("1:D:A-:5;3:a", &rs));
  CHECK(rs.size() == 2 && rs[0].prefix == "A-" && rs[0].firstNumber == 5 && rs[1].style == 'a');
  CHECK(parsePageLabelSpec("2:-:Cover", &rs) && rs.size() == 1 && rs[0].style == 0);
  for (const char* bad : {"", "x:D", "1:Q", "0:D", "1:D:p:0", "1:D:p:x", "1:DD", "-1:D"})
    CHECK(!parsePageLabelSpec(bad, &rs));
  NEED_QPDF
  auto d = makeTextDoc(6);
  CHECK(d->pageLabel(0).empty());
  CHECK(parsePageLabelSpec("1:r,4:D", &rs));
  auto r = XF(*d, setPageLabels(in, pw, rs, out, e));
  CHECK(r);
  if (!r) return;
  const char* want[] = {"i", "ii", "iii", "1", "2", "3"};
  for (int i = 0; i < 6; ++i) CHECK(r->pageLabel(i) == want[i]);
  CHECK(parsePageLabelSpec("1:D:A-:5,5:R", &rs));
  auto r2 = XF(*d, setPageLabels(in, pw, rs, out, e));
  CHECK(r2 && r2->pageLabel(0) == "A-5" && r2->pageLabel(3) == "A-8" && r2->pageLabel(4) == "I" &&
        r2->pageLabel(5) == "II");
  // A range that does not start on page 1 gets a default decimal range before it.
  CHECK(parsePageLabelSpec("3:a", &rs));
  auto r3 = XF(*d, setPageLabels(in, pw, rs, out, e));
  CHECK(r3 && r3->pageLabel(0) == "1" && r3->pageLabel(2) == "a" && r3->pageLabel(3) == "b");
  // Past the last page: rejected with a message.
  CHECK(parsePageLabelSpec("1:r,7:D", &rs));
  Bytes in = d->saveToMemory(), out;
  std::string err;
  CHECK(!setPageLabels(in, {}, rs, &out, &err) && !err.empty());
  // Empty list removes the labels.
  auto r4 = XF(*r, setPageLabels(in, pw, {}, out, e));
  CHECK(r4 && r4->pageLabel(1).empty());
}

// --------------------------------------------------------------- sanitize
TEST(sanitize_hidden_information) {
  NEED_QPDF
  auto d = makeTextDoc(2);
  CHECK(d->addAttachment("a.txt", {'H', 'i'}));
  CHECK(d->addNote(0, {500, 500}, "Hello World"));
  auto m = XF(*d, setMetadata(in, pw, {{"Title", "Alice 123"}, {"Author", "Bob 456"}}, out, e));
  CHECK(m);
  if (!m) return;
  std::vector<OutlineItem> bm(1);
  bm[0].title = "Hello World";
  bm[0].page = 1;
  m = XF(*m, writeOutline(in, pw, bm, out, e));
  FieldSpec fs;
  fs.name = "name";
  fs.rect = {100, 400, 300, 380};
  fs.value = "Alice 123";
  m = XF(*m, addFormField(in, pw, fs, out, e));
  CHECK(m);
  if (!m) return;
  CHECK(m->metadata("Title") == "Alice 123" && m->attachments().size() == 1 &&
        m->outline().size() == 1 && m->formFields().size() == 1);

  SanitizeReport rep;
  auto s = XF(*m, sanitize(in, pw, SanitizeOptions{}, out, &rep, e));
  CHECK(s);
  if (!s) return;
  CHECK(rep.metadata >= 1 && rep.attachments == 1);
  CHECK(rep.comments == 0 && rep.bookmarks == 0 && rep.formFields == 0);
  CHECK(rep.total() == rep.metadata + rep.attachments + rep.javascript + rep.layers + rep.privateData);
  CHECK(s->metadata("Title").empty() && s->metadata("Author").empty());
  CHECK(s->attachments().empty());
  CHECK(countAnnot(s->annotations(0), AnnotType::Text) == 1);
  CHECK(s->outline().size() == 1);
  CHECK(s->formFields().size() == 1);
  CHECK(s->pageText(0) == m->pageText(0));

  SanitizeOptions all;
  all.comments = all.bookmarks = all.formFields = true;
  SanitizeReport rep2;
  auto s2 = XF(*s, sanitize(in, pw, all, out, &rep2, e));
  CHECK(s2);
  if (!s2) return;
  CHECK(rep2.comments == 1 && rep2.bookmarks == 1 && rep2.formFields == 1);
  CHECK(rep2.metadata == 0 && rep2.attachments == 0);  // already gone
  CHECK(s2->annotations(0).empty());
  CHECK(s2->outline().empty());
  CHECK(s2->formFields().empty() && !s2->hasForm());
  CHECK(s2->pageText(1) == m->pageText(1));
}

// --------------------------------------------------------------- form fields
TEST(add_form_fields_xfdf_reset) {
  NEED_QPDF
  auto d = makeTextDoc(1);
  FieldSpec t, ml, cb;
  t.name = "name";
  t.rect = {100, 400, 300, 380};
  t.value = "Alice 123";
  ml.kind = FieldSpec::Kind::MultiLineText;
  ml.name = "notes";
  ml.rect = {100, 360, 300, 300};
  ml.value = "Hello World";
  cb.kind = FieldSpec::Kind::CheckBox;
  cb.name = "agree";
  cb.rect = {100, 280, 115, 265};
  cb.value = "Yes";
  auto r = XF(*d, addFormField(in, pw, t, out, e));
  if (r) r = XF(*r, addFormField(in, pw, ml, out, e));
  if (r) r = XF(*r, addFormField(in, pw, cb, out, e));
  CHECK(r);
  if (!r) return;
  // Duplicate name and bad page refused.
  Bytes in = r->saveToMemory(), out;
  std::string err;
  CHECK(!addFormField(in, {}, t, &out, &err) && !err.empty());
  FieldSpec bad = t;
  bad.name = "other";
  bad.page = 5;
  err.clear();
  CHECK(!addFormField(in, {}, bad, &out, &err) && !err.empty());

  CHECK(r->hasForm());
  auto ff = r->formFields();
  CHECK(ff.size() == 3);
  auto* fn = field(ff, "name");
  auto* fm = field(ff, "notes");
  auto* fc = field(ff, "agree");
  CHECK(fn && fn->type == FPDF_FORMFIELD_TEXTFIELD && fn->value == "Alice 123" && fn->page == 0);
  CHECK(fn && std::abs(fn->rect.left - 100) < 0.5 && std::abs(fn->rect.top - 400) < 0.5);
  CHECK(fm && fm->type == FPDF_FORMFIELD_TEXTFIELD && fm->value == "Hello World");
  CHECK(fc && fc->type == FPDF_FORMFIELD_CHECKBOX && fc->value == "on");
  // The text value is drawn by the appearance stream.
  CHECK(darkIn(*r, 0, {102, 398, 298, 382}, 450) > 20);

  std::string x = r->exportFormXfdf("f.pdf");
  CHECK(has(x, "name=\"name\"") && has(x, "Alice 123") && has(x, "<value>Yes</value>"));
  CHECK(r->setFormFieldValue("name", "Bob 456"));
  CHECK(r->setFormFieldValue("agree", "off"));
  CHECK(field(r->formFields(), "name")->value == "Bob 456");
  CHECK(r->importFormXfdf(x) == 3);
  ff = r->formFields();
  CHECK(field(ff, "name")->value == "Alice 123" && field(ff, "agree")->value == "on");
  CHECK(r->importFormXfdf("not xml") == -1);

  CHECK(r->resetForm() == 3);
  ff = r->formFields();
  CHECK(field(ff, "name")->value.empty() && field(ff, "notes")->value.empty() &&
        field(ff, "agree")->value == "off");
  CHECK(r->resetForm() == 0);
  CHECK(darkIn(*r, 0, {102, 398, 298, 382}, 450) < 5);
  // Values survive a save.
  CHECK(r->setFormFieldValue("name", "Hello World"));
  auto rt = roundTrip(*r);
  CHECK(field(rt->formFields(), "name") && field(rt->formFields(), "name")->value == "Hello World");
}

// --------------------------------------------------------------- attachments
TEST(attachments) {
  auto d = makeTextDoc(1);
  std::vector<uint8_t> data = {'H', 'e', 'l', 'l', 'o', 0, 1, 2, 255};
  CHECK(d->attachments().empty());
  CHECK(d->addAttachment("a.bin", data));
  CHECK(d->addAttachment("empty.txt", {}));
  CHECK(d->addAttachment("附件 一.txt", {'x'}));
  CHECK(!d->addAttachment("a.bin", {'y'}));
  CHECK(!d->addAttachment("", {'y'}));
  auto r = roundTrip(*d);
  auto list = r->attachments();
  CHECK(list.size() == 3);
  if (list.size() != 3) return;
  CHECK(list[0].name == "a.bin" && list[0].size == data.size());
  CHECK(list[1].name == "empty.txt" && list[1].size == 0);
  CHECK(list[2].name == "附件 一.txt" && list[2].size == 1);
  std::vector<uint8_t> got;
  CHECK(r->attachmentData(0, &got) && got == data);
  CHECK(r->attachmentData(1, &got) && got.empty());
  CHECK(!r->attachmentData(7, &got));
  CHECK(r->removeAttachment(0));
  CHECK(!r->removeAttachment(9));
  auto r2 = roundTrip(*r);
  CHECK(r2->attachments().size() == 2 && r2->attachments()[0].name == "empty.txt");
}

// --------------------------------------------------------------- annotations
TEST(link_line_textbox_stamp) {
  auto d = makeTextDoc(1);
  CHECK(d->addLink(0, {72, 720, 300, 695}, "https://example.com/"));
  CHECK(!d->addLink(0, {72, 720, 300, 695}, ""));
  CHECK(d->addLine(0, {100, 200}, {300, 200}, {255, 0, 0, 255}, 2, false, "Hello World"));
  CHECK(d->addLine(0, {100, 150}, {300, 150}, {0, 0, 255, 255}, 2, true));
  RectF box{350, 600, 550, 540};
  CHECK(d->addTextBox(0, box, "Alice 123 in a text box that wraps onto lines", 12, {0, 0, 0, 255}));
  CHECK(d->addStamp(0, {300, 400}, "APPROVED", {200, 0, 0, 255}));
  std::string err;
  CHECK(!d->addStamp(0, {300, 400}, "", {200, 0, 0, 255}, {}, 22, &err) && !err.empty());
  CHECK(!d->addTextBox(0, box, "", 12, {}));
  auto r = roundTrip(*d);
  auto a = r->annotations(0);
  CHECK(a.size() == 5);
  CHECK(countAnnot(a, AnnotType::Link) == 1);
  CHECK(countAnnot(a, AnnotType::Ink) == 2);
  CHECK(countAnnot(a, AnnotType::Stamp) == 2);
  bool lineNote = false, stampText = false;
  RectF stampRect{}, boxRect{};
  for (const auto& x : a) {
    lineNote |= x.type == AnnotType::Ink && x.contents == "Hello World";
    if (x.type == AnnotType::Stamp && x.contents == "APPROVED") stampText = true, stampRect = x.rect;
    if (x.type == AnnotType::Stamp && has(x.contents, "Alice 123")) boxRect = x.rect;
  }
  CHECK(lineNote && stampText);
  CHECK(std::abs((stampRect.left + stampRect.right) / 2 - 300) < 1 &&
        std::abs((stampRect.top + stampRect.bottom) / 2 - 400) < 1);
  CHECK(std::abs(boxRect.left - 350) < 1 && std::abs(boxRect.top - 600) < 1);
  // Drawn: dark pixels in their rects, none without annotations.
  CHECK(darkIn(*r, 0, boxRect) > 50);
  CHECK(darkIn(*r, 0, stampRect) > 50);
  Image noAnnots = r->renderPage(0, 1.f, false);
  CHECK(pixel(noAnnots, 300, 792 - 400).r > 240);
  Color line = pixelAtPage(*r, 0, {200, 200});
  CHECK(line.r > 200 && line.g < 80);
  Color arrow = pixelAtPage(*r, 0, {200, 150});
  CHECK(arrow.b > 200 && arrow.r < 80);
}

// --------------------------------------------------------------- page boxes and pages
TEST(crop_reverse_background) {
  auto d = makeTextDoc(3);
  RectF mb = d->mediaBox(0);
  CHECK(std::abs(mb.right - 612) < 0.5 && std::abs(mb.top - 792) < 0.5);
  CHECK(d->setCropBox(0, {50, 700, 500, 100}));
  auto r = roundTrip(*d);
  RectF cb = r->cropBox(0);
  CHECK(std::abs(cb.left - 50) < 0.5 && std::abs(cb.top - 700) < 0.5 && std::abs(cb.right - 500) < 0.5 &&
        std::abs(cb.bottom - 100) < 0.5);
  CHECK(std::abs(r->pageSize(0).width - 450) < 0.5 && std::abs(r->pageSize(0).height - 600) < 0.5);
  CHECK(std::abs(r->mediaBox(0).right - 612) < 0.5);
  CHECK(std::abs(r->pageSize(1).width - 612) < 0.5);
  CHECK(r->setCropBox(0, {}));  // reset
  CHECK(std::abs(r->cropBox(0).right - 612) < 0.5 && std::abs(r->pageSize(0).height - 792) < 0.5);

  CHECK(d->reversePages());
  auto rv = roundTrip(*d);
  for (int i = 0; i < 3; ++i) CHECK(has(rv->pageText(i), "page " + std::to_string(3 - i)));
  auto one = makeTextDoc(1);
  CHECK(one->reversePages() && one->pageCount() == 1);

  auto b = makeTextDoc(2);
  Color bg{200, 230, 255, 255};
  CHECK(b->setBackground(bg, {1}));
  auto rb = roundTrip(*b);
  CHECK(colorNear(pixelAtPage(*rb, 1, {300, 300}), bg));
  CHECK(colorNear(pixelAtPage(*rb, 0, {300, 300}), {255, 255, 255, 255}));
  CHECK(darkIn(*rb, 1, {72, 730, 400, 690}) > 100);  // text still on top
  CHECK(rb->pageText(1) == makeTextDoc(2)->pageText(1));
}

TEST(header_footer_bates) {
  auto d = makeTextDoc(3);
  HeaderFooterOptions o;
  o.headerCenter = "Page {n} of {N}";
  o.footerRight = "{bates}";
  o.footerLeft = "{file} {date}";
  o.fileName = "a.pdf";
  o.date = "2026-01-02";
  o.batesPrefix = "ABC";
  CHECK(d->addHeaderFooter(o));
  auto r = roundTrip(*d);
  for (int i = 0; i < 3; ++i) {
    std::string t = r->pageText(i), n = std::to_string(i + 1);
    CHECK(has(t, "Page " + n + " of 3"));
    CHECK(has(t, "ABC00000" + n));
    CHECK(has(t, "a.pdf 2026-01-02"));
  }
  auto hits = r->search("Page 2 of 3");
  CHECK(hits.size() == 1 && hits[0].page == 1 && hits[0].rects[0].bottom > 792 - 60);
  hits = r->search("ABC000003");
  CHECK(hits.size() == 1 && hits[0].rects[0].top < 60 && hits[0].rects[0].right > 500);
  // Selected pages, start numbers and suffix.
  auto d2 = makeTextDoc(3);
  HeaderFooterOptions p;
  p.footerCenter = "{n}/{N} {bates}";
  p.pages = {1, 2};
  p.startNumber = 10;
  p.batesPrefix = "X-";
  p.batesSuffix = "-Y";
  p.batesStart = 7;
  p.batesDigits = 4;
  CHECK(d2->addHeaderFooter(p));
  auto r2 = roundTrip(*d2);
  CHECK(!has(r2->pageText(0), "X-"));
  CHECK(has(r2->pageText(1), "11/12 X-0007-Y"));
  CHECK(has(r2->pageText(2), "12/12 X-0008-Y"));
  // Cropped and rotated pages: the text lands inside the visible area, at its displayed top.
  auto d3 = makeTextDoc(2);
  CHECK(d3->setCropBox(0, {50, 700, 500, 100}));
  CHECK(d3->rotatePage(1, 1));
  HeaderFooterOptions q;
  q.headerRight = "Alice {n}";
  CHECK(d3->addHeaderFooter(q));
  auto r3 = roundTrip(*d3);
  for (int pg = 0; pg < 2; ++pg) {
    auto hh = r3->search("Alice " + std::to_string(pg + 1));
    CHECK(hh.size() == 1);
    if (hh.empty()) continue;
    RectF hr = hh[0].rects[0];
    float x0, y0, x1, y1;
    r3->pageToDevice(pg, 1.f, {hr.left, hr.top}, &x0, &y0);
    r3->pageToDevice(pg, 1.f, {hr.right, hr.bottom}, &x1, &y1);
    SizeF ps = r3->pageSize(pg);
    float top = std::min(y0, y1), right = std::max(x0, x1), left = std::min(x0, x1);
    CHECK(top > 0 && top < 60);
    CHECK(left > ps.width / 2 && right < ps.width);
  }
  // Non-Latin text needs a font.
  HeaderFooterOptions c;
  c.headerLeft = "第一章";
  std::string err;
  CHECK(!makeTextDoc(1)->addHeaderFooter(c, &err) && !err.empty());
}

// Context menu queries: the link under a point (web or internal) and an image object's pixels.
TEST(link_at_and_object_image) {
  auto d = makeTextDoc(1);
  CHECK(d->addLink(0, {72, 720, 300, 695}, "https://example.com/hello"));
  std::string uri;
  int dest = 7;
  int li = d->linkAt(0, {150, 710}, &uri, &dest);
  CHECK(li >= 0 && uri == "https://example.com/hello" && dest == -1);
  if (li >= 0) CHECK(d->annotations(0)[li].type == AnnotType::Link);
  CHECK(d->linkAt(0, {400, 100}, &uri, &dest) == -1 && uri.empty() && dest == -1);
  // Links added or removed after a first look are seen at once (PDFium's link list is not).
  CHECK(d->addLink(0, {350, 150, 450, 50}, "https://example.com/later"));
  li = d->linkAt(0, {400, 100}, &uri, &dest);
  CHECK(li >= 0 && uri == "https://example.com/later");
  CHECK(li >= 0 && d->removeAnnotation(0, li) && d->linkAt(0, {400, 100}, &uri) == -1 && uri.empty());
  CHECK(d->linkAt(0, {150, 710}, &uri) >= 0 && uri == "https://example.com/hello");
  // An internal link (/Dest) to the second page.
  const std::string pdf = buildPdf({"<< /Type /Catalog /Pages 2 0 R >>",
                                    "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>",
                                    "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Annots [5 0 R] >>",
                                    "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>",
                                    "<< /Type /Annot /Subtype /Link /Rect [100 100 200 120] /Dest [4 0 R /Fit] >>"});
  auto g = Document::openMemory(std::vector<uint8_t>(pdf.begin(), pdf.end()));
  CHECK(g);
  if (g) CHECK(g->linkAt(0, {150, 110}, &uri, &dest) == 0 && uri.empty() && dest == 1);
  // Images: the object's own pixels; other objects give none.
  Image img;
  img.width = 4;
  img.height = 2;
  img.stride = 16;
  img.pixels.assign(32, 0);
  for (int i = 0; i < 8; ++i) img.pixels[i * 4] = 255, img.pixels[i * 4 + 3] = 255;  // blue
  CHECK(d->addImage(0, {300, 300, 400, 250}, img));
  int type = -1;
  const int oi = d->pageObjectAt(0, {350, 275}, &type);
  CHECK(oi >= 0 && type == PageObjectInfo::ImageObj);
  Image got = d->objectImage(0, oi);
  CHECK(!got.isNull() && got.stride == got.width * 4);
  if (!got.isNull()) {
    const uint8_t* px = got.pixels.data() + size_t(got.height / 2) * got.stride + (got.width / 2) * 4;
    CHECK(px[0] > 200 && px[1] < 60 && px[2] < 60 && px[3] == 255);
  }
  CHECK(d->pageObjectAt(0, {80, 705}, &type) == 0 && type == PageObjectInfo::Text);
  CHECK(d->objectImage(0, 0).isNull() && d->objectImage(0, 99).isNull());
  CHECK(d->pageObjectAt(0, {500, 100}, &type) == -1 && type == PageObjectInfo::Unknown);
}

// --------------------------------------------------------------- page objects
TEST(page_object_editing) {
  auto d = makeTextDoc(1);
  auto objs = d->pageObjects(0);
  CHECK(objs.size() == 2);
  if (objs.size() != 2) return;
  CHECK(objs[0].type == PageObjectInfo::Text && objs[0].text == "Hello World page 1" &&
        std::abs(objs[0].fontSize - 24) < 0.1);
  CHECK(objs[1].text == "The quick brown fox jumps over the lazy dog" &&
        std::abs(objs[1].fontSize - 14) < 0.1);
  RectF b = objs[0].bounds;
  CHECK(d->pageObjectAt(0, {(b.left + b.right) / 2, (b.top + b.bottom) / 2}) == 0);
  CHECK(d->pageObjectAt(0, {300, 100}) == -1);

  CHECK(d->movePageObject(0, 0, 10, -300));
  CHECK(!d->movePageObject(0, 5, 1, 1));
  auto r = roundTrip(*d);
  auto hits = r->search("Hello World page 1");
  CHECK(hits.size() == 1 && std::abs(hits[0].rects[0].bottom - (b.bottom - 300)) < 2 &&
        std::abs(hits[0].rects[0].left - (b.left + 10)) < 2);

  // Same characters: original font kept, object replaced in place.
  CHECK(r->setTextObjectText(0, 0, "World Hello"));
  // New characters: re-created with Helvetica at the same place and size.
  CHECK(r->setTextObjectText(0, 1, "Alice 123"));
  std::string err;
  CHECK(!r->setTextObjectText(0, 1, "第一章", {}, &err) && !err.empty());
  auto r2 = roundTrip(*r);
  auto o2 = r2->pageObjects(0);
  CHECK(o2.size() == 2);
  if (o2.size() == 2) {
    CHECK(o2[0].text == "World Hello" && std::abs(o2[0].fontSize - 24) < 0.1);
    CHECK(o2[1].text == "Alice 123" && std::abs(o2[1].fontSize - 14) < 0.1 &&
          std::abs(o2[1].bounds.left - objs[1].bounds.left) < 2);
  }
  CHECK(has(r2->pageText(0), "World Hello") && !has(r2->pageText(0), "quick"));
  if (std::string font = cjkFont(); !font.empty()) {
    CHECK(r2->setTextObjectText(0, 1, "第一章 Alice", font, &err));
    CHECK(has(roundTrip(*r2)->pageText(0), "第一章"));
  } else {
    std::cout << "  (CJK part skipped: no font)\n";
  }
  CHECK(r2->removePageObject(0, 0));
  CHECK(!r2->removePageObject(0, 9));
  auto r3 = roundTrip(*r2);
  CHECK(r3->pageObjectCount(0) == 1 && !has(r3->pageText(0), "World Hello"));
}

// --------------------------------------------------------------- redaction
TEST(redact_text_image_annotations) {
  auto d = docFromLines({{{500, 14, "Alice 123 secret Bob 456"}, {450, 14, "Hello World"}}});
  auto hits = d->search("secret");
  CHECK(hits.size() == 1);
  if (hits.empty()) return;
  CHECK(d->redact(0, hits[0].rects) == 1);
  CHECK(d->redact(0, {}) == -1);
  auto r = roundTrip(*d);
  std::string t = r->pageText(0);
  CHECK(!has(t, "secret") && !has(t, "ecre"));
  CHECK(has(t, "Alice 123") && has(t, "Bob 456") && has(t, "Hello World"));
  RectF h = hits[0].rects[0];
  CHECK(colorNear(pixelAtPage(*r, 0, {(h.left + h.right) / 2, (h.top + h.bottom) / 2}), {0, 0, 0, 255}));
  // Neighbours keep their position.
  auto bob = r->search("Bob 456");
  CHECK(bob.size() == 1 && bob[0].rects[0].left > h.right - 1);

  // Search-based: every occurrence on every page.
  auto m = makeTextDoc(3);
  int total = 0;
  for (const auto& hit : m->search("quick")) total += m->redact(hit.page, hit.rects);
  CHECK(total == 3);
  auto rm = roundTrip(*m);
  CHECK(rm->search("quick").empty() && rm->search("brown").size() == 3 &&
        rm->search("Hello World").size() == 3);

  // Image partly covered: covered pixels blanked in the image itself.
  auto im = makeTextDoc(1);
  CHECK(im->addImage(0, {300, 300, 400, 200}, solidImage(50, 50, {255, 0, 0, 255})));
  CHECK(im->addNote(0, {320, 280}, "Hello World"));
  CHECK(im->addNote(0, {500, 100}, "Alice 123"));
  im = roundTrip(*im);
  int n = im->redact(0, {{300, 300, 350, 200}}, {0, 0, 255, 255});
  CHECK(n == 2);  // the image changed + one note removed
  auto ri = roundTrip(*im);
  auto notes = ri->annotations(0);
  CHECK(countAnnot(notes, AnnotType::Text) == 1 && !notes.empty() && notes[0].contents == "Alice 123");
  // Remove the drawn box to look at the image underneath.
  for (const auto& o : ri->pageObjects(0))
    if (o.type == PageObjectInfo::Path && std::abs(o.bounds.left - 300) < 1 &&
        std::abs(o.bounds.right - 350) < 1) {
      CHECK(ri->removePageObject(0, o.index));
      break;
    }
  int images = 0;
  for (const auto& o : ri->pageObjects(0)) images += o.type == PageObjectInfo::ImageObj;
  CHECK(images == 1);
  CHECK(colorNear(pixelAtPage(*ri, 0, {325, 250}), {0, 0, 255, 255}, 30));
  CHECK(colorNear(pixelAtPage(*ri, 0, {375, 250}), {255, 0, 0, 255}, 30));
  // Fully covered image is removed.
  auto full = makeTextDoc(1);
  CHECK(full->addImage(0, {300, 300, 400, 200}, solidImage(10, 10, {255, 0, 0, 255})));
  CHECK(full->redact(0, {{290, 310, 410, 190}}) == 1);
  int left = 0;
  for (const auto& o : roundTrip(*full)->pageObjects(0)) left += o.type == PageObjectInfo::ImageObj;
  CHECK(left == 0);
}

// --------------------------------------------------------------- comparison
TEST(compare_text) {
  auto lines = [](const std::string& p2) {
    return docFromLines({{{700, 14, "Hello World"}, {680, 14, "first page"}},
                         {{700, 14, "Alice 123"}, {680, 14, p2}},
                         {{700, 14, "last page"}}});
  };
  auto a = lines("Bob 456"), same = lines("Bob 456"), changed = lines("Bob 789");
  auto ops = [](const std::vector<TextDiffLine>& v, char op) {
    std::vector<TextDiffLine> r;
    for (const auto& l : v)
      if (l.op == op) r.push_back(l);
    return r;
  };
  auto s = compareText(*a, *same);
  CHECK(s.size() == 5 && ops(s, '-').empty() && ops(s, '+').empty());
  auto c = compareText(*a, *changed);
  auto minus = ops(c, '-'), plus = ops(c, '+');
  CHECK(minus.size() == 1 && plus.size() == 1);
  if (minus.size() == 1 && plus.size() == 1) {
    CHECK(minus[0].text == "Bob 456" && minus[0].pageA == 1 && minus[0].pageB == -1);
    CHECK(plus[0].text == "Bob 789" && plus[0].pageB == 1 && plus[0].pageA == -1);
  }
  CHECK(ops(c, ' ').size() == 4);
  // Inserted page.
  auto ins = lines("Bob 456");
  CHECK(ins->insertBlankPage(1, 612, 792));
  CHECK(ins->addText(1, {72, 700}, "Inserted page", 14, {0, 0, 0, 255}));
  ins = roundTrip(*ins);
  auto i = compareText(*a, *ins);
  CHECK(ops(i, '-').empty() && ops(i, '+').size() == 1);
  if (ops(i, '+').size() == 1) CHECK(ops(i, '+')[0].text == "Inserted page" && ops(i, '+')[0].pageB == 1);
  for (const auto& l : ops(i, ' '))
    if (l.text == "last page") CHECK(l.pageA == 2 && l.pageB == 3);
}

// --------------------------------------------------------------- applyTransform
TEST(apply_transform_helper) {
  auto d = makeTextDoc(2);
  std::string err;
  size_t seen = 0;
  auto same = applyTransform(*d, [&](const Bytes& in, const std::string& pw, Bytes* out, std::string*) {
    seen = in.size();
    CHECK(pw.empty());
    *out = in;
    return true;
  }, &err);
  CHECK(same && same->pageCount() == 2 && seen > 0 && same->pageText(1) == d->pageText(1));
  auto fail = applyTransform(*d, [](const Bytes&, const std::string&, Bytes*, std::string* e) {
    *e = "nope";
    return false;
  }, &err);
  CHECK(!fail && err == "nope");
  err.clear();
  auto junk = applyTransform(*d, [](const Bytes&, const std::string&, Bytes* out, std::string*) {
    *out = {'x', 'y'};
    return true;
  }, &err);
  CHECK(!junk && !err.empty());
  // The password is passed through and used to reopen.
  auto enc = encryptedCopy(*d, "pw123");
  CHECK(enc);
  if (!enc) return;
  std::string gotPw;
  auto e2 = applyTransform(*enc, [&](const Bytes& in, const std::string& pw, Bytes* out, std::string*) {
    gotPw = pw;
    *out = in;
    return true;
  }, &err);
  CHECK(gotPw == "pw123" && e2 && e2->isEncrypted() && e2->pageCount() == 2);
}

// --------------------------------------------------------------- performance
TEST(performance_300_pages) {
  auto d = makeHeadingDoc(10);
  auto ten = d->clone();
  while (d->pageCount() < 300) d->importPages(*ten);
  d = roundTrip(*d);
  CHECK(d->pageCount() == 300);
  if (hasStructureSupport()) {
    auto t0 = std::chrono::steady_clock::now();
    AutotagReport rep;
    auto t = XF(*d, autotag(in, pw, AutotagOptions{}, out, &rep, e));
    double ms = msSince(t0);
    std::cout << "  autotag 300 pages: " << ms << " ms\n";
    CHECK(t && rep.pages == 300 && rep.headings == 600 && rep.paragraphs == 300);
    CHECK(ms < 5000);
  }
  auto t1 = std::chrono::steady_clock::now();
  auto hits = d->search("Hello World");
  double searchMs = msSince(t1);
  t1 = std::chrono::steady_clock::now();
  int n = 0;
  for (const auto& h : hits) n += d->redact(h.page, h.rects) > 0;
  double ms = msSince(t1);
  std::cout << "  search 300 pages: " << searchMs << " ms, redact 300 pages: " << ms << " ms\n";
  CHECK(n == 300);
  CHECK(ms < 5000);
}

// --------------------------------------------------------------- review fixes (redaction, diff)
static bool rawHas(const std::vector<uint8_t>& bytes, const std::string& s) {
  std::string hex, raw(bytes.begin(), bytes.end());
  for (unsigned char c : s) {
    char b[3];
    std::snprintf(b, sizeof b, "%02X", c);
    hex += b;
  }
  std::string lower = hex;
  for (char& c : lower) c = char(std::tolower(c));
  return has(raw, s) || has(raw, hex) || has(raw, lower);
}

TEST(redact_leaves_no_hidden_copies) {
  const std::string fx = "0 0 1 rg 0 0 300 60 re f 1 1 1 rg BT /F1 18 Tf 10 20 Td (SECRETFORM KEEPFORM) Tj ET";
  std::string pdf = buildPdf({
      "<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [8 0 R 9 0 R] /DA (/Helv 0 Tf 0 g) "
      "/DR << /Font << /Helv 6 0 R >> >> >> >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents [4 0 R 5 0 R] "
      "/Resources << /Font << /F1 6 0 R >> /XObject << /Fx 7 0 R >> >> "
      "/Annots [10 0 R 11 0 R 8 0 R 12 0 R] >>",
      stream("", "BT /F1 20 Tf 72 700 Td (SECRETONE KEEPONE) Tj ET q 1 0 0 1 72 500 cm /Fx Do Q"),
      stream("", "BT /F1 20 Tf 72 650 Td (SECRETSTREAM) Tj ET"),
      "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>",
      stream("/Type /XObject /Subtype /Form /BBox [0 0 300 60] /Resources << /Font << /F1 6 0 R >> >>", fx),
      "<< /Type /Annot /Subtype /Widget /FT /Tx /T (merged) /V (SECRETFIELD) /DV (SECRETDEFAULT) "
      "/Rect [300 300 450 320] /P 3 0 R /DA (/Helv 12 Tf 0 g) >>",
      "<< /FT /Tx /T (parent) /V (SECRETKID) /DA (/Helv 12 Tf 0 g) /Kids [12 0 R] >>",
      "<< /Type /Annot /Subtype /Text /Rect [72 200 92 220] /Contents (SECRETNOTE) /Popup 11 0 R >>",
      "<< /Type /Annot /Subtype /Popup /Rect [480 50 600 150] /Parent 10 0 R >>",
      "<< /Type /Annot /Subtype /Widget /Parent 9 0 R /Rect [300 250 450 270] /P 3 0 R >>",
  });
  auto d = Document::openMemory(std::vector<uint8_t>(pdf.begin(), pdf.end()));
  CHECK(d && d->annotations(0).size() == 4);
  if (!d) return;
  std::vector<RectF> rects{{60, 330, 460, 190}};
  for (const auto& h : d->search("SECRET")) rects.insert(rects.end(), h.rects.begin(), h.rects.end());
  CHECK(rects.size() == 4);  // the area + SECRETONE, SECRETSTREAM and SECRETFORM (in the form)
  CHECK(!d->needsFullSave());
  CHECK(d->redact(0, rects) > 0);
  CHECK(d->needsFullSave());
  auto bytes = d->saveToMemory(true);  // incremental asked: must still be a full rewrite
  CHECK(!bytes.empty() && !rawHas(bytes, "SECRET"));
  auto r = Document::openMemory(bytes);
  CHECK(r);
  if (!r) return;
  std::string t = r->pageText(0);
  CHECK(!has(t, "SECRET") && has(t, "KEEPONE") && has(t, "KEEPFORM"));
  CHECK(r->annotations(0).empty());  // note, its popup and both widgets
  for (const auto& f : r->formFields()) CHECK(f.value.empty());
  // The form's other content survives (its blue box), only the word is covered.
  CHECK(colorNear(pixelAtPage(*r, 0, {350, 505}), {0, 0, 255, 255}, 30));
  auto keep = r->search("KEEPFORM");
  CHECK(keep.size() == 1 && !keep.empty() && keep[0].rects[0].left > 150);
}

// A note's popup goes with the note even when only the note is under the box.
TEST(redact_removes_popup_of_removed_note) {
  std::string pdf = buildPdf({
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Annots [4 0 R 5 0 R 6 0 R] >>",
      "<< /Type /Annot /Subtype /Text /Rect [72 700 92 720] /Contents (SECRETNOTE) /Popup 5 0 R >>",
      "<< /Type /Annot /Subtype /Popup /Rect [300 500 450 600] /Parent 4 0 R >>",
      "<< /Type /Annot /Subtype /Text /Rect [72 100 92 120] /Contents (Other note) >>",
  });
  auto d = Document::openMemory(std::vector<uint8_t>(pdf.begin(), pdf.end()));
  CHECK(d && d->redact(0, {{60, 730, 100, 690}}) == 2);
  auto bytes = d->saveToMemory();
  CHECK(!rawHas(bytes, "SECRETNOTE"));
  auto r = Document::openMemory(bytes);
  auto a = r->annotations(0);
  CHECK(a.size() == 1 && !a.empty() && a[0].contents == "Other note");
}

// Pages of `lines` at 12 pt, built directly as PDF (fast for big documents).
static std::unique_ptr<Document> linesPdf(const std::vector<std::vector<std::string>>& pages) {
  std::vector<std::string> objs{"<< /Type /Catalog /Pages 2 0 R >>", "",
                                "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"};
  std::string kids;
  for (const auto& lines : pages) {
    std::string c;
    for (size_t i = 0; i < lines.size(); ++i)
      c += "BT /F1 12 Tf 72 " + std::to_string(760 - int(i) * 14) + " Td (" + lines[i] + ") Tj ET\n";
    size_t n = objs.size() + 1;
    kids += std::to_string(n) + " 0 R ";
    objs.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font "
                   "<< /F1 3 0 R >> >> /Contents " + std::to_string(n + 1) + " 0 R >>");
    objs.push_back(stream("", c));
  }
  objs[1] = "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pages.size()) + " >>";
  std::string pdf = buildPdf(objs);
  return Document::openMemory(std::vector<uint8_t>(pdf.begin(), pdf.end()));
}

TEST(compare_text_large_documents) {
  // 110 pages x 40 lines: too big for the LCS table, so the bounded Myers diff runs.
  std::vector<std::vector<std::string>> pa(110);
  for (int p = 0; p < 110; ++p)
    for (int l = 0; l < 40; ++l) pa[p].push_back("Line " + std::to_string(l) + " of page " + std::to_string(p));
  auto pb = pa;
  pb[10][5] = "Changed line";
  pb[50].erase(pb[50].begin() + 3);
  pb[80].insert(pb[80].begin() + 7, "Inserted line");
  auto a = linesPdf(pa), b = linesPdf(pb);
  CHECK(a && b);
  if (!a || !b) return;
  auto t0 = std::chrono::steady_clock::now();
  auto diff = compareText(*a, *b);
  std::cout << "  compare 4400 lines: " << msSince(t0) << " ms\n";
  std::vector<std::string> ra, rb, minus, plus;
  for (const auto& l : diff) {
    if (l.op != '+') ra.push_back(l.text);
    if (l.op != '-') rb.push_back(l.text);
    if (l.op == '-') minus.push_back(l.text);
    if (l.op == '+') plus.push_back(l.text);
  }
  CHECK(ra.size() == 4400 && rb.size() == 4400 && ra[405] == "Line 5 of page 10");
  CHECK(minus.size() == 2 && plus.size() == 2);
  if (minus.size() == 2 && plus.size() == 2) {
    CHECK(minus[0] == "Line 5 of page 10" && minus[1] == "Line 3 of page 50");
    CHECK(plus[0] == "Changed line" && plus[1] == "Inserted line");
  }
  for (const auto& l : diff)
    if (l.text == "Inserted line") CHECK(l.pageB == 80 && l.pageA == -1);
  // Completely different documents: beyond the edit bound, reported coarsely, no throw.
  std::vector<std::vector<std::string>> pc(110);
  for (int p = 0; p < 110; ++p)
    for (int l = 0; l < 40; ++l) pc[p].push_back("Other " + std::to_string(p * 40 + l));
  auto c = linesPdf(pc);
  auto coarse = compareText(*a, *c);
  size_t m = 0, pl = 0;
  for (const auto& l : coarse) m += l.op == '-', pl += l.op == '+';
  CHECK(coarse.size() == 8800 && m == 4400 && pl == 4400);
}

TEST(is_tagged_release_page_attachment_size) {
  auto d = makeHeadingDoc(2);
  CHECK(!d->isTagged());
  if (hasStructureSupport()) {
    AutotagReport rep;
    auto t = XF(*d, autotag(in, pw, AutotagOptions{}, out, &rep, e));
    CHECK(t && t->isTagged());
  }
  std::string before = d->pageText(1);
  d->releasePage(1);
  d->releasePage(7);  // not loaded / out of range: no-op
  CHECK(d->pageText(1) == before && !before.empty());
  CHECK(d->addAttachment("b.bin", std::vector<uint8_t>(5000, 7)) && d->addAttachment("a.txt", {}));
  auto r = roundTrip(*d);
  auto list = r->attachments();
  CHECK(list.size() == 2);
  for (const auto& a : list) CHECK((a.name == "a.txt" && a.size == 0) || (a.name == "b.bin" && a.size == 5000));
}

// --------------------------------------------------------------- review fixes (structure.cpp)
#include <fpdf_edit.h>

static Bytes toBytes(const std::string& s) { return Bytes(s.begin(), s.end()); }
static std::string toStr(const Bytes& b) { return std::string(b.begin(), b.end()); }
static float leftOf(Document& d, const std::string& word) {
  auto h = d.search(word);
  return h.empty() || h[0].rects.empty() ? -1.f : h[0].rects[0].left;
}

// Hidden layers: content removed, state kept, text positions kept (font metrics), OCMDs,
// annotations and form XObjects handled; unknown widths keep the content and the layers.
TEST(sanitize_hidden_layers_exact) {
  NEED_QPDF
  std::string widths;
  for (int i = 0; i < 26; ++i) widths += "500 ";
  auto build = [&](const std::string& content) {
    return toBytes(buildPdf({
        "<< /Type /Catalog /Pages 2 0 R /OCProperties << /OCGs [6 0 R 7 0 R] "
        "/D << /BaseState /OFF /ON [7 0 R] >> >> >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 4 0 R "
        "/F2 5 0 R /F3 9 0 R >> /Properties << /L1 6 0 R /L2 7 0 R /M1 8 0 R >> "
        "/XObject << /Fx 10 0 R >> >> /Contents 11 0 R /Annots [12 0 R] >>",
        "<< /Type /Font /Subtype /Type1 /BaseFont /Courier >>",
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /FirstChar 65 /LastChar 90 "
        "/Widths [" + widths + "] >>",
        "<< /Type /OCG /Name (Secret) >>",
        "<< /Type /OCG /Name (Shown) >>",
        "<< /Type /OCMD /OCGs [7 0 R] /P /AllOff >>",
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
        stream("/Type /XObject /Subtype /Form /BBox [0 0 100 100] /Resources << /Properties "
               "<< /L1 6 0 R >> >>",
               "/OC /L1 BDC 1 0 0 rg 0 0 100 100 re f EMC"),
        stream("", content),
        "<< /Type /Annot /Subtype /Square /Rect [400 100 450 150] /C [1 0 0] /OC 6 0 R >>",
    }));
  };
  const std::string safe =
      "BT /F1 20 Tf 72 700 Td /OC /L1 BDC (HID) Tj EMC (VIA) Tj ET\n"
      "BT /F2 20 Tf 72 650 Td /OC /M1 BDC [(HID) -200 (X)] TJ EMC (VIB) Tj ET\n"
      "BT /F1 20 Tf 20 TL 72 600 Td /OC /L1 BDC 2 Tc (HQ) ' EMC (VIC) Tj ET\n"
      "BT /F1 20 Tf 72 500 Td /OC /L2 BDC (ONL) Tj EMC ET\n"
      "/OC /L1 BDC q 0 0 1 rg 0 0 612 792 re W n EMC 300 300 50 50 re f Q\n"
      "q 1 0 0 1 300 500 cm /Fx Do Q";
  Bytes in = build(safe), out;
  SanitizeReport rep;
  std::string err;
  CHECK(sanitize(in, {}, SanitizeOptions{}, &out, &rep, &err));
  auto a = Document::openMemory(in), b = Document::openMemory(out);
  CHECK(a && b);
  if (!a || !b) return;
  CHECK(rep.keptUnsafe == 0 && rep.layers >= 6);  // 4 sequences, the form's, the annotation, OCGs
  for (const char* w : {"VIA", "VIB", "VIC", "ONL"}) {
    CHECK(leftOf(*b, w) > 0);
    CHECK(std::fabs(leftOf(*a, w) - leftOf(*b, w)) < 0.5f);
  }
  CHECK(!has(b->pageText(0), "HID") && !has(b->pageText(0), "HQ"));
  CHECK(countAnnot(b->annotations(0), AnnotType::Square) == 0);
  // Same picture without /OCProperties: the hidden red form content and texts are gone, the
  // colour set inside the hidden sequence still applies.
  CHECK(pixelDiff(a->renderPage(0, 1.f, false, false), b->renderPage(0, 1.f, false, false)) == 0);
  CHECK(colorNear(pixelAtPage(*b, 0, {325, 325}), {0, 0, 255, 255}));
  CHECK(colorNear(pixelAtPage(*b, 0, {350, 550}), {255, 255, 255, 255}));

  // Unknown glyph widths (standard Helvetica): the hidden text stays, still hidden.
  in = build("BT /F3 20 Tf 72 700 Td /OC /L1 BDC (HID) Tj EMC (VIS) Tj ET");
  SanitizeReport rep2;
  CHECK(sanitize(in, {}, SanitizeOptions{}, &out, &rep2, &err));
  a = Document::openMemory(in);
  b = Document::openMemory(out);
  CHECK(a && b && rep2.keptUnsafe >= 1);
  if (!a || !b) return;
  CHECK(std::fabs(leftOf(*a, "VIS") - leftOf(*b, "VIS")) < 0.5f);
  CHECK(pixelDiff(a->renderPage(0, 1.f, false, false), b->renderPage(0, 1.f, false, false)) == 0);
}

TEST(sanitize_javascript_chains_and_deep_fields) {
  NEED_QPDF
  Bytes in = toBytes(buildPdf({
      "<< /Type /Catalog /Pages 2 0 R /Outlines 6 0 R /OpenAction << /S /GoTo /D [3 0 R /Fit] "
      "/Next [<< /S /JavaScript /JS (app.alert\\(1\\)) >> << /S /Named /N /NextPage >>] >> >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 5 0 R /Annots [8 0 R] "
      "/AA << /O 9 0 R >> >>",
      "<< >>",
      stream("", "BT /F1 12 Tf 72 72 Td (x) Tj ET"),
      "<< /Type /Outlines /First 7 0 R /Last 7 0 R /Count 1 >>",
      "<< /Title (click) /Parent 6 0 R /A 9 0 R >>",
      "<< /Type /Annot /Subtype /Link /Rect [0 0 50 50] /A << /S /URI /URI (http://a.example/) "
      "/Next 9 0 R >> >>",
      "<< /S /JavaScript /JS (app.alert\\(2\\)) /Next << /S /JavaScript /JS (x) >> >>",
  }));
  Bytes out;
  SanitizeReport rep;
  std::string err;
  CHECK(sanitize(in, {}, SanitizeOptions{}, &out, &rep, &err));
  std::string s = toStr(out);
  CHECK(rep.javascript == 3);  // the OpenAction's script and the shared two-step chain
  CHECK(!has(s, "JavaScript") && !has(s, "app.alert"));
  CHECK(has(s, "/NextPage") && has(s, "a.example") && has(s, "/GoTo"));
  auto d = Document::openMemory(out);
  CHECK(d && d->outline().size() == 1);

  // 100,000 nested form fields: no stack overflow.
  std::vector<std::string> objs = {"<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [4 0 R] >> >>",
                                   "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
                                   "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>"};
  const int n = 100000;
  for (int i = 0; i < n; ++i)
    objs.push_back(i + 1 < n ? "<< /T (f) /Kids [" + std::to_string(i + 5) + " 0 R] /AA << >> >>"
                             : "<< /T (f) >>");
  in = toBytes(buildPdf(objs));
  CHECK(sanitize(in, {}, SanitizeOptions{}, &out, &rep, &err));
}

// Number of marks with an /MCID on a page object.
static int mcidMarks(FPDF_PAGEOBJECT o) {
  int n = 0;
  for (int i = 0; i < FPDFPageObj_CountMarks(o); ++i) {
    int v = -1;
    n += FPDFPageObjMark_GetParamIntValue(FPDFPageObj_GetMark(o, i), "MCID", &v) && v >= 0;
  }
  return n;
}

TEST(autotag_strips_stray_mcids) {
  NEED_QPDF
  Bytes in = toBytes(buildPdf({
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /StructParents 7 /Resources << "
      "/Font << /F1 4 0 R >> /Properties << /MC0 << /MCID 1 >> >> /XObject << /Fx 6 0 R >> >> "
      "/Contents 5 0 R >>",
      "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
      stream("", "/P <</MCID 0>> BDC BT /F1 12 Tf 72 700 Td (Hello) Tj ET EMC\n"
                 "/Span /MC0 BDC BT /F1 24 Tf 72 600 Td (Title) Tj ET EMC\n"
                 "q 1 0 0 1 72 400 cm /Fx Do Q"),
      stream("/Type /XObject /Subtype /Form /BBox [0 0 300 50] /StructParents 9 /Resources << "
             "/Font << /F1 4 0 R >> >>",
             "/Span <</MCID 2>> BDC BT /F1 12 Tf 0 10 Td (Inner) Tj ET EMC"),
  }));
  for (bool retag : {false, true}) {
    AutotagOptions opt;
    opt.retag = retag;
    Bytes out;
    AutotagReport rep;
    std::string err;
    CHECK(autotag(in, {}, opt, &out, &rep, &err));
    auto d = Document::openMemory(out);
    CHECK(d);
    if (!d) return;
    checkTags(*d, rep);
    CHECK(rep.markedContent == 3);
    FPDF_PAGE p = d->page(0);
    for (int i = 0; i < FPDFPage_CountObjects(p); ++i) {
      FPDF_PAGEOBJECT o = FPDFPage_GetObject(p, i);
      CHECK(mcidMarks(o) == 1);  // exactly ours
      if (FPDFPageObj_GetType(o) == FPDF_PAGEOBJ_FORM)
        for (int k = 0; k < FPDFFormObj_CountObjects(o); ++k)
          CHECK(mcidMarks(FPDFFormObj_GetObject(o, k)) == 0);
    }
    CHECK(!has(toStr(out), "/StructParents 9") && !has(toStr(out), "/StructParents 7"));
  }
}

TEST(edit_outline_in_place) {
  NEED_QPDF
  Bytes in = toBytes(buildPdf({
      "<< /Type /Catalog /Pages 2 0 R /Outlines 5 0 R >>",
      "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>",
      "<< /Type /Outlines /First 6 0 R /Last 8 0 R /Count 5 >>",
      "<< /Title (Web) /Parent 5 0 R /Next 7 0 R /C [1 0 0] /F 2 "
      "/A << /S /URI /URI (http://example.com/x) >> >>",
      "<< /Title (Ch1) /Parent 5 0 R /Prev 6 0 R /Next 8 0 R /First 9 0 R /Last 10 0 R /Count 2 "
      "/Dest [3 0 R /Fit] >>",
      "<< /Title (Ch2) /Parent 5 0 R /Prev 7 0 R /Dest [4 0 R /Fit] >>",
      "<< /Title (S1) /Parent 7 0 R /Next 10 0 R /Dest [3 0 R /XYZ null 500 null] >>",
      "<< /Title (S2) /Parent 7 0 R /Prev 9 0 R /Dest [4 0 R /XYZ null 400 null] >>",
  }));
  Bytes out;
  std::string err;
  auto ed = [&](OutlineEdit::Op op, std::vector<int> path, const std::string& t = {}, int page = 0) {
    OutlineEdit e;
    e.op = op;
    e.path = std::move(path);
    e.title = t;
    e.page = page;
    e.top = 300;
    bool ok = editOutline(in, {}, e, &out, &err);
    if (ok) in = out;
    return ok;
  };
  using Op = OutlineEdit::Op;
  CHECK(ed(Op::Rename, {0}, "Website"));
  std::string s = toStr(in);
  CHECK(has(s, "example.com/x") && has(s, "/URI") && has(s, "/F 2"));
  auto d = Document::openMemory(in);
  CHECK(d && d->outline().size() == 3 && d->outline()[0].title == "Website" &&
        d->outline()[0].page == -1);
  CHECK(ed(Op::Remove, {1, 0}));
  CHECK(has(toStr(in), "/Count 4") && has(toStr(in), "/Count 1"));
  CHECK(ed(Op::Insert, {1, 1}, "New", 1));
  CHECK(ed(Op::Insert, {3}, "End", 0));
  CHECK(!ed(Op::Insert, {5}, "Gap") && !ed(Op::Remove, {7}) && !ed(Op::Rename, {1, 9}, "x"));
  CHECK(!ed(Op::Insert, {0}, "Bad page", 9));
  d = Document::openMemory(in);
  CHECK(d);
  if (!d) return;
  auto o = d->outline();
  CHECK(o.size() == 4);
  if (o.size() != 4) return;
  CHECK(o[0].title == "Website" && o[1].title == "Ch1" && o[2].title == "Ch2" && o[3].title == "End");
  CHECK(o[1].children.size() == 2 && o[1].children[0].title == "S2" && o[1].children[1].title == "New");
  if (o[1].children.size() == 2)
    CHECK(o[1].children[1].page == 1 && std::fabs(o[1].children[1].top - 300) < 1);
  CHECK(has(toStr(in), "/Count 6") && has(toStr(in), "/Count 2"));
  CHECK(ed(Op::Remove, {1}));  // with its children
  d = Document::openMemory(in);
  CHECK(d && d->outline().size() == 3 && d->outline()[1].title == "Ch2" && has(toStr(in), "/Count 3"));
  CHECK(has(toStr(in), "example.com/x"));
  // writeOutline: an item without page gets no destination (was: page 1).
  std::vector<OutlineItem> items(1);
  items[0].title = "Link";
  CHECK(writeOutline(in, {}, items, &out, &err));
  d = Document::openMemory(out);
  CHECK(d && d->outline().size() == 1 && d->outline()[0].page == -1);
}

TEST(set_metadata_updates_xmp_and_label_style_0) {
  std::vector<PageLabelRange> rs;
  CHECK(parsePageLabelSpec("1:0:Cover", &rs) && rs.size() == 1 && rs[0].style == 0 &&
        rs[0].prefix == "Cover");
  NEED_QPDF
  const std::string xmp =
      "<?xpacket begin=\"\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?><x:xmpmeta xmlns:x=\"adobe:ns:meta/\">"
      "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
      "<rdf:Description rdf:about=\"\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
      "xmlns:pdf=\"http://ns.adobe.com/pdf/1.3/\" pdf:Producer=\"OldProd\">"
      "<dc:title><rdf:Alt><rdf:li xml:lang=\"x-default\">Old Title</rdf:li></rdf:Alt></dc:title>"
      "</rdf:Description></rdf:RDF></x:xmpmeta><?xpacket end=\"w\"?>";
  Bytes in = toBytes(buildPdf({
      "<< /Type /Catalog /Pages 2 0 R /Metadata 4 0 R >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>",
      stream("/Type /Metadata /Subtype /XML", xmp),
  }));
  Bytes out;
  std::string err;
  CHECK(setMetadata(in, {}, {{"Title", "New <Title>"}, {"Author", "Alice"}, {"Producer", ""}}, &out, &err));
  std::string s = toStr(out);
  CHECK(has(s, "New &lt;Title&gt;") && !has(s, "Old Title") && !has(s, "OldProd"));
  CHECK(has(s, "<dc:creator") && has(s, "Alice</rdf:li>") && has(s, "xmp:ModifyDate"));
  auto d = Document::openMemory(out);
  CHECK(d && d->metadata("Title") == "New <Title>");
  // A packet that binds dc to another prefix is not edited but dropped.
  std::string odd = xmp;
  odd.replace(odd.find("xmlns:dc="), 9, "xmlns:d1=");
  in = toBytes(buildPdf({
      "<< /Type /Catalog /Pages 2 0 R /Metadata 4 0 R >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>",
      stream("/Type /Metadata /Subtype /XML", odd),
  }));
  CHECK(setMetadata(in, {}, {{"Title", "T2"}}, &out, &err));
  CHECK(!has(toStr(out), "xmpmeta"));
}

// --------------------------------------------------------------- plugin loader
static bool libraryMapped(const std::string& path) {
#ifdef _WIN32
  int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
  std::wstring w(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], n);
  for (wchar_t& c : w)
    if (c == L'/') c = L'\\';
  return GetModuleHandleW(w.c_str()) != nullptr;
#else
  void* h = dlopen(path.c_str(), RTLD_NOW | RTLD_NOLOAD);
  if (h) dlclose(h);
  return h != nullptr;
#endif
}

static void setPluginPath(const char* v) {
#ifdef _WIN32
  _putenv_s("EASYPDF_PLUGIN_PATH", v ? v : "");
#else
  if (v) setenv("EASYPDF_PLUGIN_PATH", v, 1);
  else unsetenv("EASYPDF_PLUGIN_PATH");
#endif
}

// The plugin store: its list, the hash, putting a plugin in place, replacing and removing it,
// and changes that wait for a restart (all in a scratch folder set by EASYPDF_PLUGIN_PATH).
TEST(plugin_store_folder_changes) {
  namespace st = easypdf::store;
  std::vector<st::Archive> list;
  std::string err;
  const std::string h(64, 'a');
  CHECK(st::parseManifest("# list\n\nocr  EasyPdfEditor-plugin-ocr.zip 12 " + h + "\r\nxfa x.zip 3 " + h + "\n", &list,
                          &err) &&
        list.size() == 2 && list[0].plugin == "ocr" && list[0].size == 12 && list[1].file == "x.zip");
  CHECK(!st::parseManifest("ocr ../evil.zip 12 " + h + "\n", &list, &err) && list.empty() &&
        err.find("line 1") != std::string::npos);
  CHECK(!st::parseManifest("ocr a.zip 12 ABC\n", &list, &err));
  CHECK(!st::parseManifest("../x a.zip 12 " + h + "\n", &list, &err));
  for (const char* bad : {"ocr a.exe", "ocr a:b.zip", "ocr .zip", "ocr x.remove", "o.c a.zip"})
    CHECK(!st::parseManifest(std::string(bad) + " 12 " + h + "\n", &list, &err));
  CHECK(st::url("a.zip").find("/releases/download/v") != std::string::npos || std::getenv("EASYPDF_PLUGIN_URL"));
  CHECK(!st::download("http://example.com/a.zip", "nothing.zip", nullptr, &err) &&
        err == "only https downloads are allowed");

  const char* old = std::getenv("EASYPDF_PLUGIN_PATH");
  const std::string saved = old ? old : "";
  setPluginPath("test-store");
  const std::string dir = st::installDir();
  CHECK(dir.size() > 11 && dir.compare(dir.size() - 11, 11, "/test-store") == 0);
  auto put = [](const std::string& p, const std::string& text) {
    fileio::writeAll(p, std::vector<uint8_t>(text.begin(), text.end()));
  };
  auto exists = [](const std::string& p) {
    FILE* f = fileio::open(p, "rb");
    if (f) std::fclose(f);
    return f != nullptr;
  };
  std::string hex;
  put(dir + "/abc.txt", "abc");
  CHECK(st::fileSha256(dir + "/abc.txt", &hex) &&
        hex == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  fileio::remove(dir + "/abc.txt");

  std::string stage = st::stagingDir("zz");
  CHECK(!stage.empty());
  put(stage + "/a.txt", "one");
  bool later = true;
  CHECK(st::commit("zz", "rec1\n", &later, &err) && !later);
  CHECK(exists(dir + "/zz/a.txt") && st::installedRecord("zz") == "rec1\n" && st::installedSize("zz") >= 3 &&
        !st::pendingRestart("zz"));
  put(dir + "/abc2.txt", "kept");
  stage = st::stagingDir("zz");  // an update replaces the whole folder
  put(stage + "/b.txt", "two");
  CHECK(st::commit("zz", "rec2\n", &later, &err) && !later);
  CHECK(!exists(dir + "/zz/a.txt") && exists(dir + "/zz/b.txt") && st::installedRecord("zz") == "rec2\n");

  // Waiting for a restart: a finished staging is swapped in, an unfinished one thrown away.
  fileio::makeDir(dir + "/.easypdf-pending");
  fileio::makeDir(dir + "/.easypdf-pending/zz");
  put(dir + "/.easypdf-pending/zz/c.txt", "three");
  put(dir + "/.easypdf-pending/zz/.package", "rec3\n");
  fileio::makeDir(dir + "/.easypdf-pending/yy");
  put(dir + "/.easypdf-pending/yy/half.txt", "x");
  CHECK(st::pendingRestart("zz") && !st::pendingRestart("yy"));
  st::applyPendingPluginChanges();
  CHECK(exists(dir + "/zz/c.txt") && !exists(dir + "/zz/b.txt") && !exists(dir + "/yy/half.txt") &&
        !exists(dir + "/.easypdf-pending/yy/half.txt") && st::installedRecord("zz") == "rec3\n");
  fileio::makeDir(dir + "/.easypdf-pending");
  put(dir + "/.easypdf-pending/zz.remove", "1");
  put(dir + "/.easypdf-pending/.remove", "1");  // no name: must not empty the plugins folder
  st::applyPendingPluginChanges();
  CHECK(!exists(dir + "/zz/c.txt") && !exists(dir + "/.easypdf-pending/zz.remove") && exists(dir + "/abc2.txt"));

  stage = st::stagingDir("zz");
  put(stage + "/d.txt", "four");
  CHECK(st::commit("zz", "rec4\n", &later, &err));
  CHECK(st::remove("zz", &later, &err) && !later && !exists(dir + "/zz/d.txt") && st::installedSize("zz") == 0);
  fileio::remove(dir + "/abc2.txt");
  setPluginPath(old ? saved.c_str() : nullptr);
}

// Libraries that are not usable plugins are unloaded again; a relative EASYPDF_PLUGIN_PATH entry
// is taken from the current folder (the build folder: <build>/test-plugins, see CMakeLists.txt);
// a missing plugin's message says how to add it.
TEST(plugin_loader_rejects_and_unloads) {
  const char* old = std::getenv("EASYPDF_PLUGIN_PATH");
  const std::string saved = old ? old : "";
  setPluginPath("test-plugins");
  const std::vector<std::string> dirs = pluginSearchDirs();
  CHECK(!dirs.empty() && dirs[0].size() > 13 && dirs[0].compare(dirs[0].size() - 13, 13, "/test-plugins") == 0);
#ifdef _WIN32
  CHECK(dirs.size() > 0 && dirs[0].size() > 2 && dirs[0][1] == ':');
  const std::string pre = "/easypdf-", suf = ".dll";
#else
  CHECK(!dirs.empty() && dirs[0][0] == '/');
  const std::string pre = "/libeasypdf-", suf = ".so";
#endif
  if (!pluginAvailable("noentry") || !pluginAvailable("badabi")) {
    std::cout << "  (skipped: test-plugins not found in the current folder)\n";
    setPluginPath(old ? saved.c_str() : nullptr);
    return;
  }
  std::string err;
  CHECK(!loadPlugin("noentry", &err) && err.find("is not an EasyPdf plugin") != std::string::npos);
  CHECK(!libraryMapped(dirs[0] + "/noentry" + pre + "noentry" + suf));
  err.clear();
  CHECK(!loadPlugin("badabi", &err) && err.find("another plugin version") != std::string::npos);
  CHECK(!libraryMapped(dirs[0] + "/badabi" + pre + "badabi" + suf));
  CHECK(!loadPlugin("badabi", &err) && !pluginHost("badabi"));  // a second try fails the same way
  err.clear();
  CHECK(!loadPlugin("nosuchplugin", &err));
  CHECK(err.find("plugin \"nosuchplugin\" is not installed: unpack EasyPdfEditor-") == 0);
  CHECK(err.find("-plugin-nosuchplugin-") != std::string::npos && err.find("nosuchplugin)") != std::string::npos);
  CHECK(err.find('\n') == std::string::npos);
  const PluginPackage pk = pluginPackage("ocr");
  CHECK(pk.archive.find("EasyPdfEditor-") == 0 && pk.archive.find("-plugin-ocr-") != std::string::npos);
  CHECK(!pk.into.empty() && pk.adds.find("plugins") != std::string::npos &&
        pk.adds.compare(pk.adds.size() - 3, 3, "ocr") == 0);
  setPluginPath(old ? saved.c_str() : nullptr);
}

// --------------------------------------------------------------- OCR (plugin)
// Characters of `ref` (white space ignored) that OCR got wrong, as a share of all of them:
// edit distance / length.
static double charErrorRate(const std::string& ref, const std::string& hyp) {
  auto strip = [](const std::string& s) {
    std::u16string u = utf8ToUtf16(s), o;
    for (char16_t c : u)
      if (c != ' ' && c != '\n' && c != '\r' && c != '\t' && c != '\f') o += c;
    return o;
  };
  std::u16string a = strip(ref), b = strip(hyp);
  std::vector<size_t> prev(b.size() + 1), cur(b.size() + 1);
  for (size_t j = 0; j <= b.size(); ++j) prev[j] = j;
  for (size_t i = 1; i <= a.size(); ++i) {
    cur[0] = i;
    for (size_t j = 1; j <= b.size(); ++j)
      cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] != b[j - 1] ? 1 : 0)});
    prev.swap(cur);
  }
  return a.empty() ? 0.0 : double(prev[b.size()]) / a.size();
}

// A "scanned" document: text pages rendered at 200 dpi and put back as images only.
static std::unique_ptr<Document> scannedDoc(const std::vector<std::vector<std::string>>& pages,
                                            const std::string& font) {
  auto src = Document::createNew();
  for (size_t p = 0; p < pages.size(); ++p) {
    src->insertBlankPage(int(p), 595, 842);
    float y = 760;
    for (const auto& line : pages[p]) {
      src->addText(int(p), {72, y}, line, 16, {0, 0, 0, 255}, font);
      // Reopen after each line: two subsets of one font added in one session share a
      // font resource when saved (pdfium matches fonts by base name), garbling the second.
      src = Document::openMemory(src->saveToMemory());
      y -= 30;
    }
  }
  auto scan = Document::createNew();
  for (int p = 0; p < src->pageCount(); ++p) {
    Image img = src->renderPage(p, 200.f / 72.f, false, false);
    scan->insertBlankPage(p, 595, 842);
    scan->addImage(p, {0, 842, 595, 0}, img);
  }
  return Document::openMemory(scan->saveToMemory());
}

TEST(ocr_text_layer) {
  NEED_QPDF
  if (!ocrAvailable()) {
    std::cout << "  (skipped: OCR plugin not found; set EASYPDF_PLUGIN_PATH)\n";
    return;
  }
  std::string err;
  std::string langs = ocrLanguages(&err);
  CHECK(langs.find("en") != std::string::npos);
  const std::string font = cjkFont();
  std::vector<std::vector<std::string>> pages = {
      {"Hello World from the scanner", "Alice 123 ordered 42 apples on 2026-12-16",
       "The quick brown fox jumps over the lazy dog"}};
  if (!font.empty()) pages.push_back({"在城市的东边有一座安静的公园", "图书馆每天上午九点开门", "Hello World 是第一个例子"});
  auto scan = scannedDoc(pages, font);
  CHECK(scan && scan->charCount(0) == 0);
  Image before = scan->renderPage(0, 1.f);

  OcrOptions o;
  int calls = 0;
  o.progress = [&](int done, int total) { ++calls; return done <= total; };
  OcrReport rep;
  Bytes undo;
  auto t0 = std::chrono::steady_clock::now();
  auto d = ocrPages(*scan, o, &rep, &undo, &err);
  double ms = msSince(t0);
  CHECK(d != nullptr);
  if (!d) {
    std::cerr << "  ocr: " << err << "\n";
    return;
  }
  std::cout << "  OCR of " << scan->pageCount() << " page(s): " << int(ms) << " ms, " << rep.words << " words\n";
  CHECK(rep.recognised == scan->pageCount() && rep.skipped == 0 && rep.words > 10);
  CHECK(calls > 2 && !undo.empty());
  // Searchable, and the found text sits where the words are on the page.
  auto hits = d->search("Hello World");
  CHECK(!hits.empty() && hits[0].page == 0);
  if (!hits.empty() && !hits[0].rects.empty()) {
    RectF r = hits[0].rects[0];
    CHECK(std::fabs(r.left - 72) < 8 && r.bottom > 752 && r.bottom < 768 && r.top > 768 && r.top < 785);
  }
  CHECK(!d->search("Alice 123").empty());
  CHECK(!d->search("lazy dog", false, true).empty());
  std::string ref, got;
  for (size_t p = 0; p < pages.size(); ++p) {
    for (const auto& l : pages[p]) ref += l + "\n";
    got += d->pageText(int(p));
  }
  double cer = charErrorRate(ref, got);
  std::cout << "  character error rate " << cer * 100 << " %\n";
  if (cer >= 0.03) std::cout << got << "\n";
  CHECK(cer < 0.03);
  if (pages.size() > 1) {
    CHECK(!d->search("安静的公园").empty());
    CHECK(!d->search("Hello World 是").empty() || !d->search("Hello World是").empty());
  }
  // Invisible: the page looks exactly as before.
  Image after = d->renderPage(0, 1.f);
  CHECK(after.pixels == before.pixels);
  // Pages with text are skipped unless forced; cancel stops without a result.
  OcrOptions again;
  CHECK(!ocrPages(*d, again, &rep, nullptr, &err) && rep.skipped == d->pageCount());
  OcrOptions stop;
  stop.progress = [](int, int) { return false; };
  CHECK(!ocrPages(*scan, stop, nullptr, nullptr, &err) && err == "cancelled");
  // An exception out of a run (here from the progress callback; in real life bad_alloc while
  // rendering) leaves the shared plugin host as it was and closes the engine: later runs work.
  {
    EpHost* host = pluginHost("ocr");
    const auto prog = host->progress;
    void* ctx = host->ctx;
    OcrOptions boom;
    boom.progress = [](int, int) -> bool { throw std::runtime_error("boom"); };
    bool threw = false;
    try {
      ocrPages(*scan, boom, nullptr, nullptr, &err);
    } catch (const std::runtime_error&) {
      threw = true;
    }
    CHECK(threw && host->progress == prog && host->ctx == ctx);
  }
  // OCR to text, one page, forced.
  OcrOptions one;
  one.pages = {0};
  one.force = true;
  one.lang = "en";
  std::vector<OcrPageResult> res;
  CHECK(ocrRecognize(*d, one, &res, &err) && res.size() == 1);
  std::string text = ocrResultText(res);
  CHECK(text.find("Hello World") != std::string::npos && text.find("lazy dog") != std::string::npos);
  CHECK(text.find("Alice 123") < text.find("quick brown"));  // reading order
  // A rotated page: the text layer follows the displayed orientation.
  auto rot = scannedDoc({pages[0]}, font);
  rot->rotatePage(0, 1);
  auto rd = ocrPages(*rot, o, &rep, nullptr, &err);
  CHECK(rd && !rd->search("quick brown fox").empty());
  if (rd) {
    auto h = rd->search("Hello");
    CHECK(!h.empty());
    if (!h.empty() && !h[0].rects.empty()) {  // same place as on the unrotated page
      RectF r = h[0].rects[0];
      CHECK(std::fabs(r.left - 72) < 8 && r.bottom > 752 && r.bottom < 768 && r.width() > r.height());
    }
  }
}

// A larger model pack (plugins/ocr-small), read by the same plugin; a missing one is an error.
TEST(ocr_model_pack) {
  NEED_QPDF
  if (!ocrAvailable()) {
    std::cout << "  (skipped: OCR plugin not found; set EASYPDF_PLUGIN_PATH)\n";
    return;
  }
  std::string err;
  OcrOptions bad;
  bad.model = "no-such";
  std::vector<OcrPageResult> res;
  auto doc = scannedDoc({{"Hello World from the scanner"}}, cjkFont());
  CHECK(!ocrRecognize(*doc, bad, &res, &err) && err.find("no-such") != std::string::npos);
  if (ocrModelDir("small").empty()) {
    std::cout << "  (skipped: no plugins/ocr-small)\n";
    return;
  }
  const std::string font = cjkFont();
  std::vector<std::vector<std::string>> pages = {{"The quick brown fox jumps over the lazy dog", "Alice 123 ordered 42 apples"}};
  if (!font.empty()) pages[0].push_back("臺灣的夏天很長，午後常有雷陣雨");  // Traditional Chinese
  auto scan = scannedDoc(pages, font);
  OcrOptions o;
  o.model = "small";
  auto t0 = std::chrono::steady_clock::now();
  CHECK(ocrRecognize(*scan, o, &res, &err) && res.size() == 1);
  std::string ref;
  for (const auto& l : pages[0]) ref += l + "\n";
  const double cer = charErrorRate(ref, ocrResultText(res));
  std::cout << "  small model: " << int(msSince(t0)) << " ms, character error rate " << cer * 100 << " %\n";
  if (!err.empty() && res.empty()) std::cerr << "  ocr: " << err << "\n";
  CHECK(cer < 0.03);
  OcrOptions blank;  // no language given: Chinese + English, as without a model
  blank.lang.clear();
  blank.model = "small";
  CHECK(ocrRecognize(*scan, blank, &res, &err) && res.size() == 1);
}

TEST(xfa_data_path_and_datasets) {
  using V = std::vector<std::string>;
  CHECK(xfaDataPath("form1[0].#subform[0].Name[0]") == (V{"form1#0", "Name#0"}));
  CHECK(xfaDataPath("form1[0].Page1[0].Item[2]") == (V{"form1#0", "Page1#0", "Item#2"}));
  CHECK(xfaDataPath("Plain") == (V{"Plain#0"}));
  // A dynamic form: export, replace the data with bare XML (entities, non-ASCII), export again.
  const std::string xdp =
      "<xdp:xdp xmlns:xdp=\"http://ns.adobe.com/xdp/\"><template xmlns=\"http://www.xfa.org/schema/xfa-template/3.3/\">"
      "<subform name=\"form1\"><field name=\"Name\"/></subform></template><xfa:datasets "
      "xmlns:xfa=\"http://www.xfa.org/schema/xfa-data/1.0/\"><xfa:data><form1><Name>Alice 123</Name></form1>"
      "</xfa:data></xfa:datasets></xdp:xdp>";
  const std::string pdf = buildPdf({"<</Type/Catalog/Pages 2 0 R/AcroForm 4 0 R/NeedsRendering true>>",
                                    "<</Type/Pages/Kids[3 0 R]/Count 1>>",
                                    "<</Type/Page/Parent 2 0 R/MediaBox[0 0 612 792]>>",
                                    "<</Fields[]/XFA 5 0 R>>",
                                    "<</Length " + std::to_string(xdp.size()) + ">>stream\n" + xdp + "\nendstream"});
  const Bytes in(pdf.begin(), pdf.end());
  XfaInfo info;
  std::string xml, err;
  if (!xfaInfo(in, "", &info, &err) && err.find("qpdf") != std::string::npos) return;  // built without qpdf
  CHECK(info.kind == XfaKind::Dynamic && info.needsRendering && info.acroFields == 0);
  CHECK(exportXfaData(in, "", &xml) && xml.find("Alice 123") != std::string::npos);
  Bytes out;
  XfaImportReport rep;
  CHECK(importXfaData(in, "", "<form1><Name>Bob &amp; 456 \xE4\xB8\xAD</Name></form1>", &out, &rep, &err));
  CHECK(rep.fieldsSet == 0);
  CHECK(exportXfaData(out, "", &xml) && xml.find("Bob &amp; 456 \xE4\xB8\xAD") != std::string::npos &&
        xml.find("Alice") == std::string::npos);
  CHECK(!removeXfa(in, "", &out, &err));  // nothing would be left of a dynamic form
  CHECK(!importXfaData(in, "", "<form1><Name>x</Nam", &out, nullptr, &err) && !err.empty());
  // Deeply nested data is refused, not a crash.
  std::string deep;
  for (int i = 0; i < 100000; ++i) deep += "<a>";
  CHECK(!importXfaData(in, "", deep, &out, nullptr, &err));
}

// Two text objects added with the same TrueType file get two different subsets. Each must
// keep its own glyphs after save and reload (they used to share one font name, and the
// second line drew with the first subset's glyphs).
TEST(add_text_same_font_twice) {
  const std::string font = cjkFont();
  if (font.empty()) return;
  auto d = Document::createNew();
  CHECK(d->insertBlankPage(0, 612, 792));
  CHECK(d->addText(0, {72, 700}, "Hello World", 24, {0, 0, 0, 255}, font));
  CHECK(d->addText(0, {72, 600}, "Alice 123", 24, {0, 0, 0, 255}, font));
  auto r = Document::openMemory(d->saveToMemory());
  CHECK(r);
  if (!r) return;
  const std::string text = r->pageText(0);
  CHECK(has(text, "Hello World"));
  CHECK(has(text, "Alice 123"));
  // The second line is drawn: dark pixels where it sits (page y 600 -> image row 192 at 1x).
  Image img = r->renderPage(0, 1.f);
  int dark = 0;
  for (int y = 170; y < 200; ++y)
    for (int x = 72; x < 260; ++x) dark += pixel(img, x, y).r < 128;
  CHECK(dark > 150);
  // Glyph shapes match a fresh single-line document with the same text.
  auto one = Document::createNew();
  CHECK(one->insertBlankPage(0, 612, 792));
  CHECK(one->addText(0, {72, 600}, "Alice 123", 24, {0, 0, 0, 255}, font));
  auto ro = Document::openMemory(one->saveToMemory());
  Image ref = ro->renderPage(0, 1.f);
  int diff = 0;
  for (int y = 170; y < 200; ++y)
    for (int x = 72; x < 260; ++x) diff += (pixel(img, x, y).r < 128) != (pixel(ref, x, y).r < 128);
  CHECK(diff < 20);
}

// --------------------------------------------------------------- annotation properties (0.5)
static bool nearly(float a, float b, float tol = 0.05f) { return std::abs(a - b) <= tol; }
static bool sameRect(RectF a, RectF b, float tol = 0.05f) {
  a = a.normalized(), b = b.normalized();
  return nearly(a.left, b.left, tol) && nearly(a.right, b.right, tol) && nearly(a.top, b.top, tol) &&
         nearly(a.bottom, b.bottom, tol);
}
static bool sameColor(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }
// Every field the kind has, as written (rect too, unless skipRect).
static bool sameProps(const AnnotProps& a, const AnnotProps& b, bool skipRect = false) {
  bool ok = a.type == b.type && a.isTextBox == b.isTextBox && a.fields == b.fields;
  const uint32_t f = a.fields;
  if (f & kFieldColor) ok &= sameColor(a.color, b.color);
  if (f & kFieldFill) ok &= a.fill.a == b.fill.a && (a.fill.a == 0 || sameColor(a.fill, b.fill));
  if (f & kFieldOpacity) ok &= nearly(a.opacity, b.opacity, 0.01f);
  if (f & kFieldWidth) ok &= nearly(a.width, b.width, 0.01f);
  if (f & kFieldLineStyle) ok &= a.lineStyle == b.lineStyle;
  if (f & kFieldLineEnds) ok &= a.startEnd == b.startEnd && a.endEnd == b.endEnd && a.isArrow == b.isArrow;
  if (f & kFieldText) ok &= a.text == b.text;
  if (f & kFieldFont) ok &= nearly(a.fontSize, b.fontSize, 0.01f) && a.fontFile == b.fontFile;
  if (f & kFieldRotation) ok &= nearly(a.rotation, b.rotation, 0.01f);
  if (f & kFieldStamp) ok &= a.shape == b.shape && a.ringText == b.ringText && a.subText == b.subText;
  if (!skipRect) ok &= sameRect(a.rect, b.rect);
  ok &= a.strokes.size() == b.strokes.size() && a.quads.size() == b.quads.size();
  for (size_t i = 0; ok && i < a.strokes.size(); ++i) {
    ok &= a.strokes[i].size() == b.strokes[i].size();
    for (size_t j = 0; ok && j < a.strokes[i].size(); ++j)
      ok &= nearly(a.strokes[i][j].x, b.strokes[i][j].x) && nearly(a.strokes[i][j].y, b.strokes[i][j].y);
  }
  for (size_t i = 0; ok && i < a.quads.size(); ++i) ok &= sameRect(a.quads[i], b.quads[i]);
  if (!ok) std::cerr << "  props differ:\n" << annotPropsToText(a) << "--\n" << annotPropsToText(b);
  return ok;
}
static AnnotProps propsOf(AnnotType t, bool textBox = false) {
  AnnotProps p;
  p.type = t;
  p.isTextBox = textBox;
  return p;
}
static AnnotProps readProps(Document& d, int page, int index) {
  AnnotProps p;
  CHECK(d.annotProps(page, index, &p));
  return p;
}

// One of every kind: each field reads back as written, after a save and after an edit.
TEST(annot_props_round_trip_every_kind) {
  auto d = makeTextDoc(1);
  std::vector<AnnotProps> in;
  AnnotProps sq = propsOf(AnnotType::Square);
  sq.rect = {100, 600, 200, 540}, sq.color = {0, 0, 255, 255}, sq.fill = {255, 255, 0, 255};
  sq.opacity = 0.5f, sq.width = 3, sq.lineStyle = LineStyle::Dashed;
  in.push_back(sq);
  AnnotProps ci = propsOf(AnnotType::Circle);
  ci.rect = {220, 600, 320, 540}, ci.color = {0, 128, 0, 255}, ci.width = 2, ci.lineStyle = LineStyle::Dotted;
  in.push_back(ci);
  AnnotProps ln = propsOf(AnnotType::Line);
  ln.strokes = {{{100, 500}, {250, 450}}}, ln.color = {200, 0, 0, 255}, ln.width = 2, ln.isArrow = true;
  ln.lineStyle = LineStyle::Dashed, ln.startEnd = LineEnd::Circle, ln.endEnd = LineEnd::ClosedArrow;
  ln.fill = {0, 200, 0, 255}, ln.opacity = 0.75f;
  in.push_back(ln);
  AnnotProps ink = propsOf(AnnotType::Ink);
  ink.strokes = {{{300, 500}, {320, 480}, {340, 500}}, {{350, 500}, {380, 470}}};
  ink.color = {0, 0, 0, 255}, ink.width = 4, ink.opacity = 0.7f;
  in.push_back(ink);
  const std::vector<RectF> runs = d->textRects(0, 0, 11);
  CHECK(runs.size() == 1);
  for (AnnotType t : {AnnotType::Highlight, AnnotType::Underline, AnnotType::StrikeOut, AnnotType::Squiggly}) {
    AnnotProps m = propsOf(t);
    m.quads = runs, m.color = {255, 200, 0, 255}, m.opacity = 0.6f;
    in.push_back(m);
  }
  AnnotProps note = propsOf(AnnotType::Text);
  note.rect = {450, 600, 470, 580}, note.color = {255, 220, 0, 255}, note.text = "Hello World";
  in.push_back(note);
  AnnotProps tb = propsOf(AnnotType::Stamp, true);
  tb.rect = {100, 400, 300, 340}, tb.text = "Hello World in a text box", tb.fontSize = 14;
  tb.color = {0, 0, 128, 255}, tb.fill = {240, 240, 255, 255}, tb.width = 2, tb.lineStyle = LineStyle::Dashed;
  tb.rotation = 15;
  in.push_back(tb);
  AnnotProps st = propsOf(AnnotType::Stamp);
  st.rect = {400, 300, 400, 300}, st.shape = StampShape::Circle, st.text = "OK", st.ringText = "HELLO WORLD";
  st.subText = "2026-12-17", st.color = {0, 90, 200, 255}, st.width = 2, st.rotation = -20, st.opacity = 0.8f;
  st.fontSize = 18;
  in.push_back(st);

  std::vector<AnnotProps> first;
  for (const AnnotProps& p : in) {
    std::string err;
    int idx = d->addAnnot(0, p, &err);
    CHECK(idx >= 0);
    if (idx < 0) {
      std::cerr << "  " << err << "\n";
      return;
    }
    AnnotProps got = readProps(*d, 0, idx);
    CHECK(got.fields != 0);
    AnnotProps want = p;
    want.fields = got.fields;
    // Geometry the core derives: the bounds of strokes/quads, a stamp's natural size.
    const bool derived = !p.strokes.empty() || !p.quads.empty() || p.rect.width() == 0;
    CHECK(sameProps(want, got, derived));
    first.push_back(got);
  }
  CHECK(first[4].quads.size() == 1 && sameRect(first[4].quads[0], runs[0], 0.01f));
  CHECK(std::abs(first[10].rect.width() - first[10].rect.height()) < 0.5f);  // a circle stamp is round
  auto r = roundTrip(*d);
  const int base = int(r->annotations(0).size()) - int(in.size());
  for (size_t i = 0; i < first.size(); ++i) CHECK(sameProps(first[i], readProps(*r, 0, base + int(i))));

  // Edit each in place: new values read back, the index and the count stay.
  const size_t count = r->annotations(0).size();
  for (size_t i = 0; i < first.size(); ++i) {
    AnnotProps p = first[i];
    p.color = {10, 20, 30, 255};
    if (p.fields & kFieldOpacity) p.opacity = 0.4f;
    if (p.fields & kFieldWidth) p.width = 1.5f;
    if (p.fields & kFieldLineStyle) p.lineStyle = LineStyle::Solid;
    if (p.fields & kFieldLineEnds) p.startEnd = LineEnd::Diamond, p.endEnd = LineEnd::OpenArrow;
    if (p.fields & kFieldRotation) p.rotation = 40;
    if (p.fields & kFieldText) p.text = p.text + " 2";
    if (p.fields & kFieldStamp) p.shape = StampShape::Triangle, p.ringText = "HELLO";
    std::string err;
    CHECK(r->setAnnotProps(0, base + int(i), p, &err));
    AnnotProps got = readProps(*r, 0, base + int(i));
    p.fields = got.fields;
    CHECK(sameProps(p, got, p.type == AnnotType::Stamp));  // a stamp is fitted again
  }
  CHECK(r->annotations(0).size() == count);
  auto r2 = roundTrip(*r);
  CHECK(r2->annotations(0).size() == count);
  for (size_t i = 0; i < first.size(); ++i) {
    AnnotProps a = readProps(*r, 0, base + int(i)), b = readProps(*r2, 0, base + int(i));
    CHECK(sameProps(a, b));
  }
  // The type cannot change, and a stamp's text cannot become empty.
  AnnotProps bad = first[0];
  bad.type = AnnotType::Circle;
  CHECK(!r->setAnnotProps(0, base, bad));
  AnnotProps empty = first[10];
  empty.text.clear(), empty.ringText.clear(), empty.subText.clear();
  std::string err;
  CHECK(!r->setAnnotProps(0, base + 10, empty, &err) && !err.empty());
  CHECK(!r->annotProps(0, 99, nullptr));
}

// Contents, author, popup and annotation order survive an edit; /M is updated.
TEST(set_annot_props_keeps_contents_popup_index) {
  std::string pdf = buildPdf({
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Annots [4 0 R 5 0 R 6 0 R] >>",
      "<< /Type /Annot /Subtype /Square /Rect [100 600 200 500] /C [1 0 0] /IC [0 0 1] /CA 0.5 "
      "/Border [0 0 3] /T (Alice) /Contents (Hello World) /Popup 5 0 R /M (D:20200101000000Z) "
      "/AP << /N 7 0 R >> >>",
      "<< /Type /Annot /Subtype /Popup /Rect [300 600 400 500] /Parent 4 0 R >>",
      "<< /Type /Annot /Subtype /Line /Rect [90 390 310 410] /L [100 400 300 400] /C [0 0 1] "
      "/Border [0 0 2] /LE [/None /OpenArrow] >>",
      stream("/Type /XObject /Subtype /Form /BBox [100 500 200 600]",
             "1 0 0 RG 0 0 1 rg 3 w [6 3] 0 d 101.5 501.5 97 97 re B"),
  });
  auto d = Document::openMemory(std::vector<uint8_t>(pdf.begin(), pdf.end()));
  CHECK(d);
  if (!d) return;
  // Foreign annotations read sensibly: from the keys and the appearance.
  AnnotProps sq = readProps(*d, 0, 0);
  CHECK(sq.type == AnnotType::Square);
  CHECK(sq.color.r == 255 && sq.color.g == 0 && sq.color.b == 0);
  CHECK(sq.fill.a == 255 && sq.fill.b == 255 && sq.fill.r == 0);
  CHECK(nearly(sq.opacity, 0.5f, 0.01f) && nearly(sq.width, 3, 0.01f));
  CHECK(sq.lineStyle == LineStyle::Dashed);
  CHECK(sameRect(sq.rect, {100, 600, 200, 500}));
  AnnotProps ln = readProps(*d, 0, 2);
  CHECK(ln.type == AnnotType::Line && ln.strokes.size() == 1 && ln.strokes[0].size() == 2);
  CHECK(nearly(ln.strokes[0][0].x, 100) && nearly(ln.strokes[0][1].x, 300) && nearly(ln.width, 2, 0.01f));
  CHECK(ln.color.b == 255);
  AnnotProps pop;
  CHECK(!d->annotProps(0, 1, &pop));  // a popup is not editable

  sq.color = {0, 160, 0, 255}, sq.width = 5;
  CHECK(d->setAnnotProps(0, 0, sq));
  ln.color = {200, 0, 0, 255}, ln.endEnd = LineEnd::ClosedArrow;
  CHECK(d->setAnnotProps(0, 2, ln));
  auto r = roundTrip(*d);
  auto a = r->annotations(0);
  CHECK(a.size() == 3);
  if (a.size() != 3) return;
  CHECK(a[0].type == AnnotType::Square && a[0].contents == "Hello World" && a[0].author == "Alice");
  CHECK(a[1].type == AnnotType::Popup && a[2].type == AnnotType::Line);
  AnnotProps sq2 = readProps(*r, 0, 0);
  CHECK(sq2.color.g == 160 && nearly(sq2.width, 5, 0.01f) && sq2.fill.b == 255 && sq2.lineStyle == LineStyle::Dashed);
  CHECK(readProps(*r, 0, 2).endEnd == LineEnd::ClosedArrow);
  const auto bytes = r->saveToMemory();
  CHECK(rawHas(bytes, "/Popup") && rawHas(bytes, "/Parent"));
  CHECK(!rawHas(bytes, "D:20200101000000Z"));  // /M updated
  // Drawn: the new green border, inside the old rect.
  Color c = pixelAtPage(*r, 0, {150, 501});
  CHECK(c.g > c.r + 40 && c.g > c.b + 40);
}

// FreeText and stamps from other programs stay as they are (not editable here).
TEST(annot_props_foreign_not_editable) {
  std::string pdf = buildPdf({
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Annots [4 0 R 5 0 R 6 0 R] >>",
      "<< /Type /Annot /Subtype /FreeText /Rect [100 600 300 560] /DA (/Helv 12 Tf 0 g) "
      "/Contents (Hello World) >>",
      "<< /Type /Annot /Subtype /Stamp /Rect [100 500 200 450] /Name /Approved >>",
      "<< /Type /Annot /Subtype /Highlight /Rect [100 400 200 380] /C [1 1 0] "
      "/QuadPoints [100 400 200 400 100 380 200 380] >>",
  });
  auto d = Document::openMemory(std::vector<uint8_t>(pdf.begin(), pdf.end()));
  CHECK(d);
  if (!d) return;
  AnnotProps p;
  CHECK(!d->annotProps(0, 0, &p));
  CHECK(!d->annotProps(0, 1, &p));
  CHECK(d->annotProps(0, 2, &p) && p.type == AnnotType::Highlight && p.quads.size() == 1);
  CHECK(sameRect(p.quads[0], {100, 400, 200, 380}) && p.color.r == 255 && p.color.b == 0);
}

// A rotated text box: /Rect is the rotated bounding box, props.rect the box itself.
TEST(annot_rotation_bounds) {
  auto d = makeTextDoc(1);
  AnnotProps tb = propsOf(AnnotType::Stamp, true);
  tb.rect = {200, 400, 400, 350}, tb.text = "Hello World", tb.width = 1, tb.rotation = 30;
  tb.color = {0, 0, 0, 255};
  int i = d->addAnnot(0, tb);
  CHECK(i >= 0);
  AnnotProps got = readProps(*d, 0, i);
  CHECK(sameRect(got.rect, tb.rect, 0.1f));
  RectF ar = d->annotations(0)[i].rect;
  const float c = std::cos(30 * 3.14159265f / 180), s = std::sin(30 * 3.14159265f / 180);
  CHECK(std::abs(ar.width() - (200 * c + 50 * s)) < 4 && std::abs(ar.height() - (200 * s + 50 * c)) < 4);
  CHECK(std::abs((ar.left + ar.right) / 2 - 300) < 1 && std::abs((ar.top + ar.bottom) / 2 - 375) < 1);
  // The frame is drawn rotated: the unrotated box's top-left corner stays empty.
  CHECK(darkIn(*d, 0, {201, 399, 215, 394}) == 0);
  CHECK(darkIn(*d, 0, ar) > 50);
  // Rotating back to 0: /Rect is the box again (plus the stroke).
  got.rotation = 0;
  CHECK(d->setAnnotProps(0, i, got));
  ar = d->annotations(0)[i].rect;
  CHECK(std::abs(ar.width() - 200) < 3 && std::abs(ar.height() - 50) < 3);
}

// Line ends and dashes are drawn; colours follow the props.
TEST(annot_line_ends_and_dash) {
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  AnnotProps ln = propsOf(AnnotType::Line);
  ln.strokes = {{{100, 400}, {400, 400}}}, ln.color = {255, 0, 0, 255}, ln.width = 3;
  ln.lineStyle = LineStyle::Dashed, ln.startEnd = LineEnd::Circle, ln.endEnd = LineEnd::ClosedArrow;
  int i = d->addAnnot(0, ln);
  CHECK(i >= 0);
  Image img = d->renderPage(0, 1.f);
  auto red = [&](float x, float y) {
    Color c = pixel(img, int(x), int(792 - y));
    return c.r > 180 && c.g < 120 && c.b < 120;
  };
  int on = 0, off = 0;
  for (int x = 150; x < 350; ++x) red(x, 400) ? ++on : ++off;
  CHECK(on > 40 && off > 20);  // dashed
  // Closed arrow: filled a few points behind the tip and above the axis.
  CHECK(red(390, 401.5f) && red(392, 403) && !red(385, 403));
  // Circle at the start: its outline above and below the end point.
  CHECK(red(100, 400 + 5.25f) || red(100, 400 + 4.5f));
  RectF ar = d->annotations(0)[i].rect;
  CHECK(ar.left < 95 && ar.right > 400);
  // Solid: no gaps.
  AnnotProps p = readProps(*d, 0, i);
  p.lineStyle = LineStyle::Solid, p.endEnd = LineEnd::None, p.startEnd = LineEnd::None;
  CHECK(d->setAnnotProps(0, i, p));
  img = d->renderPage(0, 1.f);
  off = 0;
  for (int x = 105; x < 395; ++x) off += !red(x, 400);
  CHECK(off == 0);
  // An arrow made with addLine is a line with an open arrow at the end.
  CHECK(d->addLine(0, {100, 300}, {300, 300}, {0, 0, 255, 255}, 2, true));
  AnnotProps ar2 = readProps(*d, 0, int(d->annotations(0).size()) - 1);
  CHECK(ar2.type == AnnotType::Line && ar2.isArrow && ar2.endEnd == LineEnd::OpenArrow);
}

// Stamp shapes: outline at the shape's edge, ring text drawn inside it.
TEST(annot_stamp_shapes_ring_text) {
  for (StampShape shape : {StampShape::Rect, StampShape::RoundRect, StampShape::Circle, StampShape::Ellipse,
                           StampShape::Triangle}) {
    auto make = [&](const std::string& ring, const std::string& sub) {
      auto d = Document::createNew();
      d->insertBlankPage(0, 612, 792);
      AnnotProps st = propsOf(AnnotType::Stamp);
      st.rect = {300, 400, 300, 400}, st.shape = shape, st.text = "OK", st.ringText = ring, st.subText = sub;
      st.color = {200, 0, 0, 255}, st.width = 2;
      CHECK(d->addAnnot(0, st) == 0);
      return d;
    };
    const bool ringShape = shape == StampShape::Circle || shape == StampShape::Ellipse || shape == StampShape::Triangle;
    auto plain = make("", "");
    auto ring = make(ringShape ? "HELLO WORLD" : "", ringShape ? "" : "2026-12-17");
    AnnotProps p = readProps(*ring, 0, 0);
    RectF r = p.rect;
    CHECK(std::abs((r.left + r.right) / 2 - 300) < 1 && std::abs((r.top + r.bottom) / 2 - 400) < 1);
    if (shape == StampShape::Circle) CHECK(std::abs(r.width() - r.height()) < 0.5f);
    if (shape == StampShape::Ellipse) CHECK(r.width() > r.height() * 1.15f);
    // The outline: red pixels just inside the top edge at the centre (a triangle's apex).
    Image img = ring->renderPage(0, 1.f);
    int edge = 0;
    for (int y = int(792 - r.top); y < int(792 - r.top) + 4; ++y)
      for (int x = 297; x < 304; ++x) edge += pixel(img, x, y).r > 150 && pixel(img, x, y).g < 100;
    CHECK(edge > 0);
    // The ring text / sub text is drawn: the stamp differs from the one without it, inside r.
    int diff = 0, outside = 0;
    Image a = plain->renderPage(0, 1.f);
    RectF pr = readProps(*plain, 0, 0).rect;
    if (ringShape) CHECK(std::abs(pr.width() - r.width()) < 0.5f || pr.width() < r.width());
    for (int y = 0; y < img.height; ++y)
      for (int x = 0; x < img.width; ++x) {
        bool dark = pixel(img, x, y).g < 128;
        bool in = x >= r.left - 2 && x <= r.right + 2 && 792 - y >= r.bottom - 2 && 792 - y <= r.top + 2;
        if (dark && !in) ++outside;
      }
    for (int y = 0; y < a.height; ++y)
      for (int x = 0; x < a.width; ++x) diff += (pixel(a, x, y).g < 128) != (pixel(img, x, y).g < 128);
    CHECK(diff > 60);
    CHECK(outside == 0);
  }
}

// Ring text in a CJK font, rotated; the reused font keeps colour edits small and fast.
TEST(annot_stamp_cjk_and_edit_cost) {
  const std::string font = cjkFont();
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  AnnotProps st = propsOf(AnnotType::Stamp);
  st.rect = {300, 400, 300, 400}, st.shape = StampShape::Circle, st.rotation = -15;
  st.color = {0, 0, 160, 255};
  st.text = font.empty() ? "OK" : "\xE4\xBD\xA0\xE5\xA5\xBD";  // 你好
  st.ringText = font.empty() ? "HELLO WORLD" : "\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C";  // 你好世界
  st.fontFile = font;
  int i = d->addAnnot(0, st);
  CHECK(i == 0);
  AnnotProps p = readProps(*d, 0, 0);
  CHECK(p.text == st.text && p.ringText == st.ringText && nearly(p.rotation, -15));
  CHECK(darkIn(*d, 0, p.rect, 450) > 40);
  // Repeated edits: each well under 5 ms. A replaced appearance stays in the file unreferenced
  // until a qpdf save, which drops it.
  const size_t size0 = d->saveToMemory().size();
  double worst = 0;
  for (int k = 0; k < 20; ++k) {
    AnnotProps q = readProps(*d, 0, 0);
    q.opacity = 0.5f + 0.02f * k;
    auto t0 = std::chrono::steady_clock::now();
    CHECK(d->setAnnotProps(0, 0, q));
    worst = std::max(worst, msSince(t0));
  }
  CHECK(worst < 5);
  const std::string tmp = (std::filesystem::temp_directory_path() / "easypdf-stamp-edits.pdf").string();
  CHECK(d->saveWithQpdf(tmp, Document::WriteOptions{}));
  CHECK(std::filesystem::file_size(tmp) < size0 + 1500);
  std::filesystem::remove(tmp);
  for (int k = 0; k < 10; ++k) {
    AnnotProps q = readProps(*d, 0, 0);
    q.color = {uint8_t(10 * k), 0, 200, 255};
    q.rotation = float(k);
    auto t0 = std::chrono::steady_clock::now();
    CHECK(d->setAnnotProps(0, 0, q));
    worst = std::max(worst, msSince(t0));
  }
  CHECK(worst < 5);
  std::cout << "  stamp edit worst " << worst << " ms\n";
}

// Highlight: one rect per line run, the full glyph height, no gaps between characters.
// Underline and strike-out: continuous lines under / through the text.
static void checkMarkup(Document& d, int start, int count) {
  std::vector<RectF> runs = d.textRects(0, start, count);
  CHECK(runs.size() == 1);
  if (runs.size() != 1) return;
  RectF r = runs[0];
  // The loose box spans the font's ascent to descent: well above / below the glyph ink.
  Image bare = d.renderPage(0, 2.f);
  int inkTop = 100000, inkBottom = -1;
  for (int y = int((792 - r.top) * 2); y < int((792 - r.bottom) * 2); ++y)
    for (int x = int(r.left * 2); x < int(r.right * 2); ++x)
      if (pixel(bare, x, y).r < 128) inkTop = std::min(inkTop, y), inkBottom = std::max(inkBottom, y);
  CHECK(inkTop >= (792 - r.top) * 2 && inkBottom <= (792 - r.bottom) * 2);
  CHECK(d.addMarkup(0, AnnotType::Highlight, runs, {255, 255, 0, 255}));
  Image img = d.renderPage(0, 2.f);
  int white = 0;
  for (int y = int((792 - r.top) * 2) + 2; y < int((792 - r.bottom) * 2) - 2; ++y)
    for (int x = int(r.left * 2) + 2; x < int(r.right * 2) - 2; ++x) {
      Color c = pixel(img, x, y);
      white += c.r > 200 && c.g > 200 && c.b > 200;
    }
  CHECK(white == 0);
  d.removeAnnotation(0, int(d.annotations(0).size()) - 1);
  CHECK(d.addMarkup(0, AnnotType::Underline, runs, {255, 0, 0, 255}));
  CHECK(d.addMarkup(0, AnnotType::StrikeOut, runs, {0, 0, 255, 255}));
  img = d.renderPage(0, 2.f);
  int gapsU = 0, gapsS = 0, aboveBottom = 0;
  const float mid = r.bottom + 0.45f * r.height();
  for (int x = int(r.left * 2) + 1; x < int(r.right * 2) - 1; ++x) {
    bool u = false, s = false;
    for (int y = int((792 - r.bottom) * 2) - 1; y < int((792 - r.bottom) * 2) + 6; ++y) {
      Color c = pixel(img, x, y);
      u |= c.r > 180 && c.g < 120 && c.b < 120;
    }
    for (int y = int((792 - mid) * 2) - 3; y <= int((792 - mid) * 2) + 3; ++y) {
      Color c = pixel(img, x, y);
      s |= c.b > 180 && c.r < 120 && c.g < 120;
    }
    for (int y = int((792 - r.top) * 2); y < int((792 - r.bottom) * 2) - 2; ++y) {
      Color c = pixel(img, x, y);
      aboveBottom += c.r > 180 && c.g < 120 && c.b < 120;
    }
    gapsU += !u, gapsS += !s;
  }
  CHECK(gapsU == 0 && gapsS == 0);
  CHECK(aboveBottom == 0);  // the underline is under the glyphs, not through them
}
TEST(markup_geometry_latin_cjk) {
  auto d = makeTextDoc(1);
  checkMarkup(*d, 0, 11);  // "Hello World" at 24 pt
  const std::string font = cjkFont();
  if (font.empty()) return;
  auto c = Document::createNew();
  c->insertBlankPage(0, 612, 792);
  // One text object per character (as some writers make them), and one for a whole line.
  const char* chars[] = {"\xE4\xBD\xA0", "\xE5\xA5\xBD", "\xE4\xB8\x96", "\xE7\x95\x8C"};  // 你好世界
  for (int k = 0; k < 4; ++k) c->addText(0, {72.f + 26 * k, 700}, chars[k], 24, {0, 0, 0, 255}, font);
  auto r = roundTrip(*c);
  checkMarkup(*r, 0, 4);
  // A press at the very left of a character (its side bearing, where a drag starts) finds
  // that character, so a selection made by dragging includes it.
  for (int k = 0; k < 4; ++k) {
    const auto box = r->textRects(0, k, 1);
    CHECK(box.size() == 1);
    if (box.size() == 1)
      CHECK(r->charIndexAt(0, {box[0].left + 0.3f, (box[0].top + box[0].bottom) / 2}, 1) == k);
  }
  CHECK(r->charIndexAt(0, {40, 500}, 1) == -1);  // the margin is still no character
}

// Templates: save / list / load / remove; names cannot leave the folder.
// A stamp keeps the id of the template it was placed from through colour, tilt, size and
// place changes, and drops it once its wording or shape changes.
TEST(stamp_keeps_template_id) {
  auto d = makeTextDoc(1);
  AnnotProps p;
  p.type = AnnotType::Stamp;
  p.shape = StampShape::Circle;
  p.ringText = "EXAMPLE TRADING CO LTD";
  p.text = "APPROVED";
  p.templateId = "0123456789abcdef0123456789abcdef";
  p.rect = RectF{300, 400, 300, 400};
  CHECK(d->addAnnot(0, p) == 0);
  AnnotProps q;
  CHECK(d->annotProps(0, 0, &q) && q.templateId == p.templateId);
  q.color = Color{0, 0, 200, 255};
  q.rotation = 12;
  q.rect = RectF{q.rect.left + 20, q.rect.top + 20, q.rect.right + 40, q.rect.bottom};
  CHECK(d->setAnnotProps(0, 0, q));
  AnnotProps r;
  CHECK(d->annotProps(0, 0, &r) && r.templateId == p.templateId);
  AnnotProps noId = r;
  noId.templateId.clear();  // a caller that does not know about ids leaves it alone
  noId.opacity = 0.8f;
  CHECK(d->setAnnotProps(0, 0, noId));
  CHECK(d->annotProps(0, 0, &r) && r.templateId == p.templateId);
  for (int what = 0; what < 4; ++what) {
    AnnotProps e = r;
    if (what == 0) e.text = "CHANGED";
    if (what == 1) e.ringText = "OTHER CO";
    if (what == 2) e.subText = "2026";
    if (what == 3) e.shape = StampShape::Ellipse;
    CHECK(d->setAnnotProps(0, 0, e));
    AnnotProps after;
    CHECK(d->annotProps(0, 0, &after) && after.templateId.empty());
    // applying a template again (new wording with its id) records that template
    AnnotProps again = r;
    again.templateId = "fedcba9876543210fedcba9876543210";
    CHECK(d->setAnnotProps(0, 0, again));
    CHECK(d->annotProps(0, 0, &after) && after.templateId == again.templateId);
    r = after;
  }
}

TEST(stamp_templates) {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("easypdf-stamps-" + std::to_string(std::rand()));
  fs::create_directories(dir / "sub");
  const std::string ds = dir.string() + "/sub";
  AnnotProps st = propsOf(AnnotType::Stamp);
  st.rect = {100, 200, 300, 100}, st.shape = StampShape::Ellipse, st.text = "Hello World";
  st.ringText = "HELLO", st.subText = "Alice", st.color = {0, 100, 0, 255}, st.rotation = 12, st.width = 3;
  const std::string uname = "Approved \xE2\x9C\x93";  // UTF-8
  CHECK(saveStampTemplate(ds, uname, st));
  CHECK(saveStampTemplate(ds, "../escape", st));
  CHECK(saveStampTemplate(ds, "a/b\\c:d", st));
  CHECK(saveStampTemplate(ds, "  .hidden. ", st));
  CHECK(saveStampTemplate(ds, "con", st));
  CHECK(saveStampTemplate(ds, std::string("bad\x01name"), st));
  std::string err;
  CHECK(!saveStampTemplate(ds, " .. ", st, &err) && !err.empty());
  CHECK(!saveStampTemplate(ds, "", st));
  std::vector<std::string> names = stampTemplateNames(ds);
  std::set<std::string> set(names.begin(), names.end());
  CHECK(names.size() == 6);
  CHECK(set.count(uname) && set.count("_escape") && set.count("a_b_c_d") && set.count("hidden") &&
        set.count("_con") && set.count("bad_name"));
  CHECK(std::is_sorted(names.begin(), names.end()));
  // The listed name of a saved name (the GUI asks before replacing that one); written via a
  // temporary file that does not stay.
  CHECK(stampTemplateName("a/b\\c:d") == "a_b_c_d" && stampTemplateName(" .. ").empty() &&
        stampTemplateName(uname) == uname);
  for (const auto& e : fs::directory_iterator(ds))  // and this computer's key (not on Windows)
    CHECK(e.path().extension() == ".stamp" || e.path().filename() == ".key");
  int outside = 0;
  for (const auto& e : fs::directory_iterator(dir)) outside += e.is_regular_file();
  CHECK(outside == 0);
  AnnotProps back;
  CHECK(loadStampTemplate(ds, uname, &back));
  CHECK(back.text == st.text && back.ringText == "HELLO" && back.subText == "Alice" &&
        back.shape == StampShape::Ellipse && nearly(back.rotation, 12) && nearly(back.width, 3, 0.01f) &&
        back.color.g == 100 && back.rect.width() == 0);
  CHECK(loadStampTemplate(ds, "../escape", &back));  // the same sanitised file
  // A template places at its natural size around the rect's centre.
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  back.rect = {300, 400, 300, 400};
  int i = d->addAnnot(0, back);
  CHECK(i == 0);
  RectF r = readProps(*d, 0, 0).rect;
  CHECK(std::abs((r.left + r.right) / 2 - 300) < 1 && r.width() > 40);
  // The file is encrypted (0.6): none of the text shows; the id is in the props.
  std::vector<uint8_t> raw;  // fileio: a UTF-8 path (std::ifstream uses the ANSI code page on Windows)
  CHECK(fileio::readAll(ds + "/" + uname + ".stamp", &raw));
  std::string text(raw.begin(), raw.end());
  CHECK(text.compare(0, 7, "EPSTAMP") == 0 && !has(text, "Hello World") && !has(text, "HELLO") && !has(text, "kind="));
  CHECK(back.templateId.size() == 32 && back.templateId == stampTemplateInfo(ds, "_escape").id);
  CHECK(removeStampTemplate(ds, uname));
  CHECK(!loadStampTemplate(ds, uname, &back));
  CHECK(stampTemplateNames(ds).size() == 5);
  CHECK(!loadStampTemplate(ds, "missing", &back));
  fs::remove_all(dir);
}

// ---------------------------------------------------------------- encrypted templates (0.6)
#if EASYPDF_WITH_QPDF_TEST
static std::string hexOf(const uint8_t* p, size_t n) {
  static const char d[] = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; ++i) s += d[p[i] >> 4], s += d[p[i] & 15];
  return s;
}
static std::vector<uint8_t> unhex(const std::string& h) {
  std::vector<uint8_t> v;
  for (size_t i = 0; i + 1 < h.size(); i += 2) v.push_back(uint8_t(std::stoi(h.substr(i, 2), nullptr, 16)));
  return v;
}

// SHA-256 (FIPS 180-2), HMAC-SHA256 (RFC 4231), PBKDF2-HMAC-SHA256 (RFC 7914 and the usual
// password/salt vectors), AES-256 (FIPS 197 C.3) and AES-256-CTR (SP 800-38A F.5.5) on the
// crypto provider this build links (gnutls on Linux, qpdf's own on Windows).
TEST(vault_crypto_vectors) {
  uint8_t h[32];
  vault::sha256("abc", 3, h);
  CHECK(hexOf(h, 32) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  const std::string a1000(1000, 'a');
  vault::sha256(a1000.data(), a1000.size(), h);
  CHECK(hexOf(h, 32) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
  const std::string k1(20, '\x0b'), k6(131, '\xaa');
  vault::hmacSha256(k1.data(), k1.size(), "Hi There", 8, h);
  CHECK(hexOf(h, 32) == "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
  vault::hmacSha256("Jefe", 4, "what do ya want for nothing?", 28, h);
  CHECK(hexOf(h, 32) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
  const std::string m6 = "Test Using Larger Than Block-Size Key - Hash Key First";
  vault::hmacSha256(k6.data(), k6.size(), m6.data(), m6.size(), h);
  CHECK(hexOf(h, 32) == "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
  uint8_t dk[64];
  vault::pbkdf2Sha256("password", 8, "salt", 4, 1, dk, 32);
  CHECK(hexOf(dk, 32) == "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
  vault::pbkdf2Sha256("password", 8, "salt", 4, 2, dk, 32);
  CHECK(hexOf(dk, 32) == "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
  vault::pbkdf2Sha256("password", 8, "salt", 4, 4096, dk, 32);
  CHECK(hexOf(dk, 32) == "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
  vault::pbkdf2Sha256("passwd", 6, "salt", 4, 1, dk, 64);  // RFC 7914 section 11: two blocks
  CHECK(hexOf(dk, 64) == "55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc"
                         "49ca9cccf179b645991664b39d77ef317c71b845b1e30bd509112041d3a19783");
  const std::string lp = "passwordPASSWORDpassword", ls = "saltSALTsaltSALTsaltSALTsaltSALTsalt";
  vault::pbkdf2Sha256(lp.data(), lp.size(), ls.data(), ls.size(), 4096, dk, 40);
  CHECK(hexOf(dk, 40) == "348c89dbcbd32b2f32d814b8116e84cf2b17347ebc1800181c4e2a1fb8dd53e1c635518c7dac47e9");
  uint8_t key[32], blk[16];
  for (int i = 0; i < 32; ++i) key[i] = uint8_t(i);
  std::vector<uint8_t> pt = unhex("00112233445566778899aabbccddeeff");
  vault::aes256Block(key, pt.data(), blk);
  CHECK(hexOf(blk, 16) == "8ea2b7ca516745bfeafc49904b496089");
  std::vector<uint8_t> ck = unhex("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4"),
                       iv = unhex("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff"),
                       data = unhex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
                                    "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c37");  // 63 bytes
  vault::aes256Ctr(ck.data(), iv.data(), data.data(), data.size());
  CHECK(hexOf(data.data(), data.size()) ==
        "601ec313775789a5b7a7f504bbf3d228f443e3ca4d62b59aca84e990cacaf5c5"
        "2b0930daa23de94ce87017ba2d84988ddfc9c58db67aada613c2dd08457941");
  CHECK(vault::equalConstTime("abcd", "abcd", 4) && !vault::equalConstTime("abcd", "abce", 4));
  uint8_t r1[32] = {0}, r2[32] = {0};
  CHECK(vault::randomBytes(r1, 32) && vault::randomBytes(r2, 32) && std::memcmp(r1, r2, 32) != 0);
}

struct VaultDir {
  std::filesystem::path root;
  std::string dir;
  VaultDir() {
    root = std::filesystem::temp_directory_path() / ("easypdf-vault-" + std::to_string(std::rand()));
    std::filesystem::create_directories(root / "stamps");
    dir = (root / "stamps").string();
    vault::setTestHooks("", 2000);  // fast passwords in tests
    lockStampTemplates();
  }
  ~VaultDir() {
    vault::setTestHooks("", 0);
    lockStampTemplates();
    std::filesystem::remove_all(root);
  }
  std::string file(const std::string& name) const { return dir + "/" + name + ".stamp"; }
};

static AnnotProps vaultStamp() {
  AnnotProps st;
  st.type = AnnotType::Stamp;
  st.text = "Sample Seal", st.ringText = "EXAMPLE OFFICE", st.subText = "2026-01-01";
  st.shape = StampShape::Circle, st.color = {200, 0, 0, 255}, st.width = 2;
  return st;
}

TEST(vault_template_round_trip_and_password) {
  VaultDir v;
  const AnnotProps st = vaultStamp();
  CHECK(saveStampTemplate(v.dir, "plain seal", st));
  AnnotProps back;
  std::string err;
  CHECK(loadStampTemplate(v.dir, "plain seal", &back, "", &err) == TemplateStatus::Ok);
  CHECK(back.text == st.text && back.ringText == st.ringText && back.shape == StampShape::Circle &&
        back.templateId.size() == 32);
  std::vector<uint8_t> raw;
  CHECK(fileio::readAll(v.file("plain seal"), &raw) && raw.size() > 30);
#ifdef _WIN32
  CHECK(raw[27] == 2);  // the first wrap: DPAPI
#else
  CHECK(raw[27] == 1);  // the first wrap: this computer's key file
#endif
  StampTemplateInfo info = stampTemplateInfo(v.dir, "plain seal");
  CHECK(info.exists && !info.hasPassword && !info.plain && info.id == back.templateId);
  // Saving again makes another template (new id); only the .stamp file and the key stay.
  CHECK(saveStampTemplate(v.dir, "plain seal", st));
  CHECK(stampTemplateInfo(v.dir, "plain seal").id != info.id);
#ifndef _WIN32
  struct stat ks;
  CHECK(stat((v.dir + "/.key").c_str(), &ks) == 0 && (ks.st_mode & 0777) == 0600 && ks.st_size == 32);
#endif
  int files = 0;
  for (const auto& e : std::filesystem::directory_iterator(v.dir))
    files += e.path().extension() == ".stamp" || e.path().filename() == ".key" ? 0 : 1;
  CHECK(files == 0);

  // Password: both this computer and the password; asked once per session.
  CHECK(saveStampTemplate(v.dir, "seal", st, "s3cret pass", &err));
  CHECK(stampTemplateInfo(v.dir, "seal").hasPassword && stampTemplateInfo(v.dir, "seal").unlocked);  // just saved
  lockStampTemplates();
  CHECK(unlockedStampTemplateCount() == 0 && !stampTemplateInfo(v.dir, "seal").unlocked);
  CHECK(loadStampTemplate(v.dir, "seal", &back, "", &err) == TemplateStatus::NeedsPassword);
  CHECK(!loadStampTemplate(v.dir, "seal", &back));
  CHECK(loadStampTemplate(v.dir, "seal", &back, "S3cret pass", &err) == TemplateStatus::WrongPassword);
  CHECK(unlockedStampTemplateCount() == 0);
  back = AnnotProps();
  CHECK(loadStampTemplate(v.dir, "seal", &back, "s3cret pass", &err) == TemplateStatus::Ok);
  CHECK(back.text == st.text && back.subText == st.subText);
  CHECK(unlockedStampTemplateCount() == 1 && stampTemplateInfo(v.dir, "seal").unlocked);
  CHECK(loadStampTemplate(v.dir, "seal", &back, "", &err) == TemplateStatus::Ok);  // remembered
  CHECK(loadStampTemplate(v.dir, "seal", &back));
  lockStampTemplates();
  CHECK(loadStampTemplate(v.dir, "seal", &back, "", &err) == TemplateStatus::NeedsPassword);
  CHECK(loadStampTemplate(v.dir, "missing", &back, "", &err) == TemplateStatus::NotFound);
  CHECK(loadStampTemplate(v.dir, " .. ", &back, "", &err) == TemplateStatus::NotFound);
  CHECK(std::string(templateStatusText(TemplateStatus::WrongMachine)).find("another computer") != std::string::npos);
}

// Change or remove a password: needs the old one, even while unlocked; the id stays.
TEST(vault_template_change_password) {
  VaultDir v;
  const AnnotProps st = vaultStamp();
  std::string err;
  CHECK(saveStampTemplate(v.dir, "seal", st));
  const std::string id = stampTemplateInfo(v.dir, "seal").id;
  CHECK(changeStampTemplatePassword(v.dir, "seal", "", "first", &err) == TemplateStatus::Ok);
  CHECK(stampTemplateInfo(v.dir, "seal").hasPassword && stampTemplateInfo(v.dir, "seal").id == id);
  AnnotProps back;
  CHECK(loadStampTemplate(v.dir, "seal", &back, "", &err) == TemplateStatus::Ok);  // set here: unlocked
  CHECK(changeStampTemplatePassword(v.dir, "seal", "", "x", &err) == TemplateStatus::NeedsPassword);
  CHECK(changeStampTemplatePassword(v.dir, "seal", "wrong", "x", &err) == TemplateStatus::WrongPassword);
  CHECK(changeStampTemplatePassword(v.dir, "seal", "first", "second", &err) == TemplateStatus::Ok);
  lockStampTemplates();
  CHECK(loadStampTemplate(v.dir, "seal", &back, "first", &err) == TemplateStatus::WrongPassword);
  CHECK(loadStampTemplate(v.dir, "seal", &back, "second", &err) == TemplateStatus::Ok && back.templateId == id);
  CHECK(changeStampTemplatePassword(v.dir, "seal", "second", "", &err) == TemplateStatus::Ok);
  lockStampTemplates();
  CHECK(!stampTemplateInfo(v.dir, "seal").hasPassword);
  CHECK(loadStampTemplate(v.dir, "seal", &back, "", &err) == TemplateStatus::Ok && back.text == st.text);
}

// Any changed byte is refused; a changed body or MAC reads as damaged.
TEST(vault_template_tamper_one_byte) {
  VaultDir v;
  std::string err;
  CHECK(saveStampTemplate(v.dir, "seal", vaultStamp(), "pw", &err));
  std::vector<uint8_t> good;
  CHECK(fileio::readAll(v.file("seal"), &good));
  const size_t bodyEnd = good.size(), macAt = bodyEnd - 32;
  // The body length sits 4 bytes before the body; the body is the props text.
  size_t bodyLen = 0;
  for (size_t at = 27; at + 4 <= good.size(); ++at) {
    size_t n = good[at] | good[at + 1] << 8 | good[at + 2] << 16 | size_t(good[at + 3]) << 24;
    if (at + 4 + n == macAt) bodyLen = n;
  }
  CHECK(bodyLen > 50);
  const size_t bodyAt = macAt - bodyLen;
  int refused = 0, damaged = 0, tail = 0;
  for (size_t i = 0; i < good.size(); ++i) {
    std::vector<uint8_t> f = good;
    f[i] ^= 0x01;
    CHECK(fileio::writeAll(v.file("seal"), f));
    lockStampTemplates();
    AnnotProps back;
    const TemplateStatus s = loadStampTemplate(v.dir, "seal", &back, "pw", &err);
    refused += s != TemplateStatus::Ok;
    if (i >= bodyAt) ++tail, damaged += s == TemplateStatus::Damaged;
  }
  CHECK(refused == int(good.size()));
  CHECK(tail == int(bodyLen + 32) && damaged == tail);
  // Truncated or extended files are damaged too.
  for (size_t n : {size_t(0), size_t(8), size_t(30), good.size() / 2, good.size() - 1}) {
    CHECK(fileio::writeAll(v.file("seal"), std::vector<uint8_t>(good.begin(), good.begin() + long(n))));
    AnnotProps back;
    CHECK(loadStampTemplate(v.dir, "seal", &back, "pw", &err) == TemplateStatus::Damaged);
  }
  std::vector<uint8_t> longer = good;
  longer.push_back(0);
  CHECK(fileio::writeAll(v.file("seal"), longer));
  AnnotProps back;
  CHECK(loadStampTemplate(v.dir, "seal", &back, "pw", &err) == TemplateStatus::Damaged);
  CHECK(fileio::writeAll(v.file("seal"), good));
  CHECK(loadStampTemplate(v.dir, "seal", &back, "pw", &err) == TemplateStatus::Ok);
}

// Another computer or account: refused before any password is asked for.
TEST(vault_template_wrong_machine) {
  VaultDir v;
  std::string err;
  CHECK(saveStampTemplate(v.dir, "seal", vaultStamp(), "pw", &err));
  CHECK(saveStampTemplate(v.dir, "open", vaultStamp(), &err));
  lockStampTemplates();
  AnnotProps back;
  vault::setTestHooks("another computer", 2000);
  CHECK(loadStampTemplate(v.dir, "seal", &back, "", &err) == TemplateStatus::WrongMachine);
  CHECK(loadStampTemplate(v.dir, "seal", &back, "pw", &err) == TemplateStatus::WrongMachine);
  CHECK(loadStampTemplate(v.dir, "open", &back, "", &err) == TemplateStatus::WrongMachine);
  vault::setTestHooks("", 2000);
  CHECK(loadStampTemplate(v.dir, "open", &back, "", &err) == TemplateStatus::Ok);
#ifndef _WIN32
  // The templates folder copied with its .key to another computer: another machine id. Here the
  // key itself is replaced, then removed.
  std::vector<uint8_t> key, other(32, 0x5a);
  CHECK(fileio::readAll(v.dir + "/.key", &key));
  CHECK(fileio::writeAll(v.dir + "/.key", other));
  CHECK(loadStampTemplate(v.dir, "open", &back, "", &err) == TemplateStatus::WrongMachine);
  CHECK(loadStampTemplate(v.dir, "seal", &back, "pw", &err) == TemplateStatus::WrongMachine);
  fileio::remove(v.dir + "/.key");
  CHECK(loadStampTemplate(v.dir, "open", &back, "", &err) == TemplateStatus::WrongMachine && !err.empty());
  CHECK(fileio::writeAll(v.dir + "/.key", key));
#endif
  CHECK(loadStampTemplate(v.dir, "seal", &back, "pw", &err) == TemplateStatus::Ok);
  // A file made by a newer version (unknown wrap kind or version) is not "damaged".
  std::vector<uint8_t> f;
  CHECK(fileio::readAll(v.file("open"), &f));
  f[8] = 2;
  CHECK(fileio::writeAll(v.file("open"), f));
  CHECK(loadStampTemplate(v.dir, "open", &back, "", &err) == TemplateStatus::Unsupported);
  f[8] = 1, f[27] = 9;  // the first wrap's kind
  CHECK(fileio::writeAll(v.file("open"), f));
  CHECK(loadStampTemplate(v.dir, "open", &back, "", &err) == TemplateStatus::Unsupported);
}

// A 0.5 template (plain text) still opens and is re-saved encrypted.
TEST(vault_template_migrates_plain) {
  VaultDir v;
  const std::string plain =
      "# EasyPdf stamp template\nkind=stamp\ncolor=00640AFF\nopacity=1\nwidth=3\nsize=22\n"
      "rotation=12\nshape=ellipse\ntext=Old Stamp\nring=LEGACY\n";
  CHECK(fileio::writeAll(v.file("old"), std::vector<uint8_t>(plain.begin(), plain.end())));
  CHECK(stampTemplateInfo(v.dir, "old").plain);
  AnnotProps back;
  std::string err;
  CHECK(loadStampTemplate(v.dir, "old", &back, "", &err) == TemplateStatus::Ok);
  CHECK(back.text == "Old Stamp" && back.ringText == "LEGACY" && back.shape == StampShape::Ellipse &&
        back.color.g == 100 && back.templateId.size() == 32);
  std::vector<uint8_t> f;
  CHECK(fileio::readAll(v.file("old"), &f));
  CHECK(std::string(f.begin(), f.begin() + 7) == "EPSTAMP" && !has(std::string(f.begin(), f.end()), "Old Stamp"));
  const StampTemplateInfo info = stampTemplateInfo(v.dir, "old");
  CHECK(!info.plain && info.id == back.templateId);
  CHECK(!std::filesystem::exists(v.file("old") + ".easypdf-tmp"));
  AnnotProps again;
  CHECK(loadStampTemplate(v.dir, "old", &again, "", &err) == TemplateStatus::Ok && again.templateId == back.templateId);
  // Something that is neither: damaged, and left alone.
  const std::string junk = "not a template at all";
  CHECK(fileio::writeAll(v.file("junk"), std::vector<uint8_t>(junk.begin(), junk.end())));
  CHECK(loadStampTemplate(v.dir, "junk", &back, "", &err) == TemplateStatus::Damaged);
  CHECK(fileio::readAll(v.file("junk"), &f) && f.size() == junk.size());
  // The id travels with the props text (also into a placed stamp's stored props).
  AnnotProps p = vaultStamp();
  p.templateId = info.id;
  AnnotProps q;
  CHECK(annotPropsFromText(annotPropsToText(p), &q) && q.templateId == info.id);
  CHECK(annotPropsToText(vaultStamp()).find("id=") == std::string::npos);
}

// Cost: a template without a password opens in well under 10 ms; a password costs ~200 ms.
TEST(vault_template_timing) {
  VaultDir v;
  std::string err;
  CHECK(saveStampTemplate(v.dir, "open", vaultStamp(), &err));
  AnnotProps back;
  auto t0 = std::chrono::steady_clock::now();
  const int n = 50;
  int ok = 0;
  for (int i = 0; i < n; ++i) ok += loadStampTemplate(v.dir, "open", &back, "", &err) == TemplateStatus::Ok;
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / n;
  CHECK(ok == n && ms < 10);
  vault::setTestHooks("", 0);
  const uint32_t iters = vault::calibratedIterations();
  t0 = std::chrono::steady_clock::now();
  CHECK(saveStampTemplate(v.dir, "seal", vaultStamp(), "pw", &err));
  const double saveMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  lockStampTemplates();
  t0 = std::chrono::steady_clock::now();
  CHECK(loadStampTemplate(v.dir, "seal", &back, "pw", &err) == TemplateStatus::Ok);
  const double pwMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  t0 = std::chrono::steady_clock::now();
  CHECK(loadStampTemplate(v.dir, "seal", &back, "", &err) == TemplateStatus::Ok);
  const double cachedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  CHECK(iters >= 100000 && pwMs < 2000 && cachedMs < 10);
  std::cerr << "  template open " << ms << " ms; password: " << iters << " iterations, save " << saveMs
            << " ms, open " << pwMs << " ms, unlocked open " << cachedMs << " ms\n";
}

// ------------------------------------------------------------------ protected seals (0.7)
// RFC 4226 appendix D, RFC 6238 appendix B (SHA-1 and SHA-256, 8 digits), RFC 4648 Base32.
TEST(seal_totp_vectors) {
  const std::string k1 = "12345678901234567890", k256 = "12345678901234567890123456789012";
  const std::vector<uint8_t> key(k1.begin(), k1.end()), key256(k256.begin(), k256.end());
  const char* hotp[] = {"755224", "287082", "359152", "969429", "338314", "254676", "287922", "162583", "399871", "520489"};
  for (int i = 0; i < 10; ++i) CHECK(hotpCode(key, uint64_t(i), 6) == hotp[i]);
  const struct { int64_t t; const char *sha1, *sha256; } v[] = {
      {59, "94287082", "46119246"},          {1111111109, "07081804", "68084774"},
      {1111111111, "14050471", "67062674"},  {1234567890, "89005924", "91819424"},
      {2000000000, "69279037", "90698825"},  {20000000000LL, "65353130", "77737706"}};
  for (const auto& x : v) {
    CHECK(totpCode(key, x.t, 8) == x.sha1);
    CHECK(totpCode(key256, x.t, 8, OtpHash::Sha256) == x.sha256);
  }
  CHECK(totpCode(key, 59, 6) == "287082");
  const struct { const char *in, *out; } b[] = {{"", ""}, {"f", "MY"}, {"fo", "MZXQ"}, {"foo", "MZXW6"},
                                               {"foob", "MZXW6YQ"}, {"fooba", "MZXW6YTB"}, {"foobar", "MZXW6YTBOI"}};
  for (const auto& x : b) {
    const std::string in = x.in;
    CHECK(base32Encode(std::vector<uint8_t>(in.begin(), in.end())) == x.out);
    std::vector<uint8_t> back;
    CHECK(base32Decode(std::string(x.out) + "======", &back) && std::string(back.begin(), back.end()) == in);
  }
  std::vector<uint8_t> back;
  CHECK(base32Decode("mzxw 6ytb-oi", &back) && std::string(back.begin(), back.end()) == "foobar");
  CHECK(!base32Decode("MZ1W", &back));
  const std::string uri = otpauthUri("Contract seal", key, 6);
  CHECK(uri == "otpauth://totp/EasyPdf%20Seal:Contract%20seal?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"
               "&issuer=EasyPdf&algorithm=SHA1&digits=6&period=30");
}

namespace {
const int64_t kNow = 1800000000;  // a fixed "now" (2027-01-15) for the seal tests

// Every seal test: a fresh template folder and the mock key functions.
struct SealFixture : VaultDir {
  SealFixture() {
    mockSign::keyFunctions() = true;
    mockSign::cancelDecrypt() = false;
    setSignApiForTests(&mockSign::api());
  }
  ~SealFixture() { setSignApiForTests(nullptr); }
  // after a second fixture in the same test: its end removed the mock
  void again() const { setSignApiForTests(&mockSign::api()); }
  static SealCert cert(int k) {
    SealCert c;
    CHECK(sealCertOfKey(mockSign::kKeys[k].id, "", "", &c));
    return c;
  }
  // Alice and Bob may use it; Carol is the administrator.
  NewSeal spec(const std::string& name = "Contract seal") const {
    NewSeal s;
    s.name = name;
    s.look = vaultStamp();
    s.authorized = {cert(0), cert(1)};
    s.adminCertId = "mock:carol";
    return s;
  }
  SealStatus create(const NewSeal& s, SealSecrets* sec, int64_t now = kNow, std::string* id = nullptr) const {
    CHECK(newSealSecrets(sec));
    int64_t step = -1;
    CHECK(checkSetupCode(*sec, s.digits, totpCode(sec->totp, now, s.digits), now, &step) && step == now / 30);
    std::string err;
    const SealStatus st = createProtectedSeal(dir, s, *sec, step, now, id, &err);
    if (st != SealStatus::Ok) std::cerr << "  create: " << err << "\n";
    return st;
  }
  // Opens with `key` (mock cert id) at `now` and confirms `code` (empty: the current TOTP code).
  SealStatus use(const SealSecrets& sec, const char* key, int64_t now, std::string code = std::string(),
                 std::string* auth = nullptr, const std::string& name = "Contract seal") const {
    SealSession s;
    SealStatus st = openProtectedSeal(dir, name, key, "", "", now, &s);
    if (st != SealStatus::Ok) return st;
    if (code.empty() && s.needsCode()) code = totpCode(sec.totp, now, s.info().digits);
    return confirmSealUse(dir, s, code, now, auth);
  }
};

void flipAt(const std::string& path, size_t at) {
  std::vector<uint8_t> b;
  CHECK(fileio::readAll(path, &b) && at < b.size());
  b[at] ^= 0x01;
  CHECK(fileio::writeAll(path, b));
}
}  // namespace

// Create -> list -> use: the file, its clear info, the look after decryption, the log entry.
TEST(seal_create_and_use_round_trip) {
  SealFixture v;
  SealSecrets sec;
  std::string id;
  CHECK(v.create(v.spec(), &sec, kNow, &id) == SealStatus::Ok);
  CHECK(id.size() == 32 && sec.totp.size() == 20 && sec.recovery.size() == 8);
  for (const std::string& r : sec.recovery) CHECK(r.size() == 11 && r[5] == '-');
  // a template like any other in the list, but not to be opened as one
  StampTemplateInfo ti = stampTemplateInfo(v.dir, "Contract seal");
  CHECK(ti.exists && ti.protectedSeal && ti.id == id && !ti.hasPassword);
  AnnotProps look;
  CHECK(loadStampTemplate(v.dir, "Contract seal", &look, "") == TemplateStatus::ProtectedSeal);
  CHECK(changeStampTemplatePassword(v.dir, "Contract seal", "", "pw") == TemplateStatus::ProtectedSeal);
  // the clear part: validity, people, administrator (trusted: made here)
  SealInfo info;
  CHECK(readSealInfo(v.file("Contract seal"), sealAdminsDir(v.dir), true, &info) == SealStatus::Ok);
  CHECK(info.id == id && info.name == "Contract seal" && info.notBefore == kNow && info.notAfter == 0);
  CHECK(info.digits == 6 && info.everyMinutes == 0 && info.authorized.size() == 2);
  CHECK(info.authorized[0].subject == "CN=Alice Example, O=Example Works Ltd");
  CHECK(info.admin.subject == "CN=Carol Example, O=Another Example Co" && info.adminTrusted && info.signatureValid);
  CHECK(fingerprintText(info.admin.thumbprint).size() == 64 + 15);
  // the TOTP key and the look are not in the file in the clear
  std::vector<uint8_t> raw;
  CHECK(fileio::readAll(v.file("Contract seal"), &raw));
  const std::string rs(raw.begin(), raw.end());
  CHECK(rs.find("Sample Seal") == std::string::npos && rs.find("EXAMPLE OFFICE") == std::string::npos);
  CHECK(rs.find(base32Encode(sec.totp)) == std::string::npos && rs.find(std::string(sec.totp.begin(), sec.totp.end())) == std::string::npos);
  CHECK(rs.find("Alice Example") != std::string::npos);  // the clear info
  // use: the key decrypts (each time), then the code
  const int calls = mockSign::decryptCalls();
  SealSession s;
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 40, &s) == SealStatus::Ok);
  CHECK(mockSign::decryptCalls() == calls + 1);
  CHECK(s.look().text == "Sample Seal" && s.look().ringText == "EXAMPLE OFFICE" && s.look().templateId == id);
  CHECK(s.authorized() == "CN=Bob Example, O=Example Works Ltd" && s.needsCode() && !s.confirmed());
  std::string auth, err;
  CHECK(confirmSealUse(v.dir, s, "", kNow + 40, &auth, &err) == SealStatus::WrongCode);  // a code is needed
  CHECK(confirmSealUse(v.dir, s, totpCode(sec.totp, kNow + 40, 6), kNow + 40, &auth) == SealStatus::Ok);
  CHECK(auth == "totp" && s.confirmed());
  // the set-up code (step of kNow) was recorded as used
  CHECK(v.use(sec, "mock:alice", kNow + 45, totpCode(sec.totp, kNow, 6)) == SealStatus::CodeUsed);
  // a .pfx key of an authorised person works too (another computer: no certificate store)
  const std::string pfx = v.dir + "/alice.mockpfx";
  SealSession s2;
  CHECK(openProtectedSeal(v.dir, "Contract seal", "", pfx, "pw", kNow + 70, &s2) == SealStatus::Ok);
  CHECK(confirmSealUse(v.dir, s2, totpCode(sec.totp, kNow + 70, 6), kNow + 70, &auth) == SealStatus::Ok);
  CHECK(openProtectedSeal(v.dir, "Contract seal", "", pfx, "wrong", kNow + 70, &s2) == SealStatus::KeyFailed);
  // the PIN prompt cancelled
  mockSign::cancelDecrypt() = true;
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 90, &s2, &err) == SealStatus::KeyFailed);
  CHECK(err == "signing was cancelled");
  mockSign::cancelDecrypt() = false;
  // 8 digits
  NewSeal s8 = v.spec("Eight");
  s8.digits = 8;
  SealSecrets sec8;
  CHECK(v.create(s8, &sec8) == SealStatus::Ok);
  CHECK(v.use(sec8, "mock:alice", kNow + 30, std::string(), nullptr, "Eight") == SealStatus::Ok);
  // keys the plugin lists that may open it
  std::vector<std::string> keys = authorizedKeys(info);
  CHECK(keys.size() == 2 && keys[0] == "mock:alice" && keys[1] == "mock:bob");
  // an older plugin: no key functions
  mockSign::keyFunctions() = false;
  setSignApiForTests(&mockSign::api());
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 100, &s2) == SealStatus::NoPlugin);
  CHECK(sealKeyFunctions() == 0);
}

// Only the certificates the seal names: the administrator is not one, nor is anyone else.
TEST(seal_unauthorized_key_refused) {
  SealFixture v;
  SealSecrets sec;
  CHECK(v.create(v.spec(), &sec) == SealStatus::Ok);
  SealSession s;
  std::string err;
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:carol", "", "", kNow + 30, &s, &err) == SealStatus::NotAuthorized);
  CHECK(err.find("Carol Example") != std::string::npos);
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:nobody", "", "", kNow + 30, &s) == SealStatus::KeyFailed);
  CHECK(openProtectedSeal(v.dir, "No such seal", "mock:bob", "", "", kNow + 30, &s) == SealStatus::NotFound);
  SealCert c;
  CHECK(!sealCertOfKey("mock:nobody", "", "", &c));
}

// The administrator's signature: every byte is covered; unsigned and look-alike seals are refused.
TEST(seal_tampered_or_unsigned_refused) {
  SealFixture v;
  SealSecrets sec;
  CHECK(v.create(v.spec(), &sec) == SealStatus::Ok);
  const std::string path = v.file("Contract seal");
  std::vector<uint8_t> good;
  CHECK(fileio::readAll(path, &good));
  vault::SealFile sf;
  CHECK(vault::parseSealFile(good, &sf) == TemplateStatus::Ok && sf.cms.size() > 32);
  SealSession s;
  // a byte of the header, of a wrap, of the body, of the clear info, of the CMS
  const std::string info = sf.info;
  const size_t infoAt = std::string(good.begin(), good.end()).find("auth=");
  for (size_t at : {size_t(12), size_t(40), sf.signedLen / 2, infoAt + 70, good.size() - 5}) {
    CHECK(fileio::writeAll(path, good));
    flipAt(path, at);
    const SealStatus st = openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 30, &s);
    CHECK(st == SealStatus::BadSignature || st == SealStatus::Damaged);
  }
  // the validity extended in the clear info (signature no longer matches)
  {
    std::string t(good.begin(), good.end());
    const size_t u = t.find("until=0");
    CHECK(u != std::string::npos);
    t.replace(u, 7, "until=1");
    CHECK(fileio::writeAll(path, std::vector<uint8_t>(t.begin(), t.end())));
    CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 30, &s) == SealStatus::BadSignature);
  }
  // the signature removed
  std::vector<uint8_t> unsignedFile(good.begin(), good.begin() + long(sf.signedLen));
  vault::appendSealCms(&unsignedFile, {});
  CHECK(fileio::writeAll(path, unsignedFile));
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 30, &s) == SealStatus::Unsigned);
  // Bob (authorised, but no administrator) makes his own seal with a TOTP key he knows and puts
  // it in its place: his certificate is not a trusted administrator here.
  {
    SealFixture other;
    NewSeal fake = other.spec();
    fake.adminCertId = "mock:bob";
    SealSecrets fs;
    CHECK(other.create(fake, &fs) == SealStatus::Ok);
    std::vector<uint8_t> forged;
    CHECK(fileio::readAll(other.file("Contract seal"), &forged));
    CHECK(fileio::writeAll(path, forged));
    std::string err;
    CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 30, &s, &err) == SealStatus::AdminNotTrusted);
    // ... nor can he re-sign Carol's seal: the pinned administrator is Carol
    std::vector<uint8_t> resigned(good.begin(), good.begin() + long(sf.signedLen)), cms;
    CHECK(sealSign("mock:bob", "", "", resigned, &cms));
    vault::appendSealCms(&resigned, cms);
    CHECK(fileio::writeAll(path, resigned));
    CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 30, &s) == SealStatus::BadSignature);
  }
  v.again();
  CHECK(fileio::writeAll(path, good));
  CHECK(v.use(sec, "mock:bob", kNow + 30) == SealStatus::Ok);
}

// A seal from another computer: its administrator must be trusted here first.
TEST(seal_untrusted_admin_refused) {
  SealFixture v;
  SealSecrets sec;
  CHECK(v.create(v.spec(), &sec) == SealStatus::Ok);
  SealInfo info;
  CHECK(readSealInfo(v.file("Contract seal"), sealAdminsDir(v.dir), false, &info) == SealStatus::Ok);
  std::filesystem::remove_all(sealAdminsDir(v.dir));
  SealInfo again;
  CHECK(readSealInfo(v.file("Contract seal"), sealAdminsDir(v.dir), true, &again) == SealStatus::Ok);
  CHECK(!again.adminTrusted && again.signatureValid);
  SealSession s;
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 30, &s) == SealStatus::AdminNotTrusted);
  // a pinned file with other content does not count
  CHECK(fileio::makeDir(sealAdminsDir(v.dir)));
  CHECK(fileio::writeAll(sealAdminsDir(v.dir) + "/" + info.admin.thumbprint + ".cer", mockSign::der(1)));
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 30, &s) == SealStatus::AdminNotTrusted);
  SealCert wrong = info.admin;
  wrong.der = mockSign::der(1);
  CHECK(!trustSealAdmin(v.dir, wrong));
  CHECK(trustSealAdmin(v.dir, info.admin));
  CHECK(v.use(sec, "mock:bob", kNow + 30) == SealStatus::Ok);
}

// Validity: not yet valid, expired, permanent.
TEST(seal_validity_dates) {
  SealFixture v;
  NewSeal later = v.spec("Later");
  later.notBefore = kNow + 86400, later.notAfter = kNow + 2 * 86400;
  SealSecrets a, b, c;
  CHECK(v.create(later, &a) == SealStatus::Ok);
  CHECK(v.use(a, "mock:bob", kNow + 60, std::string(), nullptr, "Later") == SealStatus::NotYetValid);
  CHECK(v.use(a, "mock:bob", kNow + 86400 + 60, std::string(), nullptr, "Later") == SealStatus::Ok);
  CHECK(v.use(a, "mock:bob", kNow + 2 * 86400 + 1, std::string(), nullptr, "Later") == SealStatus::Expired);
  {  // opened just before the end, the code typed just after it
    SealSecrets e;
    NewSeal ending = v.spec("Ending");
    ending.notAfter = kNow + 600;
    CHECK(v.create(ending, &e) == SealStatus::Ok);
    SealSession s;
    CHECK(openProtectedSeal(v.dir, "Ending", "mock:bob", "", "", kNow + 590, &s) == SealStatus::Ok);
    CHECK(confirmSealUse(v.dir, s, totpCode(e.totp, kNow + 610, 6), kNow + 610, nullptr) == SealStatus::Expired);
    CHECK(!s.confirmed());
  }
  NewSeal bad = v.spec("Bad");
  bad.notBefore = kNow, bad.notAfter = kNow - 1;
  std::string err;
  CHECK(createProtectedSeal(v.dir, bad, a, 0, kNow, nullptr, &err) == SealStatus::WriteFailed);
  bad.notBefore = -86400, bad.notAfter = 0;  // would be written as "from=-86400", which no reader takes
  CHECK(createProtectedSeal(v.dir, bad, a, 0, kNow, nullptr, &err) == SealStatus::WriteFailed);
  CHECK(v.create(v.spec("Forever"), &c) == SealStatus::Ok);
  const int64_t century = kNow + int64_t(100) * 365 * 86400;
  CHECK(v.use(c, "mock:alice", century, std::string(), nullptr, "Forever") == SealStatus::Ok);
}

// A code is accepted once; codes no newer than the last one accepted are refused.
TEST(seal_replay_refused) {
  SealFixture v;
  SealSecrets sec;
  CHECK(v.create(v.spec(), &sec) == SealStatus::Ok);
  const std::string code = totpCode(sec.totp, kNow + 90, 6);
  std::string auth;
  CHECK(v.use(sec, "mock:bob", kNow + 90, code, &auth) == SealStatus::Ok && auth == "totp");
  CHECK(v.use(sec, "mock:bob", kNow + 95, code) == SealStatus::CodeUsed);
  CHECK(v.use(sec, "mock:alice", kNow + 95, code) == SealStatus::CodeUsed);  // by anyone
  // the previous step's code is within the window but older than the accepted one
  CHECK(v.use(sec, "mock:bob", kNow + 95, totpCode(sec.totp, kNow + 60, 6)) == SealStatus::CodeUsed);
  // ±1 step: the next step's code works now, a code 2 steps away does not
  CHECK(v.use(sec, "mock:bob", kNow + 95, totpCode(sec.totp, kNow + 125, 6)) == SealStatus::Ok);
  CHECK(v.use(sec, "mock:bob", kNow + 130, totpCode(sec.totp, kNow + 190, 6)) == SealStatus::WrongCode);
  CHECK(v.use(sec, "mock:bob", kNow + 190) == SealStatus::Ok);
}

// The clock: more than 10 minutes behind the latest use seen -> refused; a little is fine.
TEST(seal_clock_rollback_refused) {
  SealFixture v;
  SealSecrets sec;
  CHECK(v.create(v.spec(), &sec) == SealStatus::Ok);
  CHECK(v.use(sec, "mock:bob", kNow + 3600) == SealStatus::Ok);
  CHECK(v.use(sec, "mock:bob", kNow + 3600 - 700) == SealStatus::ClockBack);
  CHECK(v.use(sec, "mock:bob", kNow + 3600 - 300) == SealStatus::CodeUsed);  // within 10 min: an older step
  CHECK(v.use(sec, "mock:bob", kNow + 3660) == SealStatus::Ok);
  // an expiry is not undone by setting the clock back: validity uses the latest time seen
  NewSeal shortSeal = v.spec("Short");
  shortSeal.notAfter = kNow + 4000;
  SealSecrets s2;
  CHECK(v.create(shortSeal, &s2, kNow + 3990) == SealStatus::Ok);  // made at kNow + 3990: seen then
  CHECK(v.use(s2, "mock:bob", kNow + 3500, s2.recovery[0], nullptr, "Short") == SealStatus::Ok);  // within the slack
  CHECK(v.use(s2, "mock:bob", kNow + 4100, std::string(), nullptr, "Short") == SealStatus::Expired);
  CHECK(v.use(s2, "mock:bob", kNow + 3600, s2.recovery[1], nullptr, "Short") == SealStatus::Expired);  // still
}

// 5 wrong codes lock the seal for 5 minutes (kept on disk); a good code after that works.
TEST(seal_lockout_after_wrong_codes) {
  SealFixture v;
  SealSecrets sec;
  CHECK(v.create(v.spec(), &sec) == SealStatus::Ok);
  std::string wrong = totpCode(sec.totp, kNow + 60, 6);
  wrong[0] = wrong[0] == '9' ? '0' : char(wrong[0] + 1);
  for (int i = 0; i < 4; ++i) CHECK(v.use(sec, "mock:bob", kNow + 60 + i, wrong) == SealStatus::WrongCode);
  SealSession s;
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 70, &s) == SealStatus::Ok);
  CHECK(confirmSealUse(v.dir, s, "ABCDE-FGHJK", kNow + 70, nullptr) == SealStatus::LockedOut);  // a wrong recovery code
  CHECK(s.lockedUntil() == kNow + 70 + 300);
  const int calls = mockSign::decryptCalls();
  SealSession s2;
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 200, &s2) == SealStatus::LockedOut);
  CHECK(s2.lockedUntil() == kNow + 370 && mockSign::decryptCalls() == calls);  // no PIN prompt while locked
  CHECK(v.use(sec, "mock:bob", kNow + 371) == SealStatus::Ok);
  // the count starts again after a good code
  for (int i = 0; i < 4; ++i) CHECK(v.use(sec, "mock:bob", kNow + 400, "000000") != SealStatus::LockedOut);
}

// Each recovery code works once (any case, with or without the dash, O/0 and I/1 alike).
TEST(seal_recovery_code_once) {
  SealFixture v;
  SealSecrets sec;
  CHECK(v.create(v.spec(), &sec) == SealStatus::Ok);
  std::string r = sec.recovery[3], typed;
  for (char c : r)
    if (c != '-') typed += char(std::tolower(uint8_t(c == '0' ? 'O' : c == '1' ? 'I' : c)));
  std::string auth;
  CHECK(v.use(sec, "mock:alice", kNow + 30, typed, &auth) == SealStatus::Ok && auth == "recovery");
  CHECK(v.use(sec, "mock:alice", kNow + 40, r) == SealStatus::CodeUsed);
  CHECK(v.use(sec, "mock:bob", kNow + 50, sec.recovery[4], &auth) == SealStatus::Ok && auth == "recovery");
  CHECK(v.use(sec, "mock:bob", kNow + 60, "22222-22222") == SealStatus::WrongCode);
}

// "A code once within N minutes": later uses on this computer by the same key need no code.
TEST(seal_policy_code_once_per_minutes) {
  SealFixture v;
  NewSeal s = v.spec();
  s.everyMinutes = 10;
  SealSecrets sec;
  CHECK(v.create(s, &sec) == SealStatus::Ok);
  CHECK(v.use(sec, "mock:bob", kNow + 60) == SealStatus::Ok);
  const int calls = mockSign::decryptCalls();
  SealSession a;
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 300, &a) == SealStatus::Ok);
  CHECK(!a.needsCode() && mockSign::decryptCalls() == calls + 1);  // the key is still needed
  std::string auth;
  CHECK(confirmSealUse(v.dir, a, "", kNow + 300, &auth) == SealStatus::Ok && auth == "totp-recent");
  SealSession b;  // another person's key: a code of their own
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:alice", "", "", kNow + 310, &b) == SealStatus::Ok && b.needsCode());
  SealSession c;  // 10 minutes after the code
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 60 + 600, &c) == SealStatus::Ok && c.needsCode());
  CHECK(confirmSealUse(v.dir, c, "", kNow + 660, &auth) == SealStatus::WrongCode);
  // every use (the default)
  SealSecrets sec2;
  CHECK(v.create(v.spec("Every use"), &sec2) == SealStatus::Ok);
  CHECK(v.use(sec2, "mock:bob", kNow + 60, std::string(), nullptr, "Every use") == SealStatus::Ok);
  SealSession d;
  CHECK(openProtectedSeal(v.dir, "Every use", "mock:bob", "", "", kNow + 70, &d) == SealStatus::Ok && d.needsCode());
}

// The local use record is MAC'd: an edited record is refused, not silently reset.
TEST(seal_state_tamper_refused) {
  SealFixture v;
  SealSecrets sec;
  CHECK(v.create(v.spec(), &sec) == SealStatus::Ok);
  CHECK(v.use(sec, "mock:bob", kNow + 60) == SealStatus::Ok);
  const std::string st = v.dir + "/.sealstate";
  std::vector<uint8_t> b;
  CHECK(fileio::readAll(st, &b));
  std::string t(b.begin(), b.end());
  const size_t sp = t.find(' ', t.find('\n') + 1);  // the last step of the first seal
  CHECK(sp != std::string::npos);
  t[sp + 1] = t[sp + 1] == '1' ? '2' : '1';
  CHECK(fileio::writeAll(st, std::vector<uint8_t>(t.begin(), t.end())));
  SealSession s;
  CHECK(openProtectedSeal(v.dir, "Contract seal", "mock:bob", "", "", kNow + 90, &s) == SealStatus::StateDamaged);
  CHECK(fileio::writeAll(st, b));
  CHECK(v.use(sec, "mock:bob", kNow + 90) == SealStatus::Ok);
}

// Certificates from files (DER, PEM) and their subjects; a seal records them as given.
TEST(seal_certificate_files) {
  SealFixture v;
  const std::vector<uint8_t> der = mockSign::der(2);
  CHECK(certSubject(der) == "CN=Carol Example, O=Another Example Co");
  CHECK(certSubject({0x30, 0x03, 0x30, 0x01}).empty() && certSubject({}).empty());
  for (size_t n = 0; n < der.size(); ++n) certSubject(std::vector<uint8_t>(der.begin(), der.begin() + long(n)));  // no overread
  CHECK(fileio::writeAll(v.dir + "/carol.cer", der));
  SealCert c;
  CHECK(loadSealCert(v.dir + "/carol.cer", "", &c) && c.subject == certSubject(der) && c.thumbprint == certThumbprint(der));
  // PEM
  static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string pem = "-----BEGIN CERTIFICATE-----\n";
  for (size_t i = 0; i < der.size(); i += 3) {
    const uint32_t x = uint32_t(der[i]) << 16 | (i + 1 < der.size() ? uint32_t(der[i + 1]) << 8 : 0) |
                       (i + 2 < der.size() ? der[i + 2] : 0);
    pem += b64[x >> 18], pem += b64[x >> 12 & 63];
    pem += i + 1 < der.size() ? b64[x >> 6 & 63] : '=';
    pem += i + 2 < der.size() ? b64[x & 63] : '=';
    if (i % 48 == 45) pem += '\n';
  }
  pem += "\n-----END CERTIFICATE-----\n";
  CHECK(fileio::writeAll(v.dir + "/carol.pem", std::vector<uint8_t>(pem.begin(), pem.end())));
  SealCert p;
  CHECK(loadSealCert(v.dir + "/carol.pem", "", &p) && p.der == der);
  CHECK(fileio::writeAll(v.dir + "/junk.cer", std::vector<uint8_t>{'h', 'i'}));
  CHECK(!loadSealCert(v.dir + "/junk.cer", "", &p));
  // a .pfx through the plugin
  CHECK(loadSealCert(v.dir + "/bob.mockpfx.p12", "pw", &p) == false);  // the mock knows *.mockpfx only
  NewSeal s = v.spec();
  s.authorized = {c};  // Carol from a .cer file (no private key needed to authorise her)
  SealSecrets sec;
  CHECK(v.create(s, &sec) == SealStatus::Ok);
  CHECK(v.use(sec, "mock:carol", kNow + 30) == SealStatus::Ok);
  CHECK(v.use(sec, "mock:bob", kNow + 60) == SealStatus::NotAuthorized);
}

// The use is recorded in the signature (/EasyPdfSeal /Seal /Authorized /Auth) and the log (auth).
TEST(seal_records_in_signature_and_log) {
  SealFixture v;
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  AnnotProps p = vaultStamp();
  p.rect = RectF{300, 400, 300, 400};
  CHECK(d->addAnnot(0, p) == 0);
  d->renderPage(0, 0.25f);
  SignOptions o;
  o.certId = "mock:bob";
  o.page = 0, o.sealAnnot = 0;
  o.sealText = "EXAMPLE OFFICE Sample Seal", o.sealTemplate = "0123456789abcdef0123456789abcdef";
  o.sealId = o.sealTemplate, o.sealAuthorized = "CN=Bob Example, O=Example Works Ltd", o.sealAuth = "totp";
  std::vector<uint8_t> out;
  std::string err;
  CHECK(signPdf(d->saveToMemory(false), o, &out, &err));
  std::vector<SignatureInfo> sigs;
  CHECK(verifySignatures(out, &sigs, &err) && sigs.size() == 1);
  if (sigs.size() == 1) {
    CHECK(sigs[0].seal && sigs[0].signatureValid && sigs[0].sealId == o.sealId);
    CHECK(sigs[0].sealAuthorized == o.sealAuthorized && sigs[0].sealAuth == "totp");
    CHECK(sigs[0].signer == "CN=Bob Example, O=Example Works Ltd");
  }
  // usage log: the auth field is a 9th field, older lines without it still check
  const std::string log = v.dir + "/usage.log";
  SealLogEntry a, b;
  a.file = "a.pdf", a.page = 1, a.result = "signed";
  b = a, b.templateId = o.sealId, b.cert = o.sealAuthorized, b.auth = "recovery";
  CHECK(appendSealLog(log, a) && appendSealLog(log, b) && appendSealLog(log, a));
  std::vector<SealLogEntry> back;
  int bad = 0;
  CHECK(readSealLog(log, &back, &bad) && bad == -1 && back.size() == 3);
  if (back.size() == 3) CHECK(back[0].auth.empty() && back[1].auth == "recovery" && back[1].templateId == o.sealId);
  std::vector<uint8_t> raw;
  CHECK(fileio::readAll(log, &raw));
  std::string t(raw.begin(), raw.end());
  t.replace(t.find("\trecovery\t"), 10, "\ttotp\t\t\t\t");
  t.erase(t.find("\ttotp\t") + 6, 3);
  CHECK(fileio::writeAll(log, std::vector<uint8_t>(t.begin(), t.end())));
  CHECK(readSealLog(log, &back, &bad) && bad == 1);
}

// EASYPDF_WRITE_SEAL_FIXTURE=<dir>: writes tests/data/seal (a signed seal and its trusted
// administrator) for tests/cli_tests.sh. Run once by hand; the files are kept in the repository.
TEST(seal_write_cli_fixture) {
  const char* out = std::getenv("EASYPDF_WRITE_SEAL_FIXTURE");
  if (!out || !*out) return;
  SealFixture v;
  NewSeal s = v.spec("Sample seal");
  s.notAfter = kNow + 365 * 86400;
  SealSecrets sec;
  // signed by the real plugin when it has the key functions (the CLI then checks the signature),
  // by the mock otherwise
  setSignApiForTests(nullptr);
  const unsigned need = kSealCertDer | kSealEncryptTo | kSealVerifyWith;
  if (signPluginAvailable() && (sealKeyFunctions() & need) == need) {
    SealCert alice;
    CHECK(sealCertOfKey("", std::string(EASYPDF_SIGN_TEST_DATA) + "/alice.p12", "test123", &alice));
    s.authorized = {alice};
    s.adminCertId.clear(), s.adminPfx = std::string(EASYPDF_SIGN_TEST_DATA) + "/alice.p12", s.adminPassword = "test123";
  } else {
    v.again();
  }
  CHECK(v.create(s, &sec) == SealStatus::Ok);
  std::filesystem::create_directories(std::string(out) + "/admins");
  std::filesystem::copy_file(v.file("Sample seal"), std::string(out) + "/Sample seal.stamp",
                             std::filesystem::copy_options::overwrite_existing);
  for (const auto& e : std::filesystem::directory_iterator(sealAdminsDir(v.dir)))
    std::filesystem::copy_file(e.path(), std::string(out) + "/admins/" + e.path().filename().string(),
                               std::filesystem::copy_options::overwrite_existing);
}

// The real sign plugin (Mbed TLS / CryptoAPI) with the test certificate, when it has the 0.7 key
// functions: RSA-OAEP wraps, a CMS admin signature, decrypt with the .pfx.
TEST(seal_real_plugin_round_trip) {
  setSignApiForTests(nullptr);
  if (!signPluginAvailable() || (sealKeyFunctions() & (kSealCertDer | kSealEncryptTo | kSealDecrypt | kSealVerifyWith)) !=
                                    (kSealCertDer | kSealEncryptTo | kSealDecrypt | kSealVerifyWith)) {
    std::cout << "  (skipped: the sign plugin has no 0.7 key functions)\n";
    return;
  }
  VaultDir v;
  const std::string pfx = std::string(EASYPDF_SIGN_TEST_DATA) + "/alice.p12";
  SealCert alice;
  std::string err;
  CHECK(sealCertOfKey("", pfx, "test123", &alice, &err));
  CHECK(alice.subject.find("CN=Alice 123") != std::string::npos);
  NewSeal s;
  s.name = "Real seal";
  s.look = vaultStamp();
  s.authorized = {alice};
  s.adminPfx = pfx, s.adminPassword = "test123";
  SealSecrets sec;
  CHECK(newSealSecrets(&sec));
  const SealStatus made = createProtectedSeal(v.dir, s, sec, 0, kNow, nullptr, &err);
  if (made != SealStatus::Ok && err.find("0xc0000002") != std::string::npos) {  // STATUS_NOT_IMPLEMENTED: Wine has no bcrypt OAEP
    std::cout << "  (skipped: this Windows has no RSA-OAEP in bcrypt, as under Wine)\n";
    return;
  }
  CHECK(made == SealStatus::Ok);
  if (!err.empty()) std::cerr << "  " << err << "\n";
  SealSession ss;
  CHECK(openProtectedSeal(v.dir, "Real seal", "", pfx, "test123", kNow + 30, &ss, &err) == SealStatus::Ok);
  CHECK(ss.look().text == "Sample Seal");
  std::string auth;
  CHECK(confirmSealUse(v.dir, ss, totpCode(sec.totp, kNow + 30, 6), kNow + 30, &auth) == SealStatus::Ok);
  CHECK(openProtectedSeal(v.dir, "Real seal", "", pfx, "wrong", kNow + 60, &ss) == SealStatus::KeyFailed);
}

#endif

// The 0.4 stamps and text boxes (no stored props) are still editable.
TEST(annot_props_legacy_stamp_textbox) {
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  CHECK(d->addStamp(0, {300, 400}, "APPROVED", {200, 0, 0, 255}));
  CHECK(d->addTextBox(0, {100, 600, 300, 540}, "Hello World", 12, {0, 0, 0, 255}));
  AnnotProps s = readProps(*d, 0, 0), t = readProps(*d, 0, 1);
  CHECK(s.type == AnnotType::Stamp && !s.isTextBox && s.text == "APPROVED" && s.color.r == 200);
  CHECK(t.isTextBox && t.text == "Hello World" && nearly(t.fontSize, 12, 0.01f));
  s.shape = StampShape::RoundRect, s.rotation = 10;
  CHECK(d->setAnnotProps(0, 0, s));
  CHECK(readProps(*d, 0, 0).shape == StampShape::RoundRect);
  // Text form of the props: parsing it back gives the same props.
  AnnotProps q = propsOf(AnnotType::Stamp);
  CHECK(annotPropsFromText(annotPropsToText(s), &q));
  q.fields = s.fields;
  CHECK(sameProps(s, q));
  CHECK(!annotPropsFromText("colour=red\n", &q));
}

// 0.7.1: rectangles and ellipses turn; their rect stays the unrotated box, /Rect is the
// turned box's bounds. Image frames and the Locked flag round-trip.
TEST(box_rotation_image_frame_and_lock) {
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  for (AnnotType t : {AnnotType::Square, AnnotType::Circle}) {
    AnnotProps p = propsOf(t);
    p.rect = {100, 500, 300, 400};
    const int i = d->addAnnot(0, p);
    CHECK(i >= 0);
    AnnotProps q = readProps(*d, 0, i);
    CHECK(q.fields & kFieldRotation);
    q.rotation = 90;
    CHECK(d->setAnnotProps(0, i, q));
    q = readProps(*d, 0, i);
    CHECK(nearly(q.rotation, 90) && sameRect(q.rect, {100, 500, 300, 400}, 0.1f));
    for (const AnnotInfo& a : d->annotations(0))
      if (a.index == i) CHECK(a.rect.normalized().width() < 110 && a.rect.normalized().height() > 195);
  }
  CHECK(!d->annotations(0)[0].locked && d->setAnnotationLocked(0, 0, true));
  CHECK(d->annotations(0)[0].locked && d->setAnnotationLocked(0, 0, false) && !d->annotations(0)[0].locked);
  // Image frame: set a turned box, read it back; the pixels follow.
  const int n = d->pageObjectCount(0);
  CHECK(d->addImage(0, {300, 300, 400, 250}, solidImage(20, 10, {0, 0, 255, 255})));
  RectF b;
  float r = 1;
  CHECK(d->imageFrame(0, n, &b, &r) && sameRect(b, {300, 300, 400, 250}, 0.01f) && nearly(r, 0));
  CHECK(d->setImageFrame(0, n, {200, 400, 300, 350}, 90));
  CHECK(d->imageFrame(0, n, &b, &r) && sameRect(b, {200, 400, 300, 350}, 0.01f) && nearly(r, 90));
  CHECK(d->imageBounds(0).size() == 1 && sameRect(d->imageBounds(0)[0], {225, 425, 275, 325}, 0.5f));
  Image img = d->renderPage(0, 1.f);
  Color in = pixel(img, 250, 792 - 410), out = pixel(img, 210, 792 - 375);
  CHECK(in.b > 200 && in.r < 60 && out.r > 200);
  CHECK(!d->imageFrame(0, n + 1, &b, &r));  // no such object
}

TEST(added_text_mark_link_rect_and_locked_props) {
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  CHECK(d->addText(0, {72, 700}, "added", 14, {0, 0, 0, 255}));
  CHECK(d->addText(0, {72, 650}, "fixture", 14, {0, 0, 0, 255}, {}, 0.f, nullptr, false));
  CHECK(d->isAddedText(0, 0) && !d->isAddedText(0, 1));
  // The mark survives save and reload, and a text edit keeps it.
  auto r = Document::openMemory(d->saveToMemory());
  CHECK(r && r->isAddedText(0, 0) && !r->isAddedText(0, 1));
  CHECK(r->setTextObjectText(0, 0, "edited"));
  int marked = 0;
  for (int i = 0, n = r->pageObjectCount(0); i < n; ++i) marked += r->isAddedText(0, i);
  CHECK(marked == 1);
  // A link moves by its rectangle; a locked one does not, and locked props are refused.
  CHECK(r->addLink(0, {100, 500, 200, 480}, "https://example.com"));
  int li = -1;
  for (const AnnotInfo& a : r->annotations(0))
    if (a.type == AnnotType::Link) li = a.index;
  CHECK(li >= 0 && r->setLinkRect(0, li, {150, 400, 250, 380}));
  for (const AnnotInfo& a : r->annotations(0))
    if (a.index == li) CHECK(sameRect(a.rect.normalized(), RectF{150, 400, 250, 380}.normalized(), 0.5f));
  CHECK(r->setAnnotationLocked(0, li, true) && !r->setLinkRect(0, li, {0, 100, 50, 80}));
  AnnotProps p = propsOf(AnnotType::Square);
  p.rect = {100, 300, 200, 200};
  const int si = r->addAnnot(0, p);
  CHECK(si >= 0 && r->setAnnotationLocked(0, si, true));
  std::string err;
  AnnotProps q = readProps(*r, 0, si);
  q.rotation = 30;
  CHECK(!r->setAnnotProps(0, si, q, &err) && !err.empty());
}

int main() {
  initLibrary();
  return runAllTests();
}
