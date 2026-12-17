// EasyPdf Editor - seal usage log. See easypdf/seallog.h.
//
// Line: time TAB file TAB page TAB template TAB text TAB cert TAB user TAB result TAB h1:<hex>
// (fields escaped: \\ \t \n \r). h1 = SHA-256(previous line's tag + "\n" + the line before
// its tag), "" before the first line.
#include "easypdf/seallog.h"

#include <cstdlib>
#include <ctime>

#include "fileio.h"

#ifdef EASYPDF_WITH_QPDF
#include <qpdf/QPDFCryptoProvider.hh>
#endif
#ifdef _WIN32
#include <lmcons.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif

namespace easypdf {
namespace {
std::string escape(const std::string& s) {
  std::string o;
  o.reserve(s.size());
  for (char c : s) {
    if (c == '\\') o += "\\\\";
    else if (c == '\t') o += "\\t";
    else if (c == '\n') o += "\\n";
    else if (c == '\r') o += "\\r";
    else o += c;
  }
  return o;
}

std::string unescape(const std::string& s) {
  std::string o;
  o.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '\\' || i + 1 == s.size()) {
      o += s[i];
      continue;
    }
    char c = s[++i];
    o += c == 't' ? '\t' : c == 'n' ? '\n' : c == 'r' ? '\r' : c;
  }
  return o;
}

// The chain tag of a line. TODO(seal key): once a machine key exists (the stamp vault's
// machine wrap), write "m1:" + HMAC-SHA256(key, prev + "\n" + body) here and accept both kinds
// in readSealLog, so the chain cannot be rebuilt without the key.
std::string chainTag(const std::string& prev, const std::string& body) {
#ifdef EASYPDF_WITH_QPDF
  auto h = QPDFCryptoProvider::getImpl();
  h->SHA2_init(256);
  std::string data = prev + "\n" + body;
  h->SHA2_update(reinterpret_cast<const unsigned char*>(data.data()), data.size());
  h->SHA2_finalize();
  std::string d = h->SHA2_digest();
  static const char hex[] = "0123456789abcdef";
  std::string out = "h1:";
  for (unsigned char c : d) out += hex[c >> 4], out += hex[c & 15];
  return out;
#else
  (void)prev, (void)body;
  return std::string();
#endif
}

// The text fields in line order; nullptr marks the page number.
void fields(SealLogEntry& e, std::string* out[8]) {
  std::string* f[8] = {&e.time, &e.file, nullptr, &e.templateId, &e.text, &e.cert, &e.user, &e.result};
  for (int i = 0; i < 8; ++i) out[i] = f[i];
}

std::string body(SealLogEntry& e) {
  std::string* f[8];
  fields(e, f);
  std::string o;
  for (int i = 0; i < 8; ++i) {
    if (i) o += '\t';
    o += f[i] ? escape(*f[i]) : std::to_string(e.page);
  }
  return o;
}

std::string nowText() {
  std::time_t t = std::time(nullptr);
  std::tm lt{}, gt{};
#ifdef _WIN32
  localtime_s(&lt, &t);
  gmtime_s(&gt, &t);
#else
  localtime_r(&t, &lt);
  gmtime_r(&t, &gt);
#endif
  gt.tm_isdst = lt.tm_isdst;
  long off = static_cast<long>(std::difftime(std::mktime(&lt), std::mktime(&gt))) / 60;
  char buf[64];
  std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &lt);
  char z[48];
  std::snprintf(z, sizeof z, " %c%02ld:%02ld", off < 0 ? '-' : '+', std::labs(off) / 60, std::labs(off) % 60);
  return std::string(buf) + z;
}

// Splits the file into lines (without line ends).
std::vector<std::string> lines(const std::vector<uint8_t>& b) {
  std::vector<std::string> out;
  size_t start = 0;
  for (size_t i = 0; i <= b.size(); ++i)
    if (i == b.size() || b[i] == '\n') {
      size_t end = i;
      if (end > start && b[end - 1] == '\r') --end;
      if (end > start) out.emplace_back(reinterpret_cast<const char*>(b.data()) + start, end - start);
      start = i + 1;
    }
  return out;
}

bool exists(const std::string& path) {
  FILE* f = fileio::open(path, "rb");
  if (f) std::fclose(f);
  return f != nullptr;
}
}  // namespace

bool appendSealLog(const std::string& path, SealLogEntry e, std::string* error) {
  if (e.time.empty()) e.time = nowText();
  std::vector<uint8_t> old;
  if (exists(path) && !fileio::readAll(path, &old)) {
    if (error) *error = "cannot read the usage log";
    return false;
  }
  // The chain goes on from the last line's tag (as written: a damaged log stays damaged and
  // is reported when checked, new lines are still recorded).
  std::string prev;
  if (!old.empty()) {
    std::vector<std::string> ls = lines(old);
    if (!ls.empty()) {
      size_t tab = ls.back().rfind('\t');
      if (tab != std::string::npos) prev = ls.back().substr(tab + 1);
    }
  }
  const std::string b = body(e);
  const std::string tag = chainTag(prev, b);
  if (tag.empty()) {
    if (error) *error = "built without qpdf support";
    return false;
  }
  std::string line = (old.empty() || old.back() == '\n' ? "" : "\n") + b + '\t' + tag + '\n';
  FILE* f = fileio::open(path, "ab");
  if (!f) {
    if (error) *error = "cannot open the usage log for writing";
    return false;
  }
  bool ok = std::fwrite(line.data(), 1, line.size(), f) == line.size();
  if (std::fclose(f) != 0) ok = false;
  if (!ok && error) *error = "cannot write the usage log";
  return ok;
}

bool readSealLog(const std::string& path, std::vector<SealLogEntry>* out, int* firstBad, std::string* error) {
  out->clear();
  *firstBad = -1;
  std::vector<uint8_t> data;
  if (!exists(path)) return true;
  if (!fileio::readAll(path, &data)) {
    if (error) *error = "cannot read the usage log";
    return false;
  }
  std::string prev;
  for (const std::string& ln : lines(data)) {
    std::vector<std::string> f;
    size_t start = 0;
    for (size_t i = 0; i <= ln.size(); ++i)
      if (i == ln.size() || ln[i] == '\t') f.push_back(ln.substr(start, i - start)), start = i + 1;
    SealLogEntry e;
    bool good = f.size() == 9;
    if (good) {
      std::string* to[8];
      fields(e, to);
      for (int i = 0; i < 8; ++i)
        if (to[i]) *to[i] = unescape(f[size_t(i)]);
      e.page = std::atoi(f[2].c_str());
      good = chainTag(prev, ln.substr(0, ln.size() - f[8].size() - 1)) == f[8];
      prev = f[8];
    } else {
      e.result = unescape(ln);  // not a log line: shown as it is
      prev = ln;
    }
    if (!good && *firstBad < 0) *firstBad = int(out->size());
    out->push_back(std::move(e));
  }
  return true;
}

std::string osUserName() {
#ifdef _WIN32
  wchar_t buf[UNLEN + 1];
  DWORD n = UNLEN + 1;
  if (!GetUserNameW(buf, &n) || n < 1) return std::string();
  int len = WideCharToMultiByte(CP_UTF8, 0, buf, int(n - 1), nullptr, 0, nullptr, nullptr);
  std::string s(size_t(len > 0 ? len : 0), '\0');
  if (len > 0) WideCharToMultiByte(CP_UTF8, 0, buf, int(n - 1), &s[0], len, nullptr, nullptr);
  return s;
#else
  if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_name) return pw->pw_name;
  const char* u = std::getenv("USER");
  return u ? u : "";
#endif
}

std::string hostName() {
#ifdef _WIN32
  wchar_t buf[256];
  DWORD n = 256;
  if (!GetComputerNameW(buf, &n)) return std::string();
  int len = WideCharToMultiByte(CP_UTF8, 0, buf, int(n), nullptr, 0, nullptr, nullptr);
  std::string s(size_t(len > 0 ? len : 0), '\0');
  if (len > 0) WideCharToMultiByte(CP_UTF8, 0, buf, int(n), &s[0], len, nullptr, nullptr);
  return s;
#else
  char buf[256] = {0};
  if (gethostname(buf, sizeof buf - 1) != 0) return std::string();
  return buf;
#endif
}

}  // namespace easypdf
