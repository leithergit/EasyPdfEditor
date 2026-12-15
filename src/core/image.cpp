// Image decoding / encoding via stb (public domain).
#include "easypdf/document.h"
#include "fileio.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_STDIO
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

namespace easypdf {

Image Image::fromFile(const std::string& path, std::string* error) {
  Image img;
  int w = 0, h = 0, n = 0;
  std::vector<uint8_t> bytes;
  if (!fileio::readAll(path, &bytes)) {
    if (error) *error = "cannot read file: " + path;
    return img;
  }
  unsigned char* rgba = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &n, 4);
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
  std::vector<uint8_t> out;
  auto sink = [](void* ctx, void* data, int size) {
    auto* v = static_cast<std::vector<uint8_t>*>(ctx);
    v->insert(v->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
  };
  if (!stbi_write_png_to_func(sink, &out, width, height, 4, rgba.data(), width * 4)) return false;
  return fileio::writeAll(path, out);
}

}  // namespace easypdf
