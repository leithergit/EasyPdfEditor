// Getting plugins from the project's release (easypdf/pluginstore.h). Only the plugin manager
// calls this, so nothing here costs start-up time except applyPendingPluginChanges().
#include "easypdf/pluginstore.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "easypdf/plugins.h"
#include "fileio.h"
#include "stampvault.h"

#ifdef _WIN32
#include <winhttp.h>
#else
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace easypdf {
namespace store {
namespace {

#if defined(_WIN32)
const char* kPlatform = "windows-x64";
#elif defined(__APPLE__)
#if defined(__aarch64__) || defined(__arm64__)
const char* kPlatform = "macos-arm64";  // as scripts/package-macos.sh names the packages
#else
const char* kPlatform = "macos-x86_64";
#endif
#elif defined(__aarch64__)
const char* kPlatform = "linux-aarch64";
#else
const char* kPlatform = "linux-x86_64";
#endif

bool isDir(const std::string& p) {
#ifdef _WIN32
  const DWORD a = GetFileAttributesW(fileio::widen(p).c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st;
  return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

bool isFile(const std::string& p) {
  FILE* f = fileio::open(p, "rb");
  if (f) std::fclose(f);
  return f != nullptr;
}

// Every entry of `dir`, dot names included (fileio::listDir skips them): name, is a folder, size.
struct Entry {
  std::string name;
  bool dir, link;  // link: a symbolic link or junction, never followed
  uint64_t size;
};
std::vector<Entry> entries(const std::string& dir) {
  std::vector<Entry> out;
#ifdef _WIN32
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(fileio::widen(dir + "\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return out;
  do {
    if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
    int n = WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, &s[0], n, nullptr, nullptr);
    out.push_back({s, bool(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY),
                   bool(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT),
                   (uint64_t(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow});
  } while (FindNextFileW(h, &fd));
  FindClose(h);
#else
  if (DIR* d = opendir(dir.c_str())) {
    while (dirent* e = readdir(d)) {
      if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
      struct stat st;
      if (lstat((dir + "/" + e->d_name).c_str(), &st) == 0)
        out.push_back({e->d_name, S_ISDIR(st.st_mode), S_ISLNK(st.st_mode), uint64_t(st.st_size)});
    }
    closedir(d);
  }
#endif
  return out;
}

// Deletes `path` and everything in it; false when something is left (e.g. a file in use).
bool removeTree(const std::string& path) {
  bool ok = true;
  for (const Entry& e : entries(path)) {
    const std::string p = path + "/" + e.name;
    if (e.dir && e.link) {
#ifdef _WIN32
      ok = RemoveDirectoryW(fileio::widen(p).c_str()) && ok;  // the junction, not its target
#endif
    } else if (e.dir) {
      ok = removeTree(p) && ok;
    } else {
#ifdef _WIN32
      const std::wstring w = fileio::widen(p);
      SetFileAttributesW(w.c_str(), FILE_ATTRIBUTE_NORMAL);
      ok = DeleteFileW(w.c_str()) && ok;
#else
      ok = ::unlink(p.c_str()) == 0 && ok;
#endif
    }
  }
#ifdef _WIN32
  RemoveDirectoryW(fileio::widen(path).c_str());
#else
  ::rmdir(path.c_str());
#endif
  return ok && !isDir(path);
}

uint64_t treeSize(const std::string& path) {
  uint64_t n = 0;
  for (const Entry& e : entries(path))
    if (!e.link) n += e.dir ? treeSize(path + "/" + e.name) : e.size;
  return n;
}

bool makeDirs(const std::string& dir) {
  if (isDir(dir)) return true;
  const size_t slash = dir.find_last_of('/');
  if (slash != std::string::npos && slash > 0 && !makeDirs(dir.substr(0, slash))) return false;
  return fileio::makeDir(dir);
}

bool moveDir(const std::string& from, const std::string& to) {
#ifdef _WIN32
  return MoveFileExW(fileio::widen(from).c_str(), fileio::widen(to).c_str(), 0) != 0;
#else
  return std::rename(from.c_str(), to.c_str()) == 0;
#endif
}

bool writable(const std::string& dir) {
  if (!makeDirs(dir)) return false;
  const std::string probe = dir + "/.write-test";
  FILE* f = fileio::open(probe, "wb");
  if (!f) return false;
  std::fclose(f);
  fileio::remove(probe);
  return true;
}

// Letters, digits, '-', '_' and (when `dots`) '.', not starting with a dot: safe as a file or
// folder name everywhere.
bool safeName(const std::string& s, bool dots) {
  if (s.empty() || s[0] == '.' || s.size() > 128) return false;
  for (char c : s)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
          (dots && c == '.')))
      return false;
  return true;
}

bool endsWith(const std::string& s, const char* t) {
  const size_t n = std::strlen(t);
  return s.size() >= n && s.compare(s.size() - n, n, t) == 0;
}

// The first plugins folder that has the plugin's folder in it.
std::string folderOf(const std::string& id) {
  for (const std::string& d : pluginSearchDirs())
    if (isDir(d + "/" + id)) return d;
  return {};
}

#ifdef _WIN32
const bool kLockedWhileLoaded = true;  // a loaded DLL cannot be deleted or overwritten
#else
const bool kLockedWhileLoaded = false;
#endif

// Moves the plugin's current folder out of the way and the staged one in.
bool swapIn(const std::string& dir, const std::string& id) {
  const std::string target = dir + "/" + id, stage = dir + "/.easypdf-pending/" + id, old = stage + ".old";
  if (isDir(target)) {
    removeTree(old);
    if (!moveDir(target, old)) return false;
  }
  if (!moveDir(stage, target)) {
    moveDir(old, target);
    return false;
  }
  removeTree(old);
  return true;
}

#ifdef _WIN32
// WinHTTP is loaded only when something is downloaded.
struct WinHttp {
  decltype(&WinHttpOpen) open = nullptr;
  decltype(&WinHttpConnect) connect = nullptr;
  decltype(&WinHttpOpenRequest) request = nullptr;
  decltype(&WinHttpSendRequest) send = nullptr;
  decltype(&WinHttpReceiveResponse) receive = nullptr;
  decltype(&WinHttpQueryHeaders) query = nullptr;
  decltype(&WinHttpReadData) read = nullptr;
  decltype(&WinHttpCloseHandle) close = nullptr;
  decltype(&WinHttpCrackUrl) crack = nullptr;
  decltype(&WinHttpSetTimeouts) timeouts = nullptr;
  bool load() {
    static HMODULE m = LoadLibraryExW(L"winhttp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return false;
    auto get = [](const char* n) { return (void*)GetProcAddress(m, n); };
    open = (decltype(open))get("WinHttpOpen");
    connect = (decltype(connect))get("WinHttpConnect");
    request = (decltype(request))get("WinHttpOpenRequest");
    send = (decltype(send))get("WinHttpSendRequest");
    receive = (decltype(receive))get("WinHttpReceiveResponse");
    query = (decltype(query))get("WinHttpQueryHeaders");
    read = (decltype(read))get("WinHttpReadData");
    close = (decltype(close))get("WinHttpCloseHandle");
    crack = (decltype(crack))get("WinHttpCrackUrl");
    timeouts = (decltype(timeouts))get("WinHttpSetTimeouts");
    return open && connect && request && send && receive && query && read && close && crack && timeouts;
  }
};

bool fetch(const std::string& url, FILE* out, const Progress& progress, std::string* error) {
  WinHttp w;
  if (!w.load()) {
    *error = "WinHTTP is not available";
    return false;
  }
  std::wstring wurl = fileio::widen(url);
  wchar_t host[256], path[4096], extra[4096];
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof uc;
  uc.lpszHostName = host;
  uc.dwHostNameLength = 256;
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = 4096;
  uc.lpszExtraInfo = extra;
  uc.dwExtraInfoLength = 4096;
  if (!w.crack(wurl.c_str(), 0, 0, &uc)) {
    *error = "bad address";
    return false;
  }
  // Automatic proxy (Windows 8.1+), else the system's WinHTTP proxy setting.
  HINTERNET s = w.open(L"EasyPdfEditor", 4 /*WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY*/, nullptr, nullptr, 0);
  if (!s) s = w.open(L"EasyPdfEditor", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
  // Shorter than the defaults (up to 60 s), so a cancel or a dead connection ends soon.
  if (s) w.timeouts(s, 10000, 15000, 15000, 20000);
  HINTERNET c = s ? w.connect(s, host, uc.nPort, 0) : nullptr;
  const std::wstring object = std::wstring(path) + extra;
  HINTERNET r = c ? w.request(c, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                              uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                  : nullptr;
  bool ok = false;
  DWORD status = 0, len = sizeof status, total = 0;
  if (!r || !w.send(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
      !w.receive(r, nullptr)) {
    *error = "cannot connect (error " + std::to_string(GetLastError()) + ")";
  } else if (!w.query(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &len, nullptr) ||
             status != 200) {
    *error = "the server answered " + std::to_string(status);
  } else {
    len = sizeof total;
    w.query(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &total, &len, nullptr);
    char buf[65536];
    uint64_t done = 0;
    DWORD n = 0;
    ok = true;
    for (;;) {
      if (!w.read(r, buf, sizeof buf, &n)) {
        ok = false;
        *error = "the download was cut off";
        break;
      }
      if (n == 0) break;
      ok = std::fwrite(buf, 1, n, out) == n;
      if (!ok) *error = "cannot write the download";
      done += n;
      if (ok && progress && !progress(done, total)) {
        ok = false;
        *error = "cancelled";
      }
      if (!ok) break;
    }
    if (ok && total && done != total) {
      ok = false;
      *error = "the download was cut off";
    }
  }
  if (r) w.close(r);
  if (c) w.close(c);
  if (s) w.close(s);
  return ok;
}
#endif

std::string hex(const uint8_t* p, size_t n) {
  static const char d[] = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; ++i) s += d[p[i] >> 4], s += d[p[i] & 15];
  return s;
}

}  // namespace

std::string url(const std::string& file) {
  const char* env = std::getenv("EASYPDF_PLUGIN_URL");
  std::string base = env && *env ? env
                                 : std::string("https://github.com/leithergit/EasyPdfEditor/releases/download/v") +
                                       EASYPDF_VERSION;
  if (base.back() != '/') base += '/';
  return base + file;
}

const char* version() { return EASYPDF_VERSION; }

std::string manifestName() { return std::string("EasyPdfEditor-") + EASYPDF_VERSION + "-plugins-" + kPlatform + ".txt"; }

bool parseManifest(const std::string& text, std::vector<Archive>* out, std::string* error) {
  out->clear();
  size_t pos = 0;
  int line = 0;
  while (pos < text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string::npos) end = text.size();
    std::string l = text.substr(pos, end - pos);
    pos = end + 1;
    ++line;
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (l.empty() || l[0] == '#') continue;
    std::vector<std::string> f;
    for (size_t i = 0; i < l.size();) {
      while (i < l.size() && (l[i] == ' ' || l[i] == '\t')) ++i;
      size_t j = i;
      while (j < l.size() && l[j] != ' ' && l[j] != '\t') ++j;
      if (j > i) f.push_back(l.substr(i, j - i));
      i = j;
    }
    Archive a;
    bool ok = f.size() == 4 && f[3].size() == 64 && safeName(f[0], false) && safeName(f[1], true) &&
              (endsWith(f[1], ".zip") || endsWith(f[1], ".tar.xz"));
    if (ok) {
      char* e = nullptr;
      a.size = std::strtoull(f[2].c_str(), &e, 10);
      ok = e && !*e && a.size > 0 && f[3].find_first_not_of("0123456789abcdef") == std::string::npos;
    }
    if (!ok) {
      if (error) *error = "bad line " + std::to_string(line) + " in the plugin list";
      out->clear();
      return false;
    }
    a.plugin = f[0];
    a.file = f[1];
    a.sha256 = f[3];
    out->push_back(std::move(a));
  }
  return true;
}

bool download(const std::string& url, const std::string& path, const Progress& progress, std::string* error) {
  std::string dummy;
  if (!error) error = &dummy;
  if (url.compare(0, 8, "https://") != 0 && url.compare(0, 17, "http://127.0.0.1:") != 0) {
    *error = "only https downloads are allowed";
    return false;
  }
  const std::string part = path + ".part";
#ifdef _WIN32
  FILE* f = fileio::open(part, "wb");
  if (!f) {
    *error = "cannot write " + part;
    return false;
  }
  bool ok = fetch(url, f, progress, error);
  if (std::fclose(f) != 0) ok = false;
#else
  // The system curl (on every Linux desktop and on macOS); its exit status says what failed.
  fileio::remove(part);
  const std::string proto = url[4] == 's' ? "=https" : "=http";
  const char* argv[] = {"curl", "-fsSL", "--proto", proto.c_str(), "--proto-redir", "=https", "--max-redirs", "5",
                        "--connect-timeout", "20", "--speed-limit", "1", "--speed-time", "30", "--noproxy", "127.0.0.1", "-o", part.c_str(), url.c_str(), nullptr};
  pid_t pid;
  if (posix_spawnp(&pid, "curl", nullptr, nullptr, const_cast<char**>(argv), environ) != 0) {
    *error = "curl was not found";
    return false;
  }
  int st = 0;
  bool cancelled = false, lost = false;
  for (;;) {
    const pid_t w = waitpid(pid, &st, WNOHANG);
    if (w == pid) break;
    if (w < 0 && errno != EINTR) {
      lost = true;  // the exit status is unknown: not a success
      break;
    }
    struct stat sb;
    const uint64_t done = stat(part.c_str(), &sb) == 0 ? uint64_t(sb.st_size) : 0;
    if (!cancelled && progress && !progress(done, 0)) {
      cancelled = true;
      kill(pid, SIGTERM);
    }
    usleep(50000);
  }
  bool ok = !cancelled && !lost && WIFEXITED(st) && WEXITSTATUS(st) == 0;
  if (cancelled) *error = "cancelled";
  else if (!ok) {
    const int code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    *error = code == 22 ? "the server does not have the file" : "download failed (curl " + std::to_string(code) + ")";
  }
  if (ok && progress) {
    struct stat sb;
    if (stat(part.c_str(), &sb) == 0) progress(uint64_t(sb.st_size), uint64_t(sb.st_size));
  }
#endif
  if (ok && !fileio::replace(part, path)) {
    *error = "cannot write " + path;
    ok = false;
  }
  if (!ok) fileio::remove(part);
  return ok;
}

bool fileSha256(const std::string& path, std::string* out) {
  std::vector<uint8_t> data;
  if (!vault::available() || !fileio::readAll(path, &data)) return false;  // no qpdf: cannot check
  uint8_t h[32];
  vault::sha256(data.data(), data.size(), h);
  *out = hex(h, 32);
  return true;
}

std::string installDir() {
  // A folder set in EASYPDF_PLUGIN_PATH comes first (portable setups, tests; on macOS too).
  if (std::getenv("EASYPDF_PLUGIN_PATH")) {
    const std::vector<std::string> dirs = pluginSearchDirs();
    if (!dirs.empty() && dirs[0] != executableDir() + "/plugins" && writable(dirs[0])) return dirs[0];
  }
#ifndef __APPLE__
  const std::string mine = executableDir() + "/plugins";
  if (writable(mine)) return mine;
#endif
  // macOS: never inside the app bundle (it would break its signature).
  const std::string user = userPluginDir();
  return !user.empty() && writable(user) ? user : std::string();
}

// Where plugin `id` is changed: the folder it is in now (an update must not be shadowed by
// the old copy), else installDir(); "" when the old copy's folder cannot be written.
std::string targetDir(const std::string& id) {
  const std::string now = folderOf(id);
  if (!now.empty()) return writable(now) ? now : std::string();
  return installDir();
}

std::string stagingDir(const std::string& id) {
  const std::string dir = targetDir(id);
  if (dir.empty()) return {};
  const std::string stage = dir + "/.easypdf-pending/" + id;
  removeTree(stage);
  fileio::remove(stage + ".remove");
  return makeDirs(stage) ? stage : std::string();
}

bool commit(const std::string& id, const std::string& record, bool* later, std::string* error) {
  const std::string dir = targetDir(id), stage = dir + "/.easypdf-pending/" + id;
  *later = false;
  if (dir.empty() || !isDir(stage)) {
    if (error) *error = dir.empty() ? "the plugin's folder cannot be changed" : "nothing was unpacked";
    return false;
  }
  if (!fileio::writeAll(stage + "/.package", std::vector<uint8_t>(record.begin(), record.end()))) {
    if (error) *error = "cannot write " + stage;
    return false;
  }
  const bool loaded = pluginLoaded(id);
  // A plugin in use keeps running from memory; the new files are used after a restart.
  *later = loaded;
  if (loaded && kLockedWhileLoaded) return true;
  if (!swapIn(dir, id)) *later = true;  // e.g. its helper program is still running
  return true;
}

bool remove(const std::string& id, bool* later, std::string* error) {
  *later = false;
  const std::string dir = folderOf(id);
  if (dir.empty()) return true;
  const std::string pending = dir + "/.easypdf-pending";
  removeTree(pending + "/" + id);
  if (!(pluginLoaded(id) && kLockedWhileLoaded) && removeTree(dir + "/" + id)) return true;
  // Some files are in use: finish at the next start.
  if (!makeDirs(pending) ||
      !fileio::writeAll(pending + "/" + id + ".remove", std::vector<uint8_t>{'1'})) {
    if (error) *error = "cannot remove " + dir + "/" + id;
    return false;
  }
  *later = true;
  return true;
}

void applyPendingPluginChanges() {
  for (const std::string& dir : pluginSearchDirs()) {
    const std::string pending = dir + "/.easypdf-pending";
    if (!isDir(pending)) continue;  // the usual case: one check per folder
    for (const Entry& e : entries(pending)) {
      const std::string p = pending + "/" + e.name;
      const size_t dot = e.name.rfind('.');
      if (!e.dir && dot != std::string::npos && e.name.compare(dot, std::string::npos, ".remove") == 0 &&
          safeName(e.name.substr(0, dot), false)) {
        if (removeTree(dir + "/" + e.name.substr(0, dot))) fileio::remove(p);
      } else if (e.dir && !e.link && safeName(e.name, false) && isFile(p + "/.package")) {
        swapIn(dir, e.name);
      } else if (e.dir && e.link) {
#ifdef _WIN32
        RemoveDirectoryW(fileio::widen(p).c_str());
#endif
      } else if (e.dir) {
        removeTree(p);  // an unpacking that never finished, or an old copy
      } else {
        fileio::remove(p);
      }
    }
#ifdef _WIN32
    RemoveDirectoryW(fileio::widen(pending).c_str());  // only when empty
#else
    ::rmdir(pending.c_str());
#endif
  }
}

std::string installedRecord(const std::string& id) {
  const std::string dir = folderOf(id);
  std::vector<uint8_t> d;
  if (dir.empty() || !fileio::readAll(dir + "/" + id + "/.package", &d)) return {};
  return std::string(d.begin(), d.end());
}

uint64_t installedSize(const std::string& id) {
  const std::string dir = folderOf(id);
  return dir.empty() ? 0 : treeSize(dir + "/" + id);
}

bool pendingRestart(const std::string& id) {
  for (const std::string& d : pluginSearchDirs())
    if (isFile(d + "/.easypdf-pending/" + id + "/.package") || isFile(d + "/.easypdf-pending/" + id + ".remove")) return true;
  return false;
}

}  // namespace store
}  // namespace easypdf
