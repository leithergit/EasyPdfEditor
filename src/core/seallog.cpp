// EasyPdf Editor - seal usage log. See easypdf/seallog.h.
//
// Line: time TAB file TAB page TAB template TAB text TAB cert TAB user TAB result [TAB auth]
// TAB m1:<hex> (auth since 0.7, only when set)
// (fields escaped: \\ \t \n \r). h1 = SHA-256(previous line's tag + "\n" + the line before
// its tag), "" before the first line.
#include "easypdf/seallog.h"

#include <cstdlib>
#include <ctime>

#include "fileio.h"
#include "stampvault.h"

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

// The chain tag of a line: "m1:" + HMAC-SHA256(key, prev + "\n" + body) with this computer's
// log key, so the chain cannot be rebuilt elsewhere or by another account; "h1:" (plain
// SHA-256, 0.6 test builds and computers without a key) when `key` is null.
std::string chainTag(const std::string& prev, const std::string& body, const uint8_t* key) {
  if (!vault::available()) return std::string();
  const std::string data = prev + "\n" + body;
  uint8_t d[32];
  if (key)
    vault::hmacSha256(key, 32, data.data(), data.size(), d);
  else
    vault::sha256(data.data(), data.size(), d);
  static const char hex[] = "0123456789abcdef";
  std::string out = key ? "m1:" : "h1:";
  for (unsigned char c : d) out += hex[c >> 4], out += hex[c & 15];
  return out;
}

// The folder of the log (its key lives there).
std::string folderOf(const std::string& path) {
  const size_t s = path.find_last_of("/\\");
  return s == std::string::npos ? std::string(".") : path.substr(0, s);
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
  if (!e.auth.empty()) o += '\t' + escape(e.auth);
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
  uint8_t key[32];
  const bool keyed = vault::sealLogKey(folderOf(path), key);
  const std::string tag = chainTag(prev, b, keyed ? key : nullptr);
  vault::wipe(key, sizeof key);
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
  uint8_t key[32];
  const bool keyed = vault::sealLogKey(folderOf(path), key);
  bool sawKeyed = false;  // after the first keyed line, unkeyed ones do not count
  // With a key here, unkeyed lines count only when the first keyed line after them checks (its
  // HMAC covers their chain); otherwise anyone could rewrite the whole log as "h1:" lines.
  int firstUnkeyed = -1;
  bool vouched = false;
  for (const std::string& ln : lines(data)) {
    std::vector<std::string> f;
    size_t start = 0;
    for (size_t i = 0; i <= ln.size(); ++i)
      if (i == ln.size() || ln[i] == '\t') f.push_back(ln.substr(start, i - start)), start = i + 1;
    SealLogEntry e;
    bool good = f.size() == 9 || f.size() == 10;
    if (good) {
      std::string* to[8];
      fields(e, to);
      for (int i = 0; i < 8; ++i)
        if (to[i]) *to[i] = unescape(f[size_t(i)]);
      e.page = std::atoi(f[2].c_str());
      const std::string& tag = f.back();
      if (f.size() == 10) e.auth = unescape(f[8]);
      const bool m = tag.compare(0, 3, "m1:") == 0;
      const std::string line = ln.substr(0, ln.size() - tag.size() - 1);
      good = m ? keyed && chainTag(prev, line, key) == tag : !sawKeyed && chainTag(prev, line, nullptr) == tag;
      if (m && !sawKeyed) vouched = good;
      if (!m && firstUnkeyed < 0) firstUnkeyed = int(out->size());
      sawKeyed = sawKeyed || m;
      prev = tag;
    } else {
      e.result = unescape(ln);  // not a log line: shown as it is
      prev = ln;
    }
    if (!good && *firstBad < 0) *firstBad = int(out->size());
    out->push_back(std::move(e));
  }
  if (keyed && firstUnkeyed >= 0 && !vouched && (*firstBad < 0 || firstUnkeyed < *firstBad)) *firstBad = firstUnkeyed;
  vault::wipe(key, sizeof key);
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
