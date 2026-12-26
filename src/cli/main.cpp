// easypdf-cli - command line front-end for the EasyPdf Editor core.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "easypdf/annotprops.h"
#include "easypdf/convert.h"
#include "easypdf/document.h"
#include "easypdf/signature.h"
#include "easypdf/ocr.h"
#include "easypdf/sealauth.h"
#include "easypdf/seallog.h"
#include "easypdf/structure.h"
#include "easypdf/xfa.h"
#include "fileio.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#endif

using namespace easypdf;

namespace {

struct Args {
  std::vector<std::string> pos;
  std::map<std::string, std::string> opt;                   // last value of each option
  std::vector<std::pair<std::string, std::string>> list;    // every option, in order
  bool has(const std::string& k) const { return opt.count(k) > 0; }
  std::string get(const std::string& k, const std::string& def = {}) const {
    auto it = opt.find(k);
    return it == opt.end() ? def : it->second;
  }
  float getf(const std::string& k, float def) const {
    auto it = opt.find(k);
    return it == opt.end() ? def : std::stof(it->second);
  }
  int geti(const std::string& k, int def) const {
    auto it = opt.find(k);
    return it == opt.end() ? def : std::stoi(it->second);
  }
  std::vector<std::string> all(const std::string& k) const {
    std::vector<std::string> v;
    for (const auto& kv : list)
      if (kv.first == k) v.push_back(kv.second);
    return v;
  }
};

const std::set<std::string> kFlags = {
    "a4", "case", "word", "no-print", "no-copy", "no-modify", "incremental", "linearize",
    "ellipse", "retag", "comments", "bookmarks", "forms", "keep-metadata", "keep-attachments",
    "keep-js", "arrow", "no-border", "force", "record-host", "password-stdin"};
// Options that take several values (joined with spaces), e.g. --rect PAGE X1 Y1 X2 Y2.
const std::map<std::string, int> kArity = {{"rect", 5}};

Args parse(int argc, char** argv, int start) {
  Args a;
  for (int i = start; i < argc; ++i) {
    std::string s = argv[i];
    if (s.size() > 2 && s.rfind("--", 0) == 0) {
      std::string k = s.substr(2), v = "1";
      auto ar = kArity.find(k);
      int n = kFlags.count(k) ? 0 : ar != kArity.end() ? ar->second : 1;
      if (n > 0 && i + n < argc) {
        v.clear();
        for (int j = 0; j < n; ++j) v += (j ? " " : "") + std::string(argv[++i]);
      }
      a.opt[k] = v;
      a.list.emplace_back(k, v);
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

// "<what> failed[: err]"
int fail(const std::string& what, const std::string& err) {
  return fail(what + " failed" + (err.empty() ? "" : ": " + err));
}

std::unique_ptr<Document> load(const std::string& path, const Args& a) {
  std::string err;
  auto d = Document::open(path, a.get("password"), &err);
  if (!d) std::cerr << "error: cannot open " << path << ": " << err << "\n";
  return d;
}

bool save(Document& d, const std::string& path, const Args& a) {
  std::string err;
  if (a.has("incremental") && d.needsFullSave())
    std::cerr << "note: --incremental ignored: after redaction the file is fully rewritten so "
                 "no original object stays in it\n";
  if (!d.save(path, a.has("incremental"), &err)) {
    std::cerr << "error: " << err << "\n";
    return false;
  }
  std::cout << "saved " << path << "\n";
  return true;
}

bool readBytes(const std::string& path, Bytes* out) {
  if (fileio::readAll(path, out)) return true;
  std::cerr << "error: cannot read " << path << "\n";
  return false;
}

int writeBytes(const std::string& path, const Bytes& data) {
  if (!fileio::writeAll(path, data)) return fail("cannot write " + path);
  std::cout << "saved " << path << "\n";
  return 0;
}

// Read IN, run a qpdf structure transform (structure.h) and write the result to OUT.
int transformFile(const Args& a, const std::string& in, const std::string& out,
                  const Transform& fn) {
  Bytes src, dst;
  std::string err;
  if (!readBytes(in, &src)) return 1;
  if (!fn(src, a.get("password"), &dst, &err)) return fail(err.empty() ? "operation failed" : err);
  return writeBytes(out, dst);
}

std::string baseName(const std::string& path) {
  auto s = path.find_last_of("/\\");
  return s == std::string::npos ? path : path.substr(s + 1);
}

bool range(Document& d, const std::string& spec, std::vector<int>* out) {
  if (!parsePageRange(spec, d.pageCount(), out)) {
    std::cerr << "error: bad page range '" << spec << "' (document has " << d.pageCount()
              << " pages)\n";
    return false;
  }
  return true;
}

// --range R when given; empty list (= all pages) otherwise.
bool optRange(Document& d, const Args& a, std::vector<int>* out) {
  out->clear();
  return !a.has("range") || range(d, a.get("range"), out);
}

// 1-based page argument -> 0-based index, -1 (with a message) when out of range.
int pageArg(Document& d, const std::string& s) {
  int pg = std::stoi(s) - 1;
  if (pg >= 0 && pg < d.pageCount()) return pg;
  std::cerr << "error: page " << s << " out of range (document has " << d.pageCount()
            << " pages)\n";
  return -1;
}

// Four numbers X1 Y1 X2 Y2 starting at p[i] (any two opposite corners).
RectF rectArg(const std::vector<std::string>& p, size_t i) {
  return RectF{std::stof(p[i]), std::stof(p[i + 1]), std::stof(p[i + 2]), std::stof(p[i + 3])}
      .normalized();
}

Color parseColor(const std::string& s, Color def) {
  if (s.size() != 7 || s[0] != '#') return def;
  unsigned v = static_cast<unsigned>(std::stoul(s.substr(1), nullptr, 16));
  return {static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v), 255};
}

// Options as "key=value" lines of annotprops.h, set on the annotation just added (the last
// one on the page): the old commands keep their arguments and gain the 0.5 properties.
bool setOpts(Document& d, int pg, const Args& a, std::initializer_list<std::pair<const char*, const char*>> keys) {
  std::string text;
  for (const auto& k : keys)
    if (a.has(k.first)) {
      std::string v = a.get(k.first), e;
      for (char c : v) e += c == '\\' ? "\\\\" : c == '\n' ? "\\n" : std::string(1, c);
      text += std::string(k.second) + "=" + e + "\n";
    }
  if (text.empty()) return true;
  const int idx = int(d.annotations(pg).size()) - 1;
  AnnotProps pr;
  std::string err;
  if (d.annotProps(pg, idx, &pr) && annotPropsFromText(text, &pr) && d.setAnnotProps(pg, idx, pr, &err)) return true;
  std::cerr << "error: bad option value" << (err.empty() ? "" : ": " + err) << "\n";
  return false;
}

// Index of the attachment called `name`, -1 (with a message) when there is none.
int attachmentIndex(Document& d, const std::string& name) {
  auto list = d.attachments();
  for (size_t i = 0; i < list.size(); ++i)
    if (list[i].name == name) return static_cast<int>(i);
  std::cerr << "error: no attachment named " << name << "\n";
  return -1;
}

void printOutline(const std::vector<OutlineItem>& items, int depth) {
  for (const auto& it : items) {
    std::cout << std::string(depth * 2 + 2, ' ') << it.title << "  -> p" << (it.page + 1) << "\n";
    printOutline(it.children, depth + 1);
  }
}

// Lines "level<TAB>page<TAB>title" (both 1-based) -> nested outline. Returns false on bad input.
bool parseOutlineFile(const std::string& text, std::vector<OutlineItem>* roots) {
  std::vector<std::pair<int, OutlineItem*>> stack;  // level, item
  std::istringstream in(text);
  std::string ln;
  while (std::getline(in, ln)) {
    if (!ln.empty() && ln.back() == '\r') ln.pop_back();
    if (ln.empty()) continue;
    auto t1 = ln.find('\t'), t2 = t1 == std::string::npos ? t1 : ln.find('\t', t1 + 1);
    if (t2 == std::string::npos) return false;
    int lvl = std::stoi(ln.substr(0, t1));
    OutlineItem item;
    item.page = std::stoi(ln.substr(t1 + 1, t2 - t1 - 1)) - 1;
    item.title = ln.substr(t2 + 1);
    if (lvl < 1 || item.page < 0) return false;
    while (!stack.empty() && stack.back().first >= lvl) stack.pop_back();
    auto* list = stack.empty() ? roots : &stack.back().second->children;
    list->push_back(item);
    stack.push_back({lvl, &list->back()});
  }
  return true;
}

// Header/footer position names, in the order of hfSlot's slots.
const char* kHfNames[] = {"header-left", "header-center", "header-right",
                          "footer-left", "footer-center", "footer-right"};

// Text slot of a position name ("header-left" ... "footer-right"), or nullptr.
std::string* hfSlot(HeaderFooterOptions& o, const std::string& name) {
  std::string* slots[] = {&o.headerLeft, &o.headerCenter, &o.headerRight,
                          &o.footerLeft, &o.footerCenter, &o.footerRight};
  for (int i = 0; i < 6; ++i)
    if (name == kHfNames[i]) return slots[i];
  return nullptr;
}

void setEnv(const char* key, const std::string& value) {
#ifdef _WIN32
  SetEnvironmentVariableW(fileio::widen(key).c_str(), fileio::widen(value).c_str());
#else
  setenv(key, value.c_str(), 1);
#endif
}

const char* kMetaKeys[] = {"Title", "Author", "Subject", "Keywords", "Creator", "Producer"};

void usage() {
  std::cout <<
      R"(EasyPdf Editor command line tool

usage: easypdf-cli <command> [args] [--password PW]
Pages are 1-based, coordinates are PDF points (origin bottom-left), colours #rrggbb.

Viewing
  info IN                               document information, outline, labels, annotations
  render IN PAGE OUT.png [--scale 2]    render one page
  text IN [RANGE]                       extract text
  search IN QUERY [--case] [--word]     find text
  compare A B                           text diff (+/-); exit 0 identical, 1 different

Pages
  merge OUT IN1 IN2 ...                 concatenate documents
  extract IN RANGE OUT                  copy pages (e.g. 1-3,7) into a new file
  split IN OUTPREFIX                    one file per page
  delete IN RANGE OUT                   delete pages
  rotate IN RANGE DEG OUT               rotate pages by 90/180/270
  move IN RANGE DEST OUT                move pages before DEST
  reverse IN OUT                        reverse the page order
  insert-blank IN AT OUT                insert an A4 page before AT (0 = end)
  insert IN AT OTHER OUT [--range R]    insert pages of OTHER before AT
  crop IN RANGE X1 Y1 X2 Y2 OUT         set the crop box (0 0 0 0 resets it)
  nup IN OUT COLS ROWS                  N-up imposition onto A4
  img2pdf OUT IMG1 IMG2 ... [--a4]      images to PDF

Annotations
  highlight IN QUERY OUT [--color #ffee00] [--type highlight|underline|strikeout|squiggly]
  note IN PAGE X Y TEXT OUT             sticky-note annotation
  rect IN PAGE X1 Y1 X2 Y2 OUT [--ellipse] [--color #ff0000] [--width 2] [--fill #rrggbb]
        [--style solid|dashed|dotted] [--opacity 1]
  ink IN PAGE OUT X1,Y1 X2,Y2 ...       freehand ink stroke
  line IN PAGE X1 Y1 X2 Y2 OUT [--arrow] [--color #dc0000] [--width 2] [--style S]
        [--ends START,END]   ends: none open closed circle square diamond [--fill #rrggbb]
  link IN PAGE X1 Y1 X2 Y2 URL OUT      web link over a rectangle
  textbox IN PAGE X1 Y1 X2 Y2 TEXT OUT [--size 12] [--color] [--font F.ttf] [--no-border]
  stamp IN PAGE X Y TEXT OUT [--color #d00000] [--size 22] [--font F] [--width 2.5]
        [--shape rect|roundrect|circle|ellipse|triangle] [--ring TEXT] [--sub TEXT] [--rotate DEG]
  annots IN                             list annotations
  annot-props IN PAGE INDEX             editable properties as key=value lines
  set-annot IN PAGE INDEX OUT KEY=VALUE...   change them (e.g. color=#0000ff rotation=15)
  delete-annot IN PAGE INDEX OUT        remove an annotation

Content
  add-text IN PAGE X Y TEXT OUT [--size 12] [--color #000000] [--font F.ttf] [--angle 0]
  add-image IN PAGE X Y W H IMAGE OUT   place a PNG/JPEG (signature, stamp, ...)
  watermark IN TEXT OUT [--size 60] [--angle 45] [--color #ff0000] [--opacity 0.25] [--font F]
  page-numbers IN OUT [--pattern "{n} / {N}"] [--size 10] [--pos 0|1|2]
  header-footer IN OUT [--header-left|--header-center|--header-right TEXT]
        [--footer-left|--footer-center|--footer-right TEXT] [--size 10] [--color] [--margin 28]
        [--range R] [--start 1] [--font F]   tokens {n} {N} {date} {file} {bates}
        ({bates}: [--prefix P] [--suffix S] [--digits 6] [--bates-start 1])
  bates IN OUT [--prefix P] [--suffix S] [--start 1] [--digits 6] [--pos footer-right]
  background IN COLOR OUT [--range R]   colour behind the page content
  objects IN PAGE                       list page objects
  edit-text IN PAGE INDEX TEXT OUT [--font F]   replace the text of a text object
  move-object IN PAGE INDEX DX DY OUT   move a page object
  delete-object IN PAGE INDEX OUT       delete a page object
  redact IN OUT [--query TEXT [--case] [--word]] [--rect PAGE X1 Y1 X2 Y2]... [--color #000000]
  flatten IN OUT                        merge annotations/forms into page content

Structure
  autotag IN OUT [--retag] [--lang zh-CN] [--title T] [--ratio 1.2]   make a tagged PDF
  tags IN                               show the structure tree
  bookmarks-auto IN OUT [--levels 3] [--ratio 1.2]   bookmarks from headings
  heading-scan IN FIRST END [--ratio 1.2] [--budget MB] [--password-stdin]   one block of pages for the app's Auto Bookmarks (binary output)
  bookmarks-set IN OUT FILE.txt         bookmarks from lines "level<TAB>page<TAB>title"
  meta IN [OUT --set Key=Value ...]     show or set Title/Author/Subject/Keywords/Creator/Producer
  page-labels IN OUT SPEC               e.g. "1:r,5:D" (page:style[:prefix[:first]])
  sanitize IN OUT [--comments] [--bookmarks] [--forms] [--keep-metadata] [--keep-attachments]
        [--keep-js]                     remove hidden information

OCR (needs the OCR plugin folder in <program>/plugins/ocr)
  ocr IN OUT [--pages 1-3] [--lang zh+en] [--dpi 300] [--force] [--model small|medium]
                                        make scanned pages searchable (invisible text layer);
                                        OUT ending in .txt (or -) writes the recognised text
                                        instead; pages with text are skipped unless --force;
                                        --model uses a larger model pack (plugins/ocr-small,
                                        plugins/ocr-medium: slower, more accurate)

Attachments
  attachments IN                        list embedded files
  attach IN FILE OUT [--name N]         embed a file
  detach IN NAME OUTFILE                save an embedded file
  unattach IN NAME OUT                  remove an embedded file

Forms
  fields IN                             list form fields
  fill IN OUT NAME=VALUE ...            fill form fields
  add-field IN PAGE X1 Y1 X2 Y2 NAME OUT [--type text|checkbox|multiline] [--value V] [--size 0]
  form-export IN OUT.xfdf               export field values
  form-import IN XFDF OUT               import field values
  form-reset IN OUT                     clear text fields

Conversion (Office <-> PDF; needs the office plugin in plugins/office)
  formats                               conversions available on this machine
  convert IN OUT [--engine auto|ms|wps|lo] [--soffice PATH] [--timeout 120]
                                        formats from the extensions: docx/xlsx/pptx/odt/... -> pdf
                                        uses Word/Excel/PowerPoint, WPS or LibreOffice if present;
                                        pdf -> docx/xlsx/pptx/rtf/html/txt is built in

XFA forms (dynamic forms)
  xfa-info IN                           XFA type, packets, AcroForm fields
  xfa-export-data IN OUT.xml            save the form data (datasets packet)
  xfa-import-data IN DATA.xml OUT       replace the form data, fill matching AcroForm fields
  xfa-sync IN OUT                       copy AcroForm values into the XFA data (static forms)
  xfa-drop IN OUT                       remove XFA, keep the AcroForm (static forms)
  xfa-flatten IN OUT [--dpi 150]        static PDF of a dynamic form (needs plugins/xfa)

Security
  encrypt IN OUT --user PW [--owner PW] [--no-print] [--no-copy] [--no-modify]
  decrypt IN OUT --password PW          remove password
  compress IN OUT [--linearize]         recompress streams, object streams

Digital signatures (need the "sign" plugin in plugins/sign next to the program)
  certs                                 certificates available for signing (store, tokens)
  sign IN OUT (--pfx F.p12 --password PW | --cert ID [--password PIN]) [--reason R]
        [--location L] [--contact C] [--name N] [--field NAME]
        [--visible PAGE,X,Y,W,H] [--image IMG] [--font F.ttf]   adds a signature (incremental)
  stamp-sign IN OUT --page N [--annot I | --rect PAGE X1 Y1 X2 Y2] (--pfx F.p12 --password PW | --cert ID)
        [--reason R] [--location L] [--template ID] [--user U] [--record-host] [--log FILE]
                                        sign with a stamp as the visible seal (default: the
                                        page's top stamp); --log appends to a usage log
  seal-log FILE                         list a usage log and check its chain (exit 3: changed)
  seal-info FILE.stamp [--admins DIR]   a protected seal: validity, administrator, authorised
                                        people; trusted when its administrator is in DIR (default:
                                        the admins folder beside it). Exit 3: bad signature / untrusted
  verify IN                             check every signature; exit 0 when all are valid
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

static int run(int argc, char** argv) {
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

  // Worker of the app's Auto Bookmarks (0.7.7): scans pages [FIRST, END) of IN and writes the
  // part (encodeHeadingScan) to stdout; "done" counts go to stderr, one a line. The password,
  // if any, comes on stdin so that it is not in the process list.
  if (cmd == "heading-scan") {
    if (!need(3)) return 1;
    std::string pw = a.get("password"), err;
    if (a.has("password-stdin")) std::getline(std::cin, pw);
    if (a.has("budget")) Document::setParseBudget(uint64_t(std::max(0, a.geti("budget", 0))) << 20);
    auto d = Document::open(p[0], pw, &err);
    if (!d) return fail("cannot open " + p[0] + ": " + err);
    HeadingScan scan;
    int last = -1;
    if (!scanHeadings(*d, std::stoi(p[1]), std::stoi(p[2]), a.getf("ratio", 1.2f), &scan, [&](int done, int total) {
          if (done - last >= 64 || done == total) std::fprintf(stderr, "%d\n", last = done), std::fflush(stderr);
          return true;
        }))
      return 1;
    const std::string out = std::to_string(d->pageCount()) + "\n" + encodeHeadingScan(scan);
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    return std::fwrite(out.data(), 1, out.size(), stdout) == out.size() && std::fflush(stdout) == 0 ? 0 : 1;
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
    for (const char* k : kMetaKeys) {
      auto v = d->metadata(k);
      if (!v.empty()) std::cout << k << ": " << v << "\n";
    }
    for (int i = 0; i < d->pageCount() && i < 20; ++i) {
      auto s = d->pageSize(i);
      std::cout << "  page " << i + 1 << ": " << s.width << " x " << s.height << " pt, rot "
                << d->pageRotation(i) * 90 << ", annots " << d->annotations(i).size();
      auto label = d->pageLabel(i);
      if (!label.empty()) std::cout << ", label " << label;
      std::cout << "\n";
    }
    auto files = d->attachments();
    if (!files.empty()) std::cout << "attachments: " << files.size() << "\n";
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
    if (!optRange(*o, a, &pages)) return 1;
    int at = std::stoi(p[1]) - 1;
    if (!d->importPages(*o, pages, at < 0 ? -1 : at)) return fail("insert failed");
    return save(*d, p[3], a) ? 0 : 1;
  }

  if (cmd == "highlight") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::string t = a.get("type", "highlight");
    AnnotType type = t == "underline"   ? AnnotType::Underline
                     : t == "strikeout" ? AnnotType::StrikeOut
                     : t == "squiggly"  ? AnnotType::Squiggly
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
    const int pg = std::stoi(p[1]) - 1;
    if (!d->addShape(pg, a.has("ellipse") ? AnnotType::Circle : AnnotType::Square, r,
                     parseColor(a.get("color"), {220, 0, 0, 255}), a.getf("width", 2)))
      return fail("shape failed");
    if (!setOpts(*d, pg, a, {{"fill", "fill"}, {"style", "style"}, {"opacity", "opacity"}})) return 1;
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

  if (cmd == "annot-props" || cmd == "set-annot") {
    const bool set = cmd == "set-annot";
    if (!need(set ? 5 : 3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    int pg = pageArg(*d, p[1]);
    if (pg < 0) return 1;
    AnnotProps pr;
    if (!d->annotProps(pg, std::stoi(p[2]), &pr)) return fail("annotation " + p[2] + " cannot be edited");
    if (!set) {
      std::cout << annotPropsToText(pr);
      return 0;
    }
    std::string text, err;
    for (size_t i = 4; i < p.size(); ++i) text += p[i] + "\n";
    if (!annotPropsFromText(text, &pr)) return fail("bad KEY=VALUE (see annot-props for the keys)");
    if (!d->setAnnotProps(pg, std::stoi(p[2]), pr, &err)) return fail(cmd, err);
    return save(*d, p[3], a) ? 0 : 1;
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
      return fail(cmd, err);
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

  // ---- annotations and content -------------------------------------------------------
  if (cmd == "link" || cmd == "line" || cmd == "textbox") {
    const bool text = cmd != "line";  // link and textbox take one more argument
    if (!need(text ? 8 : 7)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    int pg = pageArg(*d, p[1]);
    if (pg < 0) return 1;
    RectF r = rectArg(p, 2);
    std::string err;
    bool ok;
    if (cmd == "link") {
      ok = d->addLink(pg, r, p[6]);
    } else if (cmd == "line") {
      // Not normalised: the arrow points from (X1,Y1) to (X2,Y2).
      ok = d->addLine(pg, {std::stof(p[2]), std::stof(p[3])}, {std::stof(p[4]), std::stof(p[5])},
                      parseColor(a.get("color"), {220, 0, 0, 255}), a.getf("width", 2),
                      a.has("arrow")) &&
           setOpts(*d, pg, a, {{"style", "style"}, {"ends", "ends"}, {"fill", "fill"}});
    } else {
      ok = d->addTextBox(pg, r, p[6], a.getf("size", 12), parseColor(a.get("color"), {0, 0, 0, 255}),
                         a.get("font"), !a.has("no-border"), &err);
    }
    if (!ok) return fail(cmd, err);
    return save(*d, p[text ? 7 : 6], a) ? 0 : 1;
  }

  if (cmd == "stamp") {
    if (!need(6)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    int pg = pageArg(*d, p[1]);
    if (pg < 0) return 1;
    std::string err;
    if (!d->addStamp(pg, {std::stof(p[2]), std::stof(p[3])}, p[4],
                     parseColor(a.get("color"), {208, 0, 0, 255}), a.get("font"),
                     a.getf("size", 22), &err))
      return fail(cmd, err);
    if (!setOpts(*d, pg, a,
                 {{"shape", "shape"}, {"ring", "ring"}, {"sub", "sub"}, {"rotate", "rotation"}, {"width", "width"}}))
      return 1;
    return save(*d, p[5], a) ? 0 : 1;
  }

  if (cmd == "crop") {
    if (!need(7)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::vector<int> pages;
    if (!range(*d, p[1], &pages)) return 1;
    RectF r = rectArg(p, 2);
    for (int i : pages)
      if (!d->setCropBox(i, r)) return fail("crop failed");
    return save(*d, p[6], a) ? 0 : 1;
  }

  if (cmd == "background") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::vector<int> pages;
    if (!optRange(*d, a, &pages)) return 1;
    if (p[1].size() != 7 || p[1][0] != '#') return fail("colour must be #rrggbb");
    if (!d->setBackground(parseColor(p[1], {}), pages)) return fail("background failed");
    return save(*d, p[2], a) ? 0 : 1;
  }

  if (cmd == "header-footer" || cmd == "bates") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    HeaderFooterOptions o;
    if (!optRange(*d, a, &o.pages)) return 1;
    o.fontSize = a.getf("size", 10);
    o.color = parseColor(a.get("color"), {0, 0, 0, 255});
    o.margin = a.getf("margin", 28);
    o.fontFile = a.get("font");
    o.batesPrefix = a.get("prefix");
    o.batesSuffix = a.get("suffix");
    o.batesDigits = a.geti("digits", 6);
    o.fileName = baseName(p[0]);
    // --start numbers the pages for header-footer and the Bates sequence for bates.
    if (cmd == "bates") {
      o.batesStart = a.geti("start", 1);
      std::string* slot = hfSlot(o, a.get("pos", "footer-right"));
      if (!slot) return fail("bad --pos (use header-left ... footer-right)");
      *slot = "{bates}";
    } else {
      o.startNumber = a.geti("start", 1);
      o.batesStart = a.geti("bates-start", 1);
      for (const char* k : kHfNames)
        if (a.has(k)) *hfSlot(o, k) = a.get(k);
    }
    std::string err;
    if (!d->addHeaderFooter(o, &err)) return fail(cmd, err);
    return save(*d, p[1], a) ? 0 : 1;
  }

  if (cmd == "redact") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::map<int, std::vector<RectF>> areas;
    size_t count = 0;
    if (a.has("query"))
      for (const auto& h : d->search(a.get("query"), a.has("case"), a.has("word"))) {
        areas[h.page].insert(areas[h.page].end(), h.rects.begin(), h.rects.end());
        count += h.rects.size();
      }
    for (const auto& spec : a.all("rect")) {
      std::istringstream ss(spec);
      std::vector<std::string> f{std::istream_iterator<std::string>(ss), {}};
      if (f.size() != 5) return fail("--rect needs PAGE X1 Y1 X2 Y2");
      int pg = pageArg(*d, f[0]);
      if (pg < 0) return 1;
      areas[pg].push_back(rectArg(f, 1));
      ++count;
    }
    if (!a.has("query") && !a.has("rect")) return fail("give --query TEXT and/or --rect ...");
    Color fill = parseColor(a.get("color"), {0, 0, 0, 255});
    int changed = 0;
    for (const auto& kv : areas) {
      int n = d->redact(kv.first, kv.second, fill);
      if (n < 0) return fail("redact failed on page " + std::to_string(kv.first + 1));
      changed += n;
    }
    std::cout << "redacted " << count << " area(s) on " << areas.size() << " page(s), " << changed
              << " object(s) removed or changed\n";
    return save(*d, p[1], a) ? 0 : 1;
  }

  if (cmd == "objects") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    int pg = pageArg(*d, p[1]);
    if (pg < 0) return 1;
    static const char* kTypes[] = {"unknown", "text", "path", "image", "shading", "form"};
    for (const auto& o : d->pageObjects(pg)) {
      const RectF& b = o.bounds;
      std::cout << "#" << o.index << " " << kTypes[o.type >= 0 && o.type <= 5 ? o.type : 0] << " ["
                << b.left << "," << b.bottom << "," << b.right << "," << b.top << "]";
      if (o.type == PageObjectInfo::Text)
        std::cout << " size " << o.fontSize << " \"" << o.text << "\"";
      std::cout << "\n";
    }
    return 0;
  }

  if (cmd == "edit-text" || cmd == "move-object" || cmd == "delete-object") {
    const size_t n = cmd == "delete-object" ? 4 : cmd == "edit-text" ? 5 : 6;
    if (!need(n)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    int pg = pageArg(*d, p[1]);
    if (pg < 0) return 1;
    int idx = std::stoi(p[2]);
    std::string err;
    bool ok = cmd == "delete-object" ? d->removePageObject(pg, idx)
              : cmd == "edit-text"   ? d->setTextObjectText(pg, idx, p[3], a.get("font"), &err)
                                     : d->movePageObject(pg, idx, std::stof(p[3]), std::stof(p[4]));
    if (!ok) return fail(cmd, err);
    return save(*d, p[n - 1], a) ? 0 : 1;
  }

  if (cmd == "reverse") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    if (!d->reversePages()) return fail("reverse failed");
    return save(*d, p[1], a) ? 0 : 1;
  }

  if (cmd == "compare") {
    if (!need(2)) return 2;
    auto da = load(p[0], a), db = load(p[1], a);
    if (!da || !db) return 2;
    int diffs = 0;
    for (const auto& l : compareText(*da, *db)) {
      if (l.op == ' ') continue;
      ++diffs;
      std::cout << l.op << " p" << (l.op == '-' ? l.pageA : l.pageB) + 1 << ": " << l.text << "\n";
    }
    std::cout << (diffs ? std::to_string(diffs) + " line(s) differ" : "identical") << "\n";
    return diffs ? 1 : 0;
  }

  // ---- attachments -------------------------------------------------------------------
  if (cmd == "attachments") {
    if (!need(1)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    auto list = d->attachments();
    for (size_t i = 0; i < list.size(); ++i)
      std::cout << "#" << i << " " << list[i].name << " (" << list[i].size << " bytes)\n";
    std::cout << list.size() << " attachment(s)\n";
    return 0;
  }

  if (cmd == "attach") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    Bytes data;
    if (!d || !readBytes(p[1], &data)) return 1;
    if (!d->addAttachment(a.get("name", baseName(p[1])), data)) return fail("attach failed");
    return save(*d, p[2], a) ? 0 : 1;
  }

  if (cmd == "detach" || cmd == "unattach") {
    if (!need(3)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    int idx = attachmentIndex(*d, p[1]);
    if (idx < 0) return 1;
    if (cmd == "unattach") {
      if (!d->removeAttachment(idx)) return fail("remove failed");
      return save(*d, p[2], a) ? 0 : 1;
    }
    Bytes data;
    if (!d->attachmentData(idx, &data)) return fail("cannot read attachment " + p[1]);
    return writeBytes(p[2], data);
  }

  // ---- forms -------------------------------------------------------------------------
  if (cmd == "form-export") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    std::string x = d->exportFormXfdf(baseName(p[0]));
    return writeBytes(p[1], Bytes(x.begin(), x.end()));
  }

  if (cmd == "form-import" || cmd == "form-reset") {
    const bool imp = cmd == "form-import";
    if (!need(imp ? 3 : 2)) return 1;
    auto d = load(p[0], a);
    Bytes x;
    if (!d || (imp && !readBytes(p[1], &x))) return 1;
    int n = imp ? d->importFormXfdf(std::string(x.begin(), x.end())) : d->resetForm();
    if (n < 0) return fail("cannot parse " + p[1]);
    std::cout << (imp ? "set " : "cleared ") << n << " field(s)\n";
    return save(*d, p[imp ? 2 : 1], a) ? 0 : 1;
  }

  if (cmd == "add-field") {
    if (!need(7)) return 1;
    FieldSpec f;
    std::string t = a.get("type", "text");
    if (t == "checkbox")
      f.kind = FieldSpec::Kind::CheckBox;
    else if (t == "multiline")
      f.kind = FieldSpec::Kind::MultiLineText;
    else if (t != "text")
      return fail("--type must be text, checkbox or multiline");
    f.page = std::stoi(p[1]) - 1;
    f.rect = rectArg(p, 2);
    f.name = p[6];
    f.value = a.get("value");
    f.fontSize = a.getf("size", 0);
    return transformFile(a, p[0], p[7], [&](const Bytes& in, const std::string& pw, Bytes* out,
                                            std::string* e) { return addFormField(in, pw, f, out, e); });
  }

  // ---- structure ---------------------------------------------------------------------
  if (cmd == "autotag") {
    if (!need(2)) return 1;
    AutotagOptions o;
    o.retag = a.has("retag");
    o.lang = a.get("lang", o.lang);
    o.title = a.get("title");
    o.headingRatio = a.getf("ratio", o.headingRatio);
    AutotagReport r;
    int rc = transformFile(a, p[0], p[1], [&](const Bytes& in, const std::string& pw, Bytes* out,
                                              std::string* e) { return autotag(in, pw, o, out, &r, e); });
    if (rc == 0)
      std::cout << "tagged " << r.pages << " page(s): " << r.headings << " heading(s), "
                << r.paragraphs << " paragraph(s), " << r.figures << " figure(s), "
                << r.markedContent << " marked-content sequence(s)\n";
    return rc;
  }

  if (cmd == "tags") {
    if (!need(1)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    auto tags = readTags(*d);
    for (const auto& t : tags)
      std::cout << std::string(t.depth * 2, ' ') << t.type
                << (t.page >= 0 ? "  p" + std::to_string(t.page + 1) : std::string())
                << " mcids " << t.mcids.size()
                << (t.title.empty() ? "" : " \"" + t.title + "\"") << "\n";
    if (tags.empty()) std::cout << "no structure tree\n";
    return 0;
  }

  if (cmd == "bookmarks-auto" || cmd == "bookmarks-set") {
    const bool set = cmd == "bookmarks-set";
    if (!need(set ? 3 : 2)) return 1;
    std::vector<OutlineItem> items;
    if (set) {
      Bytes txt;
      if (!readBytes(p[2], &txt)) return 1;
      if (!parseOutlineFile(std::string(txt.begin(), txt.end()), &items))
        return fail(p[2] + ": expected lines \"level<TAB>page<TAB>title\"");
    } else {
      auto d = load(p[0], a);
      if (!d) return 1;
      items = detectHeadings(*d, a.geti("levels", 3), a.getf("ratio", 1.2f));
    }
    int rc = transformFile(a, p[0], p[1], [&](const Bytes& in, const std::string& pw, Bytes* out,
                                              std::string* e) { return writeOutline(in, pw, items, out, e); });
    if (rc == 0) {
      std::cout << (items.empty() ? "no bookmarks (outline removed)\n" : "bookmarks:\n");
      printOutline(items, 0);
    }
    return rc;
  }

  if (cmd == "meta") {
    if (!need(1)) return 1;
    if (p.size() < 2) {
      auto d = load(p[0], a);
      if (!d) return 1;
      for (const char* k : kMetaKeys) std::cout << k << ": " << d->metadata(k) << "\n";
      return 0;
    }
    std::map<std::string, std::string> info;
    for (const auto& kv : a.all("set")) {
      auto eq = kv.find('=');
      std::string k = kv.substr(0, eq);
      if (eq == std::string::npos ||
          std::find(std::begin(kMetaKeys), std::end(kMetaKeys), k) == std::end(kMetaKeys))
        return fail("--set expects Key=Value with Key one of Title Author Subject Keywords "
                    "Creator Producer");
      info[k] = kv.substr(eq + 1);
    }
    if (info.empty()) return fail("nothing to set (use --set Key=Value)");
    return transformFile(a, p[0], p[1], [&](const Bytes& in, const std::string& pw, Bytes* out,
                                            std::string* e) { return setMetadata(in, pw, info, out, e); });
  }

  if (cmd == "page-labels") {
    if (!need(3)) return 1;
    std::vector<PageLabelRange> ranges;
    if (!parsePageLabelSpec(p[2], &ranges)) return fail("bad page-label spec '" + p[2] + "'");
    return transformFile(a, p[0], p[1], [&](const Bytes& in, const std::string& pw, Bytes* out,
                                            std::string* e) { return setPageLabels(in, pw, ranges, out, e); });
  }

  if (cmd == "sanitize") {
    if (!need(2)) return 1;
    SanitizeOptions o;
    o.comments = a.has("comments");
    o.bookmarks = a.has("bookmarks");
    o.formFields = a.has("forms");
    o.metadata = !a.has("keep-metadata");
    o.attachments = !a.has("keep-attachments");
    o.javascript = !a.has("keep-js");
    SanitizeReport r;
    int rc = transformFile(a, p[0], p[1], [&](const Bytes& in, const std::string& pw, Bytes* out,
                                              std::string* e) {
      Bytes flat;  // fields' values would vanish with the fields: bake them into the pages first
      if (o.formFields && !flattenFormPages(in, pw, o.comments, &flat, e)) return false;
      return sanitize(o.formFields ? flat : in, pw, o, out, &r, e);
    });
    if (rc == 0)
      std::cout << "removed " << r.total() << " item(s): metadata " << r.metadata << ", attachments "
                << r.attachments << ", javascript " << r.javascript << ", comments " << r.comments
                << ", bookmarks " << r.bookmarks << ", layers " << r.layers << ", private data "
                << r.privateData << ", form fields " << r.formFields << "\n";
    if (rc == 0 && r.keptUnsafe)
      std::cout << "note: " << r.keptUnsafe
                << " hidden item(s) could not be removed safely and stay hidden by the layer settings\n";
    return rc;
  }

  if (cmd == "certs") {
    std::vector<SigningCert> certs;
    std::string err;
    if (!listSigningCerts(&certs, &err)) return fail("listing certificates", err);
    for (const auto& c : certs)
      std::cout << c.id << "\t" << c.subject << "\tissuer: " << c.issuer << "\tvalid " << c.notBefore << " .. "
                << c.notAfter << (c.onHardware ? "\thardware" : "") << (c.hasPrivateKey ? "" : "\tno key") << "\n";
    std::cout << certs.size() << " certificate(s)\n";
    return 0;
  }

  if (cmd == "sign") {
    if (!need(2)) return 1;
    SignOptions o;
    o.pfxPath = a.get("pfx");
    o.certId = a.get("cert");
    o.password = a.get("password");
    o.reason = a.get("reason");
    o.location = a.get("location");
    o.contactInfo = a.get("contact");
    o.name = a.get("name");
    o.fieldName = a.get("field");
    o.imagePath = a.get("image");
    o.fontFile = a.get("font");
    if (a.has("visible")) {
      float v[5] = {0};
      if (std::sscanf(a.get("visible").c_str(), "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]) != 5)
        return fail("--visible wants PAGE,X,Y,W,H");
      o.visible = true;
      o.page = int(v[0]) - 1;
      o.rect = RectF{v[1], v[2] + v[4], v[1] + v[3], v[2]};
    }
    if (o.pfxPath.empty() && o.certId.empty()) return fail("give --pfx FILE or --cert ID");
    Bytes in, out;
    if (!readBytes(p[0], &in)) return 1;
    std::string err;
    if (!signPdf(in, o, &out, &err)) return fail("signing", err);
    return writeBytes(p[1], out);
  }

  if (cmd == "stamp-sign") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    int pg = -1, idx = a.geti("annot", -1);
    PointF at{0, 0};
    bool byPoint = false;
    if (a.has("rect")) {
      float v[5];
      if (std::sscanf(a.get("rect").c_str(), "%f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4]) != 5)
        return fail("--rect wants PAGE X1 Y1 X2 Y2");
      pg = pageArg(*d, std::to_string(int(v[0])));
      at = PointF{(v[1] + v[3]) / 2, (v[2] + v[4]) / 2};
      byPoint = true;
    } else {
      pg = pageArg(*d, a.get("page", "1"));
    }
    if (pg < 0) return 1;
    int found = -1;
    for (const AnnotInfo& x : d->annotations(pg)) {
      if (x.type != AnnotType::Stamp) continue;
      RectF r = x.rect.normalized();
      if (idx >= 0 ? x.index == idx
                   : !byPoint || (at.x >= r.left && at.x <= r.right && at.y >= r.bottom && at.y <= r.top))
        found = x.index;  // the last match is the top one
    }
    AnnotProps props;
    if (found < 0 || !d->annotProps(pg, found, &props) || props.isTextBox)
      return fail("no stamp found on page " + std::to_string(pg + 1));
    SignOptions o;
    o.pfxPath = a.get("pfx");
    o.certId = a.get("cert");
    o.password = a.get("password");
    if (o.pfxPath.empty() && o.certId.empty()) return fail("give --pfx FILE or --cert ID");
    o.page = pg;
    o.sealAnnot = found;
    o.sealText = props.ringText.empty() ? props.text : props.text.empty() ? props.ringText : props.ringText + " " + props.text;
    o.reason = a.get("reason", o.sealText.empty() ? "Seal" : "Seal: " + o.sealText);
    o.location = a.get("location");
    o.sealTemplate = a.get("template");
    o.sealUser = a.get("user", osUserName());
    if (a.has("record-host")) o.sealHost = hostName();
    Bytes in, out;
    if (!readBytes(p[0], &in)) return 1;
    std::string err;
    const bool ok = signPdf(in, o, &out, &err);
    int rc = ok ? writeBytes(p[1], out) : fail("signing", err);
    if (a.has("log")) {
      SealLogEntry e;
      e.file = baseName(p[1]);
      e.page = pg + 1;
      e.templateId = o.sealTemplate;
      e.text = o.sealText;
      std::vector<SignatureInfo> sigs;
      if (ok && rc == 0) verifySignatures(out, &sigs);
      if (!sigs.empty()) e.cert = sigs.back().signer.empty() ? sigs.back().name : sigs.back().signer;
      e.user = o.sealUser;
      e.result = ok && rc == 0 ? "signed" : "failed: " + (err.empty() ? std::string("cannot write the file") : err);
      std::string lerr;
      if (!appendSealLog(a.get("log"), e, &lerr)) std::cerr << "warning: usage log: " << lerr << "\n";
    }
    return rc;
  }

  if (cmd == "seal-log") {
    if (!need(1)) return 1;
    std::vector<SealLogEntry> log;
    int bad = -1;
    std::string err;
    if (!readSealLog(p[0], &log, &bad, &err)) return fail(err);
    for (size_t i = 0; i < log.size(); ++i) {
      const SealLogEntry& e = log[i];
      std::cout << (bad >= 0 && int(i) >= bad ? "! " : "  ") << e.time << "  " << e.file << "  p" << e.page << "  "
                << e.text << (e.templateId.empty() ? "" : " [" + e.templateId + "]") << "  " << e.cert << "  "
                << e.user << "  " << e.result << "\n";
    }
    if (bad >= 0) {
      std::cout << log.size() << " entries; entry " << bad + 1 << " was changed, or one before it removed\n";
      return 3;
    }
    std::cout << log.size() << " entries, chain intact\n";
    return 0;
  }

  if (cmd == "seal-info") {
    if (!need(1)) return 1;
    std::string admins = a.get("admins");
    if (admins.empty()) {
      const size_t slash = p[0].find_last_of("/\\");
      admins = sealAdminsDir(slash == std::string::npos ? "." : p[0].substr(0, slash));
    }
    const bool check = (sealKeyFunctions() & kSealVerifyWith) != 0;
    SealInfo i;
    std::string err;
    const SealStatus st = readSealInfo(p[0], admins, check, &i, &err);
    if (st != SealStatus::Ok) return fail(err.empty() ? sealStatusText(st) : err);
    auto day = [](int64_t t) {
      const std::time_t tt = std::time_t(t);
      const std::tm* g = std::gmtime(&tt);  // null for a year out of range (unchecked files too)
      char b[32];
      if (!g || !std::strftime(b, sizeof b, "%Y-%m-%d %H:%M UTC", g)) return std::to_string(t) + " (Unix time)";
      return std::string(b);
    };
    std::cout << "seal:        " << i.name << "\nid:          " << i.id << "\nvalid:       from " << day(i.notBefore)
              << (i.notAfter ? " until " + day(i.notAfter) : std::string(", permanent")) << "\ncode:        "
              << i.digits << " digits, "
              << (i.everyMinutes ? "once per " + std::to_string(i.everyMinutes) + " min of use" : std::string("every use"))
              << "\nadmin:       " << i.admin.subject << "\nfingerprint: " << fingerprintText(i.admin.thumbprint)
              << "\ntrusted:     " << (i.adminTrusted ? "yes" : "no") << "\nsignature:   "
              << (!check ? "not checked (the sign plugin has no key functions)" : i.signatureValid ? "valid" : "INVALID")
              << "\n";
    for (size_t k = 0; k < i.authorized.size(); ++k)
      std::cout << (k ? "             " : "authorised:  ") << i.authorized[k].subject << "\n";
    return (check && !i.signatureValid) || !i.adminTrusted ? 3 : 0;
  }

  if (cmd == "verify") {
    if (!need(1)) return 1;
    Bytes in;
    if (!readBytes(p[0], &in)) return 1;
    std::vector<SignatureInfo> sigs;
    std::string err;
    bool checked = verifySignatures(in, &sigs, &err);
    if (!err.empty()) std::cerr << "note: " << err << "\n";
    int bad = 0;
    for (size_t i = 0; i < sigs.size(); ++i) {
      const auto& s = sigs[i];
      std::cout << "signature " << i + 1 << ": " << s.fieldName << ": " << signatureStatusName(s.status) << "\n";
      if (!s.signer.empty()) std::cout << "  signer:    " << s.signer << "\n";
      if (!s.signingTime.empty() || !s.time.empty())
        std::cout << "  time:      " << (s.signingTime.empty() ? s.time : s.signingTime) << "\n";
      if (!s.reason.empty()) std::cout << "  reason:    " << s.reason << "\n";
      if (!s.location.empty()) std::cout << "  location:  " << s.location << "\n";
      std::cout << "  format:    " << s.subFilter << ", revision " << s.revision << " of " << s.revisions
                << (s.coversWholeFile ? ", covers the whole file" : "") << "\n";
      if (s.page >= 0)
        std::cout << "  field:     page " << s.page + 1 << (s.visible ? ", visible" : ", invisible") << "\n";
      if (s.seal)
        std::cout << "  seal:      " << s.sealText << (s.sealTemplate.empty() ? "" : " [" + s.sealTemplate + "]")
                  << (s.sealUser.empty() ? "" : ", used by " + s.sealUser)
                  << (s.sealHost.empty() ? "" : " on " + s.sealHost) << "\n";
      if (!s.sealId.empty())
        std::cout << "  protected: seal " << s.sealId << ", authorised " << s.sealAuthorized << ", auth=" << s.sealAuth
                  << "\n";
      if (s.laterChanges == LaterChanges::Signatures) std::cout << "  later:     only signatures were added\n";
      if (!s.message.empty()) std::cout << "  note:      " << s.message << "\n";
      if (s.status != SignatureStatus::Valid) ++bad;
    }
    std::cout << sigs.size() << " signature(s), " << sigs.size() - bad << " valid\n";
    if (!checked && !sigs.empty()) return 2;
    return bad ? 3 : 0;
  }

  // ---- OCR (plugin) -------------------------------------------------------------------
  if (cmd == "ocr") {
    if (!need(2)) return 1;
    auto d = load(p[0], a);
    if (!d) return 1;
    OcrOptions o;
    if (!range(*d, a.get("pages", a.get("range", "1-")), &o.pages)) return 1;
    o.lang = a.get("lang", o.lang);
    o.dpi = a.geti("dpi", o.dpi);
    o.force = a.has("force");
    o.model = a.get("model");
    std::string err;
    const std::string& outPath = p[1];
    bool toText = outPath == "-" || (outPath.size() > 4 && outPath.compare(outPath.size() - 4, 4, ".txt") == 0);
    if (toText) {
      std::vector<OcrPageResult> res;
      if (!ocrRecognize(*d, o, &res, &err)) return fail("ocr", err);
      std::string text = ocrResultText(res);
      if (outPath == "-") {
        std::cout << text;
        return 0;
      }
      return writeBytes(outPath, Bytes(text.begin(), text.end()));
    }
    OcrReport r;
    auto nd = ocrPages(*d, o, &r, nullptr, &err);
    if (!nd) return fail("ocr", err);
    if (!save(*nd, outPath, a)) return 1;
    std::cout << "recognised " << r.recognised << " page(s), " << r.words << " word(s); skipped "
              << r.skipped << " page(s) that already have text\n";
    return 0;
  }
  // ---- conversion (office plugin) and XFA forms ------------------------------------------
  if (cmd == "formats") {
    std::string err, f = conversionFormats(&err);
    if (f.empty()) return fail(err.empty() ? "no conversions available" : err);
    std::cout << f << "\n";
    return 0;
  }
  if (cmd == "convert") {
    if (!need(2)) return 1;
    if (a.has("engine")) setEnv("EASYPDF_OFFICE_ENGINE", a.get("engine"));
    if (a.has("soffice")) setEnv("EASYPDF_SOFFICE", a.get("soffice"));
    if (a.has("timeout")) setEnv("EASYPDF_OFFICE_TIMEOUT", a.get("timeout"));
    std::string err, log;
    bool ok = convertFile(p[0], p[1], &err, nullptr, &log);
    std::cout << log;
    if (!ok) return fail("convert", err);
    std::cout << "saved " << p[1] << "\n";
    return 0;
  }
  if (cmd == "xfa-info") {
    if (!need(1)) return 1;
    Bytes in;
    XfaInfo info;
    std::string err;
    if (!readBytes(p[0], &in)) return 1;
    if (!xfaInfo(in, a.get("password"), &info, &err)) return fail("xfa-info", err);
    const char* kinds[] = {"none", "static (XFA + AcroForm)", "dynamic"};
    std::cout << "xfa:       " << kinds[static_cast<int>(info.kind)] << "\n";
    if (info.kind == XfaKind::None) return 0;
    std::cout << "needs rendering: " << (info.needsRendering ? "yes" : "no") << "\n"
              << "acroform fields: " << info.acroFields << "\n"
              << "datasets:  " << info.datasetsSize << " bytes\n"
              << "packets:  ";
    for (const auto& pk : info.packets) std::cout << " " << pk;
    const char* plugin = xfaEngineInstalled()   ? "xfa plugin and engine present"
                         : xfaPluginAvailable() ? "xfa plugin present, engine missing (run fetch-pdfium-xfa in plugins/xfa)"
                                                : "no xfa plugin";
    std::cout << "\nplugin:    " << plugin << "\n";
    return 0;
  }
  if (cmd == "xfa-export-data") {
    if (!need(2)) return 1;
    Bytes in;
    std::string xml, err;
    if (!readBytes(p[0], &in)) return 1;
    if (!exportXfaData(in, a.get("password"), &xml, &err)) return fail("xfa-export-data", err);
    return writeBytes(p[1], Bytes(xml.begin(), xml.end()));
  }
  if (cmd == "xfa-import-data") {
    if (!need(3)) return 1;
    Bytes xml;
    if (!readBytes(p[1], &xml)) return 1;
    XfaImportReport r;
    int rc = transformFile(a, p[0], p[2], [&](const Bytes& in, const std::string& pw, Bytes* out,
                                              std::string* e) {
      return importXfaData(in, pw, std::string(xml.begin(), xml.end()), out, &r, e);
    });
    if (rc == 0)
      std::cout << "filled " << r.fieldsSet << " AcroForm field(s), " << r.fieldsMissing
                << " without data\n";
    return rc;
  }
  if (cmd == "xfa-sync" || cmd == "xfa-drop") {
    if (!need(2)) return 1;
    int n = 0;
    const bool sync = cmd == "xfa-sync";
    int rc = transformFile(a, p[0], p[1], [&](const Bytes& in, const std::string& pw, Bytes* out,
                                              std::string* e) {
      return sync ? syncXfaData(in, pw, out, &n, e) : removeXfa(in, pw, out, e);
    });
    if (rc == 0 && sync) std::cout << "wrote " << n << " value(s) into the XFA data\n";
    return rc;
  }
  if (cmd == "xfa-flatten") {
    if (!need(2)) return 1;
    std::string err;
    if (!xfaFlatten(p[0], a.get("password"), p[1], a.geti("dpi", 150), &err)) return fail("xfa-flatten", err);
    std::cout << "saved " << p[1] << "\n";
    return 0;
  }

  usage();
  return fail("unknown command: " + cmd);
}

int main(int argc, char** argv) {
#ifdef _WIN32
  utf8Argv(&argc, &argv);
#endif
  try {
    return run(argc, argv);
  } catch (const std::exception& e) {  // std::stoi / std::stof on a bad number
    return fail(std::string("bad argument (") + e.what() + ")");
  }
}
