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
| `src/core/easypdf/annotprops.h` | 7 | 14 | Editable properties of an annotation EasyPdf can create (0.5). |
| `src/core/easypdf/convert.h` | 0 | 4 | EasyPdf Editor - Office <-> PDF conversion through the optional "office" plugin… |
| `src/core/easypdf/document.h` | 19 | 160 | EasyPdf Editor - core library (no Qt dependency) Thin, safe C++ wrapper over PD… |
| `src/core/easypdf/ocr.h` | 4 | 8 | EasyPdf Editor - OCR (scanned page -> searchable PDF, or plain text) through th… |
| `src/core/easypdf/perflog.h` | 1 | 8 | Opt-in performance log: how long each step of opening, laying out and showing a… |
| `src/core/easypdf/plugins.h` | 2 | 9 | EasyPdf Editor - optional plugins (OCR, signing, Office conversion, XFA). |
| `src/core/easypdf/pluginstore.h` | 2 | 14 | EasyPdf Editor - getting optional plugins from the project's GitHub release: th… |
| `src/core/easypdf/sealauth.h` | 7 | 31 | EasyPdf Editor - protected seals (use authorisation, 0.7). |
| `src/core/easypdf/seallog.h` | 1 | 4 | EasyPdf Editor - local seal usage log (who used which stamp, when, on which fil… |
| `src/core/easypdf/signature.h` | 6 | 15 | EasyPdf Editor - PDF digital signatures (read, verify, sign). |
| `src/core/easypdf/structure.h` | 16 | 20 | EasyPdf Editor - document-structure features (tags, bookmarks, metadata, page l… |
| `src/core/easypdf/xfa.h` | 4 | 10 | EasyPdf Editor - XFA forms without an XFA engine (no V8). |
| `src/app/appicon.h` | 0 | 1 | Application icon from the Qt resource added by cmake/AppIcon.cmake (easypdf_add… |
| `src/app/autosave.h` | 3 | 12 |  |
| `src/app/convertdialogs.h` | 0 | 6 | EasyPdf Editor - dialogs for the "office" (Office <-> PDF) and "xfa" plugins. |
| `src/app/dialogs.h` | 1 | 9 |  |
| `src/app/doctabs.h` | 1 | 12 | Document tabs drawn like a browser's tab strip: tabs with rounded top corners o… |
| `src/app/engineguard.h` | 1 | 1 | EasyPdf Editor - the GUI side of the PDFium lock (easypdf::engineMutex). |
| `src/app/icons.h` | 0 | 6 |  |
| `src/app/instance.h` | 0 | 3 |  |
| `src/app/mainwindow.h` | 2 | 18 |  |
| `src/app/ocrdialogs.h` | 0 | 3 | OCR dialogs (Document > OCR). |
| `src/app/pageview.h` | 6 | 109 |  |
| `src/app/pluginmanager.h` | 0 | 2 | EasyPdf Editor - the Plugins window: lists the optional plugins, downloads them… |
| `src/app/propertypanel.h` | 3 | 26 | The right-side "Properties" panel (0.5): edits the selected annotation live, or… |
| `src/app/ruler.h` | 3 | 24 |  |
| `src/app/sealdialogs.h` | 1 | 8 | Protected seals (0.7, easypdf/sealauth.h): creating one, importing one from ano… |
| `src/app/sidebar.h` | 1 | 25 |  |
| `src/app/signdialogs.h` | 1 | 5 | Digital signature dialogs (sign, list/verify). |
| `src/app/splitview.h` | 0 | 2 |  |
| `src/app/starttrace.h` | 0 | 6 | Opt-in start-up trace (EASYPDF_STARTUP_TRACE=1 or --startup-trace). |
| `src/app/theme.h` | 0 | 4 |  |
| `src/app/toolspanel.h` | 2 | 25 | The "All Tools" pane: a list of the editor's tool groups, each a coloured line… |
| `src/cli/main.cpp` | — | 79 个命令 | easypdf-cli 命令行命令 |

合计：94 个类型，604 个函数，79 个命令行命令。

## src/core/easypdf/annotprops.h

> Editable properties of an annotation EasyPdf can create (0.5). One struct for every kind, so the property panel and the CLI use a single get/set pair. The core builds the appearance from these values (shapes share one base class in src/core/shapes.cpp) and keeps them in the annotation so a later edit starts from the same values.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `LineStyle` | easypdf | `enum class LineStyle : uint8_t { Solid, Dashed, Dotted }` |  |
| `LineEnd` | easypdf | `enum class LineEnd : uint8_t { None, OpenArrow, ClosedArrow, Circle, Square, Diamond }` |  |
| `StampShape` | easypdf | `enum class StampShape : uint8_t { Rect, RoundRect, Circle, Ellipse, Triangle }` |  |
| `AnnotField` | easypdf | `enum AnnotField : uint32_t { kFieldColor, kFieldFill, kFieldOpacity, kFieldWidth, kFieldLineStyle, kFieldLineEnds, kFieldText, kFieldFont, kFieldRotation, kFieldStamp }` | Which fields apply to an annotation (AnnotProps::fields). |
| `AnnotProps` | easypdf | `struct AnnotProps { type, isTextBox, isArrow, fields, rect, color, fill, opacity, width, lineStyle, startEnd, endEnd, text, fontFile, fontSize, rotation, shape, ringText, subText, strokes, quads, templateId }` |  |
| `annotPropsToText` | easypdf | `std::string annotPropsToText(const AnnotProps& p)` | The props as "key=value" lines (the template and /EasyPdfProps format; also what the CLI prints): kind, color/fill (RRGGBBAA), opacity, width, style, ends, size, font, rotation, shape, text, ring, sub, rect. Only the keys of the kind's fields are written. |
| `annotPropsFromText` | easypdf | `bool annotPropsFromText(const std::string& text, AnnotProps* p)` | Applies "key=value" lines onto *p (other keys keep their values). False when a line is not understood (the other lines are still applied). |
| `TemplateStatus` | easypdf | `enum class TemplateStatus : uint8_t { Ok, NotFound, NeedsPassword, WrongPassword, WrongMachine, Damaged, Unsupported, WriteFailed, ProtectedSeal }` | Stamp templates (0.6): one file per template in `dir` (the app's settings folder/stamps), "<name>.stamp". The file is encrypted and bound to this computer and user account, and can also need a password (see src/core/stampvault.cpp for the format). A template copied to another computer cannot be opened. Plain 0.5 templates are read and re-saved encrypted. |
| `templateStatusText` | easypdf | `const char* templateStatusText(TemplateStatus s)` | The status as a short English message (for the CLI and logs). |
| `saveStampTemplate` | easypdf | `bool saveStampTemplate(const std::string& dir, const std::string& name, const AnnotProps& p, std::string* error = nullptr)` | Saves (replaces) a template with a new id; `password` empty: no password. A template with a password needs both this computer and the password. The password is remembered for this session (see lockStampTemplates). |
| `saveStampTemplate` | easypdf | `bool saveStampTemplate(const std::string& dir, const std::string& name, const AnnotProps& p, const std::string& password, std::string* error = nullptr)` | （同上） |
| `stampTemplateNames` | easypdf | `std::vector<std::string> stampTemplateNames(const std::string& dir)` | （同上） |
| `stampTemplateName` | easypdf | `std::string stampTemplateName(const std::string& name)` | The name a template saved as `name` is listed under (characters a file name cannot hold replaced); empty when `name` cannot be a template name. |
| `loadStampTemplate` | easypdf | `TemplateStatus loadStampTemplate(const std::string& dir, const std::string& name, AnnotProps* out, const std::string& password, std::string* error = nullptr)` | Loads a template. `password` is needed once per session for a protected template (empty: use what this session remembers); after it opens, the template stays unlocked until lockStampTemplates. out->templateId is the template's id. |
| `loadStampTemplate` | easypdf | `bool loadStampTemplate(const std::string& dir, const std::string& name, AnnotProps* out)` | Same, true only for TemplateStatus::Ok (protected templates: only when already unlocked). |
| `removeStampTemplate` | easypdf | `bool removeStampTemplate(const std::string& dir, const std::string& name)` | （同上） |
| `StampTemplateInfo` | easypdf | `struct StampTemplateInfo { exists, hasPassword, unlocked, plain, id, protectedSeal }` | What a template's file says without opening it (not authenticated: for display only). |
| `stampTemplateInfo` | easypdf | `StampTemplateInfo stampTemplateInfo(const std::string& dir, const std::string& name)` | （同上） |
| `changeStampTemplatePassword` | easypdf | `TemplateStatus changeStampTemplatePassword(const std::string& dir, const std::string& name, const std::string& oldPassword, const std::string& newPassword, std::string* error = nullptr)` | Sets, changes (`oldPassword` must be right, even when unlocked) or, with `newPassword` empty, removes a template's password. The template keeps its id. |
| `lockStampTemplates` | easypdf | `void lockStampTemplates()` | Forgets every password given in this session (also done at exit). |
| `unlockedStampTemplateCount` | easypdf | `int unlockedStampTemplateCount()` | （同上） |

## src/core/easypdf/convert.h

> EasyPdf Editor - Office <-> PDF conversion through the optional "office" plugin (plugins/office/). Formats are taken from the file extensions.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `officePluginAvailable` | easypdf | `bool officePluginAvailable()` | file check only; nothing is loaded |
| `conversionFormats` | easypdf | `std::string conversionFormats(std::string* error = nullptr)` | "from>to" pairs the plugin can do on this machine right now, e.g. "docx>pdf,pdf>docx"; "" with error set when the plugin is missing. |
| `fileExtension` | easypdf | `std::string fileExtension(const std::string& path)` | Lower-case extension without the dot ("" when none). |
| `convertFile` | easypdf | `bool convertFile(const std::string& in, const std::string& out, std::string* error = nullptr, const std::function<bool(int, int)>& progress = nullptr, std::string* log = nullptr)` | Converts `in` to `out`. progress(done, total) is called during long work and returns false to cancel. `log` receives the plugin's notes (e.g. which program did an Office -> PDF job). |

## src/core/easypdf/document.h

> EasyPdf Editor - core library (no Qt dependency) Thin, safe C++ wrapper over PDFium (and qpdf for encryption / optimisation).

### 未分节

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `PointF` | easypdf | `struct PointF { x, y }` |  |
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
| `OutlineNode` | easypdf | `struct OutlineNode { title, page, top, handle, hasChildren }` | One level of the bookmark tree, read on demand (big files can have 100 000 bookmarks). `handle` is valid while the document lives; pass it to outlineChildren() for the next level. |
| `AttachmentInfo` | easypdf | `struct AttachmentInfo { name, size }` |  |
| `PageObjectInfo` | easypdf | `struct PageObjectInfo { index, type, bounds, text, fontSize }` | One object in a page's content (text run, path, image, shading, form XObject). |
| `Type` | PageObjectInfo | `enum Type { Unknown, Text, Path, ImageObj, Shading, Form }` |  |
| `HeaderFooterOptions` | easypdf | `struct HeaderFooterOptions { headerLeft, headerCenter, headerRight, footerLeft, footerCenter, footerRight, fontSize, color, margin, fontFile, pages, startNumber, batesPrefix, batesSuffix, batesStart, batesDigits, date, fileName }` |  |
| `AnnotType` | easypdf | `enum class AnnotType { Unknown, Text, Link, FreeText, Line, Square, Circle, Polygon, PolyLine, Highlight, Underline, Squiggly, StrikeOut, Stamp, Ink, Popup, Widget, Other }` |  |
| `annotTypeName` | easypdf | `const char* annotTypeName(AnnotType t)` |  |
| `AnnotInfo` | easypdf | `struct AnnotInfo { index, type, rect, color, contents, author, locked }` |  |
| `FormFieldInfo` | easypdf | `struct FormFieldInfo { page, name, value, type, rect }` |  |
| `initLibrary` | easypdf | `void initLibrary()` | Initialises PDFium once for the process. |
| `shutdownLibrary` | easypdf | `void shutdownLibrary()` | （同上） |
| `Document` | easypdf | `class Document { onFormInvalidate }` |  |
| `~Document` | Document | `~Document()` | [析构] |
| `History` | easypdf | `class History` | Snapshot-based undo/redo history, bounded by steps and by bytes (oldest dropped first; the newest undo step and the next redo step are always kept, however big). |
| `History` | History | `explicit History(size_t maxSteps = 50, size_t maxBytes = size_t(1) <<30)` | [构造] |
| `push` | History | `void push(std::vector<uint8_t> snapshot)` | state *before* an edit |
| `canUndo` | History | `bool canUndo() const` |  |
| `canRedo` | History | `bool canRedo() const` |  |
| `undo` | History | `std::vector<uint8_t> undo(std::vector<uint8_t> current)` | `current` is the present state; returns the state to restore. |
| `redo` | History | `std::vector<uint8_t> redo(std::vector<uint8_t> current)` |  |
| `clear` | History | `void clear()` |  |
| `undoSteps` | History | `size_t undoSteps() const` |  |
| `bytes` | History | `size_t bytes() const` | held by undo and redo steps |
| `TextDiffLine` | easypdf | `struct TextDiffLine { op, pageA, pageB, text }` | Line-based text comparison of two documents. |
| `compareText` | easypdf | `std::vector<TextDiffLine> compareText(Document& a, Document& b)` | （同上） |
| `utf8ToUtf16` | easypdf | `std::u16string utf8ToUtf16(const std::string& s)` | UTF helpers |
| `utf16ToUtf8` | easypdf | `std::string utf16ToUtf8(const std::u16string& s)` | （同上） |
| `utf16ToUtf8` | easypdf | `std::string utf16ToUtf8(const unsigned short* s, size_t len)` | （同上） |
| `releaseFreeMemory` | easypdf | `void releaseFreeMemory()` | Hands freed heap memory back to the system (glibc malloc_trim, Windows HeapCompact, macOS pressure relief). After freeing a lot at once: allocators keep freed small blocks otherwise. |
| `engineMutex` | easypdf | `std::recursive_mutex& engineMutex()` | PDFium is one library with global state, safe on one thread at a time. A worker thread that reads a document holds this lock while it calls PDFium; while engineJobs() > 0 the GUI holds it for each event it handles (EasyApplication::notify), so the two never overlap. |
| `engineJobs` | easypdf | `std::atomic<int>& engineJobs()` | （同上） |
| `parsePageRange` | easypdf | `bool parsePageRange(const std::string& spec, int pageCount, std::vector<int>* out)` | Parse "1-3,5,8-" (1-based, inclusive) into 0-based indices. Returns false on syntax error. |

### Opening

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `open` | Document | `static std::unique_ptr<Document> open(const std::string& path, const std::string& password = {}, std::string* error = nullptr, bool* needsPassword = nullptr)` | Linux / macOS stream every file; Windows reads files under 32 MB into memory (env EASYPDF_STREAM_MIN_MB sets the limit everywhere; 0 = always stream). Streamed files stay open and PDFium reads the parts it needs (on Windows other programs may read it but not change it; a file another program has open for writing is read into memory instead). Saving over it works on every platform (see releaseFile). Windows: files over 2 GB are refused (PDFium's offsets are 32-bit there). |
| `openMemory` | Document | `static std::unique_ptr<Document> openMemory(std::vector<uint8_t> data, const std::string& password = {}, std::string* error = nullptr, bool* needsPassword = nullptr)` | （同上） |
| `createNew` | Document | `static std::unique_ptr<Document> createNew()` |  |

### Saving

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `saveToMemory` | Document | `std::vector<uint8_t> saveToMemory(bool incremental = false)` | `incremental` is ignored (a full rewrite is done) once needsFullSave() is true: an incremental update would keep every original object, e.g. redacted text. |
| `save` | Document | `bool save(const std::string& path, bool incremental = false, std::string* error = nullptr)` | （同上） |
| `recoveryBytes` | Document | `std::vector<uint8_t> recoveryBytes(bool* addedOnly)` | 0.7.9 (auto-save): the document as it is now, for a recovery copy. Written as an incremental update, so the cost follows what was loaded and changed, not the size of the file. With `*addedOnly` set, a streamed document gives only the bytes such an update adds to its file, and the file is not read; it is cleared when the result is a whole document after all (in memory, new, or needsFullSave()). Unlike saveToMemory() it leaves the form field that is being typed in alone: its new text is in the copy once the field is left. |
| `needsFullSave` | Document | `bool needsFullSave() const` |  |
| `signatureCount` | Document | `int signatureCount()` | signature fields with a value (cheap: PDFium only) |
| `requireFullSave` | Document | `void requireFullSave()` | set by redact(); for other destructive ops |
| `clone` | Document | `std::unique_ptr<Document> clone()` | via save+reload (used for undo snapshots) |
| `sourceBytes` | Document | `std::vector<uint8_t> sourceBytes() const` | The bytes the document was opened from (unchanged by later edits). Signatures are checked against these; saveToMemory() would rewrite the file. A copy: for a streamed document the file is read. |
| `sourcePath` | Document | `const std::string& sourcePath() const` | The file open() was given ("" for openMemory / createNew). |
| `isStreamed` | Document | `bool isStreamed() const` | still reads from its file (not detached) |
| `streamsFrom` | Document | `bool streamsFrom(const std::string& path) const` | same file (by identity, not name) |
| `detachFromFile` | Document | `bool detachFromFile()` | Reads the rest of the file into memory and closes it; later reads come from memory. Idempotent; false (and still streamed) when the file cannot be read. |
| `releaseFile` | Document | `static void releaseFile(const std::string& path, bool inPlace = false)` | Call before anything writes `path`: every open document streamed from that file is detached first. Needed on Windows (the open file cannot be replaced) and, everywhere, when the file is rewritten in place (`inPlace`); a replace-by-rename on POSIX leaves the open file intact and costs nothing. Document::save and saveWithQpdf call it themselves. |

### Info

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `pageCount` | Document | `int pageCount() const` |  |
| `pageSize` | Document | `SizeF pageSize(int page) const` | displayed size (rotation applied); read once, then kept |
| `knownPageSize` | Document | `SizeF knownPageSize(int page, SizeF orElse) const` | The kept size, or `orElse` when the page's size was not read yet (no PDFium call). |
| `lazyPageSizes` | Document | `bool lazyPageSizes() const` | 0.7.6 (Lee): a file over 50 MB or over 1000 pages reads its page sizes as they are needed (the view estimates the rest); smaller files read them all at once. |
| `pageRotation` | Document | `int pageRotation(int page) const` | quarter turns clockwise, 0..3 |
| `metadata` | Document | `std::string metadata(const std::string& key) const` | Title, Author, Subject, Keywords, Creator, Producer |
| `outline` | Document | `std::vector<OutlineItem> outline() const` | the whole tree (reads every bookmark) |
| `outlineChildren` | Document | `std::vector<OutlineNode> outlineChildren(const void* parent = nullptr) const` | nullptr = top |
| `bookmarkPage` | Document | `int bookmarkPage(const void* handle) const` | The page a bookmark (OutlineNode::handle) goes to, -1 = none. 0.7.6: looked up when needed: PDFium searches the page tree for each one (42 638 top-level bookmarks: 1.1-6 s at once). |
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
| `renderThumbnail` | Document | `Image renderThumbnail(int page, int maxSide)` | leaves the page cache as it was |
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
| `linkAt` | Document | `int linkAt(int page, PointF p, std::string* uri = nullptr, int* destPage = nullptr)` | Link under p: its index in annotations() (for removeAnnotation), or -1. `uri` gets a web address (empty for an internal link), `destPage` the target page of an internal link. |
| `addLine` | Document | `bool addLine(int page, PointF from, PointF to, Color c, float width, bool arrow, const std::string& contents = {})` | Line or arrow (stored as an ink annotation so every viewer draws it). |
| `addTextBox` | Document | `bool addTextBox(int page, RectF r, const std::string& text, float fontSize, Color c, const std::string& fontFile = {}, bool border = true, std::string* error = nullptr)` | Text box / typewriter comment (a stamp annotation that draws the text). |
| `addStamp` | Document | `bool addStamp(int page, PointF center, const std::string& text, Color c, const std::string& fontFile = {}, float fontSize = 22, std::string* error = nullptr)` | Rubber stamp with a framed word, e.g. "APPROVED". `center` in page space. |
| `removeAnnotation` | Document | `bool removeAnnotation(int page, int index)` |  |
| `setAnnotationLocked` | Document | `bool setAnnotationLocked(int page, int index, bool locked)` | F Locked (0.7.1) |
| `setLinkRect` | Document | `bool setLinkRect(int page, int index, RectF r)` | moves / resizes a link (0.7.1) |
| `annotProps` | Document | `bool annotProps(int page, int index, AnnotProps* out)` | Editable properties (0.5, see annotprops.h). annotProps returns false for annotations EasyPdf can't edit; setAnnotProps rebuilds the appearance and keeps the index. |
| `setAnnotProps` | Document | `bool setAnnotProps(int page, int index, const AnnotProps& p, std::string* error = nullptr)` | （同上） |
| `addAnnot` | Document | `int addAnnot(int page, const AnnotProps& p, std::string* error = nullptr)` | （同上） |

### Content (written into the page content stream)

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `addText` | Document | `bool addText(int page, PointF baseline, const std::string& utf8, float fontSize, Color c, const std::string& fontFile = {}, float rotationDeg = 0.f, std::string* error = nullptr, bool markAdded = true)` | fontFile empty: standard Helvetica (Latin only). Otherwise a .ttf/.otf font is embedded. |
| `addImage` | Document | `bool addImage(int page, RectF r, const Image& img, float opacity = 1.f)` |  |
| `addJpeg` | Document | `bool addJpeg(int page, RectF r, const std::string& jpegPath)` |  |
| `addRect` | Document | `bool addRect(int page, RectF r, Color fill, Color stroke = {0, 0, 0, 0}, float strokeWidth = 0)` |  |
| `flattenPage` | Document | `bool flattenPage(int page)` |  |
| `pageObjectCount` | Document | `int pageObjectCount(int page)` |  |
| `pageObjects` | Document | `std::vector<PageObjectInfo> pageObjects(int page)` | Edit-object support. |
| `pageObjectAt` | Document | `int pageObjectAt(int page, PointF p, int* type = nullptr)` | Topmost object under p, or -1; `type` gets its PageObjectInfo::Type. |
| `objectImage` | Document | `Image objectImage(int page, int index)` | An image object's pixels as drawn (mask and matrix applied); null for other objects. |
| `movePageObject` | Document | `bool movePageObject(int page, int index, float dx, float dy)` | （同上） |
| `removePageObject` | Document | `bool removePageObject(int page, int index)` | （同上） |
| `imageFrame` | Document | `bool imageFrame(int page, int index, RectF* box, float* rotationDeg)` | An image object as a frame (0.7.1): `box` is the unrotated box (page space, top > bottom), `rotationDeg` counter-clockwise about its centre. False for other objects, or a skewed or mirrored image. |
| `isAddedText` | Document | `bool isAddedText(int page, int index)` | A text object added with addText (marked in the content; 0.7.1). |
| `imageBounds` | Document | `std::vector<RectF> imageBounds(int page)` | Bounds of the page's colour / grey image objects, except bitonal ones and ones covering most of the page (scans). |
| `setImageFrame` | Document | `bool setImageFrame(int page, int index, RectF box, float rotationDeg)` | （同上） |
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
| `page` | Document | `fpdf_page_t__* page(int index)` | cached; valid until a page-structure change or release |
| `loadedPageIndex` | Document | `int loadedPageIndex(const fpdf_page_t__* p) const` | index of a cached page, -1 = none |
| `textPage` | Document | `fpdf_textpage_t__* textPage(int index)` | cached text page |
| `closePages` | Document | `void closePages()` | drop cached page handles |
| `releasePage` | Document | `void releasePage(int index)` | Drop one cached page (and its text page), e.g. after a bulk scan visited it. Edits are already written by every editing call, so nothing is lost. |
| `isPageLoaded` | Document | `bool isPageLoaded(int index) const` |  |
| `loadedPageCount` | Document | `int loadedPageCount() const` |  |
| `releasePagesExcept` | Document | `void releasePagesExcept(const std::vector<int>& keep)` | Drops every cached page not in `keep` (sorted or not); bounds memory on long documents. |

### Memory (0.5)

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `parsedBytes` | Document | `uint64_t parsedBytes() const` | PDFium keeps every object it has parsed (page content, images, fonts) until the document closes, even after the pages are released: viewing or scanning thousands of pages of a big file would keep most of the file in memory. A document that no edit has touched is reopened instead (20-30 ms on a 500 MB file), which frees all of it. Page indices stay valid; page and text-page handles and bookmark handles (OutlineNode::handle) do not: holders of bookmark handles compare reloadCount(). Bytes PDFium has read from the file since the document was (re)opened: about what it keeps parsed (counted for opened files; 0 for openMemory / createNew documents). |
| `fileReads` | Document | `uint64_t fileReads() const` | How many reads PDFium asked of the file so far (streamed documents; 0 in memory). |
| `diskReads` | Document | `uint64_t diskReads() const` | of those, how many went to the file (the rest were cached) |
| `canReload` | Document | `bool canReload() const` | Opened from a file or bytes and not touched since: no editing call, no form input, no markEdited(), not modified; and a streamed file not rewritten since by another program. |
| `reload` | Document | `bool reload(std::string* error = nullptr)` | false (nothing changed) when !canReload() |
| `reloadCount` | Document | `int reloadCount() const` |  |
| `markEdited` | Document | `void markEdited()` | Something may have changed the document that this class does not see (direct PDFium calls through handle(), a pending GUI edit): never reload it. The GUI calls this before every undo snapshot. |
| `setParseBudget` | Document | `static void setParseBudget(uint64_t bytes)` | Process-wide budget for parsedBytes() (0 = never reload, the default; the GUI sets one). |
| `parseBudget` | Document | `static uint64_t parseBudget()` | （同上） |
| `overParseBudget` | Document | `bool overParseBudget() const` | parsedBytes() above the budget and canReload() |
| `reloadIfOverBudget` | Document | `bool reloadIfOverBudget()` | Reloads when overParseBudget(). Call only where no page or text-page handle is in use (between the pages of a scan, after a paint). True when it reloaded. The freed memory stays with the allocator (the next pages reuse it): call releaseFreeMemory() once idle. |
| `outlineChildHandles` | Document | `std::vector<const void*> outlineChildHandles(const void* parent) const` | Handles of the bookmarks under `parent` (nullptr = top level), in order, without reading titles or destinations: re-finds bookmark handles after a reload. |
| `modified` | Document | `bool modified() const` |  |
| `setModified` | Document | `void setModified(bool m)` |  |

## src/core/easypdf/ocr.h

> EasyPdf Editor - OCR (scanned page -> searchable PDF, or plain text) through the optional OCR plugin (plugins/ocr, loaded on first use; see easypdf/plugins.h).

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `OcrOptions` | easypdf | `struct OcrOptions { pages, lang, dpi, force, model, progress }` |  |
| `OcrWord` | easypdf | `struct OcrWord { text, origin, end, top, box, line, confidence }` | One recognised word, page space. |
| `OcrPageResult` | easypdf | `struct OcrPageResult { page, skipped, words }` |  |
| `OcrReport` | easypdf | `struct OcrReport { recognised, skipped, words }` |  |
| `ocrAvailable` | easypdf | `bool ocrAvailable()` | the plugin folder is present (does not load it) |
| `ocrModelDir` | easypdf | `std::string ocrModelDir(const std::string& model)` | Folder of an installed model pack, "" when it is not there (does not load anything). |
| `ocrLanguages` | easypdf | `std::string ocrLanguages(std::string* error = nullptr)` | Languages of the installed plugin, e.g. "zh,en"; loads the plugin. "" + error when missing. |
| `pageHasText` | easypdf | `bool pageHasText(Document& doc, int page)` | True when the page has extractable text (other than white space). |
| `ocrRecognize` | easypdf | `bool ocrRecognize(Document& doc, const OcrOptions& opt, std::vector<OcrPageResult>* out, std::string* error = nullptr)` | Renders the pages to grey at opt.dpi and recognises them. Pages with text are skipped (result marked skipped) unless opt.force. False on error or cancel ("cancelled"). |
| `ocrResultText` | easypdf | `std::string ocrResultText(const std::vector<OcrPageResult>& pages)` | Plain text of the results: words joined by spaces, one line per text line, pages separated by a form feed. |
| `ocrTextLayer` | easypdf | `std::vector<TextLayerPage> ocrTextLayer(const std::vector<OcrPageResult>& pages)` | Text-layer words (addTextLayer) for the results. |
| `ocrPages` | easypdf | `std::unique_ptr<Document> ocrPages(Document& doc, const OcrOptions& opt, OcrReport* report = nullptr, Bytes* before = nullptr, std::string* error = nullptr)` | Recognise + add an invisible text layer. Returns the new document (nullptr with error on failure, cancel, or when no page needed OCR). `before` receives the serialised input (the undo step for the GUI). |

## src/core/easypdf/perflog.h

> Opt-in performance log: how long each step of opening, laying out and showing a document takes. On with EASYPDF_PERF_LOG=1 or setEnabled(true) (Help > Performance log in the app). Each line goes to <temp>/easypdf-perf.log: time, step, milliseconds and counts such as pages or bytes, never names or contents of documents. When off, a Scope costs one flag test.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `enabled` | easypdf::perf | `bool enabled()` |  |
| `setEnabled` | easypdf::perf | `void setEnabled(bool on)` |  |
| `logPath` | easypdf::perf | `std::string logPath()` |  |
| `nowUs` | easypdf::perf | `int64_t nowUs()` | monotonic microseconds |
| `Scope` | easypdf::perf | `class Scope` | One timed step; nested steps are indented under the step that runs them. |
| `Scope` | Scope | `explicit Scope(const char* what)` | [构造] |
| `~Scope` | Scope | `~Scope()` | [析构] |
| `detail` | Scope | `void detail(std::string d)` | e.g. "40000 pages" |
| `note` | easypdf::perf | `void note(const char* what, int64_t startUs, const std::string& detail = {})` | A step measured by hand (start from nowUs()), e.g. from opening to the first paint. |

## src/core/easypdf/plugins.h

> EasyPdf Editor - optional plugins (OCR, signing, Office conversion, XFA). Loaded lazily on first use; see src/plugin/easypdf_plugin.h for the ABI.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `PluginInfo` | easypdf | `struct PluginInfo { id, name, version, licenses, path, kind }` |  |
| `pluginSearchDirs` | easypdf | `std::vector<std::string> pluginSearchDirs()` | Folders searched, in order: $EASYPDF_PLUGIN_PATH (';' or ':' separated; relative entries are taken from the current folder), <exe dir>/plugins, <exe dir>/../lib/easypdf/plugins (Linux install layout). Last comes userPluginDir(), where downloaded plugins go when the program folder is read-only. |
| `userPluginDir` | easypdf | `std::string userPluginDir()` | %LOCALAPPDATA%/EasyPdfEditor/plugins, ~/Library/Application Support/EasyPdfEditor/plugins or $XDG_DATA_HOME (~/.local/share)/EasyPdfEditor/plugins; "" when there is no such folder. |
| `pluginLoaded` | easypdf | `bool pluginLoaded(const std::string& id)` | loadPlugin() succeeded in this process |
| `availablePluginIds` | easypdf | `std::vector<std::string> availablePluginIds()` | Lists the plugins that are present without loading them (file names only), so start-up never pays for plugins. |
| `pluginAvailable` | easypdf | `bool pluginAvailable(const std::string& id)` | （同上） |
| `PluginPackage` | easypdf | `struct PluginPackage { archive, into, adds }` | How to add a missing plugin: unpack `archive` (its download's file name) into `into` (the program folder); that adds the folder `adds`, e.g. "plugins/ocr". |
| `pluginPackage` | easypdf | `PluginPackage pluginPackage(const std::string& id)` | （同上） |
| `loadPlugin` | easypdf | `const EpPlugin* loadPlugin(const std::string& id, std::string* error = nullptr)` | Loads plugin `id` once and returns its descriptor, or nullptr (error set; for a missing plugin it says how to add it). The library stays loaded until process exit; a library that turns out not to be a usable plugin is unloaded again. |
| `pluginHost` | easypdf | `EpHost* pluginHost(const std::string& id)` | Host block handed to the plugin (log/progress may be set by the caller before use; they are read on every call). |
| `executableDir` | easypdf | `std::string executableDir()` | Path of the running executable's folder (UTF-8). |

## src/core/easypdf/pluginstore.h

> EasyPdf Editor - getting optional plugins from the project's GitHub release: the list of packages, download, SHA-256 check, and adding / replacing / removing a plugin folder. Nothing here runs at start-up except applyPendingPluginChanges(), which is one folder check. Unpacking an archive is the app's job (zip or tar.xz); it unpacks into stagingDir(id).

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `Archive` | easypdf::store | `struct Archive { plugin, file, size, sha256 }` | One downloadable archive of a plugin (the XFA plugin has two: the plugin and its engine). |
| `url` | easypdf::store | `std::string url(const std::string& file)` | "<base>/<file>" where base is $EASYPDF_PLUGIN_URL or this version's GitHub release. |
| `version` | easypdf::store | `const char* version()` | this build's version, e.g. "0.7.4" |
| `manifestName` | easypdf::store | `std::string manifestName()` | Name of the list in the release: EasyPdfEditor-<version>-plugins-<platform>.txt |
| `parseManifest` | easypdf::store | `bool parseManifest(const std::string& text, std::vector<Archive>* out, std::string* error)` | Lines "plugin file size sha256" (blank lines and # comments skipped); false on a bad line. |
| `Progress` | easypdf::store | `using Progress = std::function<bool(uint64_t done, uint64_t total)>` | Downloads `url` to `path` (https, or http only to 127.0.0.1 for tests). progress(done, total) returns false to cancel; total is 0 when the server does not say. Windows: WinHTTP (loaded on first use); elsewhere the system curl. |
| `download` | easypdf::store | `bool download(const std::string& url, const std::string& path, const Progress& progress, std::string* error)` |  |
| `fileSha256` | easypdf::store | `bool fileSha256(const std::string& path, std::string* hex)` |  |
| `installDir` | easypdf::store | `std::string installDir()` | The plugins folder new plugins go to: the first EASYPDF_PLUGIN_PATH folder when set, else program>/plugins when it can be written, otherwise userPluginDir(). "" when none can be made. |
| `stagingDir` | easypdf::store | `std::string stagingDir(const std::string& id)` | Where the app unpacks a plugin before commit(): <installDir>/.easypdf-pending/<id> (made empty). |
| `commit` | easypdf::store | `bool commit(const std::string& id, const std::string& record, bool* later, std::string* error)` | Puts the unpacked plugin in place (writes `record`, the archives' hashes, beside it). When the plugin is loaded on Windows its files cannot be replaced: the change then waits for the next start and *later is set. |
| `remove` | easypdf::store | `bool remove(const std::string& id, bool* later, std::string* error)` | Removes the plugin's folder from installDir() (or, when loaded on Windows, at the next start). |
| `applyPendingPluginChanges` | easypdf::store | `void applyPendingPluginChanges()` | Finishes changes that waited for a restart. Called before anything loads a plugin. |
| `installedRecord` | easypdf::store | `std::string installedRecord(const std::string& id)` | What commit() recorded ("" for a plugin unpacked by hand), and the folder's size in bytes. |
| `installedSize` | easypdf::store | `uint64_t installedSize(const std::string& id)` | （同上） |
| `pendingRestart` | easypdf::store | `bool pendingRestart(const std::string& id)` |  |

## src/core/easypdf/sealauth.h

> EasyPdf Editor - protected seals (use authorisation, 0.7). A protected seal is a stamp template that only the people it names can use, each use needing 1. the private key of one of the authorised certificates (TPM, smart card / USB key, .pfx): the seal's content key is encrypted to each of them, so without a key the seal cannot even be decrypted (the operating system asks for the key's PIN / Windows Hello); 2. a TOTP code (RFC 6238; 6 or 8 digits, 30 s, SHA-1, so Google / Microsoft Authenticator and Authy work) from the custodian's phone, or one of 8 one-time recovery codes; and every use is stamped and signed with that same certificate and logged. The file is signed by its administrator; it is used only when the administrator's certificate is trusted on this computer (<dir>/admins/<SHA-256>.cer, added when the administrator creates a seal here or imports one with a fingerprint check). What the cryptography enforces and what is only checked by this program: see the top of src/core/sealauth.cpp. File format: src/core/stampvault.cpp.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `OtpHash` | easypdf | `enum class OtpHash : uint8_t { Sha1, Sha256 }` | ------------------------------------------------------------------ one-time codes |
| `hotpCode` | easypdf | `std::string hotpCode(const std::vector<uint8_t>& key, uint64_t counter, int digits, OtpHash h = OtpHash::Sha1)` | RFC 4226 HOTP / RFC 6238 TOTP (period 30 s). Codes are zero-padded decimal strings. |
| `totpCode` | easypdf | `std::string totpCode(const std::vector<uint8_t>& key, int64_t unixTime, int digits, OtpHash h = OtpHash::Sha1)` | （同上） |
| `base32Encode` | easypdf | `std::string base32Encode(const std::vector<uint8_t>& data)` | RFC 4648 Base32 (no padding); decoding ignores case, spaces, '-' and '='. |
| `base32Decode` | easypdf | `bool base32Decode(const std::string& text, std::vector<uint8_t>* out)` | （同上） |
| `otpauthUri` | easypdf | `std::string otpauthUri(const std::string& sealName, const std::vector<uint8_t>& secret, int digits)` | otpauth://totp/EasyPdf%20Seal:<name>?secret=...&issuer=EasyPdf&digits=6&period=30 |
| `SealCert` | easypdf | `struct SealCert { der, subject, thumbprint }` | ------------------------------------------------------------------ certificates |
| `certThumbprint` | easypdf | `std::string certThumbprint(const std::vector<uint8_t>& der)` | （同上） |
| `certSubject` | easypdf | `std::string certSubject(const std::vector<uint8_t>& der)` | The subject of a DER certificate as "CN=..., O=..." (most specific first); "" if unreadable. |
| `fingerprintText` | easypdf | `std::string fingerprintText(const std::string& thumbprint)` | "AB12 CD34 ..." (upper case, groups of 4) for showing a thumbprint to compare by phone. |
| `loadSealCert` | easypdf | `bool loadSealCert(const std::string& path, const std::string& password, SealCert* out, std::string* error = nullptr)` | A certificate from a file: .cer/.crt/.der (DER or PEM) directly; .pfx/.p12 (with its password) through the sign plugin. |
| `sealCertOfKey` | easypdf | `bool sealCertOfKey(const std::string& certId, const std::string& pfxPath, const std::string& password, SealCert* out, std::string* error = nullptr)` | The certificate of a key the sign plugin lists (certId), or of a .pfx (certId empty). |
| `SealStatus` | easypdf | `enum class SealStatus : uint8_t { Ok, NotFound, Damaged, Unsupported, NoPlugin, Unsigned, BadSignature, AdminNotTrusted, NotYetValid, Expired, ClockBack, LockedOut, StateDamaged, NotAuthorized, KeyFailed, WrongCode, CodeUsed, WriteFailed }` | ------------------------------------------------------------------ status |
| `sealStatusText` | easypdf | `const char* sealStatusText(SealStatus s)` | short English message (CLI, logs) |
| `SealSecrets` | easypdf | `struct SealSecrets { totp, recovery }` | ------------------------------------------------------------------ creating shown once at creation, then only the hashes of the recovery codes are kept |
| `~SealSecrets` | SealSecrets | `~SealSecrets()` | [析构] |
| `newSealSecrets` | easypdf | `bool newSealSecrets(SealSecrets* out)` | （同上） |
| `NewSeal` | easypdf | `struct NewSeal { name, look, notBefore, notAfter, digits, everyMinutes, authorized, adminCertId, adminPfx, adminPassword }` |  |
| `checkSetupCode` | easypdf | `bool checkSetupCode(const SealSecrets& s, int digits, const std::string& code, int64_t now, int64_t* step)` | Checks a code during set-up (the phone was scanned): *step = its time step. |
| `createProtectedSeal` | easypdf | `SealStatus createProtectedSeal(const std::string& dir, const NewSeal& s, const SealSecrets& secrets, int64_t usedStep, int64_t now, std::string* id, std::string* error = nullptr)` | Encrypts to the authorised certificates, signs with the administrator's key (the OS may ask for its PIN), writes <dir>/<name>.stamp, trusts the administrator here, and records `usedStep` (the set-up code) as used. *id: the seal id (32 hex digits). |
| `SealInfo` | easypdf | `struct SealInfo { id, name, notBefore, notAfter, digits, everyMinutes, authorized, admin, adminTrusted, signatureValid }` | ------------------------------------------------------------------ reading |
| `readSealInfo` | easypdf | `SealStatus readSealInfo(const std::string& file, const std::string& adminsDir, bool verify, SealInfo* out, std::string* error = nullptr)` | The clear part of a seal file (no key needed). verify: also check the administrator signature (needs the plugin); without verify, the result is for display only. |
| `sealAdminsDir` | easypdf | `std::string sealAdminsDir(const std::string& dir)` | dir>/admins |
| `sealFile` | easypdf | `std::string sealFile(const std::string& dir, const std::string& name)` | dir>/<name>.stamp, the seal's file as the template list names it |
| `sealNameOfId` | easypdf | `std::string sealNameOfId(const std::string& dir, const std::string& id)` | The name of the protected seal in `dir` with this id; "" if none. |
| `trustSealAdmin` | easypdf | `bool trustSealAdmin(const std::string& dir, const SealCert& admin, std::string* error = nullptr)` | Trusts an administrator certificate on this computer (after the user compared its fingerprint). |
| `openProtectedSeal` | easypdf | `SealStatus openProtectedSeal(const std::string& dir, const std::string& name, const std::string& certId, const std::string& pfxPath, const std::string& password, int64_t now, SealSession* out, std::string* error = nullptr)` | Checks the administrator signature and trust, the validity (against the later of `now` and the latest use seen here), the clock and the lock-out, then decrypts with the key (certId, or a .pfx with its password; the OS may ask for the PIN). Every use decrypts again: nothing is remembered between uses. |
| `confirmSealUse` | easypdf | `SealStatus confirmSealUse(const std::string& dir, SealSession& s, const std::string& code, int64_t now, std::string* auth, std::string* error = nullptr)` | Accepts a TOTP code (±1 step, newer than any accepted before) or an unused recovery code; empty `code` only when !needsCode(). 5 wrong codes lock the seal for 5 minutes. *auth: "totp", "totp-recent" (within everyMinutes) or "recovery". |
| `SealSession` | easypdf | `class SealSession` | An opened protected seal. Its secrets stay in memory only while it lives (wiped after). |
| `SealSession` | SealSession | `SealSession() = default` | [构造] |
| `~SealSession` | SealSession | `~SealSession()` | [析构] |
| `info` | SealSession | `const SealInfo& info() const` |  |
| `look` | SealSession | `const AnnotProps& look() const` | templateId = the seal id |
| `authorized` | SealSession | `const std::string& authorized() const` | subject of the key used |
| `needsCode` | SealSession | `bool needsCode() const` | false within everyMinutes of the last code |
| `lockedUntil` | SealSession | `int64_t lockedUntil() const` | also set when open/confirm say LockedOut |
| `confirmed` | SealSession | `bool confirmed() const` |  |
| `authorizedKeys` | easypdf | `std::vector<std::string> authorizedKeys(const SealInfo& info, std::string* error = nullptr)` | The keys the sign plugin lists that may open this seal (certIds), for choosing one. |

## src/core/easypdf/seallog.h

> EasyPdf Editor - local seal usage log (who used which stamp, when, on which file). One UTF-8 line per use, appended to <settings folder>/stamps/usage.log by the app (the CLI only with --log). Lines are never changed or removed by the program. Each line ends with an HMAC-SHA256 chained over the previous line ("m1:"), keyed by this computer and account (the key sits beside the log: <folder>/.key on Linux/macOS, DPAPI-protected <folder>/.logkey on Windows), so an edited, removed or reordered line is found, and the chain cannot be rebuilt on another computer or account. Older "h1:" lines (plain SHA-256) are still read before the first keyed line, and count as unchanged only when that keyed line checks (on a computer with a key; else anyone could rewrite the whole log as "h1:" lines). Cutting lines off the end is not detected; the signed /EasyPdfSeal record in the PDF itself is the proof that counts.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `SealLogEntry` | easypdf | `struct SealLogEntry { time, file, page, templateId, text, cert, user, result, auth }` |  |
| `appendSealLog` | easypdf | `bool appendSealLog(const std::string& path, SealLogEntry e, std::string* error = nullptr)` | Appends one line. Creates the file, not its folder. |
| `readSealLog` | easypdf | `bool readSealLog(const std::string& path, std::vector<SealLogEntry>* out, int* firstBad, std::string* error = nullptr)` | Reads every line (oldest first) and checks the chain: *firstBad = index of the first entry whose line was changed, or that follows a removed or reordered line; -1 when all check. A missing file is an empty log. |
| `osUserName` | easypdf | `std::string osUserName()` | the signed-in user's name ("" if unknown) |
| `hostName` | easypdf | `std::string hostName()` | this computer's name ("" if unknown) |

## src/core/easypdf/signature.h

> EasyPdf Editor - PDF digital signatures (read, verify, sign). Reading needs only qpdf. Signing and verifying need the optional "sign" plugin (plugins/sign: Windows CryptoAPI, or Mbed TLS on Linux/macOS), loaded on first use. A new signature is written as an incremental update appended to the original bytes, so signatures that are already in the file stay valid.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `signPluginAvailable` | easypdf | `bool signPluginAvailable()` | True when the "sign" plugin is present (does not load it). |
| `SigningCert` | easypdf | `struct SigningCert { id, subject, issuer, notBefore, notAfter, hasPrivateKey, onHardware }` |  |
| `listSigningCerts` | easypdf | `bool listSigningCerts(std::vector<SigningCert>* out, std::string* error = nullptr)` | Certificates the plugin can sign with (Windows certificate store "MY", PKCS#11 tokens). |
| `commonName` | easypdf | `std::string commonName(const std::string& subject)` | Common name of a subject string ("CN=Alice 123, O=Example" -> "Alice 123"); the whole string when it has no CN. |
| `SignOptions` | easypdf | `struct SignOptions { certId, pfxPath, password, reason, location, contactInfo, name, fieldName, visible, page, rect, imagePath, fontFile, appearanceLines, dateLabel, reasonLabel, locationLabel, reserve, sealAnnot, sealTemplate, sealText, sealUser, sealHost, sealId, … }` |  |
| `signPdf` | easypdf | `bool signPdf(const std::vector<uint8_t>& in, const SignOptions& opt, std::vector<uint8_t>* out, std::string* error = nullptr)` | Signs `in` (the bytes of a saved, unencrypted PDF) and appends the signature as an incremental update. *out = in + update. |
| `SignatureStatus` | easypdf | `enum class SignatureStatus { NotChecked, Valid, Invalid, UnknownSigner, ModifiedAfterSigning, CannotCheck }` |  |
| `signatureStatusName` | easypdf | `const char* signatureStatusName(SignatureStatus s)` | "valid", "invalid", ... |
| `LaterChanges` | easypdf | `enum class LaterChanges { None, Signatures, Other }` | Every object that a later incremental update adds or changes is examined. Accepted ("Signatures"): the same catalog object and /Encrypt in the trailer (/Info and /ID may change, as tools update dates and the file identifier); new signature value dictionaries; new signature widgets/fields whose OWN /FT is /Sig (a widget kid only under a new top-level signature field), in the form's /Fields, without actions, holding a new signature value if they have an appearance, with their /AP streams and the new fonts, images and XObjects these use; an empty signature field of the signed revision gaining /V, /AP, /AS; the AcroForm gaining /Fields entries, /SigFlags, /DR entries or a /DA it lacked; page /Annots gaining such widgets; /DSS (and VRI) data, /Perms, /Extensions, /Metadata and /Info; cross- reference and object streams. Anything else, a removed object, or a reference in the signed revision to an object number only defined later, is "Other". New objects that nothing reachable from the trailer refers to (e.g. a replaced appearance left behind) are ignored. |
| `SignatureInfo` | easypdf | `struct SignatureInfo { fieldName, page, rect, visible, name, time, reason, location, contactInfo, filter, subFilter, type, byteRange, byteRangeValid, coversRevision, coversWholeFile, signedLength, revision, revisions, laterChanges, changes, contents, status, signatureValid, … }` |  |
| `readSignatures` | easypdf | `std::vector<SignatureInfo> readSignatures(const std::vector<uint8_t>& pdf, std::string* error = nullptr)` | Lists the signature fields that hold a signature, in the order of the form's field tree. |
| `verifySignatures` | easypdf | `bool verifySignatures(const std::vector<uint8_t>& pdf, std::vector<SignatureInfo>* sigs, std::string* error = nullptr)` | readSignatures + cryptographic check through the plugin; fills status and details. Returns false (error set) when the plugin is missing; sigs are still listed then. |
| `SealKeyFunction` | easypdf | `enum SealKeyFunction : unsigned { kSealCertDer, kSealEncryptTo, kSealDecrypt, kSealVerifyWith, kSealCreateKey }` | ------------------------------------------------------------ 0.7 key functions (protected seals) Thin wrappers over the sign plugin's EpSignApi key functions (src/plugin/easypdf_plugin.h, ABI 2). Each returns false with *error set when the plugin is missing, is older (the function is NULL) or the call fails. Key: certId from listSigningCerts, or empty with pfxPath+password. |
| `sealKeyFunctions` | easypdf | `unsigned sealKeyFunctions()` | Bits of the functions the plugin has (loads it; 0 without the plugin). |
| `sealCertDer` | easypdf | `bool sealCertDer(const std::string& certId, const std::string& pfxPath, const std::string& password, std::vector<uint8_t>* der, std::string* error = nullptr)` | （同上） |
| `sealEncryptTo` | easypdf | `bool sealEncryptTo(const std::vector<uint8_t>& certDer, const std::vector<uint8_t>& in, std::vector<uint8_t>* out, std::string* error = nullptr)` | （同上） |
| `sealDecrypt` | easypdf | `bool sealDecrypt(const std::string& certId, const std::string& pfxPath, const std::string& password, const std::vector<uint8_t>& in, std::vector<uint8_t>* out, std::string* error = nullptr)` | The OS may ask for the key's PIN / Windows Hello here. *out is wiped by the caller. |
| `sealSign` | easypdf | `bool sealSign(const std::string& certId, const std::string& pfxPath, const std::string& password, const std::vector<uint8_t>& data, std::vector<uint8_t>* cms, std::string* error = nullptr)` | Detached CMS over `data` with the plugin's sign() (SHA-256). |
| `sealVerifyWith` | easypdf | `bool sealVerifyWith(const std::vector<uint8_t>& cms, const std::vector<uint8_t>& data, const std::vector<uint8_t>& certDer, std::string* error = nullptr)` | True when `cms` is a valid signature over `data` by exactly the certificate `certDer`. |
| `sealCreateKey` | easypdf | `bool sealCreateKey(const std::string& commonName, int where, std::string* certId, bool* onTpm, std::string* error = nullptr)` | New non-exportable key + self-signed certificate "CN=<commonName>" (where: 0 TPM if present, 1 TPM only, 2 software). *certId as listSigningCerts gives it. |
| `setSignApiForTests` | easypdf | `void setSignApiForTests(const void* api)` | Tests only: use this EpSignApi instead of the plugin (nullptr: the plugin again). |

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
| `detectHeadings` | easypdf | `std::vector<OutlineItem> detectHeadings(Document& doc, int maxLevels = 3, float ratio = 1.2f, const std::function<bool(int, int)>& progress = {})` | Find heading lines (larger font than the body text) and nest them by size. progress(done, total) is called after each page; returning false stops the scan (empty result). Safe to run on a worker thread: each page is read under engineMutex(). |
| `HeadingScan` | easypdf | `struct HeadingScan { lines, hist, chars }` | The same in parts (0.7.7): pages [first, end) are scanned into a HeadingScan, parts of consecutive ranges are appended in page order (each part can come from another process that opened the same file), and finishHeadings() turns the whole into bookmarks. detectHeadings() is scanHeadings(0, pageCount) + finishHeadings(). |
| `Line` | HeadingScan | `struct Line { page, text, size, top, baseline }` | a line that may be a heading: short, with a letter, not too small |
| `scanHeadings` | easypdf | `bool scanHeadings(Document& doc, int first, int end, float ratio, HeadingScan* out, const std::function<bool(int, int)>& progress = {})` | progress(done, end - first); false stops it (returns false). |
| `appendHeadingScan` | easypdf | `void appendHeadingScan(HeadingScan* into, HeadingScan&& later)` | （同上） |
| `finishHeadings` | easypdf | `std::vector<OutlineItem> finishHeadings(const HeadingScan& scan, int maxLevels = 3, float ratio = 1.2f)` | （同上） |
| `encodeHeadingScan` | easypdf | `std::string encodeHeadingScan(const HeadingScan& scan)` | （同上） |
| `decodeHeadingScan` | easypdf | `bool decodeHeadingScan(const std::string& bytes, HeadingScan* out)` | （同上） |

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

### Invisible text layer (OCR)

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `TextLayerWord` | easypdf | `struct TextLayerWord { origin, end, top, text, spaceAfter }` | One word of a text layer: its text and where it sits on the page. The word box is given by its baseline start, baseline end and top-left corner (page space), so rotated pages and tilted lines work too. |
| `TextLayerPage` | easypdf | `struct TextLayerPage { page, words }` |  |
| `addTextLayer` | easypdf | `bool addTextLayer(const Bytes& in, const std::string& password, const std::vector<TextLayerPage>& pages, Bytes* out, std::string* error = nullptr)` | Adds the words as invisible text (render mode 3) so the pages become searchable and the text selectable / copyable. Uses one tiny glyph-less CID font (Type0, Identity-H, ToUnicode) for every script, as Tesseract's PDF renderer does, so no CJK font is embedded. Each word is stretched (Tz) to its box. Existing content is wrapped in q/Q first. |

### Helper

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `Transform` | easypdf | `using Transform = std::function<bool(const Bytes& in, const std::string& password, Bytes* out, std::string* error)>` | Serialise `doc`, run `fn`, and open the result. Returns nullptr (and sets error) on failure. |
| `applyTransform` | easypdf | `std::unique_ptr<Document> applyTransform(Document& doc, const Transform& fn, std::string* error = nullptr)` | （同上） |

## src/core/easypdf/xfa.h

> EasyPdf Editor - XFA forms without an XFA engine (no V8). PDFium is built without XFA, so it shows AcroForm fields only. These functions read and write the XFA form data (the "datasets" packet) with qpdf, keep it in step with the AcroForm fields of static XFA forms, and call the optional "xfa" plugin (an XFA-capable PDFium in a helper process) to turn a dynamic form into a static PDF.

### 未分节

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `Bytes` | easypdf | `using Bytes = std::vector<uint8_t>` |  |
| `XfaKind` | easypdf | `enum class XfaKind { None, Static, Dynamic }` |  |
| `XfaInfo` | easypdf | `struct XfaInfo { kind, needsRendering, acroFields, packets, datasetsSize }` |  |
| `xfaKind` | easypdf | `XfaKind xfaKind(Document& doc)` | Cheap check on an open document (PDFium's FPDF_GetFormType; no parsing of XFA). |
| `xfaInfo` | easypdf | `bool xfaInfo(const Bytes& in, const std::string& password, XfaInfo* info, std::string* error = nullptr)` | Full report (qpdf). Returns false only when the file cannot be read. |
| `exportXfaData` | easypdf | `bool exportXfaData(const Bytes& in, const std::string& password, std::string* xml, std::string* error = nullptr)` | The datasets packet (<xfa:datasets>...</xfa:datasets>), i.e. the form data, as XML. |
| `XfaImportReport` | easypdf | `struct XfaImportReport { fieldsSet, fieldsMissing }` |  |
| `importXfaData` | easypdf | `bool importXfaData(const Bytes& in, const std::string& password, const std::string& xml, Bytes* out, XfaImportReport* report = nullptr, std::string* error = nullptr)` | Replaces the form data. `xml` is a datasets packet as exported, or a bare data document (<form1>...</form1>), which is wrapped into <xfa:datasets><xfa:data>. AcroForm fields that map to a data value (normal XFA binding by name; see docs/PLUGINS.md) are filled too, so viewers without XFA show the same values. |
| `syncXfaData` | easypdf | `bool syncXfaData(const Bytes& in, const std::string& password, Bytes* out, int* written = nullptr, std::string* error = nullptr)` | Writes the AcroForm field values into the datasets packet (static XFA forms), so Adobe Reader, which shows the XFA data, agrees with the values filled in here. Returns false on error; *written = number of data values written. |
| `removeXfa` | easypdf | `bool removeXfa(const Bytes& in, const std::string& password, Bytes* out, std::string* error = nullptr)` | Removes the XFA part (and NeedsRendering), leaving a plain AcroForm document that every viewer shows the same way. For static forms only; a dynamic form has no AcroForm to keep. |
| `xfaDataPath` | easypdf | `std::vector<std::string> xfaDataPath(const std::string& fieldName)` | XFA field name -> data path of the normal binding: "form1[0].#subform[0].Name[1]" -> {"form1#0", "Name#1"} (unnamed "#..." levels dropped, index kept after '#'). |

### optional "xfa" plugin (XFA-capable PDFium in a helper process)

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `xfaPluginAvailable` | easypdf | `bool xfaPluginAvailable()` |  |
| `xfaEngineInstalled` | easypdf | `bool xfaEngineInstalled()` | True when the plugin is present AND its XFA engine (PDFium V8 build, fetched separately by scripts/fetch-pdfium-xfa.*) sits next to the helper, or EASYPDF_XFA_PDFIUM names one. File checks only: nothing is loaded. |
| `xfaFlatten` | easypdf | `bool xfaFlatten(const std::string& inPath, const std::string& password, const std::string& outPath, int dpi, std::string* error = nullptr, const std::function<bool(int, int)>& progress = nullptr)` | Draws every page of an XFA form, with its current data, into a new PDF (one image per page at `dpi`). progress(done, total) returns false to cancel. |

## src/app/appicon.h

> Application icon from the Qt resource added by cmake/AppIcon.cmake (easypdf_add_app_icon): :/appicon/easypdf-<N>.png for N = 16..256. Returns an empty QIcon when the resource is not linked in.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `easypdfAppIcon` | (全局) | `inline QIcon easypdfAppIcon()` |  |

## src/app/autosave.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `DiskState` | (全局) | `struct DiskState { size, time }` | Size and time of a file on disk: tells whether another program changed it. size -1 = none. |
| `of` | DiskState | `static DiskState of(const QString& path)` |  |
| `operator==` | DiskState | `bool operator==(const DiskState& o) const` |  |
| `RecoveryCopy` | (全局) | `struct RecoveryCopy { file, path, name, disk, addedOnly, time }` | Recovery copies of changed documents (0.7.9): what auto-save keeps so that a crash or a power cut does not lose the changes. They live in the user's local data folder, one file each, and go away when the document is saved or closed: only a crash leaves one behind. File: "EPRC1\n", one line of JSON (RecoveryCopy), then the document's bytes. |
| `RecoveryStore` | (全局) | `class RecoveryStore` |  |
| `RecoveryStore` | RecoveryStore | `RecoveryStore()` | [构造] |
| `~RecoveryStore` | RecoveryStore | `~RecoveryStore()` | [析构] waits for the writer |
| `dir` | RecoveryStore | `static QString dir()` |  |
| `write` | RecoveryStore | `void write(RecoveryCopy* c, std::vector<uint8_t>&& data)` | Writes the copy in the background; an empty c.file gets a new name. Not while busy(). |
| `busy` | RecoveryStore | `bool busy() const` |  |
| `takeFailure` | RecoveryStore | `bool takeFailure()` | the last write failed (told once) |
| `remove` | RecoveryStore | `void remove(QString* file)` | deletes the copy (if any) and clears the name |
| `leftovers` | RecoveryStore | `QList<RecoveryCopy> leftovers()` | Copies left by a run that ended without closing its documents. |
| `adopt` | RecoveryStore | `bool adopt(RecoveryCopy* c)` | a left-over copy becomes this run's |
| `read` | RecoveryStore | `static std::vector<uint8_t> read(const RecoveryCopy& c)` | The document's bytes, joined with its file for `addedOnly`. Empty: cannot be read. |

## src/app/convertdialogs.h

> EasyPdf Editor - dialogs for the "office" (Office <-> PDF) and "xfa" plugins. Free functions, so the main window only adds menu actions that call them. Everything runs on the GUI thread (PDFium is not thread-safe); a progress dialog keeps the window alive.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `convertToPdfDialog` | (全局) | `QString convertToPdfDialog(QWidget* parent)` | Asks for an Office / WPS / OpenDocument file and a PDF name, converts it with the Office, WPS or LibreOffice already on this machine, and returns the PDF's path ("" when cancelled or failed; errors are shown). Offers to pick a portable LibreOffice folder when none is found. |
| `exportOfficeDialog` | (全局) | `void exportOfficeDialog(QWidget* parent, const QString& pdfPath)` | Exports the PDF file at pdfPath (as saved on disk) to DOCX, XLSX, PPTX, RTF, HTML or TXT. |
| `xfaNotice` | (全局) | `QString xfaNotice(const easypdf::Document& doc)` | One line for an info bar when doc is an XFA form, "" otherwise (cheap: no XFA parsing). |
| `xfaExportDataDialog` | (全局) | `void xfaExportDataDialog(QWidget* parent, const QString& pdfPath, const QString& password = {})` | Saves the XFA form data (datasets XML) of the PDF at pdfPath. |
| `xfaImportDataDialog` | (全局) | `QString xfaImportDataDialog(QWidget* parent, const QString& pdfPath, const QString& password = {})` | Loads XFA form data from an XML file into a copy of the PDF; returns the copy's path, or "". |
| `xfaLayoutDialog` | (全局) | `QString xfaLayoutDialog(QWidget* parent, const QString& pdfPath, const QString& password = {})` | Lays a dynamic XFA form out with the "xfa" plugin into a static PDF (page images) chosen by the user; returns its path, or "". Explains how to add the plugin when it is missing. |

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
| `pluginMissingText` | (全局) | `QString pluginMissingText(const QString& what, const char* id)` | For a missing plugin `id`: `what` (e.g. "The OCR plugin is not installed.") followed by how to add it (unpack its archive into the program folder), in the UI language. |

## src/app/doctabs.h

> Document tabs drawn like a browser's tab strip: tabs with rounded top corners on a darker strip, the current tab in the toolbar's colour and joined to it, thin separators between the other tabs, a page icon, the elided title and a close button that turns red under the mouse. Tabs shrink towards a minimum width as more open, then the strip scrolls.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `DocTabBar` | (全局) | `class DocTabBar : public QTabBar { kTop, kHeight, kMinWidth, kMaxWidth }` |  |
| `DocTabBar` | DocTabBar | `explicit DocTabBar(QWidget* parent = nullptr)` | [构造] |
| `attachTo` | DocTabBar | `void attachTo(QToolBar* strip)` | Puts the bar into `strip` (a toolbar row above the main toolbar, object name "tabStrip" for the theme's zero padding). The row shows only while two or more documents are open. |
| `makeCloseButton` | DocTabBar | `static QAbstractButton* makeCloseButton()` | A close button for a new tab (the caller connects clicked()). |
| `hoveredTab` | DocTabBar | `int hoveredTab() const` | -1 = none |
| `closeButtonHovered` | DocTabBar | `bool closeButtonHovered(int index) const` | the mouse is over that tab's close button |
| `tabSizeHint` | DocTabBar | `QSize tabSizeHint(int index) const override` | [受保护] |
| `minimumTabSizeHint` | DocTabBar | `QSize minimumTabSizeHint(int index) const override` | [受保护] |
| `tabInserted` | DocTabBar | `void tabInserted(int index) override` | [受保护] |
| `tabRemoved` | DocTabBar | `void tabRemoved(int index) override` | [受保护] |
| `event` | DocTabBar | `bool event(QEvent* e) override` | [受保护] |
| `paintEvent` | DocTabBar | `void paintEvent(QPaintEvent* e) override` | [受保护] |
| `mouseReleaseEvent` | DocTabBar | `void mouseReleaseEvent(QMouseEvent* e) override` | [受保护] a middle click closes a tab |

## src/app/engineguard.h

> EasyPdf Editor - the GUI side of the PDFium lock (easypdf::engineMutex). While a worker thread reads a document (engineJobs() > 0), every event the GUI handles runs under the lock, so painting, timers and clicks never call PDFium at the same time as the worker.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `EasyApplication` | (全局) | `class EasyApplication : public QApplication` |  |
| `notify` | EasyApplication | `bool notify(QObject* o, QEvent* e) override` |  |

## src/app/icons.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `makeIcon` | (全局) | `QIcon makeIcon(const QString& name)` | Follows the global scheme set with setIconDarkMode() at paint time, so existing icons switch automatically when the scheme changes (widgets just repaint). |
| `makeIcon` | (全局) | `QIcon makeIcon(const QString& name, bool dark)` | Always paints for the given scheme (dark = light strokes for dark backgrounds). |
| `makeIcon` | (全局) | `QIcon makeIcon(const QString& name, QRgb tint)` | One colour for the whole glyph (the tools pane's coloured line icons); follows the scheme like makeIcon(name), drawn a little lighter on dark backgrounds. |
| `setIconDarkMode` | (全局) | `void setIconDarkMode(bool dark)` | theme::apply() calls this |
| `iconDarkMode` | (全局) | `bool iconDarkMode()` |  |
| `iconNames` | (全局) | `QStringList iconNames()` | Every icon name makeIcon() knows (handy for tests / icon sheets). |

## src/app/instance.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `forwardOrListen` | instance | `bool forwardOrListen(const QStringList& files, const QString& key = QStringLiteral("EasyPdfEditor"))` | Call once, after QApplication exists. With `files` (absolute paths): true when a running instance took them, so this process should quit. Otherwise this process listens for later launches (unless another instance already does) and the result is false. A few system calls: nothing measurable at start-up. `key` names the channel (tests use their own). |
| `stopListening` | instance | `void stopListening()` | Stops taking files from later launches (the event loop has ended): from now on a new launch opens its files itself, even if this process still takes a while to exit. |
| `setReceiver` | instance | `void setReceiver(std::function<void(const QStringList&)> open)` | Receives the files handed over by later launches (queued, on the GUI thread). Files that arrived before this call are delivered now. |

## src/app/mainwindow.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `DocumentTab` | (全局) | `struct DocumentTab { doc, history, path, dirty, view, search, findText, title, disk, recovery, edits, kept, keptTyping, told }` | One open PDF: everything that differs between tabs. The sidebar, toolbar and find field are shared by the window and follow the current tab. |
| `~DocumentTab` | DocumentTab | `~DocumentTab()` | [析构] The view holds a raw pointer to doc: it goes first. Closing the document's pages can still report form repaints (a focused field), which must not reach the deleted view. |
| `name` | DocumentTab | `QString name() const` | file name, or "Untitled" |
| `MainWindow` | (全局) | `class MainWindow : public QMainWindow` |  |
| `MainWindow` | MainWindow | `explicit MainWindow(QWidget* parent = nullptr)` | [构造] |
| `~MainWindow` | MainWindow | `~MainWindow() override` | [析构] |
| `openFile` | MainWindow | `bool openFile(const QString& path)` | Opens `path` in a new tab, or shows its tab when it is already open. |
| `openFiles` | MainWindow | `void openFiles(const QStringList& paths)` | one tab each; waits while a dialog is open |
| `offerRecovery` | MainWindow | `void offerRecovery()` | at start: asks about copies a crashed run left behind (autosave.cpp) |
| `currentTab` | MainWindow | `DocumentTab* currentTab() const` | Tabs. Every action works on the current tab; plugin dialogs take *currentDoc(). |
| `currentDoc` | MainWindow | `easypdf::Document* currentDoc() const` |  |
| `tabCount` | MainWindow | `int tabCount() const` |  |
| `currentIndex` | MainWindow | `int currentIndex() const` |  |
| `tabAt` | MainWindow | `DocumentTab* tabAt(int index) const` |  |
| `setCurrentIndex` | MainWindow | `void setCurrentIndex(int index)` |  |
| `closeTab` | MainWindow | `bool closeTab(int index)` | asks to save a modified document; false = cancelled |
| `contextMenu` | MainWindow | `QMenu* contextMenu(const QPoint& pos)` | The document area's context menu for `pos` (current view, viewport coordinates), by what is there: selected text, an annotation, a link, an image (any object with Edit Object), a page, or the gray area. Page actions in it (rotate, delete, ...) work on that page while the menu lives. The caller owns the menu (tests inspect and trigger it without exec). |
| `closeEvent` | MainWindow | `void closeEvent(QCloseEvent*) override` | [受保护] |
| `dragEnterEvent` | MainWindow | `void dragEnterEvent(QDragEnterEvent*) override` | [受保护] |
| `dropEvent` | MainWindow | `void dropEvent(QDropEvent*) override` | [受保护] |

## src/app/ocrdialogs.h

> OCR dialogs (Document > OCR). Free functions that only need the document, so any window can call them. They load the OCR plugin on first use.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `ocrPluginCheck` | (全局) | `bool ocrPluginCheck(QWidget* parent)` | True when the OCR plugin folder is installed. Otherwise, with a parent, shows a message on how to add it (copy plugins/ocr next to the program). |
| `ocrDialog` | (全局) | `std::unique_ptr<easypdf::Document> ocrDialog(QWidget* parent, easypdf::Document& doc, int currentPage, std::vector<uint8_t>* before = nullptr, QString* summary = nullptr)` | Asks for pages, language, resolution and whether pages with text are redone, then recognises them with a cancellable progress dialog and adds an invisible text layer. Returns the new document, or nullptr when cancelled, failed (a message was shown) or nothing changed. `before` receives the old state as bytes (the undo step) and `summary` a one-line result for the status bar. |
| `ocrTextDialog` | (全局) | `void ocrTextDialog(QWidget* parent, easypdf::Document& doc, int currentPage)` | Same choices, but shows the recognised text in a window (copy / save as .txt). The document is not changed. |

## src/app/pageview.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `TextSearch` | (全局) | `struct TextSearch { hits, index, query }` | Find-bar state. A new query, or the first step after reset() (new document, undo, transform), searches the document again; later steps cycle through the hits. |
| `reset` | TextSearch | `void reset()` |  |
| `step` | TextSearch | `int step(easypdf::Document& doc, const QString& q, bool forward, int fromPage)` | A new search starts at the first hit on or after `fromPage`. Returns the hit index, -1 = none. |
| `SelFrame` | (全局) | `struct SelFrame { kind, box, rot, a, b, locked, moveOnly }` | What the selection handles act on (0.7.1), in page space: an annotation or an image. |
| `Kind` | SelFrame | `enum Kind { Box, Rotatable, Line }` |  |
| `PageView` | (全局) | `class PageView : public QAbstractScrollArea { kMaxLoadedPages }` |  |
| `notePaintAfter` | PageView | `void notePaintAfter(long long startUs)` | Performance log: note how long after `startUs` (perf::nowUs()) the next paint ends. -1: off. |
| `Tool` | PageView | `enum class Tool { Select, Hand, Highlight, Underline, StrikeOut, Squiggly, Ink, Rect, Ellipse, Line, Arrow, Note, Text, TextBox, Stamp, Link, Image, Eraser, Redact, Crop, Measure, EditObject, FormField }` |  |
| `FitMode` | PageView | `enum class FitMode { None, Width, Page }` |  |
| `PageView` | PageView | `explicit PageView(QWidget* parent = nullptr)` | [构造] |
| `setDocument` | PageView | `void setDocument(easypdf::Document* doc, bool keepPosition = false)` | keepPosition: stay where the view is (also across setDocument(nullptr, true), which only detaches the old document). |
| `document` | PageView | `easypdf::Document* document() const` | （同上） |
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
| `selectionPage` | PageView | `int selectionPage() const` |  |
| `clearSelection` | PageView | `void clearSelection()` |  |
| `markupSelection` | PageView | `bool markupSelection(easypdf::AnnotType type, const QColor& c, const QString& comment = {})` | Marks up the selected text (Highlight / Underline / StrikeOut / Squiggly) in colour `c` (invalid: the tool's default colour), with an optional comment; the selection goes. False when nothing is selected. |
| `redactSelection` | PageView | `void redactSelection()` | marks the selected text for redaction (applied later) |
| `hasSelectedAnnotation` | PageView | `bool hasSelectedAnnotation() const` |  |
| `hasSelectedImage` | PageView | `bool hasSelectedImage() const` |  |
| `selectionFrame` | PageView | `const SelFrame& selectionFrame() const` |  |
| `setSelectedAnnotationLocked` | PageView | `bool setSelectedAnnotationLocked(bool locked)` | Locks / unlocks the selected annotation (0.7.1); a locked one can't be moved or deleted. |
| `selectAnnotation` | PageView | `void selectAnnotation(int page, int index)` | index from Document::annotationAt |
| `deleteSelectedAnnotation` | PageView | `void deleteSelectedAnnotation()` |  |
| `editAnnotation` | PageView | `void editAnnotation(int page, int index)` | asks for its comment |
| `addTextBox` | PageView | `bool addTextBox(int page, const easypdf::RectF& r, const QString& text, float fontSize = 12)` | Tool actions (the mouse handlers ask for input, then call these; tests call them directly). |
| `addStamp` | PageView | `bool addStamp(int page, easypdf::PointF center, const QString& text)` |  |
| `addLink` | PageView | `bool addLink(int page, const easypdf::RectF& r, const QString& url)` |  |
| `placeAt` | PageView | `void placeAt(Tool t, int page, const QPoint& a, const QPoint& b, const QColor& c = {})` | Note, Text, TextBox and Stamp tools: asks for the text and places it as a click (a = b) or drag from a to b (viewport points) would. `c` overrides the colour for this one item. |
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
| `editSelectedObjectText` | PageView | `void editSelectedObjectText()` | asks for the new text of the selected text object |
| `lastMeasurement` | PageView | `float lastMeasurement() const` | Measure tool: last measured distance in points; label "12.3 pt 4.3 mm 0.17 in", the ruler unit first (ruler::measureText). |
| `measureLabel` | PageView | `static QString measureLabel(float points)` |  |
| `setNightMode` | PageView | `void setNightMode(bool on)` | Display. |
| `nightMode` | PageView | `bool nightMode() const` | （同上） |
| `setFacingPages` | PageView | `void setFacingPages(bool on)` |  |
| `facingPages` | PageView | `bool facingPages() const` |  |
| `toQImage` | PageView | `static QImage toQImage(const easypdf::Image& img, bool invert = false)` | BGRA page image -> QImage (deep copy); `invert` = night mode (brightness inverted, hue kept). |
| `invertBrightness` | PageView | `static void invertBrightness(QImage* image, const QVector<QRect>& keep = {})` | Night mode, in place; the rects in `keep` (pixels: photos, pictures) keep their colours. |
| `toPageImage` | PageView | `static QImage toPageImage(easypdf::Image&& img, bool invert = false, const QVector<QRect>& keep = {})` | A rendered page or thumbnail (opaque) without a copy: the QImage keeps img's pixels. RGB32, so QPixmap::fromImage takes it as it is (ARGB32 would be converted, pixel by pixel). |
| `isLatin` | PageView | `static bool isLatin(const QString& s)` | True when the built-in Helvetica can show `s` (Latin-1 only); otherwise a CJK font is needed. |
| `toPage` | PageView | `easypdf::PointF toPage(int page, const QPointF& viewportPos)` | Coordinate helpers (viewport <-> PDF page space). |
| `toViewport` | PageView | `QPointF toViewport(int page, easypdf::PointF p)` |  |
| `toViewport` | PageView | `QRectF toViewport(int page, const easypdf::RectF& r)` |  |
| `pageRectInViewport` | PageView | `QRect pageRectInViewport(int page) const` |  |
| `pageAt` | PageView | `int pageAt(const QPoint& viewportPos) const` | -1 = outside the pages |
| `invalidatePage` | PageView | `void invalidatePage(int page)` |  |
| `invalidateAll` | PageView | `void invalidateAll()` |  |
| `cachedPages` | PageView | `int cachedPages() const` | Rendered pages held (at most 24 and 64 MB while shown, more only if that many are on screen; a hidden view keeps only the pages it showed, so tabs in the background cost about one screenful each). |
| `cachedBytes` | PageView | `qint64 cachedBytes() const` | pixels held by those pages |
| `trimLoadedPages` | PageView | `void trimLoadedPages()` |  |
| `reloadIfOverBudget` | PageView | `static bool reloadIfOverBudget(easypdf::Document* doc)` | 0.5: Document::reloadIfOverBudget, then easypdf::releaseFreeMemory() once nothing has been reloaded for a second (at once, the next pages of a scan would fault in fresh memory). |
| `scheduleMemoryRelease` | PageView | `static void scheduleMemoryRelease()` |  |
| `pinnedPages` | PageView | `void pinnedPages(std::vector<int>* keep) const` | Pages this view needs parsed: the visible ones +-2 and those holding its state. |
| `setPeer` | PageView | `void setPeer(PageView* v)` | Split view: the other view on the same document. Trimming keeps its pinned pages too, and form repaints reach both. nullptr = no split. |
| `peer` | PageView | `PageView* peer() const` | （同上） |
| `typingInForm` | PageView | `bool typingInForm() const` | a form field has the focus |
| `setRulerMargins` | PageView | `void setRulerMargins(int px)` | Room for rulers along the top and left (ruler.h); 0 = none. |
| `selectedAnnotPage` | PageView | `int selectedAnnotPage() const` | ---- Annotation selection (0.5, Properties panel). Kept as page + index, so it survives page trimming; each tab's view keeps its own. |
| `selectedAnnotIndex` | PageView | `int selectedAnnotIndex() const` | （同上） |
| `selectedAnnotRect` | PageView | `easypdf::RectF selectedAnnotRect() const` | （同上） |
| `setSelectedAnnotationRect` | PageView | `bool setSelectedAnnotationRect(const easypdf::RectF& r)` | Moves / resizes the selected annotation (drag on it or its corner handles). False when nothing is selected or EasyPdf can't edit it. |
| `newProps` | PageView | `easypdf::AnnotProps newProps(Tool t, const QColor& c = {}) const` | Properties of a new annotation made with tool `t`: the Properties panel's defaults, with the window's colour and line width when `t` is the active tool; `c` overrides the colour. |
| `currentPageChanged` | PageView | `void currentPageChanged(int page)` | [信号] |
| `zoomChanged` | PageView | `void zoomChanged(float zoom)` | [信号] |
| `aboutToModify` | PageView | `void aboutToModify()` | [信号] take an undo snapshot now |
| `modified` | PageView | `void modified(int page)` | [信号] page content changed (-1 = all) |
| `selectionChanged` | PageView | `void selectionChanged()` | [信号] |
| `statusMessage` | PageView | `void statusMessage(const QString& msg)` | [信号] |
| `rectDrawn` | PageView | `void rectDrawn(PageView::Tool tool, int page, easypdf::RectF r)` | [信号] Crop and FormField tools: a rectangle (page space) was dragged; the window decides. |
| `contextMenuRequested` | PageView | `void contextMenuRequested(const QPoint& viewportPos, const QPoint& globalPos)` | [信号] Right click, Menu key or Shift+F10 (then at the selection, or the view's centre). |
| `annotationSelected` | PageView | `void annotationSelected(int page, int index, bool placed)` | [信号] The selected annotation changed (index -1: none). `placed`: it was just added by a click. |
| `paintEvent` | PageView | `void paintEvent(QPaintEvent*) override` | [受保护] |
| `paintPages` | PageView | `void paintPages(QPaintEvent*)` | [受保护] |
| `resizeEvent` | PageView | `void resizeEvent(QResizeEvent*) override` | [受保护] |
| `hideEvent` | PageView | `void hideEvent(QHideEvent*) override` | [受保护] |
| `scrollContentsBy` | PageView | `void scrollContentsBy(int dx, int dy) override` | [受保护] |
| `mousePressEvent` | PageView | `void mousePressEvent(QMouseEvent*) override` | [受保护] |
| `mouseMoveEvent` | PageView | `void mouseMoveEvent(QMouseEvent*) override` | [受保护] |
| `mouseReleaseEvent` | PageView | `void mouseReleaseEvent(QMouseEvent*) override` | [受保护] |
| `mouseDoubleClickEvent` | PageView | `void mouseDoubleClickEvent(QMouseEvent*) override` | [受保护] |
| `wheelEvent` | PageView | `void wheelEvent(QWheelEvent*) override` | [受保护] |
| `event` | PageView | `bool event(QEvent*) override` | [受保护] |
| `keyPressEvent` | PageView | `void keyPressEvent(QKeyEvent*) override` | [受保护] |
| `contextMenuEvent` | PageView | `void contextMenuEvent(QContextMenuEvent*) override` | [受保护] |
| `inputMethodEvent` | PageView | `void inputMethodEvent(QInputMethodEvent*) override` | [受保护] |
| `inputMethodQuery` | PageView | `QVariant inputMethodQuery(Qt::InputMethodQuery q) const override` | [受保护] |

## src/app/pluginmanager.h

> EasyPdf Editor - the Plugins window: lists the optional plugins, downloads them from the project's GitHub release (SHA-256 checked), updates and removes them.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `pluginManagerDialog` | (全局) | `bool pluginManagerDialog(QWidget* parent, const char* install = nullptr)` | Shows the window. With `install` set (a plugin id), starts getting that plugin at once and returns true when it can be used now (no restart needed). |
| `offerPlugin` | (全局) | `bool offerPlugin(QWidget* parent, const QString& title, const QString& what, const char* id)` | A feature needs plugin `id` and it is missing: says `what`, offers to download it (or how to add it by hand). True when the plugin is there afterwards, so the caller can go on. |

## src/app/propertypanel.h

> The right-side "Properties" panel (0.5): edits the selected annotation live, or the defaults of the active creation tool. Built on first use (MainWindow::ensurePanel) so an empty window starts no slower. The panel talks to the document only through Hooks, so its logic is tested with plain AnnotProps values.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `PropertyPanel` | (全局) | `class PropertyPanel : public QWidget { kBurstMs }` |  |
| `Hooks` | PropertyPanel | `struct Hooks { get, set, snapshot, changed, defaultsChanged, useSeal }` |  |
| `Mode` | PropertyPanel | `enum class Mode { None, Annotation, NotEditable, Defaults }` |  |
| `PropertyPanel` | PropertyPanel | `explicit PropertyPanel(QWidget* parent = nullptr)` | [构造] |
| `setHooks` | PropertyPanel | `void setHooks(Hooks h)` |  |
| `setCjkFont` | PropertyPanel | `void setCjkFont(const QString& path)` | used when the text needs it and no font is chosen |
| `setTemplateDir` | PropertyPanel | `void setTemplateDir(const QString& dir)` |  |
| `templateDir` | PropertyPanel | `QString templateDir() const` |  |
| `showAnnotation` | PropertyPanel | `void showAnnotation(int page, int index)` | Targets. showAnnotation reads the properties through Hooks::get. |
| `showToolDefaults` | PropertyPanel | `void showToolDefaults(PageView::Tool t)` | （同上） |
| `showNothing` | PropertyPanel | `void showNothing()` | （同上） |
| `mode` | PropertyPanel | `Mode mode() const` |  |
| `targetPage` | PropertyPanel | `int targetPage() const` |  |
| `targetIndex` | PropertyPanel | `int targetIndex() const` |  |
| `targetTool` | PropertyPanel | `PageView::Tool targetTool() const` |  |
| `setProps` | PropertyPanel | `void setProps(const easypdf::AnnotProps& p)` | Fills the widgets; only the fields in p.fields are shown. Emits nothing. |
| `props` | PropertyPanel | `const easypdf::AnnotProps& props() const` | （同上） |
| `fieldShown` | PropertyPanel | `bool fieldShown(uint32_t field) const` | every bit of `field` has a visible row |
| `endBurst` | PropertyPanel | `void endBurst()` | the next edit starts a new undo step |
| `focusText` | PropertyPanel | `void focusText()` | new text box / stamp / note: type to replace |
| `toolFields` | PropertyPanel | `static uint32_t toolFields(PageView::Tool t)` | Creation-tool defaults, kept in the settings INI ("annotDefaults/<Tool>"). 0: the tool has no defaults |
| `toolDefaults` | PropertyPanel | `static easypdf::AnnotProps toolDefaults(PageView::Tool t)` | （同上） |
| `saveToolDefaults` | PropertyPanel | `static void saveToolDefaults(PageView::Tool t, const easypdf::AnnotProps& p)` | （同上） |
| `mergeStyle` | PropertyPanel | `static bool mergeStyle(easypdf::AnnotProps* to, const easypdf::AnnotProps& from, uint32_t fields, bool withText = false)` | Copies the style fields `from` sets (and `to` takes) into `to`; type, rect and text stay unless `withText`. False when nothing changed. |
| `defaultTemplateDir` | PropertyPanel | `static QString defaultTemplateDir()` | settings folder + "/stamps" |
| `isTrueTypeFont` | PropertyPanel | `static bool isTrueTypeFont(const QString& path)` | a font file the core can embed |
| `kindName` | PropertyPanel | `static QString kindName(const easypdf::AnnotProps& p)` |  |
| `templateProblem` | PropertyPanel | `static QString templateProblem(easypdf::TemplateStatus s, const QString& name)` | A template that did not open, in words for the user (0.6). |
| `applied` | PropertyPanel | `void applied(uint32_t field)` | [信号] an edit reached the annotation (or the defaults) |

## src/app/ruler.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `Unit` | ruler | `enum class Unit { Points, Millimetres, Centimetres, Inches }` |  |
| `Tick` | ruler | `struct Tick { pos, level, label }` |  |
| `ticks` | ruler | `std::vector<Tick> ticks(double origin, double length, double zoom, Unit unit)` | The ticks of a ruler `length` px long whose zero (the page's edge) is at px `origin`, at `zoom` px per point: only those inside [0, length]. Majors are at least ~40 px apart. |
| `pointsPerUnit` | ruler | `double pointsPerUnit(Unit u)` |  |
| `unitSymbol` | ruler | `QString unitSymbol(Unit u)` | "pt", "mm", "cm", "in" |
| `unitName` | ruler | `QString unitName(Unit u)` | translated: "Points", "Millimetres", ... |
| `unit` | ruler | `Unit unit()` | Unit of all rulers and of the Measure readout ("rulerUnit" in the settings; by default inches in the US, millimetres elsewhere). setUnit repaints every ruler. |
| `setUnit` | ruler | `void setUnit(Unit u)` | （同上） |
| `measureText` | ruler | `QString measureText(float points)` | "12.3 pt 4.3 mm 0.17 in", the ruler unit first (Measure tool). |
| `enabled` | ruler | `bool enabled()` | Rulers shown ("rulers" in the settings, off by default). setEnabled only records it: MainWindow attaches or detaches the views. |
| `setEnabled` | ruler | `void setEnabled(bool on)` | （同上） |
| `attach` | ruler | `void attach(PageView* v)` | Adds rulers to `v` (once), removes them; apply() attaches when enabled, else does nothing. |
| `detach` | ruler | `void detach(PageView* v)` |  |
| `apply` | ruler | `void apply(PageView* v)` |  |
| `addUnitActions` | ruler | `void addUnitActions(QMenu* m)` | The unit choices as radio items (the ruler's context menu, View > Ruler Units). |
| `Ruler` | ruler | `class Ruler : public QWidget` | One strip. Paints from its view's layout (never the document), so it is cheap to repaint. Positions (origin, marker, ticks) are in viewport coordinates. |
| `Ruler` | Ruler | `Ruler(PageView* view, Qt::Orientation o)` | [构造] |
| `orientation` | Ruler | `Qt::Orientation orientation() const` |  |
| `originPage` | Ruler | `int originPage() const` | The page the origin belongs to and the origin itself, in ruler px. |
| `origin` | Ruler | `double origin() const` | （同上） |
| `currentTicks` | Ruler | `std::vector<Tick> currentTicks() const` |  |
| `marker` | Ruler | `int marker() const` | cursor position along the ruler, -1 = none |
| `setHover` | Ruler | `void setHover(const QPoint& viewportPos)` | The mouse over the viewport (viewport coordinates; outside = none): moves the marker. |
| `paintEvent` | Ruler | `void paintEvent(QPaintEvent*) override` | [受保护] |
| `mousePressEvent` | Ruler | `void mousePressEvent(QMouseEvent*) override` | [受保护] |
| `contextMenuEvent` | Ruler | `void contextMenuEvent(QContextMenuEvent*) override` | [受保护] |
| `of` | ruler | `Ruler* of(const PageView* v, Qt::Orientation o)` | The rulers of `v` (nullptr when it has none). |

## src/app/sealdialogs.h

> Protected seals (0.7, easypdf/sealauth.h): creating one, importing one from another computer, and the checks before each use (authorised key + PIN, then the custodian's code). Free functions like signdialogs.h; the property panel and the main window call them.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `SealUse` | (全局) | `struct SealUse { name, sealId, certId, pfxPath, password, authorized, auth, look }` | A confirmed use: what stamping and signing it needs. The password (a .pfx key) is wiped when this goes. |
| `~SealUse` | SealUse | `~SealUse()` | [析构] |
| `useProtectedSealDialog` | (全局) | `bool useProtectedSealDialog(QWidget* parent, const QString& dir, const QString& name, SealUse* out)` | Picks the key (by itself when the plugin lists only one authorised key), decrypts the seal (the operating system asks for the PIN), asks for the code. False: refused or cancelled (a message was shown). |
| `newProtectedSealDialog` | (全局) | `bool newProtectedSealDialog(QWidget* parent, const QString& dir, const easypdf::AnnotProps& look, QString* name)` | Makes a protected seal with the stamp `look`: name, validity, authorised people, administrator, code length and policy; then the QR code, Base32 key and recovery codes once; a code from the phone before it is saved. *name: the template name. |
| `importProtectedSealDialog` | (全局) | `bool importProtectedSealDialog(QWidget* parent, const QString& dir, QString* name)` | Adds a protected seal file from another computer (after checking its administrator signature and, the first time, the administrator's fingerprint). *name: the template name. |
| `sealProblem` | (全局) | `QString sealProblem(easypdf::SealStatus s, int64_t lockedUntil = 0)` | In the UI language. lockedUntil: for LockedOut (Unix seconds). |
| `sealToolTip` | (全局) | `QString sealToolTip(const easypdf::SealInfo& info)` | Validity and authorised people, for the template list. |
| `sealIcon` | (全局) | `QIcon sealIcon(const QColor& ink)` | The shield-and-key mark of a protected seal in the template list. |
| `qrCodeImage` | (全局) | `QImage qrCodeImage(const std::string& text, int scale)` | `text` as a QR code (medium error correction), `scale` pixels a module, 4 modules of margin. |

## src/app/sidebar.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `Sidebar` | (全局) | `class Sidebar : public QTabWidget` | Left panel: page thumbnails (drag to reorder), bookmarks (editable), comments, the tag tree (Tagged PDF) and embedded files. Built for big files: thumbnails are rendered only near the visible rows (and at most kMaxThumbs are kept), bookmarks load one level at a time when expanded, and the comment list is built only while its tab shows, a few pages per event-loop turn. Pages that these scans load are released again unless they were loaded before. |
| `Sidebar` | Sidebar | `explicit Sidebar(QWidget* parent = nullptr)` | [构造] |
| `~Sidebar` | Sidebar | `~Sidebar() override` | [析构] |
| `setDocument` | Sidebar | `void setDocument(easypdf::Document* doc)` |  |
| `refreshThumbnail` | Sidebar | `void refreshThumbnail(int page)` | -1 = all |
| `refreshComments` | Sidebar | `void refreshComments(int page = -1)` | Comments of one page after an edit (-1 = all). While the Comments tab is hidden this only notes what is out of date; the list is brought up to date when the tab shows. |
| `commentsPending` | Sidebar | `bool commentsPending() const` | the comment list is not (yet) complete and current |
| `renderedThumbnailCount` | Sidebar | `int renderedThumbnailCount() const` | thumbnails not placeholders |
| `refreshAttachments` | Sidebar | `void refreshAttachments()` |  |
| `setCurrentPage` | Sidebar | `void setCurrentPage(int page)` |  |
| `selectedPages` | Sidebar | `std::vector<int> selectedPages() const` |  |
| `setPageActions` | Sidebar | `void setPageActions(const QList<QAction*>& actions)` | thumbnail context menu |
| `setNightMode` | Sidebar | `void setNightMode(bool on)` |  |
| `outlineItems` | Sidebar | `std::vector<easypdf::OutlineItem> outlineItems()` | Bookmarks as shown in the tree (after Add / Rename / Delete); loads every level first. |
| `addBookmark` | Sidebar | `void addBookmark(const QString& title, int page, QTreeWidgetItem* after = nullptr)` | Bookmark editing without dialogs (the context menu prompts, then calls these). |
| `renameBookmark` | Sidebar | `void renameBookmark(QTreeWidgetItem* item, const QString& title)` | （同上） |
| `deleteBookmark` | Sidebar | `void deleteBookmark(QTreeWidgetItem* item)` | （同上） |
| `bookmarkTree` | Sidebar | `QTreeWidget* bookmarkTree()` | filled on first use (the tab shows, an edit, this call) |
| `takeBookmarkEdits` | Sidebar | `std::vector<easypdf::OutlineEdit> takeBookmarkEdits()` | Edits made since the last call, oldest first, for easypdf::editOutline (in place, so other bookmarks keep their actions and styles). outlineEdited() is queued: several can pile up. |
| `addAttachment` | Sidebar | `bool addAttachment(const QString& name, const QByteArray& data)` | Embeds a file: undo snapshot + modified() only on success. False (nothing changed) when the name is empty or already used, or the document refuses it. |
| `freeAttachmentName` | Sidebar | `QString freeAttachmentName(const QString& name) const` | `name` when no attachment uses it, otherwise "name (2).ext", "name (3).ext", ... |
| `pageActivated` | Sidebar | `void pageActivated(int page, float pageY)` | [信号] |
| `pageMoveRequested` | Sidebar | `void pageMoveRequested(int from, int to)` | [信号] |
| `outlineEdited` | Sidebar | `void outlineEdited()` | [信号] apply takeBookmarkEdits() to the document |
| `aboutToModify` | Sidebar | `void aboutToModify()` | [信号] attachments: take an undo snapshot |
| `modified` | Sidebar | `void modified()` | [信号] attachments changed |

## src/app/signdialogs.h

> Digital signature dialogs (sign, list/verify). Free functions, independent of MainWindow: the main window wires them into its menus. Both need the optional "sign" plugin (<app>/plugins/sign); without it they say in one sentence how to add it.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `SealRequest` | (全局) | `struct SealRequest { page, annot, text, templateId, use }` | Asks for a certificate (Windows store / smart card, or a .pfx/.p12 file), reason, location and an optional visible signature, then where to save, and writes a signed copy. The signed bytes are the file at `path` when the document has no unsaved changes; otherwise the document is saved first (incrementally when it is already signed, so the earlier signatures stay checkable). `page` (0-based) and `rect` (page space) preset a visible signature, e.g. from a rectangle drawn on the page; rect == nullptr places it in a page corner. `cjkFont`: .ttf/.ttc for Chinese text in the visible signature. Returns true when a signed copy was written; *signedPath is its path. A seal (stamp and sign): the stamp annotation `annot` (index as in Document::annotations) on `page` becomes the visible signature with the same look, and its use is recorded. |
| `signDocumentDialog` | (全局) | `bool signDocumentDialog(QWidget* parent, easypdf::Document& doc, const QString& path, QString* signedPath, int page = 0, const easypdf::RectF* rect = nullptr, const QString& cjkFont = {}, const SealRequest* seal = nullptr)` | seal != nullptr: stamp and sign (no appearance options; page and rect are ignored). Every attempt that gets past the dialogs (signed or failed) is added to the seal usage log. |
| `sealLogPath` | (全局) | `QString sealLogPath()` | settings folder>/stamps/usage.log |
| `showSealLogDialog` | (全局) | `void showSealLogDialog(QWidget* parent)` | Lists the seal usage log (read only) and says whether its chain is intact. |
| `showSignaturesDialog` | (全局) | `void showSignaturesDialog(QWidget* parent, easypdf::Document& doc, const QString& path = {})` | Lists the signatures of the saved file (`path`, or the bytes the document was opened from) with their status, and shows the details of the selected one. |
| `signingAvailable` | (全局) | `bool signingAvailable()` | True when the "sign" plugin is installed (cheap: looks for the file, does not load it). |

## src/app/splitview.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `of` | split | `QSplitter* of(const PageView* v)` | The split showing `v` (nullptr without one), and the widget the page stack shows for a tab whose view is `v` (that split, or the view itself). |
| `host` | split | `QWidget* host(PageView* v)` |  |

## src/app/starttrace.h

> Opt-in start-up trace (EASYPDF_STARTUP_TRACE=1 or --startup-trace). Prints the time elapsed since the process was created (on Windows the kernel's creation time, so DLL loading before main() counts) at a few milestones, to stderr and appended to <temp>/easypdf-startup.log. When off, mark() is one test of a global flag.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `begin` | starttrace | `bool begin(int argc, char** argv)` | Call first thing in main(); returns whether tracing is on. |
| `enabled` | starttrace | `bool enabled()` |  |
| `mark` | starttrace | `void mark(const char* what)` |  |
| `watch` | starttrace | `void watch(QApplication& app, QWidget* window, bool fileExpected)` | Watches paint events (only while tracing): records "first paint" of `window` and, after fileOpened(), "first page rendered" (first paint of a PageView viewport). Writes the log file at the last milestone: the first page, or the first paint when no file is to be opened. |
| `fileOpened` | starttrace | `void fileOpened()` |  |
| `finish` | starttrace | `void finish()` | writes the log file if not written yet |

## src/app/theme.h

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `installStyle` | theme | `void installStyle()` | Installs the application style. Call it before constructing QApplication: Qt then never creates (and on Windows never loads the plugin for) its default platform style, which would be thrown away by apply() anyway. apply() installs it too when this was not called. |
| `apply` | theme | `void apply(QApplication& app, bool dark)` | Apply (or re-apply at runtime) the light or dark look. Also switches the line icons (setIconDarkMode) so existing QIcons from makeIcon() repaint. |
| `systemPrefersDark` | theme | `bool systemPrefersDark()` | True when the OS asks for dark mode (QStyleHints::colorScheme, Qt >= 6.5). Keeps reporting the OS preference even after apply() forced the other scheme. |
| `isDark` | theme | `bool isDark()` | The scheme last passed to apply(). |

## src/app/toolspanel.h

> The "All Tools" pane: a list of the editor's tool groups, each a coloured line icon and a label. A group with one action runs it; a larger group opens the list of its actions, with a way back. The whole pane is one painted widget (no child widgets), so it costs start-up next to nothing.

| 名称 | 所属 | 签名 | 说明 |
|---|---|---|---|
| `ToolsPanel` | (全局) | `class ToolsPanel : public QWidget` |  |
| `Tool` | ToolsPanel | `struct Tool { text, icon, actions }` |  |
| `ToolsPanel` | ToolsPanel | `explicit ToolsPanel(QWidget* parent = nullptr)` | [构造] |
| `setTools` | ToolsPanel | `void setTools(std::vector<Tool> tools)` |  |
| `tools` | ToolsPanel | `const std::vector<Tool>& tools() const` |  |
| `setPrepare` | ToolsPanel | `void setPrepare(std::function<bool(QAction*)> f)` | Asked before running a disabled action (e.g. no document is open yet); it may open one. true = run the action now. |
| `rowCount` | ToolsPanel | `int rowCount() const` | The rows shown now: the tools, or the actions of the open tool. |
| `rowText` | ToolsPanel | `QString rowText(int row) const` | （同上） |
| `rowRect` | ToolsPanel | `QRect rowRect(int row) const` | widget coordinates (scrolled), empty when out of sight |
| `openTool` | ToolsPanel | `int openTool() const` | -1 = the list of all tools |
| `activate` | ToolsPanel | `void activate(int row)` | what a click on the row does |
| `showAll` | ToolsPanel | `void showAll()` | back to the list of all tools |
| `collapseRect` | ToolsPanel | `QRect collapseRect() const` | the "Collapse" link at the bottom |
| `headerButtonRect` | ToolsPanel | `QRect headerButtonRect() const` | collapse (all tools) or back (a tool's actions) |
| `sizeHint` | ToolsPanel | `QSize sizeHint() const override` |  |
| `minimumSizeHint` | ToolsPanel | `QSize minimumSizeHint() const override` |  |
| `collapseRequested` | ToolsPanel | `void collapseRequested()` | [信号] |
| `paintEvent` | ToolsPanel | `void paintEvent(QPaintEvent*) override` | [受保护] |
| `mouseMoveEvent` | ToolsPanel | `void mouseMoveEvent(QMouseEvent*) override` | [受保护] |
| `mousePressEvent` | ToolsPanel | `void mousePressEvent(QMouseEvent*) override` | [受保护] |
| `mouseReleaseEvent` | ToolsPanel | `void mouseReleaseEvent(QMouseEvent*) override` | [受保护] |
| `leaveEvent` | ToolsPanel | `void leaveEvent(QEvent*) override` | [受保护] |
| `wheelEvent` | ToolsPanel | `void wheelEvent(QWheelEvent*) override` | [受保护] |
| `keyPressEvent` | ToolsPanel | `void keyPressEvent(QKeyEvent*) override` | [受保护] |
| `resizeEvent` | ToolsPanel | `void resizeEvent(QResizeEvent*) override` | [受保护] |
| `changeEvent` | ToolsPanel | `void changeEvent(QEvent*) override` | [受保护] |
| `event` | ToolsPanel | `bool event(QEvent*) override` | [受保护] tooltips for elided rows |

## CLI 命令（src/cli/main.cpp）

| 名称 | 所属 | 用法 | 说明 |
|---|---|---|---|
| `help` | easypdf-cli | `help` |  |
| `heading-scan` | easypdf-cli | `heading-scan IN FIRST END [--ratio 1.2] [--budget MB] [--password-stdin]` | one block of pages for the app's Auto Bookmarks (binary output) |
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
| `highlight` | easypdf-cli | `highlight IN QUERY OUT [--color #ffee00] [--type highlight\|underline\|strikeout\|squiggly]` |  |
| `note` | easypdf-cli | `note IN PAGE X Y TEXT OUT` | sticky-note annotation |
| `rect` | easypdf-cli | `rect IN PAGE X1 Y1 X2 Y2 OUT [--ellipse] [--color #ff0000] [--width 2] [--fill #rrggbb]` |  |
| `ink` | easypdf-cli | `ink IN PAGE OUT X1,Y1 X2,Y2 ...` | freehand ink stroke |
| `annots` | easypdf-cli | `annots IN` | list annotations |
| `annot-props` | easypdf-cli | `annot-props IN PAGE INDEX` | editable properties as key=value lines |
| `set-annot` | easypdf-cli | `set-annot IN PAGE INDEX OUT KEY=VALUE...` | change them (e.g. color=#0000ff rotation=15) |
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
| `line` | easypdf-cli | `line IN PAGE X1 Y1 X2 Y2 OUT [--arrow] [--color #dc0000] [--width 2] [--style S]` |  |
| `textbox` | easypdf-cli | `textbox IN PAGE X1 Y1 X2 Y2 TEXT OUT [--size 12] [--color] [--font F.ttf] [--no-border]` |  |
| `stamp` | easypdf-cli | `stamp IN PAGE X Y TEXT OUT [--color #d00000] [--size 22] [--font F] [--width 2.5]` |  |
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
| `certs` | easypdf-cli | `certs` | certificates available for signing (store, tokens) |
| `sign` | easypdf-cli | `sign IN OUT (--pfx F.p12 --password PW \| --cert ID [--password PIN]) [--reason R]` |  |
| `stamp-sign` | easypdf-cli | `stamp-sign IN OUT --page N [--annot I \| --rect PAGE X1 Y1 X2 Y2] (--pfx F.p12 --password PW \| --cert ID)` |  |
| `seal-log` | easypdf-cli | `seal-log FILE` | list a usage log and check its chain (exit 3: changed) |
| `seal-info` | easypdf-cli | `seal-info FILE.stamp [--admins DIR]` | a protected seal: validity, administrator, authorised |
| `verify` | easypdf-cli | `verify IN` | check every signature; exit 0 when all are valid |
| `ocr` | easypdf-cli | `ocr IN OUT [--pages 1-3] [--lang zh+en] [--dpi 300] [--force] [--model small\|medium]` |  |
| `formats` | easypdf-cli | `formats` | conversions available on this machine |
| `convert` | easypdf-cli | `convert IN OUT [--engine auto\|ms\|wps\|lo] [--soffice PATH] [--timeout 120]` |  |
| `xfa-info` | easypdf-cli | `xfa-info IN` | XFA type, packets, AcroForm fields |
| `xfa-export-data` | easypdf-cli | `xfa-export-data IN OUT.xml` | save the form data (datasets packet) |
| `xfa-import-data` | easypdf-cli | `xfa-import-data IN DATA.xml OUT` | replace the form data, fill matching AcroForm fields |
| `xfa-sync` | easypdf-cli | `xfa-sync IN OUT` | copy AcroForm values into the XFA data (static forms) |
| `xfa-drop` | easypdf-cli | `xfa-drop IN OUT` | remove XFA, keep the AcroForm (static forms) |
| `xfa-flatten` | easypdf-cli | `xfa-flatten IN OUT [--dpi 150]` | static PDF of a dynamic form (needs plugins/xfa) |

## 按功能查找

按名称和注释里的关键词自动归类（规则在 `scripts/gen-function-index.py` 的 `CATEGORY_RULES`、
`OVERRIDES` 中，可按需调整）。构造 / 析构函数、运算符和受保护的重写函数不在此列出。

### 页面操作（117）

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
| `cachedBytes` | PageView | `app/pageview.h` | pixels held by those pages |
| `cachedPages` | PageView | `app/pageview.h` | Rendered pages held (at most 24 and 64 MB while shown, more only if t… |
| `closePages` | Document | `core/easypdf/document.h` | drop cached page handles |
| `collapseRect` | ToolsPanel | `app/toolspanel.h` | the "Collapse" link at the bottom |
| `crop` | easypdf-cli | `cli/main.cpp` | set the crop box (0 0 0 0 resets it) |
| `cropBox` | Document | `core/easypdf/document.h` | Crop box in page space (the visible area); setCropBox with an empty r… |
| `cropPages` | PageView | `app/pageview.h` |  |
| `currentPage` | PageView | `app/pageview.h` |  |
| `currentPageChanged` | PageView | `app/pageview.h` | [信号] |
| `delete` | easypdf-cli | `cli/main.cpp` | delete pages |
| `delete-object` | easypdf-cli | `cli/main.cpp` | delete a page object |
| `deletePages` | Document | `core/easypdf/document.h` |  |
| `deleteSelectedObject` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `detail` | Scope | `core/easypdf/perflog.h` | e.g. "40000 pages" |
| `extract` | easypdf-cli | `cli/main.cpp` | copy pages (e.g. 1-3,7) into a new file |
| `extractPages` | Document | `core/easypdf/document.h` |  |
| `facingPages` | PageView | `app/pageview.h` |  |
| `flatten` | easypdf-cli | `cli/main.cpp` | merge annotations/forms into page content |
| `flattenPage` | Document | `core/easypdf/document.h` |  |
| `goToPage` | PageView | `app/pageview.h` |  |
| `hasSelectedImage` | PageView | `app/pageview.h` |  |
| `hasSelectedObject` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `header-footer` | easypdf-cli | `cli/main.cpp` |  |
| `headerButtonRect` | ToolsPanel | `app/toolspanel.h` | collapse (all tools) or back (a tool's actions) |
| `HeaderFooterOptions` | easypdf | `core/easypdf/document.h` |  |
| `host` | split | `app/splitview.h` |  |
| `imageBounds` | Document | `core/easypdf/document.h` | Bounds of the page's colour / grey image objects, except bitonal ones… |
| `imageFrame` | Document | `core/easypdf/document.h` | An image object as a frame (0.7.1): `box` is the unrotated box (page… |
| `importPages` | Document | `core/easypdf/document.h` | Import pages (empty list = all) from another document, inserted at `a… |
| `importProtectedSealDialog` | (全局) | `app/sealdialogs.h` | Adds a protected seal file from another computer (after checking its… |
| `importXfaData` | easypdf | `core/easypdf/xfa.h` | Replaces the form data. `xml` is a datasets packet as exported, or a… |
| `insert` | easypdf-cli | `cli/main.cpp` | insert pages of OTHER before AT |
| `insert-blank` | easypdf-cli | `cli/main.cpp` | insert an A4 page before AT (0 = end) |
| `insertBlankPage` | Document | `core/easypdf/document.h` |  |
| `installedSize` | easypdf::store | `core/easypdf/pluginstore.h` | What commit() recorded ("" for a plugin unpacked by hand), and the fo… |
| `isPageLoaded` | Document | `core/easypdf/document.h` |  |
| `knownPageSize` | Document | `core/easypdf/document.h` | The kept size, or `orElse` when the page's size was not read yet (no… |
| `lazyPageSizes` | Document | `core/easypdf/document.h` | 0.7.6 (Lee): a file over 50 MB or over 1000 pages reads its page size… |
| `loadedPageCount` | Document | `core/easypdf/document.h` |  |
| `loadedPageIndex` | Document | `core/easypdf/document.h` | index of a cached page, -1 = none |
| `mediaBox` | Document | `core/easypdf/document.h` | Crop box in page space (the visible area); setCropBox with an empty r… |
| `merge` | easypdf-cli | `cli/main.cpp` | concatenate documents |
| `mergeStyle` | PropertyPanel | `app/propertypanel.h` | Copies the style fields `from` sets (and `to` takes) into `to`; type,… |
| `minimumSizeHint` | ToolsPanel | `app/toolspanel.h` |  |
| `modified` | PageView | `app/pageview.h` | [信号] page content changed (-1 = all) |
| `move` | easypdf-cli | `cli/main.cpp` | move pages before DEST |
| `move-object` | easypdf-cli | `cli/main.cpp` | move a page object |
| `movePageObject` | Document | `core/easypdf/document.h` | An image object's pixels as drawn (mask and matrix applied); null for… |
| `movePages` | Document | `core/easypdf/document.h` |  |
| `moveSelectedObject` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `nUp` | Document | `core/easypdf/document.h` | N-up / resize helper. |
| `nup` | easypdf-cli | `cli/main.cpp` | N-up imposition onto A4 |
| `objectImage` | Document | `core/easypdf/document.h` | An image object's pixels as drawn (mask and matrix applied); null for… |
| `objects` | easypdf-cli | `cli/main.cpp` | list page objects |
| `of` | split | `app/splitview.h` | The split showing `v` (nullptr without one), and the widget the page… |
| `origin` | Ruler | `app/ruler.h` | The page the origin belongs to and the origin itself, in ruler px. |
| `originPage` | Ruler | `app/ruler.h` | The page the origin belongs to and the origin itself, in ruler px. |
| `page` | Document | `core/easypdf/document.h` | cached; valid until a page-structure change or release |
| `page-numbers` | easypdf-cli | `cli/main.cpp` |  |
| `pageActivated` | Sidebar | `app/sidebar.h` | [信号] |
| `pageAt` | PageView | `app/pageview.h` | -1 = outside the pages |
| `pageCount` | Document | `core/easypdf/document.h` |  |
| `pageMoveRequested` | Sidebar | `app/sidebar.h` | [信号] |
| `pageObjectAt` | Document | `core/easypdf/document.h` | Topmost object under p, or -1; `type` gets its PageObjectInfo::Type. |
| `pageObjectCount` | Document | `core/easypdf/document.h` |  |
| `PageObjectInfo` | easypdf | `core/easypdf/document.h` | One object in a page's content (text run, path, image, shading, form… |
| `pageObjects` | Document | `core/easypdf/document.h` | Edit-object support. |
| `pageRotation` | Document | `core/easypdf/document.h` | quarter turns clockwise, 0..3 |
| `pageSize` | Document | `core/easypdf/document.h` | displayed size (rotation applied); read once, then kept |
| `parsePageRange` | easypdf | `core/easypdf/document.h` | Parse "1-3,5,8-" (1-based, inclusive) into 0-based indices. |
| `pinnedPages` | PageView | `app/pageview.h` | Pages this view needs parsed: the visible ones +-2 and those holding… |
| `qrCodeImage` | (全局) | `app/sealdialogs.h` | `text` as a QR code (medium error correction), `scale` pixels a modul… |
| `rectDrawn` | PageView | `app/pageview.h` | [信号] Crop and FormField tools: a rectangle (page space) was dragged;… |
| `releasePage` | Document | `core/easypdf/document.h` | Drop one cached page (and its text page), e.g. after a bulk scan visi… |
| `releasePagesExcept` | Document | `core/easypdf/document.h` | Drops every cached page not in `keep` (sorted or not); bounds memory… |
| `reloadIfOverBudget` | PageView | `app/pageview.h` | 0.5: Document::reloadIfOverBudget, then easypdf::releaseFreeMemory()… |
| `removePageObject` | Document | `core/easypdf/document.h` | An image object's pixels as drawn (mask and matrix applied); null for… |
| `reverse` | easypdf-cli | `cli/main.cpp` | reverse the page order |
| `reversePages` | Document | `core/easypdf/document.h` |  |
| `rotate` | easypdf-cli | `cli/main.cpp` | rotate pages by 90/180/270 |
| `rotatePage` | Document | `core/easypdf/document.h` |  |
| `rowRect` | ToolsPanel | `app/toolspanel.h` | widget coordinates (scrolled), empty when out of sight |
| `selectedObjectBounds` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `selectedPages` | Sidebar | `app/sidebar.h` |  |
| `selectObjectAt` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `setBackground` | Document | `core/easypdf/document.h` | Background colour behind the existing content (empty list = all pages… |
| `setCropBox` | Document | `core/easypdf/document.h` | Crop box in page space (the visible area); setCropBox with an empty r… |
| `setCurrentPage` | Sidebar | `app/sidebar.h` |  |
| `setFacingPages` | PageView | `app/pageview.h` |  |
| `setImageFrame` | Document | `core/easypdf/document.h` | Bounds of the page's colour / grey image objects, except bitonal ones… |
| `setPageActions` | Sidebar | `app/sidebar.h` | thumbnail context menu |
| `setPendingImage` | PageView | `app/pageview.h` |  |
| `sizeHint` | ToolsPanel | `app/toolspanel.h` |  |
| `split` | easypdf-cli | `cli/main.cpp` | one file per page |
| `targetPage` | PropertyPanel | `app/propertypanel.h` |  |
| `ticks` | ruler | `app/ruler.h` | The ticks of a ruler `length` px long whose zero (the page's edge) is… |
| `toPage` | PageView | `app/pageview.h` | Coordinate helpers (viewport <-> PDF page space). |
| `toPageImage` | PageView | `app/pageview.h` | A rendered page or thumbnail (opaque) without a copy: the QImage keep… |
| `toQImage` | PageView | `app/pageview.h` | BGRA page image -> QImage (deep copy); `invert` = night mode (brightn… |
| `trimLoadedPages` | PageView | `app/pageview.h` |  |
| `Type` | PageObjectInfo | `core/easypdf/document.h` |  |
| `watermark` | easypdf-cli | `cli/main.cpp` |  |
| `xfa-flatten` | easypdf-cli | `cli/main.cpp` | static PDF of a dynamic form (needs plugins/xfa) |
| `xfa-import-data` | easypdf-cli | `cli/main.cpp` | replace the form data, fill matching AcroForm fields |
| `xfaFlatten` | easypdf | `core/easypdf/xfa.h` | Draws every page of an XFA form, with its current data, into a new PD… |
| `xfaImportDataDialog` | (全局) | `app/convertdialogs.h` | Loads XFA form data from an XML file into a copy of the PDF; returns… |
| `XfaImportReport` | easypdf | `core/easypdf/xfa.h` |  |

### 批注（76）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `addAnnot` | Document | `core/easypdf/document.h` | Editable properties (0.5, see annotprops.h). annotProps returns false… |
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
| `annot-props` | easypdf-cli | `cli/main.cpp` | editable properties as key=value lines |
| `annotationAt` | Document | `core/easypdf/document.h` | index or -1 (ignores widgets/links/popups) |
| `annotations` | Document | `core/easypdf/document.h` |  |
| `annotationSelected` | PageView | `app/pageview.h` | [信号] The selected annotation changed (index -1: none). `placed`: it w… |
| `annotColor` | PageView | `app/pageview.h` |  |
| `AnnotInfo` | easypdf | `core/easypdf/document.h` |  |
| `AnnotProps` | easypdf | `core/easypdf/annotprops.h` |  |
| `annotProps` | Document | `core/easypdf/document.h` | Editable properties (0.5, see annotprops.h). annotProps returns false… |
| `annotPropsFromText` | easypdf | `core/easypdf/annotprops.h` | Applies "key=value" lines onto *p (other keys keep their values). |
| `annotPropsToText` | easypdf | `core/easypdf/annotprops.h` | The props as "key=value" lines (the template and /EasyPdfProps format… |
| `annots` | easypdf-cli | `cli/main.cpp` | list annotations |
| `AnnotType` | easypdf | `core/easypdf/document.h` |  |
| `annotTypeName` | easypdf | `core/easypdf/document.h` |  |
| `applied` | PropertyPanel | `app/propertypanel.h` | [信号] an edit reached the annotation (or the defaults) |
| `commentsPending` | Sidebar | `app/sidebar.h` | the comment list is not (yet) complete and current |
| `contextMenu` | MainWindow | `app/mainwindow.h` | The document area's context menu for `pos` (current view, viewport co… |
| `delete-annot` | easypdf-cli | `cli/main.cpp` | remove an annotation |
| `deleteSelectedAnnotation` | PageView | `app/pageview.h` |  |
| `editAnnotation` | PageView | `app/pageview.h` | asks for its comment |
| `hasSelectedAnnotation` | PageView | `app/pageview.h` |  |
| `highlight` | easypdf-cli | `cli/main.cpp` |  |
| `ink` | easypdf-cli | `cli/main.cpp` | freehand ink stroke |
| `link` | easypdf-cli | `cli/main.cpp` | web link over a rectangle |
| `linkAt` | Document | `core/easypdf/document.h` | Link under p: its index in annotations() (for removeAnnotation), or -… |
| `loadStampTemplate` | easypdf | `core/easypdf/annotprops.h` | Loads a template. `password` is needed once per session for a protect… |
| `loadStampTemplate` | easypdf | `core/easypdf/annotprops.h` | Same, true only for TemplateStatus::Ok (protected templates: only whe… |
| `lockStampTemplates` | easypdf | `core/easypdf/annotprops.h` | Forgets every password given in this session (also done at exit). |
| `markupSelection` | PageView | `app/pageview.h` | Marks up the selected text (Highlight / Underline / StrikeOut / Squig… |
| `newProps` | PageView | `app/pageview.h` | Properties of a new annotation made with tool `t`: the Properties pan… |
| `note` | easypdf-cli | `cli/main.cpp` | sticky-note annotation |
| `note` | easypdf::perf | `core/easypdf/perflog.h` | A step measured by hand (start from nowUs()), e.g. from opening to th… |
| `rect` | easypdf-cli | `cli/main.cpp` |  |
| `refreshComments` | Sidebar | `app/sidebar.h` | Comments of one page after an edit (-1 = all). |
| `removeAnnotation` | Document | `core/easypdf/document.h` |  |
| `removeStampTemplate` | easypdf | `core/easypdf/annotprops.h` | Same, true only for TemplateStatus::Ok (protected templates: only whe… |
| `saveStampTemplate` | easypdf | `core/easypdf/annotprops.h` | Saves (replaces) a template with a new id; `password` empty: no passw… |
| `saveStampTemplate` | easypdf | `core/easypdf/annotprops.h` | Saves (replaces) a template with a new id; `password` empty: no passw… |
| `SealRequest` | (全局) | `app/signdialogs.h` | Asks for a certificate (Windows store / smart card, or a .pfx/.p12 fi… |
| `selectAnnotation` | PageView | `app/pageview.h` | index from Document::annotationAt |
| `selectedAnnotIndex` | PageView | `app/pageview.h` | ---- Annotation selection (0.5, Properties panel). |
| `selectedAnnotPage` | PageView | `app/pageview.h` | ---- Annotation selection (0.5, Properties panel). |
| `selectedAnnotRect` | PageView | `app/pageview.h` | ---- Annotation selection (0.5, Properties panel). |
| `SelFrame` | (全局) | `app/pageview.h` | What the selection handles act on (0.7.1), in page space: an annotati… |
| `set-annot` | easypdf-cli | `cli/main.cpp` | change them (e.g. color=#0000ff rotation=15) |
| `setAnnotationContents` | Document | `core/easypdf/document.h` |  |
| `setAnnotationLocked` | Document | `core/easypdf/document.h` | F Locked (0.7.1) |
| `setAnnotColor` | PageView | `app/pageview.h` |  |
| `setAnnotProps` | Document | `core/easypdf/document.h` | Editable properties (0.5, see annotprops.h). annotProps returns false… |
| `setLinkRect` | Document | `core/easypdf/document.h` | moves / resizes a link (0.7.1) |
| `setSelectedAnnotationLocked` | PageView | `app/pageview.h` | Locks / unlocks the selected annotation (0.7.1); a locked one can't b… |
| `setSelectedAnnotationRect` | PageView | `app/pageview.h` | Moves / resizes the selected annotation (drag on it or its corner han… |
| `setStrokeWidth` | PageView | `app/pageview.h` |  |
| `showAnnotation` | PropertyPanel | `app/propertypanel.h` | Targets. showAnnotation reads the properties through Hooks::get. |
| `showNothing` | PropertyPanel | `app/propertypanel.h` | Targets. showAnnotation reads the properties through Hooks::get. |
| `showToolDefaults` | PropertyPanel | `app/propertypanel.h` | Targets. showAnnotation reads the properties through Hooks::get. |
| `stamp` | easypdf-cli | `cli/main.cpp` |  |
| `StampShape` | easypdf | `core/easypdf/annotprops.h` |  |
| `StampTemplateInfo` | easypdf | `core/easypdf/annotprops.h` | What a template's file says without opening it (not authenticated: fo… |
| `stampTemplateInfo` | easypdf | `core/easypdf/annotprops.h` | What a template's file says without opening it (not authenticated: fo… |
| `stampTemplateName` | easypdf | `core/easypdf/annotprops.h` | The name a template saved as `name` is listed under (characters a fil… |
| `stampTemplateNames` | easypdf | `core/easypdf/annotprops.h` | Saves (replaces) a template with a new id; `password` empty: no passw… |
| `textbox` | easypdf-cli | `cli/main.cpp` |  |
| `unlockedStampTemplateCount` | easypdf | `core/easypdf/annotprops.h` | Forgets every password given in this session (also done at exit). |

### 文字（68）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `add-text` | easypdf-cli | `cli/main.cpp` |  |
| `addText` | Document | `core/easypdf/document.h` | fontFile empty: standard Helvetica (Latin only). |
| `addText` | FormDialog | `app/dialogs.h` |  |
| `addTextLayer` | easypdf | `core/easypdf/structure.h` | Adds the words as invisible text (render mode 3) so the pages become… |
| `charCount` | Document | `core/easypdf/document.h` |  |
| `charIndexAt` | Document | `core/easypdf/document.h` |  |
| `clearSearch` | PageView | `app/pageview.h` | Search highlighting |
| `clearSelection` | PageView | `app/pageview.h` |  |
| `compare` | easypdf-cli | `cli/main.cpp` | text diff (+/-); exit 0 identical, 1 different |
| `compareText` | easypdf | `core/easypdf/document.h` | Line-based text comparison of two documents. |
| `edit-text` | easypdf-cli | `cli/main.cpp` | replace the text of a text object |
| `editSelectedObjectText` | PageView | `app/pageview.h` | asks for the new text of the selected text object |
| `fingerprintText` | easypdf | `core/easypdf/sealauth.h` | "AB12 CD34 ..." (upper case, groups of 4) for showing a thumbprint to… |
| `focusText` | PropertyPanel | `app/propertypanel.h` | new text box / stamp / note: type to replace |
| `hasSelection` | PageView | `app/pageview.h` |  |
| `isAddedText` | Document | `core/easypdf/document.h` | A text object added with addText (marked in the content; 0.7.1). |
| `isLatin` | PageView | `app/pageview.h` | True when the built-in Helvetica can show `s` (Latin-1 only); otherwi… |
| `isTrueTypeFont` | PropertyPanel | `app/propertypanel.h` | a font file the core can embed |
| `measureText` | ruler | `app/ruler.h` | "12.3 pt 4.3 mm 0.17 in", the ruler unit first (Measure tool). |
| `ocr` | easypdf-cli | `cli/main.cpp` |  |
| `ocrAvailable` | easypdf | `core/easypdf/ocr.h` | the plugin folder is present (does not load it) |
| `ocrDialog` | (全局) | `app/ocrdialogs.h` | Asks for pages, language, resolution and whether pages with text are… |
| `ocrLanguages` | easypdf | `core/easypdf/ocr.h` | Languages of the installed plugin, e.g. "zh,en"; loads the plugin. ""… |
| `ocrModelDir` | easypdf | `core/easypdf/ocr.h` | Folder of an installed model pack, "" when it is not there (does not… |
| `OcrOptions` | easypdf | `core/easypdf/ocr.h` |  |
| `OcrPageResult` | easypdf | `core/easypdf/ocr.h` |  |
| `ocrPages` | easypdf | `core/easypdf/ocr.h` | Recognise + add an invisible text layer. |
| `ocrPluginCheck` | (全局) | `app/ocrdialogs.h` | True when the OCR plugin folder is installed. |
| `ocrRecognize` | easypdf | `core/easypdf/ocr.h` | Renders the pages to grey at opt.dpi and recognises them. |
| `OcrReport` | easypdf | `core/easypdf/ocr.h` |  |
| `ocrResultText` | easypdf | `core/easypdf/ocr.h` | Plain text of the results: words joined by spaces, one line per text… |
| `ocrTextDialog` | (全局) | `app/ocrdialogs.h` | Same choices, but shows the recognised text in a window (copy / save… |
| `ocrTextLayer` | easypdf | `core/easypdf/ocr.h` | Text-layer words (addTextLayer) for the results. |
| `OcrWord` | easypdf | `core/easypdf/ocr.h` | One recognised word, page space. |
| `pageHasText` | easypdf | `core/easypdf/ocr.h` | True when the page has extractable text (other than white space). |
| `pageText` | Document | `core/easypdf/document.h` |  |
| `placeAt` | PageView | `app/pageview.h` | Note, Text, TextBox and Stamp tools: asks for the text and places it… |
| `pluginMissingText` | (全局) | `app/dialogs.h` | For a missing plugin `id`: `what` (e.g. "The OCR plugin is not instal… |
| `pluginSearchDirs` | easypdf | `core/easypdf/plugins.h` | Folders searched, in order: $EASYPDF_PLUGIN_PATH (';' or ':' separate… |
| `reloadIfOverBudget` | Document | `core/easypdf/document.h` | Reloads when overParseBudget(). |
| `reset` | TextSearch | `app/pageview.h` |  |
| `rowText` | ToolsPanel | `app/toolspanel.h` | The rows shown now: the tools, or the actions of the open tool. |
| `sealStatusText` | easypdf | `core/easypdf/sealauth.h` | short English message (CLI, logs) |
| `search` | Document | `core/easypdf/document.h` |  |
| `search` | easypdf-cli | `cli/main.cpp` | find text |
| `SearchHit` | easypdf | `core/easypdf/document.h` |  |
| `selectedText` | PageView | `app/pageview.h` |  |
| `selectionChanged` | PageView | `app/pageview.h` | [信号] |
| `selectionFrame` | PageView | `app/pageview.h` |  |
| `selectionPage` | PageView | `app/pageview.h` |  |
| `setCjkFont` | PageView | `app/pageview.h` |  |
| `setCjkFont` | PropertyPanel | `app/propertypanel.h` | used when the text needs it and no font is chosen |
| `setSearchHits` | PageView | `app/pageview.h` | Search highlighting |
| `setSelectedObjectText` | PageView | `app/pageview.h` | Edit Object tool: the selected page object. |
| `setTextObjectText` | Document | `core/easypdf/document.h` | Replace the text of a text object. |
| `step` | TextSearch | `app/pageview.h` | A new search starts at the first hit on or after `fromPage`. |
| `templateStatusText` | easypdf | `core/easypdf/annotprops.h` | The status as a short English message (for the CLI and logs). |
| `text` | easypdf-cli | `cli/main.cpp` | extract text |
| `TextDiffLine` | easypdf | `core/easypdf/document.h` | Line-based text comparison of two documents. |
| `TextLayerPage` | easypdf | `core/easypdf/structure.h` |  |
| `TextLayerWord` | easypdf | `core/easypdf/structure.h` | One word of a text layer: its text and where it sits on the page. |
| `textPage` | Document | `core/easypdf/document.h` | cached text page |
| `textRange` | Document | `core/easypdf/document.h` |  |
| `textRects` | Document | `core/easypdf/document.h` |  |
| `TextSearch` | (全局) | `app/pageview.h` | Find-bar state. |
| `utf16ToUtf8` | easypdf | `core/easypdf/document.h` | UTF helpers |
| `utf16ToUtf8` | easypdf | `core/easypdf/document.h` | UTF helpers |
| `utf8ToUtf16` | easypdf | `core/easypdf/document.h` | UTF helpers |

### 表单（41）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `add-field` | easypdf-cli | `cli/main.cpp` |  |
| `addCheck` | FormDialog | `app/dialogs.h` |  |
| `addFormField` | easypdf | `core/easypdf/structure.h` |  |
| `AnnotField` | easypdf | `core/easypdf/annotprops.h` | Which fields apply to an annotation (AnnotProps::fields). |
| `canReload` | Document | `core/easypdf/document.h` | Opened from a file or bytes and not touched since: no editing call, n… |
| `exportFormXfdf` | Document | `core/easypdf/document.h` | Form data exchange (XFDF). |
| `fields` | easypdf-cli | `cli/main.cpp` | list form fields |
| `fieldShown` | PropertyPanel | `app/propertypanel.h` | every bit of `field` has a visible row |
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
| `peer` | PageView | `app/pageview.h` | Split view: the other view on the same document. |
| `readSignatures` | easypdf | `core/easypdf/signature.h` | Lists the signature fields that hold a signature, in the order of the… |
| `recoveryBytes` | Document | `core/easypdf/document.h` | 0.7.9 (auto-save): the document as it is now, for a recovery copy. |
| `removeXfa` | easypdf | `core/easypdf/xfa.h` | Removes the XFA part (and NeedsRendering), leaving a plain AcroForm d… |
| `resetForm` | Document | `core/easypdf/document.h` | clears text fields; returns count |
| `run` | FormDialog | `app/dialogs.h` | adds OK / Cancel and shows the dialog modally; true when accepted |
| `setFormFieldValue` | Document | `core/easypdf/document.h` | text fields |
| `setPeer` | PageView | `app/pageview.h` | Split view: the other view on the same document. |
| `syncXfaData` | easypdf | `core/easypdf/xfa.h` | Writes the AcroForm field values into the datasets packet (static XFA… |
| `toolFields` | PropertyPanel | `app/propertypanel.h` | Creation-tool defaults, kept in the settings INI ("annotDefaults/<Too… |
| `typingInForm` | PageView | `app/pageview.h` | a form field has the focus |
| `xfa-info` | easypdf-cli | `cli/main.cpp` | XFA type, packets, AcroForm fields |
| `xfaNotice` | (全局) | `app/convertdialogs.h` | One line for an info bar when doc is an XFA form, "" otherwise (cheap… |

### 结构/标签/书签（57）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `aboutToModify` | Sidebar | `app/sidebar.h` | [信号] attachments: take an undo snapshot |
| `addAttachment` | Document | `core/easypdf/document.h` |  |
| `addAttachment` | Sidebar | `app/sidebar.h` | Embeds a file: undo snapshot + modified() only on success. |
| `addBookmark` | Sidebar | `app/sidebar.h` | Bookmark editing without dialogs (the context menu prompts, then call… |
| `appendHeadingScan` | easypdf | `core/easypdf/structure.h` | progress(done, end - first); false stops it (returns false). |
| `attachmentData` | Document | `core/easypdf/document.h` |  |
| `AttachmentInfo` | easypdf | `core/easypdf/document.h` |  |
| `attachments` | Document | `core/easypdf/document.h` |  |
| `attachments` | easypdf-cli | `cli/main.cpp` | list embedded files |
| `autotag` | easypdf | `core/easypdf/structure.h` |  |
| `autotag` | easypdf-cli | `cli/main.cpp` | make a tagged PDF |
| `AutotagOptions` | easypdf | `core/easypdf/structure.h` |  |
| `AutotagReport` | easypdf | `core/easypdf/structure.h` |  |
| `bookmarkPage` | Document | `core/easypdf/document.h` | The page a bookmark (OutlineNode::handle) goes to, -1 = none. 0.7.6:… |
| `bookmarks-auto` | easypdf-cli | `cli/main.cpp` | bookmarks from headings |
| `bookmarks-set` | easypdf-cli | `cli/main.cpp` | bookmarks from lines "level<TAB>page<TAB>title" |
| `bookmarkTree` | Sidebar | `app/sidebar.h` | filled on first use (the tab shows, an edit, this call) |
| `decodeHeadingScan` | easypdf | `core/easypdf/structure.h` | progress(done, end - first); false stops it (returns false). |
| `deleteBookmark` | Sidebar | `app/sidebar.h` | Bookmark editing without dialogs (the context menu prompts, then call… |
| `detectHeadings` | easypdf | `core/easypdf/structure.h` | Find heading lines (larger font than the body text) and nest them by… |
| `editOutline` | easypdf | `core/easypdf/structure.h` | Edit one bookmark in place; every other item keeps its action and att… |
| `encodeHeadingScan` | easypdf | `core/easypdf/structure.h` | progress(done, end - first); false stops it (returns false). |
| `finishHeadings` | easypdf | `core/easypdf/structure.h` | progress(done, end - first); false stops it (returns false). |
| `freeAttachmentName` | Sidebar | `app/sidebar.h` | `name` when no attachment uses it, otherwise "name (2).ext", "name (3… |
| `hasStructureSupport` | easypdf | `core/easypdf/structure.h` | True when the library was built with qpdf (all functions below need i… |
| `heading-scan` | easypdf-cli | `cli/main.cpp` | one block of pages for the app's Auto Bookmarks (binary output) |
| `HeadingScan` | easypdf | `core/easypdf/structure.h` | The same in parts (0.7.7): pages [first, end) are scanned into a Head… |
| `isTagged` | Document | `core/easypdf/document.h` | the catalog marks the document as tagged (cheap, no tree walk) |
| `Line` | HeadingScan | `core/easypdf/structure.h` | a line that may be a heading: short, with a letter, not too small |
| `measureLabel` | PageView | `app/pageview.h` |  |
| `metadata` | Document | `core/easypdf/document.h` | Title, Author, Subject, Keywords, Creator, Producer |
| `modified` | Sidebar | `app/sidebar.h` | [信号] attachments changed |
| `Op` | OutlineEdit | `core/easypdf/structure.h` |  |
| `outline` | Document | `core/easypdf/document.h` | the whole tree (reads every bookmark) |
| `outlineChildHandles` | Document | `core/easypdf/document.h` | Handles of the bookmarks under `parent` (nullptr = top level), in ord… |
| `outlineChildren` | Document | `core/easypdf/document.h` | nullptr = top |
| `OutlineEdit` | easypdf | `core/easypdf/structure.h` | Edit one bookmark in place; every other item keeps its action and att… |
| `outlineEdited` | Sidebar | `app/sidebar.h` | [信号] apply takeBookmarkEdits() to the document |
| `OutlineItem` | easypdf | `core/easypdf/document.h` |  |
| `outlineItems` | Sidebar | `app/sidebar.h` | Bookmarks as shown in the tree (after Add / Rename / Delete); loads e… |
| `OutlineNode` | easypdf | `core/easypdf/document.h` | One level of the bookmark tree, read on demand (big files can have 10… |
| `page-labels` | easypdf-cli | `cli/main.cpp` | e.g. "1:r,5:D" (page:style[:prefix[:first]]) |
| `pageLabel` | Document | `core/easypdf/document.h` | "" when the document defines no page labels |
| `PageLabelRange` | easypdf | `core/easypdf/structure.h` |  |
| `parsedBytes` | Document | `core/easypdf/document.h` | PDFium keeps every object it has parsed (page content, images, fonts)… |
| `parsePageLabelSpec` | easypdf | `core/easypdf/structure.h` | Parse "1:r,5:D" or "1:D:A-" (page:style[:prefix[:first]] separated by… |
| `readTags` | easypdf | `core/easypdf/structure.h` | Read back the structure tree of a page (via PDFium): element types in… |
| `refreshAttachments` | Sidebar | `app/sidebar.h` |  |
| `removeAttachment` | Document | `core/easypdf/document.h` |  |
| `renameBookmark` | Sidebar | `app/sidebar.h` | Bookmark editing without dialogs (the context menu prompts, then call… |
| `scanHeadings` | easypdf | `core/easypdf/structure.h` | progress(done, end - first); false stops it (returns false). |
| `setMetadata` | easypdf | `core/easypdf/structure.h` | Keys: Title, Author, Subject, Keywords, Creator, Producer. |
| `setPageLabels` | easypdf | `core/easypdf/structure.h` |  |
| `TagNode` | easypdf | `core/easypdf/structure.h` | Read back the structure tree of a page (via PDFium): element types in… |
| `tags` | easypdf-cli | `cli/main.cpp` | show the structure tree |
| `takeBookmarkEdits` | Sidebar | `app/sidebar.h` | Edits made since the last call, oldest first, for easypdf::editOutlin… |
| `writeOutline` | easypdf | `core/easypdf/structure.h` | Replace the outline; an empty list removes it. |

### 安全/加密（43）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `addRedactMark` | PageView | `app/pageview.h` | Redaction marks: collected with the Redact tool (or search), applied… |
| `addRedactMarks` | PageView | `app/pageview.h` | Redaction marks: collected with the Redact tool (or search), applied… |
| `applyRedactions` | PageView | `app/pageview.h` | objects removed or changed, -1 on failure |
| `changeStampTemplatePassword` | easypdf | `core/easypdf/annotprops.h` | Sets, changes (`oldPassword` must be right, even when unlocked) or, w… |
| `clearRedactions` | PageView | `app/pageview.h` |  |
| `createProtectedSeal` | easypdf | `core/easypdf/sealauth.h` | Encrypts to the authorised certificates, signs with the administrator… |
| `decrypt` | easypdf-cli | `cli/main.cpp` | remove password |
| `encrypt` | easypdf-cli | `cli/main.cpp` |  |
| `isEncrypted` | Document | `core/easypdf/document.h` |  |
| `LaterChanges` | easypdf | `core/easypdf/signature.h` | Every object that a later incremental update adds or changes is exami… |
| `loadSealCert` | easypdf | `core/easypdf/sealauth.h` | A certificate from a file: .cer/.crt/.der (DER or PEM) directly; .pfx… |
| `openProtectedSeal` | easypdf | `core/easypdf/sealauth.h` | Checks the administrator signature and trust, the validity (against t… |
| `password` | Document | `core/easypdf/document.h` |  |
| `redact` | Document | `core/easypdf/document.h` | Redaction: permanently removes text, paths and annotations under the… |
| `redact` | easypdf-cli | `cli/main.cpp` |  |
| `redactionCount` | PageView | `app/pageview.h` |  |
| `redactSelection` | PageView | `app/pageview.h` | marks the selected text for redaction (applied later) |
| `releaseFile` | Document | `core/easypdf/document.h` | Call before anything writes `path`: every open document streamed from… |
| `removeRedactMarks` | PageView | `app/pageview.h` | Takes back marks added by addRedactMarks (one equal mark per rect; ot… |
| `sanitize` | easypdf | `core/easypdf/structure.h` |  |
| `sanitize` | easypdf-cli | `cli/main.cpp` |  |
| `SanitizeOptions` | easypdf | `core/easypdf/structure.h` |  |
| `SanitizeReport` | easypdf | `core/easypdf/structure.h` |  |
| `saveWithQpdf` | Document | `core/easypdf/document.h` |  |
| `sealDecrypt` | easypdf | `core/easypdf/signature.h` | The OS may ask for the key's PIN / Windows Hello here. *out is wiped… |
| `sealEncryptTo` | easypdf | `core/easypdf/signature.h` | Bits of the functions the plugin has (loads it; 0 without the plugin). |
| `SealKeyFunction` | easypdf | `core/easypdf/signature.h` | ------------------------------------------------------------ 0.7 key… |
| `sealSign` | easypdf | `core/easypdf/signature.h` | Detached CMS over `data` with the plugin's sign() (SHA-256). |
| `SealUse` | (全局) | `app/sealdialogs.h` | A confirmed use: what stamping and signing it needs. |
| `setSignApiForTests` | easypdf | `core/easypdf/signature.h` | Tests only: use this EpSignApi instead of the plugin (nullptr: the pl… |
| `sign` | easypdf-cli | `cli/main.cpp` |  |
| `signatureCount` | Document | `core/easypdf/document.h` | signature fields with a value (cheap: PDFium only) |
| `SignatureInfo` | easypdf | `core/easypdf/signature.h` |  |
| `SignatureStatus` | easypdf | `core/easypdf/signature.h` |  |
| `signatureStatusName` | easypdf | `core/easypdf/signature.h` | "valid", "invalid", ... |
| `signDocumentDialog` | (全局) | `app/signdialogs.h` | seal != nullptr: stamp and sign (no appearance options; page and rect… |
| `SignOptions` | easypdf | `core/easypdf/signature.h` |  |
| `signPdf` | easypdf | `core/easypdf/signature.h` | Signs `in` (the bytes of a saved, unencrypted PDF) and appends the si… |
| `signPluginAvailable` | easypdf | `core/easypdf/signature.h` | True when the "sign" plugin is present (does not load it). |
| `stamp-sign` | easypdf-cli | `cli/main.cpp` |  |
| `TemplateStatus` | easypdf | `core/easypdf/annotprops.h` | Stamp templates (0.6): one file per template in `dir` (the app's sett… |
| `total` | SanitizeReport | `core/easypdf/structure.h` |  |
| `xfaInfo` | easypdf | `core/easypdf/xfa.h` | Full report (qpdf). |

### 渲染（24）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `deviceToPage` | Document | `core/easypdf/document.h` | Device <-> page coordinates for a page rendered at `scale` with its t… |
| `FitMode` | PageView | `app/pageview.h` |  |
| `fitMode` | PageView | `app/pageview.h` |  |
| `invalidateAll` | PageView | `app/pageview.h` |  |
| `invalidatePage` | PageView | `app/pageview.h` |  |
| `notePaintAfter` | PageView | `app/pageview.h` | Performance log: note how long after `startUs` (perf::nowUs()) the ne… |
| `pageRectInViewport` | PageView | `app/pageview.h` |  |
| `pageToDevice` | Document | `core/easypdf/document.h` | Device <-> page coordinates for a page rendered at `scale` with its t… |
| `PageView` | (全局) | `app/pageview.h` |  |
| `paintPages` | PageView | `app/pageview.h` | [受保护] |
| `refreshThumbnail` | Sidebar | `app/sidebar.h` | -1 = all |
| `render` | easypdf-cli | `cli/main.cpp` | render one page |
| `renderedThumbnailCount` | Sidebar | `app/sidebar.h` | thumbnails not placeholders |
| `renderPage` | Document | `core/easypdf/document.h` |  |
| `renderThumbnail` | Document | `core/easypdf/document.h` | leaves the page cache as it was |
| `setZoom` | PageView | `app/pageview.h` |  |
| `toViewport` | PageView | `app/pageview.h` |  |
| `toViewport` | PageView | `app/pageview.h` |  |
| `watch` | starttrace | `app/starttrace.h` | Watches paint events (only while tracing): records "first paint" of `… |
| `xfaLayoutDialog` | (全局) | `app/convertdialogs.h` | Lays a dynamic XFA form out with the "xfa" plugin into a static PDF (… |
| `zoom` | PageView | `app/pageview.h` |  |
| `zoomChanged` | PageView | `app/pageview.h` | [信号] |
| `zoomIn` | PageView | `app/pageview.h` |  |
| `zoomOut` | PageView | `app/pageview.h` |  |

### 导出/转换（24）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `applyTransform` | easypdf | `core/easypdf/structure.h` | Serialise `doc`, run `fn`, and open the result. |
| `clone` | Document | `core/easypdf/document.h` | via save+reload (used for undo snapshots) |
| `compress` | easypdf-cli | `cli/main.cpp` | recompress streams, object streams |
| `convert` | easypdf-cli | `cli/main.cpp` |  |
| `convertFile` | easypdf | `core/easypdf/convert.h` | Converts `in` to `out`. progress(done, total) is called during long w… |
| `convertToPdfDialog` | (全局) | `app/convertdialogs.h` | Asks for an Office / WPS / OpenDocument file and a PDF name, converts… |
| `exportOfficeDialog` | (全局) | `app/convertdialogs.h` | Exports the PDF file at pdfPath (as saved on disk) to DOCX, XLSX, PPT… |
| `exportXfaData` | easypdf | `core/easypdf/xfa.h` | The datasets packet (<xfa:datasets>...</xfa:datasets>), i.e. the form… |
| `img2pdf` | easypdf-cli | `cli/main.cpp` | images to PDF |
| `needsFullSave` | Document | `core/easypdf/document.h` |  |
| `officePluginAvailable` | easypdf | `core/easypdf/convert.h` | file check only; nothing is loaded |
| `openMemory` | Document | `core/easypdf/document.h` | Linux / macOS stream every file; Windows reads files under 32 MB into… |
| `releaseFreeMemory` | easypdf | `core/easypdf/document.h` | Hands freed heap memory back to the system (glibc malloc_trim, Window… |
| `requireFullSave` | Document | `core/easypdf/document.h` | set by redact(); for other destructive ops |
| `save` | Document | `core/easypdf/document.h` | `incremental` is ignored (a full rewrite is done) once needsFullSave(… |
| `saveToMemory` | Document | `core/easypdf/document.h` | `incremental` is ignored (a full rewrite is done) once needsFullSave(… |
| `saveToolDefaults` | PropertyPanel | `app/propertypanel.h` | Creation-tool defaults, kept in the settings INI ("annotDefaults/<Too… |
| `scheduleMemoryRelease` | PageView | `app/pageview.h` |  |
| `sealCreateKey` | easypdf | `core/easypdf/signature.h` | New non-exportable key + self-signed certificate "CN=<commonName>" (w… |
| `Transform` | easypdf | `core/easypdf/structure.h` | Serialise `doc`, run `fn`, and open the result. |
| `write` | RecoveryStore | `app/autosave.h` | Writes the copy in the background; an empty c.file gets a new name. |
| `WriteOptions` | Document | `core/easypdf/document.h` |  |
| `xfa-export-data` | easypdf-cli | `cli/main.cpp` | save the form data (datasets packet) |
| `xfaExportDataDialog` | (全局) | `app/convertdialogs.h` | Saves the XFA form data (datasets XML) of the PDF at pdfPath. |

### 其他（268）

| 名称 | 所属 | 文件 | 说明 |
|---|---|---|---|
| `aboutToModify` | PageView | `app/pageview.h` | [信号] take an undo snapshot now |
| `activate` | ToolsPanel | `app/toolspanel.h` | what a click on the row does |
| `addUnitActions` | ruler | `app/ruler.h` | The unit choices as radio items (the ruler's context menu, View > Rul… |
| `adopt` | RecoveryStore | `app/autosave.h` | a left-over copy becomes this run's |
| `appendSealLog` | easypdf | `core/easypdf/seallog.h` | Appends one line. |
| `apply` | ruler | `app/ruler.h` |  |
| `apply` | theme | `app/theme.h` | Apply (or re-apply at runtime) the light or dark look. |
| `applyPendingPluginChanges` | easypdf::store | `core/easypdf/pluginstore.h` | Finishes changes that waited for a restart. |
| `Archive` | easypdf::store | `core/easypdf/pluginstore.h` | One downloadable archive of a plugin (the XFA plugin has two: the plu… |
| `attach` | easypdf-cli | `cli/main.cpp` | embed a file |
| `attach` | ruler | `app/ruler.h` | Adds rulers to `v` (once), removes them; apply() attaches when enable… |
| `attachTo` | DocTabBar | `app/doctabs.h` | Puts the bar into `strip` (a toolbar row above the main toolbar, obje… |
| `authorized` | SealSession | `core/easypdf/sealauth.h` | subject of the key used |
| `authorizedKeys` | easypdf | `core/easypdf/sealauth.h` | The keys the sign plugin lists that may open this seal (certIds), for… |
| `availablePluginIds` | easypdf | `core/easypdf/plugins.h` | Lists the plugins that are present without loading them (file names o… |
| `base32Decode` | easypdf | `core/easypdf/sealauth.h` | RFC 4648 Base32 (no padding); decoding ignores case, spaces, '-' and… |
| `base32Encode` | easypdf | `core/easypdf/sealauth.h` | RFC 4648 Base32 (no padding); decoding ignores case, spaces, '-' and… |
| `bates` | easypdf-cli | `cli/main.cpp` |  |
| `begin` | starttrace | `app/starttrace.h` | Call first thing in main(); returns whether tracing is on. |
| `busy` | RecoveryStore | `app/autosave.h` |  |
| `Bytes` | easypdf | `core/easypdf/structure.h` |  |
| `Bytes` | easypdf | `core/easypdf/xfa.h` |  |
| `bytes` | History | `core/easypdf/document.h` | held by undo and redo steps |
| `canRedo` | History | `core/easypdf/document.h` |  |
| `canUndo` | History | `core/easypdf/document.h` |  |
| `certs` | easypdf-cli | `cli/main.cpp` | certificates available for signing (store, tokens) |
| `certSubject` | easypdf | `core/easypdf/sealauth.h` | The subject of a DER certificate as "CN=..., O=..." (most specific fi… |
| `certThumbprint` | easypdf | `core/easypdf/sealauth.h` | ------------------------------------------------------------------ ce… |
| `checkSetupCode` | easypdf | `core/easypdf/sealauth.h` | Checks a code during set-up (the phone was scanned): *step = its time… |
| `clear` | History | `core/easypdf/document.h` |  |
| `closeButtonHovered` | DocTabBar | `app/doctabs.h` | the mouse is over that tab's close button |
| `closeTab` | MainWindow | `app/mainwindow.h` | asks to save a modified document; false = cancelled |
| `collapseRequested` | ToolsPanel | `app/toolspanel.h` | [信号] |
| `Color` | easypdf | `core/easypdf/document.h` |  |
| `commit` | easypdf::store | `core/easypdf/pluginstore.h` | Puts the unpacked plugin in place (writes `record`, the archives' has… |
| `commonName` | easypdf | `core/easypdf/signature.h` | Common name of a subject string ("CN=Alice 123, O=Example" -> "Alice… |
| `confirmed` | SealSession | `core/easypdf/sealauth.h` |  |
| `confirmSealUse` | easypdf | `core/easypdf/sealauth.h` | Accepts a TOTP code (±1 step, newer than any accepted before) or an u… |
| `contextMenuRequested` | PageView | `app/pageview.h` | [信号] Right click, Menu key or Shift+F10 (then at the selection, or th… |
| `conversionFormats` | easypdf | `core/easypdf/convert.h` | "from>to" pairs the plugin can do on this machine right now, e.g. "do… |
| `createNew` | Document | `core/easypdf/document.h` |  |
| `currentDoc` | MainWindow | `app/mainwindow.h` |  |
| `currentIndex` | MainWindow | `app/mainwindow.h` |  |
| `currentTab` | MainWindow | `app/mainwindow.h` | Tabs. Every action works on the current tab; plugin dialogs take *cur… |
| `currentTicks` | Ruler | `app/ruler.h` |  |
| `defaultTemplateDir` | PropertyPanel | `app/propertypanel.h` | settings folder + "/stamps" |
| `detach` | easypdf-cli | `cli/main.cpp` | save an embedded file |
| `detach` | ruler | `app/ruler.h` |  |
| `detachFromFile` | Document | `core/easypdf/document.h` | Reads the rest of the file into memory and closes it; later reads com… |
| `dir` | RecoveryStore | `app/autosave.h` |  |
| `diskReads` | Document | `core/easypdf/document.h` | of those, how many went to the file (the rest were cached) |
| `DiskState` | (全局) | `app/autosave.h` | Size and time of a file on disk: tells whether another program change… |
| `DocTabBar` | (全局) | `app/doctabs.h` |  |
| `Document` | easypdf | `core/easypdf/document.h` |  |
| `document` | PageView | `app/pageview.h` | keepPosition: stay where the view is (also across setDocument(nullptr… |
| `DocumentTab` | (全局) | `app/mainwindow.h` | One open PDF: everything that differs between tabs. |
| `download` | easypdf::store | `core/easypdf/pluginstore.h` |  |
| `EasyApplication` | (全局) | `app/engineguard.h` |  |
| `easypdfAppIcon` | (全局) | `app/appicon.h` |  |
| `enabled` | easypdf::perf | `core/easypdf/perflog.h` |  |
| `enabled` | ruler | `app/ruler.h` | Rulers shown ("rulers" in the settings, off by default). setEnabled o… |
| `enabled` | starttrace | `app/starttrace.h` |  |
| `endBurst` | PropertyPanel | `app/propertypanel.h` | the next edit starts a new undo step |
| `engineJobs` | easypdf | `core/easypdf/document.h` | PDFium is one library with global state, safe on one thread at a time. |
| `engineMutex` | easypdf | `core/easypdf/document.h` | PDFium is one library with global state, safe on one thread at a time. |
| `executableDir` | easypdf | `core/easypdf/plugins.h` | Path of the running executable's folder (UTF-8). |
| `fileExtension` | easypdf | `core/easypdf/convert.h` | Lower-case extension without the dot ("" when none). |
| `fileOpened` | starttrace | `app/starttrace.h` |  |
| `fileReads` | Document | `core/easypdf/document.h` | How many reads PDFium asked of the file so far (streamed documents; 0… |
| `fileSha256` | easypdf::store | `core/easypdf/pluginstore.h` |  |
| `fileVersion` | Document | `core/easypdf/document.h` |  |
| `finish` | starttrace | `app/starttrace.h` | writes the log file if not written yet |
| `formats` | easypdf-cli | `cli/main.cpp` | conversions available on this machine |
| `forwardOrListen` | instance | `app/instance.h` | Call once, after QApplication exists. |
| `fromFile` | Image | `core/easypdf/document.h` |  |
| `handle` | Document | `core/easypdf/document.h` | Low-level access |
| `height` | RectF | `core/easypdf/document.h` |  |
| `help` | easypdf-cli | `cli/main.cpp` |  |
| `History` | easypdf | `core/easypdf/document.h` | Snapshot-based undo/redo history, bounded by steps and by bytes (olde… |
| `Hooks` | PropertyPanel | `app/propertypanel.h` |  |
| `hostName` | easypdf | `core/easypdf/seallog.h` | this computer's name ("" if unknown) |
| `hotpCode` | easypdf | `core/easypdf/sealauth.h` | RFC 4226 HOTP / RFC 6238 TOTP (period 30 s). |
| `hoveredTab` | DocTabBar | `app/doctabs.h` | -1 = none |
| `iconDarkMode` | (全局) | `app/icons.h` |  |
| `iconNames` | (全局) | `app/icons.h` | Every icon name makeIcon() knows (handy for tests / icon sheets). |
| `Image` | easypdf | `core/easypdf/document.h` | 32-bit BGRA image, top-down rows. |
| `info` | SealSession | `core/easypdf/sealauth.h` |  |
| `info` | easypdf-cli | `cli/main.cpp` | document information, outline, labels, annotations |
| `initLibrary` | easypdf | `core/easypdf/document.h` | Initialises PDFium once for the process. |
| `installDir` | easypdf::store | `core/easypdf/pluginstore.h` | The plugins folder new plugins go to: the first EASYPDF_PLUGIN_PATH f… |
| `installedRecord` | easypdf::store | `core/easypdf/pluginstore.h` | What commit() recorded ("" for a plugin unpacked by hand), and the fo… |
| `installStyle` | theme | `app/theme.h` | Installs the application style. |
| `invertBrightness` | PageView | `app/pageview.h` | Night mode, in place; the rects in `keep` (pixels: photos, pictures)… |
| `isDark` | theme | `app/theme.h` | The scheme last passed to apply(). |
| `isNull` | Image | `core/easypdf/document.h` |  |
| `isStreamed` | Document | `core/easypdf/document.h` | still reads from its file (not detached) |
| `Kind` | SelFrame | `app/pageview.h` |  |
| `kindName` | PropertyPanel | `app/propertypanel.h` |  |
| `lastMeasurement` | PageView | `app/pageview.h` | Measure tool: last measured distance in points; label "12.3 pt 4.3 mm… |
| `leftovers` | RecoveryStore | `app/autosave.h` | Copies left by a run that ended without closing its documents. |
| `line` | easypdf-cli | `cli/main.cpp` |  |
| `LineEnd` | easypdf | `core/easypdf/annotprops.h` |  |
| `LineStyle` | easypdf | `core/easypdf/annotprops.h` |  |
| `listSigningCerts` | easypdf | `core/easypdf/signature.h` | Certificates the plugin can sign with (Windows certificate store "MY"… |
| `loadPlugin` | easypdf | `core/easypdf/plugins.h` | Loads plugin `id` once and returns its descriptor, or nullptr (error… |
| `lockedUntil` | SealSession | `core/easypdf/sealauth.h` | also set when open/confirm say LockedOut |
| `logPath` | easypdf::perf | `core/easypdf/perflog.h` |  |
| `look` | SealSession | `core/easypdf/sealauth.h` | templateId = the seal id |
| `MainWindow` | (全局) | `app/mainwindow.h` |  |
| `makeCloseButton` | DocTabBar | `app/doctabs.h` | A close button for a new tab (the caller connects clicked()). |
| `makeIcon` | (全局) | `app/icons.h` | Follows the global scheme set with setIconDarkMode() at paint time, s… |
| `makeIcon` | (全局) | `app/icons.h` | One colour for the whole glyph (the tools pane's coloured line icons)… |
| `makeIcon` | (全局) | `app/icons.h` | Always paints for the given scheme (dark = light strokes for dark bac… |
| `manifestName` | easypdf::store | `core/easypdf/pluginstore.h` | Name of the list in the release: EasyPdfEditor-<version>-plugins-<pla… |
| `mark` | starttrace | `app/starttrace.h` |  |
| `markEdited` | Document | `core/easypdf/document.h` | Something may have changed the document that this class does not see… |
| `marker` | Ruler | `app/ruler.h` | cursor position along the ruler, -1 = none |
| `meta` | easypdf-cli | `cli/main.cpp` | show or set Title/Author/Subject/Keywords/Creator/Producer |
| `Mode` | PropertyPanel | `app/propertypanel.h` |  |
| `mode` | PropertyPanel | `app/propertypanel.h` |  |
| `modified` | Document | `core/easypdf/document.h` |  |
| `name` | DocumentTab | `app/mainwindow.h` | file name, or "Untitled" |
| `needsCode` | SealSession | `core/easypdf/sealauth.h` | false within everyMinutes of the last code |
| `newProtectedSealDialog` | (全局) | `app/sealdialogs.h` | Makes a protected seal with the stamp `look`: name, validity, authori… |
| `NewSeal` | easypdf | `core/easypdf/sealauth.h` |  |
| `newSealSecrets` | easypdf | `core/easypdf/sealauth.h` | ------------------------------------------------------------------ cr… |
| `nightMode` | PageView | `app/pageview.h` | Display. |
| `normalized` | RectF | `core/easypdf/document.h` |  |
| `notify` | EasyApplication | `app/engineguard.h` |  |
| `nowUs` | easypdf::perf | `core/easypdf/perflog.h` | monotonic microseconds |
| `of` | DiskState | `app/autosave.h` |  |
| `of` | ruler | `app/ruler.h` | The rulers of `v` (nullptr when it has none). |
| `offerPlugin` | (全局) | `app/pluginmanager.h` | A feature needs plugin `id` and it is missing: says `what`, offers to… |
| `offerRecovery` | MainWindow | `app/mainwindow.h` | at start: asks about copies a crashed run left behind (autosave.cpp) |
| `open` | Document | `core/easypdf/document.h` | Linux / macOS stream every file; Windows reads files under 32 MB into… |
| `openFile` | MainWindow | `app/mainwindow.h` | Opens `path` in a new tab, or shows its tab when it is already open. |
| `openFiles` | MainWindow | `app/mainwindow.h` | one tab each; waits while a dialog is open |
| `openTool` | ToolsPanel | `app/toolspanel.h` | -1 = the list of all tools |
| `orientation` | Ruler | `app/ruler.h` |  |
| `osUserName` | easypdf | `core/easypdf/seallog.h` | the signed-in user's name ("" if unknown) |
| `otpauthUri` | easypdf | `core/easypdf/sealauth.h` | otpauth://totp/EasyPdf%20Seal:<name>?secret=...&issuer=EasyPdf&digits… |
| `OtpHash` | easypdf | `core/easypdf/sealauth.h` | ------------------------------------------------------------------ on… |
| `overParseBudget` | Document | `core/easypdf/document.h` | parsedBytes() above the budget and canReload() |
| `parseBudget` | Document | `core/easypdf/document.h` | Process-wide budget for parsedBytes() (0 = never reload, the default;… |
| `parseManifest` | easypdf::store | `core/easypdf/pluginstore.h` | Lines "plugin file size sha256" (blank lines and # comments skipped);… |
| `pendingRestart` | easypdf::store | `core/easypdf/pluginstore.h` |  |
| `pluginAvailable` | easypdf | `core/easypdf/plugins.h` | Lists the plugins that are present without loading them (file names o… |
| `pluginHost` | easypdf | `core/easypdf/plugins.h` | Host block handed to the plugin (log/progress may be set by the calle… |
| `PluginInfo` | easypdf | `core/easypdf/plugins.h` |  |
| `pluginLoaded` | easypdf | `core/easypdf/plugins.h` | loadPlugin() succeeded in this process |
| `pluginManagerDialog` | (全局) | `app/pluginmanager.h` | Shows the window. |
| `PluginPackage` | easypdf | `core/easypdf/plugins.h` | How to add a missing plugin: unpack `archive` (its download's file na… |
| `pluginPackage` | easypdf | `core/easypdf/plugins.h` | How to add a missing plugin: unpack `archive` (its download's file na… |
| `PointF` | easypdf | `core/easypdf/document.h` |  |
| `pointsPerUnit` | ruler | `app/ruler.h` |  |
| `Progress` | easypdf::store | `core/easypdf/pluginstore.h` | Downloads `url` to `path` (https, or http only to 127.0.0.1 for tests… |
| `PropertyPanel` | (全局) | `app/propertypanel.h` |  |
| `props` | PropertyPanel | `app/propertypanel.h` | Fills the widgets; only the fields in p.fields are shown. |
| `push` | History | `core/easypdf/document.h` | state *before* an edit |
| `read` | RecoveryStore | `app/autosave.h` | The document's bytes, joined with its file for `addedOnly`. |
| `readSealInfo` | easypdf | `core/easypdf/sealauth.h` | The clear part of a seal file (no key needed). verify: also check the… |
| `readSealLog` | easypdf | `core/easypdf/seallog.h` | Reads every line (oldest first) and checks the chain: *firstBad = ind… |
| `RecoveryCopy` | (全局) | `app/autosave.h` | Recovery copies of changed documents (0.7.9): what auto-save keeps so… |
| `RecoveryStore` | (全局) | `app/autosave.h` |  |
| `RectF` | easypdf | `core/easypdf/document.h` |  |
| `redo` | History | `core/easypdf/document.h` |  |
| `reload` | Document | `core/easypdf/document.h` | false (nothing changed) when !canReload() |
| `reloadCount` | Document | `core/easypdf/document.h` |  |
| `remove` | RecoveryStore | `app/autosave.h` | deletes the copy (if any) and clears the name |
| `remove` | easypdf::store | `core/easypdf/pluginstore.h` | Removes the plugin's folder from installDir() (or, when loaded on Win… |
| `rowCount` | ToolsPanel | `app/toolspanel.h` | The rows shown now: the tools, or the actions of the open tool. |
| `Ruler` | ruler | `app/ruler.h` | One strip. Paints from its view's layout (never the document), so it… |
| `savePng` | Image | `core/easypdf/document.h` |  |
| `Scope` | easypdf::perf | `core/easypdf/perflog.h` | One timed step; nested steps are indented under the step that runs th… |
| `seal-info` | easypdf-cli | `cli/main.cpp` | a protected seal: validity, administrator, authorised |
| `seal-log` | easypdf-cli | `cli/main.cpp` | list a usage log and check its chain (exit 3: changed) |
| `sealAdminsDir` | easypdf | `core/easypdf/sealauth.h` | dir>/admins |
| `SealCert` | easypdf | `core/easypdf/sealauth.h` | ------------------------------------------------------------------ ce… |
| `sealCertDer` | easypdf | `core/easypdf/signature.h` | Bits of the functions the plugin has (loads it; 0 without the plugin). |
| `sealCertOfKey` | easypdf | `core/easypdf/sealauth.h` | The certificate of a key the sign plugin lists (certId), or of a .pfx… |
| `sealFile` | easypdf | `core/easypdf/sealauth.h` | dir>/<name>.stamp, the seal's file as the template list names it |
| `sealIcon` | (全局) | `app/sealdialogs.h` | The shield-and-key mark of a protected seal in the template list. |
| `SealInfo` | easypdf | `core/easypdf/sealauth.h` | ------------------------------------------------------------------ re… |
| `sealKeyFunctions` | easypdf | `core/easypdf/signature.h` | Bits of the functions the plugin has (loads it; 0 without the plugin). |
| `SealLogEntry` | easypdf | `core/easypdf/seallog.h` |  |
| `sealLogPath` | (全局) | `app/signdialogs.h` | settings folder>/stamps/usage.log |
| `sealNameOfId` | easypdf | `core/easypdf/sealauth.h` | The name of the protected seal in `dir` with this id; "" if none. |
| `sealProblem` | (全局) | `app/sealdialogs.h` | In the UI language. lockedUntil: for LockedOut (Unix seconds). |
| `SealSecrets` | easypdf | `core/easypdf/sealauth.h` | ------------------------------------------------------------------ cr… |
| `SealSession` | easypdf | `core/easypdf/sealauth.h` | An opened protected seal. |
| `SealStatus` | easypdf | `core/easypdf/sealauth.h` | ------------------------------------------------------------------ st… |
| `sealToolTip` | (全局) | `app/sealdialogs.h` | Validity and authorised people, for the template list. |
| `sealVerifyWith` | easypdf | `core/easypdf/signature.h` | True when `cms` is a valid signature over `data` by exactly the certi… |
| `setCurrentIndex` | MainWindow | `app/mainwindow.h` |  |
| `setDocument` | PageView | `app/pageview.h` | keepPosition: stay where the view is (also across setDocument(nullptr… |
| `setDocument` | Sidebar | `app/sidebar.h` |  |
| `setEnabled` | easypdf::perf | `core/easypdf/perflog.h` |  |
| `setEnabled` | ruler | `app/ruler.h` | Rulers shown ("rulers" in the settings, off by default). setEnabled o… |
| `setHooks` | PropertyPanel | `app/propertypanel.h` |  |
| `setHover` | Ruler | `app/ruler.h` | The mouse over the viewport (viewport coordinates; outside = none): m… |
| `setIconDarkMode` | (全局) | `app/icons.h` | theme::apply() calls this |
| `setModified` | Document | `core/easypdf/document.h` |  |
| `setNightMode` | PageView | `app/pageview.h` | Display. |
| `setNightMode` | Sidebar | `app/sidebar.h` |  |
| `setParseBudget` | Document | `core/easypdf/document.h` | Process-wide budget for parsedBytes() (0 = never reload, the default;… |
| `setPrepare` | ToolsPanel | `app/toolspanel.h` | Asked before running a disabled action (e.g. no document is open yet)… |
| `setProps` | PropertyPanel | `app/propertypanel.h` | Fills the widgets; only the fields in p.fields are shown. |
| `setReceiver` | instance | `app/instance.h` | Receives the files handed over by later launches (queued, on the GUI… |
| `setRulerMargins` | PageView | `app/pageview.h` | Room for rulers along the top and left (ruler.h); 0 = none. |
| `setTemplateDir` | PropertyPanel | `app/propertypanel.h` |  |
| `setTool` | PageView | `app/pageview.h` |  |
| `setTools` | ToolsPanel | `app/toolspanel.h` |  |
| `setUnit` | ruler | `app/ruler.h` | Unit of all rulers and of the Measure readout ("rulerUnit" in the set… |
| `showAll` | ToolsPanel | `app/toolspanel.h` | back to the list of all tools |
| `showSealLogDialog` | (全局) | `app/signdialogs.h` | Lists the seal usage log (read only) and says whether its chain is in… |
| `showSignaturesDialog` | (全局) | `app/signdialogs.h` | Lists the signatures of the saved file (`path`, or the bytes the docu… |
| `shutdownLibrary` | easypdf | `core/easypdf/document.h` | Initialises PDFium once for the process. |
| `Sidebar` | (全局) | `app/sidebar.h` | Left panel: page thumbnails (drag to reorder), bookmarks (editable),… |
| `signingAvailable` | (全局) | `app/signdialogs.h` | True when the "sign" plugin is installed (cheap: looks for the file,… |
| `SigningCert` | easypdf | `core/easypdf/signature.h` |  |
| `SizeF` | easypdf | `core/easypdf/document.h` |  |
| `sourceBytes` | Document | `core/easypdf/document.h` | The bytes the document was opened from (unchanged by later edits). |
| `sourcePath` | Document | `core/easypdf/document.h` | The file open() was given ("" for openMemory / createNew). |
| `stagingDir` | easypdf::store | `core/easypdf/pluginstore.h` | Where the app unpacks a plugin before commit(): <installDir>/.easypdf… |
| `statusMessage` | PageView | `app/pageview.h` | [信号] |
| `stopListening` | instance | `app/instance.h` | Stops taking files from later launches (the event loop has ended): fr… |
| `streamsFrom` | Document | `core/easypdf/document.h` | same file (by identity, not name) |
| `systemPrefersDark` | theme | `app/theme.h` | True when the OS asks for dark mode (QStyleHints::colorScheme, Qt >=… |
| `tabAt` | MainWindow | `app/mainwindow.h` |  |
| `tabCount` | MainWindow | `app/mainwindow.h` |  |
| `takeFailure` | RecoveryStore | `app/autosave.h` | the last write failed (told once) |
| `targetIndex` | PropertyPanel | `app/propertypanel.h` |  |
| `targetTool` | PropertyPanel | `app/propertypanel.h` |  |
| `templateDir` | PropertyPanel | `app/propertypanel.h` |  |
| `templateProblem` | PropertyPanel | `app/propertypanel.h` | A template that did not open, in words for the user (0.6). |
| `Tick` | ruler | `app/ruler.h` |  |
| `toColor` | (全局) | `app/dialogs.h` |  |
| `Tool` | PageView | `app/pageview.h` |  |
| `Tool` | ToolsPanel | `app/toolspanel.h` |  |
| `tool` | PageView | `app/pageview.h` |  |
| `toolDefaults` | PropertyPanel | `app/propertypanel.h` | Creation-tool defaults, kept in the settings INI ("annotDefaults/<Too… |
| `tools` | ToolsPanel | `app/toolspanel.h` |  |
| `ToolsPanel` | (全局) | `app/toolspanel.h` |  |
| `totpCode` | easypdf | `core/easypdf/sealauth.h` | RFC 4226 HOTP / RFC 6238 TOTP (period 30 s). |
| `trustSealAdmin` | easypdf | `core/easypdf/sealauth.h` | Trusts an administrator certificate on this computer (after the user… |
| `unattach` | easypdf-cli | `cli/main.cpp` | remove an embedded file |
| `undo` | History | `core/easypdf/document.h` | `current` is the present state; returns the state to restore. |
| `undoSteps` | History | `core/easypdf/document.h` |  |
| `Unit` | ruler | `app/ruler.h` |  |
| `unit` | ruler | `app/ruler.h` | Unit of all rulers and of the Measure readout ("rulerUnit" in the set… |
| `united` | RectF | `core/easypdf/document.h` |  |
| `unitName` | ruler | `app/ruler.h` | translated: "Points", "Millimetres", ... |
| `unitSymbol` | ruler | `app/ruler.h` | "pt", "mm", "cm", "in" |
| `url` | easypdf::store | `core/easypdf/pluginstore.h` | "<base>/<file>" where base is $EASYPDF_PLUGIN_URL or this version's G… |
| `useProtectedSealDialog` | (全局) | `app/sealdialogs.h` | Picks the key (by itself when the plugin lists only one authorised ke… |
| `userPluginDir` | easypdf | `core/easypdf/plugins.h` | %LOCALAPPDATA%/EasyPdfEditor/plugins, ~/Library/Application Support/E… |
| `verify` | easypdf-cli | `cli/main.cpp` | check every signature; exit 0 when all are valid |
| `verifySignatures` | easypdf | `core/easypdf/signature.h` | readSignatures + cryptographic check through the plugin; fills status… |
| `version` | easypdf::store | `core/easypdf/pluginstore.h` | this build's version, e.g. "0.7.4" |
| `width` | RectF | `core/easypdf/document.h` |  |
| `xfa-drop` | easypdf-cli | `cli/main.cpp` | remove XFA, keep the AcroForm (static forms) |
| `xfa-sync` | easypdf-cli | `cli/main.cpp` | copy AcroForm values into the XFA data (static forms) |
| `xfaDataPath` | easypdf | `core/easypdf/xfa.h` | XFA field name -> data path of the normal binding: "form1[0].#subform… |
| `xfaEngineInstalled` | easypdf | `core/easypdf/xfa.h` | True when the plugin is present AND its XFA engine (PDFium V8 build,… |
| `XfaInfo` | easypdf | `core/easypdf/xfa.h` |  |
| `XfaKind` | easypdf | `core/easypdf/xfa.h` |  |
| `xfaKind` | easypdf | `core/easypdf/xfa.h` | Cheap check on an open document (PDFium's FPDF_GetFormType; no parsin… |
| `xfaPluginAvailable` | easypdf | `core/easypdf/xfa.h` |  |
