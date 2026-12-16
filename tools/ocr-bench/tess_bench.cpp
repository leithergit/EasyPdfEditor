// Tesseract candidate for the OCR comparison (docs/PLUGINS.md): recognises a
// grey PNG with tessdata_fast and prints the text lines and the time.
//   tess_bench <tessdata dir> <lang e.g. chi_sim+eng> <image.png> <dpi>
#include <tesseract/baseapi.h>
#include <leptonica/allheaders.h>

#include <chrono>
#include <cstdio>
#include <memory>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"

int main(int argc, char** argv) {
  if (argc < 5) return 2;
  int w, h, n;
  unsigned char* px = stbi_load(argv[3], &w, &h, &n, 1);
  if (!px) return 1;
  auto t0 = std::chrono::steady_clock::now();
  tesseract::TessBaseAPI api;
  if (api.Init(argv[1], argv[2], tesseract::OEM_LSTM_ONLY)) return 1;
  api.SetPageSegMode(tesseract::PSM_AUTO);
  auto t1 = std::chrono::steady_clock::now();
  api.SetImage(px, w, h, 1, w);
  api.SetSourceResolution(atoi(argv[4]));
  std::unique_ptr<char[]> text(api.GetUTF8Text());
  auto t2 = std::chrono::steady_clock::now();
  fputs(text.get(), stdout);
  fprintf(stderr, "init %.3f s, recognise %.3f s\n", std::chrono::duration<double>(t1 - t0).count(),
          std::chrono::duration<double>(t2 - t1).count());
  stbi_image_free(px);
  return 0;
}
