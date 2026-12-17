// easypdf-xfa-helper: lays out a dynamic XFA form with an XFA-enabled PDFium (V8 build) and
// writes a static PDF of page images. It runs as its own process so that the 30-45 MB V8 PDFium
// never loads into the app and a crash in V8/XFA cannot take the app down.
//
//   easypdf-xfa-helper count   IN
//   easypdf-xfa-helper flatten IN OUT DPI
//
// The password, if any, is the first line on stdin (never on the command line). Output lines on
// stdout: "pages N", "page I" (progress), "ok", or "error: ...". Exit code 0 on success.
//
// PDFium is loaded at run time from the helper's own folder (libpdfium.so / pdfium.dll /
// libpdfium.dylib, or EASYPDF_XFA_PDFIUM), so the helper builds without the V8 SDK and needs no
// import library.

#include <fpdf_edit.h>
#include <fpdf_formfill.h>
#include <fpdf_save.h>
#include <fpdfview.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

namespace {

#define XFA_FUNCS(X)                                                                         \
  X(FPDF_InitLibraryWithConfig) X(FPDF_DestroyLibrary) X(FPDF_LoadMemDocument64)            \
  X(FPDF_GetLastError) X(FPDF_CloseDocument) X(FPDF_GetPageCount) X(FPDF_LoadPage)          \
  X(FPDF_ClosePage) X(FPDF_GetPageWidthF) X(FPDF_GetPageHeightF) X(FPDF_RenderPageBitmap)   \
  X(FPDFBitmap_Create) X(FPDFBitmap_FillRect) X(FPDFBitmap_GetBuffer)                       \
  X(FPDFBitmap_GetStride) X(FPDFBitmap_Destroy) X(FPDFDOC_InitFormFillEnvironment)          \
  X(FPDFDOC_ExitFormFillEnvironment) X(FPDF_LoadXFA) X(FORM_OnAfterLoadPage)                \
  X(FORM_OnBeforeClosePage) X(FPDF_FFLDraw) X(FPDF_CreateNewDocument) X(FPDFPage_New)       \
  X(FPDFPageObj_NewImageObj) X(FPDFImageObj_LoadJpegFileInline) X(FPDFPageObj_SetMatrix)    \
  X(FPDFPage_InsertObject) X(FPDFPage_GenerateContent) X(FPDF_SaveAsCopy) X(FPDF_GetFormType)

struct Api {
#define X(n) decltype(&::n) n = nullptr;
  XFA_FUNCS(X)
#undef X
} P;

void say(const std::string& s) {
  std::fwrite(s.data(), 1, s.size(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
}
int fail(const std::string& s) {
  say("error: " + s);
  return 1;
}

#ifdef _WIN32
std::string narrow(const std::wstring& w) {
  int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(len, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), &s[0], len, nullptr, nullptr);
  return s;
}
#endif

std::string exeDir() {
#ifdef _WIN32
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
  std::wstring w(buf, n);
  w.resize(w.find_last_of(L"\\/") + 1);
  return narrow(w);
#elif defined(__APPLE__)
  char buf[4096];
  uint32_t size = sizeof buf;
  if (_NSGetExecutablePath(buf, &size) != 0) return "./";
  std::string s(buf);
  return s.substr(0, s.find_last_of('/') + 1);
#else
  char buf[4096];
  ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
  if (n <= 0) return "./";
  std::string s(buf, size_t(n));
  return s.substr(0, s.find_last_of('/') + 1);
#endif
}

#ifdef _WIN32
std::wstring wide(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), &w[0], n);
  return w;
}
FILE* openFile(const std::string& p, const char* mode) {
  return _wfopen(wide(p).c_str(), mode[0] == 'r' ? L"rb" : L"wb");
}
#else
FILE* openFile(const std::string& p, const char* mode) { return std::fopen(p.c_str(), mode[0] == 'r' ? "rb" : "wb"); }
#endif

bool loadPdfium(std::string& err) {
  std::string path;
#ifdef _WIN32
  if (const wchar_t* e = _wgetenv(L"EASYPDF_XFA_PDFIUM")) path = narrow(e);
#else
  if (const char* e = std::getenv("EASYPDF_XFA_PDFIUM")) path = e;
#endif
#ifdef _WIN32
  if (path.empty()) path = exeDir() + "pdfium.dll";
  // LOAD_WITH_ALTERED_SEARCH_PATH: the DLL's own folder first, never the app's pdfium.dll.
  HMODULE lib = LoadLibraryExW(wide(path).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
  auto sym = [&](const char* n) { return reinterpret_cast<void*>(GetProcAddress(lib, n)); };
#else
#ifdef __APPLE__
  if (path.empty()) path = exeDir() + "libpdfium.dylib";
#else
  if (path.empty()) path = exeDir() + "libpdfium.so";
#endif
  void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  auto sym = [&](const char* n) { return dlsym(lib, n); };
#endif
  if (!lib) {
    err = "the XFA engine (PDFium with V8/XFA) is not installed: " + path +
          " is missing; run fetch-pdfium-xfa (.ps1 on Windows, .sh elsewhere) from the plugins/xfa folder to get it";
    return false;
  }
#define X(n)                                                     \
  P.n = reinterpret_cast<decltype(&::n)>(sym(#n));               \
  if (!P.n) {                                                    \
    err = path + " lacks " #n ": it is not an XFA-enabled PDFium"; \
    return false;                                                \
  }
  XFA_FUNCS(X)
#undef X
  return true;
}

std::string readAll(const std::string& path) {
  std::string d;
  if (FILE* f = openFile(path, "r")) {
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) d.append(buf, n);
    std::fclose(f);
  }
  return d;
}

std::string pdfError(unsigned long e) {
  switch (e) {
    case FPDF_ERR_FILE: return "cannot open the file";
    case FPDF_ERR_FORMAT: return "not a PDF or damaged";
    case FPDF_ERR_PASSWORD: return "wrong password";
    case FPDF_ERR_SECURITY: return "unsupported security handler";
    default: return "cannot load the PDF (error " + std::to_string(e) + ")";
  }
}

// An XFA document needs a form-fill environment (version 2, XFA enabled) before FPDF_LoadXFA.
// Every callback may be null: PDFium checks them.
struct Form {
  FPDF_FORMFILLINFO info{};
  IPDF_JSPLATFORM js{};
  FPDF_FORMHANDLE handle = nullptr;
};

struct Doc {
  std::string data;
  FPDF_DOCUMENT doc = nullptr;
  Form form;
  int pages = 0;
  ~Doc() {
    if (form.handle) P.FPDFDOC_ExitFormFillEnvironment(form.handle);
    if (doc) P.FPDF_CloseDocument(doc);
  }
  bool open(const std::string& path, const std::string& password, std::string& err) {
    data = readAll(path);
    if (data.empty()) return err = "cannot read " + path, false;
    doc = P.FPDF_LoadMemDocument64(data.data(), data.size(), password.empty() ? nullptr : password.c_str());
    if (!doc) return err = pdfError(P.FPDF_GetLastError()), false;
    form.js.version = 3;
    form.info.version = 2;
    form.info.m_pJsPlatform = &form.js;
    form.info.xfa_disabled = 0;
    form.handle = P.FPDFDOC_InitFormFillEnvironment(doc, &form.info);
    if (!form.handle) return err = "cannot start the form engine", false;
    if (!P.FPDF_LoadXFA(doc)) {
      // A static (foreground) form still has its PDF pages and AcroForm: draw those.
      if (P.FPDF_GetFormType(doc) == FORMTYPE_XFA_FULL) return err = "the XFA form could not be laid out", false;
      say("note: XFA layout failed; using the PDF pages and their AcroForm");
    }
    pages = P.FPDF_GetPageCount(doc);
    if (pages <= 0) return err = "the XFA form has no pages", false;
    return true;
  }
};

struct Sink : FPDF_FILEWRITE {
  FILE* f = nullptr;
  bool ok = true;
};
int writeBlock(FPDF_FILEWRITE* w, const void* d, unsigned long n) {
  Sink* s = static_cast<Sink*>(w);
  s->ok = s->ok && std::fwrite(d, 1, n, s->f) == n;
  return s->ok;
}

struct MemReader {
  const std::string* d;
};
int readBlock(void* param, unsigned long pos, unsigned char* buf, unsigned long n) {
  const std::string* d = static_cast<MemReader*>(param)->d;
  if (pos + n < pos || pos + n > d->size()) return 0;
  std::memcpy(buf, d->data() + pos, n);
  return 1;
}

void appendBytes(void* ctx, void* d, int n) { static_cast<std::string*>(ctx)->append(static_cast<char*>(d), size_t(n)); }

int flatten(Doc& in, const std::string& outPath, int dpi) {
  FPDF_DOCUMENT out = P.FPDF_CreateNewDocument();
  if (!out) return fail("cannot create the output");
  std::vector<std::string> jpegs(1);  // only the current page's JPEG must stay alive until insertion
  std::vector<unsigned char> rgb;
  std::string err;
  for (int i = 0; i < in.pages && err.empty(); ++i) {
    say("page " + std::to_string(i));
    FPDF_PAGE page = P.FPDF_LoadPage(in.doc, i);
    if (!page) {
      err = "cannot lay out page " + std::to_string(i + 1);
      break;
    }
    P.FORM_OnAfterLoadPage(page, in.form.handle);
    const float w = P.FPDF_GetPageWidthF(page), h = P.FPDF_GetPageHeightF(page);
    const int pw = std::max(1, int(w * dpi / 72 + 0.5f)), ph = std::max(1, int(h * dpi / 72 + 0.5f));
    FPDF_BITMAP bmp = pw * double(ph) < 200e6 ? P.FPDFBitmap_Create(pw, ph, 0) : nullptr;
    if (!bmp) {
      err = "page " + std::to_string(i + 1) + " is too large at " + std::to_string(dpi) + " dpi";
    } else {
      P.FPDFBitmap_FillRect(bmp, 0, 0, pw, ph, 0xFFFFFFFF);
      P.FPDF_RenderPageBitmap(bmp, page, 0, 0, pw, ph, 0, FPDF_ANNOT | FPDF_PRINTING);
      P.FPDF_FFLDraw(in.form.handle, bmp, page, 0, 0, pw, ph, 0, FPDF_ANNOT | FPDF_PRINTING);
      const unsigned char* src = static_cast<const unsigned char*>(P.FPDFBitmap_GetBuffer(bmp));
      const int stride = P.FPDFBitmap_GetStride(bmp);
      rgb.resize(size_t(pw) * ph * 3);
      for (int y = 0; y < ph; ++y) {
        const unsigned char* s = src + size_t(y) * stride;
        unsigned char* d = rgb.data() + size_t(y) * pw * 3;
        for (int x = 0; x < pw; ++x, s += 4, d += 3) d[0] = s[2], d[1] = s[1], d[2] = s[0];
      }
      P.FPDFBitmap_Destroy(bmp);
      std::string& jpeg = jpegs[0];
      jpeg.clear();
      if (!stbi_write_jpg_to_func(appendBytes, &jpeg, pw, ph, 3, rgb.data(), 88)) err = "cannot encode page image";
    }
    P.FORM_OnBeforeClosePage(page, in.form.handle);
    P.FPDF_ClosePage(page);
    if (!err.empty()) break;

    FPDF_PAGE op = P.FPDFPage_New(out, i, w, h);
    FPDF_PAGEOBJECT img = op ? P.FPDFPageObj_NewImageObj(out) : nullptr;
    MemReader mr{&jpegs[0]};
    FPDF_FILEACCESS fa{};
    fa.m_FileLen = static_cast<unsigned long>(jpegs[0].size());
    fa.m_GetBlock = readBlock;
    fa.m_Param = &mr;
    FS_MATRIX m{w, 0, 0, h, 0, 0};
    if (!img || !P.FPDFImageObj_LoadJpegFileInline(&op, 1, img, &fa) || !P.FPDFPageObj_SetMatrix(img, &m)) {
      err = "cannot build output page " + std::to_string(i + 1);
    } else {
      P.FPDFPage_InsertObject(op, img);
      if (!P.FPDFPage_GenerateContent(op)) err = "cannot build output page " + std::to_string(i + 1);
    }
    if (op) P.FPDF_ClosePage(op);
  }
  if (err.empty()) {
    Sink s;
    s.version = 1;
    s.WriteBlock = writeBlock;
    s.f = openFile(outPath, "w");
    if (!s.f) {
      err = "cannot write " + outPath;
    } else {
      if (!P.FPDF_SaveAsCopy(out, &s, FPDF_NO_INCREMENTAL) || !s.ok) err = "cannot write " + outPath;
      if (std::fclose(s.f) != 0) err = "cannot write " + outPath;
    }
  }
  P.FPDF_CloseDocument(out);
  if (!err.empty()) return fail(err);
  say("ok");
  return 0;
}

int run(const std::vector<std::string>& argv) {
  const size_t argc = argv.size();
  const std::string cmd = argc > 1 ? argv[1] : "";
  if (!((cmd == "count" && argc == 3) || (cmd == "flatten" && argc == 5))) {
    std::fprintf(stderr, "usage: easypdf-xfa-helper count IN | flatten IN OUT DPI  (password on stdin)\n");
    return 2;
  }
  std::string password;
  {
    char buf[1024];
    if (std::fgets(buf, sizeof buf, stdin)) password = buf;
    while (!password.empty() && (password.back() == '\n' || password.back() == '\r')) password.pop_back();
  }
  std::string err;
  if (!loadPdfium(err)) return fail(err);
  FPDF_LIBRARY_CONFIG cfg{};
  cfg.version = 2;  // V8 isolate and platform made by PDFium itself
  P.FPDF_InitLibraryWithConfig(&cfg);
  int rc;
  {
    Doc d;
    if (!d.open(argv[2], password, err)) {
      rc = fail(err);
    } else {
      say("pages " + std::to_string(d.pages));
      rc = cmd == "count" ? (say("ok"), 0)
                          : flatten(d, argv[3], std::max(72, std::min(600, std::atoi(argv[4].c_str()))));
    }
  }
  P.FPDF_DestroyLibrary();
  return rc;
}

}  // namespace

#ifdef _WIN32
// wmain (linked with -municode): the arguments arrive as UTF-16, so file names in any language
// survive (main's argv is in the ANSI code page).
int wmain(int argc, wchar_t** wargv) {
  std::vector<std::string> args;
  for (int i = 0; i < argc; ++i) args.push_back(narrow(wargv[i]));
  return run(args);
}
#else
int main(int argc, char** argv) { return run(std::vector<std::string>(argv, argv + argc)); }
#endif
