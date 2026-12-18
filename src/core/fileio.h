// Small file helpers that take UTF-8 paths on every platform.
// On Windows the narrow C runtime functions use the ANSI code page, so a
// path with Chinese characters would fail; there we convert to UTF-16.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace easypdf {
namespace fileio {

#ifdef _WIN32
inline std::wstring widen(const std::string& s) {
  if (s.empty()) return std::wstring();
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
  return w;
}
#endif

inline FILE* open(const std::string& path, const char* mode) {
#ifdef _WIN32
  std::wstring wmode(mode, mode + std::strlen(mode));
  return _wfopen(widen(path).c_str(), wmode.c_str());
#else
  return std::fopen(path.c_str(), mode);
#endif
}

inline bool readAll(const std::string& path, std::vector<uint8_t>* out) {
  FILE* f = open(path, "rb");
  if (!f) return false;
  out->clear();
  uint8_t buf[65536];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out->insert(out->end(), buf, buf + n);
  bool ok = !std::ferror(f);
  std::fclose(f);
  return ok;
}

inline bool readHead(const std::string& path, uint8_t* buf, size_t len) {
  FILE* f = open(path, "rb");
  if (!f) return false;
  bool ok = std::fread(buf, 1, len, f) == len;
  std::fclose(f);
  return ok;
}

inline bool writeAll(const std::string& path, const std::vector<uint8_t>& data) {
  FILE* f = open(path, "wb");
  if (!f) return false;
  bool ok = data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size();
  if (std::fclose(f) != 0) ok = false;
  return ok;
}

inline void remove(const std::string& path) {
#ifdef _WIN32
  _wremove(widen(path).c_str());
#else
  std::remove(path.c_str());
#endif
}

// Creates the folder `dir` (its parent must exist); true when it exists afterwards.
inline bool makeDir(const std::string& dir) {
#ifdef _WIN32
  const std::wstring w = widen(dir);
  if (CreateDirectoryW(w.c_str(), nullptr)) return true;
  const DWORD a = GetFileAttributesW(w.c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st;
  return ::mkdir(dir.c_str(), 0700) == 0 || (stat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode));
#endif
}

// Names in `dir` (no "." entries): sub-folders when `dirs`, otherwise files.
inline std::vector<std::string> listDir(const std::string& dir, bool dirs) {
  std::vector<std::string> out;
#ifdef _WIN32
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(widen(dir + "\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return out;
  do {
    if (bool(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == dirs && fd.cFileName[0] != L'.') {
      int n = WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, nullptr, 0, nullptr, nullptr);
      std::string s(size_t(n > 0 ? n - 1 : 0), '\0');
      if (n > 1) WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, &s[0], n, nullptr, nullptr);
      out.push_back(s);
    }
  } while (FindNextFileW(h, &fd));
  FindClose(h);
#else
  if (DIR* d = opendir(dir.c_str())) {
    while (dirent* e = readdir(d)) {
      if (e->d_name[0] == '.') continue;
      struct stat st;
      if (stat((dir + "/" + e->d_name).c_str(), &st) == 0 && S_ISDIR(st.st_mode) == dirs) out.push_back(e->d_name);
    }
    closedir(d);
  }
#endif
  return out;
}

// Moves `from` over `to`, replacing `to` if it exists.
inline bool replace(const std::string& from, const std::string& to) {
#ifdef _WIN32
  return MoveFileExW(widen(from).c_str(), widen(to).c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
  return std::rename(from.c_str(), to.c_str()) == 0;
#endif
}

// Writes `data` to "<path>.easypdf-tmp", then moves it over `path`: a failed or interrupted
// write never leaves a truncated file at `path` (the core's counterpart of QSaveFile).
inline bool writeReplacing(const std::string& path, const std::vector<uint8_t>& data) {
  const std::string tmp = path + ".easypdf-tmp";
  if (!writeAll(tmp, data)) {
    remove(tmp);
    return false;
  }
  if (replace(tmp, path)) return true;
  remove(tmp);  // e.g. the target is open in another program (Windows)
  return false;
}

}  // namespace fileio
}  // namespace easypdf
