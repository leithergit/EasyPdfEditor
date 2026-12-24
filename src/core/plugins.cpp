// Lazy plugin loader. No plugin code runs until a feature asks for it.
#include "easypdf/plugins.h"

#include <cstdlib>
#include <map>
#include <memory>

#include "../plugin/easypdf_plugin.h"
#include "fileio.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

namespace easypdf {
namespace {

#ifdef _WIN32
std::wstring widen(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}
std::string narrow(const wchar_t* w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(n > 0 ? n - 1 : 0, '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
  return s;
}
const char kSep = ';';
const char* kPrefix = "easypdf-";
const char* kSuffix = ".dll";
#else
const char kSep = ':';
const char* kPrefix = "libeasypdf-";
#if defined(__APPLE__)
const char* kSuffix = ".dylib";
#else
const char* kSuffix = ".so";
#endif
#endif

bool fileExists(const std::string& p) {
#ifdef _WIN32
  DWORD a = GetFileAttributesW(widen(p).c_str());
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st;
  return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
#endif
}

std::vector<std::string> listDir(const std::string& dir) { return fileio::listDir(dir, true); }

std::string libraryPath(const std::string& dir, const std::string& id) {
  return dir + "/" + id + "/" + kPrefix + id + kSuffix;
}

struct Loaded {
  void* handle = nullptr;
  const EpPlugin* plugin = nullptr;
  std::string dir;
  EpHost host{};
};
std::map<std::string, std::unique_ptr<Loaded>>& registry() {
  static std::map<std::string, std::unique_ptr<Loaded>> r;
  return r;
}
#ifdef _WIN32
void unload(HMODULE h) { FreeLibrary(h); }
#else
void unload(void* h) { dlclose(h); }
#endif

// Relative EASYPDF_PLUGIN_PATH entries are taken from the current folder, made absolute once:
// Windows' LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR only accepts a fully qualified path.
std::string absolutePath(const std::string& p) {
#ifdef _WIN32
  wchar_t buf[32768];
  DWORD n = GetFullPathNameW(widen(p).c_str(), 32768, buf, nullptr);
  if (n == 0 || n >= 32768) return {};
  std::string s = narrow(buf);
  for (char& c : s)
    if (c == '\\') c = '/';
  return s;
#else
  if (p[0] == '/') return p;
  char buf[4096];
  return getcwd(buf, sizeof buf) ? std::string(buf) + "/" + p : std::string();
#endif
}

}  // namespace

std::string executableDir() {
  std::string p;
#ifdef _WIN32
  wchar_t buf[32768];
  DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
  if (n == 0 || n >= 32768) return ".";
  p = narrow(buf);
  for (char& c : p)
    if (c == '\\') c = '/';
#elif defined(__APPLE__)
  char buf[4096];
  uint32_t n = sizeof buf;
  if (_NSGetExecutablePath(buf, &n) != 0) return ".";
  p = buf;
#else
  char buf[4096];
  ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
  if (n <= 0) return ".";
  buf[n] = 0;
  p = buf;
#endif
  size_t slash = p.find_last_of('/');
  return slash == std::string::npos ? "." : p.substr(0, slash);
}

std::vector<std::string> pluginSearchDirs() {
  std::vector<std::string> dirs;
  if (const char* env = std::getenv("EASYPDF_PLUGIN_PATH")) {
    std::string s = env;
    size_t start = 0;
    while (start <= s.size()) {
      size_t end = s.find(kSep, start);
      if (end == std::string::npos) end = s.size();
      if (end > start) {
        const std::string d = absolutePath(s.substr(start, end - start));
        if (!d.empty()) dirs.push_back(d);
      }
      start = end + 1;
    }
  }
  // Only those folders (tests, a portable copy that must not see other copies' plugins).
  if (const char* only = std::getenv("EASYPDF_PLUGIN_PATH_ONLY"))
    if (*only == '1' && !dirs.empty()) return dirs;
  const std::string exe = executableDir();
  dirs.push_back(exe + "/plugins");
#if defined(__APPLE__)
  dirs.push_back(exe + "/../PlugIns");
  dirs.push_back(exe + "/../../../plugins");  // a plugins folder next to EasyPdfEditor.app
#elif !defined(_WIN32)
  dirs.push_back(exe + "/../lib/easypdf/plugins");
#endif
  const std::string user = userPluginDir();
  if (!user.empty()) dirs.push_back(user);
  return dirs;
}

std::string userPluginDir() {
#ifdef _WIN32
  wchar_t buf[32768];
  const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, 32768);
  if (n == 0 || n >= 32768) return {};
  std::string base = narrow(buf);
  for (char& c : base)
    if (c == '\\') c = '/';
#else
  const char* home = std::getenv("HOME");
#if defined(__APPLE__)
  if (!home || !*home) return {};
  std::string base = std::string(home) + "/Library/Application Support";
#else
  const char* xdg = std::getenv("XDG_DATA_HOME");
  std::string base;
  if (xdg && *xdg == '/') base = xdg;
  else if (home && *home) base = std::string(home) + "/.local/share";
  else return {};
#endif
#endif
  return base + "/EasyPdfEditor/plugins";
}

bool pluginLoaded(const std::string& id) { return registry().count(id) != 0; }

std::vector<std::string> availablePluginIds() {
  std::vector<std::string> ids;
  for (const std::string& dir : pluginSearchDirs())
    for (const std::string& id : listDir(dir))
      if (fileExists(libraryPath(dir, id))) {
        bool dup = false;
        for (const auto& x : ids) dup = dup || x == id;
        if (!dup) ids.push_back(id);
      }
  return ids;
}

bool pluginAvailable(const std::string& id) {
  for (const std::string& dir : pluginSearchDirs())
    if (fileExists(libraryPath(dir, id))) return true;
  return false;
}

PluginPackage pluginPackage(const std::string& id) {
#if defined(_WIN32)
  const char* platform = "windows-x64.zip";
#elif defined(__APPLE__)
  const char* platform = "mac.zip";
#elif defined(__aarch64__)
  const char* platform = "linux-aarch64.tar.xz";
#else
  const char* platform = "linux-x86_64.tar.xz";
#endif
  PluginPackage p;
  p.archive = std::string("EasyPdfEditor-") + EASYPDF_VERSION + "-plugin-" + id + "-" + platform;
  p.into = executableDir();
  p.adds = "plugins/" + id;
#if !defined(_WIN32) && !defined(__APPLE__)
  // The Linux bundle keeps the program in bin/; its plugin archives hold bin/plugins/<id>.
  const size_t slash = p.into.find_last_of('/');
  if (slash != std::string::npos && slash > 0 && p.into.compare(slash, std::string::npos, "/bin") == 0) {
    p.into.erase(slash);
    p.adds = "bin/" + p.adds;
  }
#elif defined(_WIN32)
  for (char& c : p.into)
    if (c == '/') c = '\\';
  for (char& c : p.adds)
    if (c == '/') c = '\\';
#endif
  return p;
}

const EpPlugin* loadPlugin(const std::string& id, std::string* error) {
  auto& reg = registry();
  auto it = reg.find(id);
  if (it != reg.end()) return it->second->plugin;
  const PluginPackage pkg = pluginPackage(id);
  std::string lastError = "plugin \"" + id + "\" is not installed: unpack " + pkg.archive +
                          " into the program folder (it adds " + pkg.adds + ")";
  for (const std::string& dir : pluginSearchDirs()) {
    const std::string lib = libraryPath(dir, id);
    if (!fileExists(lib)) continue;
    auto l = std::make_unique<Loaded>();
    l->dir = dir + "/" + id;
#ifdef _WIN32
    // Let the plugin's own DLLs (beside it) resolve without touching PATH.
    HMODULE h = LoadLibraryExW(widen(lib).c_str(), nullptr,
                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!h) {
      lastError = "cannot load " + lib + " (error " + std::to_string(GetLastError()) + ")";
      continue;
    }
    auto entry = (EpEntryFn)(void*)GetProcAddress(h, EP_ENTRY_NAME);
    l->handle = h;
#else
    void* h = dlopen(lib.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) {
      const char* e = dlerror();
      lastError = std::string("cannot load ") + lib + ": " + (e ? e : "?");
      continue;
    }
    auto entry = (EpEntryFn)dlsym(h, EP_ENTRY_NAME);
    l->handle = h;
#endif
    if (!entry) {
      lastError = lib + " is not an EasyPdf plugin";
      unload(h);
      continue;
    }
    l->host.abi = EP_ABI_VERSION;
    l->host.appVersion = EASYPDF_VERSION;
    l->host.pluginDir = l->dir.c_str();
    const EpPlugin* p = entry(&l->host);
    if (!p || p->abi != EP_ABI_VERSION) {
      lastError = lib + " was built for another plugin version";
      // The plugin may have kept &l->host: the block is never freed (a few bytes per failed
      // load), so it stays valid even if the system keeps the library mapped.
      unload(h);
      l.release();
      continue;
    }
    l->plugin = p;
    reg[id] = std::move(l);
    return p;
  }
  if (error) *error = lastError;
  return nullptr;
}

EpHost* pluginHost(const std::string& id) {
  auto it = registry().find(id);
  return it == registry().end() ? nullptr : &it->second->host;
}

}  // namespace easypdf
