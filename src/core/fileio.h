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

// Moves `from` over `to`, replacing `to` if it exists.
inline bool replace(const std::string& from, const std::string& to) {
#ifdef _WIN32
  return MoveFileExW(widen(from).c_str(), widen(to).c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
  return std::rename(from.c_str(), to.c_str()) == 0;
#endif
}

}  // namespace fileio
}  // namespace easypdf
