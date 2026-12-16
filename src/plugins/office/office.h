// EasyPdf Editor "office" plugin - internal declarations.
//   Office/WPS/LibreOffice -> PDF: engines.cpp (programs already on the machine, nothing installed)
//   PDF -> DOCX/XLSX/PPTX/RTF/HTML/TXT: layout.cpp (page analysis) + writers.cpp (file formats)
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "../../plugin/easypdf_plugin.h"

namespace office {

// ---------------------------------------------------------------- common
struct Err {
  char* buf;
  int len;
  bool set(const std::string& msg) const;  // copies msg, returns false
};
void logf(const EpHost* host, const std::string& msg);
bool progress(const EpHost* host, int done, int total);  // false = cancelled
std::string getEnv(const char* name);          // UTF-8, "" when unset
std::string tempDir();                         // no trailing slash
bool fileExists(const std::string& path);
bool readFile(const std::string& path, std::string* out);
bool writeFile(const std::string& path, const std::string& data);
bool removeFile(const std::string& path);
bool moveFile(const std::string& from, const std::string& to);  // replaces `to`
std::string configValue(const EpHost* host, const char* key);   // env first, then office.ini

// ---------------------------------------------------------------- Office -> PDF
void rememberHost(const EpHost* host);  // the loader's host block, kept for formats()
// Formats ("docx>pdf,...") the programs found on this machine can turn into PDF.
std::string officeToPdfFormats();
bool officeToPdf(const std::string& in, const std::string& out, const std::string& from,
                 const EpHost* host, const Err& err);

// ---------------------------------------------------------------- PDF -> Office
struct Run {
  std::string text;  // UTF-8
  float size = 0;    // pt
  bool bold = false, italic = false;
  uint32_t color = 0;  // 0xRRGGBB
  int font = -1;       // index into Model::fonts
  bool cjk = false;    // has CJK characters
};
struct Seg {  // horizontally continuous piece of a text line
  std::vector<Run> runs;
  float x0 = 0, x1 = 0;
  std::string text() const;
};
struct Line {
  std::vector<Seg> segs;
  float x0 = 0, x1 = 0, top = 0, bottom = 0, base = 0, size = 0;
  int col = 0;  // -1 spans the columns, 0 left/only, 1 right
};
struct Picture {
  std::string data;  // PNG or JPEG bytes
  bool png = true;
  int w = 0, h = 0;  // pixels
  float x0 = 0, x1 = 0, top = 0, bottom = 0;
  float spaceBefore = 0;  // pt
  int col = 0;
};
struct Para {
  std::vector<Run> runs;
  float x0 = 0, x1 = 0, top = 0, bottom = 0, size = 0;
  float indent = 0;       // from the left edge of the text area / column (pt)
  float spaceBefore = 0;  // pt
  int align = 0;          // 0 left, 1 centre, 2 right
};
struct Table {
  std::vector<std::vector<std::vector<Run>>> rows;  // rows x cells x runs
  std::vector<float> colX;                          // left edges of the columns
  float x1 = 0, top = 0, bottom = 0, indent = 0, spaceBefore = 0;
  bool borders = false;
};
struct Item {
  enum Kind { P, T, I } kind = P;
  int index = 0;  // into Page::paras / tables / pics
};
struct Page {
  float w = 0, h = 0;
  float left = 0, right = 0, top = 0, bottom = 0;  // text area (page space, top > bottom)
  std::vector<Line> rows;  // every text line, top to bottom, not split into columns
  std::vector<Para> paras;
  std::vector<Table> tables;
  std::vector<Picture> pics;
  std::vector<Item> items;  // reading order
};
struct Options {
  bool pictures = true;     // extract images (DOCX/RTF/HTML)
  bool background = false;  // render each page without its text (PPTX)
  int backgroundDpi = 150;
};
struct PageImage {  // page rendered without text, for PPTX
  std::string jpeg;
  int w = 0, h = 0;
};
struct Model {
  std::vector<std::string> fonts;  // cleaned font names
  std::vector<Page> pages;
  std::vector<PageImage> backgrounds;  // with Options::background
};
// Reads the PDF and builds the model page by page (progress per page).
bool analyzePdf(const std::string& path, const Options& opt, Model* m, const EpHost* host, const Err& err);

// Writers. Return the file bytes.
std::string writeDocx(const Model& m);
std::string writeXlsx(const Model& m);
std::string writePptx(const Model& m);
std::string writeRtf(const Model& m);
std::string writeHtml(const Model& m, const std::string& title);
std::string writeTxt(const Model& m);

// ---------------------------------------------------------------- helpers shared by writers
std::string xmlText(const std::string& s);  // escapes & < > " and drops invalid XML chars
void appendUtf8(std::string* s, uint32_t cp);
// Minimal ZIP (deflate when it helps, else stored).
class Zip {
 public:
  void add(const std::string& name, const std::string& data, bool compress = true);
  std::string finish();

 private:
  std::string out_, dir_;
  int count_ = 0;
};
std::string encodePng(const uint8_t* rgba, int w, int h, int comps, int stride);
std::string encodeJpeg(const uint8_t* rgb, int w, int h, int comps, int quality);
std::string base64(const std::string& s);

}  // namespace office
