// EasyPdf Editor - core library (no Qt dependency)
// Thin, safe C++ wrapper over PDFium (and qpdf for encryption / optimisation).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

// Opaque PDFium handle types (avoid leaking PDFium headers into the GUI).
struct fpdf_document_t__;
struct fpdf_page_t__;
struct fpdf_form_handle_t__;
struct fpdf_textpage_t__;

namespace easypdf {

// All geometry is in PDF user space: points (1/72 in), origin bottom-left.
struct PointF { float x = 0, y = 0; };
struct SizeF { float width = 0, height = 0; };
struct RectF {
  float left = 0, top = 0, right = 0, bottom = 0;  // top > bottom in PDF space
  float width() const { return right - left; }
  float height() const { return top - bottom; }
  RectF normalized() const;
  RectF united(const RectF& o) const;
};
struct Color {
  uint8_t r = 0, g = 0, b = 0, a = 255;
};

// 32-bit BGRA image, top-down rows.
struct Image {
  int width = 0, height = 0, stride = 0;
  std::vector<uint8_t> pixels;
  bool isNull() const { return width <= 0 || height <= 0; }
  static Image fromFile(const std::string& path, std::string* error = nullptr);
  bool savePng(const std::string& path) const;
};

struct SearchHit {
  int page = 0;
  int charIndex = 0;
  int charCount = 0;
  std::vector<RectF> rects;
};

struct OutlineItem {
  std::string title;
  int page = -1;
  std::vector<OutlineItem> children;
};

enum class AnnotType {
  Unknown, Text, Link, FreeText, Line, Square, Circle, Polygon, PolyLine,
  Highlight, Underline, Squiggly, StrikeOut, Stamp, Ink, Popup, Widget, Other
};
const char* annotTypeName(AnnotType t);

struct AnnotInfo {
  int index = -1;
  AnnotType type = AnnotType::Unknown;
  RectF rect;
  Color color;
  std::string contents;
  std::string author;
};

struct FormFieldInfo {
  int page = -1;
  std::string name;
  std::string value;
  int type = 0;  // FPDF_FORMFIELD_*
  RectF rect;
};

// Initialises PDFium once for the process.
void initLibrary();
void shutdownLibrary();

class Document {
 public:
  ~Document();
  Document(const Document&) = delete;
  Document& operator=(const Document&) = delete;

  // Opening ----------------------------------------------------------------
  // The whole file is read into memory so the original can be overwritten on save.
  static std::unique_ptr<Document> open(const std::string& path,
                                        const std::string& password = {},
                                        std::string* error = nullptr,
                                        bool* needsPassword = nullptr);
  static std::unique_ptr<Document> openMemory(std::vector<uint8_t> data,
                                              const std::string& password = {},
                                              std::string* error = nullptr,
                                              bool* needsPassword = nullptr);
  static std::unique_ptr<Document> createNew();

  // Saving -----------------------------------------------------------------
  std::vector<uint8_t> saveToMemory(bool incremental = false);
  bool save(const std::string& path, bool incremental = false, std::string* error = nullptr);
  std::unique_ptr<Document> clone();  // via save+reload (used for undo snapshots)

  // Info -------------------------------------------------------------------
  int pageCount() const;
  SizeF pageSize(int page) const;  // displayed size (rotation applied)
  int pageRotation(int page) const;  // quarter turns clockwise, 0..3
  std::string metadata(const std::string& key) const;  // Title, Author, Subject, Keywords, Creator, Producer
  std::vector<OutlineItem> outline() const;
  int fileVersion() const;
  bool isEncrypted() const { return encrypted_; }
  const std::string& password() const { return password_; }
  bool hasForm() const;

  // Rendering --------------------------------------------------------------
  Image renderPage(int page, float scale, bool annotations = true, bool forms = true);
  Image renderThumbnail(int page, int maxSide);
  // Device <-> page coordinates for a page rendered at `scale` with its top-left at (0,0).
  PointF deviceToPage(int page, float scale, float dx, float dy);
  void pageToDevice(int page, float scale, PointF p, float* dx, float* dy);

  // Text -------------------------------------------------------------------
  std::string pageText(int page);
  int charCount(int page);
  int charIndexAt(int page, PointF p, float tolerance = 4.0f);
  std::vector<RectF> textRects(int page, int start, int count);
  std::string textRange(int page, int start, int count);
  std::vector<SearchHit> search(const std::string& utf8, bool matchCase = false,
                                bool wholeWord = false, int maxHits = 10000);

  // Page operations --------------------------------------------------------
  bool rotatePage(int page, int quarterTurnsCW);
  bool deletePages(std::vector<int> pages);
  bool insertBlankPage(int at, float width = 595.f, float height = 842.f);
  bool movePages(const std::vector<int>& pages, int destIndex);
  // Import pages (empty list = all) from another document, inserted at `at` (-1 = end).
  bool importPages(Document& src, const std::vector<int>& pages = {}, int at = -1);
  std::unique_ptr<Document> extractPages(const std::vector<int>& pages);
  // N-up / resize helper.
  std::unique_ptr<Document> nUp(float outW, float outH, int cols, int rows);

  // Annotations ------------------------------------------------------------
  std::vector<AnnotInfo> annotations(int page);
  int annotationAt(int page, PointF p);  // index or -1 (ignores widgets/links/popups)
  // Highlight / Underline / StrikeOut / Squiggly over text rects.
  bool addMarkup(int page, AnnotType type, const std::vector<RectF>& rects, Color c,
                 const std::string& contents = {});
  bool addInk(int page, const std::vector<std::vector<PointF>>& strokes, Color c, float width);
  bool addShape(int page, AnnotType type, RectF r, Color c, float width);  // Square/Circle
  bool addNote(int page, PointF at, const std::string& text, Color c = {255, 220, 0, 255},
               const std::string& author = {});
  bool setAnnotationContents(int page, int index, const std::string& text);
  bool removeAnnotation(int page, int index);

  // Content (written into the page content stream) -------------------------
  // fontFile empty: standard Helvetica (Latin only). Otherwise a .ttf/.otf font is embedded.
  bool addText(int page, PointF baseline, const std::string& utf8, float fontSize, Color c,
               const std::string& fontFile = {}, float rotationDeg = 0.f,
               std::string* error = nullptr);
  bool addImage(int page, RectF r, const Image& img, float opacity = 1.f);
  bool addJpeg(int page, RectF r, const std::string& jpegPath);
  bool addRect(int page, RectF r, Color fill, Color stroke = {0, 0, 0, 0}, float strokeWidth = 0);
  bool flattenPage(int page);
  int pageObjectCount(int page);

  // Convenience features built on the primitives above --------------------
  bool addWatermark(const std::string& text, float fontSize, Color c, float rotationDeg,
                    const std::string& fontFile = {});
  // Pattern: {n} = page number, {N} = page count. position: 0 bottom-centre, 1 bottom-right, 2 top-right
  bool addPageNumbers(const std::string& pattern, float fontSize, int position = 0,
                      Color c = {0, 0, 0, 255});
  // Create a new page per image (page size = image size in pt at 96 dpi or fit to A4 if fitA4).
  bool appendImagePage(const std::string& imagePath, bool fitA4, std::string* error = nullptr);

  // Forms ------------------------------------------------------------------
  std::vector<FormFieldInfo> formFields();
  bool setFormFieldValue(const std::string& name, const std::string& value);  // text fields
  // Interactive forwarding (GUI). Coordinates in page space.
  bool formMouseDown(int page, PointF p);
  bool formMouseUp(int page, PointF p);
  bool formMouseMove(int page, PointF p);
  bool formChar(int page, uint32_t codepoint);
  bool formKeyDown(int page, int fwlKeyCode, int modifiers);
  bool formHasFieldAt(int page, PointF p);
  void formKillFocus();
  std::function<void(int page)> onFormInvalidate;

  // Encryption / optimisation (via qpdf) ----------------------------------
  struct WriteOptions {
    std::string userPassword;   // empty: no open password
    std::string ownerPassword;  // empty with userPassword set: same as user
    bool encrypt = false;
    bool allowPrint = true, allowModify = true, allowCopy = true;
    bool optimize = true;      // object streams + recompress flate
    bool linearize = false;
  };
  bool saveWithQpdf(const std::string& path, const WriteOptions& opt, std::string* error = nullptr);

  // Low-level access
  fpdf_document_t__* handle() const { return doc_; }
  fpdf_page_t__* page(int index);  // cached; valid until a page-structure change
  void closePages();               // drop cached page handles

  bool modified() const { return modified_; }
  void setModified(bool m) { modified_ = m; }

 private:
  Document() = default;
  bool commitPage(int page);   // FPDFPage_GenerateContent
  void initForm();
  void destroyForm();
  fpdf_textpage_t__* textPage(int page);

  fpdf_document_t__* doc_ = nullptr;
  fpdf_form_handle_t__* form_ = nullptr;
  void* formInfo_ = nullptr;  // FPDF_FORMFILLINFO*
  std::vector<uint8_t> data_;  // backing memory for loaded doc
  std::map<int, fpdf_page_t__*> pages_;
  std::map<int, fpdf_textpage_t__*> textPages_;
  bool encrypted_ = false;
  bool modified_ = false;
  std::string password_;
};

// Snapshot-based undo/redo history.
class History {
 public:
  explicit History(size_t maxSteps = 50) : max_(maxSteps) {}
  void push(std::vector<uint8_t> snapshot);  // state *before* an edit
  bool canUndo() const { return !undo_.empty(); }
  bool canRedo() const { return !redo_.empty(); }
  // `current` is the present state; returns the state to restore.
  std::vector<uint8_t> undo(std::vector<uint8_t> current);
  std::vector<uint8_t> redo(std::vector<uint8_t> current);
  void clear() { undo_.clear(); redo_.clear(); }

 private:
  size_t max_;
  std::vector<std::vector<uint8_t>> undo_, redo_;
};

// UTF helpers
std::u16string utf8ToUtf16(const std::string& s);
std::string utf16ToUtf8(const std::u16string& s);
std::string utf16ToUtf8(const unsigned short* s, size_t len);

// Parse "1-3,5,8-" (1-based, inclusive) into 0-based indices. Returns false on syntax error.
bool parsePageRange(const std::string& spec, int pageCount, std::vector<int>* out);

}  // namespace easypdf
