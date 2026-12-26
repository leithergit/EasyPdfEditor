// EasyPdf Editor - document-structure features (tags, bookmarks, metadata, page labels,
// sanitising, new form fields). These rewrite the PDF bytes with qpdf; the caller reopens the
// result with Document::openMemory (see applyTransform).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "easypdf/document.h"

namespace easypdf {

using Bytes = std::vector<uint8_t>;

// True when the library was built with qpdf (all functions below need it).
bool hasStructureSupport();

// ---- Autotag (Tagged PDF, like "Autotag document" in other editors) ----------------------
struct AutotagOptions {
  bool retag = false;          // replace an existing structure tree instead of failing
  std::string lang = "zh-CN";  // document language (/Lang)
  std::string title;           // set as document Title when the document has none
  std::string figureAlt = "Figure";  // alternate text given to images
  float headingRatio = 1.2f;   // font size >= ratio x body size counts as a heading
};
struct AutotagReport {
  int pages = 0;
  int headings = 0;
  int paragraphs = 0;
  int figures = 0;
  int markedContent = 0;  // number of marked-content sequences (MCIDs) written
};
bool autotag(const Bytes& in, const std::string& password, const AutotagOptions& opt, Bytes* out,
             AutotagReport* report = nullptr, std::string* error = nullptr);

// Read back the structure tree of a page (via PDFium): element types in reading order with
// nesting depth, e.g. {"Document",0},{"H1",1},{"P",1}.
struct TagNode {
  std::string type;
  std::string title;    // /T or alt text when present
  int depth = 0;
  int page = -1;
  std::vector<int> mcids;
};
std::vector<TagNode> readTags(Document& doc);

// ---- Bookmarks ----------------------------------------------------------------------------
// Replace the outline; an empty list removes it. OutlineItem::top < 0 means "fit page";
// page < 0 writes an item without a destination. Use editOutline to keep existing items'
// actions (web links, named actions, colours, open state) when changing one item.
bool writeOutline(const Bytes& in, const std::string& password,
                  const std::vector<OutlineItem>& items, Bytes* out, std::string* error = nullptr);
// Edit one bookmark in place; every other item keeps its action and attributes.
// path = child indices from the root: {2} is the third top-level item, {2,0} its first child.
// Insert puts a new item AT path (index == child count appends), going to `page` at `top`
// (< 0: fit page). Rename sets the title; Remove deletes the item with its children.
struct OutlineEdit {
  enum class Op { Rename, Remove, Insert } op = Op::Rename;
  std::vector<int> path;
  std::string title;
  int page = 0;
  float top = -1;
};
bool editOutline(const Bytes& in, const std::string& password, const OutlineEdit& edit, Bytes* out,
                 std::string* error = nullptr);
// Find heading lines (larger font than the body text) and nest them by size.
// progress(done, total) is called after each page; returning false stops the scan (empty
// result). Safe to run on a worker thread: each page is read under engineMutex().
std::vector<OutlineItem> detectHeadings(Document& doc, int maxLevels = 3, float ratio = 1.2f,
                                        const std::function<bool(int, int)>& progress = {});
// The same in parts (0.7.7): pages [first, end) are scanned into a HeadingScan, parts of
// consecutive ranges are appended in page order (each part can come from another process
// that opened the same file), and finishHeadings() turns the whole into bookmarks.
// detectHeadings() is scanHeadings(0, pageCount) + finishHeadings().
struct HeadingScan {
  struct Line {  // a line that may be a heading: short, with a letter, not too small
    int page = 0;
    std::u16string text;  // trimmed
    float size = 0, top = 0, baseline = 0;
  };
  std::vector<Line> lines;
  std::map<int64_t, int64_t> hist;  // character font size in 1/1000 pt -> count
  int64_t chars = 0;
};
// progress(done, end - first); false stops it (returns false).
bool scanHeadings(Document& doc, int first, int end, float ratio, HeadingScan* out,
                  const std::function<bool(int, int)>& progress = {});
void appendHeadingScan(HeadingScan* into, HeadingScan&& later);
std::vector<OutlineItem> finishHeadings(const HeadingScan& scan, int maxLevels = 3, float ratio = 1.2f);
std::string encodeHeadingScan(const HeadingScan& scan);
bool decodeHeadingScan(const std::string& bytes, HeadingScan* out);

// ---- Metadata -----------------------------------------------------------------------------
// Keys: Title, Author, Subject, Keywords, Creator, Producer. An empty value removes the key.
// The XMP packet is updated to match (dc:title, dc:creator, dc:description, pdf:Keywords,
// xmp:CreatorTool, pdf:Producer, xmp:ModifyDate); a packet that cannot be edited safely
// (unusual namespace prefixes, no rdf:Description element) is dropped instead.
bool setMetadata(const Bytes& in, const std::string& password,
                 const std::map<std::string, std::string>& info, Bytes* out,
                 std::string* error = nullptr);

// ---- Page labels ----------------------------------------------------------------------------
struct PageLabelRange {
  int startPage = 0;      // 0-based first page of the range
  char style = 'D';       // D 1,2,3  R I,II  r i,ii  A A,B  a a,b  0 = prefix only
  std::string prefix;
  int firstNumber = 1;
};
bool setPageLabels(const Bytes& in, const std::string& password,
                   const std::vector<PageLabelRange>& ranges, Bytes* out,
                   std::string* error = nullptr);
// Parse "1:r,5:D" or "1:D:A-" (page:style[:prefix[:first]] separated by ';' or ',').
bool parsePageLabelSpec(const std::string& spec, std::vector<PageLabelRange>* out);

// ---- Sanitise / remove hidden information ---------------------------------------------------
struct SanitizeOptions {
  bool metadata = true;      // Info dictionary and XMP
  bool attachments = true;   // embedded files and file-attachment annotations
  bool javascript = true;    // document, page and annotation JavaScript actions
  bool comments = false;     // markup annotations (not links or form fields)
  bool bookmarks = false;
  bool hiddenLayers = true;  // content of layers hidden by default, then the layer definitions
  bool privateData = true;   // PieceInfo application data
  bool formFields = false;   // delete interactive form fields (keeps their look: flatten first)
};
struct SanitizeReport {
  int metadata = 0, attachments = 0, javascript = 0, comments = 0, bookmarks = 0, layers = 0,
      privateData = 0, formFields = 0;
  // Hidden-layer content that could not be removed safely (text whose width is unknown, hidden
  // form fields, layers with print/view conditions). It stays in the file, still hidden by
  // its layer, and the layer definitions are kept. Not part of total().
  int keptUnsafe = 0;
  int total() const {
    return metadata + attachments + javascript + comments + bookmarks + layers + privateData +
           formFields;
  }
};
// Removing form fields would make their filled-in values vanish, so callers flatten the pages
// that have fields first (their appearance becomes page content). Flattening bakes in every
// annotation of those pages, so with `dropComments` the markup ones (what sanitize calls
// comments) are deleted first instead. A Transform step (PDFium only, no qpdf needed).
bool flattenFormPages(const Bytes& in, const std::string& password, bool dropComments, Bytes* out,
                      std::string* error = nullptr);

bool sanitize(const Bytes& in, const std::string& password, const SanitizeOptions& opt, Bytes* out,
              SanitizeReport* report = nullptr, std::string* error = nullptr);

// ---- New form fields --------------------------------------------------------------------
struct FieldSpec {
  enum class Kind { Text, CheckBox, MultiLineText } kind = Kind::Text;
  std::string name;
  int page = 0;
  RectF rect;  // page space
  std::string value;   // text value, or "Yes" for a checked box
  float fontSize = 0;  // 0 = auto
};
bool addFormField(const Bytes& in, const std::string& password, const FieldSpec& spec, Bytes* out,
                  std::string* error = nullptr);

// ---- Invisible text layer (OCR) -----------------------------------------------------------
// One word of a text layer: its text and where it sits on the page. The word box is given by
// its baseline start, baseline end and top-left corner (page space), so rotated pages and
// tilted lines work too.
struct TextLayerWord {
  PointF origin, end, top;  // bottom-left, bottom-right, top-left of the word
  std::string text;         // UTF-8
  bool spaceAfter = false;  // the next word on the same line follows (extraction adds a space)
};
struct TextLayerPage {
  int page = 0;
  std::vector<TextLayerWord> words;
};
// Adds the words as invisible text (render mode 3) so the pages become searchable and the
// text selectable / copyable. Uses one tiny glyph-less CID font (Type0, Identity-H, ToUnicode)
// for every script, as Tesseract's PDF renderer does, so no CJK font is embedded. Each word
// is stretched (Tz) to its box. Existing content is wrapped in q/Q first.
bool addTextLayer(const Bytes& in, const std::string& password, const std::vector<TextLayerPage>& pages,
                  Bytes* out, std::string* error = nullptr);

// ---- Helper -------------------------------------------------------------------------------
// Serialise `doc`, run `fn`, and open the result. Returns nullptr (and sets error) on failure.
using Transform = std::function<bool(const Bytes& in, const std::string& password, Bytes* out,
                                     std::string* error)>;
std::unique_ptr<Document> applyTransform(Document& doc, const Transform& fn,
                                         std::string* error = nullptr);

}  // namespace easypdf
