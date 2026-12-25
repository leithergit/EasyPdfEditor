// Shared test helpers: a tiny CHECK/TEST framework and PDFs built in code.
#pragma once
#include <cstdlib>
#include <cstdio>
#include <functional>
#include <iostream>
#include <memory>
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
    d->addText(i, {72, 700}, "Hello World page " + std::to_string(i + 1), 24, {0, 0, 0, 255}, {}, 0.f, nullptr, false);
    d->addText(i, {72, 650}, "The quick brown fox jumps over the lazy dog", 14, {0, 0, 0, 255}, {}, 0.f, nullptr, false);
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


// EASYPDF_TEST_FILTER=substr runs only the tests whose name contains substr;
// EASYPDF_TEST_FILTER==name runs that one; EASYPDF_TEST_SKIP=substr leaves out those whose name contains it.
struct Ln {
  float y, size;
  std::string text;
};
// One entry per page, each a list of lines at x = 72 (Helvetica, black).
static std::unique_ptr<Document> docFromLines(const std::vector<std::vector<Ln>>& pages) {
  auto d = Document::createNew();
  for (size_t p = 0; p < pages.size(); ++p) {
    d->insertBlankPage(int(p), 612, 792);
    for (const Ln& l : pages[p]) d->addText(int(p), {72, l.y}, l.text, l.size, {0, 0, 0, 255});
  }
  return Document::openMemory(d->saveToMemory());
}

// Big heading, smaller sub-heading, three lines of 12 pt body text per page.
static std::unique_ptr<Document> makeHeadingDoc(int pages) {
  std::vector<std::vector<Ln>> v;
  for (int i = 1; i <= pages; ++i) {
    std::string n = std::to_string(i);
    v.push_back({{720, 24, "Chapter " + n},
                 {690, 18, "Section " + n + ".1"},
                 {660, 12, "Alice 123 writes the first line of body text here " + n},
                 {644, 12, "Hello World is the second line of the body text"},
                 {628, 12, "and a third line ends the paragraph of this page"}});
  }
  return docFromLines(v);
}

static int runAllTests() {
  const char* filter = std::getenv("EASYPDF_TEST_FILTER");
  const char* skip = std::getenv("EASYPDF_TEST_SKIP");
  size_t ran = 0;
  for (auto& [name, fn] : registry()) {
    if (filter && *filter == '=' ? name != std::string(filter + 1)  // "=name": that test only
                                 : filter && *filter && std::string(name).find(filter) == std::string::npos)
      continue;
    if (skip && *skip && std::string(name).find(skip) != std::string::npos) continue;
    ++ran;
    int before = g_failures;
    std::cout << "[ RUN  ] " << name << std::endl;
    fn();
    std::cout << (g_failures == before ? "[  OK  ] " : "[ FAIL ] ") << name << std::endl;
  }
  std::cout << "\n" << g_checks << " checks, " << g_failures << " failures, " << ran
            << " tests" << std::endl;
  return g_failures == 0 ? 0 : 1;
}
