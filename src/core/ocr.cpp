// EasyPdf Editor - OCR through the optional plugin. See easypdf/ocr.h.
#include "easypdf/ocr.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "../plugin/easypdf_plugin.h"
#include "easypdf/plugins.h"
#include "fileio.h"

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace easypdf {

bool ocrAvailable() { return pluginAvailable("ocr"); }

const char* const kOcrModels[2] = {"small", "medium"};

std::string ocrModelDir(const std::string& model) {
  // The first folder holding plugins/ocr-<model> counts, as for the plugin manager (which
  // replaces or removes that one); it is usable when its model files are there.
  for (const std::string& root : pluginSearchDirs()) {
    const std::string d = root + "/ocr-" + model;
#ifdef _WIN32
    const DWORD a = GetFileAttributesW(fileio::widen(d).c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) continue;
#else
    struct stat st;
    if (stat(d.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;
#endif
    FILE* f = fileio::open(d + "/rec.bin", "rb");
    if (f) std::fclose(f);
    return f ? d : std::string();
  }
  return std::string();
}

namespace {
const EpOcrApi* ocrApi(std::string* error) {
  std::string err;
  const EpPlugin* p = loadPlugin("ocr", &err);
  if (!p || p->kind != EP_KIND_OCR || !p->api) {
    if (error) *error = p ? "the ocr plugin is not an OCR plugin" : err;
    return nullptr;
  }
  return static_cast<const EpOcrApi*>(p->api);
}

// Plugin progress (lines of one page) -> caller progress (100 steps per page).
struct ProgressCtx {
  const OcrOptions* opt;
  int base = 0, total = 0;
  bool cancelled = false;
};
int pluginProgress(void* ctx, int done, int total) {
  auto* c = static_cast<ProgressCtx*>(ctx);
  if (!c->opt->progress) return 1;
  int step = c->base + 10 + (total > 0 ? 90 * done / total : 0);
  if (!c->opt->progress(step, c->total)) c->cancelled = true;
  return c->cancelled ? 0 : 1;
}

// One OCR run: points the shared plugin host at this call's progress, and on every way out
// (an exception from rendering included) puts the host back, frees a result and closes the engine.
struct OcrRun {
  const EpOcrApi* api;
  void* engine;
  EpHost* host;
  EpHost saved;
  EpOcrResult* result = nullptr;
  OcrRun(const EpOcrApi* a, void* e, ProgressCtx* pc) : api(a), engine(e), host(pluginHost("ocr")), saved(*host) {
    host->progress = pluginProgress;
    host->ctx = pc;
  }
  ~OcrRun() {
    if (result) api->freeResult(result);
    host->progress = saved.progress;
    host->ctx = saved.ctx;
    api->close(engine);
  }
  OcrRun(const OcrRun&) = delete;
  OcrRun& operator=(const OcrRun&) = delete;
};
}  // namespace

std::string ocrLanguages(std::string* error) {
  const EpOcrApi* api = ocrApi(error);
  return api && api->languages ? api->languages() : std::string();
}

bool pageHasText(Document& doc, int page) {
  for (char c : doc.pageText(page))
    if (!std::isspace(static_cast<unsigned char>(c))) return true;
  return false;
}

bool ocrRecognize(Document& doc, const OcrOptions& opt, std::vector<OcrPageResult>* out, std::string* error) {
  out->clear();
  const EpOcrApi* api = ocrApi(error);
  if (!api) return false;
  std::vector<int> pages = opt.pages;
  if (pages.empty())
    for (int i = 0; i < doc.pageCount(); ++i) pages.push_back(i);
  std::string lang = opt.lang;
  if (!opt.model.empty()) {  // the plugin (1.1 and later) reads a larger model from "<lang>@<folder>"
    const EpPlugin* p = loadPlugin("ocr");
    if (!p || !p->version || std::strcmp(p->version, "1.1") < 0) {
      if (error) *error = "the OCR plugin is too old for model packs; update it in Help > Plugins";
      return false;
    }
    const std::string dir = ocrModelDir(opt.model);
    if (dir.empty()) {
      if (error) *error = "the OCR model \"" + opt.model + "\" is not installed (plugins/ocr-" + opt.model + ")";
      return false;
    }
    lang += "@" + dir;
  }
  char err[512] = "";
  void* engine = api->open(lang.c_str(), err, sizeof err);
  if (!engine) {
    if (error) *error = err[0] ? err : "the OCR engine could not start";
    return false;
  }
  ProgressCtx pc{&opt, 0, int(pages.size()) * 100};
  OcrRun run(api, engine, &pc);
  const int dpi = std::max(50, std::min(600, opt.dpi));
  const float scale = dpi / 72.f;
  bool ok = true;
  for (size_t i = 0; i < pages.size() && ok; ++i) {
    const int pg = pages[i];
    pc.base = int(i) * 100;
    if (opt.progress && !opt.progress(pc.base, pc.total)) {
      pc.cancelled = true;
      break;
    }
    OcrPageResult res;
    res.page = pg;
    if (pg < 0 || pg >= doc.pageCount()) continue;
    if (!opt.force && pageHasText(doc, pg)) {
      res.skipped = true;
      out->push_back(std::move(res));
      continue;
    }
    std::vector<uint8_t> grey;
    int w = 0, h = 0;
    {
      Image img = doc.renderPage(pg, scale, true, true);
      if (img.isNull()) {
        if (error) *error = "cannot render page " + std::to_string(pg + 1);
        ok = false;
        break;
      }
      w = img.width;
      h = img.height;
      grey.resize(size_t(w) * h);
      for (int y = 0; y < h; ++y) {
        const uint8_t* s = img.pixels.data() + size_t(y) * img.stride;
        uint8_t* d = grey.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x, s += 4) d[x] = uint8_t((s[0] * 29 + s[1] * 150 + s[2] * 77) >> 8);
      }
    }
    if (opt.progress && !opt.progress(pc.base + 10, pc.total)) {
      pc.cancelled = true;
      break;
    }
    EpOcrResult*& r = run.result;
    if (api->recognize(engine, grey.data(), w, h, w, dpi, &r, err, sizeof err) != 0 || !r) {
      if (!pc.cancelled && error) *error = err[0] ? err : "OCR failed";
      ok = false;
      break;
    }
    // A line whose box is taller than wide reads top to bottom (text turned 90 degrees
    // clockwise, as the PP-OCR plugin reads it): its baseline is the box's left edge.
    std::vector<float> lx0, ly0, lx1, ly1;
    for (int k = 0; k < r->count; ++k) {
      const EpOcrWord& src = r->words[k];
      size_t l = size_t(std::max(0, src.line));
      if (l >= lx0.size()) {
        lx0.resize(l + 1, 1e9f), ly0.resize(l + 1, 1e9f), lx1.resize(l + 1, -1e9f), ly1.resize(l + 1, -1e9f);
      }
      lx0[l] = std::min(lx0[l], src.x0), ly0[l] = std::min(ly0[l], src.y0);
      lx1[l] = std::max(lx1[l], src.x1), ly1[l] = std::max(ly1[l], src.y1);
    }
    for (int k = 0; k < r->count; ++k) {
      const EpOcrWord& src = r->words[k];
      if (!src.text || !*src.text) continue;
      OcrWord wd;
      wd.text = src.text;
      wd.line = src.line;
      wd.confidence = src.confidence;
      size_t l = size_t(std::max(0, src.line));
      if (ly1[l] - ly0[l] > 1.5f * (lx1[l] - lx0[l])) {
        wd.origin = doc.deviceToPage(pg, scale, src.x0, src.y0);
        wd.end = doc.deviceToPage(pg, scale, src.x0, src.y1);
        wd.top = doc.deviceToPage(pg, scale, src.x1, src.y0);
      } else {
        wd.origin = doc.deviceToPage(pg, scale, src.x0, src.y1);
        wd.end = doc.deviceToPage(pg, scale, src.x1, src.y1);
        wd.top = doc.deviceToPage(pg, scale, src.x0, src.y0);
      }
      PointF farTop = doc.deviceToPage(pg, scale, src.x1, src.y0);
      wd.box = RectF{std::min({wd.origin.x, wd.end.x, wd.top.x, farTop.x}), std::max({wd.origin.y, wd.end.y, wd.top.y, farTop.y}),
                     std::max({wd.origin.x, wd.end.x, wd.top.x, farTop.x}), std::min({wd.origin.y, wd.end.y, wd.top.y, farTop.y})};
      res.words.push_back(std::move(wd));
    }
    api->freeResult(r);
    r = nullptr;
    out->push_back(std::move(res));
  }
  if (pc.cancelled) {
    if (error) *error = "cancelled";
    return false;
  }
  if (ok && opt.progress) opt.progress(pc.total, pc.total);
  return ok;
}

std::string ocrResultText(const std::vector<OcrPageResult>& pages) {
  std::string t;
  for (size_t p = 0; p < pages.size(); ++p) {
    if (p) t += "\f";
    const auto& words = pages[p].words;
    std::vector<TextLayerPage> layer = ocrTextLayer({pages[p]});
    for (size_t i = 0; i < words.size(); ++i) {
      if (i) t += words[i].line != words[i - 1].line ? "\n" : layer[0].words[i - 1].spaceAfter ? " " : "";
      t += words[i].text;
    }
    if (!words.empty()) t += "\n";
  }
  return t;
}

std::vector<TextLayerPage> ocrTextLayer(const std::vector<OcrPageResult>& pages) {
  std::vector<TextLayerPage> layer;
  for (const auto& p : pages) {
    if (p.words.empty()) continue;
    TextLayerPage lp;
    lp.page = p.page;
    for (size_t i = 0; i < p.words.size(); ++i) {
      const OcrWord& w = p.words[i];
      TextLayerWord tw;
      tw.origin = w.origin;
      tw.end = w.end;
      tw.top = w.top;
      tw.text = w.text;
      // A space follows when the next word on the line starts a gap away (not when the
      // plugin only split a run where the script changes, e.g. "PDF文件").
      if (i + 1 < p.words.size() && p.words[i + 1].line == w.line) {
        const OcrWord& nx = p.words[i + 1];
        float dx = w.end.x - w.origin.x, dy = w.end.y - w.origin.y;
        float len = std::sqrt(dx * dx + dy * dy);
        float hx = w.top.x - w.origin.x, hy = w.top.y - w.origin.y;
        float h = std::sqrt(hx * hx + hy * hy);
        float gap = len > 0 ? ((nx.origin.x - w.end.x) * dx + (nx.origin.y - w.end.y) * dy) / len : 0;
        tw.spaceAfter = gap > 0.15f * h;
      }
      lp.words.push_back(std::move(tw));
    }
    layer.push_back(std::move(lp));
  }
  return layer;
}

std::unique_ptr<Document> ocrPages(Document& doc, const OcrOptions& opt, OcrReport* report, Bytes* before,
                                   std::string* error) {
  std::vector<OcrPageResult> res;
  if (!ocrRecognize(doc, opt, &res, error)) return nullptr;
  OcrReport rep;
  for (const auto& p : res) {
    if (p.skipped)
      ++rep.skipped;
    else
      ++rep.recognised;
    rep.words += int(p.words.size());
  }
  if (report) *report = rep;
  if (rep.words == 0) {
    if (error)
      *error = rep.recognised == 0 ? "every selected page already has text (force OCR to redo it)"
                                   : "no text was found on the selected pages";
    return nullptr;
  }
  std::vector<TextLayerPage> layer = ocrTextLayer(res);
  return applyTransform(doc, [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
    if (before) *before = in;
    return addTextLayer(in, pw, layer, out, e);
  }, error);
}

}  // namespace easypdf
