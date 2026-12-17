// XFA forms without an XFA engine: info, form data (datasets) export/import, AcroForm <-> data
// sync for static forms, removing XFA, and the optional "xfa" plugin (see easypdf/xfa.h).
#include "easypdf/xfa.h"

#include <fpdf_formfill.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#include "easypdf/plugins.h"
#include "fileio.h"
#include "internal.h"

#ifdef EASYPDF_WITH_QPDF
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFFormFieldObjectHelper.hh>
#include <qpdf/QPDFWriter.hh>
#endif

namespace easypdf {

// ================================================================ tiny XML tree
// Enough XML for XFA packets: elements, text, and everything else kept verbatim (comments,
// processing instructions, CDATA). Built and written without recursion (DEV_RULES: trees
// that come from a file are walked with an explicit stack and a depth limit).
namespace {

const size_t kMaxDepth = 4000;

struct XNode {
  enum Type { Elem, Text, CData, Raw } type = Raw;
  std::string name;  // element qname
  std::string raw;   // element: start-tag content (name + attributes); text: escaped text; other: verbatim
  bool empty = false;  // <x/>
  int parent = -1;
  std::vector<int> kids;
  size_t begin = 0, end = 0;  // source range of the whole node
};

struct XDoc {
  std::vector<XNode> n;  // n[0] = document (virtual root)
  int add(XNode x) {
    n.push_back(std::move(x));
    return static_cast<int>(n.size()) - 1;
  }
};

std::string localName(const std::string& q) {
  size_t c = q.find(':');
  return c == std::string::npos ? q : q.substr(c + 1);
}

bool parseXml(const std::string& s, XDoc* d, std::string* error) {
  d->n.assign(1, XNode{});
  d->n[0].type = XNode::Elem;
  std::vector<int> stack{0};
  size_t i = 0;
  auto bad = [&](const char* why) {
    if (error) *error = std::string("XML: ") + why + " at byte " + std::to_string(i);
    return false;
  };
  while (i < s.size()) {
    if (s[i] != '<') {
      size_t e = s.find('<', i);
      if (e == std::string::npos) e = s.size();
      XNode t;
      t.type = XNode::Text;
      t.raw = s.substr(i, e - i);
      t.begin = i;
      t.end = e;
      t.parent = stack.back();
      int id = d->add(std::move(t));
      d->n[stack.back()].kids.push_back(id);
      i = e;
      continue;
    }
    auto verbatim = [&](const char* close, XNode::Type type) {
      size_t e = s.find(close, i);
      if (e == std::string::npos) return false;
      e += std::strlen(close);
      XNode r;
      r.type = type;
      r.raw = s.substr(i, e - i);
      r.begin = i;
      r.end = e;
      r.parent = stack.back();
      int id = d->add(std::move(r));
      d->n[stack.back()].kids.push_back(id);
      i = e;
      return true;
    };
    if (s.compare(i, 4, "<!--") == 0) {
      if (!verbatim("-->", XNode::Raw)) return bad("unterminated comment");
    } else if (s.compare(i, 9, "<![CDATA[") == 0) {
      if (!verbatim("]]>", XNode::CData)) return bad("unterminated CDATA");
    } else if (s.compare(i, 2, "<?") == 0) {
      if (!verbatim("?>", XNode::Raw)) return bad("unterminated processing instruction");
    } else if (s.compare(i, 2, "<!") == 0) {
      if (!verbatim(">", XNode::Raw)) return bad("unterminated declaration");
    } else if (s.compare(i, 2, "</") == 0) {
      size_t e = s.find('>', i);
      if (e == std::string::npos) return bad("unterminated end tag");
      std::string name = s.substr(i + 2, e - i - 2);
      while (!name.empty() && (name.back() == ' ' || name.back() == '\t' || name.back() == '\n' || name.back() == '\r'))
        name.pop_back();
      if (stack.size() < 2 || d->n[stack.back()].name != name) return bad("mismatched end tag");
      d->n[stack.back()].end = e + 1;
      stack.pop_back();
      i = e + 1;
    } else {
      size_t e = i + 1;
      char quote = 0;
      for (; e < s.size(); ++e) {
        if (quote) {
          if (s[e] == quote) quote = 0;
        } else if (s[e] == '"' || s[e] == '\'') {
          quote = s[e];
        } else if (s[e] == '>') {
          break;
        }
      }
      if (e >= s.size()) return bad("unterminated start tag");
      XNode el;
      el.type = XNode::Elem;
      el.raw = s.substr(i + 1, e - i - 1);
      if (!el.raw.empty() && el.raw.back() == '/') {
        el.empty = true;
        el.raw.pop_back();
      }
      size_t ne = el.raw.find_first_of(" \t\r\n");
      el.name = el.raw.substr(0, ne);
      if (el.name.empty()) return bad("empty element name");
      el.begin = i;
      el.end = e + 1;
      el.parent = stack.back();
      bool empty = el.empty;
      int id = d->add(std::move(el));
      d->n[stack.back()].kids.push_back(id);
      if (!empty) {
        if (stack.size() > kMaxDepth) return bad("nesting too deep");
        stack.push_back(id);
      }
      i = e + 1;
    }
  }
  if (stack.size() != 1) return bad("unclosed element");
  return true;
}

// Writes node `root` (0 = the whole document) back to text.
std::string writeXml(const XDoc& d, int root) {
  std::string out;
  std::vector<std::pair<int, size_t>> st{{root, 0}};
  while (!st.empty()) {
    auto& top = st.back();
    const XNode& x = d.n[top.first];
    if (top.second == 0 && top.first != 0) {
      if (x.type != XNode::Elem) {
        out += x.raw;
        st.pop_back();
        continue;
      }
      out += "<" + x.raw + (x.empty && x.kids.empty() ? "/>" : ">");
      if (x.empty && x.kids.empty()) {
        st.pop_back();
        continue;
      }
    }
    if (top.second < x.kids.size()) {
      int kid = x.kids[top.second++];
      st.push_back({kid, 0});
      continue;
    }
    if (top.first != 0) out += "</" + x.name + ">";
    st.pop_back();
  }
  return out;
}

// First element child of `node` with local name `name` (any prefix), the `index`-th one.
int childElem(const XDoc& d, int node, const std::string& name, int index = 0) {
  for (int k : d.n[node].kids)
    if (d.n[k].type == XNode::Elem && localName(d.n[k].name) == name && index-- == 0) return k;
  return -1;
}
int firstElem(const XDoc& d, int node) {
  for (int k : d.n[node].kids)
    if (d.n[k].type == XNode::Elem) return k;
  return -1;
}

// Value of a leaf element (text + CDATA); `isLeaf` false when it has element children.
std::string elemText(const XDoc& d, int node, bool* isLeaf = nullptr) {
  std::string v;
  bool leaf = true;
  for (int k : d.n[node].kids) {
    const XNode& x = d.n[k];
    if (x.type == XNode::Text) v += xmlUnescape(x.raw);
    else if (x.type == XNode::CData) v += x.raw.substr(9, x.raw.size() - 12);
    else if (x.type == XNode::Elem) leaf = false;
  }
  if (isLeaf) *isLeaf = leaf;
  return leaf ? v : std::string();
}

void setElemText(XDoc& d, int node, const std::string& value) {
  XNode t;
  t.type = XNode::Text;
  t.raw = xmlEscape(value);
  t.parent = node;
  int id = d.add(std::move(t));
  d.n[node].kids.assign(1, id);
  d.n[node].empty = false;
}

int appendElem(XDoc& d, int parent, const std::string& name) {
  XNode el;
  el.type = XNode::Elem;
  el.name = el.raw = name;
  el.empty = true;
  el.parent = parent;
  int id = d.add(std::move(el));
  d.n[parent].kids.push_back(id);
  d.n[parent].empty = false;
  return id;
}

// "Name#2" -> ("Name", 2)
void splitSeg(const std::string& seg, std::string* name, int* index) {
  size_t h = seg.rfind('#');
  *name = seg.substr(0, h);
  *index = h == std::string::npos ? 0 : std::atoi(seg.c_str() + h + 1);
}

// Node at `path` under the data element, or -1; with `create`, missing nodes are added.
int dataNode(XDoc& d, int data, const std::vector<std::string>& path, bool create) {
  int cur = data;
  for (const std::string& seg : path) {
    std::string name;
    int idx;
    splitSeg(seg, &name, &idx);
    int k = childElem(d, cur, name, idx);
    if (k < 0) {
      if (!create || idx > 1000) return -1;
      int have = 0;
      for (int c : d.n[cur].kids) have += d.n[c].type == XNode::Elem && localName(d.n[c].name) == name;
      for (; have <= idx; ++have) k = appendElem(d, cur, name);
    }
    cur = k;
  }
  return cur;
}

const char* kDatasetsNs = "http://www.xfa.org/schema/xfa-data/1.0/";

// Turns user XML into a datasets packet: a datasets element is kept, a data element or any
// other root is wrapped. Returns "" (error set) when the XML does not parse.
std::string normaliseDatasets(const std::string& xml, std::string* error) {
  XDoc d;
  if (!parseXml(xml, &d, error)) return {};
  int root = firstElem(d, 0);
  if (root < 0) {
    if (error) *error = "the data file has no XML element";
    return {};
  }
  const std::string ln = localName(d.n[root].name);
  std::string body = writeXml(d, root);
  if (ln == "datasets") return body;
  std::string open = std::string("<xfa:datasets xmlns:xfa=\"") + kDatasetsNs + "\">";
  if (ln == "data") return open + body + "</xfa:datasets>";
  return open + "<xfa:data>" + body + "</xfa:data></xfa:datasets>";
}

std::string emptyDatasets() {
  return std::string("<xfa:datasets xmlns:xfa=\"") + kDatasetsNs + "\"><xfa:data></xfa:data></xfa:datasets>";
}

// Parses a datasets packet and returns its <xfa:data> element (created when missing), or -1.
int datasetsData(XDoc& d, const std::string& xml, std::string* error) {
  if (!parseXml(xml, &d, error)) return -1;
  int ds = firstElem(d, 0);
  if (ds < 0 || localName(d.n[ds].name) != "datasets") {
    if (error) *error = "the datasets packet has no datasets element";
    return -1;
  }
  int data = childElem(d, ds, "data");
  if (data < 0) {
    std::string prefix = d.n[ds].name.substr(0, d.n[ds].name.size() - 8);  // "xfa:"
    data = appendElem(d, ds, prefix + "data");
  }
  return data;
}

}  // namespace

std::vector<std::string> xfaDataPath(const std::string& fieldName) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= fieldName.size()) {
    size_t dot = fieldName.find('.', start);
    if (dot == std::string::npos) dot = fieldName.size();
    std::string seg = fieldName.substr(start, dot - start);
    start = dot + 1;
    if (seg.empty() || seg[0] == '#') continue;  // unnamed subform: no data group
    int idx = 0;
    size_t br = seg.find('[');
    if (br != std::string::npos && seg.back() == ']') {
      idx = std::atoi(seg.c_str() + br + 1);
      seg.erase(br);
    }
    out.push_back(seg + "#" + std::to_string(idx));
  }
  return out;
}

XfaKind xfaKind(Document& doc) {
  switch (FPDF_GetFormType(doc.handle())) {
    case FORMTYPE_XFA_FULL: return XfaKind::Dynamic;
    case FORMTYPE_XFA_FOREGROUND: return XfaKind::Static;
    default: return XfaKind::None;
  }
}

// ================================================================ qpdf part
#ifdef EASYPDF_WITH_QPDF
namespace {
using QOH = QPDFObjectHandle;

bool guardedQ(std::string* error, const std::function<bool()>& f) {
  try {
    return f();
  } catch (std::exception& e) {
    if (error) *error = std::string("qpdf: ") + e.what();
    return false;
  }
}

void openQ(QPDF& q, const Bytes& in, const std::string& pw) {
  q.setSuppressWarnings(true);
  q.processMemoryFile("document", reinterpret_cast<const char*>(in.data()), in.size(),
                      pw.empty() ? nullptr : pw.c_str());
}

void writeQ(QPDF& q, Bytes* out) {
  QPDFWriter w(q);
  w.setOutputMemory();
  w.write();
  auto buf = w.getBufferSharedPointer();
  out->assign(buf->getBuffer(), buf->getBuffer() + buf->getSize());
}

QOH xfaObject(QPDF& q) {
  QOH acro = q.getRoot().getKey("/AcroForm");
  return acro.isDictionary() ? acro.getKey("/XFA") : QOH::newNull();
}

// The XDP of a single-stream XFA: top-level packet elements of <xdp:xdp>.
struct XdpPackets {
  XDoc doc;
  int root = -1;
};
bool parseXdp(const std::string& xdp, XdpPackets* p, std::string* error) {
  if (!parseXml(xdp, &p->doc, error)) return false;
  p->root = firstElem(p->doc, 0);
  if (p->root < 0) {
    if (error) *error = "empty XFA stream";
    return false;
  }
  return true;
}

// Reads the datasets packet; *found false when the form has none.
bool readDatasets(QPDF& q, std::string* xml, bool* found, std::string* error) {
  *found = false;
  QOH xfa = xfaObject(q);
  if (xfa.isArray()) {
    for (int i = 0; i + 1 < xfa.getArrayNItems(); i += 2) {
      QOH name = xfa.getArrayItem(i), st = xfa.getArrayItem(i + 1);
      if (name.isString() && name.getUTF8Value() == "datasets" && st.isStream()) {
        auto buf = st.getStreamData(qpdf_dl_generalized);
        xml->assign(reinterpret_cast<const char*>(buf->getBuffer()), buf->getSize());
        *found = true;
        return true;
      }
    }
    return true;
  }
  if (xfa.isStream()) {
    auto buf = xfa.getStreamData(qpdf_dl_generalized);
    std::string xdp(reinterpret_cast<const char*>(buf->getBuffer()), buf->getSize());
    XdpPackets p;
    if (!parseXdp(xdp, &p, error)) return false;
    int ds = childElem(p.doc, p.root, "datasets");
    if (ds >= 0) {
      *xml = xdp.substr(p.doc.n[ds].begin, p.doc.n[ds].end - p.doc.n[ds].begin);
      *found = true;
    }
    return true;
  }
  if (error) *error = "this document has no XFA form";
  return false;
}

bool writeDatasets(QPDF& q, const std::string& xml, std::string* error) {
  QOH xfa = xfaObject(q);
  if (xfa.isArray()) {
    int insertAt = -1;
    for (int i = 0; i + 1 < xfa.getArrayNItems(); i += 2) {
      QOH name = xfa.getArrayItem(i), st = xfa.getArrayItem(i + 1);
      if (!name.isString()) continue;
      const std::string n = name.getUTF8Value();
      if (n == "datasets" && st.isStream()) {
        st.replaceStreamData(xml, QOH::newNull(), QOH::newNull());
        return true;
      }
      if (n == "template") insertAt = i + 2;
      if (n == "postamble" && insertAt < 0) insertAt = i;
    }
    if (insertAt < 0) insertAt = xfa.getArrayNItems();
    xfa.insertItem(insertAt + 1, QOH::newStream(&q, xml));
    xfa.insertItem(insertAt, QOH::newString("datasets"));
    return true;
  }
  if (xfa.isStream()) {
    auto buf = xfa.getStreamData(qpdf_dl_generalized);
    std::string xdp(reinterpret_cast<const char*>(buf->getBuffer()), buf->getSize());
    XdpPackets p;
    if (!parseXdp(xdp, &p, error)) return false;
    int ds = childElem(p.doc, p.root, "datasets");
    if (ds >= 0) {
      xdp.replace(p.doc.n[ds].begin, p.doc.n[ds].end - p.doc.n[ds].begin, xml);
    } else {
      size_t close = p.doc.n[p.root].end;
      size_t at = xdp.rfind("</", close);
      if (at == std::string::npos) at = xdp.size();
      xdp.insert(at, xml);
    }
    xfa.replaceStreamData(xdp, QOH::newNull(), QOH::newNull());
    return true;
  }
  if (error) *error = "this document has no XFA form";
  return false;
}

// Value of a terminal AcroForm field as XFA data: text as is, check box "1"/"0" style
// (its on-state name, or "0" when off), radio group the chosen state name ("" when off).
bool fieldDataValue(QPDFFormFieldObjectHelper& f, std::string* v) {
  const std::string ft = f.getFieldType();
  QOH val = f.getInheritableFieldValue("/V");
  if (ft == "/Tx" || ft == "/Ch") {
    if (val.isString()) *v = val.getUTF8Value();
    else if (val.isArray() && val.getArrayNItems() > 0 && val.getArrayItem(0).isString())
      *v = val.getArrayItem(0).getUTF8Value();
    else *v = "";
    return true;
  }
  if (ft == "/Btn") {
    if (f.isCheckbox() || f.isRadioButton()) {
      std::string n = val.isName() ? val.getName().substr(1) : "Off";
      *v = n == "Off" ? (f.isCheckbox() ? "0" : "") : n;
      return true;
    }
  }
  return false;  // push buttons, signatures
}
}  // namespace

bool xfaInfo(const Bytes& in, const std::string& password, XfaInfo* info, std::string* error) {
  *info = XfaInfo{};
  return guardedQ(error, [&] {
    QPDF q;
    openQ(q, in, password);
    QOH nr = q.getRoot().getKey("/NeedsRendering");
    info->needsRendering = nr.isBool() && nr.getBoolValue();
    QPDFAcroFormDocumentHelper afdh(q);
    info->acroFields = afdh.hasAcroForm() ? static_cast<int>(afdh.getFormFields().size()) : 0;
    QOH xfa = xfaObject(q);
    if (xfa.isArray()) {
      for (int i = 0; i + 1 < xfa.getArrayNItems(); i += 2)
        if (xfa.getArrayItem(i).isString()) info->packets.push_back(xfa.getArrayItem(i).getUTF8Value());
    } else if (xfa.isStream()) {
      auto buf = xfa.getStreamData(qpdf_dl_generalized);
      XdpPackets p;
      std::string xdp(reinterpret_cast<const char*>(buf->getBuffer()), buf->getSize());
      if (parseXdp(xdp, &p, nullptr))
        for (int k : p.doc.n[p.root].kids)
          if (p.doc.n[k].type == XNode::Elem) info->packets.push_back(localName(p.doc.n[k].name));
    } else {
      return true;  // no XFA
    }
    std::string ds;
    bool found = false;
    if (readDatasets(q, &ds, &found, nullptr) && found) info->datasetsSize = ds.size();
    info->kind = info->needsRendering || info->acroFields == 0 ? XfaKind::Dynamic : XfaKind::Static;
    return true;
  });
}

bool exportXfaData(const Bytes& in, const std::string& password, std::string* xml, std::string* error) {
  return guardedQ(error, [&] {
    QPDF q;
    openQ(q, in, password);
    bool found = false;
    if (!readDatasets(q, xml, &found, error)) return false;
    if (!found) *xml = emptyDatasets();
    return true;
  });
}

bool importXfaData(const Bytes& in, const std::string& password, const std::string& xml, Bytes* out,
                   XfaImportReport* report, std::string* error) {
  XfaImportReport rep;
  std::string ds = normaliseDatasets(xml, error);
  if (ds.empty()) return false;
  XDoc d;
  int data = datasetsData(d, ds, error);
  if (data < 0) return false;
  // 1. Fill the AcroForm fields (static forms) with PDFium, which also redraws them.
  Bytes filled;
  {
    std::string err;
    auto doc = Document::openMemory(in, password, &err);
    if (!doc) {
      if (error) *error = err;
      return false;
    }
    std::map<std::string, int> seen;
    for (const auto& f : doc->formFields()) {
      if (f.name.empty() || !seen.emplace(f.name, f.type).second) continue;
      int node = dataNode(d, data, xfaDataPath(f.name), false);
      bool leaf = false;
      std::string v = node >= 0 ? elemText(d, node, &leaf) : std::string();
      if (node < 0 || !leaf || f.type == FPDF_FORMFIELD_RADIOBUTTON || f.type == FPDF_FORMFIELD_PUSHBUTTON ||
          f.type == FPDF_FORMFIELD_SIGNATURE) {
        ++rep.fieldsMissing;
        continue;
      }
      if (f.type == FPDF_FORMFIELD_CHECKBOX) {
        std::string l = v;
        for (char& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        v = (l.empty() || l == "0" || l == "off" || l == "false" || l == "no") ? "off" : "on";
      }
      if (doc->setFormFieldValue(f.name, v)) ++rep.fieldsSet;
      else ++rep.fieldsMissing;
    }
    filled = rep.fieldsSet ? doc->saveToMemory() : in;
  }
  // 2. Replace the datasets packet.
  bool ok = guardedQ(error, [&] {
    QPDF q;
    openQ(q, filled, password);
    if (!xfaObject(q).isArray() && !xfaObject(q).isStream()) {
      if (error) *error = "this document has no XFA form";
      return false;
    }
    if (!writeDatasets(q, ds, error)) return false;
    writeQ(q, out);
    return true;
  });
  if (ok && report) *report = rep;
  return ok;
}

bool syncXfaData(const Bytes& in, const std::string& password, Bytes* out, int* written,
                 std::string* error) {
  return guardedQ(error, [&] {
    QPDF q;
    openQ(q, in, password);
    std::string ds;
    bool found = false;
    if (!readDatasets(q, &ds, &found, error)) return false;
    if (!found) ds = emptyDatasets();
    XDoc d;
    int data = datasetsData(d, ds, error);
    if (data < 0) return false;
    int n = 0;
    QPDFAcroFormDocumentHelper afdh(q);
    for (auto& f : afdh.getFormFields()) {
      std::string v;
      if (!fieldDataValue(f, &v)) continue;
      auto path = xfaDataPath(f.getFullyQualifiedName());
      if (path.empty()) continue;
      int node = dataNode(d, data, path, true);
      bool leaf = false;
      std::string old = node >= 0 ? elemText(d, node, &leaf) : std::string();
      if (node < 0 || !leaf) continue;  // a data group of the same name: leave it alone
      if (old != v) setElemText(d, node, v);
      ++n;
    }
    if (!writeDatasets(q, writeXml(d, 0), error)) return false;
    writeQ(q, out);
    if (written) *written = n;
    return true;
  });
}

bool removeXfa(const Bytes& in, const std::string& password, Bytes* out, std::string* error) {
  return guardedQ(error, [&] {
    QPDF q;
    openQ(q, in, password);
    QOH acro = q.getRoot().getKey("/AcroForm");
    if (!acro.isDictionary() || !acro.hasKey("/XFA")) {
      if (error) *error = "this document has no XFA form";
      return false;
    }
    QOH nr = q.getRoot().getKey("/NeedsRendering");
    QPDFAcroFormDocumentHelper afdh(q);
    if ((nr.isBool() && nr.getBoolValue()) || afdh.getFormFields().empty()) {
      if (error) *error = "this is a dynamic XFA form: without XFA nothing of the form would be left";
      return false;
    }
    acro.removeKey("/XFA");
    q.getRoot().removeKey("/NeedsRendering");
    writeQ(q, out);
    return true;
  });
}

#else  // no qpdf
namespace {
bool noQpdf(std::string* error) {
  if (error) *error = "built without qpdf support";
  return false;
}
}  // namespace
bool xfaInfo(const Bytes&, const std::string&, XfaInfo* info, std::string* error) {
  *info = XfaInfo{};
  return noQpdf(error);
}
bool exportXfaData(const Bytes&, const std::string&, std::string*, std::string* error) { return noQpdf(error); }
bool importXfaData(const Bytes&, const std::string&, const std::string&, Bytes*, XfaImportReport*,
                   std::string* error) {
  return noQpdf(error);
}
bool syncXfaData(const Bytes&, const std::string&, Bytes*, int*, std::string* error) { return noQpdf(error); }
bool removeXfa(const Bytes&, const std::string&, Bytes*, std::string* error) { return noQpdf(error); }
#endif

// ================================================================ plugin
bool xfaPluginAvailable() { return pluginAvailable("xfa"); }

bool xfaEngineInstalled() {
  auto exists = [](const std::string& p) {
    FILE* f = fileio::open(p, "rb");
    if (f) std::fclose(f);
    return f != nullptr;
  };
  if (!xfaPluginAvailable()) return false;
  if (const char* e = std::getenv("EASYPDF_XFA_PDFIUM")) return exists(e);
#if defined(_WIN32)
  const char* lib = "/xfa/pdfium.dll";
#elif defined(__APPLE__)
  const char* lib = "/xfa/libpdfium.dylib";
#else
  const char* lib = "/xfa/libpdfium.so";
#endif
  for (const std::string& dir : pluginSearchDirs())
    if (exists(dir + lib)) return true;
  return false;
}

bool xfaFlatten(const std::string& inPath, const std::string& password, const std::string& outPath,
                int dpi, std::string* error, const std::function<bool(int, int)>& progress) {
  std::string err;
  const EpPlugin* p = loadPlugin("xfa", &err);
  if (!p || p->kind != EP_KIND_XFA || !p->api) {
    if (error) *error = p ? "the xfa plugin is not an XFA plugin" : err;
    return false;
  }
  auto* api = static_cast<const EpXfaApi*>(p->api);
  PluginCall call("xfa", &progress, nullptr);
  char buf[1024] = {0};
  if (api->flatten(inPath.c_str(), password.c_str(), outPath.c_str(), dpi, &call.host, buf, sizeof buf) != 0) {
    if (error) *error = buf[0] ? buf : "the XFA engine failed";
    return false;
  }
  return true;
}

}  // namespace easypdf
