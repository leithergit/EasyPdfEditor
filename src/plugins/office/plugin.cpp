// EasyPdf Editor "office" plugin: entry point, format dispatch and small shared helpers
// (files, environment, ZIP writer, PNG/JPEG encoding via stb).
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include "office.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

namespace office {

bool Err::set(const std::string& msg) const {
  if (buf && len > 0) {
    std::snprintf(buf, static_cast<size_t>(len), "%s", msg.c_str());
  }
  return false;
}

void logf(const EpHost* host, const std::string& msg) {
  if (host && host->log) host->log(host->ctx, msg.c_str());
}

bool progress(const EpHost* host, int done, int total) {
  return !host || !host->progress || host->progress(host->ctx, done, total) != 0;
}

#ifdef _WIN32
static std::wstring wide(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}
static std::string narrow(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}
#endif

std::string getEnv(const char* name) {
#ifdef _WIN32
  wchar_t buf[4096];
  DWORD n = GetEnvironmentVariableW(wide(name).c_str(), buf, 4096);
  return n == 0 || n >= 4096 ? std::string() : narrow(std::wstring(buf, n));
#else
  const char* v = std::getenv(name);
  return v ? v : "";
#endif
}

std::string tempDir() {
#ifdef _WIN32
  wchar_t buf[MAX_PATH + 1];
  DWORD n = GetTempPathW(MAX_PATH + 1, buf);
  std::string s = n ? narrow(std::wstring(buf, n)) : std::string(".");
  while (!s.empty() && (s.back() == '\\' || s.back() == '/')) s.pop_back();
  return s;
#else
  std::string s = getEnv("TMPDIR");
  if (s.empty()) s = "/tmp";
  while (s.size() > 1 && s.back() == '/') s.pop_back();
  return s;
#endif
}

static FILE* openFile(const std::string& p, const char* mode) {
#ifdef _WIN32
  std::wstring m(mode, mode + std::strlen(mode));
  return _wfopen(wide(p).c_str(), m.c_str());
#else
  return std::fopen(p.c_str(), mode);
#endif
}

bool fileExists(const std::string& path) {
#ifdef _WIN32
  DWORD a = GetFileAttributesW(wide(path).c_str());
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
#endif
}

bool readFile(const std::string& path, std::string* out) {
  FILE* f = openFile(path, "rb");
  if (!f) return false;
  out->clear();
  char buf[65536];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out->append(buf, n);
  std::fclose(f);
  return true;
}

bool writeFile(const std::string& path, const std::string& data) {
  FILE* f = openFile(path, "wb");
  if (!f) return false;
  bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
  ok = std::fclose(f) == 0 && ok;
  return ok;
}

bool removeFile(const std::string& path) {
#ifdef _WIN32
  return DeleteFileW(wide(path).c_str()) != 0;
#else
  return unlink(path.c_str()) == 0;
#endif
}

bool moveFile(const std::string& from, const std::string& to) {
#ifdef _WIN32
  return MoveFileExW(wide(from).c_str(), wide(to).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
#else
  if (std::rename(from.c_str(), to.c_str()) == 0) return true;
  std::string data;  // across file systems
  return readFile(from, &data) && writeFile(to, data) && removeFile(from);
#endif
}

// Settings: environment variable (EASYPDF_<KEY>, set by the app or the CLI), else a line
// "key=value" in <plugin folder>/office.ini (for a hand-made portable setup).
std::string configValue(const EpHost* host, const char* key) {
  std::string env = "EASYPDF_";
  for (const char* k = key; *k; ++k) env += static_cast<char>(std::toupper(static_cast<unsigned char>(*k)));
  std::string v = getEnv(env.c_str());
  if (!v.empty() || !host || !host->pluginDir) return v;
  std::string ini;
  if (!readFile(std::string(host->pluginDir) + "/office.ini", &ini)) return {};
  const std::string want = std::string(key) + "=";
  size_t pos = 0;
  while (pos < ini.size()) {
    size_t e = ini.find('\n', pos);
    if (e == std::string::npos) e = ini.size();
    std::string ln = ini.substr(pos, e - pos);
    pos = e + 1;
    while (!ln.empty() && (ln.back() == '\r' || ln.back() == ' ')) ln.pop_back();
    if (ln.compare(0, want.size(), want) == 0) return ln.substr(want.size());
  }
  return {};
}

// ---------------------------------------------------------------- text helpers
void appendUtf8(std::string* s, uint32_t cp) {
  if (cp < 0x80) {
    s->push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    s->push_back(static_cast<char>(0xC0 | (cp >> 6)));
    s->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    s->push_back(static_cast<char>(0xE0 | (cp >> 12)));
    s->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    s->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    s->push_back(static_cast<char>(0xF0 | (cp >> 18)));
    s->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    s->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    s->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

std::string xmlText(const std::string& s) {
  std::string o;
  o.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      default:
        if (static_cast<unsigned char>(c) >= 0x20 || c == '\t' || c == '\n') o += c;
    }
  }
  return o;
}

std::string base64(const std::string& s) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string o;
  o.reserve((s.size() + 2) / 3 * 4);
  size_t i = 0;
  for (; i + 2 < s.size(); i += 3) {
    uint32_t v = (uint8_t(s[i]) << 16) | (uint8_t(s[i + 1]) << 8) | uint8_t(s[i + 2]);
    o += t[v >> 18];
    o += t[(v >> 12) & 63];
    o += t[(v >> 6) & 63];
    o += t[v & 63];
  }
  if (i < s.size()) {
    uint32_t v = uint8_t(s[i]) << 16;
    if (i + 1 < s.size()) v |= uint8_t(s[i + 1]) << 8;
    o += t[v >> 18];
    o += t[(v >> 12) & 63];
    o += i + 1 < s.size() ? t[(v >> 6) & 63] : '=';
    o += '=';
  }
  return o;
}

// ---------------------------------------------------------------- images
static void appendBytes(void* ctx, void* data, int size) {
  static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), static_cast<size_t>(size));
}

std::string encodePng(const uint8_t* px, int w, int h, int comps, int stride) {
  std::string out;
  stbi_write_png_to_func(appendBytes, &out, w, h, comps, px, stride);
  return out;
}

std::string encodeJpeg(const uint8_t* px, int w, int h, int comps, int quality) {
  std::string out;
  stbi_write_jpg_to_func(appendBytes, &out, w, h, comps, px, quality);
  return out;
}

// ---------------------------------------------------------------- ZIP
static uint32_t crc32(const std::string& d) {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
    init = true;
  }
  uint32_t c = 0xFFFFFFFFu;
  for (unsigned char b : d) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

static void put16(std::string* s, uint32_t v) {
  s->push_back(static_cast<char>(v & 0xFF));
  s->push_back(static_cast<char>((v >> 8) & 0xFF));
}
static void put32(std::string* s, uint32_t v) {
  put16(s, v & 0xFFFF);
  put16(s, v >> 16);
}

void Zip::add(const std::string& name, const std::string& data, bool compress) {
  std::string packed;
  int method = 0;
  if (compress && data.size() > 64) {
    int len = 0;
    std::string copy = data;  // stb wants a mutable buffer
    unsigned char* z = stbi_zlib_compress(reinterpret_cast<unsigned char*>(&copy[0]),
                                          static_cast<int>(copy.size()), &len, 8);
    if (z && len > 6 && static_cast<size_t>(len - 6) < data.size()) {
      packed.assign(reinterpret_cast<char*>(z) + 2, static_cast<size_t>(len - 6));  // raw deflate
      method = 8;
    }
    STBIW_FREE(z);
  }
  const std::string& body = method ? packed : data;
  const uint32_t crc = crc32(data);
  std::time_t now = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &now);
#else
  localtime_r(&now, &tm);
#endif
  const uint32_t dosTime = (tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec / 2);
  const uint32_t dosDate = ((tm.tm_year - 80) << 9) | ((tm.tm_mon + 1) << 5) | tm.tm_mday;
  const uint32_t offset = static_cast<uint32_t>(out_.size());
  put32(&out_, 0x04034b50);
  put16(&out_, 20);
  put16(&out_, 0x0800);  // UTF-8 names
  put16(&out_, method);
  put16(&out_, dosTime);
  put16(&out_, dosDate);
  put32(&out_, crc);
  put32(&out_, static_cast<uint32_t>(body.size()));
  put32(&out_, static_cast<uint32_t>(data.size()));
  put16(&out_, static_cast<uint32_t>(name.size()));
  put16(&out_, 0);
  out_ += name;
  out_ += body;
  put32(&dir_, 0x02014b50);
  put16(&dir_, 20);
  put16(&dir_, 20);
  put16(&dir_, 0x0800);
  put16(&dir_, method);
  put16(&dir_, dosTime);
  put16(&dir_, dosDate);
  put32(&dir_, crc);
  put32(&dir_, static_cast<uint32_t>(body.size()));
  put32(&dir_, static_cast<uint32_t>(data.size()));
  put16(&dir_, static_cast<uint32_t>(name.size()));
  put16(&dir_, 0);
  put16(&dir_, 0);
  put16(&dir_, 0);
  put16(&dir_, 0);
  put32(&dir_, 0);
  put32(&dir_, offset);
  dir_ += name;
  ++count_;
}

std::string Zip::finish() {
  const uint32_t dirOffset = static_cast<uint32_t>(out_.size());
  out_ += dir_;
  put32(&out_, 0x06054b50);
  put16(&out_, 0);
  put16(&out_, 0);
  put16(&out_, count_);
  put16(&out_, count_);
  put32(&out_, static_cast<uint32_t>(dir_.size()));
  put32(&out_, dirOffset);
  put16(&out_, 0);
  return std::move(out_);
}

// ---------------------------------------------------------------- plugin API
namespace {
const char* kExports = "pdf>docx,pdf>xlsx,pdf>pptx,pdf>rtf,pdf>html,pdf>txt";

const char* formats() {
  static std::string s;
  s = officeToPdfFormats();
  s += s.empty() ? kExports : std::string(",") + kExports;
  return s.c_str();
}

int convert(const char* inPath, const char* outPath, const char* from, const char* to, const EpHost* host,
            char* errBuf, int errLen) {
  const Err err{errBuf, errLen};
  if (errBuf && errLen > 0) errBuf[0] = 0;
  if (!inPath || !outPath || !from || !to) return err.set("missing argument"), 1;
  const std::string f = from, t = to, in = inPath, out = outPath;
  if (!fileExists(in)) return err.set("cannot read " + in), 1;
  if (t == "pdf" && f != "pdf") return officeToPdf(in, out, f, host, err) ? 0 : 1;
  if (f != "pdf") return err.set("cannot convert ." + f + " to ." + t), 1;
  Options opt;
  opt.pictures = t == "docx" || t == "rtf" || t == "html" || t == "htm";
  opt.background = t == "pptx";
  if (t != "docx" && t != "xlsx" && t != "pptx" && t != "rtf" && t != "html" && t != "htm" && t != "txt")
    return err.set("cannot convert PDF to ." + t), 1;
  Model m;
  if (!analyzePdf(in, opt, &m, host, err)) return 1;
  std::string data;
  if (t == "docx") data = writeDocx(m);
  else if (t == "xlsx") data = writeXlsx(m);
  else if (t == "pptx") data = writePptx(m);
  else if (t == "rtf") data = writeRtf(m);
  else if (t == "txt") data = writeTxt(m);
  else {
    size_t s = in.find_last_of("/\\");
    data = writeHtml(m, s == std::string::npos ? in : in.substr(s + 1));
  }
  if (!writeFile(out, data)) return err.set("cannot write " + out), 1;
  return 0;
}

const EpConvertApi kApi = {formats, convert};
const EpPlugin kPlugin = {EP_ABI_VERSION, EP_KIND_CONVERT, "office", "Office conversion", "1.0",
                          "stb_image_write public domain", &kApi};
}  // namespace

}  // namespace office

extern "C" EP_EXPORT const EpPlugin* easypdf_plugin_entry(const EpHost* host) {
  if (!host || host->abi != EP_ABI_VERSION) return nullptr;
  office::rememberHost(host);
  return &office::kPlugin;
}
