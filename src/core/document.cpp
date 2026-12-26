// EasyPdf Editor - core library implementation.
#include "easypdf/annotprops.h"
#include "easypdf/document.h"
#include "easypdf/perflog.h"
#include "fileio.h"
#include "internal.h"

#include <fpdf_annot.h>
#include <fpdf_catalog.h>
#include <fpdf_doc.h>
#include <fpdf_edit.h>
#include <fpdf_flatten.h>
#include <fpdf_formfill.h>
#include <fpdf_ppo.h>
#include <fpdf_save.h>
#include <fpdf_signature.h>
#include <fpdf_text.h>
#include <fpdfview.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cerrno>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <mutex>
#include <new>
#include <set>
#include <stdexcept>

#if defined(__GLIBC__)
#include <malloc.h>  // malloc_trim
#elif defined(__APPLE__)
#include <malloc/malloc.h>
#endif
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef EASYPDF_WITH_HARFBUZZ
#include <hb-ot.h>
#include <hb-subset.h>
#include <hb.h>
#endif

#ifdef EASYPDF_WITH_QPDF
#include <qpdf/QPDF.hh>
#include <qpdf/Pl_Flate.hh>
#include <qpdf/QPDFWriter.hh>
#endif

namespace easypdf {

std::recursive_mutex& engineMutex() {
  static std::recursive_mutex m;
  return m;
}
std::atomic<int>& engineJobs() {
  static std::atomic<int> n{0};
  return n;
}

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
RectF RectF::normalized() const {
  RectF r;
  r.left = std::min(left, right);
  r.right = std::max(left, right);
  r.bottom = std::min(top, bottom);
  r.top = std::max(top, bottom);
  return r;
}

RectF RectF::united(const RectF& o) const {
  RectF a = normalized(), b = o.normalized();
  return {std::min(a.left, b.left), std::max(a.top, b.top), std::max(a.right, b.right),
          std::min(a.bottom, b.bottom)};
}

std::u16string utf8ToUtf16(const std::string& s) {
  std::u16string out;
  out.reserve(s.size());
  size_t i = 0;
  while (i < s.size()) {
    uint32_t c = static_cast<unsigned char>(s[i]);
    int extra = 0;
    if (c < 0x80) {
      extra = 0;
    } else if ((c & 0xE0) == 0xC0) {
      c &= 0x1F;
      extra = 1;
    } else if ((c & 0xF0) == 0xE0) {
      c &= 0x0F;
      extra = 2;
    } else if ((c & 0xF8) == 0xF0) {
      c &= 0x07;
      extra = 3;
    } else {
      c = 0xFFFD;
    }
    ++i;
    for (int k = 0; k < extra; ++k, ++i) {
      if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
        c = 0xFFFD;
        break;
      }
      c = (c << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
    }
    if (c >= 0x10000) {
      c -= 0x10000;
      out.push_back(static_cast<char16_t>(0xD800 + (c >> 10)));
      out.push_back(static_cast<char16_t>(0xDC00 + (c & 0x3FF)));
    } else {
      out.push_back(static_cast<char16_t>(c));
    }
  }
  return out;
}

std::string utf16ToUtf8(const unsigned short* s, size_t len) {
  std::string out;
  out.reserve(len);
  for (size_t i = 0; i < len; ++i) {
    uint32_t c = s[i];
    if (c == 0) break;
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < len && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
      c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00);
      ++i;
    }
    if (c < 0x80) {
      out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (c >> 6)));
      out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
      out.push_back(static_cast<char>(0xE0 | (c >> 12)));
      out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | (c >> 18)));
      out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
  }
  return out;
}

std::string utf16ToUtf8(const std::u16string& s) {
  return utf16ToUtf8(reinterpret_cast<const unsigned short*>(s.data()), s.size());
}

FPDF_WIDESTRING wide(const std::u16string& s) {
  return reinterpret_cast<FPDF_WIDESTRING>(s.c_str());
}

bool isLatin1Text(const std::u16string& s) {
  for (char16_t c : s)
    if (c > 0xFF) return false;
  return true;
}

std::u16string readUtf16(const std::function<unsigned long(unsigned short*, unsigned long)>& get) {
  unsigned long bytes = get(nullptr, 0);
  if (bytes <= 2) return {};
  std::u16string buf(bytes / 2, u'\0');
  unsigned long got = get(reinterpret_cast<unsigned short*>(&buf[0]), bytes);
  if (got != bytes) return {};  // changed between the calls
  size_t n = buf.find(u'\0');
  if (n != std::u16string::npos) buf.resize(n);
  return buf;
}

bool parsePageRange(const std::string& spec, int pageCount, std::vector<int>* out) {
  out->clear();
  std::string s;
  for (char ch : spec)
    if (ch != ' ') s.push_back(ch);
  if (s.empty() || s == "all") {
    for (int i = 0; i < pageCount; ++i) out->push_back(i);
    return true;
  }
  size_t pos = 0;
  while (pos <= s.size()) {
    size_t comma = s.find(',', pos);
    std::string part = s.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
    if (part.empty()) return false;
    size_t dash = part.find('-');
    try {
      int a, b;
      if (dash == std::string::npos) {
        a = b = std::stoi(part);
      } else {
        std::string lo = part.substr(0, dash), hi = part.substr(dash + 1);
        a = lo.empty() ? 1 : std::stoi(lo);
        b = hi.empty() ? pageCount : std::stoi(hi);
      }
      if (a < 1 || b > pageCount || a > b) return false;
      for (int i = a; i <= b; ++i) out->push_back(i - 1);
    } catch (...) {
      return false;
    }
    if (comma == std::string::npos) break;
    pos = comma + 1;
  }
  return true;
}

const char* annotTypeName(AnnotType t) {
  switch (t) {
    case AnnotType::Text: return "Text";
    case AnnotType::Link: return "Link";
    case AnnotType::FreeText: return "FreeText";
    case AnnotType::Line: return "Line";
    case AnnotType::Square: return "Square";
    case AnnotType::Circle: return "Circle";
    case AnnotType::Polygon: return "Polygon";
    case AnnotType::PolyLine: return "PolyLine";
    case AnnotType::Highlight: return "Highlight";
    case AnnotType::Underline: return "Underline";
    case AnnotType::Squiggly: return "Squiggly";
    case AnnotType::StrikeOut: return "StrikeOut";
    case AnnotType::Stamp: return "Stamp";
    case AnnotType::Ink: return "Ink";
    case AnnotType::Popup: return "Popup";
    case AnnotType::Widget: return "Widget";
    case AnnotType::Other: return "Other";
    default: return "Unknown";
  }
}

static AnnotType fromSubtype(FPDF_ANNOTATION_SUBTYPE st) {
  switch (st) {
    case FPDF_ANNOT_TEXT: return AnnotType::Text;
    case FPDF_ANNOT_LINK: return AnnotType::Link;
    case FPDF_ANNOT_FREETEXT: return AnnotType::FreeText;
    case FPDF_ANNOT_LINE: return AnnotType::Line;
    case FPDF_ANNOT_SQUARE: return AnnotType::Square;
    case FPDF_ANNOT_CIRCLE: return AnnotType::Circle;
    case FPDF_ANNOT_POLYGON: return AnnotType::Polygon;
    case FPDF_ANNOT_POLYLINE: return AnnotType::PolyLine;
    case FPDF_ANNOT_HIGHLIGHT: return AnnotType::Highlight;
    case FPDF_ANNOT_UNDERLINE: return AnnotType::Underline;
    case FPDF_ANNOT_SQUIGGLY: return AnnotType::Squiggly;
    case FPDF_ANNOT_STRIKEOUT: return AnnotType::StrikeOut;
    case FPDF_ANNOT_STAMP: return AnnotType::Stamp;
    case FPDF_ANNOT_INK: return AnnotType::Ink;
    case FPDF_ANNOT_POPUP: return AnnotType::Popup;
    case FPDF_ANNOT_WIDGET: return AnnotType::Widget;
    case FPDF_ANNOT_UNKNOWN: return AnnotType::Unknown;
    default: return AnnotType::Other;
  }
}

static FPDF_ANNOTATION_SUBTYPE toSubtype(AnnotType t) {
  switch (t) {
    case AnnotType::Text: return FPDF_ANNOT_TEXT;
    case AnnotType::FreeText: return FPDF_ANNOT_FREETEXT;
    case AnnotType::Square: return FPDF_ANNOT_SQUARE;
    case AnnotType::Circle: return FPDF_ANNOT_CIRCLE;
    case AnnotType::Highlight: return FPDF_ANNOT_HIGHLIGHT;
    case AnnotType::Underline: return FPDF_ANNOT_UNDERLINE;
    case AnnotType::Squiggly: return FPDF_ANNOT_SQUIGGLY;
    case AnnotType::StrikeOut: return FPDF_ANNOT_STRIKEOUT;
    case AnnotType::Ink: return FPDF_ANNOT_INK;
    case AnnotType::Stamp: return FPDF_ANNOT_STAMP;
    default: return FPDF_ANNOT_UNKNOWN;
  }
}

bool readFile(const std::string& path, std::vector<uint8_t>* out) {
  return fileio::readAll(path, out);
}

static bool writeFile(const std::string& path, const std::vector<uint8_t>& data) {
  // Write to a temp file then move it over, so a failed save never destroys the original.
  return fileio::writeReplacing(path, data);
}

static std::string lastErrorString() {
  switch (FPDF_GetLastError()) {
    case FPDF_ERR_SUCCESS: return "success";
    case FPDF_ERR_FILE: return "file not found or could not be opened";
    case FPDF_ERR_FORMAT: return "file is not a PDF or is corrupted";
    case FPDF_ERR_PASSWORD: return "password required or incorrect password";
    case FPDF_ERR_SECURITY: return "unsupported security scheme";
    case FPDF_ERR_PAGE: return "page not found or content error";
    default: return "unknown error";
  }
}

// ---------------------------------------------------------------------------
// Library
// ---------------------------------------------------------------------------
static std::once_flag g_initOnce;
static bool g_inited = false;

void initLibrary() {
  std::call_once(g_initOnce, [] {
    FPDF_LIBRARY_CONFIG cfg;
    std::memset(&cfg, 0, sizeof(cfg));
    cfg.version = 2;
    cfg.m_pUserFontPaths = nullptr;
    cfg.m_pIsolate = nullptr;
    cfg.m_v8EmbedderSlot = 0;
    FPDF_InitLibraryWithConfig(&cfg);
    g_inited = true;
  });
}

void shutdownLibrary() {
  if (g_inited) FPDF_DestroyLibrary();
  g_inited = false;
}

// ---------------------------------------------------------------------------
// Form fill environment
// ---------------------------------------------------------------------------
namespace {
struct FormInfo : FPDF_FORMFILLINFO {
  Document* owner = nullptr;
};

void ffiInvalidate(FPDF_FORMFILLINFO* info, FPDF_PAGE page, double, double, double, double) {
  auto* fi = static_cast<FormInfo*>(info);
  if (!fi->owner || !fi->owner->onFormInvalidate) return;
  // The page is loaded (PDFium got it from us): look in the cache, never load every page.
  const int i = fi->owner->loadedPageIndex(page);
  if (i >= 0) fi->owner->onFormInvalidate(i);
}
void ffiOutputSelectedRect(FPDF_FORMFILLINFO*, FPDF_PAGE, double, double, double, double) {}
void ffiSetCursor(FPDF_FORMFILLINFO*, int) {}
int ffiSetTimer(FPDF_FORMFILLINFO*, int, TimerCallback) { return 0; }
void ffiKillTimer(FPDF_FORMFILLINFO*, int) {}
FPDF_SYSTEMTIME ffiGetLocalTime(FPDF_FORMFILLINFO*) {
  FPDF_SYSTEMTIME t;
  std::memset(&t, 0, sizeof(t));
  return t;
}
void ffiOnChange(FPDF_FORMFILLINFO* info) {
  auto* fi = static_cast<FormInfo*>(info);
  if (fi->owner) fi->owner->setModified(true);
}
FPDF_PAGE ffiGetPage(FPDF_FORMFILLINFO* info, FPDF_DOCUMENT, int index) {
  auto* fi = static_cast<FormInfo*>(info);
  return fi->owner ? fi->owner->page(index) : nullptr;
}
FPDF_PAGE ffiGetCurrentPage(FPDF_FORMFILLINFO* info, FPDF_DOCUMENT) {
  auto* fi = static_cast<FormInfo*>(info);
  return fi->owner ? fi->owner->page(0) : nullptr;
}
int ffiGetRotation(FPDF_FORMFILLINFO*, FPDF_PAGE) { return 0; }
void ffiExecuteNamedAction(FPDF_FORMFILLINFO*, FPDF_BYTESTRING) {}
void ffiSetTextFieldFocus(FPDF_FORMFILLINFO*, FPDF_WIDESTRING, FPDF_DWORD, FPDF_BOOL) {}
void ffiDoURIAction(FPDF_FORMFILLINFO*, FPDF_BYTESTRING) {}
void ffiDoGoToAction(FPDF_FORMFILLINFO*, int, int, float*, int) {}
}  // namespace

void Document::initForm() {
  if (form_ || !doc_) return;
  auto* fi = new FormInfo();
  std::memset(static_cast<FPDF_FORMFILLINFO*>(fi), 0, sizeof(FPDF_FORMFILLINFO));
  fi->version = 1;
  fi->owner = this;
  fi->FFI_Invalidate = ffiInvalidate;
  fi->FFI_OutputSelectedRect = ffiOutputSelectedRect;
  fi->FFI_SetCursor = ffiSetCursor;
  fi->FFI_SetTimer = ffiSetTimer;
  fi->FFI_KillTimer = ffiKillTimer;
  fi->FFI_GetLocalTime = ffiGetLocalTime;
  fi->FFI_OnChange = ffiOnChange;
  fi->FFI_GetPage = ffiGetPage;
  fi->FFI_GetCurrentPage = ffiGetCurrentPage;
  fi->FFI_GetRotation = ffiGetRotation;
  fi->FFI_ExecuteNamedAction = ffiExecuteNamedAction;
  fi->FFI_SetTextFieldFocus = ffiSetTextFieldFocus;
  fi->FFI_DoURIAction = ffiDoURIAction;
  fi->FFI_DoGoToAction = ffiDoGoToAction;
  formInfo_ = fi;
  form_ = FPDFDOC_InitFormFillEnvironment(doc_, fi);
  if (form_) {
    FPDF_SetFormFieldHighlightColor(form_, 0, 0xFFE4DD);
    FPDF_SetFormFieldHighlightAlpha(form_, 80);
  }
}

void Document::destroyForm() {
  closePages();
  if (form_) FPDFDOC_ExitFormFillEnvironment(form_);
  form_ = nullptr;
  delete static_cast<FormInfo*>(formInfo_);
  formInfo_ = nullptr;
}

// ---------------------------------------------------------------------------
// Document lifecycle
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Streamed files
// ---------------------------------------------------------------------------
// PDFium reads a streamed document through this: positioned reads on a handle kept open, or
// from Document::data_ once detached. PDFium asks for 512 bytes at a time while it parses
// objects, so small reads go through 32 cached 16 KB blocks (one system call per block; 16 KB
// beat 4 and 64 KB on a 20 000-bookmark file).
struct Document::FileSource : FPDF_FILEACCESS {
  static constexpr size_t kBlock = size_t(1) << 14;
  static constexpr int kBlocks = 32;
  struct Block {
    uint64_t pos = UINT64_MAX;
    unsigned age = 0;
    std::vector<uint8_t> bytes;
  };
#ifdef _WIN32
  HANDLE h = INVALID_HANDLE_VALUE;
  HANDLE mapping = nullptr;
#else
  int fd = -1;
#endif
  const uint8_t* view = nullptr;  // the whole file mapped into memory (Windows, local disks)
  uint64_t size = 0;
  const std::vector<uint8_t>* mem = nullptr;  // set by detachFromFile()
  mutable Block blocks[kBlocks];
  mutable unsigned clock = 0;
  uint64_t delivered = 0;  // bytes handed to PDFium since the document was (re)opened
  uint64_t reads = 0;      // and in how many requests (for the performance log)
  mutable uint64_t diskReads = 0;  // of which this many were read from the file
  bool skipCopy = false;     // recoveryBytes(): see getBlock
  uint64_t copyPos = 0;
#ifndef _WIN32
  int64_t mtimeNs = 0;  // at open: see unchanged()
#endif

  ~FileSource() { closeFile(); }
  bool isOpen() const {
#ifdef _WIN32
    return h != INVALID_HANDLE_VALUE;
#else
    return fd >= 0;
#endif
  }
  // `keep`: the file stays open to be streamed. On Windows others may then read it, not
  // change, rename or delete it (as in Acrobat; EasyPdf itself detaches first, see
  // Document::releaseFile), and the open fails while another program has it open for writing.
  // Otherwise the file is shared like fopen() shares it.
  bool openFile(const std::string& path, bool keep) {
#ifdef _WIN32
    const DWORD share = keep ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    h = CreateFileW(fileio::widen(path).c_str(), GENERIC_READ, share, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    LARGE_INTEGER n;
    if (h == INVALID_HANDLE_VALUE || !GetFileSizeEx(h, &n)) return closeFile(), false;
    size = uint64_t(n.QuadPart);
#else
    (void)keep;
    fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) return closeFile(), false;
    size = uint64_t(st.st_size);
    mtimeNs = mtimeOf(st);
#endif
    return true;
  }
#ifndef _WIN32
  static int64_t mtimeOf(const struct stat& st) {
#ifdef __APPLE__
    return int64_t(st.st_mtimespec.tv_sec) * 1000000000 + st.st_mtimespec.tv_nsec;
#else
    return int64_t(st.st_mtim.tv_sec) * 1000000000 + st.st_mtim.tv_nsec;
#endif
  }
#endif
  // 0.5: the bytes PDFium reads are still the ones it opened. On Windows a streamed file
  // cannot be changed while open (see openFile); elsewhere another program may rewrite it in
  // place (a file replaced by rename keeps our old one open, unchanged).
  bool unchanged() const {
#ifdef _WIN32
    return true;
#else
    struct stat st;
    return mem || (fd >= 0 && fstat(fd, &st) == 0 && uint64_t(st.st_size) == size &&
                   mtimeOf(st) == mtimeNs);
#endif
  }
#ifdef _WIN32
  // 0.7.4: a streamed file on a local disk is mapped, so PDFium's reads are memory copies.
  // Opening a 40 000-page file reads one small object per page: 20 000 ReadFile calls took
  // 1.2 s under Wine (0.3 s for pread on Linux). Writers are shut out while the file is
  // open (see openFile), so the mapped bytes cannot change. Not on network or removable
  // drives, where a lost connection would turn a failed read into a crash.
  void mapView(const std::string& path) {
    wchar_t vol[MAX_PATH];
    if (!GetVolumePathNameW(fileio::widen(path).c_str(), vol, MAX_PATH) ||
        GetDriveTypeW(vol) != DRIVE_FIXED || size == 0)
      return;
    mapping = CreateFileMappingW(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (mapping) view = static_cast<const uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
    if (!view && mapping) CloseHandle(mapping), mapping = nullptr;
  }
#endif
  void closeFile() {
    for (Block& b : blocks) b = Block();
#ifdef _WIN32
    if (view) UnmapViewOfFile(view);
    if (mapping) CloseHandle(mapping);
    view = nullptr;
    mapping = nullptr;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    h = INVALID_HANDLE_VALUE;
#else
    if (fd >= 0) ::close(fd);
    fd = -1;
#endif
  }
  bool readAt(uint64_t pos, void* buf, size_t n) const {
    if (pos > size || n > size - pos) return false;
    if (mem) {
      if (n) std::memcpy(buf, mem->data() + pos, n);
      return true;
    }
    if (view) {
      if (n) std::memcpy(buf, view + pos, n);
      return true;
    }
    const uint64_t first = pos / kBlock * kBlock;
    if (n <= kBlock / 4 && (pos + n - 1) / kBlock * kBlock == first) {  // small, in one block
      Block* b = &blocks[0];
      for (Block& c : blocks) {
        if (c.pos == first) { b = &c; break; }
        if (c.age < b->age) b = &c;  // least recently used (or never used: age 0)
      }
      if (b->pos != first) {
        const size_t len = size_t(std::min<uint64_t>(kBlock, size - first));
        b->bytes.resize(len);
        b->pos = UINT64_MAX;
        if (!readFile(first, b->bytes.data(), len)) return false;
        b->pos = first;
      }
      b->age = ++clock;
      std::memcpy(buf, b->bytes.data() + (pos - first), n);
      return true;
    }
    return readFile(pos, buf, n);
  }
  bool readFile(uint64_t pos, void* buf, size_t n) const {
    ++diskReads;
    auto* p = static_cast<uint8_t*>(buf);
    while (n > 0) {
      const size_t chunk = std::min<size_t>(n, size_t(1) << 30);
#ifdef _WIN32
      OVERLAPPED ov{};
      ov.Offset = DWORD(pos);
      ov.OffsetHigh = DWORD(pos >> 32);
      DWORD got = 0;
      if (!ReadFile(h, p, DWORD(chunk), &got, &ov) || got == 0) return false;
#else
      ssize_t got = ::pread(fd, p, chunk, off_t(pos));
      if (got < 0 && errno == EINTR) continue;
      if (got <= 0) return false;
#endif
      p += got;
      pos += uint64_t(got);
      n -= size_t(got);
    }
    return true;
  }
  // Same file as `path` (identity, so another spelling, case or a hard link also matches).
  bool sameFile(const std::string& path) const {
    if (!isOpen()) return false;
#ifdef _WIN32
    // No access asked: works although our handle denies others write access.
    HANDLE o = CreateFileW(fileio::widen(path).c_str(), 0,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (o == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION a, b;
    const bool same = GetFileInformationByHandle(h, &a) && GetFileInformationByHandle(o, &b) &&
                      a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
                      a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow;
    CloseHandle(o);
    return same;
#else
    struct stat a, b;
    return fstat(fd, &a) == 0 && ::stat(path.c_str(), &b) == 0 && a.st_dev == b.st_dev &&
           a.st_ino == b.st_ino;
#endif
  }
  static int getBlock(void* param, unsigned long pos, unsigned char* buf, unsigned long n) {
    auto* fs = static_cast<FileSource*>(param);
    // An incremental save starts by copying the file from end to end, 4 KB at a time.
    // recoveryBytes() drops that copy, so it need not be read (from the second block on: the
    // run of reads that goes on where the last one ended is the copy).
    if (fs->skipCopy && pos == fs->copyPos && n == std::min<uint64_t>(4096, fs->size - pos)) {
      fs->copyPos += n;
      if (pos > 0) return 1;
    }
    fs->delivered += n;
    ++fs->reads;
    return fs->readAt(pos, buf, n) ? 1 : 0;
  }
};

namespace {
// Documents that keep their file open, for Document::releaseFile(). Recursive: releaseFile
// detaches under the lock (so no document dies or detaches meanwhile), detaching unregisters.
std::recursive_mutex g_streamedMutex;
std::vector<Document*> g_streamed;

// A whole file in memory; empty (not an exception) when there is no room for it.
bool allocBytes(uint64_t n, std::vector<uint8_t>* out) {
  try {
    out->resize(size_t(n));
    return true;
  } catch (const std::bad_alloc&) {
    return false;
  } catch (const std::length_error&) {
    return false;
  }
}

void unregisterStreamed(Document* d) {
  std::lock_guard<std::recursive_mutex> lock(g_streamedMutex);
  g_streamed.erase(std::remove(g_streamed.begin(), g_streamed.end(), d), g_streamed.end());
}

uint64_t streamMinBytes() {
  const char* e = std::getenv("EASYPDF_STREAM_MIN_MB");
  if (e && *e) return uint64_t(std::strtoull(e, nullptr, 10)) << 20;
#ifdef _WIN32
  return uint64_t(32) << 20;  // streaming shuts out writers there: only where it pays off
#else
  // 0.5: every file. Measured on 15-25 MB files: opens 2-30x faster (no whole-file read),
  // uses the file's size less memory, page and thumbnail scans as fast (warm and cold cache).
  return 0;
#endif
}
}  // namespace

Document::Document() = default;

Document::~Document() {
  if (src_) unregisterStreamed(this);
  destroyForm();
  if (doc_) FPDF_CloseDocument(doc_);
}

bool Document::isStreamed() const { return src_ && !src_->mem; }

bool Document::streamsFrom(const std::string& path) const {
  return isStreamed() && src_->sameFile(path);
}

bool Document::detachFromFile() {
  std::lock_guard<std::recursive_mutex> lock(g_streamedMutex);
  if (!isStreamed()) return true;
  std::vector<uint8_t> all;
  if (!allocBytes(src_->size, &all) || !src_->readAt(0, all.data(), all.size())) return false;
  data_ = std::move(all);
  src_->mem = &data_;
  src_->closeFile();
  unregisterStreamed(this);
  return true;
}

void Document::releaseFile(const std::string& path, bool inPlace) {
#ifndef _WIN32
  if (!inPlace) return;  // rename() leaves an open file's old contents readable
#endif
  (void)inPlace;
  std::lock_guard<std::recursive_mutex> lock(g_streamedMutex);
  std::vector<Document*> hit;
  for (Document* d : g_streamed)
    if (d->src_->sameFile(path)) hit.push_back(d);
  for (Document* d : hit) d->detachFromFile();
}

std::vector<uint8_t> Document::sourceBytes() const {
  if (!isStreamed()) return data_;
  std::vector<uint8_t> all;
  if (!allocBytes(src_->size, &all) || !src_->readAt(0, all.data(), all.size())) all.clear();
  return all;
}

std::unique_ptr<Document> Document::open(const std::string& path, const std::string& password,
                                         std::string* error, bool* needsPassword) {
  perf::Scope ps("Document::open");
  initLibrary();
  if (needsPassword) *needsPassword = false;
  auto src = std::make_unique<FileSource>();
  if (!src->openFile(path, false)) {
    if (error) *error = "cannot read file: " + path;
    return nullptr;
  }
#ifdef _WIN32
  // PDFium's file offsets are 32-bit signed on Windows (FX_FILESIZE): say so instead of
  // reading gigabytes it cannot parse.
  if (src->size > uint64_t(std::numeric_limits<int32_t>::max())) {
    if (error) *error = "file too large (over 2 GB): " + path;
    return nullptr;
  }
#endif
  // FPDF_FILEACCESS holds the length in an unsigned long.
  bool stream = src->size >= streamMinBytes() && src->size <= std::numeric_limits<unsigned long>::max();
#ifdef _WIN32
  if (stream) {  // keep it open, shutting out writers; while one has it open, read it all
    auto kept = std::make_unique<FileSource>();
    if (kept->openFile(path, true) && kept->size == src->size) {
      src = std::move(kept);
      src->mapView(path);
    } else {
      stream = false;
    }
  }
#endif
  if (!stream) {
    std::vector<uint8_t> data;  // exact size: no growing, no copies
    {
      perf::Scope rs("read the whole file");
      if (perf::enabled()) rs.detail(std::to_string(src->size) + " bytes");
      if (!allocBytes(src->size, &data) || !src->readAt(0, data.data(), data.size())) {
        if (error) *error = "cannot read file: " + path;
        return nullptr;
      }
    }
    src.reset();
    auto d = openMemory(std::move(data), password, error, needsPassword);
    if (d) d->sourcePath_ = path;
    if (d && perf::enabled()) ps.detail(std::to_string(d->pageCount()) + " pages");
    return d;
  }
  std::unique_ptr<Document> d(new Document());
  d->src_ = std::move(src);
  FileSource* fs = d->src_.get();
  fs->m_FileLen = static_cast<unsigned long>(fs->size);
  fs->m_GetBlock = &FileSource::getBlock;
  fs->m_Param = fs;
  {
    perf::Scope ls("PDFium: load document (streamed from the file)");
    d->doc_ = FPDF_LoadCustomDocument(fs, password.empty() ? nullptr : password.c_str());
    if (perf::enabled())
      ls.detail(std::to_string(fs->size) + " bytes; read " + std::to_string(fs->delivered >> 10) +
                " KB in " + std::to_string(fs->reads) + " requests, " +
                std::to_string(fs->diskReads) + " from the disk" +
                (fs->view ? ", file mapped into memory" : ""));
  }
  if (!d->doc_) {
    if (needsPassword) *needsPassword = FPDF_GetLastError() == FPDF_ERR_PASSWORD;
    if (error) *error = lastErrorString();
    return nullptr;
  }
  d->sourcePath_ = path;
  d->encrypted_ = FPDF_GetSecurityHandlerRevision(d->doc_) >= 0;
  d->password_ = password;
  {
    std::lock_guard<std::recursive_mutex> lock(g_streamedMutex);
    g_streamed.push_back(d.get());
  }
  {
    perf::Scope fs2("PDFium: forms");
    d->initForm();
  }
  if (perf::enabled()) ps.detail(std::to_string(d->pageCount()) + " pages");
  return d;
}

std::unique_ptr<Document> Document::openMemory(std::vector<uint8_t> data,
                                               const std::string& password,
                                               std::string* error, bool* needsPassword) {
  initLibrary();
  std::unique_ptr<Document> d(new Document());
  d->data_ = std::move(data);
  {
    perf::Scope ls("PDFium: load document (in memory)");
    if (perf::enabled()) ls.detail(std::to_string(d->data_.size()) + " bytes");
    d->doc_ = FPDF_LoadMemDocument64(d->data_.data(), d->data_.size(),
                                     password.empty() ? nullptr : password.c_str());
  }
  if (!d->doc_) {
    if (needsPassword) *needsPassword = FPDF_GetLastError() == FPDF_ERR_PASSWORD;
    if (error) *error = lastErrorString();
    return nullptr;
  }
  d->encrypted_ = FPDF_GetSecurityHandlerRevision(d->doc_) >= 0;
  d->password_ = password;
  {
    perf::Scope fs2("PDFium: forms");
    d->initForm();
  }
  return d;
}

std::unique_ptr<Document> Document::createNew() {
  initLibrary();
  std::unique_ptr<Document> d(new Document());
  d->doc_ = FPDF_CreateNewDocument();
  d->initForm();
  return d;
}

fpdf_page_t__* Document::page(int index) {
  if (index < 0 || index >= pageCount()) return nullptr;
  auto it = pages_.find(index);
  if (it != pages_.end()) return it->second;
  FPDF_PAGE p = FPDF_LoadPage(doc_, index);
  if (!p) return nullptr;
  if (form_) {
    FORM_OnAfterLoadPage(p, form_);
  }
  pages_[index] = p;
  return p;
}

int Document::loadedPageIndex(const fpdf_page_t__* p) const {
  for (const auto& kv : pages_)
    if (kv.second == p) return kv.first;
  return -1;
}

fpdf_textpage_t__* Document::textPage(int index) {
  auto it = textPages_.find(index);
  if (it != textPages_.end()) return it->second;
  FPDF_PAGE p = page(index);
  if (!p) return nullptr;
  FPDF_TEXTPAGE tp = FPDFText_LoadPage(p);
  if (tp) textPages_[index] = tp;
  return tp;
}

void Document::releasePage(int index) {
  if (auto it = textPages_.find(index); it != textPages_.end()) {
    FPDFText_ClosePage(it->second);
    textPages_.erase(it);
  }
  if (auto it = pages_.find(index); it != pages_.end()) {
    if (form_) FORM_OnBeforeClosePage(it->second, form_);
    FPDF_ClosePage(it->second);
    pages_.erase(it);
  }
}

void Document::closePages() {
  for (auto& kv : textPages_) FPDFText_ClosePage(kv.second);
  textPages_.clear();
  for (auto& kv : pages_) {
    if (form_) FORM_OnBeforeClosePage(kv.second, form_);
    FPDF_ClosePage(kv.second);
  }
  pages_.clear();
}

// ---------------------------------------------------------------------------
// Memory (0.5): reopen an untouched document to free what PDFium parsed
// ---------------------------------------------------------------------------
namespace {
std::atomic<uint64_t> g_parseBudget{0};
}

void releaseFreeMemory() {
#if defined(__GLIBC__)
  malloc_trim(0);
#elif defined(_WIN32)
  HeapCompact(GetProcessHeap(), 0);
#elif defined(__APPLE__)
  malloc_zone_pressure_relief(nullptr, 0);
#endif
}

void Document::setParseBudget(uint64_t bytes) { g_parseBudget = bytes; }
uint64_t Document::parseBudget() { return g_parseBudget; }

uint64_t Document::parsedBytes() const { return src_ ? src_->delivered : 0; }
uint64_t Document::fileReads() const { return src_ ? src_->reads : 0; }
uint64_t Document::diskReads() const { return src_ ? src_->diskReads : 0; }

bool Document::canReload() const {
  return doc_ && (src_ ? src_->unchanged() : !data_.empty()) && !modified_ && !edited_ &&
         !formUsed_;
}

bool Document::overParseBudget() const {
  const uint64_t b = g_parseBudget;
  return b && parsedBytes() > b && canReload();
}

bool Document::reloadIfOverBudget() { return overParseBudget() && reload(); }

bool Document::reload(std::string* error) {
  if (!canReload()) {
    if (error) *error = "the document has changes";
    return false;
  }
  // Open the new copy first: if that fails (a file truncated by another program) the old
  // document goes on as it was. The FPDF_FILEACCESS is copied by PDFium; both read src_.
  const char* pw = password_.empty() ? nullptr : password_.c_str();
  const uint64_t before = parsedBytes();
  if (src_) src_->delivered = 0;
  FPDF_DOCUMENT nd = src_ ? FPDF_LoadCustomDocument(src_.get(), pw)
                          : FPDF_LoadMemDocument64(data_.data(), data_.size(), pw);
  if (!nd) {
    if (src_) src_->delivered += before;
    if (error) *error = lastErrorString();
    return false;
  }
  destroyForm();  // closes every page and text page first
  FPDF_CloseDocument(doc_);
  doc_ = nd;
  initForm();
  ++reloads_;
  // No releaseFreeMemory() here: during a scan the next pages reuse the freed blocks; handing
  // them back at once made a comment scan of a 545 MB file 25% slower (fresh pages fault in).
  return true;
}

std::vector<const void*> Document::outlineChildHandles(const void* parent) const {
  std::vector<const void*> out;
  if (!doc_) return out;
  auto* par = static_cast<FPDF_BOOKMARK>(const_cast<void*>(parent));
  std::set<FPDF_BOOKMARK> seen;  // same loop guard as outlineChildren: same count
  for (FPDF_BOOKMARK bm = FPDFBookmark_GetFirstChild(doc_, par); bm;
       bm = FPDFBookmark_GetNextSibling(doc_, bm)) {
    if (!seen.insert(bm).second || bm == par) break;
    out.push_back(bm);
  }
  return out;
}

namespace {
struct BufferWriter : FPDF_FILEWRITE {
  std::vector<uint8_t>* out;
  uint64_t pos = 0, skip = 0;  // `out` gets what comes after the first `skip` bytes
};
int writeBlock(FPDF_FILEWRITE* self, const void* data, unsigned long size) {
  auto* w = static_cast<BufferWriter*>(self);
  const auto* p = static_cast<const uint8_t*>(data);
  const uint64_t drop = w->pos < w->skip ? std::min<uint64_t>(size, w->skip - w->pos) : 0;
  w->out->insert(w->out->end(), p + drop, p + size);
  w->pos += size;
  return 1;
}
// The size of the file and some for the changes: a big document is not copied (and does not
// take twice the memory) while the buffer doubles.
void reserveFor(std::vector<uint8_t>* out, uint64_t fileSize) {
  out->reserve(size_t(fileSize + fileSize / 32 + (uint64_t(1) << 20)));
}
}  // namespace

std::vector<uint8_t> Document::saveToMemory(bool incremental) {
  // Make sure in-progress form edits are committed.
  if (form_) FORM_ForceToKillFocus(form_);
  std::vector<uint8_t> out;
  reserveFor(&out, src_ ? src_->size : data_.size());
  BufferWriter w;
  w.version = 1;
  w.WriteBlock = writeBlock;
  w.out = &out;
  // After a destructive edit an incremental update would keep the original objects (the
  // redacted text, field values, notes) in the file: always rewrite it then.
  const bool inc = incremental && !fullSaveOnly_;
  if (!FPDF_SaveAsCopy(doc_, &w, inc ? FPDF_INCREMENTAL : FPDF_NO_INCREMENTAL)) out.clear();
  return out;
}

std::vector<uint8_t> Document::recoveryBytes(bool* addedOnly) {
  std::vector<uint8_t> out;
  const bool update = !fullSaveOnly_ && (src_ || !data_.empty());
  // Bytes before %PDF- are not copied by PDFium, so the added part would not start at the end of
  // the file's size: such a file is copied whole.
  char head[5] = {};
  *addedOnly = *addedOnly && update && isStreamed() && src_->unchanged() &&
               src_->readAt(0, head, 5) && std::memcmp(head, "%PDF-", 5) == 0;
  BufferWriter w;
  w.version = 1;
  w.WriteBlock = writeBlock;
  w.out = &out;
  if (*addedOnly) {
    w.skip = src_->size;
    src_->skipCopy = true;
    src_->copyPos = 0;
  } else {
    reserveFor(&out, src_ ? src_->size : data_.size());
  }
  if (!FPDF_SaveAsCopy(doc_, &w, update ? FPDF_INCREMENTAL : FPDF_NO_INCREMENTAL)) out.clear();
  if (src_) src_->skipCopy = false;
  return out;
}

bool Document::save(const std::string& path, bool incremental, std::string* error) {
  std::vector<uint8_t> bytes = saveToMemory(incremental);
  if (bytes.empty()) {
    if (error) *error = "PDFium failed to serialise the document";
    return false;
  }
  releaseFile(path);  // Windows: our own (or another document's) open file cannot be replaced
  if (!writeFile(path, bytes)) {
    if (error) *error = "cannot write file: " + path;
    return false;
  }
  if (modified_) edited_ = true;  // saved elsewhere: this document still differs from its source
  modified_ = false;
  return true;
}

int Document::signatureCount() { return std::max(0, FPDF_GetSignatureCount(doc_)); }

std::unique_ptr<Document> Document::clone() {
  return openMemory(saveToMemory(false), password_);
}

// ---------------------------------------------------------------------------
// Info
// ---------------------------------------------------------------------------
int Document::pageCount() const { return doc_ ? FPDF_GetPageCount(doc_) : 0; }

SizeF Document::pageSize(int index) const {
  if (!doc_ || index < 0) return {0, 0};
  if (size_t(index) < sizes_.size() && sizes_[size_t(index)].width >= 0) return sizes_[size_t(index)];
  FS_SIZEF s{0, 0};
  const bool ok = FPDF_GetPageSizeByIndexF(doc_, index, &s);  // a damaged page reads as 0 x 0, once
  if (!ok && index >= pageCount()) return {0, 0};
  if (sizes_.empty()) sizes_.assign(size_t(pageCount()), SizeF{-1, -1});
  if (size_t(index) < sizes_.size()) sizes_[size_t(index)] = {s.width, s.height};
  return {s.width, s.height};
}

SizeF Document::knownPageSize(int index, SizeF orElse) const {
  return index >= 0 && size_t(index) < sizes_.size() && sizes_[size_t(index)].width >= 0
             ? sizes_[size_t(index)] : orElse;
}

bool Document::lazyPageSizes() const {
  const uint64_t bytes = src_ ? uint64_t(src_->m_FileLen) : data_.size();
  return bytes > (uint64_t(50) << 20) || pageCount() > 1000;
}

int Document::pageRotation(int index) const {
  auto* self = const_cast<Document*>(this);
  FPDF_PAGE p = self->page(index);
  return p ? FPDFPage_GetRotation(p) : 0;
}

std::string Document::metadata(const std::string& key) const {
  return readUtf8([&](unsigned short* b, unsigned long n) {
    return FPDF_GetMetaText(doc_, key.c_str(), b, n);
  });
}

static void walkOutline(FPDF_DOCUMENT doc, FPDF_BOOKMARK parent, std::vector<OutlineItem>* out,
                        int depth, std::set<FPDF_BOOKMARK>* seen) {
  if (depth > 64) return;
  for (FPDF_BOOKMARK bm = FPDFBookmark_GetFirstChild(doc, parent); bm;
       bm = FPDFBookmark_GetNextSibling(doc, bm)) {
    if (!seen->insert(bm).second) break;  // cycle guard
    OutlineItem item;
    item.title = readUtf8([&](unsigned short* b, unsigned long n) {
      return FPDFBookmark_GetTitle(bm, b, n);
    });
    FPDF_DEST dest = FPDFBookmark_GetDest(doc, bm);
    if (!dest) {
      FPDF_ACTION act = FPDFBookmark_GetAction(bm);
      if (act && FPDFAction_GetType(act) == PDFACTION_GOTO) dest = FPDFAction_GetDest(doc, act);
    }
    if (dest) {
      item.page = FPDFDest_GetDestPageIndex(doc, dest);
      FPDF_BOOL hasX = 0, hasY = 0, hasZ = 0;
      FS_FLOAT x = 0, y = 0, z = 0;
      if (FPDFDest_GetLocationInPage(dest, &hasX, &hasY, &hasZ, &x, &y, &z) && hasY) item.top = y;
    }
    walkOutline(doc, bm, &item.children, depth + 1, seen);
    out->push_back(std::move(item));
  }
}

std::vector<OutlineNode> Document::outlineChildren(const void* parent) const {
  std::vector<OutlineNode> out;
  if (!doc_) return out;
  auto* par = static_cast<FPDF_BOOKMARK>(const_cast<void*>(parent));
  std::set<FPDF_BOOKMARK> seen;  // a sibling loop would never end
  for (FPDF_BOOKMARK bm = FPDFBookmark_GetFirstChild(doc_, par); bm;
       bm = FPDFBookmark_GetNextSibling(doc_, bm)) {
    if (!seen.insert(bm).second || bm == par) break;
    OutlineNode n;
    n.title = readUtf8([&](unsigned short* b, unsigned long len) { return FPDFBookmark_GetTitle(bm, b, len); });
    FPDF_DEST dest = FPDFBookmark_GetDest(doc_, bm);
    if (!dest) {
      FPDF_ACTION act = FPDFBookmark_GetAction(bm);
      if (act && FPDFAction_GetType(act) == PDFACTION_GOTO) dest = FPDFAction_GetDest(doc_, act);
    }
    if (dest) {
      n.page = -2;
      FPDF_BOOL hasX = 0, hasY = 0, hasZ = 0;
      FS_FLOAT x = 0, y = 0, z = 0;
      if (FPDFDest_GetLocationInPage(dest, &hasX, &hasY, &hasZ, &x, &y, &z) && hasY) n.top = y;
    }
    FPDF_BOOKMARK first = FPDFBookmark_GetFirstChild(doc_, bm);
    n.hasChildren = first && first != bm;
    n.handle = bm;
    out.push_back(std::move(n));
  }
  return out;
}

int Document::bookmarkPage(const void* handle) const {
  auto* bm = static_cast<FPDF_BOOKMARK>(const_cast<void*>(handle));
  if (!doc_ || !bm) return -1;
  FPDF_DEST dest = FPDFBookmark_GetDest(doc_, bm);
  if (!dest) {
    FPDF_ACTION act = FPDFBookmark_GetAction(bm);
    if (act && FPDFAction_GetType(act) == PDFACTION_GOTO) dest = FPDFAction_GetDest(doc_, act);
  }
  return dest ? FPDFDest_GetDestPageIndex(doc_, dest) : -1;
}

void Document::releasePagesExcept(const std::vector<int>& keep) {
  std::vector<int> drop;
  for (const auto& kv : pages_)
    if (std::find(keep.begin(), keep.end(), kv.first) == keep.end()) drop.push_back(kv.first);
  for (int i : drop) releasePage(i);
}

std::vector<OutlineItem> Document::outline() const {
  std::vector<OutlineItem> out;
  std::set<FPDF_BOOKMARK> seen;
  walkOutline(doc_, nullptr, &out, 0, &seen);
  return out;
}

int Document::fileVersion() const {
  int v = 0;
  FPDF_GetFileVersion(doc_, &v);
  return v;
}

bool Document::isTagged() const { return doc_ && FPDFCatalog_IsTagged(doc_); }

bool Document::hasForm() const {
  int t = FPDF_GetFormType(doc_);
  return t == FORMTYPE_ACRO_FORM || t == FORMTYPE_XFA_FULL || t == FORMTYPE_XFA_FOREGROUND;
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------
Image Document::renderPage(int index, float scale, bool annotations, bool forms) {
  Image img;
  FPDF_PAGE p = page(index);
  if (!p) return img;
  SizeF s = pageSize(index);
  int w = std::max(1, static_cast<int>(std::lround(s.width * scale)));
  int h = std::max(1, static_cast<int>(std::lround(s.height * scale)));
  // PDFium draws straight into the image's pixels (no copy of a page-sized buffer). The page
  // is filled white first, so every pixel stays opaque.
  if (size_t(w) > (size_t(1) << 29) / size_t(h)) return img;  // over 2 GB: PDFium refuses too
  try {
    img.pixels.resize(size_t(w) * size_t(h) * 4);
  } catch (const std::bad_alloc&) {
    return img;
  }
  FPDF_BITMAP bmp = FPDFBitmap_CreateEx(w, h, FPDFBitmap_BGRA, img.pixels.data(), w * 4);
  if (!bmp) return Image();
  FPDFBitmap_FillRect(bmp, 0, 0, w, h, 0xFFFFFFFF);
  int flags = annotations ? FPDF_ANNOT : 0;
  FPDF_RenderPageBitmap(bmp, p, 0, 0, w, h, 0, flags);
  if (forms && annotations && form_) FPDF_FFLDraw(form_, bmp, p, 0, 0, w, h, 0, flags);
  FPDFBitmap_Destroy(bmp);  // does not free the external buffer
  img.width = w;
  img.height = h;
  img.stride = w * 4;
  return img;
}

Image Document::renderThumbnail(int index, int maxSide) {
  SizeF s = pageSize(index);
  float m = std::max(s.width, s.height);
  float scale = m > 0 ? maxSide / m : 1.f;
  // Thumbnails are drawn for every page in turn: a page loaded only for this is dropped again.
  const bool loaded = isPageLoaded(index);
  Image img = renderPage(index, scale, true, false);
  if (!loaded) releasePage(index);
  return img;
}

PointF Document::deviceToPage(int index, float scale, float dx, float dy) {
  FPDF_PAGE p = page(index);
  PointF r;
  if (!p) return r;
  // Work at 8x precision since PDFium takes integer device coordinates.
  const float k = 8.f;
  SizeF s = pageSize(index);
  int w = static_cast<int>(std::lround(s.width * scale * k));
  int h = static_cast<int>(std::lround(s.height * scale * k));
  double x = 0, y = 0;
  FPDF_DeviceToPage(p, 0, 0, w, h, 0, static_cast<int>(std::lround(dx * k)),
                    static_cast<int>(std::lround(dy * k)), &x, &y);
  r.x = static_cast<float>(x);
  r.y = static_cast<float>(y);
  return r;
}

void Document::pageToDevice(int index, float scale, PointF pt, float* dx, float* dy) {
  FPDF_PAGE p = page(index);
  if (!p) return;
  const float k = 8.f;
  SizeF s = pageSize(index);
  int w = static_cast<int>(std::lround(s.width * scale * k));
  int h = static_cast<int>(std::lround(s.height * scale * k));
  int ix = 0, iy = 0;
  FPDF_PageToDevice(p, 0, 0, w, h, 0, pt.x, pt.y, &ix, &iy);
  *dx = ix / k;
  *dy = iy / k;
}

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------
int Document::charCount(int index) {
  FPDF_TEXTPAGE tp = textPage(index);
  return tp ? FPDFText_CountChars(tp) : 0;
}

std::string Document::textRange(int index, int start, int count) {
  FPDF_TEXTPAGE tp = textPage(index);
  if (!tp || count <= 0) return {};
  std::vector<unsigned short> buf(static_cast<size_t>(count) + 1, 0);
  int n = FPDFText_GetText(tp, start, count, buf.data());
  if (n <= 0) return {};
  return utf16ToUtf8(buf.data(), static_cast<size_t>(n));
}

std::string Document::pageText(int index) { return textRange(index, 0, charCount(index)); }

int Document::charIndexAt(int index, PointF p, float tol) {
  FPDF_TEXTPAGE tp = textPage(index);
  if (!tp) return -1;
  const int ci = FPDFText_GetCharIndexAtPos(tp, p.x, p.y, tol, tol);
  if (ci >= 0) return ci;
  // PDFium tests the glyphs' ink boxes: a press in a glyph's side bearing (the left edge of
  // a CJK character, where a drag starts) finds nothing, and the markup then misses that
  // character. The loose boxes (full advance, ascent to descent) are what markup covers.
  const int n = FPDFText_CountChars(tp);
  for (int i = 0; i < n; ++i) {
    FS_RECTF b;
    if (FPDFText_IsGenerated(tp, i) == 1 || !FPDFText_GetLooseCharBox(tp, i, &b)) continue;
    if (p.x >= std::min(b.left, b.right) && p.x <= std::max(b.left, b.right) &&
        p.y >= std::min(b.top, b.bottom) && p.y <= std::max(b.top, b.bottom))
      return i;
  }
  return -1;
}

// One rect per run of characters on a line, from the characters' loose boxes (font ascent to
// descent, full advance): markup covers whole glyphs and has no gaps between characters, even
// where every character is its own text object.
std::vector<RectF> Document::textRects(int index, int start, int count) {
  std::vector<RectF> out;
  FPDF_TEXTPAGE tp = textPage(index);
  if (!tp || count <= 0) return out;
  const int end = std::min(FPDFText_CountChars(tp), start + count);
  for (int i = std::max(0, start); i < end; ++i) {
    if (FPDFText_IsGenerated(tp, i) == 1) continue;  // inserted spaces and line breaks
    FS_RECTF b;
    if (!FPDFText_GetLooseCharBox(tp, i, &b)) continue;
    RectF r{b.left, b.top, b.right, b.bottom};
    if (r.normalized().height() <= 0) {  // no font metrics: the glyph's own box
      double l, rr, bo, t;
      if (!FPDFText_GetCharBox(tp, i, &l, &rr, &bo, &t)) continue;
      r = {float(l), float(t), float(rr), float(bo)};
    }
    mergeTextRun(&out, r);
  }
  return out;
}

std::vector<SearchHit> Document::search(const std::string& utf8, bool matchCase, bool wholeWord,
                                        int maxHits) {
  std::vector<SearchHit> hits;
  if (utf8.empty()) return hits;
  std::u16string q = utf8ToUtf16(utf8);
  unsigned long flags = (matchCase ? FPDF_MATCHCASE : 0) | (wholeWord ? FPDF_MATCHWHOLEWORD : 0);
  for (int i = 0; i < pageCount() && static_cast<int>(hits.size()) < maxHits; ++i) {
    // A page loaded only for the search is dropped again: 5000 parsed pages would stay.
    const bool loaded = isPageLoaded(i);
    FPDF_TEXTPAGE tp = textPage(i);
    FPDF_SCHHANDLE sh = tp ? FPDFText_FindStart(tp, wide(q), flags, 0) : nullptr;
    while (sh && FPDFText_FindNext(sh) && static_cast<int>(hits.size()) < maxHits) {
      SearchHit h;
      h.page = i;
      h.charIndex = FPDFText_GetSchResultIndex(sh);
      h.charCount = FPDFText_GetSchCount(sh);
      h.rects = textRects(i, h.charIndex, h.charCount);
      hits.push_back(std::move(h));
    }
    if (sh) FPDFText_FindClose(sh);
    if (!loaded) releasePage(i);
    reloadIfOverBudget();  // 0.5: an untouched document frees what the search parsed so far
  }
  return hits;
}

// ---------------------------------------------------------------------------
// Page operations
// ---------------------------------------------------------------------------
bool Document::rotatePage(int index, int quarterTurnsCW) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  int r = ((FPDFPage_GetRotation(p) + quarterTurnsCW) % 4 + 4) % 4;
  FPDFPage_SetRotation(p, r);
  closePages();  // sizes changed
  if (size_t(index) < sizes_.size()) sizes_[size_t(index)] = {-1, -1};
  modified_ = true;
  return true;
}

bool Document::deletePages(std::vector<int> pages) {
  std::sort(pages.begin(), pages.end());
  pages.erase(std::unique(pages.begin(), pages.end()), pages.end());
  if (pages.empty()) return false;
  closePages();
  int n = pageCount();
  for (auto it = pages.rbegin(); it != pages.rend(); ++it) {
    if (*it < 0 || *it >= n) return false;
    FPDFPage_Delete(doc_, *it);
    if (size_t(*it) < sizes_.size()) sizes_.erase(sizes_.begin() + *it);
  }
  modified_ = true;
  return true;
}

bool Document::insertBlankPage(int at, float width, float height) {
  closePages();
  if (at < 0 || at > pageCount()) at = pageCount();
  FPDF_PAGE p = FPDFPage_New(doc_, at, width, height);
  if (!p) return false;
  if (!sizes_.empty()) sizes_.insert(sizes_.begin() + std::min<size_t>(size_t(at), sizes_.size()), SizeF{-1, -1});
  FPDFPage_GenerateContent(p);
  FPDF_ClosePage(p);
  modified_ = true;
  return true;
}

bool Document::movePages(const std::vector<int>& pages, int destIndex) {
  if (pages.empty()) return false;
  closePages();
  sizes_.clear();
  bool ok = FPDF_MovePages(doc_, pages.data(), static_cast<unsigned long>(pages.size()), destIndex);
  if (ok) modified_ = true;
  return ok;
}

bool Document::importPages(Document& src, const std::vector<int>& pages, int at) {
  closePages();
  sizes_.clear();
  if (at < 0 || at > pageCount()) at = pageCount();
  bool ok;
  if (pages.empty()) {
    ok = FPDF_ImportPagesByIndex(doc_, src.doc_, nullptr, 0, at);
  } else {
    ok = FPDF_ImportPagesByIndex(doc_, src.doc_, pages.data(),
                                 static_cast<unsigned long>(pages.size()), at);
  }
  if (ok) modified_ = true;
  return ok;
}

std::unique_ptr<Document> Document::extractPages(const std::vector<int>& pages) {
  auto out = createNew();
  if (!out->importPages(*this, pages, 0)) return nullptr;
  FPDF_CopyViewerPreferences(out->doc_, doc_);
  return out;
}

std::unique_ptr<Document> Document::nUp(float outW, float outH, int cols, int rows) {
  FPDF_DOCUMENT nd = FPDF_ImportNPagesToOne(doc_, outW, outH, cols, rows);
  if (!nd) return nullptr;
  std::unique_ptr<Document> d(new Document());
  d->doc_ = nd;
  // Round-trip so the new document owns a self-contained memory image.
  auto bytes = d->saveToMemory(false);
  return openMemory(std::move(bytes));
}

// ---------------------------------------------------------------------------
// Annotations
// ---------------------------------------------------------------------------
std::vector<AnnotInfo> Document::annotations(int index) {
  std::vector<AnnotInfo> out;
  FPDF_PAGE p = page(index);
  if (!p) return out;
  int n = FPDFPage_GetAnnotCount(p);
  for (int i = 0; i < n; ++i) {
    FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, i);
    if (!a) continue;
    AnnotInfo info;
    info.index = i;
    info.type = fromSubtype(FPDFAnnot_GetSubtype(a));
    FS_RECTF r;
    if (FPDFAnnot_GetRect(a, &r)) info.rect = {r.left, r.top, r.right, r.bottom};
    unsigned int R = 0, G = 0, B = 0, A = 255;
    if (FPDFAnnot_GetColor(a, FPDFANNOT_COLORTYPE_Color, &R, &G, &B, &A))
      info.color = {static_cast<uint8_t>(R), static_cast<uint8_t>(G), static_cast<uint8_t>(B),
                    static_cast<uint8_t>(A)};
    else
      storedAnnotColor(a, &info.color);
    auto getStr = [&](const char* key) {
      return readUtf8([&](unsigned short* b, unsigned long n) {
        return FPDFAnnot_GetStringValue(a, key, b, n);
      });
    };
    info.contents = getStr("Contents");
    info.author = getStr("T");
    info.locked = FPDFAnnot_GetFlags(a) & FPDF_ANNOT_FLAG_LOCKED;
    FPDFPage_CloseAnnot(a);
    out.push_back(std::move(info));
  }
  return out;
}

int Document::annotationAt(int index, PointF pt) {
  auto list = annotations(index);
  for (int i = static_cast<int>(list.size()) - 1; i >= 0; --i) {
    const auto& a = list[i];
    if (a.type == AnnotType::Widget || a.type == AnnotType::Link || a.type == AnnotType::Popup)
      continue;
    RectF r = a.rect.normalized();
    if (pt.x >= r.left - 2 && pt.x <= r.right + 2 && pt.y >= r.bottom - 2 && pt.y <= r.top + 2)
      return a.index;
  }
  return -1;
}

bool Document::addMarkup(int index, AnnotType type, const std::vector<RectF>& rects, Color c,
                         const std::string& contents) {
  if (type != AnnotType::Highlight && type != AnnotType::Underline &&
      type != AnnotType::StrikeOut && type != AnnotType::Squiggly)
    return false;
  AnnotProps p;
  p.type = type;
  p.color = {c.r, c.g, c.b, 255};
  p.opacity = c.a / 255.f;
  p.quads = rects;
  int at = addAnnot(index, p);
  return at >= 0 && (contents.empty() || setAnnotationContents(index, at, contents));
}

bool Document::addInk(int index, const std::vector<std::vector<PointF>>& strokes, Color c,
                      float width) {
  AnnotProps p;
  p.type = AnnotType::Ink;
  p.color = {c.r, c.g, c.b, 255};
  p.opacity = c.a / 255.f;
  p.width = width;
  for (const auto& st : strokes)
    if (!st.empty()) p.strokes.push_back(st);
  return addAnnot(index, p) >= 0;
}

bool Document::addShape(int index, AnnotType type, RectF r, Color c, float width) {
  if (type != AnnotType::Square && type != AnnotType::Circle) return false;
  AnnotProps p;
  p.type = type;
  p.rect = r;
  p.color = {c.r, c.g, c.b, 255};
  p.opacity = c.a / 255.f;
  p.width = width;
  return addAnnot(index, p) >= 0;
}

bool Document::addNote(int index, PointF at, const std::string& text, Color c,
                       const std::string& author) {
  AnnotProps p;
  p.type = AnnotType::Text;
  p.rect = {at.x, at.y, at.x + 20, at.y - 20};
  p.color = c;
  p.text = text;
  int i = addAnnot(index, p);
  if (i < 0) return false;
  if (!author.empty()) {
    FPDF_ANNOTATION a = FPDFPage_GetAnnot(page(index), i);
    auto w = utf8ToUtf16(author);
    FPDFAnnot_SetStringValue(a, "T", wide(w));
    FPDFPage_CloseAnnot(a);
  }
  return true;
}

bool Document::setAnnotationContents(int index, int annotIndex, const std::string& text) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, annotIndex);
  if (!a) return false;
  auto w = utf8ToUtf16(text);
  bool ok = FPDFAnnot_SetStringValue(a, "Contents", wide(w));
  FPDFPage_CloseAnnot(a);
  if (ok) modified_ = true;
  return ok;
}

bool Document::setAnnotationLocked(int index, int annotIndex, bool locked) {
  FPDF_PAGE p = page(index);
  FPDF_ANNOTATION a = p ? FPDFPage_GetAnnot(p, annotIndex) : nullptr;
  if (!a) return false;
  const int f = FPDFAnnot_GetFlags(a);
  const bool ok = FPDFAnnot_SetFlags(a, locked ? f | FPDF_ANNOT_FLAG_LOCKED : f & ~FPDF_ANNOT_FLAG_LOCKED);
  FPDFPage_CloseAnnot(a);
  if (ok) modified_ = true;
  return ok;
}

bool Document::setLinkRect(int index, int annotIndex, RectF r) {
  FPDF_PAGE p = page(index);
  FPDF_ANNOTATION a = p ? FPDFPage_GetAnnot(p, annotIndex) : nullptr;
  if (!a) return false;
  r = r.normalized();
  const FS_RECTF fr{r.left, r.top, r.right, r.bottom};
  const bool ok = FPDFAnnot_GetSubtype(a) == FPDF_ANNOT_LINK &&
                  !(FPDFAnnot_GetFlags(a) & FPDF_ANNOT_FLAG_LOCKED) && FPDFAnnot_SetRect(a, &fr);
  FPDFPage_CloseAnnot(a);
  if (ok) modified_ = true;
  return ok;
}

bool Document::removeAnnotation(int index, int annotIndex) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  // Remove an attached Popup as well, if any.
  bool ok = FPDFPage_RemoveAnnot(p, annotIndex);
  if (ok) modified_ = true;
  return ok;
}

// ---------------------------------------------------------------------------
// Page content
// ---------------------------------------------------------------------------
bool Document::commitPage(int index) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  bool ok = FPDFPage_GenerateContent(p);
  // Text pages cache glyph positions; refresh after content changes.
  auto it = textPages_.find(index);
  if (it != textPages_.end()) {
    FPDFText_ClosePage(it->second);
    textPages_.erase(it);
  }
  if (ok) modified_ = true;
  return ok;
}

int Document::pageObjectCount(int index) {
  FPDF_PAGE p = page(index);
  return p ? FPDFPage_CountObjects(p) : 0;
}

#ifdef EASYPDF_WITH_HARFBUZZ
// A subset keeps the font's PostScript name, and PDFium names the embedded font after it, so
// two subsets of one font in a file would share a name and draw with each other's glyphs.
// Returns a copy of `sub` whose name table says "ABCDEF+<name>", the tag taken from a hash of
// the subset (same glyphs, same name; other glyphs, another name), as PDF subsets are named.
static hb_face_t* renameSubset(hb_face_t* orig, hb_face_t* sub) {  // sub: kept by the caller
  hb_blob_t* all = hb_face_reference_blob(sub);
  unsigned n = 0;
  const char* p = hb_blob_get_data(all, &n);
  uint64_t h = 1469598103934665603ull;  // FNV-1a
  for (unsigned i = 0; i < n; ++i) h = (h ^ uint8_t(p[i])) * 1099511628211ull;
  hb_face_t* parsed = hb_face_create(all, 0);  // a subset face lists no tables; its bytes do
  hb_blob_destroy(all);
  std::string ps(6, 'A');
  for (char& c : ps) c = char('A' + h % 26), h /= 26;
  ps += '+';
  char buf[64];
  unsigned len = sizeof buf;
  if (hb_ot_name_get_utf8(orig, HB_OT_NAME_ID_POSTSCRIPT_NAME, HB_LANGUAGE_INVALID, &len, buf) && len)
    for (unsigned i = 0; i < len; ++i)
      ps += (buf[i] > ' ' && buf[i] < 127 && !std::strchr("[](){}<>/%", buf[i])) ? buf[i] : '-';
  else
    ps += "Font";
  // name table, format 0: family (1), subfamily (2), full name (4) and PostScript name (6),
  // Windows Unicode BMP en-US, strings in UTF-16BE.
  const std::string regular = "Regular";
  const std::string* str[] = {&ps, &regular, &ps, &ps};
  const unsigned ids[] = {1, 2, 4, 6};
  std::string t;
  auto u16 = [&t](unsigned v) { t += char(v >> 8), t += char(v & 0xFF); };
  u16(0), u16(4), u16(6 + 12 * 4);
  unsigned off = 0;
  for (int i = 0; i < 4; ++i) {
    u16(3), u16(1), u16(0x409), u16(ids[i]), u16(unsigned(str[i]->size() * 2)), u16(off);
    off += unsigned(str[i]->size() * 2);
  }
  for (const std::string* x : str)
    for (char c : *x) u16(uint8_t(c));
  hb_face_t* b = hb_face_builder_create();
  hb_tag_t tags[64];
  unsigned count = 64;
  hb_face_get_table_tags(parsed, 0, &count, tags);
  for (unsigned i = 0; i < count; ++i) {
    if (tags[i] == HB_TAG('n', 'a', 'm', 'e')) continue;
    hb_blob_t* tb = hb_face_reference_table(parsed, tags[i]);
    hb_face_builder_add_table(b, tags[i], tb);
    hb_blob_destroy(tb);
  }
  hb_blob_t* nb = hb_blob_create(t.data(), unsigned(t.size()), HB_MEMORY_MODE_DUPLICATE, nullptr, nullptr);
  hb_face_builder_add_table(b, HB_TAG('n', 'a', 'm', 'e'), nb);
  hb_blob_destroy(nb);
  hb_face_destroy(parsed);
  return b;
}
#endif

// Reduce a TrueType font (or the first face of a .ttc collection) to the glyphs
// needed for `text`. Without this a single CJK label would embed a 5-20 MB font.
static bool prepareFont(std::vector<uint8_t>* data, const std::u16string& text,
                        std::string* error) {
#ifdef EASYPDF_WITH_HARFBUZZ
  hb_blob_t* blob = hb_blob_create(reinterpret_cast<const char*>(data->data()),
                                   static_cast<unsigned>(data->size()), HB_MEMORY_MODE_READONLY,
                                   nullptr, nullptr);
  hb_face_t* face = hb_face_create(blob, 0);
  hb_blob_destroy(blob);
  if (hb_face_get_glyph_count(face) == 0) {
    hb_face_destroy(face);
    if (error) *error = "not a valid font file";
    return false;
  }
  hb_blob_t* glyf = hb_face_reference_table(face, HB_TAG('g', 'l', 'y', 'f'));
  bool hasGlyf = hb_blob_get_length(glyf) > 0;
  hb_blob_destroy(glyf);
  if (!hasGlyf) {
    hb_face_destroy(face);
    if (error)
      *error = "PostScript-flavoured (CFF) OpenType fonts are not supported yet; "
               "choose a TrueType (.ttf/.ttc) font";
    return false;
  }
  hb_subset_input_t* in = hb_subset_input_create_or_fail();
  hb_set_t* uni = hb_subset_input_unicode_set(in);
  for (size_t i = 0; i < text.size(); ++i) {
    uint32_t c = text[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < text.size()) {
      c = 0x10000 + ((c - 0xD800) << 10) + (text[i + 1] - 0xDC00);
      ++i;
    }
    hb_set_add(uni, c);
  }
  hb_set_add(uni, ' ');
  // Layout tables are useless for PDF embedding.
  hb_set_t* drop = hb_subset_input_set(in, HB_SUBSET_SETS_DROP_TABLE_TAG);
  for (hb_tag_t t : {HB_TAG('G', 'S', 'U', 'B'), HB_TAG('G', 'P', 'O', 'S'),
                     HB_TAG('G', 'D', 'E', 'F'), HB_TAG('B', 'A', 'S', 'E'),
                     HB_TAG('J', 'S', 'T', 'F'), HB_TAG('D', 'S', 'I', 'G')})
    hb_set_add(drop, t);
  hb_face_t* sub = hb_subset_or_fail(face, in);
  hb_subset_input_destroy(in);
  if (!sub) {
    hb_face_destroy(face);
    return true;  // fall back to embedding the whole font
  }
  hb_face_t* named = renameSubset(face, sub);
  hb_face_destroy(face);
  hb_face_destroy(sub);
  hb_blob_t* out = hb_face_reference_blob(named);
  unsigned len = 0;
  const char* bytes = hb_blob_get_data(out, &len);
  if (len > 0) data->assign(bytes, bytes + len);
  hb_blob_destroy(out);
  hb_face_destroy(named);
  return true;
#else
  (void)data;
  (void)text;
  (void)error;
  return true;
#endif
}

// Creates a text object; returns nullptr on failure.
FPDF_PAGEOBJECT makeText(FPDF_DOCUMENT doc, const std::string& utf8, float size, Color c,
                                const std::string& fontFile, std::string* error) {
  std::u16string w = utf8ToUtf16(utf8);
  FPDF_FONT font = nullptr;
  if (fontFile.empty()) {
    if (!isLatin1Text(w)) {
      if (error) *error = "text contains non-Latin characters; please choose a font file (.ttf/.otf)";
      return nullptr;
    }
    font = FPDFText_LoadStandardFont(doc, "Helvetica");
  } else {
    std::vector<uint8_t> data;
    if (!readFile(fontFile, &data)) {
      if (error) *error = "cannot read font file " + fontFile;
      return nullptr;
    }
    if (!prepareFont(&data, w, error)) return nullptr;
    font = FPDFText_LoadFont(doc, data.data(), static_cast<uint32_t>(data.size()),
                             FPDF_FONT_TRUETYPE, /*cid=*/1);
  }
  if (!font) {
    if (error) *error = "font could not be loaded (TrueType/OpenType .ttf/.otf required)";
    return nullptr;
  }
  FPDF_PAGEOBJECT obj = FPDFPageObj_CreateTextObj(doc, font, size);
  FPDFFont_Close(font);
  if (!obj) return nullptr;
  FPDFText_SetText(obj, wide(w));
  FPDFPageObj_SetFillColor(obj, c.r, c.g, c.b, c.a);
  return obj;
}

bool Document::addText(int index, PointF baseline, const std::string& utf8, float fontSize, Color c,
                       const std::string& fontFile, float rotationDeg, std::string* error,
                       bool markAdded) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  FPDF_PAGEOBJECT obj = makeText(doc_, utf8, fontSize, c, fontFile, error);
  if (!obj) return false;
  double rad = rotationDeg * M_PI / 180.0;
  double cs = std::cos(rad), sn = std::sin(rad);
  FPDFPageObj_Transform(obj, cs, sn, -sn, cs, baseline.x, baseline.y);
  if (markAdded) FPDFPageObj_AddMark(obj, kAddedMark);  // the Select tool can pick it (0.7.1)
  FPDFPage_InsertObject(p, obj);
  return commitPage(index);
}

bool hasAddedMark(FPDF_PAGEOBJECT o) {
  for (int i = 0, n = FPDFPageObj_CountMarks(o); i < n; ++i) {
    unsigned short buf[32];
    unsigned long len = 0;
    if (!FPDFPageObjMark_GetName(FPDFPageObj_GetMark(o, i), buf, sizeof buf, &len) || len != 26)
      continue;
    bool same = true;
    for (int k = 0; k < 12 && same; ++k) same = buf[k] == static_cast<unsigned char>(kAddedMark[k]);
    if (same) return true;
  }
  return false;
}

bool Document::isAddedText(int index, int obj) {
  FPDF_PAGE p = page(index);
  if (!p || obj < 0 || obj >= FPDFPage_CountObjects(p)) return false;
  FPDF_PAGEOBJECT o = FPDFPage_GetObject(p, obj);
  return FPDFPageObj_GetType(o) == FPDF_PAGEOBJ_TEXT && hasAddedMark(o);
}

static FPDF_BITMAP toBitmap(const Image& img, float opacity, std::vector<uint8_t>* storage) {
  *storage = img.pixels;
  if (opacity < 1.f) {
    for (int y = 0; y < img.height; ++y) {
      uint8_t* row = storage->data() + static_cast<size_t>(y) * img.stride;
      for (int x = 0; x < img.width; ++x) row[x * 4 + 3] = static_cast<uint8_t>(row[x * 4 + 3] * opacity);
    }
  }
  bool hasAlpha = false;
  for (int y = 0; y < img.height && !hasAlpha; ++y) {
    const uint8_t* row = storage->data() + static_cast<size_t>(y) * img.stride;
    for (int x = 0; x < img.width; ++x)
      if (row[x * 4 + 3] != 255) {
        hasAlpha = true;
        break;
      }
  }
  return FPDFBitmap_CreateEx(img.width, img.height, hasAlpha ? FPDFBitmap_BGRA : FPDFBitmap_BGRx,
                             storage->data(), img.stride);
}

bool Document::addImage(int index, RectF r, const Image& img, float opacity) {
  FPDF_PAGE p = page(index);
  if (!p || img.isNull()) return false;
  r = r.normalized();
  std::vector<uint8_t> storage;
  FPDF_BITMAP bmp = toBitmap(img, opacity, &storage);
  if (!bmp) return false;
  FPDF_PAGEOBJECT obj = FPDFPageObj_NewImageObj(doc_);
  bool ok = obj && FPDFImageObj_SetBitmap(&p, 1, obj, bmp);
  FPDFBitmap_Destroy(bmp);
  if (!ok) {
    if (obj) FPDFPageObj_Destroy(obj);
    return false;
  }
  FPDFImageObj_SetMatrix(obj, r.width(), 0, 0, r.height(), r.left, r.bottom);
  FPDFPage_InsertObject(p, obj);
  return commitPage(index);
}

namespace {
struct MemAccess {
  const std::vector<uint8_t>* data;
};
int getBlock(void* param, unsigned long pos, unsigned char* buf, unsigned long size) {
  auto* m = static_cast<MemAccess*>(param);
  if (pos + size > m->data->size()) return 0;
  std::memcpy(buf, m->data->data() + pos, size);
  return 1;
}
}  // namespace

bool Document::addJpeg(int index, RectF r, const std::string& jpegPath) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  std::vector<uint8_t> data;
  if (!readFile(jpegPath, &data) || data.size() < 4) return false;
  MemAccess m{&data};
  FPDF_FILEACCESS fa;
  fa.m_FileLen = static_cast<unsigned long>(data.size());
  fa.m_GetBlock = getBlock;
  fa.m_Param = &m;
  FPDF_PAGEOBJECT obj = FPDFPageObj_NewImageObj(doc_);
  if (!obj || !FPDFImageObj_LoadJpegFileInline(&p, 1, obj, &fa)) {
    if (obj) FPDFPageObj_Destroy(obj);
    return false;
  }
  r = r.normalized();
  FPDFImageObj_SetMatrix(obj, r.width(), 0, 0, r.height(), r.left, r.bottom);
  FPDFPage_InsertObject(p, obj);
  return commitPage(index);
}

bool Document::addRect(int index, RectF r, Color fill, Color stroke, float strokeWidth) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  r = r.normalized();
  FPDF_PAGEOBJECT obj = FPDFPageObj_CreateNewRect(r.left, r.bottom, r.width(), r.height());
  if (!obj) return false;
  FPDFPageObj_SetFillColor(obj, fill.r, fill.g, fill.b, fill.a);
  bool doStroke = strokeWidth > 0 && stroke.a > 0;
  if (doStroke) {
    FPDFPageObj_SetStrokeColor(obj, stroke.r, stroke.g, stroke.b, stroke.a);
    FPDFPageObj_SetStrokeWidth(obj, strokeWidth);
  }
  FPDFPath_SetDrawMode(obj, fill.a > 0 ? FPDF_FILLMODE_WINDING : FPDF_FILLMODE_NONE, doStroke);
  FPDFPage_InsertObject(p, obj);
  return commitPage(index);
}

bool Document::flattenPage(int index) {
  FPDF_PAGE p = page(index);
  if (!p) return false;
  int r = FPDFPage_Flatten(p, FLAT_NORMALDISPLAY);
  closePages();  // page must be reloaded after flattening
  if (r == FLATTEN_SUCCESS) modified_ = true;
  return r != FLATTEN_FAIL;
}

// Map a point given in the *displayed* page frame (origin bottom-left, rotation applied)
// into raw page space.
static PointF displayToRaw(Document& d, int index, float X, float Y) {
  SizeF s = d.pageSize(index);
  // device coords at scale 1: y grows downward
  return d.deviceToPage(index, 1.f, X, s.height - Y);
}

bool Document::addWatermark(const std::string& text, float fontSize, Color c, float rotationDeg,
                            const std::string& fontFile) {
  for (int i = 0; i < pageCount(); ++i) {
    FPDF_PAGE p = page(i);
    if (!p) return false;
    FPDF_PAGEOBJECT obj = makeText(doc_, text, fontSize, c, fontFile, nullptr);
    if (!obj) return false;
    float l, b, r, t;
    FPDFPageObj_GetBounds(obj, &l, &b, &r, &t);
    float w = r - l, h = t - b;
    SizeF s = pageSize(i);
    PointF centre = displayToRaw(*this, i, s.width / 2, s.height / 2);
    double rad = (rotationDeg + 90.0 * pageRotation(i)) * M_PI / 180.0;
    double cs = std::cos(rad), sn = std::sin(rad);
    FPDFPageObj_Transform(obj, 1, 0, 0, 1, -w / 2 - l, -h / 2 - b);
    FPDFPageObj_Transform(obj, cs, sn, -sn, cs, centre.x, centre.y);
    FPDFPage_InsertObject(p, obj);
    if (!commitPage(i)) return false;
  }
  return true;
}

bool Document::addPageNumbers(const std::string& pattern, float fontSize, int position, Color c) {
  HeaderFooterOptions o;
  (position == 2 ? o.headerRight : position == 1 ? o.footerRight : o.footerCenter) = pattern;
  o.fontSize = fontSize;
  o.color = c;
  o.margin = 24.f;
  return addHeaderFooter(o);
}

bool Document::appendImagePage(const std::string& imagePath, bool fitA4, std::string* error) {
  bool isJpeg = false;
  {
    uint8_t m[3] = {0, 0, 0};
    isJpeg = fileio::readHead(imagePath, m, 3) && m[0] == 0xFF && m[1] == 0xD8 && m[2] == 0xFF;
  }
  Image img = Image::fromFile(imagePath, error);
  if (img.isNull()) return false;
  float iw = img.width * 0.75f, ih = img.height * 0.75f;  // 96 dpi -> pt
  float pw = iw, ph = ih;
  RectF dst{0, ih, iw, 0};
  if (fitA4) {
    bool landscape = iw > ih;
    pw = landscape ? 842.f : 595.f;
    ph = landscape ? 595.f : 842.f;
    const float margin = 18.f;
    float k = std::min((pw - 2 * margin) / iw, (ph - 2 * margin) / ih);
    k = std::min(k, 1.f);  // never upscale
    float w = iw * k, h = ih * k;
    dst = {(pw - w) / 2, (ph + h) / 2, (pw + w) / 2, (ph - h) / 2};
  }
  int at = pageCount();
  if (!insertBlankPage(at, pw, ph)) return false;
  bool ok = isJpeg ? addJpeg(at, dst, imagePath) : addImage(at, dst, img);
  if (!ok && error) *error = "failed to place image";
  return ok;
}

// ---------------------------------------------------------------------------
// Forms
// ---------------------------------------------------------------------------
std::vector<FormFieldInfo> Document::formFields() {
  std::vector<FormFieldInfo> out;
  if (!form_) return out;
  for (int i = 0; i < pageCount(); ++i) {
    FPDF_PAGE p = page(i);
    int n = FPDFPage_GetAnnotCount(p);
    for (int k = 0; k < n; ++k) {
      FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, k);
      if (!a) continue;
      if (FPDFAnnot_GetSubtype(a) == FPDF_ANNOT_WIDGET) {
        FormFieldInfo f;
        f.page = i;
        f.name = readUtf8([&](unsigned short* b, unsigned long n) {
          return FPDFAnnot_GetFormFieldName(form_, a, b, n);
        });
        f.value = readUtf8([&](unsigned short* b, unsigned long n) {
          return FPDFAnnot_GetFormFieldValue(form_, a, b, n);
        });
        f.type = FPDFAnnot_GetFormFieldType(form_, a);
        if (f.type == FPDF_FORMFIELD_CHECKBOX || f.type == FPDF_FORMFIELD_RADIOBUTTON)
          f.value = FPDFAnnot_IsChecked(form_, a) ? "on" : "off";
        FS_RECTF r;
        if (FPDFAnnot_GetRect(a, &r)) f.rect = {r.left, r.top, r.right, r.bottom};
        out.push_back(std::move(f));
      }
      FPDFPage_CloseAnnot(a);
    }
  }
  return out;
}

bool Document::setFormFieldValue(const std::string& name, const std::string& value) {
  if (!form_) return false;
  bool done = false;
  for (int i = 0; i < pageCount() && !done; ++i) {
    FPDF_PAGE p = page(i);
    int n = FPDFPage_GetAnnotCount(p);
    for (int k = 0; k < n && !done; ++k) {
      FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, k);
      if (!a) continue;
      if (FPDFAnnot_GetSubtype(a) == FPDF_ANNOT_WIDGET) {
        if (readUtf8([&](unsigned short* b, unsigned long n) {
              return FPDFAnnot_GetFormFieldName(form_, a, b, n);
            }) == name) {
          int type = FPDFAnnot_GetFormFieldType(form_, a);
          FS_RECTF r;
          FPDFAnnot_GetRect(a, &r);
          double cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
          if (type == FPDF_FORMFIELD_TEXTFIELD || type == FPDF_FORMFIELD_COMBOBOX) {
            if (type == FPDF_FORMFIELD_COMBOBOX) {
              int cnt = FPDFAnnot_GetOptionCount(form_, a);
              for (int o = 0; o < cnt; ++o) {
                if (readUtf8([&](unsigned short* b, unsigned long n) {
                      return FPDFAnnot_GetOptionLabel(form_, a, o, b, n);
                    }) == value) {
                  FORM_SetFocusedAnnot(form_, a);
                  done = FORM_SetIndexSelected(form_, p, o, true);
                  break;
                }
              }
            }
            if (!done) {
              FORM_SetFocusedAnnot(form_, a);
              FORM_SelectAllText(form_, p);
              auto w = utf8ToUtf16(value);
              FORM_ReplaceSelection(form_, p, wide(w));
              done = true;
            }
            FORM_ForceToKillFocus(form_);
          } else if (type == FPDF_FORMFIELD_CHECKBOX || type == FPDF_FORMFIELD_RADIOBUTTON) {
            bool want = value == "on" || value == "true" || value == "1" || value == "yes";
            if (FPDFAnnot_IsChecked(form_, a) != want) {
              FORM_OnLButtonDown(form_, p, 0, cx, cy);
              FORM_OnLButtonUp(form_, p, 0, cx, cy);
            }
            FORM_ForceToKillFocus(form_);
            done = true;
          }
        }
      }
      FPDFPage_CloseAnnot(a);
    }
  }
  if (done) modified_ = true;
  return done;
}

bool Document::formMouseDown(int index, PointF p) {
  formUsed_ = formUsed_ || form_;  // a field may now have focus (and soon typed text)
  return form_ && FORM_OnLButtonDown(form_, page(index), 0, p.x, p.y);
}
bool Document::formMouseUp(int index, PointF p) {
  formUsed_ = formUsed_ || form_;
  return form_ && FORM_OnLButtonUp(form_, page(index), 0, p.x, p.y);
}
bool Document::formMouseMove(int index, PointF p) {
  return form_ && FORM_OnMouseMove(form_, page(index), 0, p.x, p.y);
}
bool Document::formChar(int index, uint32_t cp) {
  formUsed_ = formUsed_ || form_;
  return form_ && FORM_OnChar(form_, page(index), static_cast<int>(cp), 0);
}
bool Document::formKeyDown(int index, int key, int mods) {
  formUsed_ = formUsed_ || form_;
  return form_ && FORM_OnKeyDown(form_, page(index), key, mods);
}
bool Document::formHasFieldAt(int index, PointF p) {
  return form_ && FPDFPage_HasFormFieldAtPoint(form_, page(index), p.x, p.y) >= 0;
}
void Document::formKillFocus() {
  if (form_) FORM_ForceToKillFocus(form_);
}

// ---------------------------------------------------------------------------
// qpdf
// ---------------------------------------------------------------------------
bool Document::saveWithQpdf(const std::string& path, const WriteOptions& opt, std::string* error) {
#ifdef EASYPDF_WITH_QPDF
  std::vector<uint8_t> bytes = saveToMemory(false);
  if (bytes.empty()) {
    if (error) *error = "PDFium failed to serialise the document";
    return false;
  }
  const std::string tmp = path + ".easypdf-tmp";
  try {
    QPDF q;
    q.processMemoryFile("document", reinterpret_cast<const char*>(bytes.data()), bytes.size(),
                        password_.empty() ? nullptr : password_.c_str());
    {
      QPDFWriter w(q, tmp.c_str());
      if (opt.encrypt) {
        std::string owner = opt.ownerPassword.empty() ? opt.userPassword : opt.ownerPassword;
        w.setR6EncryptionParameters(opt.userPassword.c_str(), owner.c_str(),
                                    /*accessibility*/ true, opt.allowCopy,
                                    /*assemble*/ opt.allowModify, /*annotate*/ opt.allowModify,
                                    /*form filling*/ true, opt.allowModify,
                                    opt.allowPrint ? qpdf_r3p_full : qpdf_r3p_none,
                                    /*encrypt metadata*/ true);
      } else {
        w.setPreserveEncryption(false);
      }
      if (opt.optimize) {
        w.setObjectStreamMode(qpdf_o_generate);
        w.setCompressStreams(true);
        w.setRecompressFlate(true);
        Pl_Flate::setCompressionLevel(9);
      }
      if (opt.linearize) w.setLinearization(true);
      w.write();
    }
    releaseFile(path);
    if (!fileio::replace(tmp, path)) {
      fileio::remove(tmp);
      if (error) *error = "cannot write file: " + path;
      return false;
    }
    return true;
  } catch (std::exception& e) {
    fileio::remove(tmp);  // a half-written copy
    if (error) *error = std::string("qpdf: ") + e.what();
    return false;
  }
#else
  (void)path;
  (void)opt;
  if (error) *error = "built without qpdf support";
  return false;
#endif
}

// ---------------------------------------------------------------------------
// History
// ---------------------------------------------------------------------------
// Oldest undo steps go first, then the redo steps furthest away; the newest undo step and the
// next redo step stay.
void History::trim() {
  size_t drop = 0;
  while (undo_.size() - drop > 1 && (undo_.size() - drop > max_ || bytes_ > maxBytes_))
    bytes_ -= undo_[drop++].size();
  undo_.erase(undo_.begin(), undo_.begin() + std::ptrdiff_t(drop));
  drop = 0;
  while (drop + 1 < redo_.size() && bytes_ > maxBytes_) bytes_ -= redo_[drop++].size();
  redo_.erase(redo_.begin(), redo_.begin() + std::ptrdiff_t(drop));
}

void History::push(std::vector<uint8_t> snapshot) {
  for (const auto& r : redo_) bytes_ -= r.size();
  redo_.clear();
  bytes_ += snapshot.size();
  undo_.push_back(std::move(snapshot));
  trim();
}

std::vector<uint8_t> History::undo(std::vector<uint8_t> current) {
  if (undo_.empty()) return {};
  auto s = std::move(undo_.back());
  undo_.pop_back();
  bytes_ += current.size();
  bytes_ -= s.size();
  redo_.push_back(std::move(current));
  trim();
  return s;
}

std::vector<uint8_t> History::redo(std::vector<uint8_t> current) {
  if (redo_.empty()) return {};
  auto s = std::move(redo_.back());
  redo_.pop_back();
  bytes_ += current.size();
  bytes_ -= s.size();
  undo_.push_back(std::move(current));
  trim();
  return s;
}

}  // namespace easypdf

