// PDF page analysis for the Office exporters: characters -> lines -> segments (cells / column
// pieces) -> reading order (two-column pages) -> paragraphs, simple tables and pictures.
// Everything is sorted once per page (O(n log n)); no per-character searches.
#include <fpdf_edit.h>
#include <fpdf_text.h>
#include <fpdfview.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>

#include "office.h"

namespace office {

std::string Seg::text() const {
  std::string s;
  for (const Run& r : runs) s += r.text;
  return s;
}

namespace {

bool isCjk(uint32_t c) {
  return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) ||
         (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x20000 && c <= 0x3FFFF);
}

struct Ch {
  float x0, x1, y0, y1, base, size;
  uint32_t cp;
  uint32_t color;
  int font;
  bool bold, italic;
};

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// "ABCDEF+TimesNewRomanPS-BoldMT" -> "Times New Roman"; unknown names keep their family part.
std::string cleanFontName(const std::string& raw) {
  std::string n = raw;
  if (n.size() > 7 && n[6] == '+') {
    bool tag = true;
    for (int i = 0; i < 6; ++i) tag = tag && n[i] >= 'A' && n[i] <= 'Z';
    if (tag) n = n.substr(7);
  }
  for (unsigned char c : n)
    if (c >= 0x80) return {};  // legacy-encoded CJK names: let the writer pick a default
  size_t cut = n.find_first_of(",-");
  std::string fam = n.substr(0, cut);
  const std::string l = lower(fam);
  static const struct {
    const char* key;
    const char* name;
  } map[] = {{"timesnewroman", "Times New Roman"}, {"times", "Times New Roman"}, {"arial", "Arial"},
             {"helvetica", "Arial"}, {"couriernew", "Courier New"}, {"courier", "Courier New"},
             {"calibri", "Calibri"}, {"cambria", "Cambria"}, {"georgia", "Georgia"}, {"verdana", "Verdana"},
             {"tahoma", "Tahoma"}, {"segoeui", "Segoe UI"}, {"garamond", "Garamond"},
             {"simsun", "SimSun"}, {"songti", "SimSun"}, {"stsong", "SimSun"}, {"simhei", "SimHei"},
             {"heiti", "SimHei"}, {"stheiti", "SimHei"}, {"kaiti", "KaiTi"}, {"stkaiti", "KaiTi"},
             {"fangsong", "FangSong"}, {"yahei", "Microsoft YaHei"}, {"dengxian", "DengXian"},
             {"mingliu", "MingLiU"}, {"msmincho", "MS Mincho"}, {"msgothic", "MS Gothic"},
             {"symbol", "Symbol"}, {"wingdings", "Wingdings"}};
  for (const auto& m : map)
    if (l.find(m.key) != std::string::npos) return m.name;
  for (const char* suffix : {"psmt", "mt", "ps"})
    if (fam.size() > std::strlen(suffix) + 2 && lower(fam.substr(fam.size() - std::strlen(suffix))) == suffix) {
      fam.erase(fam.size() - std::strlen(suffix));
      break;
    }
  return fam;
}

struct FontCache {
  struct Info {
    int index;
    bool bold, italic;
  };
  std::map<std::string, Info> byName;
  std::map<std::string, int> indexOf;
  std::vector<std::string>* names;
  Info get(const std::string& raw, int flags, int weight) {
    auto it = byName.find(raw);
    if (it != byName.end()) {
      Info i = it->second;
      i.bold = i.bold || weight >= 600 || (flags & (1 << 18));
      return i;
    }
    const std::string l = lower(raw);
    Info i;
    i.bold = weight >= 600 || (flags & (1 << 18)) || l.find("bold") != std::string::npos ||
             l.find("black") != std::string::npos || l.find("heavy") != std::string::npos;
    i.italic = (flags & (1 << 6)) || l.find("italic") != std::string::npos || l.find("oblique") != std::string::npos;
    const std::string clean = cleanFontName(raw);
    i.index = -1;
    if (!clean.empty()) {
      auto f = indexOf.find(clean);
      if (f == indexOf.end()) {
        f = indexOf.emplace(clean, static_cast<int>(names->size())).first;
        names->push_back(clean);
      }
      i.index = f->second;
    }
    byName[raw] = i;
    return i;
  }
};

// Reads the characters of one page (skips rotated text, control characters).
std::vector<Ch> readChars(FPDF_TEXTPAGE tp, FontCache* fonts) {
  std::vector<Ch> out;
  const int n = FPDFText_CountChars(tp);
  out.reserve(n > 0 ? n : 0);
  char fname[256];
  for (int i = 0; i < n; ++i) {
    uint32_t cp = FPDFText_GetUnicode(tp, i);
    if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < n) {  // UTF-16 surrogates (Windows builds)
      uint32_t lo = FPDFText_GetUnicode(tp, i + 1);
      if (lo >= 0xDC00 && lo <= 0xDFFF) {
        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
        ++i;
      }
    }
    if (cp < 0x20 || cp == 0xFFFE || cp == 0xFFFF || (cp >= 0xD800 && cp <= 0xDFFF)) continue;
    if (FPDFText_IsGenerated(tp, i) == 1) continue;
    float ang = FPDFText_GetCharAngle(tp, i);
    if (ang > 0.05f && ang < 6.23f) continue;  // rotated text (watermarks, margin notes)
    FS_RECTF r;
    if (!FPDFText_GetLooseCharBox(tp, i, &r)) continue;
    double ox = 0, oy = 0;
    FPDFText_GetCharOrigin(tp, i, &ox, &oy);
    Ch c;
    c.cp = cp;
    c.x0 = std::min(r.left, r.right);
    c.x1 = std::max(r.left, r.right);
    c.y0 = std::min(r.bottom, r.top);
    c.y1 = std::max(r.bottom, r.top);
    c.base = static_cast<float>(oy);
    c.size = static_cast<float>(FPDFText_GetFontSize(tp, i));
    if (!(c.size > 0.5f) || c.size > 500) c.size = std::max(1.f, c.y1 - c.y0);
    int flags = 0;
    unsigned long len = FPDFText_GetFontInfo(tp, i, fname, sizeof fname - 1, &flags);
    fname[len > 0 && len < sizeof fname ? len : 0] = 0;
    auto fi = fonts->get(fname, flags, FPDFText_GetFontWeight(tp, i));
    c.font = fi.index;
    c.bold = fi.bold;
    c.italic = fi.italic;
    unsigned int R = 0, G = 0, B = 0, A = 255;
    FPDFText_GetFillColor(tp, i, &R, &G, &B, &A);
    c.color = (R << 16) | (G << 8) | B;
    out.push_back(c);
  }
  return out;
}

float roundHalf(float v) { return std::round(v * 2.f) / 2.f; }

// Characters of one line (sorted by x) -> segments with runs and inserted word spaces.
void buildSegments(const std::vector<Ch>& ch, Line* L) {
  Seg seg;
  float lastX1 = -1e9f;
  bool lastSpace = true;
  uint32_t lastCp = 0;
  auto flush = [&] {
    while (!seg.runs.empty() && !seg.runs.back().text.empty() && seg.runs.back().text.back() == ' ')
      seg.runs.back().text.pop_back();
    if (!seg.runs.empty() && !seg.runs.back().text.empty() && !seg.runs.front().text.empty())
      L->segs.push_back(std::move(seg));
    seg = Seg();
    lastSpace = true;
  };
  for (const Ch& c : ch) {
    const bool space = c.cp == ' ' || c.cp == 0xA0 || c.cp == 0x3000;
    const float gap = c.x0 - lastX1;
    if (space) {
      if (!lastSpace && !seg.runs.empty()) {
        seg.runs.back().text += ' ';
        lastSpace = true;
      }
      continue;
    }
    if (!seg.runs.empty() && gap > std::max(c.size, 4.f)) {
      flush();
    }
    if (seg.runs.empty()) seg.x0 = c.x0;
    const bool cjk = isCjk(c.cp) || isCjk(lastCp);
    if (!seg.runs.empty() && !lastSpace && gap > (cjk ? 0.5f : 0.15f) * c.size) seg.runs.back().text += ' ';
    const float sz = roundHalf(c.size);
    if (seg.runs.empty() || seg.runs.back().size != sz || seg.runs.back().bold != c.bold ||
        seg.runs.back().italic != c.italic || seg.runs.back().color != c.color || seg.runs.back().font != c.font) {
      Run r;
      r.size = sz;
      r.bold = c.bold;
      r.italic = c.italic;
      r.color = c.color;
      r.font = c.font;
      seg.runs.push_back(r);
    }
    appendUtf8(&seg.runs.back().text, c.cp);
    seg.runs.back().cjk = seg.runs.back().cjk || isCjk(c.cp);
    seg.x1 = std::max(seg.x1, c.x1);
    lastX1 = c.x1;
    lastSpace = false;
    lastCp = c.cp;
  }
  flush();
}

// Groups characters into lines (by baseline), top to bottom.
std::vector<Line> buildLines(std::vector<Ch>& chars) {
  std::vector<Line> lines;
  if (chars.empty()) return lines;
  std::stable_sort(chars.begin(), chars.end(), [](const Ch& a, const Ch& b) { return a.base > b.base; });
  size_t start = 0;
  std::vector<Ch> cur;
  while (start < chars.size()) {
    size_t end = start + 1;
    float base = chars[start].base, size = chars[start].size;
    while (end < chars.size() && base - chars[end].base < 0.4f * std::max(1.f, std::min(size, chars[end].size))) {
      size = std::max(size, chars[end].size);
      ++end;
    }
    cur.assign(chars.begin() + start, chars.begin() + end);
    std::stable_sort(cur.begin(), cur.end(), [](const Ch& a, const Ch& b) { return a.x0 < b.x0; });
    Line L;
    L.top = -1e9f;
    L.bottom = 1e9f;
    double baseSum = 0;
    std::map<float, int> sizes;
    int counted = 0;
    for (const Ch& c : cur) {
      if (c.cp == ' ') continue;
      L.top = std::max(L.top, c.y1);
      L.bottom = std::min(L.bottom, c.y0);
      baseSum += c.base;
      sizes[roundHalf(c.size)]++;
      ++counted;
    }
    if (counted) {
      buildSegments(cur, &L);
      if (!L.segs.empty()) {
        L.base = static_cast<float>(baseSum / counted);
        int best = 0;
        for (const auto& s : sizes)
          if (s.second > best) best = s.second, L.size = s.first;
        L.x0 = L.segs.front().x0;
        L.x1 = L.segs.back().x1;
        lines.push_back(std::move(L));
      }
    }
    start = end;
  }
  return lines;
}

// Finds a vertical gutter between two text columns. Returns its x, or < 0.
float findGutter(const std::vector<Line>& lines, float pageW) {
  if (lines.size() < 8 || pageW < 100) return -1;
  const int bins = static_cast<int>(pageW) + 2;
  std::vector<int> diff(bins + 1, 0);
  for (const Line& L : lines)
    for (const Seg& s : L.segs) {
      int a = std::max(0, static_cast<int>(s.x0)), b = std::min(bins - 1, static_cast<int>(s.x1) + 1);
      if (a < b) diff[a]++, diff[b]--;
    }
  const int allow = static_cast<int>(lines.size() / 12);
  int cover = 0, runStart = -1, bestA = -1, bestLen = 0;
  for (int x = 0; x < bins; ++x) {
    cover += diff[x];
    const bool inMid = x > pageW * 0.25f && x < pageW * 0.75f;
    if (inMid && cover <= allow) {
      if (runStart < 0) runStart = x;
      if (x - runStart + 1 > bestLen) bestLen = x - runStart + 1, bestA = runStart;
    } else {
      runStart = -1;
    }
  }
  if (bestLen < 8) return -1;
  const float g = bestA + bestLen / 2.f;
  // Both sides must hold real text columns: several lines whose pieces fill most of the side.
  int left = 0, right = 0;
  std::vector<float> lw, rw;
  float minX = pageW, maxX = 0;
  for (const Line& L : lines) minX = std::min(minX, L.x0), maxX = std::max(maxX, L.x1);
  for (const Line& L : lines) {
    if (L.x1 < g) ++left, lw.push_back(L.x1 - L.x0);
    else if (L.x0 > g) ++right, rw.push_back(L.x1 - L.x0);
    else {
      float a = 0, b = 0;
      for (const Seg& s : L.segs) (s.x1 < g ? a : b) += s.x1 - s.x0;
      if (a > 0 && b > 0 && L.segs.size() >= 2) ++left, ++right, lw.push_back(a), rw.push_back(b);
    }
  }
  if (left < 4 || right < 4) return -1;
  auto median = [](std::vector<float>& v) {
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
  };
  if (median(lw) < 0.55f * (g - minX) || median(rw) < 0.55f * (maxX - g)) return -1;  // a table, not columns
  return g;
}

// Splits lines at the gutter into column pieces; lines that cross it span (col -1).
std::vector<Line> splitColumns(const std::vector<Line>& rows, float g) {
  std::vector<Line> out;
  for (const Line& L : rows) {
    bool crosses = false;
    for (const Seg& s : L.segs) crosses = crosses || (s.x0 < g && s.x1 > g);
    if (g < 0 || crosses) {
      out.push_back(L);
      out.back().col = g < 0 ? 0 : -1;
      continue;
    }
    Line a = L, b = L;
    a.segs.clear();
    b.segs.clear();
    for (const Seg& s : L.segs) (s.x1 <= g ? a : b).segs.push_back(s);
    for (Line* p : {&a, &b}) {
      if (p->segs.empty()) continue;
      p->col = p == &a ? 0 : 1;
      p->x0 = p->segs.front().x0;
      p->x1 = p->segs.back().x1;
      out.push_back(std::move(*p));
    }
  }
  return out;
}

struct Block {  // a line or a picture in reading order
  int section, colRank;
  float top;
  int line, pic;  // one of them >= 0
};

std::vector<Run> mergeRuns(const std::vector<Seg>& segs, const char* sep) {
  std::vector<Run> runs;
  for (size_t i = 0; i < segs.size(); ++i) {
    for (const Run& r : segs[i].runs) {
      if (!runs.empty() && runs.back().size == r.size && runs.back().bold == r.bold &&
          runs.back().italic == r.italic && runs.back().color == r.color && runs.back().font == r.font) {
        runs.back().text += r.text;
        runs.back().cjk = runs.back().cjk || r.cjk;
      } else {
        runs.push_back(r);
      }
    }
    if (i + 1 < segs.size() && !runs.empty()) runs.back().text += sep;
  }
  return runs;
}

bool lineBold(const Line& L) {
  for (const Seg& s : L.segs)
    for (const Run& r : s.runs)
      if (!r.bold) return false;
  return true;
}

// Builds paragraphs and tables from lines in reading order.
void buildItems(Page* pg, const std::vector<Line>& lines, const std::vector<Block>& order,
                const std::vector<std::pair<float, float>>& hRules, const std::vector<std::pair<float, float>>& vRules) {
  // Column extents (left/right edge of each column's text).
  float colL[3] = {1e9f, 1e9f, 1e9f}, colR[3] = {-1e9f, -1e9f, -1e9f};
  for (const Line& L : lines) {
    int c = L.col + 1;
    colL[c] = std::min(colL[c], L.x0);
    colR[c] = std::max(colR[c], L.x1);
  }
  for (int c = 0; c < 3; ++c)
    if (colL[c] > colR[c]) colL[c] = pg->left, colR[c] = pg->right;
  float prevBottom = pg->top;  // bottom of the previous item, for spacing
  float prevBase = 0, prevSize = 0;
  int prevCol = -2;
  size_t i = 0;
  while (i < order.size()) {
    const Block& b = order[i];
    if (b.pic >= 0) {
      Picture& p = pg->pics[b.pic];
      p.spaceBefore = std::max(0.f, std::min(144.f, prevBottom - p.top));
      pg->items.push_back({Item::I, b.pic});
      prevBottom = p.bottom;
      prevCol = -2;
      ++i;
      continue;
    }
    const Line& L = lines[b.line];
    const int c = L.col + 1;
    // ---- table: consecutive multi-piece lines of the same column with aligned pieces
    if (L.segs.size() >= 2) {
      size_t j = i;
      std::vector<float> xs;
      while (j < order.size() && order[j].pic < 0) {
        const Line& M = lines[order[j].line];
        if (M.segs.size() < 2 || M.col != L.col) break;
        if (j > i) {
          const Line& P = lines[order[j - 1].line];
          if (P.base - M.base > 3.5f * std::max(P.size, M.size)) break;
        }
        for (const Seg& s : M.segs) xs.push_back(s.x0);
        ++j;
      }
      std::sort(xs.begin(), xs.end());
      std::vector<float> anchors;
      const float tol = std::max(6.f, 0.8f * L.size);
      for (float x : xs)
        if (anchors.empty() || x - anchors.back() > tol) anchors.push_back(x);
      // Every piece must start near an anchor that several rows share.
      if (j - i >= 2 && anchors.size() >= 2 && anchors.size() <= 12) {
        Table t;
        t.colX = anchors;
        t.top = L.top;
        t.indent = std::max(0.f, anchors[0] - colL[c]);
        t.spaceBefore = std::max(0.f, prevBottom - L.top);
        for (size_t k = i; k < j; ++k) {
          const Line& M = lines[order[k].line];
          std::vector<std::vector<Seg>> cells(anchors.size());
          for (const Seg& s : M.segs) {
            size_t a = std::upper_bound(anchors.begin(), anchors.end(), s.x0 + tol / 2) - anchors.begin();
            cells[a ? a - 1 : 0].push_back(s);
          }
          std::vector<std::vector<Run>> row;
          for (auto& cell : cells) row.push_back(mergeRuns(cell, " "));
          t.rows.push_back(std::move(row));
          t.x1 = std::max(t.x1, M.x1);
          t.bottom = M.bottom;
        }
        int h = 0, v = 0;
        for (const auto& r : hRules) h += r.first <= t.top + 4 && r.first >= t.bottom - 4 && r.second > 0;
        for (const auto& r : vRules) v += r.first >= anchors[0] - 8 && r.first <= t.x1 + 8;
        t.borders = h >= 2 || v >= 2;
        pg->items.push_back({Item::T, static_cast<int>(pg->tables.size())});
        prevBottom = t.bottom;
        prevCol = -2;
        pg->tables.push_back(std::move(t));
        i = j;
        continue;
      }
    }
    // ---- paragraph: join with the previous one when the text simply wraps
    const float colW = colR[c] - colL[c];
    bool join = false;
    if (!pg->items.empty() && pg->items.back().kind == Item::P && prevCol == L.col) {
      const Para& P = pg->paras[pg->items.back().index];
      const float lead = prevBase - L.base;
      join = std::fabs(L.size - prevSize) < 0.15f * L.size && lead > 0.7f * L.size && lead < 1.8f * L.size &&
             P.align == 0 && std::fabs(L.x0 - P.x0) < 2.5f * L.size && P.x1 > colR[c] - 3.f * L.size &&
             lineBold(L) == (P.runs.size() == 1 && P.runs[0].bold) && L.segs.size() == 1;
    }
    std::vector<Run> runs = mergeRuns(L.segs, "\t");
    if (join) {
      Para& P = pg->paras[pg->items.back().index];
      const bool cjkJoin = !P.runs.empty() && P.runs.back().cjk && !runs.empty() && runs.front().cjk;
      if (!cjkJoin && !P.runs.empty()) P.runs.back().text += ' ';
      for (Run& r : runs) {
        Run& last = P.runs.back();
        if (last.size == r.size && last.bold == r.bold && last.italic == r.italic && last.color == r.color &&
            last.font == r.font)
          last.text += r.text, last.cjk = last.cjk || r.cjk;
        else
          P.runs.push_back(std::move(r));
      }
      P.x0 = std::min(P.x0, L.x0);
      P.bottom = L.bottom;
    } else {
      Para P;
      P.runs = std::move(runs);
      P.x0 = L.x0;
      P.x1 = L.x1;
      P.top = L.top;
      P.bottom = L.bottom;
      P.size = L.size;
      P.spaceBefore = std::max(0.f, std::min(72.f, prevBottom - L.top - 0.25f * L.size));
      P.indent = std::max(0.f, L.x0 - colL[c]);
      const float mid = (L.x0 + L.x1) / 2, cmid = (colL[c] + colR[c]) / 2;
      if (colW > 0 && L.x1 - L.x0 < 0.8f * colW && L.x0 - colL[c] > 2 * L.size &&
          std::fabs(mid - cmid) < 0.06f * colW)
        P.align = 1;
      else if (colW > 0 && std::fabs(L.x1 - colR[c]) < L.size && L.x0 - colL[c] > 0.35f * colW)
        P.align = 2;
      if (P.align) P.indent = 0;
      pg->items.push_back({Item::P, static_cast<int>(pg->paras.size())});
      pg->paras.push_back(std::move(P));
    }
    prevBottom = L.bottom;
    prevBase = L.base;
    prevSize = L.size;
    prevCol = L.col;
    ++i;
  }
}

// Pictures (top-level image objects) as PNG (sharp or transparent) or JPEG (photos).
void readPictures(FPDF_DOCUMENT doc, FPDF_PAGE page, Page* pg) {
  const int n = FPDFPage_CountObjects(page);
  for (int i = 0; i < n && pg->pics.size() < 200; ++i) {
    FPDF_PAGEOBJECT o = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(o) != FPDF_PAGEOBJ_IMAGE) continue;
    float l, b, r, t;
    if (!FPDFPageObj_GetBounds(o, &l, &b, &r, &t) || r - l < 4 || t - b < 4) continue;
    FPDF_BITMAP bmp = FPDFImageObj_GetRenderedBitmap(doc, page, o);
    if (!bmp) continue;
    const int w = FPDFBitmap_GetWidth(bmp), h = FPDFBitmap_GetHeight(bmp), stride = FPDFBitmap_GetStride(bmp);
    const int fmt = FPDFBitmap_GetFormat(bmp);
    const auto* src = static_cast<const uint8_t*>(FPDFBitmap_GetBuffer(bmp));
    if (w >= 4 && h >= 4 && src && w <= 12000 && h <= 12000) {
      std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
      bool alpha = false;
      for (int y = 0; y < h; ++y) {
        const uint8_t* s = src + static_cast<size_t>(y) * stride;
        uint8_t* d = &px[static_cast<size_t>(y) * w * 4];
        for (int x = 0; x < w; ++x, d += 4) {
          if (fmt == FPDFBitmap_Gray) {
            d[0] = d[1] = d[2] = s[x];
            d[3] = 255;
          } else {
            const int bpp = fmt == FPDFBitmap_BGR ? 3 : 4;
            const uint8_t* p = s + x * bpp;
            d[0] = p[2], d[1] = p[1], d[2] = p[0];
            d[3] = fmt == FPDFBitmap_BGRA ? p[3] : 255;
            alpha = alpha || d[3] != 255;
          }
        }
      }
      Picture pic;
      pic.w = w;
      pic.h = h;
      pic.x0 = l, pic.x1 = r, pic.top = t, pic.bottom = b;
      if (alpha) {
        pic.data = encodePng(px.data(), w, h, 4, w * 4);
      } else {
        // Opaque: PNG for line art (about as small as JPEG there), JPEG for photos.
        std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
        for (size_t k = 0, m = static_cast<size_t>(w) * h; k < m; ++k)
          rgb[k * 3] = px[k * 4], rgb[k * 3 + 1] = px[k * 4 + 1], rgb[k * 3 + 2] = px[k * 4 + 2];
        pic.data = encodePng(rgb.data(), w, h, 3, w * 3);
        std::string jpg = encodeJpeg(rgb.data(), w, h, 3, 88);
        if (!jpg.empty() && jpg.size() * 2 < pic.data.size()) pic.data = std::move(jpg), pic.png = false;
      }
      if (!pic.data.empty()) pg->pics.push_back(std::move(pic));
    }
    FPDFBitmap_Destroy(bmp);
  }
}

// Thin path objects: table rules. hRules: (y, width), vRules: (x, height).
void readRules(FPDF_PAGE page, std::vector<std::pair<float, float>>* h, std::vector<std::pair<float, float>>* v) {
  const int n = FPDFPage_CountObjects(page);
  for (int i = 0; i < n && h->size() + v->size() < 5000; ++i) {
    FPDF_PAGEOBJECT o = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(o) != FPDF_PAGEOBJ_PATH) continue;
    float l, b, r, t;
    if (!FPDFPageObj_GetBounds(o, &l, &b, &r, &t)) continue;
    if (t - b < 2.5f && r - l > 15) h->push_back({(t + b) / 2, r - l});
    else if (r - l < 2.5f && t - b > 15) v->push_back({(l + r) / 2, t - b});
    else if (r - l > 15 && t - b > 8) {  // a rectangle: its edges count as rules
      h->push_back({t, r - l});
      h->push_back({b, r - l});
      v->push_back({l, t - b});
      v->push_back({r, t - b});
    }
  }
}

void renderWithoutText(FPDF_PAGE page, float w, float h, int dpi, PageImage* out) {
  for (int i = FPDFPage_CountObjects(page) - 1; i >= 0; --i) {
    FPDF_PAGEOBJECT o = FPDFPage_GetObject(page, i);
    if (FPDFPageObj_GetType(o) == FPDF_PAGEOBJ_TEXT && FPDFPage_RemoveObject(page, o)) FPDFPageObj_Destroy(o);
  }
  const float scale = dpi / 72.f;
  const int pw = std::max(1, static_cast<int>(w * scale)), ph = std::max(1, static_cast<int>(h * scale));
  FPDF_BITMAP bmp = FPDFBitmap_Create(pw, ph, 0);
  if (!bmp) return;
  FPDFBitmap_FillRect(bmp, 0, 0, pw, ph, 0xFFFFFFFF);
  FPDF_RenderPageBitmap(bmp, page, 0, 0, pw, ph, 0, FPDF_ANNOT);
  const auto* src = static_cast<const uint8_t*>(FPDFBitmap_GetBuffer(bmp));
  const int stride = FPDFBitmap_GetStride(bmp);
  std::vector<uint8_t> rgb(static_cast<size_t>(pw) * ph * 3);
  for (int y = 0; y < ph; ++y)
    for (int x = 0; x < pw; ++x) {
      const uint8_t* p = src + static_cast<size_t>(y) * stride + x * 4;
      uint8_t* d = &rgb[(static_cast<size_t>(y) * pw + x) * 3];
      d[0] = p[2], d[1] = p[1], d[2] = p[0];
    }
  FPDFBitmap_Destroy(bmp);
  out->jpeg = encodeJpeg(rgb.data(), pw, ph, 3, 82);
  out->w = pw;
  out->h = ph;
}

}  // namespace

bool analyzePdf(const std::string& path, const Options& opt, Model* m, const EpHost* host, const Err& err) {
  std::string data;  // FPDF_LoadMemDocument64 reads from it until FPDF_CloseDocument
  if (!readFile(path, &data)) return err.set("cannot read " + path);
  FPDF_DOCUMENT doc = FPDF_LoadMemDocument64(data.data(), data.size(), nullptr);
  if (!doc) {
    const unsigned long e = FPDF_GetLastError();
    return err.set(e == FPDF_ERR_PASSWORD ? "the PDF is password protected: remove the password first"
                                          : "cannot open the PDF (damaged or not a PDF)");
  }
  FontCache fonts;
  fonts.names = &m->fonts;
  const int pages = FPDF_GetPageCount(doc);
  bool ok = true;
  for (int pi = 0; pi < pages && ok; ++pi) {
    if (!progress(host, pi, pages)) {
      ok = err.set("cancelled");
      break;
    }
    FPDF_PAGE page = FPDF_LoadPage(doc, pi);
    Page pg;
    if (!page) {
      m->pages.push_back(pg);
      continue;
    }
    pg.w = FPDF_GetPageWidthF(page);
    pg.h = FPDF_GetPageHeightF(page);
    if (FPDFPage_GetRotation(page) % 2) std::swap(pg.w, pg.h);  // text is in unrotated page space
    FPDF_TEXTPAGE tp = FPDFText_LoadPage(page);
    std::vector<Ch> chars = tp ? readChars(tp, &fonts) : std::vector<Ch>();
    if (tp) FPDFText_ClosePage(tp);
    pg.rows = buildLines(chars);
    pg.left = pg.w, pg.right = 0, pg.top = 0, pg.bottom = pg.h;
    for (const Line& L : pg.rows) {
      pg.left = std::min(pg.left, L.x0);
      pg.right = std::max(pg.right, L.x1);
      pg.top = std::max(pg.top, L.top);
      pg.bottom = std::min(pg.bottom, L.bottom);
    }
    if (opt.pictures) readPictures(doc, page, &pg);
    for (const Picture& p : pg.pics) {
      pg.left = std::min(pg.left, p.x0);
      pg.right = std::max(pg.right, p.x1);
      pg.top = std::max(pg.top, p.top);
    }
    if (pg.left >= pg.right) pg.left = 72, pg.right = pg.w - 72, pg.top = pg.h - 72, pg.bottom = 72;
    std::vector<std::pair<float, float>> hRules, vRules;
    readRules(page, &hRules, &vRules);
    // Reading order: sections between spanning lines, left column before right column.
    const float g = findGutter(pg.rows, pg.w);
    std::vector<Line> lines = splitColumns(pg.rows, g);
    std::vector<float> spanTops;
    for (const Line& L : lines)
      if (L.col < 0) spanTops.push_back(L.top);
    std::sort(spanTops.begin(), spanTops.end(), std::greater<float>());
    auto sectionOf = [&](float top) {  // spanning lines at or above `top`
      return static_cast<int>(std::upper_bound(spanTops.begin(), spanTops.end(), top, std::greater<float>()) -
                              spanTops.begin());
    };
    std::vector<Block> order;
    for (size_t k = 0; k < lines.size(); ++k)
      order.push_back({sectionOf(lines[k].top), lines[k].col, lines[k].top, static_cast<int>(k), -1});
    for (size_t k = 0; k < pg.pics.size(); ++k) {
      Picture& p = pg.pics[k];
      p.col = g < 0 ? 0 : (p.x1 <= g ? 0 : p.x0 >= g ? 1 : -1);
      order.push_back({sectionOf(p.top) + (p.col < 0 ? 1 : 0), p.col, p.top, -1, static_cast<int>(k)});
    }
    std::stable_sort(order.begin(), order.end(), [](const Block& a, const Block& b) {
      if (a.section != b.section) return a.section < b.section;
      if (a.colRank != b.colRank) return a.colRank < b.colRank;
      return a.top > b.top;
    });
    buildItems(&pg, lines, order, hRules, vRules);
    if (opt.background) {
      PageImage img;
      renderWithoutText(page, pg.w, pg.h, opt.backgroundDpi, &img);
      m->backgrounds.push_back(std::move(img));
    }
    FPDF_ClosePage(page);
    m->pages.push_back(std::move(pg));
  }
  FPDF_CloseDocument(doc);
  if (ok) progress(host, pages, pages);
  return ok;
}

}  // namespace office
