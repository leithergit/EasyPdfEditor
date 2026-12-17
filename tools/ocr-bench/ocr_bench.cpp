// Runs an EasyPdf OCR plugin on a grey PNG and prints the recognised lines
// (words joined by spaces) and the time; used for docs/PLUGINS.md.
//   ocr_bench <plugin library> <image.png> <dpi> [lang] [boxes]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "easypdf_plugin.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"

int main(int argc, char** argv) {
  if (argc < 4) return 2;
  std::string lib = argv[1];
  std::string dir = lib.substr(0, lib.find_last_of("/\\"));
#ifdef _WIN32
  HMODULE h = LoadLibraryA(lib.c_str());
  auto entry = h ? (EpEntryFn)(void*)GetProcAddress(h, EP_ENTRY_NAME) : nullptr;
#else
  void* h = dlopen(lib.c_str(), RTLD_NOW);
  auto entry = h ? (EpEntryFn)dlsym(h, EP_ENTRY_NAME) : nullptr;
#endif
  if (!entry) return 1;
  EpHost host{};
  host.abi = EP_ABI_VERSION;
  host.pluginDir = dir.c_str();
  auto t0 = std::chrono::steady_clock::now();
  const EpPlugin* p = entry(&host);
  auto api = (const EpOcrApi*)p->api;
  char err[256] = "";
  void* eng = api->open(argc > 4 ? argv[4] : "zh+en", err, sizeof err);
  if (!eng) {
    fprintf(stderr, "open: %s\n", err);
    return 1;
  }
  int w, hh, n;
  unsigned char* px = stbi_load(argv[2], &w, &hh, &n, 1);
  auto t1 = std::chrono::steady_clock::now();
  EpOcrResult* r = nullptr;
  if (api->recognize(eng, px, w, hh, w, atoi(argv[3]), &r, err, sizeof err) != 0) {
    fprintf(stderr, "recognize: %s\n", err);
    return 1;
  }
  auto t2 = std::chrono::steady_clock::now();
  int line = -1;
  bool boxes = argc > 5;
  for (int i = 0; i < r->count; ++i) {
    const EpOcrWord& wd = r->words[i];
    if (wd.line != line && line >= 0) fputs("\n", stdout);
    else if (i > 0) fputs(" ", stdout);
    line = wd.line;
    if (boxes) printf("[%.0f,%.0f,%.0f,%.0f %.2f]", wd.x0, wd.y0, wd.x1, wd.y1, wd.confidence);
    fputs(wd.text, stdout);
  }
  fputs("\n", stdout);
  api->freeResult(r);
  api->close(eng);
  fprintf(stderr, "load %.3f s, recognise %.3f s, %d words\n", std::chrono::duration<double>(t1 - t0).count(),
          std::chrono::duration<double>(t2 - t1).count(), 0);
  stbi_image_free(px);
  return 0;
}
