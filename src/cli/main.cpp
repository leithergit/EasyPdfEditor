// easypdf-cli - command line front-end for the EasyPdf Editor core.
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "easypdf/document.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

using namespace easypdf;

namespace {

struct Args {
  std::vector<std::string> pos;
  std::map<std::string, std::string> opt;
  bool has(const std::string& k) const { return opt.count(k) > 0; }
  std::string get(const std::string& k, const std::string& def = {}) const {
    auto it = opt.find(k);
    return it == opt.end() ? def : it->second;
  }
  float getf(const std::string& k, float def) const {
    auto it = opt.find(k);
    return it == opt.end() ? def : std::stof(it->second);
  }
};

const std::set<std::string> kFlags = {"a4", "case", "word", "no-print", "no-copy", "no-modify",
                                      "incremental", "linearize"};

Args parse(int argc, char** argv, int start) {
  Args a;
  for (int i = start; i < argc; ++i) {
    std::string s = argv[i];
    if (s.size() > 2 && s.rfind("--", 0) == 0) {
      std::string k = s.substr(2);
      if (kFlags.count(k) || i + 1 >= argc) {
        a.opt[k] = "1";
      } else {
        a.opt[k] = argv[++i];
      }
    } else {
      a.pos.push_back(s);
    }
  }
  return a;
}

int fail(const std::string& msg) {
  std::cerr << "error: " << msg << "\n";
  return 1;
}

std::unique_ptr<Document> load(const std::string& path, const Args& a) {
  std::string err;
  auto d = Document::open(path, a.get("password"), &err);
  if (!d) std::cerr << "error: cannot open " << path << ": " << err << "\n";
  return d;
}

bool save(Document& d, const std::string& path, const Args& a) {
  std::string err;
  if (!d.save(path, a.has("incremental"), &err)) {
    std::cerr << "error: " << err << "\n";
    return false;
  }
  std::cout << "saved " << path << "\n";
  return true;
}

bool range(Document& d, const std::string& spec, std::vector<int>* out) {
  if (!parsePageRange(spec, d.pageCount(), out)) {
    std::cerr << "error: bad page range '" << spec << "' (document has " << d.pageCount()
              << " pages)\n";
    return false;
  }
  return true;
}

Color parseColor(const std::string& s, Color def) {
  if (s.size() != 7 || s[0] != '#') return def;
  unsigned v = static_cast<unsigned>(std::stoul(s.substr(1), nullptr, 16));
  return {static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v), 255};
}

void printOutline(const std::vector<OutlineItem>& items, int depth) {
  for (const auto& it : items) {
    std::cout << std::string(depth * 2 + 2, ' ') << it.title << "  -> p" << (it.page + 1) << "\n";
    printOutline(it.children, depth + 1);
  }
}

void usage() {
  std::cout <<
      R"(EasyPdf Editor command line tool

usage: easypdf-cli <command> [args] [--password PW]

  info IN                               document information, outline, annotations
  render IN PAGE OUT.png [--scale 2]    render one page (PAGE is 1-based)
  text IN [RANGE]                       extract text
  search IN QUERY [--case] [--word]     find text
  merge OUT IN1 IN2 ...                 concatenate documents
  extract IN RANGE OUT                  copy pages (e.g. 1-3,7) into a new file
  split IN OUTPREFIX                    one file per page
  delete IN RANGE OUT                   delete pages
  rotate IN RANGE DEG OUT               rotate pages by 90/180/270
  move IN RANGE DEST OUT                move pages before DEST (1-based)
  insert-blank IN AT OUT                insert an A4 page before AT (1-based, 0 = end)
  insert IN AT OTHER OUT [--range R]    insert pages of OTHER before AT
  highlight IN QUERY OUT [--color #ffee00] [--type highlight|underline|strikeout]
  note IN PAGE X Y TEXT OUT             sticky-note annotation
  rect IN PAGE X1 Y1 X2 Y2 OUT [--ellipse] [--color #ff0000] [--width 2]
  ink IN PAGE OUT X1,Y1 X2,Y2 ...       freehand ink stroke
  annots IN                             list annotations
  delete-annot IN PAGE INDEX OUT        remove an annotation
  add-text IN PAGE X Y TEXT OUT [--size 12] [--color #000000] [--font F.ttf]
  add-image IN PAGE X Y W H IMAGE OUT   place a PNG/JPEG (signature, stamp, ...)
  watermark IN TEXT OUT [--size 60] [--angle 45] [--color #ff0000] [--opacity 0.25] [--font F]
  page-numbers IN OUT [--pattern "{n} / {N}"] [--size 10] [--pos 0|1|2]
  img2pdf OUT IMG1 IMG2 ... [--a4]      images to PDF
  nup IN OUT COLS ROWS                  N-up imposition onto A4
  fields IN                             list form fields
  fill IN OUT NAME=VALUE ...            fill form fields
  flatten IN OUT                        merge annotations/forms into page content
  encrypt IN OUT --user PW [--owner PW] [--no-print] [--no-copy] [--no-modify]
  decrypt IN OUT --password PW          remove password
  compress IN OUT [--linearize]         recompress streams, object streams
)";
}

}  // namespace

#ifdef _WIN32
// Windows hands main() its arguments in the ANSI code page, which loses
// Chinese file names. Rebuild argv as UTF-8 from the wide command line.
static std::vector<std::string> g_utf8Args;
static std::vector<char*> g_utf8Argv;
static void utf8Argv(int* argc, char*** argv) {
  int n = 0;
  LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n);
  if (!w) return;
  for (int i = 0; i < n; ++i) {
    int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(len > 0 ? len - 1 : 0), '\0');
    if (len > 1) WideCharToMultiByte(CP_UTF8, 0, w[i], -1, &s[0], len, nullptr, nullptr);
    g_utf8Args.push_back(s);
  }
  LocalFree(w);
  for (auto& s : g_utf8Args) g_utf8Argv.push_back(&s[0]);
  g_utf8Argv.push_back(nullptr);
  *argc = n;
  *argv = g_utf8Argv.data();
  SetConsoleOutputCP(CP_UTF8);
}
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
  utf8Argv(&argc, &argv);
#endif
  if (argc < 2) {
    usage();
    return 1;
  }
  std::string cmd = argv[1];
  Args a = parse(argc, argv, 2);
  auto& p = a.pos;
  auto need = [&](size_t n) {
    if (p.size() < n) {
      usage();
      return false;
    }
    return true;
  };

  if (cmd == "help" || cmd == "--help" || cmd == "-h") {
    usage();
    return 0;
  }

  if (cmd == "info") {
    if (!need(1)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::cout << "file:      " << p[0] << "\n";
    std::cout << "version:   1." << d->fileVersion() % 10 << "\n";
    std::cout << "pages:     " << d->pageCount() << "\n";
    std::cout << "encrypted: " << (d->isEncrypted() ? "yes" : "no") << "\n";
    std::cout << "form:      " << (d->hasForm() ? "yes" : "no") << "\n";
    for (const char* k : {"Title", "Author", "Subject", "Creator", "Producer"}) {
      auto v = d->metadata(k);
      if (!v.empty()) std::cout << k << ": " << v << "\n";
    }
    for (int i = 0; i < d->pageCount() && i < 20; ++i) {
      auto s = d->pageSize(i);
      std::cout << "  page " << i + 1 << ": " << s.width << " x " << s.height << " pt, rot "
                << d->pageRotation(i) * 90 << ", annots " << d->annotations(i).size() << "\n";
    }
    auto ol = d->outline();
    if (!ol.empty()) {
      std::cout << "outline:\n";
      printOutline(ol, 0);
    }
    return 0;
  }

  if (cmd == "render") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    int pg = std::stoi(p[1]) - 1;
    if (pg < 0 || pg >= d->pageCount()) return fail("page out of range");
    Image img = d->renderPage(pg, a.getf("scale", 2.f));
    if (!img.savePng(p[2])) return fail("cannot write " + p[2]);
    std::cout << "rendered page " << pg + 1 << " -> " << p[2] << " (" << img.width << "x"
              << img.height << ")\n";
    return 0;
  }

  if (cmd == "text") {
    if (!need(1)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::vector<int> pages;
    if (!range(*d, p.size() > 1 ? p[1] : "all", &pages)) return 1;
    for (int i : pages) std::cout << "--- page " << i + 1 << " ---\n" << d->pageText(i) << "\n";
    return 0;
  }

  if (cmd == "search") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    auto hits = d->search(p[1], a.has("case"), a.has("word"));
    for (const auto& h : hits)
      std::cout << "page " << h.page + 1 << " char " << h.charIndex << ": \""
                << d->textRange(h.page, h.charIndex, h.charCount) << "\"\n";
    std::cout << hits.size() << " match(es)\n";
    return 0;
  }

  if (cmd == "merge") {
    if (!need(3)) return 1;
    auto out = Document::createNew();
    for (size_t i = 1; i < p.size(); ++i) {
      auto d = load(p[i], a);
      if (!d) return 1;
      if (!out->importPages(*d)) return fail("import failed: " + p[i]);
    }
    std::cout << "merged " << p.size() - 1 << " files, " << out->pageCount() << " pages\n";
    return save(*out, p[0], a) ? 0 : 1;
  }

  if (cmd == "extract") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::vector<int> pages;
    if (!range(*d, p[1], &pages)) return 1;
    auto out = d->extractPages(pages);
    if (!out) return fail("extract failed");
    return save(*out, p[2], a) ? 0 : 1;
  }

  if (cmd == "split") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    for (int i = 0; i < d->pageCount(); ++i) {
      auto out = d->extractPages({i});
      if (!out || !save(*out, p[1] + "-" + std::to_string(i + 1) + ".pdf", a)) return 1;
    }
    return 0;
  }

  if (cmd == "delete") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::vector<int> pages;
    if (!range(*d, p[1], &pages)) return 1;
    if (static_cast<int>(pages.size()) >= d->pageCount()) return fail("cannot delete every page");
    d->deletePages(pages);
    return save(*d, p[2], a) ? 0 : 1;
  }

  if (cmd == "rotate") {
    if (!need(4)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::vector<int> pages;
    if (!range(*d, p[1], &pages)) return 1;
    int q = std::stoi(p[2]) / 90;
    for (int i : pages) d->rotatePage(i, q);
    return save(*d, p[3], a) ? 0 : 1;
  }

  if (cmd == "move") {
    if (!need(4)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::vector<int> pages;
    if (!range(*d, p[1], &pages)) return 1;
    int dest = std::stoi(p[2]) - 1;
    // FPDF_MovePages's dest is the index in the *resulting* document.
    if (dest < 0 || dest + static_cast<int>(pages.size()) > d->pageCount())
      return fail("bad destination");
    if (!d->movePages(pages, dest)) return fail("move failed");
    return save(*d, p[3], a) ? 0 : 1;
  }

  if (cmd == "insert-blank") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    int at = std::stoi(p[1]) - 1;
    d->insertBlankPage(at < 0 ? d->pageCount() : at);
    return save(*d, p[2], a) ? 0 : 1;
  }

  if (cmd == "insert") {
    if (!need(4)) return 1;
    auto d = load(p[0], a);
    auto o = load(p[2], a);
    if (!d || !o) return 1;
    std::vector<int> pages;
    if (a.has("range") && !range(*o, a.get("range"), &pages)) return 1;
    int at = std::stoi(p[1]) - 1;
    if (!d->importPages(*o, pages, at < 0 ? -1 : at)) return fail("insert failed");
    return save(*d, p[3], a) ? 0 : 1;
  }

  if (cmd == "highlight") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::string t = a.get("type", "highlight");
    AnnotType type = t == "underline" ? AnnotType::Underline
                     : t == "strikeout" ? AnnotType::StrikeOut
                                        : AnnotType::Highlight;
    Color c = parseColor(a.get("color"), type == AnnotType::Highlight ? Color{255, 230, 0, 255}
                                                                       : Color{220, 0, 0, 255});
    auto hits = d->search(p[1], a.has("case"), a.has("word"));
    for (const auto& h : hits) d->addMarkup(h.page, type, h.rects, c);
    std::cout << "marked " << hits.size() << " match(es)\n";
    return save(*d, p[2], a) ? 0 : 1;
  }

  if (cmd == "note") {
    if (!need(6)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    if (!d->addNote(std::stoi(p[1]) - 1, {std::stof(p[2]), std::stof(p[3])}, p[4],
                    {255, 220, 0, 255}, a.get("author")))
      return fail("note failed");
    return save(*d, p[5], a) ? 0 : 1;
  }

  if (cmd == "rect") {
    if (!need(7)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    RectF r{std::stof(p[2]), std::stof(p[3]), std::stof(p[4]), std::stof(p[5])};
    if (!d->addShape(std::stoi(p[1]) - 1, a.has("ellipse") ? AnnotType::Circle : AnnotType::Square,
                     r, parseColor(a.get("color"), {220, 0, 0, 255}), a.getf("width", 2)))
      return fail("shape failed");
    return save(*d, p[6], a) ? 0 : 1;
  }

  if (cmd == "ink") {
    if (!need(5)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::vector<PointF> stroke;
    for (size_t i = 3; i < p.size(); ++i) {
      auto c = p[i].find(',');
      if (c == std::string::npos) return fail("points must be X,Y");
      stroke.push_back({std::stof(p[i].substr(0, c)), std::stof(p[i].substr(c + 1))});
    }
    if (!d->addInk(std::stoi(p[1]) - 1, {stroke}, parseColor(a.get("color"), {0, 0, 220, 255}),
                   a.getf("width", 2)))
      return fail("ink failed");
    return save(*d, p[2], a) ? 0 : 1;
  }

  if (cmd == "annots") {
    if (!need(1)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    for (int i = 0; i < d->pageCount(); ++i)
      for (const auto& an : d->annotations(i))
        std::cout << "page " << i + 1 << " #" << an.index << " " << annotTypeName(an.type) << " ["
                  << an.rect.left << "," << an.rect.bottom << "," << an.rect.right << ","
                  << an.rect.top << "]" << (an.contents.empty() ? "" : " \"" + an.contents + "\"")
                  << "\n";
    return 0;
  }

  if (cmd == "delete-annot") {
    if (!need(4)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    if (!d->removeAnnotation(std::stoi(p[1]) - 1, std::stoi(p[2]))) return fail("remove failed");
    return save(*d, p[3], a) ? 0 : 1;
  }

  if (cmd == "add-text") {
    if (!need(6)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::string err;
    if (!d->addText(std::stoi(p[1]) - 1, {std::stof(p[2]), std::stof(p[3])}, p[4],
                    a.getf("size", 12), parseColor(a.get("color"), {0, 0, 0, 255}), a.get("font"),
                    a.getf("angle", 0), &err))
      return fail("add-text failed: " + err);
    return save(*d, p[5], a) ? 0 : 1;
  }

  if (cmd == "add-image") {
    if (!need(8)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    float x = std::stof(p[2]), y = std::stof(p[3]), w = std::stof(p[4]), h = std::stof(p[5]);
    std::string err;
    Image img = Image::fromFile(p[6], &err);
    if (img.isNull()) return fail(err);
    if (!d->addImage(std::stoi(p[1]) - 1, {x, y + h, x + w, y}, img, a.getf("opacity", 1)))
      return fail("add-image failed");
    return save(*d, p[7], a) ? 0 : 1;
  }

  if (cmd == "watermark") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    Color c = parseColor(a.get("color"), {255, 0, 0, 255});
    c.a = static_cast<uint8_t>(255 * a.getf("opacity", 0.25f));
    if (!d->addWatermark(p[1], a.getf("size", 60), c, a.getf("angle", 45), a.get("font")))
      return fail("watermark failed (non-Latin text needs --font)");
    return save(*d, p[2], a) ? 0 : 1;
  }

  if (cmd == "page-numbers") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    if (!d->addPageNumbers(a.get("pattern", "{n} / {N}"), a.getf("size", 10),
                           static_cast<int>(a.getf("pos", 0))))
      return fail("page numbering failed");
    return save(*d, p[1], a) ? 0 : 1;
  }

  if (cmd == "img2pdf") {
    if (!need(2)) return 1;
    auto d = Document::createNew();
    for (size_t i = 1; i < p.size(); ++i) {
      std::string err;
      if (!d->appendImagePage(p[i], a.has("a4"), &err)) return fail(p[i] + ": " + err);
    }
    return save(*d, p[0], a) ? 0 : 1;
  }

  if (cmd == "nup") {
    if (!need(4)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    int cols = std::stoi(p[2]), rows = std::stoi(p[3]);
    bool landscape = cols > rows;
    auto out = d->nUp(landscape ? 842 : 595, landscape ? 595 : 842, cols, rows);
    if (!out) return fail("n-up failed");
    return save(*out, p[1], a) ? 0 : 1;
  }

  if (cmd == "fields") {
    if (!need(1)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    for (const auto& f : d->formFields())
      std::cout << "page " << f.page + 1 << " type " << f.type << " " << f.name << " = \""
                << f.value << "\"\n";
    return 0;
  }

  if (cmd == "fill") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    for (size_t i = 2; i < p.size(); ++i) {
      auto eq = p[i].find('=');
      if (eq == std::string::npos) return fail("expected NAME=VALUE");
      if (!d->setFormFieldValue(p[i].substr(0, eq), p[i].substr(eq + 1)))
        return fail("no such field: " + p[i].substr(0, eq));
    }
    return save(*d, p[1], a) ? 0 : 1;
  }

  if (cmd == "flatten") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    for (int i = 0; i < d->pageCount(); ++i) d->flattenPage(i);
    return save(*d, p[1], a) ? 0 : 1;
  }

  if (cmd == "encrypt" || cmd == "decrypt" || cmd == "compress") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    Document::WriteOptions o;
    o.optimize = true;
    o.linearize = a.has("linearize");
    if (cmd == "encrypt") {
      if (!a.has("user") && !a.has("owner")) return fail("--user and/or --owner required");
      o.encrypt = true;
      o.userPassword = a.get("user");
      o.ownerPassword = a.get("owner");
      o.allowPrint = !a.has("no-print");
      o.allowCopy = !a.has("no-copy");
      o.allowModify = !a.has("no-modify");
    }
    std::string err;
    if (!d->saveWithQpdf(p[1], o, &err)) return fail(err);
    std::cout << "saved " << p[1] << "\n";
    return 0;
  }

  usage();
  return fail("unknown command: " + cmd);
}
