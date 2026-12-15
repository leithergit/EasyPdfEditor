// Image decoding / encoding via stb (public domain).
#include "easypdf/document.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace easypdf {

Image Image::fromFile(const std::string& path, std::string* error) {
  Image img;
  int w = 0, h = 0, n = 0;
  unsigned char* rgba = stbi_load(path.c_str(), &w, &h, &n, 4);
  if (!rgba) {
    if (error) *error = std::string("cannot decode image: ") + stbi_failure_reason();
    return img;
  }
  img.width = w;
  img.height = h;
  img.stride = w * 4;
  img.pixels.resize(static_cast<size_t>(img.stride) * h);
  for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
    img.pixels[i * 4 + 0] = rgba[i * 4 + 2];
    img.pixels[i * 4 + 1] = rgba[i * 4 + 1];
    img.pixels[i * 4 + 2] = rgba[i * 4 + 0];
    img.pixels[i * 4 + 3] = rgba[i * 4 + 3];
  }
  stbi_image_free(rgba);
  return img;
}

bool Image::savePng(const std::string& path) const {
  if (isNull()) return false;
  std::vector<unsigned char> rgba(static_cast<size_t>(width) * height * 4);
  for (int y = 0; y < height; ++y) {
    const uint8_t* row = pixels.data() + static_cast<size_t>(y) * stride;
    for (int x = 0; x < width; ++x) {
      unsigned char* o = &rgba[(static_cast<size_t>(y) * width + x) * 4];
      o[0] = row[x * 4 + 2];
      o[1] = row[x * 4 + 1];
      o[2] = row[x * 4 + 0];
      o[3] = row[x * 4 + 3];
    }
  }
  return stbi_write_png(path.c_str(), width, height, 4, rgba.data(), width * 4) != 0;
}

}  // namespace easypdf
