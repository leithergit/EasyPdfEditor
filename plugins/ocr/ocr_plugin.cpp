// EasyPdf Editor OCR plugin: PP-OCR (det + rec, Apache-2.0 models) on Tencent
// ncnn (BSD-3). No OpenCV: the pre/post-processing (resize, DB box finder with
// minimum-area rectangles and unclip, rectified line crops, CTC decoding) is
// written here. Exports the EpOcrApi of src/plugin/easypdf_plugin.h.
//
// Files beside the library: det.param/det.bin (text detection), rec.param/
// rec.bin (line recognition), keys.txt (one character per line, CTC classes
// 1..N; 0 is the blank, N+1 the space). The same files in another folder are a
// larger model (PP-OCRv6 small / medium): open() takes it as "<lang>@<folder>".
#include "easypdf_plugin.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "layer.h"
#include "net.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {

const EpHost* g_host = nullptr;
std::string g_dir;

void setErr(char* err, int len, const std::string& msg) {
  if (err && len > 0) {
    std::snprintf(err, (size_t)len, "%s", msg.c_str());
  }
}

bool readFile(const std::string& path, std::vector<unsigned char>* out) {
#ifdef _WIN32
  int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
  std::wstring w(n > 0 ? n : 1, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], n);
  FILE* f = _wfopen(w.c_str(), L"rb");
#else
  FILE* f = std::fopen(path.c_str(), "rb");
#endif
  if (!f) return false;
  std::fseek(f, 0, SEEK_END);
  long size = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  out->resize(size > 0 ? (size_t)size + 1 : 1);
  size_t got = size > 0 ? std::fread(out->data(), 1, (size_t)size, f) : 0;
  std::fclose(f);
  (*out)[got] = 0;  // the .param text is read as a C string
  out->resize(got + 1);
  return got == (size_t)size;
}

// ------------------------------------------------------------------ geometry
struct Pt {
  float x, y;
};

// Rotated rectangle: corner `o` (top-left in text direction), unit vector `u`
// along the text, `v` = u turned 90 degrees clockwise (down the page), sizes.
struct Box {
  Pt o, u, v;
  float w, h;
  float score;
};

float cross(const Pt& o, const Pt& a, const Pt& b) {
  return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

// Andrew's monotone chain; `p` is sorted and deduplicated in place.
std::vector<Pt> convexHull(std::vector<Pt>& p) {
  std::sort(p.begin(), p.end(), [](const Pt& a, const Pt& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
  p.erase(std::unique(p.begin(), p.end(), [](const Pt& a, const Pt& b) { return a.x == b.x && a.y == b.y; }),
          p.end());
  if (p.size() < 3) return p;
  std::vector<Pt> h(2 * p.size());
  size_t k = 0;
  for (size_t i = 0; i < p.size(); ++i) {
    while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k;
    h[k++] = p[i];
  }
  for (size_t i = p.size() - 1, t = k + 1; i-- > 0;) {
    while (k >= t && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k;
    h[k++] = p[i];
  }
  h.resize(k - 1);
  return h;
}

// Minimum-area enclosing rectangle of a convex polygon (rotating edges).
// The text direction u is the rectangle side closest to horizontal.
bool minAreaRect(const std::vector<Pt>& hull, Box* box) {
  if (hull.size() < 3) return false;
  float best = 1e30f;
  for (size_t i = 0; i < hull.size(); ++i) {
    const Pt& a = hull[i];
    const Pt& b = hull[(i + 1) % hull.size()];
    float ex = b.x - a.x, ey = b.y - a.y, len = std::sqrt(ex * ex + ey * ey);
    if (len < 1e-6f) continue;
    ex /= len;
    ey /= len;
    float mnu = 1e30f, mxu = -1e30f, mnv = 1e30f, mxv = -1e30f;
    for (const Pt& p : hull) {
      float pu = p.x * ex + p.y * ey, pv = -p.x * ey + p.y * ex;
      mnu = std::min(mnu, pu);
      mxu = std::max(mxu, pu);
      mnv = std::min(mnv, pv);
      mxv = std::max(mxv, pv);
    }
    float area = (mxu - mnu) * (mxv - mnv);
    if (area < best) {
      best = area;
      // Turn the frame so u is within 45 degrees of +x.
      Pt u{ex, ey};
      float u0 = mnu, u1 = mxu, v0 = mnv, v1 = mxv;
      // v axis of this frame is (-ey, ex).
      Pt v{-ey, ex};
      for (int r = 0; r < 4 && !(u.x >= std::fabs(u.y)); ++r) {
        // rotate the frame by 90 degrees: new u = old v, new v = -old u
        Pt nu = v, nv{-u.x, -u.y};
        float nu0 = v0, nu1 = v1, nv0 = -u1, nv1 = -u0;
        u = nu;
        v = nv;
        u0 = nu0;
        u1 = nu1;
        v0 = nv0;
        v1 = nv1;
      }
      box->u = u;
      box->v = v;
      box->w = u1 - u0;
      box->h = v1 - v0;
      box->o = {u.x * u0 + v.x * v0, u.y * u0 + v.y * v0};
    }
  }
  return best < 1e29f;
}

// ------------------------------------------------------------------ images
// Area-average (shrink) or bilinear (grow) resize of an 8-bit grey image into
// floats 0..1.
void resizeGrey(const unsigned char* src, int w, int h, int stride, int dw, int dh, std::vector<float>* out) {
  out->assign((size_t)dw * dh, 0.f);
  const float sx = (float)w / dw, sy = (float)h / dh;
  if (sx >= 1.f && sy >= 1.f) {
    // separable box filter with fractional edges
    std::vector<float> tmp((size_t)dw * h);
    for (int y = 0; y < h; ++y) {
      const unsigned char* row = src + (size_t)y * stride;
      for (int x = 0; x < dw; ++x) {
        float a = x * sx, b = a + sx, s = 0.f;
        int i0 = (int)a, i1 = std::min(w, (int)std::ceil(b));
        for (int i = i0; i < i1; ++i) {
          float lo = std::max(a, (float)i), hi = std::min(b, (float)(i + 1));
          s += row[i] * (hi - lo);
        }
        tmp[(size_t)y * dw + x] = s / (sx * 255.f);
      }
    }
    for (int y = 0; y < dh; ++y) {
      float a = y * sy, b = a + sy;
      int j0 = (int)a, j1 = std::min(h, (int)std::ceil(b));
      float* o = out->data() + (size_t)y * dw;
      for (int j = j0; j < j1; ++j) {
        float wgt = (std::min(b, (float)(j + 1)) - std::max(a, (float)j)) / sy;
        const float* t = tmp.data() + (size_t)j * dw;
        for (int x = 0; x < dw; ++x) o[x] += t[x] * wgt;
      }
    }
    return;
  }
  for (int y = 0; y < dh; ++y) {
    float fy = std::min(std::max((y + 0.5f) * sy - 0.5f, 0.f), (float)(h - 1));
    int y0 = (int)fy, y1 = std::min(y0 + 1, h - 1);
    float ay = fy - y0;
    for (int x = 0; x < dw; ++x) {
      float fx = std::min(std::max((x + 0.5f) * sx - 0.5f, 0.f), (float)(w - 1));
      int x0 = (int)fx, x1 = std::min(x0 + 1, w - 1);
      float ax = fx - x0;
      const unsigned char* r0 = src + (size_t)y0 * stride;
      const unsigned char* r1 = src + (size_t)y1 * stride;
      float top = r0[x0] + (r0[x1] - r0[x0]) * ax, bot = r1[x0] + (r1[x1] - r1[x0]) * ax;
      (*out)[(size_t)y * dw + x] = (top + (bot - top) * ay) / 255.f;
    }
  }
}

float sampleBilinear(const unsigned char* src, int w, int h, int stride, float fx, float fy) {
  fx = std::min(std::max(fx, 0.f), (float)(w - 1));
  fy = std::min(std::max(fy, 0.f), (float)(h - 1));
  int x0 = (int)fx, y0 = (int)fy, x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
  float ax = fx - x0, ay = fy - y0;
  const unsigned char* r0 = src + (size_t)y0 * stride;
  const unsigned char* r1 = src + (size_t)y1 * stride;
  float top = r0[x0] + (r0[x1] - r0[x0]) * ax, bot = r1[x0] + (r1[x1] - r1[x0]) * ax;
  return top + (bot - top) * ay;
}

// ------------------------------------------------------------------ DB post-process
struct Run {
  int y, x0, x1;  // inclusive
  int label;
};

int findRoot(std::vector<int>& parent, int a) {
  while (parent[a] != a) {
    parent[a] = parent[parent[a]];
    a = parent[a];
  }
  return a;
}

// Text boxes from the probability map (pm x ph) in map pixels.
std::vector<Box> dbBoxes(const float* prob, int pw, int ph, float thresh, float boxThresh, float unclip) {
  // 1. runs of foreground per row, union with 8-connected runs of the row above
  std::vector<Run> runs;
  std::vector<int> parent;
  size_t prevBegin = 0, prevEnd = 0;
  for (int y = 0; y < ph; ++y) {
    const float* row = prob + (size_t)y * pw;
    size_t curBegin = runs.size();
    for (int x = 0; x < pw;) {
      if (row[x] <= thresh) {
        ++x;
        continue;
      }
      int x0 = x;
      while (x < pw && row[x] > thresh) ++x;
      Run r{y, x0, x - 1, (int)parent.size()};
      parent.push_back(r.label);
      for (size_t k = prevBegin; k < prevEnd; ++k) {
        const Run& p = runs[k];
        if (p.x1 + 1 < r.x0 || p.x0 > r.x1 + 1) continue;
        int a = findRoot(parent, p.label), b = findRoot(parent, r.label);
        if (a != b) parent[std::max(a, b)] = std::min(a, b);
      }
      runs.push_back(r);
    }
    prevBegin = curBegin;
    prevEnd = runs.size();
  }
  // 2. group runs by component
  std::vector<int> compOf(parent.size(), -1);
  std::vector<std::vector<int>> comps;
  for (size_t i = 0; i < runs.size(); ++i) {
    int root = findRoot(parent, runs[i].label);
    if (compOf[root] < 0) {
      compOf[root] = (int)comps.size();
      comps.emplace_back();
    }
    comps[compOf[root]].push_back((int)i);
  }
  // 3. box per component
  std::vector<Box> boxes;
  std::vector<Pt> pts;
  for (const auto& c : comps) {
    if (c.size() < 2) continue;
    pts.clear();
    for (int i : c) {
      const Run& r = runs[i];
      pts.push_back({(float)r.x0, (float)r.y});
      pts.push_back({(float)r.x1 + 1, (float)r.y});
      pts.push_back({(float)r.x0, (float)r.y + 1});
      pts.push_back({(float)r.x1 + 1, (float)r.y + 1});
    }
    std::vector<Pt> hull = convexHull(pts);
    Box b;
    if (!minAreaRect(hull, &b) || std::min(b.w, b.h) < 3.f) continue;
    // score: mean probability inside the rectangle (PaddleOCR "box_score_fast")
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    for (const Pt& p : hull) {
      minx = std::min(minx, p.x);
      maxx = std::max(maxx, p.x);
      miny = std::min(miny, p.y);
      maxy = std::max(maxy, p.y);
    }
    double sum = 0;
    int n = 0;
    for (int y = std::max(0, (int)miny); y < std::min(ph, (int)std::ceil(maxy)); ++y)
      for (int x = std::max(0, (int)minx); x < std::min(pw, (int)std::ceil(maxx)); ++x) {
        float dx = x + 0.5f - b.o.x, dy = y + 0.5f - b.o.y;
        float pu = dx * b.u.x + dy * b.u.y, pv = dx * b.v.x + dy * b.v.y;
        if (pu < 0 || pu > b.w || pv < 0 || pv > b.h) continue;
        sum += prob[(size_t)y * pw + x];
        ++n;
      }
    if (n == 0 || sum / n < boxThresh) continue;
    b.score = (float)(sum / n);
    // unclip: grow by area * ratio / perimeter on every side
    float d = b.w * b.h * unclip / (2.f * (b.w + b.h));
    b.o = {b.o.x - d * (b.u.x + b.v.x), b.o.y - d * (b.u.y + b.v.y)};
    b.w += 2 * d;
    b.h += 2 * d;
    if (std::min(b.w, b.h) < 5.f) continue;
    boxes.push_back(b);
  }
  return boxes;
}

// ----------------------------------------------------- layers of the larger models
// LayerNorm and self-attention (MultiHeadAttention) appear only in the small and medium
// recognisers, a few times on a short sequence (one token per 8 pixels of a text line), so plain loops do.
// They are added here instead of ncnn's own layers, which would grow the DLL by ~80 KB.
struct LayerNormLayer : ncnn::Layer {
  int size = 0, affine = 1;
  float eps = 1e-5f;
  ncnn::Mat gamma, beta;
  LayerNormLayer() { one_blob_only = support_inplace = true; }
  int load_param(const ncnn::ParamDict& pd) override {
    size = pd.get(0, 0);
    eps = pd.get(1, 0.001f);
    affine = pd.get(2, 1);
    return 0;
  }
  int load_model(const ncnn::ModelBin& mb) override {
    if (!affine) return 0;
    gamma = mb.load(size, 1);
    beta = mb.load(size, 1);
    return gamma.empty() || beta.empty() ? -100 : 0;
  }
  int forward_inplace(ncnn::Mat& m, const ncnn::Option&) const override {
    if (m.w != size || m.dims < 1 || m.dims > 3) return -1;  // only "over the last axis"
    for (int c = 0; c < m.c; ++c)
      for (int y = 0; y < m.h; ++y) {
        float* p = m.channel(c).row(y);
        float mean = 0, var = 0;
        for (int i = 0; i < size; ++i) mean += p[i];
        mean /= size;
        for (int i = 0; i < size; ++i) var += (p[i] - mean) * (p[i] - mean);
        const float k = 1.f / std::sqrt(var / size + eps);
        for (int i = 0; i < size; ++i)
          p[i] = (p[i] - mean) * k * (affine ? gamma[i] : 1.f) + (affine ? beta[i] : 0.f);
      }
    return 0;
  }
};

struct AttentionLayer : ncnn::Layer {  // self-attention: one input, q = k = v
  int embed = 0, heads = 1, qdim = 0;
  float scale = 1;
  ncnn::Mat w[4], b[4];  // q, k, v, out: weight [embed x qdim] row-major, bias [embed]
  AttentionLayer() { one_blob_only = true; }
  int load_param(const ncnn::ParamDict& pd) override {
    embed = pd.get(0, 0);
    heads = pd.get(1, 1);
    qdim = embed ? pd.get(2, 0) / embed : 0;
    if (embed <= 0 || heads <= 0 || embed % heads || qdim != embed || pd.get(3, embed) != embed ||
        pd.get(4, embed) != embed || pd.get(5, 0) || pd.get(7, 0))
      return -1;  // only plain self-attention (no mask, no cache)
    scale = pd.get(6, 1.f / std::sqrt(float(embed / heads)));
    return 0;
  }
  int load_model(const ncnn::ModelBin& mb) override {
    for (int i = 0; i < 4; ++i) {
      w[i] = mb.load(embed * embed, 0);
      b[i] = mb.load(embed, 1);
      if (w[i].empty() || b[i].empty()) return -100;
    }
    return 0;
  }
  // out[s][j] = bias[j] + sum_k in[s][k] * W[j][k], for n rows of e values.
  static void affine(const float* in, int n, int e, const ncnn::Mat& W, const ncnn::Mat& B, float k, float* out) {
    for (int s = 0; s < n; ++s, in += e)
      for (int j = 0; j < e; ++j) {
        const float* wr = (const float*)W + (size_t)j * e;
        float sum = B[j];
        for (int x = 0; x < e; ++x) sum += in[x] * wr[x];
        *out++ = sum * k;
      }
  }
  int forward(const ncnn::Mat& in, ncnn::Mat& out, const ncnn::Option& opt) const override {
    if (in.dims != 2 || in.w != embed) return -1;
    const int n = in.h, e = embed, d = e / heads;
    std::vector<float> x((size_t)n * e), q(x.size()), k(x.size()), v(x.size()), a(x.size()), p(n);
    for (int s = 0; s < n; ++s) std::memcpy(&x[(size_t)s * e], in.row(s), sizeof(float) * e);
    affine(x.data(), n, e, w[0], b[0], scale, q.data());
    affine(x.data(), n, e, w[1], b[1], 1.f, k.data());
    affine(x.data(), n, e, w[2], b[2], 1.f, v.data());
    for (int h = 0; h < heads; ++h)
      for (int i = 0; i < n; ++i) {
        const float* qi = &q[(size_t)i * e + h * d];
        float mx = -1e30f, sum = 0;
        for (int j = 0; j < n; ++j) {
          const float* kj = &k[(size_t)j * e + h * d];
          float t = 0;
          for (int l = 0; l < d; ++l) t += qi[l] * kj[l];
          p[j] = t;
          mx = std::max(mx, t);
        }
        for (int j = 0; j < n; ++j) sum += (p[j] = std::exp(p[j] - mx));
        float* ai = &a[(size_t)i * e + h * d];
        for (int l = 0; l < d; ++l) ai[l] = 0;
        for (int j = 0; j < n; ++j) {
          const float pj = p[j] / sum;
          const float* vj = &v[(size_t)j * e + h * d];
          for (int l = 0; l < d; ++l) ai[l] += pj * vj[l];
        }
      }
    out.create(e, n, 4u, opt.blob_allocator);
    if (out.empty()) return -100;
    affine(a.data(), n, e, w[3], b[3], 1.f, x.data());
    for (int s = 0; s < n; ++s) std::memcpy(out.row(s), &x[(size_t)s * e], sizeof(float) * e);
    return 0;
  }
};

ncnn::Layer* makeLayerNorm(void*) { return new LayerNormLayer; }
ncnn::Layer* makeAttention(void*) { return new AttentionLayer; }

// ------------------------------------------------------------------ engine
struct Engine {
  ncnn::Net det, rec;
  std::vector<unsigned char> detParam, detBin, recParam, recBin;
  std::vector<std::string> keys;  // CTC class -> UTF-8
  std::vector<char> allowed;      // class usable for the chosen languages
  int threads = 1;
  // tuning
  float detDpi = 128.f, thresh = 0.3f, boxThresh = 0.5f, unclip = 1.6f, dropScore = 0.5f;
};

bool loadNet(ncnn::Net& net, const std::string& base, std::vector<unsigned char>& param,
             std::vector<unsigned char>& bin, std::string* err) {
  if (!readFile(base + ".param", &param) || !readFile(base + ".bin", &bin)) {
    *err = "missing model file " + base + ".param/.bin";
    return false;
  }
  net.opt.use_vulkan_compute = false;
  net.opt.num_threads = 1;
  net.opt.lightmode = true;
  net.register_custom_layer("EpLayerNorm", makeLayerNorm);  // make-models.sh renames them so,
  net.register_custom_layer("EpAttention", makeAttention);  // ncnn logs a line for a built-in name
  if (net.load_param_mem((const char*)param.data()) != 0) {
    *err = "cannot read " + base + ".param";
    return false;
  }
  if (net.load_model(bin.data()) == 0) {
    *err = "cannot read " + base + ".bin";
    return false;
  }
  return true;
}

bool isCjkOrFullWidth(const std::string& s) {
  return !s.empty() && (unsigned char)s[0] >= 0xE0;  // 3/4-byte UTF-8: U+0800 and above
}

// CJK ideographs, kana, hangul, full-width forms and CJK punctuation (U+2E80 and up):
// such runs become words of their own, so each script gets its own stretched box.
bool isWide(const std::string& s) {
  const unsigned char* p = (const unsigned char*)s.c_str();
  if (p[0] < 0xE0) return false;
  unsigned cp = p[0] >= 0xF0 ? 0x10000 : ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
  return cp >= 0x2E80;
}

const char* ocrLanguages() { return "zh,en"; }

void* ocrOpen(const char* lang, char* err, int errLen) {
  std::string l = lang && *lang ? lang : "zh+en";
  std::string dir = g_dir;  // "<lang>@<folder>": the model files of a larger model
  const size_t at = l.find('@');
  if (at != std::string::npos) {
    dir = l.substr(at + 1);
    l.erase(at);
    if (l.empty()) l = "zh+en";
  }
  bool zh = l.find("zh") != std::string::npos || l.find("chi") != std::string::npos;
  bool en = l.find("en") != std::string::npos;
  if (!zh && !en) {
    setErr(err, errLen, "unsupported language \"" + l + "\" (available: zh, en)");
    return nullptr;
  }
  auto* e = new Engine;
  std::string msg;
  if (!loadNet(e->det, dir + "/det", e->detParam, e->detBin, &msg) ||
      !loadNet(e->rec, dir + "/rec", e->recParam, e->recBin, &msg)) {
    setErr(err, errLen, msg);
    delete e;
    return nullptr;
  }
  std::vector<unsigned char> keys;
  if (!readFile(dir + "/keys.txt", &keys)) {
    setErr(err, errLen, "missing " + dir + "/keys.txt");
    delete e;
    return nullptr;
  }
  e->keys.push_back("");  // CTC blank
  size_t start = 0;
  for (size_t i = 0; i + 1 < keys.size(); ++i)
    if (keys[i] == '\n') {
      size_t end = i;
      if (end > start && keys[end - 1] == '\r') --end;
      e->keys.emplace_back((const char*)keys.data() + start, end - start);
      start = i + 1;
    }
  if (start + 1 < keys.size()) e->keys.emplace_back((const char*)keys.data() + start, keys.size() - 1 - start);
  e->keys.push_back(" ");
  e->allowed.resize(e->keys.size(), 1);
  if (!zh)
    for (size_t i = 0; i < e->keys.size(); ++i)
      if (isCjkOrFullWidth(e->keys[i])) e->allowed[i] = 0;
  unsigned hw = std::thread::hardware_concurrency();
  e->threads = (int)std::max(1u, std::min(hw ? hw : 1u, 4u));
  if (const char* t = std::getenv("EASYPDF_OCR_THREADS")) e->threads = std::max(1, std::atoi(t));
  return e;
}

struct Char {
  int cls;
  float center;  // x in box units (pixels along u)
};

struct LineResult {
  Box box;
  std::vector<Char> chars;
  float score = 0;
  bool ok = false;
};

// Recognises one text box: rectified crop at height 48, CTC greedy decode.
void recognizeBox(Engine* e, const unsigned char* grey, int w, int h, int stride, LineResult* out) {
  Box b = out->box;
  bool vertical = b.h > 1.5f * b.w;
  if (vertical) {  // vertical text: read top to bottom (turn the box)
    Pt nu = b.v, nv{-b.u.x, -b.u.y};
    b.o = {b.o.x + b.u.x * b.w, b.o.y + b.u.y * b.w};
    std::swap(b.w, b.h);
    b.u = nu;
    b.v = nv;
  }
  const int H = 48;
  int W = std::max(8, std::min(4800, (int)std::ceil(H * b.w / b.h)));
  float su = b.w / W, sv = b.h / H;
  int k = std::max(1, std::min(4, (int)std::ceil(std::max(su, sv) - 0.25f)));
  ncnn::Mat in(W, H, 3);
  float* c0 = in.channel(0);
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) {
      float acc = 0;
      for (int j = 0; j < k; ++j)
        for (int i = 0; i < k; ++i) {
          float pu = (x + (i + 0.5f) / k) * su, pv = (y + (j + 0.5f) / k) * sv;
          float fx = b.o.x + pu * b.u.x + pv * b.v.x - 0.5f, fy = b.o.y + pu * b.u.y + pv * b.v.y - 0.5f;
          acc += sampleBilinear(grey, w, h, stride, fx, fy);
        }
      c0[y * W + x] = acc / (k * k) / 127.5f - 1.f;
    }
  std::memcpy(in.channel(1), c0, sizeof(float) * W * H);
  std::memcpy(in.channel(2), c0, sizeof(float) * W * H);
  ncnn::Extractor ex = e->rec.create_extractor();
  ex.input("in0", in);
  ncnn::Mat prob;
  if (ex.extract("out0", prob) != 0) return;
  const int T = prob.h, C = prob.w;
  if (C != (int)e->keys.size()) return;
  int prev = 0, emitted = 0;
  double sum = 0;
  for (int t = 0; t < T; ++t) {
    const float* p = prob.row(t);
    int best = 0;
    float bp = p[0];
    for (int c = 1; c < C; ++c)
      if (p[c] > bp && e->allowed[c]) {
        bp = p[c];
        best = c;
      }
    if (best != 0 && best != prev) {
      out->chars.push_back({best, (t + 0.5f) * W / T * su});
      sum += bp;
      ++emitted;
    }
    prev = best;
  }
  // drop leading / trailing spaces
  while (!out->chars.empty() && out->chars.back().cls == C - 1) out->chars.pop_back();
  size_t lead = 0;
  while (lead < out->chars.size() && out->chars[lead].cls == C - 1) ++lead;
  out->chars.erase(out->chars.begin(), out->chars.begin() + lead);
  if (out->chars.empty()) return;
  out->score = (float)(sum / emitted);
  if (vertical) {
    out->box = b;  // word boxes follow the reading direction
  }
  out->ok = out->score >= e->dropScore;
}

struct ResultStore {
  EpOcrResult r{};
  std::vector<EpOcrWord> words;
  std::vector<std::string> texts;
};

int ocrRecognize(void* engine, const unsigned char* grey, int w, int h, int stride, int dpi, EpOcrResult** out,
                 char* err, int errLen) {
  auto* e = (Engine*)engine;
  *out = nullptr;
  if (!e || !grey || w < 8 || h < 8) {
    setErr(err, errLen, "empty image");
    return 1;
  }
  const bool debug = std::getenv("EASYPDF_OCR_DEBUG") != nullptr;
  auto t0 = std::chrono::steady_clock::now();
  // ---- detection at about detDpi (multiples of 32 per side)
  float s = dpi > 0 ? e->detDpi / dpi : 1600.f / std::max(w, h);
  s = std::min(2.f, s);
  float maxSide = 4096.f;
  if (std::max(w, h) * s > maxSide) s = maxSide / std::max(w, h);
  int dw = std::max(32, (int)std::lround(w * s / 32) * 32), dh = std::max(32, (int)std::lround(h * s / 32) * 32);
  std::vector<float> small;
  resizeGrey(grey, w, h, stride, dw, dh, &small);
  // The page is cut into horizontal bands that overlap by kOverlap rows and are
  // detected in parallel; each band keeps the middle of its overlaps.
  const int kOverlap = 96;
  int bands = std::max(1, std::min(e->threads, dh / 384));
  int step = ((dh + bands - 1) / bands + 31) / 32 * 32;
  std::vector<float> prob((size_t)dw * dh);
  std::atomic<bool> failed{false};
  auto detectBand = [&](int b) {
    int y0 = b * step, y1 = std::min(dh, y0 + step);  // rows this band owns
    if (y0 >= y1) return;
    int a0 = std::max(0, y0 - kOverlap), a1 = std::min(dh, y1 + kOverlap);
    a0 = a0 / 32 * 32;
    a1 = std::min(dh, (a1 + 31) / 32 * 32);
    const int bh = a1 - a0;
    ncnn::Mat in(dw, bh, 3);
    const float mean[3] = {0.485f, 0.456f, 0.406f}, stdv[3] = {0.229f, 0.224f, 0.225f};
    for (int c = 0; c < 3; ++c) {
      float* d = in.channel(c);
      const float* src = small.data() + (size_t)a0 * dw;
      for (size_t i = 0; i < (size_t)dw * bh; ++i) d[i] = (src[i] - mean[c]) / stdv[c];
    }
    ncnn::Mat out;
    ncnn::Extractor ex = e->det.create_extractor();
    ex.input("in0", in);
    if (ex.extract("out0", out) != 0 || out.w != dw || out.h != bh) {
      failed = true;
      return;
    }
    for (int y = y0; y < y1; ++y)
      std::memcpy(prob.data() + (size_t)y * dw, out.row(y - a0), sizeof(float) * dw);
  };
  {
    std::vector<std::thread> pool;
    for (int b = 1; b < bands; ++b) pool.emplace_back(detectBand, b);
    detectBand(0);
    for (auto& t : pool) t.join();
  }
  std::vector<float>().swap(small);
  if (failed) {
    setErr(err, errLen, "text detection failed");
    return 1;
  }
  std::vector<Box> boxes = dbBoxes(prob.data(), dw, dh, e->thresh, e->boxThresh, e->unclip);
  std::vector<float>().swap(prob);
  if (debug)
    std::fprintf(stderr, "det %dx%d: %.3f s, %d boxes\n", dw, dh,
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), (int)boxes.size());
  const float fx = (float)w / dw, fy = (float)h / dh;
  for (Box& b : boxes) {  // back to image pixels (fx ~ fy)
    Pt ou{b.u.x * b.w * fx, b.u.y * b.w * fx}, ov{b.v.x * b.h * fy, b.v.y * b.h * fy};
    b.o = {b.o.x * fx, b.o.y * fy};
    b.w = std::sqrt(ou.x * ou.x + ou.y * ou.y);
    b.h = std::sqrt(ov.x * ov.x + ov.y * ov.y);
    b.u = {ou.x / b.w, ou.y / b.w};
    b.v = {ov.x / b.h, ov.y / b.h};
  }

  // ---- reading order: group boxes into lines by vertical overlap, left to right
  auto cy = [](const Box& b) { return b.o.y + 0.5f * (b.u.y * b.w + b.v.y * b.h); };
  auto cx = [](const Box& b) { return b.o.x + 0.5f * (b.u.x * b.w + b.v.x * b.h); };
  std::sort(boxes.begin(), boxes.end(), [&](const Box& a, const Box& b) { return cy(a) < cy(b); });
  std::vector<int> lineOf(boxes.size(), 0);
  {
    int line = -1;
    float lineY = -1e9f, lineH = 0;
    for (size_t i = 0; i < boxes.size(); ++i) {
      float y = cy(boxes[i]), hh = std::min(boxes[i].h, boxes[i].w);
      if (line < 0 || std::fabs(y - lineY) > 0.5f * std::min(hh, lineH)) {
        ++line;
        lineY = y;
        lineH = hh;
      }
      lineOf[i] = line;
    }
    std::vector<size_t> order(boxes.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
      return lineOf[a] != lineOf[b] ? lineOf[a] < lineOf[b] : cx(boxes[a]) < cx(boxes[b]);
    });
    std::vector<Box> sorted;
    std::vector<int> sortedLine;
    for (size_t i : order) {
      sorted.push_back(boxes[i]);
      sortedLine.push_back(lineOf[i]);
    }
    boxes.swap(sorted);
    lineOf.swap(sortedLine);
  }

  // ---- recognition, spread over worker threads; the calling thread reports progress
  std::vector<LineResult> lines(boxes.size());
  for (size_t i = 0; i < boxes.size(); ++i) lines[i].box = boxes[i];
  std::atomic<int> next{0}, done{0};
  std::atomic<bool> cancel{false};
  auto work = [&](bool reporter) {
    for (;;) {
      if (cancel) return;
      int i = next++;
      if (i >= (int)lines.size()) return;
      recognizeBox(e, grey, w, h, stride, &lines[i]);
      int d = ++done;
      if (reporter && g_host && g_host->progress && !g_host->progress(g_host->ctx, d, (int)lines.size()))
        cancel = true;
    }
  };
  std::vector<std::thread> pool;
  int nt = std::min<int>(e->threads, (int)lines.size());
  for (int t = 1; t < nt; ++t) pool.emplace_back(work, false);
  work(true);
  for (auto& t : pool) t.join();
  if (cancel) {
    setErr(err, errLen, "cancelled");
    return 2;
  }

  // ---- words: split each line at spaces; boxes from the CTC time steps
  auto* store = new ResultStore;
  const int space = (int)e->keys.size() - 1;
  for (size_t li = 0; li < lines.size(); ++li) {
    const LineResult& L = lines[li];
    if (!L.ok) continue;
    const Box& b = L.box;
    const auto& ch = L.chars;
    size_t n = ch.size();
    std::vector<float> left(n), right(n);
    for (size_t i = 0; i < n; ++i) {
      float half = 0.5f * b.h * 0.6f;  // fallback half advance
      if (n > 1) half = 0.5f * (i + 1 < n ? ch[i + 1].center - ch[i].center : ch[i].center - ch[i - 1].center);
      left[i] = i > 0 ? 0.5f * (ch[i - 1].center + ch[i].center) : std::max(0.f, ch[i].center - half);
      right[i] = i + 1 < n ? 0.5f * (ch[i].center + ch[i + 1].center) : std::min(b.w, ch[i].center + half);
    }
    for (size_t i = 0; i < n;) {
      if (ch[i].cls == space) {
        ++i;
        continue;
      }
      size_t j = i;
      std::string text;
      float conf = 0;
      const bool wide = isWide(e->keys[ch[i].cls]);
      while (j < n && ch[j].cls != space && isWide(e->keys[ch[j].cls]) == wide) text += e->keys[ch[j++].cls];
      float u0 = left[i], u1 = right[j - 1];
      // the four corners -> axis-aligned box in image pixels
      float xs[4], ys[4];
      const float us[4] = {u0, u1, u0, u1}, vs[4] = {0, 0, b.h, b.h};
      for (int c = 0; c < 4; ++c) {
        xs[c] = b.o.x + us[c] * b.u.x + vs[c] * b.v.x;
        ys[c] = b.o.y + us[c] * b.u.y + vs[c] * b.v.y;
      }
      EpOcrWord wd{};
      wd.x0 = std::max(0.f, *std::min_element(xs, xs + 4));
      wd.x1 = std::min((float)w, *std::max_element(xs, xs + 4));
      wd.y0 = std::max(0.f, *std::min_element(ys, ys + 4));
      wd.y1 = std::min((float)h, *std::max_element(ys, ys + 4));
      conf = L.score;
      wd.confidence = conf;
      wd.line = lineOf[li];
      store->words.push_back(wd);
      store->texts.push_back(text);
      i = j;
    }
  }
  for (size_t i = 0; i < store->words.size(); ++i) store->words[i].text = store->texts[i].c_str();
  store->r.count = (int)store->words.size();
  store->r.words = store->words.data();
  *out = &store->r;
  return 0;
}

void ocrFreeResult(EpOcrResult* r) {
  // EpOcrResult is the first member of ResultStore
  delete reinterpret_cast<ResultStore*>(r);
}

void ocrClose(void* engine) { delete (Engine*)engine; }

const EpOcrApi kApi = {ocrLanguages, ocrOpen, ocrRecognize, ocrFreeResult, ocrClose};
const EpPlugin kPlugin = {EP_ABI_VERSION, EP_KIND_OCR, "ocr", "OCR (PP-OCR on ncnn)", "1.1",
                          "ncnn BSD-3-Clause; PP-OCRv6 models Apache-2.0", &kApi};

}  // namespace

extern "C" EP_EXPORT const EpPlugin* easypdf_plugin_entry(const EpHost* host) {
  g_host = host;
  g_dir = host && host->pluginDir ? host->pluginDir : ".";
  return &kPlugin;
}
