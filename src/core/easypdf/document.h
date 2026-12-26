// EasyPdf Editor - core library (no Qt dependency)
// Thin, safe C++ wrapper over PDFium (and qpdf for encryption / optimisation).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// Opaque PDFium handle types (avoid leaking PDFium headers into the GUI).
struct fpdf_document_t__;
struct fpdf_page_t__;
struct fpdf_form_handle_t__;
struct fpdf_textpage_t__;

namespace easypdf {

// All geometry is in PDF user space: points (1/72 in), origin bottom-left.
struct AnnotProps;  // annotprops.h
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
  float top = -1;  // destination y in page space; < 0 = fit page
  std::vector<OutlineItem> children;
};

// One level of the bookmark tree, read on demand (big files can have 100 000 bookmarks).
// `handle` is valid while the document lives; pass it to outlineChildren() for the next level.
struct OutlineNode {
  std::string title;
  int page = -1;  // -2: has a destination, not looked up yet (Document::bookmarkPage)
  float top = -1;
  const void* handle = nullptr;
  bool hasChildren = false;
};

struct AttachmentInfo {
  std::string name;
  size_t size = 0;
};

// One object in a page's content (text run, path, image, shading, form XObject).
struct PageObjectInfo {
  enum Type { Unknown = 0, Text = 1, Path = 2, ImageObj = 3, Shading = 4, Form = 5 };
  int index = -1;
  int type = Unknown;
  RectF bounds;
  std::string text;      // text objects only
  float fontSize = 0;    // text objects only (before the object's matrix)
};

struct HeaderFooterOptions {
  // Tokens: {n} page number, {N} last page number (= page count when
  // startNumber is 1), {date}, {file}, {bates}.
  std::string headerLeft, headerCenter, headerRight;
  std::string footerLeft, footerCenter, footerRight;
  float fontSize = 10;
  Color color{0, 0, 0, 255};
  float margin = 28;        // distance from the page edge (pt)
  std::string fontFile;     // needed for non-Latin text
  std::vector<int> pages;   // empty = all pages
  int startNumber = 1;      // value of {n} on the first page of the document
  std::string batesPrefix, batesSuffix;
  int batesStart = 1, batesDigits = 6;
  std::string date;         // {date}; empty = today (YYYY-MM-DD)
  std::string fileName;     // {file}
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
  bool locked = false;  // /F Locked (0.7.1): can be selected but not moved, resized or deleted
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
  // Linux / macOS stream every file; Windows reads files under 32 MB into memory (env
  // EASYPDF_STREAM_MIN_MB sets the limit everywhere; 0 = always stream). Streamed files stay
  // open and PDFium reads the parts it needs (on Windows other programs may read it but not
  // change it; a file another program has open for writing is read into memory instead).
  // Saving over it works on every platform (see releaseFile). Windows: files over 2 GB are refused (PDFium's offsets are 32-bit there).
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
  // `incremental` is ignored (a full rewrite is done) once needsFullSave() is true: an
  // incremental update would keep every original object, e.g. redacted text.
  std::vector<uint8_t> saveToMemory(bool incremental = false);
  bool save(const std::string& path, bool incremental = false, std::string* error = nullptr);
  // 0.7.9 (auto-save): the document as it is now, for a recovery copy. Written as an incremental
  // update, so the cost follows what was loaded and changed, not the size of the file. With
  // `*addedOnly` set, a streamed document gives only the bytes such an update adds to its file,
  // and the file is not read; it is cleared when the result is a whole document after all
  // (in memory, new, or needsFullSave()). Unlike saveToMemory() it leaves the form field that is
  // being typed in alone: its new text is in the copy once the field is left.
  std::vector<uint8_t> recoveryBytes(bool* addedOnly);
  bool needsFullSave() const { return fullSaveOnly_; }
  int signatureCount();  // signature fields with a value (cheap: PDFium only)
  void requireFullSave() { fullSaveOnly_ = true; }  // set by redact(); for other destructive ops
  std::unique_ptr<Document> clone();  // via save+reload (used for undo snapshots)
  // The bytes the document was opened from (unchanged by later edits). Signatures are
  // checked against these; saveToMemory() would rewrite the file. A copy: for a streamed
  // document the file is read.
  std::vector<uint8_t> sourceBytes() const;
  // The file open() was given ("" for openMemory / createNew).
  const std::string& sourcePath() const { return sourcePath_; }
  bool isStreamed() const;  // still reads from its file (not detached)
  bool streamsFrom(const std::string& path) const;  // same file (by identity, not name)
  // Reads the rest of the file into memory and closes it; later reads come from memory.
  // Idempotent; false (and still streamed) when the file cannot be read.
  bool detachFromFile();
  // Call before anything writes `path`: every open document streamed from that file is
  // detached first. Needed on Windows (the open file cannot be replaced) and, everywhere,
  // when the file is rewritten in place (`inPlace`); a replace-by-rename on POSIX leaves the
  // open file intact and costs nothing. Document::save and saveWithQpdf call it themselves.
  static void releaseFile(const std::string& path, bool inPlace = false);

  // Info -------------------------------------------------------------------
  int pageCount() const;
  SizeF pageSize(int page) const;  // displayed size (rotation applied); read once, then kept
  // The kept size, or `orElse` when the page's size was not read yet (no PDFium call).
  SizeF knownPageSize(int page, SizeF orElse) const;
  // 0.7.6 (Lee): a file over 50 MB or over 1000 pages reads its page sizes as they are
  // needed (the view estimates the rest); smaller files read them all at once.
  bool lazyPageSizes() const;
  int pageRotation(int page) const;  // quarter turns clockwise, 0..3
  std::string metadata(const std::string& key) const;  // Title, Author, Subject, Keywords, Creator, Producer
  std::vector<OutlineItem> outline() const;  // the whole tree (reads every bookmark)
  std::vector<OutlineNode> outlineChildren(const void* parent = nullptr) const;  // nullptr = top
  // The page a bookmark (OutlineNode::handle) goes to, -1 = none. 0.7.6: looked up when needed:
  // PDFium searches the page tree for each one (42 638 top-level bookmarks: 1.1-6 s at once).
  int bookmarkPage(const void* handle) const;
  int fileVersion() const;
  bool isEncrypted() const { return encrypted_; }
  const std::string& password() const { return password_; }
  bool hasForm() const;
  bool isTagged() const;  // the catalog marks the document as tagged (cheap, no tree walk)
  std::string pageLabel(int page);  // "" when the document defines no page labels

  // Rendering --------------------------------------------------------------
  Image renderPage(int page, float scale, bool annotations = true, bool forms = true);
  Image renderThumbnail(int page, int maxSide);  // leaves the page cache as it was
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
  bool reversePages();
  // Crop box in page space (the visible area); setCropBox with an empty rect resets it.
  RectF cropBox(int page);
  RectF mediaBox(int page);
  bool setCropBox(int page, RectF r);
  // Background colour behind the existing content (empty list = all pages).
  bool setBackground(Color c, const std::vector<int>& pages = {});

  // Attachments (embedded files) ---------------------------------------------
  std::vector<AttachmentInfo> attachments();
  bool attachmentData(int index, std::vector<uint8_t>* out);
  bool addAttachment(const std::string& name, const std::vector<uint8_t>& data);
  bool removeAttachment(int index);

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
  // Web link (URI action) over a rectangle.
  bool addLink(int page, RectF r, const std::string& uri);
  // Link under p: its index in annotations() (for removeAnnotation), or -1. `uri` gets a web
  // address (empty for an internal link), `destPage` the target page of an internal link.
  int linkAt(int page, PointF p, std::string* uri = nullptr, int* destPage = nullptr);
  // Line or arrow (stored as an ink annotation so every viewer draws it).
  bool addLine(int page, PointF from, PointF to, Color c, float width, bool arrow,
               const std::string& contents = {});
  // Text box / typewriter comment (a stamp annotation that draws the text).
  bool addTextBox(int page, RectF r, const std::string& text, float fontSize, Color c,
                  const std::string& fontFile = {}, bool border = true,
                  std::string* error = nullptr);
  // Rubber stamp with a framed word, e.g. "APPROVED". `center` in page space.
  bool addStamp(int page, PointF center, const std::string& text, Color c,
                const std::string& fontFile = {}, float fontSize = 22,
                std::string* error = nullptr);
  bool removeAnnotation(int page, int index);
  bool setAnnotationLocked(int page, int index, bool locked);  // /F Locked (0.7.1)
  bool setLinkRect(int page, int index, RectF r);  // moves / resizes a link (0.7.1)
  // Editable properties (0.5, see annotprops.h). annotProps returns false for annotations
  // EasyPdf can't edit; setAnnotProps rebuilds the appearance and keeps the index.
  bool annotProps(int page, int index, AnnotProps* out);
  bool setAnnotProps(int page, int index, const AnnotProps& p, std::string* error = nullptr);
  int addAnnot(int page, const AnnotProps& p, std::string* error = nullptr);

  // Content (written into the page content stream) -------------------------
  // fontFile empty: standard Helvetica (Latin only). Otherwise a .ttf/.otf font is embedded.
  bool addText(int page, PointF baseline, const std::string& utf8, float fontSize, Color c,
               const std::string& fontFile = {}, float rotationDeg = 0.f,
               std::string* error = nullptr, bool markAdded = true);
  bool addImage(int page, RectF r, const Image& img, float opacity = 1.f);
  bool addJpeg(int page, RectF r, const std::string& jpegPath);
  bool addRect(int page, RectF r, Color fill, Color stroke = {0, 0, 0, 0}, float strokeWidth = 0);
  bool flattenPage(int page);
  int pageObjectCount(int page);
  // Edit-object support.
  std::vector<PageObjectInfo> pageObjects(int page);
  // Topmost object under p, or -1; `type` gets its PageObjectInfo::Type.
  int pageObjectAt(int page, PointF p, int* type = nullptr);
  // An image object's pixels as drawn (mask and matrix applied); null for other objects.
  Image objectImage(int page, int index);
  bool movePageObject(int page, int index, float dx, float dy);
  bool removePageObject(int page, int index);
  // An image object as a frame (0.7.1): `box` is the unrotated box (page space, top > bottom),
  // `rotationDeg` counter-clockwise about its centre. False for other objects, or a skewed or
  // mirrored image.
  bool imageFrame(int page, int index, RectF* box, float* rotationDeg);
  // A text object added with addText (marked in the content; 0.7.1).
  bool isAddedText(int page, int index);
  // Bounds of the page's colour / grey image objects, except bitonal ones and ones covering
  // most of the page (scans).
  std::vector<RectF> imageBounds(int page);
  bool setImageFrame(int page, int index, RectF box, float rotationDeg);
  // Replace the text of a text object. Keeps the original font when it can show every new
  // character (all characters already appear in the old text); otherwise the object is
  // re-created at the same place with Helvetica or `fontFile`.
  bool setTextObjectText(int page, int index, const std::string& utf8,
                         const std::string& fontFile = {}, std::string* error = nullptr);
  // Redaction: permanently removes text, paths and annotations under the rectangles, blanks
  // the covered pixels of images and draws filled boxes. Returns the number of objects
  // removed or changed, or -1 on failure.
  int redact(int page, const std::vector<RectF>& rects, Color fill = {0, 0, 0, 255});

  // Convenience features built on the primitives above --------------------
  bool addWatermark(const std::string& text, float fontSize, Color c, float rotationDeg,
                    const std::string& fontFile = {});
  // Pattern: {n} = page number, {N} = page count. position: 0 bottom-centre, 1 bottom-right, 2 top-right
  bool addPageNumbers(const std::string& pattern, float fontSize, int position = 0,
                      Color c = {0, 0, 0, 255});
  bool addHeaderFooter(const HeaderFooterOptions& o, std::string* error = nullptr);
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
  // Form data exchange (XFDF). Import returns the number of fields set, -1 on parse error.
  std::string exportFormXfdf(const std::string& fileName = {});
  int importFormXfdf(const std::string& xml);
  int resetForm();  // clears text fields; returns count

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
  fpdf_page_t__* page(int index);  // cached; valid until a page-structure change or release
  int loadedPageIndex(const fpdf_page_t__* p) const;  // index of a cached page, -1 = none
  fpdf_textpage_t__* textPage(int index);  // cached text page
  void closePages();               // drop cached page handles
  // Drop one cached page (and its text page), e.g. after a bulk scan visited it. Edits are
  // already written by every editing call, so nothing is lost.
  void releasePage(int index);
  bool isPageLoaded(int index) const { return pages_.count(index) != 0; }
  int loadedPageCount() const { return int(pages_.size()); }
  // Drops every cached page not in `keep` (sorted or not); bounds memory on long documents.
  void releasePagesExcept(const std::vector<int>& keep);

  // Memory (0.5) -------------------------------------------------------------
  // PDFium keeps every object it has parsed (page content, images, fonts) until the document
  // closes, even after the pages are released: viewing or scanning thousands of pages of a big
  // file would keep most of the file in memory. A document that no edit has touched is
  // reopened instead (20-30 ms on a 500 MB file), which frees all of it. Page indices stay
  // valid; page and text-page handles and bookmark handles (OutlineNode::handle) do not: holders
  // of bookmark handles compare reloadCount().
  // Bytes PDFium has read from the file since the document was (re)opened: about what it
  // keeps parsed (counted for opened files; 0 for openMemory / createNew documents).
  uint64_t parsedBytes() const;
  // How many reads PDFium asked of the file so far (streamed documents; 0 in memory).
  uint64_t fileReads() const;
  uint64_t diskReads() const;  // of those, how many went to the file (the rest were cached)
  // Opened from a file or bytes and not touched since: no editing call, no form input, no
  // markEdited(), not modified; and a streamed file not rewritten since by another program.
  bool canReload() const;
  bool reload(std::string* error = nullptr);  // false (nothing changed) when !canReload()
  int reloadCount() const { return reloads_; }
  // Something may have changed the document that this class does not see (direct PDFium calls
  // through handle(), a pending GUI edit): never reload it. The GUI calls this before every
  // undo snapshot.
  void markEdited() { edited_ = true; }
  // Process-wide budget for parsedBytes() (0 = never reload, the default; the GUI sets one).
  static void setParseBudget(uint64_t bytes);
  static uint64_t parseBudget();
  bool overParseBudget() const;  // parsedBytes() above the budget and canReload()
  // Reloads when overParseBudget(). Call only where no page or text-page handle is in use
  // (between the pages of a scan, after a paint). True when it reloaded. The freed memory
  // stays with the allocator (the next pages reuse it): call releaseFreeMemory() once idle.
  bool reloadIfOverBudget();
  // Handles of the bookmarks under `parent` (nullptr = top level), in order, without reading
  // titles or destinations: re-finds bookmark handles after a reload.
  std::vector<const void*> outlineChildHandles(const void* parent) const;

  bool modified() const { return modified_; }
  void setModified(bool m) {
    if (m || modified_) edited_ = true;  // saved or not, it may differ from its source now
    modified_ = m;
  }

 private:
  struct FileSource;  // FPDF_FILEACCESS over an open file (document.cpp)
  Document();
  bool commitPage(int page);   // FPDFPage_GenerateContent
  void initForm();
  void destroyForm();

  fpdf_document_t__* doc_ = nullptr;
  fpdf_form_handle_t__* form_ = nullptr;
  void* formInfo_ = nullptr;  // FPDF_FORMFILLINFO*
  std::vector<uint8_t> data_;  // backing memory for loaded doc (empty while streamed)
  std::unique_ptr<FileSource> src_;  // streamed file; also reads data_ once detached
  std::string sourcePath_;
  std::map<int, fpdf_page_t__*> pages_;
  mutable std::vector<SizeF> sizes_;  // pageSize() cache, width < 0 = not read; cleared by page edits
  std::map<int, fpdf_textpage_t__*> textPages_;
  bool encrypted_ = false;
  bool modified_ = false;
  bool fullSaveOnly_ = false;  // a destructive edit happened: never save incrementally
  std::string password_;
  bool edited_ = false;    // an edit may have happened since opening (see canReload)
  bool formUsed_ = false;  // form input since opening (a focused field may hold typed text)
  int reloads_ = 0;
};

// Snapshot-based undo/redo history, bounded by steps and by bytes (oldest dropped first; the
// newest undo step and the next redo step are always kept, however big).
class History {
 public:
  explicit History(size_t maxSteps = 50, size_t maxBytes = size_t(1) << 30)
      : max_(maxSteps), maxBytes_(maxBytes) {}
  void push(std::vector<uint8_t> snapshot);  // state *before* an edit
  bool canUndo() const { return !undo_.empty(); }
  bool canRedo() const { return !redo_.empty(); }
  // `current` is the present state; returns the state to restore.
  std::vector<uint8_t> undo(std::vector<uint8_t> current);
  std::vector<uint8_t> redo(std::vector<uint8_t> current);
  void clear() { undo_.clear(); redo_.clear(); bytes_ = 0; }
  size_t undoSteps() const { return undo_.size(); }
  size_t bytes() const { return bytes_; }  // held by undo and redo steps

 private:
  void trim();
  size_t max_, maxBytes_, bytes_ = 0;
  std::vector<std::vector<uint8_t>> undo_, redo_;
};

// Line-based text comparison of two documents.
struct TextDiffLine {
  char op = ' ';  // ' ' same, '-' only in A, '+' only in B
  int pageA = -1, pageB = -1;
  std::string text;
};
std::vector<TextDiffLine> compareText(Document& a, Document& b);

// UTF helpers
std::u16string utf8ToUtf16(const std::string& s);
std::string utf16ToUtf8(const std::u16string& s);
std::string utf16ToUtf8(const unsigned short* s, size_t len);

// Hands freed heap memory back to the system (glibc malloc_trim, Windows HeapCompact, macOS
// pressure relief). After freeing a lot at once: allocators keep freed small blocks otherwise.
void releaseFreeMemory();

// PDFium is one library with global state, safe on one thread at a time. A worker thread that
// reads a document holds this lock while it calls PDFium; while engineJobs() > 0 the GUI holds
// it for each event it handles (EasyApplication::notify), so the two never overlap.
std::recursive_mutex& engineMutex();
std::atomic<int>& engineJobs();

// Parse "1-3,5,8-" (1-based, inclusive) into 0-based indices. Returns false on syntax error.
bool parsePageRange(const std::string& spec, int pageCount, std::vector<int>* out);

}  // namespace easypdf
