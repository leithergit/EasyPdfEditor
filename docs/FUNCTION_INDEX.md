# 类 / 函数功能索引表（FUNCTION_INDEX）

> 本文件由 `scripts/gen-function-index.py` 从头文件自动生成，**不要手工编辑**。

## 用途

这是 EasyPdf Editor 的类 / 函数功能索引表（规则见 [DEV_RULES.md](DEV_RULES.md) 第 2 条：
功能相似的函数或类通过调整参数用同一个实现，提高复用率，防止代码膨胀）。
表中列出公共头文件 `src/core/easypdf/*.h`、界面头文件 `src/app/*.h` 里的类、结构体、枚举和
全部公有 / 受保护的函数声明（私有成员不列），以及 `src/cli/main.cpp` 中的命令行命令。
“说明”取自声明上方和行尾的注释；“（同上）”表示与上一行紧挨着、名称相近的声明共用同一段注释。

**规则：写新函数前先查此表，写完后重新运行 `python3 scripts/gen-function-index.py`。**

- 先看末尾的“按功能查找”，找到同类功能后到对应头文件的表里看签名，能加参数复用就不要另写一个。
- CI 可运行 `python3 scripts/gen-function-index.py --check`，索引过期时返回 1。

## 概览

| 文件 | 类型 | 函数 | 简介 |
|---|---|---|---|
| `src/core/easypdf/document.h` | 18 | 116 | EasyPdf Editor - core library (no Qt dependency) Thin, safe C++ wrapper over PD… |
| `src/core/easypdf/structure.h` | 12 | 14 | EasyPdf Editor - document-structure features (tags, bookmarks, metadata, page l… |
| `src/app/appicon.h` | 0 | 1 | Application icon from the Qt resource added by cmake/AppIcon.cmake (easypdf_add… |
| `src/app/dialogs.h` | 1 | 8 |  |
| `src/app/icons.h` | 0 | 5 |  |
| `src/app/mainwindow.h` | 1 | 5 |  |
| `src/app/pageview.h` | 4 | 74 |  |
| `src/app/sidebar.h` | 1 | 22 |  |
| `src/app/theme.h` | 0 | 3 |  |
| `src/cli/main.cpp` | — | 61 个命令 | easypdf-cli 命令行命令 |

合计：37 个类型，248 个函数，61 个命令行命令。

## src/core/easypdf/document.h

> EasyPdf Editor - core library (no Qt dependency) Thin, safe C++ wrapper over PDFium (and qpdf for encryption / optimisation).

### 未分节

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `PointF` | easypdf | `struct PointF { x, y }` | All geometry is in PDF user space: points (1/72 in), origin bottom-left. |
| `SizeF` | easypdf | `struct SizeF { width, height }` |  |
| `RectF` | easypdf | `struct RectF { left, top, right, bottom }` |  |
| `width` | RectF | `float width() const` |  |
| `height` | RectF | `float height() const` |  |
| `normalized` | RectF | `RectF normalized() const` |  |
| `united` | RectF | `RectF united(const RectF& o) const` |  |
| `Color` | easypdf | `struct Color { r, g, b, a }` |  |
| `Image` | easypdf | `struct Image { width, height, stride, pixels }` | 32-bit BGRA image, top-down rows. |
| `isNull` | Image | `bool isNull() const` |  |
| `fromFile` | Image | `static Image fromFile(const std::string& path, std::string* error = nullptr)` |  |
| `savePng` | Image | `bool savePng(const std::string& path) const` |  |
| `SearchHit` | easypdf | `struct SearchHit { page, charIndex, charCount, rects }` |  |
| `OutlineItem` | easypdf | `struct OutlineItem { title, page, top, children }` |  |
| `AttachmentInfo` | easypdf | `struct AttachmentInfo { name, size }` |  |
| `PageObjectInfo` | easypdf | `struct PageObjectInfo { index, type, bounds, text, fontSize }` | One object in a page's content (text run, path, image, shading, form XObject). |
| `Type` | PageObjectInfo | `enum Type { Unknown, Text, Path, ImageObj, Shading, Form }` |  |
| `HeaderFooterOptions` | easypdf | `struct HeaderFooterOptions { headerLeft, headerCenter, headerRight, footerLeft, footerCenter, footerRight, fontSize, color, margin, fontFile, pages, startNumber, batesPrefix, batesSuffix, batesStart, batesDigits, date, fileName }` |  |
| `AnnotType` | easypdf | `enum class AnnotType { Unknown, Text, Link, FreeText, Line, Square, Circle, Polygon, PolyLine, Highlight, Underline, Squiggly, StrikeOut, Stamp, Ink, Popup, Widget, Other }` |  |
| `annotTypeName` | easypdf | `const char* annotTypeName(AnnotType t)` |  |
| `AnnotInfo` | easypdf | `struct AnnotInfo { index, type, rect, color, contents, author }` |  |
| `FormFieldInfo` | easypdf | `struct FormFieldInfo { page, name, value, type, rect }` |  |
| `initLibrary` | easypdf | `void initLibrary()` | Initialises PDFium once for the process. |
| `shutdownLibrary` | easypdf | `void shutdownLibrary()` | （同上） |
| `Document` | easypdf | `class Document { onFormInvalidate }` |  |
| `~Document` | Document | `~Document()` | [析构] |
| `History` | easypdf | `class History` | Snapshot-based undo/redo history. |
| `History` | History | `explicit History(size_t maxSteps = 50)` | [构造] |
| `push` | History | `void push(std::vector<uint8_t> snapshot)` | state *before* an edit |
| `canUndo` | History | `bool canUndo() const` |  |
| `canRedo` | History | `bool canRedo() const` |  |
| `undo` | History | `std::vector<uint8_t> undo(std::vector<uint8_t> current)` | `current` is the present state; returns the state to restore. |
| `redo` | History | `std::vector<uint8_t> redo(std::vector<uint8_t> current)` |  |
| `clear` | History | `void clear()` |  |
| `TextDiffLine` | easypdf | `struct TextDiffLine { op, pageA, pageB, text }` | Line-based text comparison of two documents. |
| `compareText` | easypdf | `std::vector<TextDiffLine> compareText(Document& a, Document& b)` | （同上） |
| `utf8ToUtf16` | easypdf | `std::u16string utf8ToUtf16(const std::string& s)` | UTF helpers |
| `utf16ToUtf8` | easypdf | `std::string utf16ToUtf8(const std::u16string& s)` | （同上） |
| `utf16ToUtf8` | easypdf | `std::string utf16ToUtf8(const unsigned short* s, size_t len)` | （同上） |
| `parsePageRange` | easypdf | `bool parsePageRange(const std::string& spec, int pageCount, std::vector<int>* out)` | Parse "1-3,5,8-" (1-based, inclusive) into 0-based indices. Returns false on syntax error. |

### Opening

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `open` | Document | `static std::unique_ptr<Document> open(const std::string& path, const std::string& password = {}, std::string* error = nullptr, bool* needsPassword = nullptr)` | The whole file is read into memory so the original can be overwritten on save. |
| `openMemory` | Document | `static std::unique_ptr<Document> openMemory(std::vector<uint8_t> data, const std::string& password = {}, std::string* error = nullptr, bool* needsPassword = nullptr)` | （同上） |
| `createNew` | Document | `static std::unique_ptr<Document> createNew()` |  |

### Saving

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `saveToMemory` | Document | `std::vector<uint8_t> saveToMemory(bool incremental = false)` | `incremental` is ignored (a full rewrite is done) once needsFullSave() is true: an incremental update would keep every original object, e.g. redacted text. |
| `save` | Document | `bool save(const std::string& path, bool incremental = false, std::string* error = nullptr)` | （同上） |
| `needsFullSave` | Document | `bool needsFullSave() const` | （同上） |
| `requireFullSave` | Document | `void requireFullSave()` | set by redact(); for other destructive ops |
| `clone` | Document | `std::unique_ptr<Document> clone()` | via save+reload (used for undo snapshots) |

### Info

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `pageCount` | Document | `int pageCount() const` |  |
| `pageSize` | Document | `SizeF pageSize(int page) const` | displayed size (rotation applied) |
| `pageRotation` | Document | `int pageRotation(int page) const` | quarter turns clockwise, 0..3 |
| `metadata` | Document | `std::string metadata(const std::string& key) const` | Title, Author, Subject, Keywords, Creator, Producer |
| `outline` | Document | `std::vector<OutlineItem> outline() const` |  |
| `fileVersion` | Document | `int fileVersion() const` |  |
| `isEncrypted` | Document | `bool isEncrypted() const` |  |
| `password` | Document | `const std::string& password() const` |  |
| `hasForm` | Document | `bool hasForm() const` |  |
| `isTagged` | Document | `bool isTagged() const` | the catalog marks the document as tagged (cheap, no tree walk) |
| `pageLabel` | Document | `std::string pageLabel(int page)` | "" when the document defines no page labels |

### Rendering

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `renderPage` | Document | `Image renderPage(int page, float scale, bool annotations = true, bool forms = true)` |  |
| `renderThumbnail` | Document | `Image renderThumbnail(int page, int maxSide)` |  |
| `deviceToPage` | Document | `PointF deviceToPage(int page, float scale, float dx, float dy)` | Device <-> page coordinates for a page rendered at `scale` with its top-left at (0,0). |
| `pageToDevice` | Document | `void pageToDevice(int page, float scale, PointF p, float* dx, float* dy)` | （同上） |

### Text

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `pageText` | Document | `std::string pageText(int page)` |  |
| `charCount` | Document | `int charCount(int page)` |  |
| `charIndexAt` | Document | `int charIndexAt(int page, PointF p, float tolerance = 4.0f)` |  |
| `textRects` | Document | `std::vector<RectF> textRects(int page, int start, int count)` |  |
| `textRange` | Document | `std::string textRange(int page, int start, int count)` |  |
| `search` | Document | `std::vector<SearchHit> search(const std::string& utf8, bool matchCase = false, bool wholeWord = false, int maxHits = 10000)` |  |

### Page operations

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `rotatePage` | Document | `bool rotatePage(int page, int quarterTurnsCW)` |  |
| `deletePages` | Document | `bool deletePages(std::vector<int> pages)` |  |
| `insertBlankPage` | Document | `bool insertBlankPage(int at, float width = 595.f, float height = 842.f)` |  |
| `movePages` | Document | `bool movePages(const std::vector<int>& pages, int destIndex)` |  |
| `importPages` | Document | `bool importPages(Document& src, const std::vector<int>& pages = {}, int at = -1)` | Import pages (empty list = all) from another document, inserted at `at` (-1 = end). |
| `extractPages` | Document | `std::unique_ptr<Document> extractPages(const std::vector<int>& pages)` |  |
| `nUp` | Document | `std::unique_ptr<Document> nUp(float outW, float outH, int cols, int rows)` | N-up / resize helper. |
| `reversePages` | Document | `bool reversePages()` |  |
| `cropBox` | Document | `RectF cropBox(int page)` | Crop box in page space (the visible area); setCropBox with an empty rect resets it. |
| `mediaBox` | Document | `RectF mediaBox(int page)` | （同上） |
| `setCropBox` | Document | `bool setCropBox(int page, RectF r)` | （同上） |
| `setBackground` | Document | `bool setBackground(Color c, const std::vector<int>& pages = {})` | Background colour behind the existing content (empty list = all pages). |

### Attachments (embedded files)

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `attachments` | Document | `std::vector<AttachmentInfo> attachments()` |  |
| `attachmentData` | Document | `bool attachmentData(int index, std::vector<uint8_t>* out)` |  |
| `addAttachment` | Document | `bool addAttachment(const std::string& name, const std::vector<uint8_t>& data)` |  |
| `removeAttachment` | Document | `bool removeAttachment(int index)` |  |

### Annotations

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `annotations` | Document | `std::vector<AnnotInfo> annotations(int page)` |  |
| `annotationAt` | Document | `int annotationAt(int page, PointF p)` | index or -1 (ignores widgets/links/popups) |
| `addMarkup` | Document | `bool addMarkup(int page, AnnotType type, const std::vector<RectF>& rects, Color c, const std::string& contents = {})` | Highlight / Underline / StrikeOut / Squiggly over text rects. |
| `addInk` | Document | `bool addInk(int page, const std::vector<std::vector<PointF>>& strokes, Color c, float width)` |  |
| `addShape` | Document | `bool addShape(int page, AnnotType type, RectF r, Color c, float width)` | Square/Circle |
| `addNote` | Document | `bool addNote(int page, PointF at, const std::string& text, Color c = {255, 220, 0, 255}, const std::string& author = {})` |  |
| `setAnnotationContents` | Document | `bool setAnnotationContents(int page, int index, const std::string& text)` |  |
| `addLink` | Document | `bool addLink(int page, RectF r, const std::string& uri)` | Web link (URI action) over a rectangle. |
| `addLine` | Document | `bool addLine(int page, PointF from, PointF to, Color c, float width, bool arrow, const std::string& contents = {})` | Line or arrow (stored as an ink annotation so every viewer draws it). |
| `addTextBox` | Document | `bool addTextBox(int page, RectF r, const std::string& text, float fontSize, Color c, const std::string& fontFile = {}, bool border = true, std::string* error = nullptr)` | Text box / typewriter comment (a stamp annotation that draws the text). |
| `addStamp` | Document | `bool addStamp(int page, PointF center, const std::string& text, Color c, const std::string& fontFile = {}, float fontSize = 22, std::string* error = nullptr)` | Rubber stamp with a framed word, e.g. "APPROVED". `center` in page space. |
| `removeAnnotation` | Document | `bool removeAnnotation(int page, int index)` |  |

### Content (written into the page content stream)

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `addText` | Document | `bool addText(int page, PointF baseline, const std::string& utf8, float fontSize, Color c, const std::string& fontFile = {}, float rotationDeg = 0.f, std::string* error = nullptr)` | fontFile empty: standard Helvetica (Latin only). Otherwise a .ttf/.otf font is embedded. |
| `addImage` | Document | `bool addImage(int page, RectF r, const Image& img, float opacity = 1.f)` |  |
| `addJpeg` | Document | `bool addJpeg(int page, RectF r, const std::string& jpegPath)` |  |
| `addRect` | Document | `bool addRect(int page, RectF r, Color fill, Color stroke = {0, 0, 0, 0}, float strokeWidth = 0)` |  |
| `flattenPage` | Document | `bool flattenPage(int page)` |  |
| `pageObjectCount` | Document | `int pageObjectCount(int page)` |  |
| `pageObjects` | Document | `std::vector<PageObjectInfo> pageObjects(int page)` | Edit-object support. |
| `pageObjectAt` | Document | `int pageObjectAt(int page, PointF p)` | topmost object under p, or -1 |
| `movePageObject` | Document | `bool movePageObject(int page, int index, float dx, float dy)` |  |
| `removePageObject` | Document | `bool removePageObject(int page, int index)` |  |
| `setTextObjectText` | Document | `bool setTextObjectText(int page, int index, const std::string& utf8, const std::string& fontFile = {}, std::string* error = nullptr)` | Replace the text of a text object. Keeps the original font when it can show every new character (all characters already appear in the old text); otherwise the object is re-created at the same place with Helvetica or `fontFile`. |
| `redact` | Document | `int redact(int page, const std::vector<RectF>& rects, Color fill = {0, 0, 0, 255})` | Redaction: permanently removes text, paths and annotations under the rectangles, blanks the covered pixels of images and draws filled boxes. Returns the number of objects removed or changed, or -1 on failure. |

### Convenience features built on the primitives above

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `addWatermark` | Document | `bool addWatermark(const std::string& text, float fontSize, Color c, float rotationDeg, const std::string& fontFile = {})` |  |
| `addPageNumbers` | Document | `bool addPageNumbers(const std::string& pattern, float fontSize, int position = 0, Color c = {0, 0, 0, 255})` | Pattern: {n} = page number, {N} = page count. position: 0 bottom-centre, 1 bottom-right, 2 top-right |
| `addHeaderFooter` | Document | `bool addHeaderFooter(const HeaderFooterOptions& o, std::string* error = nullptr)` |  |
| `appendImagePage` | Document | `bool appendImagePage(const std::string& imagePath, bool fitA4, std::string* error = nullptr)` | Create a new page per image (page size = image size in pt at 96 dpi or fit to A4 if fitA4). |

### Forms

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `formFields` | Document | `std::vector<FormFieldInfo> formFields()` |  |
| `setFormFieldValue` | Document | `bool setFormFieldValue(const std::string& name, const std::string& value)` | text fields |
| `formMouseDown` | Document | `bool formMouseDown(int page, PointF p)` | Interactive forwarding (GUI). Coordinates in page space. |
| `formMouseUp` | Document | `bool formMouseUp(int page, PointF p)` | （同上） |
| `formMouseMove` | Document | `bool formMouseMove(int page, PointF p)` | （同上） |
| `formChar` | Document | `bool formChar(int page, uint32_t codepoint)` | （同上） |
| `formKeyDown` | Document | `bool formKeyDown(int page, int fwlKeyCode, int modifiers)` | （同上） |
| `formHasFieldAt` | Document | `bool formHasFieldAt(int page, PointF p)` | （同上） |
| `formKillFocus` | Document | `void formKillFocus()` | （同上） |
| `exportFormXfdf` | Document | `std::string exportFormXfdf(const std::string& fileName = {})` | Form data exchange (XFDF). Import returns the number of fields set, -1 on parse error. |
| `importFormXfdf` | Document | `int importFormXfdf(const std::string& xml)` | （同上） |
| `resetForm` | Document | `int resetForm()` | clears text fields; returns count |

### Encryption / optimisation (via qpdf)

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `WriteOptions` | Document | `struct WriteOptions { userPassword, ownerPassword, encrypt, allowPrint, allowModify, allowCopy, optimize, linearize }` |  |
| `saveWithQpdf` | Document | `bool saveWithQpdf(const std::string& path, const WriteOptions& opt, std::string* error = nullptr)` |  |
| `handle` | Document | `fpdf_document_t__* handle() const` | Low-level access |
| `page` | Document | `fpdf_page_t__* page(int index)` | cached; valid until a page-structure change |
| `textPage` | Document | `fpdf_textpage_t__* textPage(int index)` | cached text page |
| `closePages` | Document | `void closePages()` | drop cached page handles |
| `releasePage` | Document | `void releasePage(int index)` | Drop one cached page (and its text page), e.g. after a bulk scan visited it. Edits are already written by every editing call, so nothing is lost. |
| `modified` | Document | `bool modified() const` |  |
| `setModified` | Document | `void setModified(bool m)` |  |

## src/core/easypdf/structure.h

> EasyPdf Editor - document-structure features (tags, bookmarks, metadata, page labels, sanitising, new form fields). These rewrite the PDF bytes with qpdf; the caller reopens the result with Document::openMemory (see applyTransform).

### 未分节

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `Bytes` | easypdf | `using Bytes = std::vector<uint8_t>` |  |
| `hasStructureSupport` | easypdf | `bool hasStructureSupport()` | True when the library was built with qpdf (all functions below need it). |

### Autotag (Tagged PDF, like "Autotag document" in other editors)

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `AutotagOptions` | easypdf | `struct AutotagOptions { retag, lang, title, figureAlt, headingRatio }` |  |
| `AutotagReport` | easypdf | `struct AutotagReport { pages, headings, paragraphs, figures, markedContent }` |  |
| `autotag` | easypdf | `bool autotag(const Bytes& in, const std::string& password, const AutotagOptions& opt, Bytes* out, AutotagReport* report = nullptr, std::string* error = nullptr)` |  |
| `TagNode` | easypdf | `struct TagNode { type, title, depth, page, mcids }` | Read back the structure tree of a page (via PDFium): element types in reading order with nesting depth, e.g. {"Document",0},{"H1",1},{"P",1}. |
| `readTags` | easypdf | `std::vector<TagNode> readTags(Document& doc)` | （同上） |

### Bookmarks

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `writeOutline` | easypdf | `bool writeOutline(const Bytes& in, const std::string& password, const std::vector<OutlineItem>& items, Bytes* out, std::string* error = nullptr)` | Replace the outline; an empty list removes it. OutlineItem::top < 0 means "fit page"; page < 0 writes an item without a destination. Use editOutline to keep existing items' actions (web links, named actions, colours, open state) when changing one item. |
| `OutlineEdit` | easypdf | `struct OutlineEdit { op, path, title, page, top }` | Edit one bookmark in place; every other item keeps its action and attributes. path = child indices from the root: {2} is the third top-level item, {2,0} its first child. Insert puts a new item AT path (index == child count appends), going to `page` at `top` (< 0: fit page). Rename sets the title; Remove deletes the item with its children. |
| `Op` | OutlineEdit | `enum class Op { Rename, Remove, Insert }` |  |
| `editOutline` | easypdf | `bool editOutline(const Bytes& in, const std::string& password, const OutlineEdit& edit, Bytes* out, std::string* error = nullptr)` | （同上） |
| `detectHeadings` | easypdf | `std::vector<OutlineItem> detectHeadings(Document& doc, int maxLevels = 3, float ratio = 1.2f)` | Find heading lines (larger font than the body text) and nest them by size. |

### Metadata

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `setMetadata` | easypdf | `bool setMetadata(const Bytes& in, const std::string& password, const std::map<std::string, std::string>& info, Bytes* out, std::string* error = nullptr)` | Keys: Title, Author, Subject, Keywords, Creator, Producer. An empty value removes the key. The XMP packet is updated to match (dc:title, dc:creator, dc:description, pdf:Keywords, xmp:CreatorTool, pdf:Producer, xmp:ModifyDate); a packet that cannot be edited safely (unusual namespace prefixes, no rdf:Description element) is dropped instead. |

### Page labels

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `PageLabelRange` | easypdf | `struct PageLabelRange { startPage, style, prefix, firstNumber }` |  |
| `setPageLabels` | easypdf | `bool setPageLabels(const Bytes& in, const std::string& password, const std::vector<PageLabelRange>& ranges, Bytes* out, std::string* error = nullptr)` |  |
| `parsePageLabelSpec` | easypdf | `bool parsePageLabelSpec(const std::string& spec, std::vector<PageLabelRange>* out)` | Parse "1:r,5:D" or "1:D:A-" (page:style[:prefix[:first]] separated by ';' or ','). |

### Sanitise / remove hidden information

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `SanitizeOptions` | easypdf | `struct SanitizeOptions { metadata, attachments, javascript, comments, bookmarks, hiddenLayers, privateData, formFields }` |  |
| `SanitizeReport` | easypdf | `struct SanitizeReport { metadata, attachments, javascript, comments, bookmarks, layers, privateData, formFields, keptUnsafe }` |  |
| `total` | SanitizeReport | `int total() const` |  |
| `flattenFormPages` | easypdf | `bool flattenFormPages(const Bytes& in, const std::string& password, bool dropComments, Bytes* out, std::string* error = nullptr)` | Removing form fields would make their filled-in values vanish, so callers flatten the pages that have fields first (their appearance becomes page content). Flattening bakes in every annotation of those pages, so with `dropComments` the markup ones (what sanitize calls comments) are deleted first instead. A Transform step (PDFium only, no qpdf needed). |
| `sanitize` | easypdf | `bool sanitize(const Bytes& in, const std::string& password, const SanitizeOptions& opt, Bytes* out, SanitizeReport* report = nullptr, std::string* error = nullptr)` |  |

### New form fields

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `FieldSpec` | easypdf | `struct FieldSpec { kind, name, page, rect, value, fontSize }` |  |
| `Kind` | FieldSpec | `enum class Kind { Text, CheckBox, MultiLineText }` |  |
| `addFormField` | easypdf | `bool addFormField(const Bytes& in, const std::string& password, const FieldSpec& spec, Bytes* out, std::string* error = nullptr)` |  |

### Helper

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `Transform` | easypdf | `using Transform = std::function<bool(const Bytes& in, const std::string& password, Bytes* out, std::string* error)>` | Serialise `doc`, run `fn`, and open the result. Returns nullptr (and sets error) on failure. |
| `applyTransform` | easypdf | `std::unique_ptr<Document> applyTransform(Document& doc, const Transform& fn, std::string* error = nullptr)` | （同上） |

## src/app/appicon.h

> Application icon from the Qt resource added by cmake/AppIcon.cmake (easypdf_add_app_icon): :/appicon/easypdf-<N>.png for N = 16..256. Returns an empty QIcon when the resource is not linked in.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `easypdfAppIcon` | (全局) | `inline QIcon easypdfAppIcon()` |  |

## src/app/dialogs.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `FormDialog` | (全局) | `class FormDialog : public QDialog` | The one small form dialog every option dialog is built from: add rows, then run(). OK is the default button (Apple HIG); help text is shown in the secondary text colour. |
| `FormDialog` | FormDialog | `FormDialog(QWidget* parent, const QString& title)` | [构造] |
| `form` | FormDialog | `QFormLayout* form() const` |  |
| `addText` | FormDialog | `QLineEdit* addText(const QString& label, const QString& value = {})` |  |
| `addCheck` | FormDialog | `QCheckBox* addCheck(const QString& text, bool checked)` |  |
| `addNumber` | FormDialog | `QDoubleSpinBox* addNumber(const QString& label, double min, double max, double value, int decimals = 0, const QString& suffix = {})` |  |
| `addNote` | FormDialog | `void addNote(const QString& text)` |  |
| `run` | FormDialog | `bool run()` | adds OK / Cancel and shows the dialog modally; true when accepted |
| `toColor` | (全局) | `easypdf::Color toColor(const QColor& c)` |  |

## src/app/icons.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `makeIcon` | (全局) | `QIcon makeIcon(const QString& name)` | Follows the global scheme set with setIconDarkMode() at paint time, so existing icons switch automatically when the scheme changes (widgets just repaint). |
| `makeIcon` | (全局) | `QIcon makeIcon(const QString& name, bool dark)` | Always paints for the given scheme (dark = light strokes for dark backgrounds). |
| `setIconDarkMode` | (全局) | `void setIconDarkMode(bool dark)` | theme::apply() calls this |
| `iconDarkMode` | (全局) | `bool iconDarkMode()` |  |
| `iconNames` | (全局) | `QStringList iconNames()` | Every icon name makeIcon() knows (handy for tests / icon sheets). |

## src/app/mainwindow.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `MainWindow` | (全局) | `class MainWindow : public QMainWindow` |  |
| `MainWindow` | MainWindow | `explicit MainWindow(QWidget* parent = nullptr)` | [构造] |
| `openFile` | MainWindow | `bool openFile(const QString& path)` |  |
| `closeEvent` | MainWindow | `void closeEvent(QCloseEvent*) override` | [受保护] |
| `dragEnterEvent` | MainWindow | `void dragEnterEvent(QDragEnterEvent*) override` | [受保护] |
| `dropEvent` | MainWindow | `void dropEvent(QDropEvent*) override` | [受保护] |

## src/app/pageview.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `TextSearch` | (全局) | `struct TextSearch { hits, index, query }` | Find-bar state. A new query, or the first step after reset() (new document, undo, transform), searches the document again; later steps cycle through the hits. |
| `reset` | TextSearch | `void reset()` |  |
| `step` | TextSearch | `int step(easypdf::Document& doc, const QString& q, bool forward, int fromPage)` | A new search starts at the first hit on or after `fromPage`. Returns the hit index, -1 = none. |
| `PageView` | (全局) | `class PageView : public QAbstractScrollArea` |  |
| `Tool` | PageView | `enum class Tool { Select, Hand, Highlight, Underline, StrikeOut, Squiggly, Ink, Rect, Ellipse, Line, Arrow, Note, Text, TextBox, Stamp, Link, Image, Eraser, Redact, Crop, Measure, EditObject, FormField }` |  |
| `FitMode` | PageView | `enum class FitMode { None, Width, Page }` |  |
| `PageView` | PageView | `explicit PageView(QWidget* parent = nullptr)` | [构造] |
| `setDocument` | PageView | `void setDocument(easypdf::Document* doc, bool keepPosition = false)` |  |
| `document` | PageView | `easypdf::Document* document() const` |  |
| `setTool` | PageView | `void setTool(Tool t)` |  |
| `tool` | PageView | `Tool tool() const` |  |
| `setAnnotColor` | PageView | `void setAnnotColor(const QColor& c)` |  |
| `annotColor` | PageView | `QColor annotColor() const` |  |
| `setStrokeWidth` | PageView | `void setStrokeWidth(float w)` |  |
| `setCjkFont` | PageView | `void setCjkFont(const QString& path)` |  |
| `setPendingImage` | PageView | `void setPendingImage(const QString& path)` |  |
| `zoom` | PageView | `float zoom() const` |  |
| `setZoom` | PageView | `void setZoom(float z, FitMode fit = FitMode::None)` |  |
| `fitMode` | PageView | `FitMode fitMode() const` |  |
| `zoomIn` | PageView | `void zoomIn()` |  |
| `zoomOut` | PageView | `void zoomOut()` |  |
| `currentPage` | PageView | `int currentPage() const` |  |
| `goToPage` | PageView | `void goToPage(int page, float pageY = -1)` |  |
| `setSearchHits` | PageView | `void setSearchHits(const std::vector<easypdf::SearchHit>& hits, int current)` | Search highlighting |
| `clearSearch` | PageView | `void clearSearch()` | （同上） |
| `selectedText` | PageView | `QString selectedText() const` |  |
| `hasSelection` | PageView | `bool hasSelection() const` |  |
| `clearSelection` | PageView | `void clearSelection()` |  |
| `hasSelectedAnnotation` | PageView | `bool hasSelectedAnnotation() const` |  |
| `deleteSelectedAnnotation` | PageView | `void deleteSelectedAnnotation()` |  |
| `addTextBox` | PageView | `bool addTextBox(int page, const easypdf::RectF& r, const QString& text, float fontSize = 12)` | Tool actions (the mouse handlers ask for input, then call these; tests call them directly). |
| `addStamp` | PageView | `bool addStamp(int page, easypdf::PointF center, const QString& text)` |  |
| `addLink` | PageView | `bool addLink(int page, const easypdf::RectF& r, const QString& url)` |  |
| `cropPages` | PageView | `bool cropPages(int page, const easypdf::RectF& r, bool allPages)` |  |
| `addRedactMark` | PageView | `void addRedactMark(int page, const easypdf::RectF& r)` | Redaction marks: collected with the Redact tool (or search), applied in one go. |
| `addRedactMarks` | PageView | `void addRedactMarks(const std::vector<easypdf::SearchHit>& hits)` | （同上） |
| `removeRedactMarks` | PageView | `void removeRedactMarks(const std::vector<easypdf::SearchHit>& hits)` | Takes back marks added by addRedactMarks (one equal mark per rect; other marks stay). |
| `redactionCount` | PageView | `int redactionCount() const` |  |
| `clearRedactions` | PageView | `void clearRedactions()` |  |
| `applyRedactions` | PageView | `int applyRedactions()` | objects removed or changed, -1 on failure |
| `selectObjectAt` | PageView | `bool selectObjectAt(int page, easypdf::PointF p)` | Edit Object tool: the selected page object. |
| `hasSelectedObject` | PageView | `bool hasSelectedObject() const` | （同上） |
| `selectedObjectBounds` | PageView | `easypdf::RectF selectedObjectBounds() const` | （同上） |
| `moveSelectedObject` | PageView | `bool moveSelectedObject(float dx, float dy)` | （同上） |
| `deleteSelectedObject` | PageView | `bool deleteSelectedObject()` | （同上） |
| `setSelectedObjectText` | PageView | `bool setSelectedObjectText(const QString& text)` | （同上） |
| `lastMeasurement` | PageView | `float lastMeasurement() const` | Measure tool: last measured distance in points; label "12.3 pt 4.34 mm 0.171 in". |
| `measureLabel` | PageView | `static QString measureLabel(float points)` |  |
| `setNightMode` | PageView | `void setNightMode(bool on)` | Display. |
| `nightMode` | PageView | `bool nightMode() const` | （同上） |
| `setFacingPages` | PageView | `void setFacingPages(bool on)` |  |
| `facingPages` | PageView | `bool facingPages() const` |  |
| `toQImage` | PageView | `static QImage toQImage(const easypdf::Image& img, bool invert = false)` | BGRA page image -> QImage (deep copy); `invert` = night mode (brightness inverted, hue kept). |
| `isLatin` | PageView | `static bool isLatin(const QString& s)` | True when the built-in Helvetica can show `s` (Latin-1 only); otherwise a CJK font is needed. |
| `toPage` | PageView | `easypdf::PointF toPage(int page, const QPointF& viewportPos)` | Coordinate helpers (viewport <-> PDF page space). |
| `toViewport` | PageView | `QPointF toViewport(int page, easypdf::PointF p)` |  |
| `toViewport` | PageView | `QRectF toViewport(int page, const easypdf::RectF& r)` |  |
| `pageRectInViewport` | PageView | `QRect pageRectInViewport(int page) const` |  |
| `invalidatePage` | PageView | `void invalidatePage(int page)` |  |
| `invalidateAll` | PageView | `void invalidateAll()` |  |
| `currentPageChanged` | PageView | `void currentPageChanged(int page)` | [信号] |
| `zoomChanged` | PageView | `void zoomChanged(float zoom)` | [信号] |
| `aboutToModify` | PageView | `void aboutToModify()` | [信号] take an undo snapshot now |
| `modified` | PageView | `void modified(int page)` | [信号] page content changed (-1 = all) |
| `selectionChanged` | PageView | `void selectionChanged()` | [信号] |
| `statusMessage` | PageView | `void statusMessage(const QString& msg)` | [信号] |
| `rectDrawn` | PageView | `void rectDrawn(PageView::Tool tool, int page, easypdf::RectF r)` | [信号] Crop and FormField tools: a rectangle (page space) was dragged; the window decides. |
| `paintEvent` | PageView | `void paintEvent(QPaintEvent*) override` | [受保护] |
| `resizeEvent` | PageView | `void resizeEvent(QResizeEvent*) override` | [受保护] |
| `scrollContentsBy` | PageView | `void scrollContentsBy(int dx, int dy) override` | [受保护] |
| `mousePressEvent` | PageView | `void mousePressEvent(QMouseEvent*) override` | [受保护] |
| `mouseMoveEvent` | PageView | `void mouseMoveEvent(QMouseEvent*) override` | [受保护] |
| `mouseReleaseEvent` | PageView | `void mouseReleaseEvent(QMouseEvent*) override` | [受保护] |
| `mouseDoubleClickEvent` | PageView | `void mouseDoubleClickEvent(QMouseEvent*) override` | [受保护] |
| `wheelEvent` | PageView | `void wheelEvent(QWheelEvent*) override` | [受保护] |
| `keyPressEvent` | PageView | `void keyPressEvent(QKeyEvent*) override` | [受保护] |
| `inputMethodEvent` | PageView | `void inputMethodEvent(QInputMethodEvent*) override` | [受保护] |
| `inputMethodQuery` | PageView | `QVariant inputMethodQuery(Qt::InputMethodQuery q) const override` | [受保护] |

## src/app/sidebar.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `Sidebar` | (全局) | `class Sidebar : public QTabWidget` | Left panel: page thumbnails (drag to reorder), bookmarks (editable), comments, the tag tree (Tagged PDF) and embedded files. |
| `Sidebar` | Sidebar | `explicit Sidebar(QWidget* parent = nullptr)` | [构造] |
| `setDocument` | Sidebar | `void setDocument(easypdf::Document* doc)` |  |
| `refreshThumbnail` | Sidebar | `void refreshThumbnail(int page)` | -1 = all |
| `refreshComments` | Sidebar | `void refreshComments()` |  |
| `refreshAttachments` | Sidebar | `void refreshAttachments()` |  |
| `setCurrentPage` | Sidebar | `void setCurrentPage(int page)` |  |
| `selectedPages` | Sidebar | `std::vector<int> selectedPages() const` |  |
| `setPageActions` | Sidebar | `void setPageActions(const QList<QAction*>& actions)` | thumbnail context menu |
| `setNightMode` | Sidebar | `void setNightMode(bool on)` |  |
| `outlineItems` | Sidebar | `std::vector<easypdf::OutlineItem> outlineItems() const` | Bookmarks as shown in the tree (after Add / Rename / Delete). |
| `addBookmark` | Sidebar | `void addBookmark(const QString& title, int page, QTreeWidgetItem* after = nullptr)` | Bookmark editing without dialogs (the context menu prompts, then calls these). |
| `renameBookmark` | Sidebar | `void renameBookmark(QTreeWidgetItem* item, const QString& title)` | （同上） |
| `deleteBookmark` | Sidebar | `void deleteBookmark(QTreeWidgetItem* item)` | （同上） |
| `bookmarkTree` | Sidebar | `QTreeWidget* bookmarkTree() const` | （同上） |
| `takeBookmarkEdits` | Sidebar | `std::vector<easypdf::OutlineEdit> takeBookmarkEdits()` | Edits made since the last call, oldest first, for easypdf::editOutline (in place, so other bookmarks keep their actions and styles). outlineEdited() is queued: several can pile up. |
| `addAttachment` | Sidebar | `bool addAttachment(const QString& name, const QByteArray& data)` | Embeds a file: undo snapshot + modified() only on success. False (nothing changed) when the name is empty or already used, or the document refuses it. |
| `freeAttachmentName` | Sidebar | `QString freeAttachmentName(const QString& name) const` | `name` when no attachment uses it, otherwise "name (2).ext", "name (3).ext", ... |
| `pageActivated` | Sidebar | `void pageActivated(int page, float pageY)` | [信号] |
| `pageMoveRequested` | Sidebar | `void pageMoveRequested(int from, int to)` | [信号] |
| `outlineEdited` | Sidebar | `void outlineEdited()` | [信号] apply takeBookmarkEdits() to the document |
| `aboutToModify` | Sidebar | `void aboutToModify()` | [信号] attachments: take an undo snapshot |
| `modified` | Sidebar | `void modified()` | [信号] attachments changed |

## src/app/theme.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `apply` | theme | `void apply(QApplication& app, bool dark)` | Apply (or re-apply at runtime) the light or dark look. Also switches the line icons (setIconDarkMode) so existing QIcons from makeIcon() repaint. |
| `systemPrefersDark` | theme | `bool systemPrefersDark()` | True when the OS asks for dark mode (QStyleHints::colorScheme, Qt >= 6.5). Keeps reporting the OS preference even after apply() forced the other scheme. |
| `isDark` | theme | `bool isDark()` | The scheme last passed to apply(). |

## CLI 命令（src/cli/main.cpp）

| 名称 | 所属 | 用法 | 说明 |
|---|---|---|---|
| `help` | easypdf-cli | `help` |  |
| `info` | easypdf-cli | `info IN` | document information, outline, labels, annotations |
| `render` | easypdf-cli | `render IN PAGE OUT.png [--scale 2]` | render one page |
| `text` | easypdf-cli | `text IN [RANGE]` | extract text |
| `search` | easypdf-cli | `search IN QUERY [--case] [--word]` | find text |
| `merge` | easypdf-cli | `merge OUT IN1 IN2 ...` | concatenate documents |
| `extract` | easypdf-cli | `extract IN RANGE OUT` | copy pages (e.g. 1-3,7) into a new file |
| `split` | easypdf-cli | `split IN OUTPREFIX` | one file per page |
| `delete` | easypdf-cli | `delete IN RANGE OUT` | delete pages |
| `rotate` | easypdf-cli | `rotate IN RANGE DEG OUT` | rotate pages by 90/180/270 |
| `move` | easypdf-cli | `move IN RANGE DEST OUT` | move pages before DEST |
| `insert-blank` | easypdf-cli | `insert-blank IN AT OUT` | insert an A4 page before AT (0 = end) |
| `insert` | easypdf-cli | `insert IN AT OTHER OUT [--range R]` | insert pages of OTHER before AT |
| `highlight` | easypdf-cli | `highlight IN QUERY OUT [--color #ffee00] [--type highlight\|underline\|strikeout]` |  |
| `note` | easypdf-cli | `note IN PAGE X Y TEXT OUT` | sticky-note annotation |
| `rect` | easypdf-cli | `rect IN PAGE X1 Y1 X2 Y2 OUT [--ellipse] [--color #ff0000] [--width 2]` |  |
| `ink` | easypdf-cli | `ink IN PAGE OUT X1,Y1 X2,Y2 ...` | freehand ink stroke |
| `annots` | easypdf-cli | `annots IN` | list annotations |
| `delete-annot` | easypdf-cli | `delete-annot IN PAGE INDEX OUT` | remove an annotation |
| `add-text` | easypdf-cli | `add-text IN PAGE X Y TEXT OUT [--size 12] [--color #000000] [--font F.ttf] [--angle 0]` |  |
| `add-image` | easypdf-cli | `add-image IN PAGE X Y W H IMAGE OUT` | place a PNG/JPEG (signature, stamp, ...) |
| `watermark` | easypdf-cli | `watermark IN TEXT OUT [--size 60] [--angle 45] [--color #ff0000] [--opacity 0.25] [--font F]` |  |
| `page-numbers` | easypdf-cli | `page-numbers IN OUT [--pattern "{n} / {N}"] [--size 10] [--pos 0\|1\|2]` |  |
| `img2pdf` | easypdf-cli | `img2pdf OUT IMG1 IMG2 ... [--a4]` | images to PDF |
| `nup` | easypdf-cli | `nup IN OUT COLS ROWS` | N-up imposition onto A4 |
| `fields` | easypdf-cli | `fields IN` | list form fields |
| `fill` | easypdf-cli | `fill IN OUT NAME=VALUE ...` | fill form fields |
| `flatten` | easypdf-cli | `flatten IN OUT` | merge annotations/forms into page content |
| `encrypt` | easypdf-cli | `encrypt IN OUT --user PW [--owner PW] [--no-print] [--no-copy] [--no-modify]` |  |
| `decrypt` | easypdf-cli | `decrypt IN OUT --password PW` | remove password |
| `compress` | easypdf-cli | `compress IN OUT [--linearize]` | recompress streams, object streams |
| `link` | easypdf-cli | `link IN PAGE X1 Y1 X2 Y2 URL OUT` | web link over a rectangle |
| `line` | easypdf-cli | `line IN PAGE X1 Y1 X2 Y2 OUT [--arrow] [--color #dc0000] [--width 2]` |  |
| `textbox` | easypdf-cli | `textbox IN PAGE X1 Y1 X2 Y2 TEXT OUT [--size 12] [--color] [--font F.ttf] [--no-border]` |  |
| `stamp` | easypdf-cli | `stamp IN PAGE X Y TEXT OUT [--color #d00000] [--size 22] [--font F]` |  |
| `crop` | easypdf-cli | `crop IN RANGE X1 Y1 X2 Y2 OUT` | set the crop box (0 0 0 0 resets it) |
| `background` | easypdf-cli | `background IN COLOR OUT [--range R]` | colour behind the page content |
| `header-footer` | easypdf-cli | `header-footer IN OUT [--header-left\|--header-center\|--header-right TEXT]` |  |
| `bates` | easypdf-cli | `bates IN OUT [--prefix P] [--suffix S] [--start 1] [--digits 6] [--pos footer-right]` |  |
| `redact` | easypdf-cli | `redact IN OUT [--query TEXT [--case] [--word]] [--rect PAGE X1 Y1 X2 Y2]... [--color #000000]` |  |
| `objects` | easypdf-cli | `objects IN PAGE` | list page objects |
| `edit-text` | easypdf-cli | `edit-text IN PAGE INDEX TEXT OUT [--font F]` | replace the text of a text object |
| `move-object` | easypdf-cli | `move-object IN PAGE INDEX DX DY OUT` | move a page object |
| `delete-object` | easypdf-cli | `delete-object IN PAGE INDEX OUT` | delete a page object |
| `reverse` | easypdf-cli | `reverse IN OUT` | reverse the page order |
| `compare` | easypdf-cli | `compare A B` | text diff (+/-); exit 0 identical, 1 different |
| `attachments` | easypdf-cli | `attachments IN` | list embedded files |
| `attach` | easypdf-cli | `attach IN FILE OUT [--name N]` | embed a file |
| `detach` | easypdf-cli | `detach IN NAME OUTFILE` | save an embedded file |
| `unattach` | easypdf-cli | `unattach IN NAME OUT` | remove an embedded file |
| `form-export` | easypdf-cli | `form-export IN OUT.xfdf` | export field values |
| `form-import` | easypdf-cli | `form-import IN XFDF OUT` | import field values |
| `form-reset` | easypdf-cli | `form-reset IN OUT` | clear text fields |
| `add-field` | easypdf-cli | `add-field IN PAGE X1 Y1 X2 Y2 NAME OUT [--type text\|checkbox\|multiline] [--value V] [--size 0]` |  |
| `autotag` | easypdf-cli | `autotag IN OUT [--retag] [--lang zh-CN] [--title T] [--ratio 1.2]` | make a tagged PDF |
| `tags` | easypdf-cli | `tags IN` | show the structure tree |
| `bookmarks-auto` | easypdf-cli | `bookmarks-auto IN OUT [--levels 3] [--ratio 1.2]` | bookmarks from headings |
| `bookmarks-set` | easypdf-cli | `bookmarks-set IN OUT FILE.txt` | bookmarks from lines "level<TAB>page<TAB>title" |
| `meta` | easypdf-cli | `meta IN [OUT --set Key=Value ...]` | show or set Title/Author/Subject/Keywords/Creator/Producer |
| `page-labels` | easypdf-cli | `page-labels IN OUT SPEC` | e.g. "1:r,5:D" (page:style[:prefix[:first]]) |
| `sanitize` | easypdf-cli | `sanitize IN OUT [--comments] [--bookmarks] [--forms] [--keep-metadata] [--keep-attachments]` |  |

## 按功能查找

按名称和注释里的关键词自动归类（规则在 `scripts/gen-function-index.py` 的 `CATEGORY_RULES`、
`OVERRIDES` 中，可按需调整）。构造 / 析构函数、运算符和受保护的重写函数不在此列出。

### 页面操作（77）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `add-image` | easypdf-cli | `cli/main.cpp` | place a PNG/JPEG (signature, stamp, ...) |
| `addHeaderFooter` | Document | `core/easypdf/document.h` |  |
| `addImage` | Document | `core/easypdf/document.h` |  |
| `addJpeg` | Document | `core/easypdf/document.h` |  |
| `addNumber` | FormDialog | `app/dialogs.h` |  |
| `addPageNumbers` | Document | `core/easypdf/document.h` | Pattern: {n} = page number, {N} = page count. position: 0 bottom-cent… |
| `addRect` | Document | `core/easypdf/document.h` |  |
| `addWatermark` | Document | `core/easypdf/document.h` |  |
| `appendImagePage` | Document | `core/easypdf/document.h` | Create a new page per image (page size = image size in pt at 96 dpi o… |
| `background` | easypdf-cli | `cli/main.cpp` | colour behind the page content |
| `closePages` | Document | `core/easypdf/document.h` | drop cached page handles |
| `crop` | easypdf-cli | `cli/main.cpp` | set the crop box (0 0 0 0 resets it) |
| `cropBox` | Document | `core/easypdf/document.h` | Crop box in page space (the visible area); setCropBox with an empty r… |
| `cropPages` | PageView | `app/pageview.h` |  |
| `currentPage` | PageView | `app/pageview.h` |  |
| `currentPageChanged` | PageView | `app/pageview.h` | [信号] |
| `delete` | easypdf-cli | `cli/main.cpp` | delete pages |
| `delete-object` | easypdf-cli | `cli/main.cpp` | delete a page object |
| `deletePages` | Document | `core/easypdf/document.h` |  |
| `deleteSelectedObject` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `extract` | easypdf-cli | `cli/main.cpp` | copy pages (e.g. 1-3,7) into a new file |
| `extractPages` | Document | `core/easypdf/document.h` |  |
| `facingPages` | PageView | `app/pageview.h` |  |
| `flatten` | easypdf-cli | `cli/main.cpp` | merge annotations/forms into page content |
| `flattenPage` | Document | `core/easypdf/document.h` |  |
| `goToPage` | PageView | `app/pageview.h` |  |
| `hasSelectedObject` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `header-footer` | easypdf-cli | `cli/main.cpp` |  |
| `HeaderFooterOptions` | easypdf | `core/easypdf/document.h` |  |
| `importPages` | Document | `core/easypdf/document.h` | Import pages (empty list = all) from another document, inserted at `a… |
| `insert` | easypdf-cli | `cli/main.cpp` | insert pages of OTHER before AT |
| `insert-blank` | easypdf-cli | `cli/main.cpp` | insert an A4 page before AT (0 = end) |
| `insertBlankPage` | Document | `core/easypdf/document.h` |  |
| `mediaBox` | Document | `core/easypdf/document.h` | Crop box in page space (the visible area); setCropBox with an empty r… |
| `merge` | easypdf-cli | `cli/main.cpp` | concatenate documents |
| `modified` | PageView | `app/pageview.h` | [信号] page content changed (-1 = all) |
| `move` | easypdf-cli | `cli/main.cpp` | move pages before DEST |
| `move-object` | easypdf-cli | `cli/main.cpp` | move a page object |
| `movePageObject` | Document | `core/easypdf/document.h` |  |
| `movePages` | Document | `core/easypdf/document.h` |  |
| `moveSelectedObject` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `nUp` | Document | `core/easypdf/document.h` | N-up / resize helper. |
| `nup` | easypdf-cli | `cli/main.cpp` | N-up imposition onto A4 |
| `objects` | easypdf-cli | `cli/main.cpp` | list page objects |
| `page` | Document | `core/easypdf/document.h` | cached; valid until a page-structure change |
| `page-numbers` | easypdf-cli | `cli/main.cpp` |  |
| `pageActivated` | Sidebar | `app/sidebar.h` | [信号] |
| `pageCount` | Document | `core/easypdf/document.h` |  |
| `pageMoveRequested` | Sidebar | `app/sidebar.h` | [信号] |
| `pageObjectAt` | Document | `core/easypdf/document.h` | topmost object under p, or -1 |
| `pageObjectCount` | Document | `core/easypdf/document.h` |  |
| `PageObjectInfo` | easypdf | `core/easypdf/document.h` | One object in a page's content (text run, path, image, shading, form… |
| `pageObjects` | Document | `core/easypdf/document.h` | Edit-object support. |
| `pageRotation` | Document | `core/easypdf/document.h` | quarter turns clockwise, 0..3 |
| `pageSize` | Document | `core/easypdf/document.h` | displayed size (rotation applied) |
| `parsePageRange` | easypdf | `core/easypdf/document.h` | Parse "1-3,5,8-" (1-based, inclusive) into 0-based indices. |
| `rectDrawn` | PageView | `app/pageview.h` | [信号] Crop and FormField tools: a rectangle (page space) was dragged;… |
| `releasePage` | Document | `core/easypdf/document.h` | Drop one cached page (and its text page), e.g. after a bulk scan visi… |
| `removePageObject` | Document | `core/easypdf/document.h` |  |
| `reverse` | easypdf-cli | `cli/main.cpp` | reverse the page order |
| `reversePages` | Document | `core/easypdf/document.h` |  |
| `rotate` | easypdf-cli | `cli/main.cpp` | rotate pages by 90/180/270 |
| `rotatePage` | Document | `core/easypdf/document.h` |  |
| `selectedObjectBounds` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `selectedPages` | Sidebar | `app/sidebar.h` |  |
| `selectObjectAt` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `setBackground` | Document | `core/easypdf/document.h` | Background colour behind the existing content (empty list = all pages… |
| `setCropBox` | Document | `core/easypdf/document.h` | Crop box in page space (the visible area); setCropBox with an empty r… |
| `setCurrentPage` | Sidebar | `app/sidebar.h` |  |
| `setFacingPages` | PageView | `app/pageview.h` |  |
| `setPageActions` | Sidebar | `app/sidebar.h` | thumbnail context menu |
| `setPendingImage` | PageView | `app/pageview.h` |  |
| `split` | easypdf-cli | `cli/main.cpp` | one file per page |
| `toPage` | PageView | `app/pageview.h` | Coordinate helpers (viewport <-> PDF page space). |
| `toQImage` | PageView | `app/pageview.h` | BGRA page image -> QImage (deep copy); `invert` = night mode (brightn… |
| `Type` | PageObjectInfo | `core/easypdf/document.h` |  |
| `watermark` | easypdf-cli | `cli/main.cpp` |  |

### 批注（34）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `addInk` | Document | `core/easypdf/document.h` |  |
| `addLine` | Document | `core/easypdf/document.h` | Line or arrow (stored as an ink annotation so every viewer draws it). |
| `addLink` | Document | `core/easypdf/document.h` | Web link (URI action) over a rectangle. |
| `addLink` | PageView | `app/pageview.h` |  |
| `addMarkup` | Document | `core/easypdf/document.h` | Highlight / Underline / StrikeOut / Squiggly over text rects. |
| `addNote` | Document | `core/easypdf/document.h` |  |
| `addNote` | FormDialog | `app/dialogs.h` |  |
| `addShape` | Document | `core/easypdf/document.h` | Square/Circle |
| `addStamp` | Document | `core/easypdf/document.h` | Rubber stamp with a framed word, e.g. "APPROVED". `center` in page sp… |
| `addStamp` | PageView | `app/pageview.h` |  |
| `addTextBox` | Document | `core/easypdf/document.h` | Text box / typewriter comment (a stamp annotation that draws the text… |
| `addTextBox` | PageView | `app/pageview.h` | Tool actions (the mouse handlers ask for input, then call these; test… |
| `annotationAt` | Document | `core/easypdf/document.h` | index or -1 (ignores widgets/links/popups) |
| `annotations` | Document | `core/easypdf/document.h` |  |
| `annotColor` | PageView | `app/pageview.h` |  |
| `AnnotInfo` | easypdf | `core/easypdf/document.h` |  |
| `annots` | easypdf-cli | `cli/main.cpp` | list annotations |
| `AnnotType` | easypdf | `core/easypdf/document.h` |  |
| `annotTypeName` | easypdf | `core/easypdf/document.h` |  |
| `delete-annot` | easypdf-cli | `cli/main.cpp` | remove an annotation |
| `deleteSelectedAnnotation` | PageView | `app/pageview.h` |  |
| `hasSelectedAnnotation` | PageView | `app/pageview.h` |  |
| `highlight` | easypdf-cli | `cli/main.cpp` |  |
| `ink` | easypdf-cli | `cli/main.cpp` | freehand ink stroke |
| `link` | easypdf-cli | `cli/main.cpp` | web link over a rectangle |
| `note` | easypdf-cli | `cli/main.cpp` | sticky-note annotation |
| `rect` | easypdf-cli | `cli/main.cpp` |  |
| `refreshComments` | Sidebar | `app/sidebar.h` |  |
| `removeAnnotation` | Document | `core/easypdf/document.h` |  |
| `setAnnotationContents` | Document | `core/easypdf/document.h` |  |
| `setAnnotColor` | PageView | `app/pageview.h` |  |
| `setStrokeWidth` | PageView | `app/pageview.h` |  |
| `stamp` | easypdf-cli | `cli/main.cpp` |  |
| `textbox` | easypdf-cli | `cli/main.cpp` |  |

### 文字（33）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `add-text` | easypdf-cli | `cli/main.cpp` |  |
| `addText` | Document | `core/easypdf/document.h` | fontFile empty: standard Helvetica (Latin only). |
| `addText` | FormDialog | `app/dialogs.h` |  |
| `charCount` | Document | `core/easypdf/document.h` |  |
| `charIndexAt` | Document | `core/easypdf/document.h` |  |
| `clearSearch` | PageView | `app/pageview.h` | Search highlighting |
| `clearSelection` | PageView | `app/pageview.h` |  |
| `compare` | easypdf-cli | `cli/main.cpp` | text diff (+/-); exit 0 identical, 1 different |
| `compareText` | easypdf | `core/easypdf/document.h` | Line-based text comparison of two documents. |
| `edit-text` | easypdf-cli | `cli/main.cpp` | replace the text of a text object |
| `hasSelection` | PageView | `app/pageview.h` |  |
| `isLatin` | PageView | `app/pageview.h` | True when the built-in Helvetica can show `s` (Latin-1 only); otherwi… |
| `pageText` | Document | `core/easypdf/document.h` |  |
| `reset` | TextSearch | `app/pageview.h` |  |
| `search` | Document | `core/easypdf/document.h` |  |
| `search` | easypdf-cli | `cli/main.cpp` | find text |
| `SearchHit` | easypdf | `core/easypdf/document.h` |  |
| `selectedText` | PageView | `app/pageview.h` |  |
| `selectionChanged` | PageView | `app/pageview.h` | [信号] |
| `setCjkFont` | PageView | `app/pageview.h` |  |
| `setSearchHits` | PageView | `app/pageview.h` | Search highlighting |
| `setSelectedObjectText` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `setTextObjectText` | Document | `core/easypdf/document.h` | Replace the text of a text object. |
| `step` | TextSearch | `app/pageview.h` | A new search starts at the first hit on or after `fromPage`. |
| `text` | easypdf-cli | `cli/main.cpp` | extract text |
| `TextDiffLine` | easypdf | `core/easypdf/document.h` | Line-based text comparison of two documents. |
| `textPage` | Document | `core/easypdf/document.h` | cached text page |
| `textRange` | Document | `core/easypdf/document.h` |  |
| `textRects` | Document | `core/easypdf/document.h` |  |
| `TextSearch` | (全局) | `app/pageview.h` | Find-bar state. |
| `utf16ToUtf8` | easypdf | `core/easypdf/document.h` | UTF helpers |
| `utf16ToUtf8` | easypdf | `core/easypdf/document.h` | UTF helpers |
| `utf8ToUtf16` | easypdf | `core/easypdf/document.h` | UTF helpers |

### 表单（28）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `add-field` | easypdf-cli | `cli/main.cpp` |  |
| `addCheck` | FormDialog | `app/dialogs.h` |  |
| `addFormField` | easypdf | `core/easypdf/structure.h` |  |
| `exportFormXfdf` | Document | `core/easypdf/document.h` | Form data exchange (XFDF). |
| `fields` | easypdf-cli | `cli/main.cpp` | list form fields |
| `FieldSpec` | easypdf | `core/easypdf/structure.h` |  |
| `fill` | easypdf-cli | `cli/main.cpp` | fill form fields |
| `flattenFormPages` | easypdf | `core/easypdf/structure.h` | Removing form fields would make their filled-in values vanish, so cal… |
| `form` | FormDialog | `app/dialogs.h` |  |
| `form-export` | easypdf-cli | `cli/main.cpp` | export field values |
| `form-import` | easypdf-cli | `cli/main.cpp` | import field values |
| `form-reset` | easypdf-cli | `cli/main.cpp` | clear text fields |
| `formChar` | Document | `core/easypdf/document.h` | Interactive forwarding (GUI). |
| `FormDialog` | (全局) | `app/dialogs.h` | The one small form dialog every option dialog is built from: add rows… |
| `FormFieldInfo` | easypdf | `core/easypdf/document.h` |  |
| `formFields` | Document | `core/easypdf/document.h` |  |
| `formHasFieldAt` | Document | `core/easypdf/document.h` | Interactive forwarding (GUI). |
| `formKeyDown` | Document | `core/easypdf/document.h` | Interactive forwarding (GUI). |
| `formKillFocus` | Document | `core/easypdf/document.h` | Interactive forwarding (GUI). |
| `formMouseDown` | Document | `core/easypdf/document.h` | Interactive forwarding (GUI). |
| `formMouseMove` | Document | `core/easypdf/document.h` | Interactive forwarding (GUI). |
| `formMouseUp` | Document | `core/easypdf/document.h` | Interactive forwarding (GUI). |
| `hasForm` | Document | `core/easypdf/document.h` |  |
| `importFormXfdf` | Document | `core/easypdf/document.h` | Form data exchange (XFDF). |
| `Kind` | FieldSpec | `core/easypdf/structure.h` |  |
| `resetForm` | Document | `core/easypdf/document.h` | clears text fields; returns count |
| `run` | FormDialog | `app/dialogs.h` | adds OK / Cancel and shows the dialog modally; true when accepted |
| `setFormFieldValue` | Document | `core/easypdf/document.h` | text fields |

### 结构/标签/书签（44）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `aboutToModify` | Sidebar | `app/sidebar.h` | [信号] attachments: take an undo snapshot |
| `addAttachment` | Document | `core/easypdf/document.h` |  |
| `addAttachment` | Sidebar | `app/sidebar.h` | Embeds a file: undo snapshot + modified() only on success. |
| `addBookmark` | Sidebar | `app/sidebar.h` | Bookmark editing without dialogs (the context menu prompts, then call… |
| `attachmentData` | Document | `core/easypdf/document.h` |  |
| `AttachmentInfo` | easypdf | `core/easypdf/document.h` |  |
| `attachments` | Document | `core/easypdf/document.h` |  |
| `attachments` | easypdf-cli | `cli/main.cpp` | list embedded files |
| `autotag` | easypdf | `core/easypdf/structure.h` |  |
| `autotag` | easypdf-cli | `cli/main.cpp` | make a tagged PDF |
| `AutotagOptions` | easypdf | `core/easypdf/structure.h` |  |
| `AutotagReport` | easypdf | `core/easypdf/structure.h` |  |
| `bookmarks-auto` | easypdf-cli | `cli/main.cpp` | bookmarks from headings |
| `bookmarks-set` | easypdf-cli | `cli/main.cpp` | bookmarks from lines "level<TAB>page<TAB>title" |
| `bookmarkTree` | Sidebar | `app/sidebar.h` | Bookmark editing without dialogs (the context menu prompts, then call… |
| `deleteBookmark` | Sidebar | `app/sidebar.h` | Bookmark editing without dialogs (the context menu prompts, then call… |
| `detectHeadings` | easypdf | `core/easypdf/structure.h` | Find heading lines (larger font than the body text) and nest them by… |
| `editOutline` | easypdf | `core/easypdf/structure.h` | Edit one bookmark in place; every other item keeps its action and att… |
| `freeAttachmentName` | Sidebar | `app/sidebar.h` | `name` when no attachment uses it, otherwise "name (2).ext", "name (3… |
| `hasStructureSupport` | easypdf | `core/easypdf/structure.h` | True when the library was built with qpdf (all functions below need i… |
| `isTagged` | Document | `core/easypdf/document.h` | the catalog marks the document as tagged (cheap, no tree walk) |
| `measureLabel` | PageView | `app/pageview.h` |  |
| `metadata` | Document | `core/easypdf/document.h` | Title, Author, Subject, Keywords, Creator, Producer |
| `modified` | Sidebar | `app/sidebar.h` | [信号] attachments changed |
| `Op` | OutlineEdit | `core/easypdf/structure.h` |  |
| `outline` | Document | `core/easypdf/document.h` |  |
| `OutlineEdit` | easypdf | `core/easypdf/structure.h` | Edit one bookmark in place; every other item keeps its action and att… |
| `outlineEdited` | Sidebar | `app/sidebar.h` | [信号] apply takeBookmarkEdits() to the document |
| `OutlineItem` | easypdf | `core/easypdf/document.h` |  |
| `outlineItems` | Sidebar | `app/sidebar.h` | Bookmarks as shown in the tree (after Add / Rename / Delete). |
| `page-labels` | easypdf-cli | `cli/main.cpp` | e.g. "1:r,5:D" (page:style[:prefix[:first]]) |
| `pageLabel` | Document | `core/easypdf/document.h` | "" when the document defines no page labels |
| `PageLabelRange` | easypdf | `core/easypdf/structure.h` |  |
| `parsePageLabelSpec` | easypdf | `core/easypdf/structure.h` | Parse "1:r,5:D" or "1:D:A-" (page:style[:prefix[:first]] separated by… |
| `readTags` | easypdf | `core/easypdf/structure.h` | Read back the structure tree of a page (via PDFium): element types in… |
| `refreshAttachments` | Sidebar | `app/sidebar.h` |  |
| `removeAttachment` | Document | `core/easypdf/document.h` |  |
| `renameBookmark` | Sidebar | `app/sidebar.h` | Bookmark editing without dialogs (the context menu prompts, then call… |
| `setMetadata` | easypdf | `core/easypdf/structure.h` | Keys: Title, Author, Subject, Keywords, Creator, Producer. |
| `setPageLabels` | easypdf | `core/easypdf/structure.h` |  |
| `TagNode` | easypdf | `core/easypdf/structure.h` | Read back the structure tree of a page (via PDFium): element types in… |
| `tags` | easypdf-cli | `cli/main.cpp` | show the structure tree |
| `takeBookmarkEdits` | Sidebar | `app/sidebar.h` | Edits made since the last call, oldest first, for easypdf::editOutlin… |
| `writeOutline` | easypdf | `core/easypdf/structure.h` | Replace the outline; an empty list removes it. |

### 安全/加密（18）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `addRedactMark` | PageView | `app/pageview.h` | Redaction marks: collected with the Redact tool (or search), applied… |
| `addRedactMarks` | PageView | `app/pageview.h` | Redaction marks: collected with the Redact tool (or search), applied… |
| `applyRedactions` | PageView | `app/pageview.h` | objects removed or changed, -1 on failure |
| `clearRedactions` | PageView | `app/pageview.h` |  |
| `decrypt` | easypdf-cli | `cli/main.cpp` | remove password |
| `encrypt` | easypdf-cli | `cli/main.cpp` |  |
| `isEncrypted` | Document | `core/easypdf/document.h` |  |
| `password` | Document | `core/easypdf/document.h` |  |
| `redact` | Document | `core/easypdf/document.h` | Redaction: permanently removes text, paths and annotations under the… |
| `redact` | easypdf-cli | `cli/main.cpp` |  |
| `redactionCount` | PageView | `app/pageview.h` |  |
| `removeRedactMarks` | PageView | `app/pageview.h` | Takes back marks added by addRedactMarks (one equal mark per rect; ot… |
| `sanitize` | easypdf | `core/easypdf/structure.h` |  |
| `sanitize` | easypdf-cli | `cli/main.cpp` |  |
| `SanitizeOptions` | easypdf | `core/easypdf/structure.h` |  |
| `SanitizeReport` | easypdf | `core/easypdf/structure.h` |  |
| `saveWithQpdf` | Document | `core/easypdf/document.h` |  |
| `total` | SanitizeReport | `core/easypdf/structure.h` |  |

### 渲染（19）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `deviceToPage` | Document | `core/easypdf/document.h` | Device <-> page coordinates for a page rendered at `scale` with its t… |
| `FitMode` | PageView | `app/pageview.h` |  |
| `fitMode` | PageView | `app/pageview.h` |  |
| `invalidateAll` | PageView | `app/pageview.h` |  |
| `invalidatePage` | PageView | `app/pageview.h` |  |
| `pageRectInViewport` | PageView | `app/pageview.h` |  |
| `pageToDevice` | Document | `core/easypdf/document.h` | Device <-> page coordinates for a page rendered at `scale` with its t… |
| `PageView` | (全局) | `app/pageview.h` |  |
| `refreshThumbnail` | Sidebar | `app/sidebar.h` | -1 = all |
| `render` | easypdf-cli | `cli/main.cpp` | render one page |
| `renderPage` | Document | `core/easypdf/document.h` |  |
| `renderThumbnail` | Document | `core/easypdf/document.h` |  |
| `setZoom` | PageView | `app/pageview.h` |  |
| `toViewport` | PageView | `app/pageview.h` |  |
| `toViewport` | PageView | `app/pageview.h` |  |
| `zoom` | PageView | `app/pageview.h` |  |
| `zoomChanged` | PageView | `app/pageview.h` | [信号] |
| `zoomIn` | PageView | `app/pageview.h` |  |
| `zoomOut` | PageView | `app/pageview.h` |  |

### 导出/转换（11）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `applyTransform` | easypdf | `core/easypdf/structure.h` | Serialise `doc`, run `fn`, and open the result. |
| `clone` | Document | `core/easypdf/document.h` | via save+reload (used for undo snapshots) |
| `compress` | easypdf-cli | `cli/main.cpp` | recompress streams, object streams |
| `img2pdf` | easypdf-cli | `cli/main.cpp` | images to PDF |
| `needsFullSave` | Document | `core/easypdf/document.h` | `incremental` is ignored (a full rewrite is done) once needsFullSave(… |
| `openMemory` | Document | `core/easypdf/document.h` | The whole file is read into memory so the original can be overwritten… |
| `requireFullSave` | Document | `core/easypdf/document.h` | set by redact(); for other destructive ops |
| `save` | Document | `core/easypdf/document.h` | `incremental` is ignored (a full rewrite is done) once needsFullSave(… |
| `saveToMemory` | Document | `core/easypdf/document.h` | `incremental` is ignored (a full rewrite is done) once needsFullSave(… |
| `Transform` | easypdf | `core/easypdf/structure.h` | Serialise `doc`, run `fn`, and open the result. |
| `WriteOptions` | Document | `core/easypdf/document.h` |  |

### 其他（62）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `aboutToModify` | PageView | `app/pageview.h` | [信号] take an undo snapshot now |
| `apply` | theme | `app/theme.h` | Apply (or re-apply at runtime) the light or dark look. |
| `attach` | easypdf-cli | `cli/main.cpp` | embed a file |
| `bates` | easypdf-cli | `cli/main.cpp` |  |
| `Bytes` | easypdf | `core/easypdf/structure.h` |  |
| `canRedo` | History | `core/easypdf/document.h` |  |
| `canUndo` | History | `core/easypdf/document.h` |  |
| `clear` | History | `core/easypdf/document.h` |  |
| `Color` | easypdf | `core/easypdf/document.h` |  |
| `createNew` | Document | `core/easypdf/document.h` |  |
| `detach` | easypdf-cli | `cli/main.cpp` | save an embedded file |
| `Document` | easypdf | `core/easypdf/document.h` |  |
| `document` | PageView | `app/pageview.h` |  |
| `easypdfAppIcon` | (全局) | `app/appicon.h` |  |
| `fileVersion` | Document | `core/easypdf/document.h` |  |
| `fromFile` | Image | `core/easypdf/document.h` |  |
| `handle` | Document | `core/easypdf/document.h` | Low-level access |
| `height` | RectF | `core/easypdf/document.h` |  |
| `help` | easypdf-cli | `cli/main.cpp` |  |
| `History` | easypdf | `core/easypdf/document.h` | Snapshot-based undo/redo history. |
| `iconDarkMode` | (全局) | `app/icons.h` |  |
| `iconNames` | (全局) | `app/icons.h` | Every icon name makeIcon() knows (handy for tests / icon sheets). |
| `Image` | easypdf | `core/easypdf/document.h` | 32-bit BGRA image, top-down rows. |
| `info` | easypdf-cli | `cli/main.cpp` | document information, outline, labels, annotations |
| `initLibrary` | easypdf | `core/easypdf/document.h` | Initialises PDFium once for the process. |
| `isDark` | theme | `app/theme.h` | The scheme last passed to apply(). |
| `isNull` | Image | `core/easypdf/document.h` |  |
| `lastMeasurement` | PageView | `app/pageview.h` | Measure tool: last measured distance in points; label "12.3 pt 4.34 m… |
| `line` | easypdf-cli | `cli/main.cpp` |  |
| `MainWindow` | (全局) | `app/mainwindow.h` |  |
| `makeIcon` | (全局) | `app/icons.h` | Follows the global scheme set with setIconDarkMode() at paint time, s… |
| `makeIcon` | (全局) | `app/icons.h` | Always paints for the given scheme (dark = light strokes for dark bac… |
| `meta` | easypdf-cli | `cli/main.cpp` | show or set Title/Author/Subject/Keywords/Creator/Producer |
| `modified` | Document | `core/easypdf/document.h` |  |
| `nightMode` | PageView | `app/pageview.h` | Display. |
| `normalized` | RectF | `core/easypdf/document.h` |  |
| `open` | Document | `core/easypdf/document.h` | The whole file is read into memory so the original can be overwritten… |
| `openFile` | MainWindow | `app/mainwindow.h` |  |
| `PointF` | easypdf | `core/easypdf/document.h` | All geometry is in PDF user space: points (1/72 in), origin bottom-le… |
| `push` | History | `core/easypdf/document.h` | state *before* an edit |
| `RectF` | easypdf | `core/easypdf/document.h` |  |
| `redo` | History | `core/easypdf/document.h` |  |
| `savePng` | Image | `core/easypdf/document.h` |  |
| `setDocument` | PageView | `app/pageview.h` |  |
| `setDocument` | Sidebar | `app/sidebar.h` |  |
| `setIconDarkMode` | (全局) | `app/icons.h` | theme::apply() calls this |
| `setModified` | Document | `core/easypdf/document.h` |  |
| `setNightMode` | PageView | `app/pageview.h` | Display. |
| `setNightMode` | Sidebar | `app/sidebar.h` |  |
| `setTool` | PageView | `app/pageview.h` |  |
| `shutdownLibrary` | easypdf | `core/easypdf/document.h` | Initialises PDFium once for the process. |
| `Sidebar` | (全局) | `app/sidebar.h` | Left panel: page thumbnails (drag to reorder), bookmarks (editable),… |
| `SizeF` | easypdf | `core/easypdf/document.h` |  |
| `statusMessage` | PageView | `app/pageview.h` | [信号] |
| `systemPrefersDark` | theme | `app/theme.h` | True when the OS asks for dark mode (QStyleHints::colorScheme, Qt >=… |
| `toColor` | (全局) | `app/dialogs.h` |  |
| `Tool` | PageView | `app/pageview.h` |  |
| `tool` | PageView | `app/pageview.h` |  |
| `unattach` | easypdf-cli | `cli/main.cpp` | remove an embedded file |
| `undo` | History | `core/easypdf/document.h` | `current` is the present state; returns the state to restore. |
| `united` | RectF | `core/easypdf/document.h` |  |
| `width` | RectF | `core/easypdf/document.h` |  |
