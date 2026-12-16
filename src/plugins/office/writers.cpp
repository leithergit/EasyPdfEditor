// Writers for the page model (office.h): DOCX, XLSX, PPTX (Office Open XML, smallest valid
// packages), RTF, HTML and plain text. XML is written directly as text; no XML library.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "office.h"

namespace office {
namespace {

std::string num(double v) {
  char b[32];
  std::snprintf(b, sizeof b, "%lld", static_cast<long long>(std::llround(v)));
  return b;
}
std::string twips(float pt) { return num(pt * 20.0); }
std::string emu(float pt) { return num(pt * 12700.0); }
std::string hex6(uint32_t c) {
  char b[8];
  std::snprintf(b, sizeof b, "%06X", c & 0xFFFFFF);
  return b;
}

const char* kXmlHead = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
const char* kRelNs = "http://schemas.openxmlformats.org/package/2006/relationships";
const char* kOfficeRel = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";

std::string rel(const std::string& id, const std::string& type, const std::string& target) {
  return "<Relationship Id=\"" + id + "\" Type=\"" + kOfficeRel + "/" + type + "\" Target=\"" + target + "\"/>";
}
std::string rels(const std::string& body) {
  return std::string(kXmlHead) + "<Relationships xmlns=\"" + kRelNs + "\">" + body + "</Relationships>";
}
std::string contentTypes(const std::string& overrides) {
  return std::string(kXmlHead) +
         "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
         "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
         "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
         "<Default Extension=\"png\" ContentType=\"image/png\"/>"
         "<Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>" +
         overrides + "</Types>";
}
std::string override_(const std::string& part, const std::string& type) {
  return "<Override PartName=\"" + part + "\" ContentType=\"application/vnd.openxmlformats-officedocument." +
         type + "\"/>";
}

// Body text size: the most common run size of the document (by characters).
float bodySize(const Model& m) {
  std::map<float, size_t> n;
  for (const Page& p : m.pages)
    for (const Para& q : p.paras)
      for (const Run& r : q.runs) n[r.size] += r.text.size();
  float best = 11;
  size_t most = 0;
  for (const auto& kv : n)
    if (kv.second > most) most = kv.second, best = kv.first;
  return best;
}

// The last column has no next anchor: its text width plus room for font differences.
float lastColumnWidth(const Table& t) { return std::max(20.f, (t.x1 - t.colX.back()) * 1.25f + 14); }

const std::string& fontName(const Model& m, int font, const std::string& fallback) {
  return font >= 0 && font < static_cast<int>(m.fonts.size()) ? m.fonts[font] : fallback;
}

// ================================================================ DOCX
struct DocxWriter {
  const Model& m;
  std::string body, relsXml;
  Zip zip;
  int images = 0;
  float contentW = 468;

  explicit DocxWriter(const Model& model) : m(model) {}

  std::string runXml(const Run& r) {
    static const std::string none;
    std::string x = "<w:r><w:rPr>";
    const std::string& f = fontName(m, r.font, none);
    if (!f.empty())
      x += "<w:rFonts w:ascii=\"" + xmlText(f) + "\" w:hAnsi=\"" + xmlText(f) + "\"" +
           (r.cjk ? " w:eastAsia=\"" + xmlText(f) + "\"" : std::string()) + "/>";
    if (r.bold) x += "<w:b/>";
    if (r.italic) x += "<w:i/>";
    if (r.color) x += "<w:color w:val=\"" + hex6(r.color) + "\"/>";
    const std::string hp = num(std::max(1.f, r.size) * 2);
    x += "<w:sz w:val=\"" + hp + "\"/><w:szCs w:val=\"" + hp + "\"/></w:rPr>";
    size_t start = 0;  // tabs between pieces of a line
    for (;;) {
      size_t t = r.text.find('\t', start);
      std::string part = r.text.substr(start, t == std::string::npos ? std::string::npos : t - start);
      if (!part.empty()) x += "<w:t xml:space=\"preserve\">" + xmlText(part) + "</w:t>";
      if (t == std::string::npos) break;
      x += "<w:tab/>";
      start = t + 1;
    }
    return x + "</w:r>";
  }

  std::string pPr(bool pageBreak, float before, float indent, int align) {
    std::string x = "<w:pPr>";
    if (pageBreak) x += "<w:pageBreakBefore/>";
    x += "<w:spacing w:before=\"" + twips(before) + "\" w:after=\"0\"/>";
    if (indent > 0.5f) x += "<w:ind w:left=\"" + twips(indent) + "\"/>";
    if (align == 1) x += "<w:jc w:val=\"center\"/>";
    if (align == 2) x += "<w:jc w:val=\"right\"/>";
    return x + "</w:pPr>";
  }

  void picture(const Picture& p, bool pageBreak, float indent) {
    const int id = ++images;
    const std::string name = "image" + std::to_string(id) + (p.png ? ".png" : ".jpeg");
    zip.add("word/media/" + name, p.data, false);
    relsXml += rel("rIdImg" + std::to_string(id), "image", "media/" + name);
    float w = p.x1 - p.x0, h = p.top - p.bottom;
    if (w > contentW) h *= contentW / w, w = contentW;
    const std::string cx = emu(w), cy = emu(h), sid = std::to_string(id);
    body += "<w:p>" + pPr(pageBreak, p.spaceBefore, indent, 0) +
            "<w:r><w:drawing><wp:inline distT=\"0\" distB=\"0\" distL=\"0\" distR=\"0\"><wp:extent cx=\"" + cx +
            "\" cy=\"" + cy + "\"/><wp:docPr id=\"" + sid + "\" name=\"Picture " + sid +
            "\"/><a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">"
            "<pic:pic><pic:nvPicPr><pic:cNvPr id=\"" + sid + "\" name=\"" + name +
            "\"/><pic:cNvPicPr/></pic:nvPicPr><pic:blipFill><a:blip r:embed=\"rIdImg" + sid +
            "\"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill><pic:spPr><a:xfrm><a:off x=\"0\" y=\"0\"/>"
            "<a:ext cx=\"" + cx + "\" cy=\"" + cy +
            "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></pic:spPr></pic:pic>"
            "</a:graphicData></a:graphic></wp:inline></w:drawing></w:r></w:p>";
  }

  void table(const Table& t, bool pageBreak) {
    if (pageBreak) body += "<w:p>" + pPr(true, 0, 0, 0) + "</w:p>";
    std::vector<float> widths;
    for (size_t c = 0; c < t.colX.size(); ++c)
      widths.push_back(std::max(20.f, c + 1 < t.colX.size() ? t.colX[c + 1] - t.colX[c] : lastColumnWidth(t)));
    body += "<w:tbl><w:tblPr><w:tblW w:w=\"0\" w:type=\"auto\"/><w:tblInd w:w=\"" + twips(t.indent) +
            "\" w:type=\"dxa\"/>";
    if (t.borders) {
      body += "<w:tblBorders>";
      for (const char* e : {"top", "left", "bottom", "right", "insideH", "insideV"})
        body += std::string("<w:") + e + " w:val=\"single\" w:sz=\"4\" w:space=\"0\" w:color=\"808080\"/>";
      body += "</w:tblBorders>";
    }
    body += "<w:tblLayout w:type=\"fixed\"/></w:tblPr><w:tblGrid>";
    for (float w : widths) body += "<w:gridCol w:w=\"" + twips(w) + "\"/>";
    body += "</w:tblGrid>";
    for (const auto& row : t.rows) {
      body += "<w:tr>";
      for (size_t c = 0; c < row.size(); ++c) {
        body += "<w:tc><w:tcPr><w:tcW w:w=\"" + twips(widths[c]) + "\" w:type=\"dxa\"/></w:tcPr><w:p>" +
                pPr(false, 0, 0, 0);
        for (const Run& r : row[c]) body += runXml(r);
        body += "</w:p></w:tc>";
      }
      body += "</w:tr>";
    }
    body += "</w:tbl>";
  }

  std::string write() {
    const Page* first = m.pages.empty() ? nullptr : &m.pages[0];
    const float pw = first ? first->w : 612, ph = first ? first->h : 792;
    const float ml = first ? std::max(18.f, std::min(first->left, pw / 3)) : 72;
    const float mr = first ? std::max(18.f, std::min(pw - first->right, pw / 3)) : 72;
    const float mt = first ? std::max(18.f, std::min(ph - first->top, ph / 3)) : 72;
    contentW = std::max(72.f, pw - ml - mr);
    bool lastWasTable = false;
    for (size_t pi = 0; pi < m.pages.size(); ++pi) {
      const Page& pg = m.pages[pi];
      bool brk = pi > 0;
      if (pg.items.empty() && brk) body += "<w:p>" + pPr(true, 0, 0, 0) + "</w:p>";
      for (const Item& it : pg.items) {
        lastWasTable = it.kind == Item::T;
        if (it.kind == Item::P) {
          const Para& p = pg.paras[it.index];
          body += "<w:p>" + pPr(brk, p.spaceBefore, p.indent, p.align);
          for (const Run& r : p.runs) body += runXml(r);
          body += "</w:p>";
        } else if (it.kind == Item::T) {
          table(pg.tables[it.index], brk);
        } else {
          const Picture& p = pg.pics[it.index];
          picture(p, brk, std::max(0.f, p.x0 - pg.left));
        }
        brk = false;
      }
    }
    if (lastWasTable || body.empty()) body += "<w:p/>";
    const std::string doc =
        std::string(kXmlHead) +
        "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
        "xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\" "
        "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" "
        "xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/picture\"><w:body>" +
        body + "<w:sectPr><w:pgSz w:w=\"" + twips(pw) + "\" w:h=\"" + twips(ph) + "\"" +
        (pw > ph ? " w:orient=\"landscape\"" : "") + "/><w:pgMar w:top=\"" + twips(mt) + "\" w:right=\"" +
        twips(mr) + "\" w:bottom=\"" + twips(std::max(18.f, mt * 0.75f)) + "\" w:left=\"" + twips(ml) +
        "\" w:header=\"0\" w:footer=\"0\" w:gutter=\"0\"/></w:sectPr></w:body></w:document>";
    const std::string bs = num(bodySize(m) * 2);
    const std::string styles =
        std::string(kXmlHead) +
        "<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:docDefaults>"
        "<w:rPrDefault><w:rPr><w:rFonts w:ascii=\"Arial\" w:hAnsi=\"Arial\" w:eastAsia=\"SimSun\" w:cs=\"Arial\"/>"
        "<w:sz w:val=\"" + bs + "\"/><w:szCs w:val=\"" + bs +
        "\"/><w:lang w:val=\"en-US\" w:eastAsia=\"zh-CN\"/></w:rPr></w:rPrDefault><w:pPrDefault><w:pPr>"
        "<w:spacing w:after=\"0\" w:line=\"240\" w:lineRule=\"auto\"/></w:pPr></w:pPrDefault></w:docDefaults>"
        "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\"><w:name w:val=\"Normal\"/></w:style>"
        "<w:style w:type=\"table\" w:default=\"1\" w:styleId=\"TableNormal\"><w:name w:val=\"Normal Table\"/>"
        "<w:tblPr><w:tblInd w:w=\"0\" w:type=\"dxa\"/><w:tblCellMar><w:top w:w=\"0\" w:type=\"dxa\"/>"
        "<w:left w:w=\"60\" w:type=\"dxa\"/><w:bottom w:w=\"0\" w:type=\"dxa\"/><w:right w:w=\"60\" "
        "w:type=\"dxa\"/></w:tblCellMar></w:tblPr></w:style></w:styles>";
    zip.add("[Content_Types].xml",
            contentTypes(override_("/word/document.xml", "wordprocessingml.document.main+xml") +
                         override_("/word/styles.xml", "wordprocessingml.styles+xml")));
    zip.add("_rels/.rels", rels(rel("rId1", "officeDocument", "word/document.xml")));
    zip.add("word/document.xml", doc);
    zip.add("word/styles.xml", styles);
    zip.add("word/_rels/document.xml.rels", rels(rel("rIdStyles", "styles", "styles.xml") + relsXml));
    return zip.finish();
  }
};

// ================================================================ XLSX
std::string cellRef(int col, int row) {
  std::string c;
  for (int n = col + 1; n > 0; n = (n - 1) / 26) c.insert(c.begin(), static_cast<char>('A' + (n - 1) % 26));
  return c + std::to_string(row + 1);
}

// "1,234.50" / "-7" / "3.5%" -> number text for <v>, else "".
std::string numberValue(const std::string& s) {
  std::string t;
  bool digit = false, dot = false, pct = false;
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (c >= '0' && c <= '9') t += c, digit = true;
    else if (c == '-' && t.empty()) t += c;
    else if (c == '.' && !dot) t += c, dot = true;
    else if (c == ',' && digit && !dot && s.size() - i > 3 && std::isdigit(uint8_t(s[i + 1])) &&
             std::isdigit(uint8_t(s[i + 2])) && std::isdigit(uint8_t(s[i + 3])))
      continue;
    else if (c == '%' && i + 1 == s.size() && digit) pct = true;
    else return {};
  }
  if (!digit || t == "-" || (t.size() > 1 && t[0] == '0' && t[1] != '.') || t.size() > 15) return {};
  if (pct) {
    char b[40];
    std::snprintf(b, sizeof b, "%.10g", std::atof(t.c_str()) / 100.0);
    return b;
  }
  return t;
}

std::string writeXlsxImpl(const Model& m) {
  Zip zip;
  std::string sheets, wbRels, overrides;
  for (size_t pi = 0; pi < m.pages.size(); ++pi) {
    const Page& pg = m.pages[pi];
    // Column anchors: left edges of the pieces, clustered over the whole page.
    std::vector<float> xs;
    for (const Line& L : pg.rows)
      for (const Seg& s : L.segs) xs.push_back(s.x0);
    std::sort(xs.begin(), xs.end());
    std::vector<float> anchors;
    for (float x : xs)
      if (anchors.empty() || x - anchors.back() > 6) anchors.push_back(x);
    std::string data, cols;
    std::vector<float> maxW(anchors.size(), 0);
    int row = 0;
    float prevBase = 0, prevSize = 0;
    for (const Line& L : pg.rows) {
      if (row > 0 && prevBase - L.base > 2.6f * std::max(prevSize, L.size)) ++row;  // keep big gaps
      std::map<int, std::vector<Seg>> cells;
      for (const Seg& s : L.segs) {
        int a = static_cast<int>(std::upper_bound(anchors.begin(), anchors.end(), s.x0 + 3) - anchors.begin()) - 1;
        cells[std::max(0, a)].push_back(s);
      }
      data += "<row r=\"" + std::to_string(row + 1) + "\">";
      for (auto& kv : cells) {
        std::string text;
        bool bold = true;
        float x1 = 0;
        for (const Seg& s : kv.second) {
          text += (text.empty() ? "" : " ") + s.text();
          for (const Run& r : s.runs) bold = bold && r.bold;
          x1 = s.x1;
        }
        maxW[kv.first] = std::max(maxW[kv.first], x1 - anchors[kv.first]);
        const std::string ref = cellRef(kv.first, row), st = bold ? " s=\"1\"" : "";
        const std::string n = numberValue(text);
        if (!n.empty())
          data += "<c r=\"" + ref + "\"" + st + "><v>" + n + "</v></c>";
        else
          data += "<c r=\"" + ref + "\"" + st + " t=\"inlineStr\"><is><t xml:space=\"preserve\">" + xmlText(text) +
                  "</t></is></c>";
      }
      data += "</row>";
      prevBase = L.base;
      prevSize = L.size;
      ++row;
    }
    for (size_t c = 0; c < anchors.size(); ++c) {
      float span = c + 1 < anchors.size() ? anchors[c + 1] - anchors[c] : maxW[c] + 6;
      float w = std::max(4.f, std::min(80.f, std::max(span, maxW[c]) / 5.5f));
      cols += "<col min=\"" + std::to_string(c + 1) + "\" max=\"" + std::to_string(c + 1) + "\" width=\"" +
              num(w) + "\" customWidth=\"1\"/>";
    }
    const std::string n = std::to_string(pi + 1);
    zip.add("xl/worksheets/sheet" + n + ".xml",
            std::string(kXmlHead) +
                "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">" +
                (cols.empty() ? "" : "<cols>" + cols + "</cols>") +
                (data.empty() ? "<sheetData/>" : "<sheetData>" + data + "</sheetData>") + "</worksheet>");
    sheets += "<sheet name=\"Page " + n + "\" sheetId=\"" + n + "\" r:id=\"rId" + n + "\"/>";
    wbRels += rel("rId" + n, "worksheet", "worksheets/sheet" + n + ".xml");
    overrides += override_("/xl/worksheets/sheet" + n + ".xml", "spreadsheetml.worksheet+xml");
  }
  if (m.pages.empty()) return {};
  zip.add("[Content_Types].xml", contentTypes(override_("/xl/workbook.xml", "spreadsheetml.sheet.main+xml") +
                                              override_("/xl/styles.xml", "spreadsheetml.styles+xml") + overrides));
  zip.add("_rels/.rels", rels(rel("rId1", "officeDocument", "xl/workbook.xml")));
  zip.add("xl/workbook.xml",
          std::string(kXmlHead) +
              "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
              "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets>" +
              sheets + "</sheets></workbook>");
  zip.add("xl/_rels/workbook.xml.rels", rels(wbRels + rel("rIdStyles", "styles", "styles.xml")));
  zip.add("xl/styles.xml",
          std::string(kXmlHead) +
              "<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
              "<fonts count=\"2\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font><font><b/><sz val=\"11\"/>"
              "<name val=\"Calibri\"/></font></fonts><fills count=\"2\"><fill><patternFill patternType=\"none\"/>"
              "</fill><fill><patternFill patternType=\"gray125\"/></fill></fills><borders count=\"1\"><border>"
              "<left/><right/><top/><bottom/><diagonal/></border></borders><cellStyleXfs count=\"1\"><xf "
              "numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs><cellXfs count=\"2\"><xf "
              "numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/><xf numFmtId=\"0\" fontId=\"1\" "
              "fillId=\"0\" borderId=\"0\" xfId=\"0\" applyFont=\"1\"/></cellXfs><cellStyles count=\"1\">"
              "<cellStyle name=\"Normal\" xfId=\"0\" builtinId=\"0\"/></cellStyles></styleSheet>");
  return zip.finish();
}

// ================================================================ PPTX
const char* kPNs =
    " xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\""
    " xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\""
    " xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\"";
const char* kEmptyTree =
    "<p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr><a:xfrm>"
    "<a:off x=\"0\" y=\"0\"/><a:ext cx=\"0\" cy=\"0\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"0\" cy=\"0\"/>"
    "</a:xfrm></p:grpSpPr>";

std::string theme() {
  std::string s = std::string(kXmlHead) +
                  "<a:theme xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" name=\"Office\">"
                  "<a:themeElements><a:clrScheme name=\"Office\"><a:dk1><a:sysClr val=\"windowText\" "
                  "lastClr=\"000000\"/></a:dk1><a:lt1><a:sysClr val=\"window\" lastClr=\"FFFFFF\"/></a:lt1>";
  const char* named[][2] = {{"dk2", "1F497D"},     {"lt2", "EEECE1"},     {"accent1", "4F81BD"},
                            {"accent2", "C0504D"}, {"accent3", "9BBB59"}, {"accent4", "8064A2"},
                            {"accent5", "4BACC6"}, {"accent6", "F79646"}, {"hlink", "0000FF"},
                            {"folHlink", "800080"}};
  for (auto& c : named)
    s += std::string("<a:") + c[0] + "><a:srgbClr val=\"" + c[1] + "\"/></a:" + c[0] + ">";
  s += "</a:clrScheme><a:fontScheme name=\"Office\"><a:majorFont><a:latin typeface=\"Calibri\"/><a:ea "
       "typeface=\"\"/><a:cs typeface=\"\"/></a:majorFont><a:minorFont><a:latin typeface=\"Calibri\"/><a:ea "
       "typeface=\"\"/><a:cs typeface=\"\"/></a:minorFont></a:fontScheme><a:fmtScheme name=\"Office\">";
  const std::string fill = "<a:solidFill><a:schemeClr val=\"phClr\"/></a:solidFill>";
  s += "<a:fillStyleLst>" + fill + fill + fill + "</a:fillStyleLst><a:lnStyleLst>";
  for (int i = 0; i < 3; ++i) s += "<a:ln w=\"9525\">" + fill + "</a:ln>";
  s += "</a:lnStyleLst><a:effectStyleLst>";
  for (int i = 0; i < 3; ++i) s += "<a:effectStyle><a:effectLst/></a:effectStyle>";
  s += "</a:effectStyleLst><a:bgFillStyleLst>" + fill + fill + fill +
       "</a:bgFillStyleLst></a:fmtScheme></a:themeElements></a:theme>";
  return s;
}

std::string writePptxImpl(const Model& m) {
  if (m.pages.empty()) return {};
  Zip zip;
  const float sw = std::max(72.f, std::min(4032.f, m.pages[0].w)), sh = std::max(72.f, std::min(4032.f, m.pages[0].h));
  std::string sldIds, presRels, overrides;
  for (size_t pi = 0; pi < m.pages.size(); ++pi) {
    const Page& pg = m.pages[pi];
    const float k = std::min(sw / std::max(1.f, pg.w), sh / std::max(1.f, pg.h));  // fit other page sizes
    const std::string n = std::to_string(pi + 1);
    std::string tree = kEmptyTree, srels = rel("rId1", "slideLayout", "../slideLayouts/slideLayout1.xml");
    int id = 2;
    if (pi < m.backgrounds.size() && !m.backgrounds[pi].jpeg.empty()) {
      zip.add("ppt/media/page" + n + ".jpeg", m.backgrounds[pi].jpeg, false);
      srels += rel("rId2", "image", "../media/page" + n + ".jpeg");
      tree += "<p:pic><p:nvPicPr><p:cNvPr id=\"" + std::to_string(id++) +
              "\" name=\"Page\"/><p:cNvPicPr><a:picLocks noChangeAspect=\"1\"/></p:cNvPicPr><p:nvPr/></p:nvPicPr>"
              "<p:blipFill><a:blip r:embed=\"rId2\"/><a:stretch><a:fillRect/></a:stretch></p:blipFill><p:spPr>"
              "<a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"" + emu(pg.w * k) + "\" cy=\"" + emu(pg.h * k) +
              "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom></p:spPr></p:pic>";
    }
    for (const Line& L : pg.rows) {
      for (const Seg& s : L.segs) {
        const float x = s.x0 * k, y = (pg.h - L.top) * k;
        const float w = (s.x1 - s.x0) * k * 1.06f + 2, h = std::max(1.f, (L.top - L.bottom) * k);
        tree += "<p:sp><p:nvSpPr><p:cNvPr id=\"" + std::to_string(id) + "\" name=\"Text " + std::to_string(id) +
                "\"/><p:cNvSpPr txBox=\"1\"/><p:nvPr/></p:nvSpPr><p:spPr><a:xfrm><a:off x=\"" + emu(x) +
                "\" y=\"" + emu(y) + "\"/><a:ext cx=\"" + emu(w) + "\" cy=\"" + emu(h) +
                "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom><a:noFill/></p:spPr><p:txBody>"
                "<a:bodyPr wrap=\"none\" lIns=\"0\" tIns=\"0\" rIns=\"0\" bIns=\"0\" rtlCol=\"0\" anchor=\"t\">"
                "<a:noAutofit/></a:bodyPr><a:lstStyle/><a:p>";
        ++id;
        for (const Run& r : s.runs) {
          const int sz = std::max(100, std::min(400000, static_cast<int>(std::lround(r.size * k * 100))));
          static const std::string none;
          const std::string& f = fontName(m, r.font, none);
          tree += "<a:r><a:rPr lang=\"en-US\" sz=\"" + std::to_string(sz) + "\" b=\"" + (r.bold ? "1" : "0") +
                  "\" i=\"" + (r.italic ? "1" : "0") + "\" dirty=\"0\"><a:solidFill><a:srgbClr val=\"" +
                  hex6(r.color) + "\"/></a:solidFill>" +
                  (f.empty() ? std::string()
                             : "<a:latin typeface=\"" + xmlText(f) + "\"/><a:ea typeface=\"" + xmlText(f) + "\"/>") +
                  "</a:rPr><a:t>" + xmlText(r.text) + "</a:t></a:r>";
        }
        tree += "</a:p></p:txBody></p:sp>";
      }
    }
    zip.add("ppt/slides/slide" + n + ".xml", std::string(kXmlHead) + "<p:sld" + kPNs + "><p:cSld><p:spTree>" + tree +
                                                 "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/>"
                                                 "</p:clrMapOvr></p:sld>");
    zip.add("ppt/slides/_rels/slide" + n + ".xml.rels", rels(srels));
    sldIds += "<p:sldId id=\"" + std::to_string(255 + pi + 1) + "\" r:id=\"rId" + std::to_string(pi + 3) + "\"/>";
    presRels += rel("rId" + std::to_string(pi + 3), "slide", "slides/slide" + n + ".xml");
    overrides += override_("/ppt/slides/slide" + n + ".xml", "presentationml.slide+xml");
  }
  zip.add("[Content_Types].xml",
          contentTypes(override_("/ppt/presentation.xml", "presentationml.presentation.main+xml") +
                       override_("/ppt/slideMasters/slideMaster1.xml", "presentationml.slideMaster+xml") +
                       override_("/ppt/slideLayouts/slideLayout1.xml", "presentationml.slideLayout+xml") +
                       override_("/ppt/theme/theme1.xml", "theme+xml") + overrides));
  zip.add("_rels/.rels", rels(rel("rId1", "officeDocument", "ppt/presentation.xml")));
  zip.add("ppt/presentation.xml",
          std::string(kXmlHead) + "<p:presentation" + kPNs +
              "><p:sldMasterIdLst><p:sldMasterId id=\"2147483648\" r:id=\"rId1\"/></p:sldMasterIdLst><p:sldIdLst>" +
              sldIds + "</p:sldIdLst><p:sldSz cx=\"" + emu(sw) + "\" cy=\"" + emu(sh) +
              "\"/><p:notesSz cx=\"6858000\" cy=\"9144000\"/></p:presentation>");
  zip.add("ppt/_rels/presentation.xml.rels", rels(rel("rId1", "slideMaster", "slideMasters/slideMaster1.xml") +
                                                  rel("rId2", "theme", "theme/theme1.xml") + presRels));
  zip.add("ppt/slideMasters/slideMaster1.xml",
          std::string(kXmlHead) + "<p:sldMaster" + kPNs + "><p:cSld><p:spTree>" + kEmptyTree +
              "</p:spTree></p:cSld><p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" accent1=\"accent1\" "
              "accent2=\"accent2\" accent3=\"accent3\" accent4=\"accent4\" accent5=\"accent5\" accent6=\"accent6\" "
              "hlink=\"hlink\" folHlink=\"folHlink\"/><p:sldLayoutIdLst><p:sldLayoutId id=\"2147483649\" "
              "r:id=\"rId1\"/></p:sldLayoutIdLst></p:sldMaster>");
  zip.add("ppt/slideMasters/_rels/slideMaster1.xml.rels",
          rels(rel("rId1", "slideLayout", "../slideLayouts/slideLayout1.xml") +
               rel("rId2", "theme", "../theme/theme1.xml")));
  zip.add("ppt/slideLayouts/slideLayout1.xml",
          std::string(kXmlHead) + "<p:sldLayout" + kPNs +
              " type=\"blank\" preserve=\"1\"><p:cSld name=\"Blank\"><p:spTree>" + kEmptyTree +
              "</p:spTree></p:cSld><p:clrMapOvr><a:masterClrMapping/></p:clrMapOvr></p:sldLayout>");
  zip.add("ppt/slideLayouts/_rels/slideLayout1.xml.rels",
          rels(rel("rId1", "slideMaster", "../slideMasters/slideMaster1.xml")));
  zip.add("ppt/theme/theme1.xml", theme());
  return zip.finish();
}

// ================================================================ RTF
struct RtfWriter {
  const Model& m;
  std::map<uint32_t, int> colors;  // 0xRRGGBB -> colour table index (1-based)
  std::string colorTbl;
  explicit RtfWriter(const Model& model) : m(model) {}

  int color(uint32_t c) {
    auto it = colors.find(c);
    if (it != colors.end()) return it->second;
    int id = static_cast<int>(colors.size()) + 1;
    colors[c] = id;
    colorTbl += "\\red" + std::to_string((c >> 16) & 255) + "\\green" + std::to_string((c >> 8) & 255) + "\\blue" +
                std::to_string(c & 255) + ";";
    return id;
  }
  static std::string text(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size();) {
      unsigned char c = static_cast<unsigned char>(s[i]);
      uint32_t cp = c;
      int len = 1;
      if (c >= 0xF0) cp = c & 7, len = 4;
      else if (c >= 0xE0) cp = c & 15, len = 3;
      else if (c >= 0xC0) cp = c & 31, len = 2;
      for (int k = 1; k < len && i + k < s.size(); ++k) cp = (cp << 6) | (s[i + k] & 0x3F);
      i += len;
      if (cp == '\\' || cp == '{' || cp == '}') o += '\\', o += static_cast<char>(cp);
      else if (cp == '\t') o += "\\tab ";
      else if (cp < 0x80) o += static_cast<char>(cp);
      else if (cp < 0x10000) o += "\\u" + std::to_string(static_cast<int16_t>(cp)) + "?";
      else {
        cp -= 0x10000;
        o += "\\u" + std::to_string(static_cast<int16_t>(0xD800 + (cp >> 10))) + "?";
        o += "\\u" + std::to_string(static_cast<int16_t>(0xDC00 + (cp & 0x3FF))) + "?";
      }
    }
    return o;
  }
  std::string runs(const std::vector<Run>& rs) {
    std::string o;
    for (const Run& r : rs) {
      o += "{\\f" + std::to_string(r.font + 1) + "\\fs" + num(r.size * 2);
      if (r.bold) o += "\\b";
      if (r.italic) o += "\\i";
      if (r.color) o += "\\cf" + std::to_string(color(r.color));
      o += " " + text(r.text) + "}";
    }
    return o;
  }
  std::string write() {
    std::string body;
    const Page* first = m.pages.empty() ? nullptr : &m.pages[0];
    const float pw = first ? first->w : 612, ph = first ? first->h : 792;
    const float ml = first ? std::max(18.f, std::min(first->left, pw / 3)) : 72;
    for (size_t pi = 0; pi < m.pages.size(); ++pi) {
      const Page& pg = m.pages[pi];
      if (pi > 0) body += "\\page\n";
      for (const Item& it : pg.items) {
        if (it.kind == Item::P) {
          const Para& p = pg.paras[it.index];
          body += "\\pard\\plain\\sb" + twips(p.spaceBefore) + "\\li" + twips(p.indent) +
                  (p.align == 1 ? "\\qc" : p.align == 2 ? "\\qr" : "") + runs(p.runs) + "\\par\n";
        } else if (it.kind == Item::T) {
          const Table& t = pg.tables[it.index];
          for (const auto& row : t.rows) {
            body += "\\trowd\\trgaph60\\trleft" + twips(t.indent);
            for (size_t c = 0; c < t.colX.size(); ++c) {
              if (t.borders) body += "\\clbrdrt\\brdrs\\clbrdrl\\brdrs\\clbrdrb\\brdrs\\clbrdrr\\brdrs";
              const float right = c + 1 < t.colX.size() ? t.colX[c + 1] : t.colX[c] + lastColumnWidth(t);
              body += "\\cellx" + twips(t.indent + right - t.colX[0]);
            }
            body += "\n";
            for (const auto& cell : row) body += "\\pard\\intbl " + runs(cell) + "\\cell ";
            body += "\\row\n";
          }
          body += "\\pard\n";
        } else {
          const Picture& p = pg.pics[it.index];
          std::string hex;
          hex.reserve(p.data.size() * 2);
          static const char* d = "0123456789abcdef";
          for (size_t i = 0; i < p.data.size(); ++i) {
            hex += d[uint8_t(p.data[i]) >> 4];
            hex += d[uint8_t(p.data[i]) & 15];
            if (i % 64 == 63) hex += '\n';
          }
          body += "\\pard\\sb" + twips(p.spaceBefore) + "\\li" + twips(std::max(0.f, p.x0 - pg.left)) + "{\\pict" + (p.png ? "\\pngblip" : "\\jpegblip") +
                  "\\picw" + std::to_string(p.w) + "\\pich" + std::to_string(p.h) + "\\picwgoal" +
                  twips(p.x1 - p.x0) + "\\pichgoal" + twips(p.top - p.bottom) + "\n" + hex + "}\\par\n";
        }
      }
    }
    std::string fonts = "{\\fonttbl{\\f0\\fnil Arial;}";
    for (size_t i = 0; i < m.fonts.size(); ++i) fonts += "{\\f" + std::to_string(i + 1) + "\\fnil " + text(m.fonts[i]) + ";}";
    fonts += "}";
    return "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1" + fonts + "{\\colortbl;" + colorTbl + "}\\paperw" + twips(pw) +
           "\\paperh" + twips(ph) + "\\margl" + twips(ml) + "\\margr" + twips(ml) + "\\margt" + twips(54) +
           "\\margb" + twips(54) + "\n" + body + "}";
  }
};

// ================================================================ HTML / TXT
std::string htmlRuns(const Model& m, const std::vector<Run>& rs, float body) {
  std::string o;
  for (const Run& r : rs) {
    std::string style;
    if (std::fabs(r.size - body) > 0.4f) style += "font-size:" + num(r.size) + "pt;";
    if (r.color) style += "color:#" + hex6(r.color) + ";";
    if (r.font >= 0 && r.font < static_cast<int>(m.fonts.size())) style += "font-family:'" + xmlText(m.fonts[r.font]) + "';";
    std::string t = xmlText(r.text);
    for (size_t p; (p = t.find('\t')) != std::string::npos;) t.replace(p, 1, " &emsp; ");
    if (r.bold) t = "<b>" + t + "</b>";
    if (r.italic) t = "<i>" + t + "</i>";
    o += style.empty() ? t : "<span style=\"" + style + "\">" + t + "</span>";
  }
  return o;
}

std::string plain(const std::vector<Run>& rs) {
  std::string o;
  for (const Run& r : rs) o += r.text;
  return o;
}

}  // namespace

std::string writeDocx(const Model& m) { return DocxWriter(m).write(); }
std::string writeXlsx(const Model& m) {
  if (m.pages.empty()) {
    Model one;
    one.pages.emplace_back();
    return writeXlsxImpl(one);
  }
  return writeXlsxImpl(m);
}
std::string writePptx(const Model& m) {
  if (m.pages.empty()) {
    Model one;
    one.pages.emplace_back();
    one.pages[0].w = 612, one.pages[0].h = 792;
    return writePptxImpl(one);
  }
  return writePptxImpl(m);
}
std::string writeRtf(const Model& m) { return RtfWriter(m).write(); }

std::string writeHtml(const Model& m, const std::string& title) {
  const float body = bodySize(m);
  std::string o = "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>" + xmlText(title) +
                  "</title>\n<style>body{font-family:Arial,'Microsoft YaHei','PingFang SC',sans-serif;font-size:" +
                  num(body) +
                  "pt;background:#eee}section{background:#fff;margin:16px auto;padding:48px;box-sizing:border-box}"
                  "p{margin:0}table{border-collapse:collapse}td{padding:1px 6px;vertical-align:top}"
                  "table.b td{border:1px solid #888}</style></head><body>\n";
  for (const Page& pg : m.pages) {
    o += "<section style=\"width:" + num(pg.w * 96 / 72) + "px\">\n";
    for (const Item& it : pg.items) {
      if (it.kind == Item::P) {
        const Para& p = pg.paras[it.index];
        std::string style;
        if (p.spaceBefore > 0.5f) style += "margin-top:" + num(p.spaceBefore) + "pt;";
        if (p.indent > 0.5f) style += "margin-left:" + num(p.indent) + "pt;";
        if (p.align) style += p.align == 1 ? "text-align:center;" : "text-align:right;";
        o += "<p" + (style.empty() ? std::string() : " style=\"" + style + "\"") + ">" + htmlRuns(m, p.runs, body) + "</p>\n";
      } else if (it.kind == Item::T) {
        const Table& t = pg.tables[it.index];
        o += std::string("<table") + (t.borders ? " class=\"b\"" : "") + " style=\"margin-left:" + num(t.indent) + "pt\">\n";
        for (const auto& row : t.rows) {
          o += "<tr>";
          for (const auto& cell : row) o += "<td>" + htmlRuns(m, cell, body) + "</td>";
          o += "</tr>\n";
        }
        o += "</table>\n";
      } else {
        const Picture& p = pg.pics[it.index];
        o += "<p style=\"margin-left:" + num(std::max(0.f, p.x0 - pg.left)) + "pt;margin-top:" + num(p.spaceBefore) + "pt\"><img alt=\"\" width=\"" +
             num((p.x1 - p.x0) * 96 / 72) + "\" src=\"data:image/" + (p.png ? "png" : "jpeg") + ";base64," +
             base64(p.data) + "\"></p>\n";
      }
    }
    o += "</section>\n";
  }
  return o + "</body></html>\n";
}

std::string writeTxt(const Model& m) {
  std::string o;
  for (size_t pi = 0; pi < m.pages.size(); ++pi) {
    const Page& pg = m.pages[pi];
    if (pi) o += "\n";
    for (const Item& it : pg.items) {
      if (it.kind == Item::P) {
        o += plain(pg.paras[it.index].runs) + "\n";
      } else if (it.kind == Item::T) {
        for (const auto& row : pg.tables[it.index].rows) {
          for (size_t c = 0; c < row.size(); ++c) o += (c ? "\t" : "") + plain(row[c]);
          o += "\n";
        }
      }
    }
  }
  return o;
}

}  // namespace office
