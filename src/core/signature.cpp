// EasyPdf Editor - PDF digital signatures. See easypdf/signature.h.
//
// Reading and the incremental writer use qpdf only to parse; the update itself (new and
// changed objects, a classic xref table or an xref stream matching the original, /Prev) is
// written here, so the original bytes are kept untouched and earlier signatures stay valid.
#include "easypdf/signature.h"

#include <fpdf_edit.h>
#include <fpdfview.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <set>

#include "../plugin/easypdf_plugin.h"
#include "easypdf/plugins.h"
#include "internal.h"

#ifdef EASYPDF_WITH_QPDF
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFExc.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#endif

namespace easypdf {

using Bytes = std::vector<uint8_t>;

namespace {
const EpSignApi* g_testApi = nullptr;  // setSignApiForTests
}

bool signPluginAvailable() { return g_testApi || pluginAvailable("sign"); }

namespace {
const EpSignApi* signApi(std::string* error) {
  if (g_testApi) return g_testApi;
  std::string err;
  const EpPlugin* p = loadPlugin("sign", &err);
  if (!p || p->kind != EP_KIND_SIGN || !p->api) {
    if (error) *error = p ? "the sign plugin is not valid" : err;
    return nullptr;
  }
  return static_cast<const EpSignApi*>(p->api);
}

// Last occurrence of `what` in [0, end).
long long findLast(const Bytes& b, size_t end, const char* what) {
  size_t n = std::strlen(what);
  if (end < n) return -1;
  for (size_t i = end - n + 1; i-- > 0;)
    if (std::memcmp(b.data() + i, what, n) == 0) return static_cast<long long>(i);
  return -1;
}

bool isWs(uint8_t c) { return c == ' ' || c == '\r' || c == '\n' || c == '\t' || c == '\f' || c == 0; }

// The bytes [0, end) end with %%EOF, ignoring trailing end-of-line characters.
bool endsWithEof(const Bytes& b, size_t end) {
  while (end > 0 && isWs(b[end - 1])) --end;
  return end >= 5 && std::memcmp(b.data() + end - 5, "%%EOF", 5) == 0;
}

int hexVal(uint8_t c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Size of a DER TLV at the start of `d`, or 0.
size_t derSize(const Bytes& d) {
  if (d.size() < 2 || d[0] != 0x30) return 0;
  size_t len = d[1], hdr = 2;
  if (len & 0x80) {
    int n = len & 0x7F;
    if (n < 1 || n > 4 || d.size() < size_t(2 + n)) return 0;
    len = 0;
    for (int i = 0; i < n; ++i) len = (len << 8) | d[2 + i];
    hdr += n;
  }
  return hdr + len <= d.size() ? hdr + len : 0;
}

// "D:20261216102345-07'00'" for now, local time.
std::string pdfDateLocal(std::time_t t) {
  std::tm lt{}, gt{};
#ifdef _WIN32
  localtime_s(&lt, &t);
  gmtime_s(&gt, &t);
#else
  localtime_r(&t, &lt);
  gmtime_r(&t, &gt);
#endif
  gt.tm_isdst = lt.tm_isdst;
  long off = static_cast<long>(std::difftime(std::mktime(&lt), std::mktime(&gt)));
  char buf[40];
  std::strftime(buf, sizeof buf, "D:%Y%m%d%H%M%S", &lt);
  std::string s = buf;
  if (off == 0) return s + "Z";
  char z[48];
  long a = std::labs(off) / 60;
  std::snprintf(z, sizeof z, "%c%02ld'%02ld'", off < 0 ? '-' : '+', a / 60, a % 60);
  return s + z;
}

// "2026-12-16 10:23:45 -07:00" (or "... UTC") from a PDF date.
std::string displayDate(const std::string& d) {
  if (d.size() < 16 || d.compare(0, 2, "D:") != 0) return d;
  std::string s = d.substr(2, 4) + "-" + d.substr(6, 2) + "-" + d.substr(8, 2) + " " + d.substr(10, 2) + ":" +
                  d.substr(12, 2) + ":" + d.substr(14, 2);
  if (d.size() > 16 && d[16] == 'Z') return s + " UTC";
  if (d.size() >= 22 && (d[16] == '+' || d[16] == '-')) s += " " + d.substr(16, 3) + ":" + d.substr(20, 2);
  return s;
}
}  // namespace

std::string commonName(const std::string& subject) {
  size_t p = 0;
  while ((p = subject.find("CN=", p)) != std::string::npos) {
    if (p == 0 || subject[p - 1] == ' ' || subject[p - 1] == ',') {
      size_t e = subject.find(", ", p);
      return subject.substr(p + 3, e == std::string::npos ? std::string::npos : e - p - 3);
    }
    p += 3;
  }
  return subject;
}

bool listSigningCerts(std::vector<SigningCert>* out, std::string* error) {
  out->clear();
  const EpSignApi* api = signApi(error);
  if (!api) return false;
  EpCert* certs = nullptr;
  int count = 0;
  char err[512] = {0};
  if (api->listCerts(&certs, &count, err, sizeof err) != 0) {
    if (error) *error = err[0] ? err : "cannot list certificates";
    return false;
  }
  for (int i = 0; i < count; ++i) {
    SigningCert c;
    c.id = certs[i].id ? certs[i].id : "";
    c.subject = certs[i].subject ? certs[i].subject : "";
    c.issuer = certs[i].issuer ? certs[i].issuer : "";
    c.notBefore = certs[i].notBefore ? certs[i].notBefore : "";
    c.notAfter = certs[i].notAfter ? certs[i].notAfter : "";
    c.hasPrivateKey = certs[i].hasPrivateKey != 0;
    c.onHardware = certs[i].onHardware != 0;
    out->push_back(c);
  }
  api->freeCerts(certs, count);
  return true;
}

const char* signatureStatusName(SignatureStatus s) {
  switch (s) {
    case SignatureStatus::NotChecked: return "not checked";
    case SignatureStatus::Valid: return "valid";
    case SignatureStatus::Invalid: return "invalid";
    case SignatureStatus::UnknownSigner: return "unknown signer";
    case SignatureStatus::ModifiedAfterSigning: return "modified after signing";
    case SignatureStatus::CannotCheck: return "cannot check";
  }
  return "?";
}

#ifdef EASYPDF_WITH_QPDF
namespace {
using QOH = QPDFObjectHandle;
const size_t kMaxNodes = 100000;  // field trees from the file are walked with a bound (DEV_RULES)

std::string str(QOH o) { return o.isString() ? o.getUTF8Value() : std::string(); }

bool sameEntry(const QPDFXRefEntry& a, const QPDFXRefEntry& b) {
  if (a.getType() != b.getType()) return false;
  if (a.getType() == 1) return a.getOffset() == b.getOffset();
  if (a.getType() == 2) return a.getObjStreamNumber() == b.getObjStreamNumber() &&
                               a.getObjStreamIndex() == b.getObjStreamIndex();
  return true;
}

// Raw (still encoded) data of a stream, as written in the file.
std::string rawData(QOH s) {
  auto buf = s.getRawStreamData();
  return std::string(reinterpret_cast<const char*>(buf->getBuffer()), buf->getSize());
}

bool sameObject(QOH a, QOH b) {
  if (a.isStream() != b.isStream()) return false;
  if (a.isStream()) return a.getDict().unparse() == b.getDict().unparse() && rawData(a) == rawData(b);
  return a.unparseResolved() == b.unparseResolved();
}

std::string nameOf(QOH d, const char* key) {
  QOH v = d.getKey(key);
  return v.isName() ? v.getName() : std::string();
}

// Collects the indirect objects reachable from `o` (itself included) for which `take` is true;
// the walk does not go through other objects. Explicit stack, bounded (DEV_RULES): false when
// the bound stopped it.
bool collectNew(QOH o, const std::function<bool(const QPDFObjGen&)>& take, std::set<QPDFObjGen>* out) {
  std::vector<QOH> todo{o};
  std::set<QPDFObjGen> seen;
  for (size_t n = 0; !todo.empty() && n < kMaxNodes; ++n) {
    QOH x = todo.back();
    todo.pop_back();
    if (x.isIndirect()) {
      if (!take(x.getObjGen()) || !seen.insert(x.getObjGen()).second) continue;
      out->insert(x.getObjGen());
    }
    if (x.isStream()) x = x.getDict();
    if (x.isDictionary()) {
      for (auto& k : x.getKeys()) todo.push_back(x.getKey(k));
    } else if (x.isArray()) {
      for (int i = 0; i < x.getArrayNItems(); ++i) todo.push_back(x.getArrayItem(i));
    }
  }
  return todo.empty();
}

// What a later incremental update may do without touching what was signed (see LaterChanges in
// signature.h): add signatures, with their fields, appearances and validation data.
struct LaterCheck {
  std::set<QPDFObjGen> fresh;   // objects the signed revision does not have
  std::set<QPDFObjGen> fields;  // the final form's /Fields entries and the kids of new ones

  bool isFresh(QOH o) const { return o.isIndirect() && fresh.count(o.getObjGen()) != 0; }

  static bool sigValue(QOH v) {
    if (!v.isDictionary()) return false;  // a stream is not a dictionary here
    std::string t = nameOf(v, "/Type");
    return t == "/Sig" || t == "/DocTimeStamp" || (t.empty() && v.hasKey("/ByteRange") && v.hasKey("/Contents"));
  }

  // A signature field or widget added by a later update: its OWN /FT /Sig (a widget may take
  // it only from a parent field that is itself new, top-level and a signature field), a
  // /Widget if it is an annotation at all (`widget`: it must be one), no actions, and a value
  // that is a new signature dictionary (or none, without appearance). The "evil annotation" (any
  // annotation that inherits /FT /Sig through /Parent from a signed field) fails this.
  bool sigAddition(QOH o, bool widget) const {
    if (!o.isDictionary() || o.hasKey("/A") || o.hasKey("/AA")) return false;
    std::string sub = nameOf(o, "/Subtype");
    if (widget ? sub != "/Widget" : !(sub.empty() || sub == "/Widget")) return false;
    std::string ft = nameOf(o, "/FT");
    QOH parent = o.getKey("/Parent");
    if (!parent.isNull()) {
      if (!isFresh(parent) || !parent.isDictionary() || parent.hasKey("/Parent") || parent.hasKey("/Subtype") ||
          parent.hasKey("/A") || parent.hasKey("/AA") || nameOf(parent, "/FT") != "/Sig")
        return false;
      if (ft.empty()) ft = "/Sig";
    }
    if (ft != "/Sig") return false;
    // An appearance needs a signature with it (shown and checked like any other): an empty
    // signature field drawn over the page would otherwise be an overlay nobody sees listed.
    QOH v = o.getKey("/V");
    if (v.isNull() && !parent.isNull()) v = parent.getKey("/V");
    if (v.isNull()) return !o.hasKey("/AP");
    return isFresh(v) && sigValue(v);
  }

  // New array = old array (or none) + appended new signature fields (widgets for /Annots).
  bool appended(QOH oldA, QOH newA, bool widget) const {
    if (!newA.isArray() || !(oldA.isArray() || oldA.isNull())) return false;
    int n = oldA.isArray() ? oldA.getArrayNItems() : 0;
    if (newA.getArrayNItems() < n) return false;
    for (int i = 0; i < n; ++i)
      if (oldA.getArrayItem(i).unparse() != newA.getArrayItem(i).unparse()) return false;
    // a new widget must belong to the form, so that its signature is listed and checked
    for (int i = n; i < newA.getArrayNItems(); ++i) {
      QOH x = newA.getArrayItem(i);
      if (!isFresh(x) || !sigAddition(x, widget) || (widget && !fields.count(x.getObjGen()))) return false;
    }
    return true;
  }

  // Dictionary changes limited to `allowed` keys; arrays under `appendKeys` may only grow by
  // new signature fields (widgets under /Annots); dictionaries under `addKeys` may only gain
  // entries. Key lists are written " /A /B " (plain strings keep the code small).
  bool dictChange(QOH oldD, QOH newD, const char* allowed, const char* appendKeys = "",
                  const char* addKeys = "") const {
    auto listed = [](const char* list, const std::string& k) {
      return std::strstr(list, (" " + k + " ").c_str()) != nullptr;
    };
    if (!oldD.isDictionary() || !newD.isDictionary()) return false;
    std::set<std::string> keys;
    for (auto& k : oldD.getKeys()) keys.insert(k);
    for (auto& k : newD.getKeys()) keys.insert(k);
    for (const std::string& k : keys) {
      QOH a = oldD.getKey(k), b = newD.getKey(k);
      // Equal text: equal direct values, or the same reference (a changed referenced object
      // has its own cross-reference entry and is checked on its own).
      if (a.unparse() == b.unparse()) continue;
      if (!listed(allowed, k)) return false;
      if (listed(appendKeys, k) && !appended(a, b, k == "/Annots")) return false;
      if (listed(addKeys, k) && !gainsOnly(a, b)) return false;
    }
    return true;
  }

  static bool gainsOnly(QOH a, QOH b) {
    if (!b.isDictionary() || !(a.isDictionary() || a.isNull())) return false;
    if (a.isDictionary())
      for (auto& k : a.getKeys())
        if (a.getKey(k).unparse() != b.getKey(k).unparse()) return false;
    return true;
  }

  // /DA may be added, not changed: text fields regenerated by a viewer would look different.
  bool acroChange(QOH a, QOH b) const {
    if (a.isDictionary() && a.hasKey("/DA") && a.getKey("/DA").unparse() != b.getKey("/DA").unparse()) return false;
    return dictChange(a, b, " /Fields /SigFlags /DR /DA ", " /Fields ", " /DR ");
  }
};

std::string kindOf(QOH o) {
  if (o.isStream()) return "stream";
  if (!o.isDictionary()) return "object";
  std::string t = nameOf(o, "/Type"), sub = nameOf(o, "/Subtype");
  if (t == "/Annot" || (!sub.empty() && o.hasKey("/Rect")))
    return sub == "/Widget" ? (nameOf(o, "/FT") == "/Sig" ? "signature widget" : "form field") : "annotation";
  if (t == "/Page" || t == "/Pages") return "page tree object";
  if (t == "/Catalog") return "document catalog";
  if (o.hasKey("/FT")) return "form field";
  return "object";
}

bool isStructural(QOH o) {  // cross-reference and object streams
  std::string t = o.isStream() ? nameOf(o.getDict(), "/Type") : std::string();
  return t == "/XRef" || t == "/ObjStm";
}

// What changed in the file after the revision that ends at `end`. Every object that is new or
// changed is examined; only the changes LaterChanges::Signatures lists are accepted.
LaterChanges laterChanges(const Bytes& pdf, size_t end, QPDF& full, std::string* summary) {
  QPDF old;
  old.setSuppressWarnings(true);
  try {
    old.processMemoryFile("signed revision", reinterpret_cast<const char*>(pdf.data()), end);
  } catch (std::exception&) {
    *summary = "the signed revision cannot be read";
    return LaterChanges::Other;
  }
  int other = 0;
  std::string what;
  auto note = [&](const std::string& s) {
    if (++other <= 4) what += (what.empty() ? "" : ", ") + s;
  };
  auto result = [&] {
    if (other == 0) return LaterChanges::Signatures;
    *summary = std::to_string(other) + " change(s) after signing: " + what + (other > 4 ? ", ..." : "");
    return LaterChanges::Other;
  };
  // Trailer: the same catalog object, the same encryption. /Info and /ID may change (tools
  // update the modification date and the file identifier on every save).
  QOH ot = old.getTrailer(), nt = full.getTrailer();
  QOH oldRoot = ot.getKey("/Root");
  if (!oldRoot.isIndirect() || !nt.getKey("/Root").isIndirect() ||
      nt.getKey("/Root").getObjGen() != oldRoot.getObjGen()) {
    note("the document catalog was replaced");
    return result();
  }
  if (ot.getKey("/Encrypt").unparse() != nt.getKey("/Encrypt").unparse()) note("the encryption was changed");
  const QPDFObjGen rootOg = oldRoot.getObjGen();
  QOH newRoot = nt.getKey("/Root");

  auto ox = old.getXRefTable();
  auto nx = full.getXRefTable();
  LaterCheck c;
  for (auto& e : nx)
    if (!ox.count(e.first)) c.fresh.insert(e.first);
  // Objects whose entry or (for objects in object streams) whose stream changed.
  std::vector<QPDFObjGen> changed;
  for (auto& [og, entry] : ox) {
    auto it = nx.find(og);
    if (it != nx.end() && sameEntry(entry, it->second)) {
      if (entry.getType() != 2) continue;
      QPDFObjGen st(entry.getObjStreamNumber(), 0);
      auto so = ox.find(st), sn = nx.find(st);
      if (so != ox.end() && sn != nx.end() && sameEntry(so->second, sn->second)) continue;
    }
    QOH b = it == nx.end() ? QOH::newNull() : full.getObject(og);
    if (b.isNull()) {
      note("object " + std::to_string(og.getObj()) + " removed");
      continue;
    }
    if (!sameObject(old.getObject(og), b)) changed.push_back(og);
  }
  if (changed.empty() && c.fresh.empty()) return result();

  // The signed revision's form, pages and validation data.
  QOH oldAcro = oldRoot.getKey("/AcroForm");
  QPDFObjGen acroOg;
  if (oldAcro.isIndirect()) acroOg = oldAcro.getObjGen();
  std::map<QPDFObjGen, bool> appendArrays;  // indirect /Fields (false) and /Annots (true) arrays
  std::set<QPDFObjGen> addDicts, oldDss;
  if (oldAcro.getKey("/Fields").isIndirect()) appendArrays[oldAcro.getKey("/Fields").getObjGen()] = false;
  QOH dr = oldAcro.getKey("/DR");
  if (dr.isIndirect()) addDicts.insert(dr.getObjGen());
  if (dr.getKey("/Font").isIndirect()) addDicts.insert(dr.getKey("/Font").getObjGen());
  collectNew(oldRoot.getKey("/DSS"), [](const QPDFObjGen&) { return true; }, &oldDss);
  std::map<QPDFObjGen, int> pageOf;
  std::vector<std::pair<QPDFObjGen, QOH>> oldPages;  // page, its /Annots in the signed revision
  for (auto& ph : QPDFPageDocumentHelper(old).getAllPages()) {
    QOH p = ph.getObjectHandle();
    pageOf.emplace(p.getObjGen(), int(pageOf.size()));
    oldPages.emplace_back(p.getObjGen(), p.getKey("/Annots"));
    if (p.getKey("/Annots").isIndirect()) appendArrays[p.getKey("/Annots").getObjGen()] = true;
  }
  QOH infoNew = nt.getKey("/Info"), metaNew = newRoot.getKey("/Metadata");

  // New objects that come with an accepted change.
  std::set<QPDFObjGen> ok;
  auto isFresh = [&c](const QPDFObjGen& g) { return c.fresh.count(g) != 0; };
  QOH newAcro = newRoot.getKey("/AcroForm");
  QOH newFields = newAcro.getKey("/Fields");
  for (int i = 0; newFields.isArray() && i < newFields.getArrayNItems(); ++i) {
    QOH f = newFields.getArrayItem(i);
    if (!f.isIndirect()) continue;
    c.fields.insert(f.getObjGen());
    QOH kids = c.isFresh(f) ? f.getKey("/Kids") : QOH::newNull();
    for (int k = 0; kids.isArray() && k < kids.getArrayNItems(); ++k)
      if (kids.getArrayItem(k).isIndirect()) c.fields.insert(kids.getArrayItem(k).getObjGen());
  }
  const bool acroOk = c.acroChange(oldAcro.isDictionary() ? oldAcro : QOH::newDictionary(), newAcro);
  if (acroOk) {
    if (c.isFresh(newAcro)) ok.insert(newAcro.getObjGen());
    if (c.isFresh(newAcro.getKey("/Fields"))) ok.insert(newAcro.getKey("/Fields").getObjGen());
    // fonts for appearances, also under a /DR (or /DR /Font) of the signed revision that gained
    // entries (checked below)
    collectNew(newAcro.getKey("/DR"), [&](const QPDFObjGen& g) { return isFresh(g) || addDicts.count(g); }, &ok);
  }
  for (auto& [og, oldAnnots] : oldPages) {
    QOH na = full.getObject(og).getKey("/Annots");
    if (c.isFresh(na) && c.appended(oldAnnots, na, true)) ok.insert(na.getObjGen());
  }
  collectNew(newRoot.getKey("/DSS"), [&](const QPDFObjGen& g) { return isFresh(g) || oldDss.count(g); }, &ok);
  if (c.isFresh(infoNew) && infoNew.isDictionary()) ok.insert(infoNew.getObjGen());
  if (c.isFresh(metaNew) && metaNew.isStream()) ok.insert(metaNew.getObjGen());
  for (const QPDFObjGen& og : c.fresh) {
    QOH b = full.getObject(og);
    if (isStructural(b)) {
      ok.insert(og);
    } else if (c.sigAddition(b, false)) {
      ok.insert(og);
      collectNew(b.getKey("/AP"), isFresh, &ok);  // appearance streams, fonts, images
    } else if (LaterCheck::sigValue(b)) {
      collectNew(b, isFresh, &ok);
    }
  }

  // Changed objects of the signed revision.
  for (const QPDFObjGen& og : changed) {
    QOH a = old.getObject(og), b = full.getObject(og);
    bool fine = false;
    if (og == rootOg) {
      fine = c.dictChange(a, b, " /AcroForm /Perms /DSS /Extensions /Metadata ") &&
             (a.getKey("/AcroForm").unparse() == b.getKey("/AcroForm").unparse() || acroOk);
    } else if (og == acroOg) {
      fine = acroOk;
    } else if (pageOf.count(og)) {
      if (!c.dictChange(a, b, " /Annots ", " /Annots ")) note("page " + std::to_string(pageOf[og] + 1));
      continue;
    } else if (appendArrays.count(og)) {
      fine = c.appended(a, b, appendArrays[og]);
    } else if (addDicts.count(og)) {
      fine = LaterCheck::gainsOnly(a, b);
    } else if (oldDss.count(og) || (isStructural(a) && isStructural(b))) {
      fine = true;
    } else if (infoNew.isIndirect() && infoNew.getObjGen() == og) {
      fine = b.isDictionary();
    } else if (metaNew.isIndirect() && metaNew.getObjGen() == og) {
      fine = b.isStream();
    } else if (a.isDictionary() && nameOf(a, "/FT") == "/Sig" && a.getKey("/V").isNull()) {
      // an empty signature field of the signed revision being signed
      QOH v = b.getKey("/V");
      fine = c.dictChange(a, b, " /V /AP /AS ") && c.isFresh(v) && LaterCheck::sigValue(v);
      if (fine) {
        collectNew(v, isFresh, &ok);
        collectNew(b.getKey("/AP"), isFresh, &ok);
      }
    }
    if (!fine) note(kindOf(a) + " " + std::to_string(og.getObj()));
  }
  // A new object that is not accepted counts only when the document can reach it. Objects the
  // signed revision already had cannot refer to it (that is the "referred to before signing"
  // check below), so it is reachable only through the trailer, a changed object or a new object
  // that is reachable itself. Left-over objects nothing refers to (a stamp an earlier update
  // placed and a seal then replaced, objects a viewer leaves behind) are never shown.
  std::set<QPDFObjGen> live, from(changed.begin(), changed.end());
  QOH roots = QOH::newArray();
  roots.appendItem(nt);
  for (const QPDFObjGen& og : changed) roots.appendItem(full.getObject(og));
  for (const QPDFObjGen& og : ok) roots.appendItem(full.getObject(og));
  if (!collectNew(roots, [&](const QPDFObjGen& g) { return isFresh(g) || from.count(g); }, &live))
    live = c.fresh;  // too large to follow: every new object counts
  for (const QPDFObjGen& og : c.fresh)
    if (!ok.count(og) && live.count(og)) note(kindOf(full.getObject(og)) + " " + std::to_string(og.getObj()) + " added");

  // An object of the signed revision that refers to a number it did not define, defined later
  // (e.g. a page drawing an XObject that a later "signature appearance" provides).
  if (other == 0 && !c.fresh.empty()) {
    std::set<QPDFObjGen> planted;
    for (auto& e : ox) {
      std::vector<QOH> todo{old.getObject(e.first)};
      if (todo[0].isStream()) todo[0] = todo[0].getDict();
      for (size_t n = 0; !todo.empty() && n < kMaxNodes; ++n) {
        QOH x = todo.back();
        todo.pop_back();
        if (x.isIndirect() && n > 0) {
          if (c.fresh.count(x.getObjGen()) && planted.insert(x.getObjGen()).second)
            note("object " + std::to_string(x.getObjectID()) + " was referred to before signing and added later");
          continue;
        }
        if (x.isDictionary()) {
          for (auto& kv : x.getDictAsMap()) todo.push_back(kv.second);  // keeps keys whose target is missing
        } else if (x.isArray()) {
          for (int i = 0; i < x.getArrayNItems(); ++i) todo.push_back(x.getArrayItem(i));
        }
      }
    }
  }
  return result();
}

int countEof(const Bytes& b, size_t end) {
  int n = 0;
  for (size_t i = 0; i + 5 <= end; ++i)
    if (b[i] == '%' && std::memcmp(b.data() + i, "%%EOF", 5) == 0) ++n;
  return n;
}

std::vector<SignatureInfo> readSigs(const Bytes& pdf, QPDF& q) {
  std::vector<SignatureInfo> out;
  QOH acro = q.getRoot().getKey("/AcroForm");
  if (!acro.isDictionary()) return out;
  std::map<QPDFObjGen, int> annotPage;
  auto pages = QPDFPageDocumentHelper(q).getAllPages();
  for (size_t i = 0; i < pages.size(); ++i) {
    QOH annots = pages[i].getObjectHandle().getKey("/Annots");
    if (annots.isArray())
      for (int k = 0; k < annots.getArrayNItems(); ++k)
        if (annots.getArrayItem(k).isIndirect()) annotPage.emplace(annots.getArrayItem(k).getObjGen(), int(i));
  }
  // Field tree: explicit stack, visited set, node and depth limits (DEV_RULES). Full names are
  // built only for signature fields, from parent links (no per-node string copies).
  struct Node {
    QOH f;
    int parent, depth;
    std::string ft;
  };
  const int kMaxDepth = 64;
  std::vector<Node> todo;
  std::vector<std::pair<int, std::string>> visited;  // parent index, partial name /T
  std::set<QPDFObjGen> seen;
  QOH fields = acro.getKey("/Fields");
  if (fields.isArray())
    for (int i = fields.getArrayNItems(); i-- > 0;) todo.push_back({fields.getArrayItem(i), -1, 0, ""});
  const bool linearized = findLast(pdf, std::min<size_t>(pdf.size(), 1024), "/Linearized") >= 0;
  auto xt = q.getXRefTable();
  const int totalEof = countEof(pdf, pdf.size());
  for (size_t n = 0; !todo.empty() && n < kMaxNodes; ++n) {
    Node node = todo.back();
    todo.pop_back();
    QOH f = node.f;
    if (!f.isDictionary() || (f.isIndirect() && !seen.insert(f.getObjGen()).second)) continue;
    std::string t = str(f.getKey("/T"));
    const int self = int(visited.size());
    visited.emplace_back(node.parent, t);
    std::string ft = f.getKey("/FT").isName() ? f.getKey("/FT").getName() : node.ft;
    QOH kids = f.getKey("/Kids");
    if (kids.isArray() && node.depth < kMaxDepth)
      for (int i = kids.getArrayNItems(); i-- > 0;) todo.push_back({kids.getArrayItem(i), self, node.depth + 1, ft});
    QOH v = f.getKey("/V");
    if (ft != "/Sig" || !v.isDictionary() || t.empty()) continue;
    std::string name;
    for (int i = self; i >= 0; i = visited[size_t(i)].first)
      if (!visited[size_t(i)].second.empty())
        name = name.empty() ? visited[size_t(i)].second : visited[size_t(i)].second + "." + name;
    SignatureInfo s;
    s.fieldName = name;
    // widget: the field itself, or its first kid
    QOH w = f.hasKey("/Rect") ? f : (kids.isArray() && kids.getArrayNItems() > 0 ? kids.getArrayItem(0) : f);
    if (w.isIndirect() && annotPage.count(w.getObjGen())) s.page = annotPage[w.getObjGen()];
    QOH r = w.getKey("/Rect");
    if (r.isArray() && r.getArrayNItems() == 4) {
      double v4[4];
      for (int i = 0; i < 4; ++i) {
        QOH x = r.getArrayItem(i);
        v4[i] = x.isNumber() ? x.getNumericValue() : 0;
      }
      s.rect = RectF{float(v4[0]), float(v4[3]), float(v4[2]), float(v4[1])}.normalized();
      s.visible = s.rect.width() > 0.5f && s.rect.height() > 0.5f;
    }
    auto readDetails = [&s](QOH d) {
      s.name = str(d.getKey("/Name"));
      s.time = str(d.getKey("/M"));
      s.reason = str(d.getKey("/Reason"));
      s.location = str(d.getKey("/Location"));
      s.contactInfo = str(d.getKey("/ContactInfo"));
      s.filter = d.getKey("/Filter").isName() ? d.getKey("/Filter").getName().substr(1) : std::string();
      s.subFilter = d.getKey("/SubFilter").isName() ? d.getKey("/SubFilter").getName().substr(1) : std::string();
      s.type = d.getKey("/Type").isName() ? d.getKey("/Type").getName().substr(1) : "Sig";
      QOH seal = d.getKey("/EasyPdfSeal");
      s.seal = seal.isDictionary();
      s.sealTemplate = str(seal.getKey("/Template"));
      s.sealText = str(seal.getKey("/Text"));
      s.sealUser = str(seal.getKey("/User"));
      s.sealHost = str(seal.getKey("/Host"));
      s.sealId = str(seal.getKey("/Seal"));
      s.sealAuthorized = str(seal.getKey("/Authorized"));
      s.sealAuth = str(seal.getKey("/Auth"));
    };
    readDetails(v);
    QOH contents = v.getKey("/Contents");
    std::string raw = contents.isString() ? contents.getStringValue() : std::string();
    s.contents.assign(raw.begin(), raw.end());
    QOH br = v.getKey("/ByteRange");
    if (br.isArray())
      for (int i = 0; i < br.getArrayNItems(); ++i)
        s.byteRange.push_back(br.getArrayItem(i).isInteger() ? br.getArrayItem(i).getIntValue() : -1);
    // Byte range: [0 a b c], the gap [a, b) is exactly the hex string of /Contents.
    const long long size = static_cast<long long>(pdf.size());
    if (s.byteRange.size() == 4 && s.byteRange[0] == 0 && s.byteRange[1] > 0 && s.byteRange[2] > s.byteRange[1] &&
        s.byteRange[3] >= 0 && s.byteRange[2] + s.byteRange[3] <= size) {
      long long a = s.byteRange[1], b = s.byteRange[2];
      bool ok = pdf[a] == '<' && pdf[b - 1] == '>' && (b - a - 2) % 2 == 0 &&
                size_t((b - a - 2) / 2) == raw.size();
      for (long long i = a + 1; ok && i + 1 < b - 1; i += 2) {
        int hi = hexVal(pdf[i]), lo = hexVal(pdf[i + 1]);
        ok = hi >= 0 && lo >= 0 && uint8_t(hi * 16 + lo) == uint8_t(raw[size_t((i - a - 1) / 2)]);
      }
      // The signature dictionary itself must lie in the signed revision. A later update may
      // write it again (some editors rewrite every object): then the signed revision's own
      // copy must carry the same byte range and contents, and its details are the ones shown.
      if (ok && v.isIndirect()) {
        long long at = -1;
        auto it = xt.find(v.getObjGen());
        if (it != xt.end() && it->second.getType() == 1) at = it->second.getOffset();
        if (it != xt.end() && it->second.getType() == 2) {
          auto st = xt.find(QPDFObjGen(it->second.getObjStreamNumber(), 0));
          if (st != xt.end() && st->second.getType() == 1) at = st->second.getOffset();
        }
        if (at >= a) {
          ok = false;
          try {
            QPDF old;
            old.setSuppressWarnings(true);
            old.processMemoryFile("signed revision", reinterpret_cast<const char*>(pdf.data()),
                                  size_t(b + s.byteRange[3]));
            QOH ov = old.getObject(v.getObjGen());
            if (ov.isDictionary() && ov.getKey("/Contents").isString() &&
                ov.getKey("/Contents").getStringValue() == raw &&
                ov.getKey("/ByteRange").unparse() == br.unparse()) {
              ok = true;
              readDetails(ov);
            }
          } catch (std::exception&) {
          }
        }
      }
      s.byteRangeValid = ok;
      s.signedLength = b + s.byteRange[3];
      s.coversRevision = endsWithEof(pdf, size_t(s.signedLength));
      long long rest = s.signedLength;
      while (rest < size && isWs(pdf[size_t(rest)])) ++rest;
      s.coversWholeFile = rest == size;
      s.revisions = totalEof - (linearized && totalEof > 1 ? 1 : 0);
      s.revision = countEof(pdf, size_t(s.signedLength)) - (linearized && totalEof > 1 ? 1 : 0);
      if (s.revision < 1) s.revision = 1;
      if (s.revisions < s.revision) s.revisions = s.revision;
    }
    size_t der = derSize(s.contents);
    if (der) s.contents.resize(der);
    if (s.byteRangeValid && !s.coversWholeFile) {
      if (!s.coversRevision) {
        s.laterChanges = LaterChanges::Other;
        s.changes = "the signed bytes do not end at a revision";
      } else {
        s.laterChanges = laterChanges(pdf, size_t(s.signedLength), q, &s.changes);
      }
    }
    out.push_back(std::move(s));
  }
  return out;
}
}  // namespace

std::vector<SignatureInfo> readSignatures(const Bytes& pdf, std::string* error) {
  try {
    QPDF q;
    q.setSuppressWarnings(true);
    q.processMemoryFile("document", reinterpret_cast<const char*>(pdf.data()), pdf.size());
    return readSigs(pdf, q);
  } catch (std::exception& e) {
    if (error) *error = std::string("qpdf: ") + e.what();
    return {};
  }
}

bool verifySignatures(const Bytes& pdf, std::vector<SignatureInfo>* sigs, std::string* error) {
  std::string readErr;
  *sigs = readSignatures(pdf, &readErr);
  if (!readErr.empty()) {
    if (error) *error = readErr;
    return false;
  }
  if (sigs->empty()) return true;
  const EpSignApi* api = signApi(error);
  for (SignatureInfo& s : *sigs) {
    if (!api) {
      s.status = SignatureStatus::CannotCheck;
      s.message = "the digital signature plugin is not installed";
      continue;
    }
    if (s.type == "DocTimeStamp" || s.subFilter == "ETSI.RFC3161") {
      s.status = SignatureStatus::CannotCheck;
      s.message = "document timestamps are not checked";
      continue;
    }
    if (!s.byteRangeValid) {
      s.status = SignatureStatus::Invalid;
      s.message = "the signed byte range does not match the file";
      continue;
    }
    Bytes data;
    long long a = s.byteRange[1], b = s.byteRange[2], c = s.byteRange[3];
    data.reserve(size_t(a + c));
    data.insert(data.end(), pdf.begin(), pdf.begin() + a);
    data.insert(data.end(), pdf.begin() + b, pdf.begin() + b + c);
    EpVerifyInfo info{};
    int r = api->verify(s.contents.data(), s.contents.size(), data.data(), data.size(), &info);
    s.signer = info.signer;
    s.signingTime = info.signingTime;
    s.message = info.message;
    s.signatureValid = r == 0 && info.signatureValid;
    s.certTrusted = info.certTrusted != 0;
    s.certExpired = info.certExpired != 0;
    if (r != 0 || !info.signatureValid)
      s.status = SignatureStatus::Invalid;
    else if (s.laterChanges == LaterChanges::Other)
      s.status = SignatureStatus::ModifiedAfterSigning, s.message = s.changes;
    else if (!info.certTrusted)
      s.status = SignatureStatus::UnknownSigner;
    else
      s.status = SignatureStatus::Valid;
  }
  return api != nullptr;
}

// ============================================================================ signing
namespace {
// Visible appearance: drawn with PDFium on a page of the box's size (so CJK text gets an
// embedded subset font like any other text), then turned into a form XObject.
bool buildAppearance(float w, float h, const std::vector<std::string>& lines, const std::string& imagePath,
                     const std::string& fontFile, Bytes* out, std::string* error) {
  initLibrary();
  auto doc = Document::createNew();
  if (!doc || !doc->insertBlankPage(0, w, h)) {
    if (error) *error = "cannot create the signature appearance";
    return false;
  }
  float textLeft = 2, pad = 2;
  if (!imagePath.empty()) {
    std::string err;
    Image img = Image::fromFile(imagePath, &err);
    if (img.isNull()) {
      if (error) *error = "cannot read the image: " + err;
      return false;
    }
    float boxW = lines.empty() ? w - 2 * pad : w * 0.4f, boxH = h - 2 * pad;
    float s = std::min(boxW / img.width, boxH / img.height);
    float iw = img.width * s, ih = img.height * s;
    RectF r{pad + (boxW - iw) / 2, pad + (boxH + ih) / 2, pad + (boxW + iw) / 2, pad + (boxH - ih) / 2};
    if (!doc->addImage(0, r, img)) {
      if (error) *error = "cannot place the image";
      return false;
    }
    textLeft = pad + boxW + 4;
  }
  FPDF_DOCUMENT d = doc->handle();
  FPDF_PAGE page = doc->page(0);
  float availW = w - textLeft - pad;
  if (!lines.empty() && availW > 4) {
    // One font (subset to every line's characters) shared by all lines.
    std::string joined, err;
    for (const std::string& l : lines) joined += l;
    FPDF_PAGEOBJECT master = makeText(d, joined, 10, Color{0, 0, 0, 255}, fontFile, &err);
    if (!master) {
      if (error) *error = err.empty() ? "cannot create the signature text" : err;
      return false;
    }
    FPDF_FONT font = FPDFTextObj_GetFont(master);
    auto text = [&](const std::string& line, float size) {
      FPDF_PAGEOBJECT o = FPDFPageObj_CreateTextObj(d, font, size);
      if (o) FPDFText_SetText(o, wide(utf8ToUtf16(line)));
      return o;
    };
    // First line larger; baselines 1.2 sizes apart, room for the first line's ascent and the
    // last line's descent. Each line shrinks further when it is too wide.
    float units = 1.35f * 0.95f + 1.2f * float(lines.size() - 1) + 0.25f;
    float base = std::min((h - 2 * pad) / units, 14.f);
    float y = h - pad;
    bool ok = true;
    for (size_t i = 0; i < lines.size() && ok; ++i) {
      float size = i == 0 ? base * 1.35f : base;
      FPDF_PAGEOBJECT probe = text(lines[i], 10);
      float l = 0, b = 0, r = 0, t = 0;
      if (probe) {
        FPDFPageObj_GetBounds(probe, &l, &b, &r, &t);
        FPDFPageObj_Destroy(probe);
      }
      float width10 = r - l;
      if (width10 > 0 && width10 * size / 10 > availW) size = availW * 10 / width10;
      y -= i == 0 ? size * 0.95f : base * 1.2f;
      FPDF_PAGEOBJECT obj = text(lines[i], size);
      ok = obj != nullptr;
      if (!ok) break;
      uint8_t grey = i == 0 ? 0 : 40;
      FPDFPageObj_SetFillColor(obj, grey, grey, grey, 255);
      FPDFPageObj_Transform(obj, 1, 0, 0, 1, textLeft, y);
      FPDFPage_InsertObject(page, obj);
    }
    FPDFPageObj_Destroy(master);
    if (!ok || !FPDFPage_GenerateContent(page)) {
      if (error) *error = "cannot create the signature appearance";
      return false;
    }
  }
  *out = doc->saveToMemory(false);
  return !out->empty();
}

struct Writer {
  Bytes buf;
  std::map<int, std::pair<long long, int>> xref;  // obj -> (offset, gen)
  void add(const std::string& s) { buf.insert(buf.end(), s.begin(), s.end()); }
  void add(const char* p, size_t n) { buf.insert(buf.end(), p, p + n); }
  long long pos() const { return static_cast<long long>(buf.size()); }
};

std::string ref(QOH o) { return std::to_string(o.getObjectID()) + " " + std::to_string(o.getGeneration()) + " R"; }

std::string pdfString(const std::string& utf8) { return QOH::newUnicodeString(utf8).unparse(); }

struct SignerFacts {
  std::string subject;
  size_t cmsSize = 0;
};

bool signerFacts(const EpSignApi* api, const SignOptions& o, SignerFacts* f, std::string* error) {
  char err[512] = {0};
  if (!o.certId.empty()) {
    EpCert* certs = nullptr;
    int count = 0;
    if (api->listCerts(&certs, &count, err, sizeof err) == 0) {
      for (int i = 0; i < count; ++i)
        if (certs[i].id && o.certId == certs[i].id) f->subject = certs[i].subject ? certs[i].subject : "";
      api->freeCerts(certs, count);
    }
    return true;  // the key may still be usable; sign() will tell
  }
  // .pfx: a trial signature over a few bytes reads the file, checks the password, and gives
  // the signer's name and the CMS size before anything is written.
  const unsigned char probe[] = "easypdf";
  EpBuffer cms{};
  if (api->sign(nullptr, o.pfxPath.c_str(), o.password.c_str(), probe, sizeof probe, &cms, err, sizeof err) != 0) {
    if (error) *error = err[0] ? err : "signing failed";
    return false;
  }
  EpVerifyInfo info{};
  api->verify(cms.data, cms.size, probe, sizeof probe, &info);
  f->subject = info.signer;
  f->cmsSize = cms.size;
  api->freeBuffer(&cms);
  return true;
}

bool signOnce(const Bytes& in, const SignOptions& o, const EpSignApi* api, const SignerFacts& facts, size_t reserve,
              Bytes* out, size_t* needed, std::string* error) {
  QPDF q;
  q.setSuppressWarnings(true);
  q.processMemoryFile("document", reinterpret_cast<const char*>(in.data()), in.size());
  if (q.isEncrypted()) {
    if (error) *error = "signing encrypted documents is not supported: remove the password, then sign";
    return false;
  }
  // Where the previous revision's cross-reference data starts, and its kind.
  long long sx = findLast(in, in.size(), "startxref");
  long long prev = -1;
  if (sx >= 0) {
    size_t i = size_t(sx) + 9;
    while (i < in.size() && isWs(in[i])) ++i;
    if (i < in.size() && std::isdigit(in[i])) prev = std::atoll(reinterpret_cast<const char*>(in.data()) + i);
  }
  if (prev <= 0 || prev >= static_cast<long long>(in.size())) {
    if (error) *error = "the file has no valid cross-reference table; save a full copy first, then sign that";
    return false;
  }
  size_t xp = size_t(prev);
  while (xp < in.size() && isWs(in[xp])) ++xp;
  const bool classic = in.size() - xp >= 4 && std::memcmp(in.data() + xp, "xref", 4) == 0;
  if (!classic && !(xp < in.size() && std::isdigit(in[xp]))) {
    if (error) *error = "the file's cross-reference table is damaged; save a full copy first, then sign that";
    return false;
  }
  QOH trailer = q.getTrailer();
  QOH root = q.getRoot();
  auto xt = q.getXRefTable();
  int maxOld = 0;
  for (auto& e : xt) maxOld = std::max(maxOld, e.first.getObj());
  long long size = trailer.getKey("/Size").isInteger() ? trailer.getKey("/Size").getIntValue() : 0;
  size = std::max<long long>(size, maxOld + 1);
  auto pages = QPDFPageDocumentHelper(q).getAllPages();
  if (pages.empty()) {
    if (error) *error = "the document has no pages";
    return false;
  }
  const bool seal = o.sealAnnot >= 0;
  const int pageIndex = o.visible || seal ? o.page : 0;
  if (pageIndex < 0 || pageIndex >= int(pages.size())) {
    if (error) *error = "page out of range";
    return false;
  }
  QOH page = pages[size_t(pageIndex)].getObjectHandle();
  if (!page.isIndirect()) {
    if (error) *error = "unusual page tree; save a full copy first, then sign that";
    return false;
  }
  std::vector<QPDFExc> warnings = q.getWarnings();
  if (!warnings.empty()) {
    if (error) *error = "the file is damaged (" + warnings.front().getMessageDetail() + "); save a full copy first";
    return false;
  }

  // q.makeIndirectObject numbers objects after the highest one it knows. New objects must not
  // reuse a number below /Size (a free entry of the original), however large /Size is: a
  // placeholder at /Size - 1 (never written) moves the numbering there in one step. firstNew is
  // the number the next object really gets (higher if the file refers to higher numbers).
  if (size - 1 > maxOld) q.replaceObject(QPDFObjGen(int(size - 1), 0), QOH::newNull());
  const int firstNew = int(q.getObjectCount()) + 1;
  std::set<QPDFObjGen> changed;  // existing objects to rewrite
  std::set<QPDFObjGen> created;  // new objects
  // AcroForm and a unique field name
  QOH acro = root.getKey("/AcroForm");
  if (!acro.isDictionary()) {
    acro = q.makeIndirectObject(QOH::newDictionary());
    root.replaceKey("/AcroForm", acro);
    changed.insert(root.getObjGen());
  }
  QOH fields = acro.getKey("/Fields");
  if (!fields.isArray()) {
    fields = QOH::newArray();
    acro.replaceKey("/Fields", fields);
  }
  std::set<std::string> names;
  {
    std::vector<QOH> todo;
    std::set<QPDFObjGen> seen;
    for (int i = 0; i < fields.getArrayNItems(); ++i) todo.push_back(fields.getArrayItem(i));
    for (size_t n = 0; !todo.empty() && n < kMaxNodes; ++n) {
      QOH f = todo.back();
      todo.pop_back();
      if (!f.isDictionary() || (f.isIndirect() && !seen.insert(f.getObjGen()).second)) continue;
      // The new field is top-level, so only top-level full names can clash: a named field's
      // kids are "parent.kid"; only kids of a nameless field share its level.
      std::string t = str(f.getKey("/T"));
      if (!t.empty()) {
        names.insert(t);
        continue;
      }
      QOH kids = f.getKey("/Kids");
      if (kids.isArray())
        for (int i = 0; i < kids.getArrayNItems(); ++i) todo.push_back(kids.getArrayItem(i));
    }
  }
  std::string fieldName = o.fieldName;
  if (fieldName.empty())
    for (int i = 1; fieldName.empty() || names.count(fieldName); ++i) fieldName = "Signature" + std::to_string(i);
  else if (names.count(fieldName)) {
    if (error) *error = "a field named \"" + fieldName + "\" already exists";
    return false;
  }
  const std::time_t now = std::time(nullptr);
  const std::string date = pdfDateLocal(now);
  const std::string signerName = o.name.empty() ? commonName(facts.subject) : o.name;

  QOH sig = q.makeIndirectObject(QOH::newDictionary());  // written by hand below
  QOH widget = q.makeIndirectObject(QOH::newDictionary());
  created.insert(sig.getObjGen());
  created.insert(widget.getObjGen());
  widget.replaceKey("/Type", QOH::newName("/Annot"));
  widget.replaceKey("/Subtype", QOH::newName("/Widget"));
  widget.replaceKey("/FT", QOH::newName("/Sig"));
  widget.replaceKey("/T", QOH::newUnicodeString(fieldName));
  widget.replaceKey("/V", sig);
  widget.replaceKey("/F", QOH::newInteger(132));  // Print | Locked
  widget.replaceKey("/P", page);
  RectF r = o.visible ? o.rect.normalized() : RectF{};
  // A seal: the stamp annotation whose place, look and position the signature takes.
  QOH annots = page.getKey("/Annots"), stamp;
  if (seal) {
    if (annots.isArray() && o.sealAnnot < annots.getArrayNItems()) stamp = annots.getArrayItem(o.sealAnnot);
    QOH n = stamp.isDictionary() ? stamp.getKey("/AP") : QOH::newNull();
    n = n.isDictionary() ? n.getKey("/N") : QOH::newNull();
    QOH sr = stamp.isDictionary() ? stamp.getKey("/Rect") : QOH::newNull();
    double v4[4] = {0, 0, 0, 0};
    bool good = stamp.isDictionary() && nameOf(stamp, "/Subtype") == "/Stamp" && n.isStream() && n.isIndirect() && sr.isArray() &&
                sr.getArrayNItems() == 4;
    for (int i = 0; good && i < 4; ++i) {
      good = sr.getArrayItem(i).isNumber();
      if (good) v4[i] = sr.getArrayItem(i).getNumericValue();
    }
    r = RectF{float(v4[0]), float(v4[3]), float(v4[2]), float(v4[1])}.normalized();
    if (!good || r.width() < 1 || r.height() < 1) {
      if (error) *error = "the stamp to sign was not found";
      return false;
    }
    QOH ap = QOH::newDictionary();
    ap.replaceKey("/N", n);  // the stamp's own appearance stream, shared, not copied
    widget.replaceKey("/AP", ap);
  }
  QOH rect = QOH::newArray();
  for (double v : {double(r.left), double(r.bottom), double(r.right), double(r.top)})
    rect.appendItem(QOH::newReal(v, 2));
  widget.replaceKey("/Rect", seal ? stamp.getKey("/Rect") : rect);  // a seal: exactly the stamp's

  Bytes apBytes;  // apDoc reads from it
  QPDF apDoc;     // must outlive the writing: copied streams read their data from it
  if (o.visible && !seal) {
    if (r.width() < 4 || r.height() < 4) {
      if (error) *error = "the signature rectangle is too small";
      return false;
    }
    std::vector<std::string> lines = o.appearanceLines;
    if (lines.empty()) {
      lines.push_back(signerName);
      lines.push_back(o.dateLabel + displayDate(date));
      if (!o.reason.empty()) lines.push_back(o.reasonLabel + o.reason);
      if (!o.location.empty()) lines.push_back(o.locationLabel + o.location);
    }
    if (!buildAppearance(r.width(), r.height(), lines, o.imagePath, o.fontFile, &apBytes, error)) return false;
    apDoc.setSuppressWarnings(true);
    apDoc.processMemoryFile("appearance", reinterpret_cast<const char*>(apBytes.data()), apBytes.size());
    auto apPages = QPDFPageDocumentHelper(apDoc).getAllPages();
    if (apPages.empty()) {
      if (error) *error = "cannot create the signature appearance";
      return false;
    }
    QOH form = q.copyForeignObject(apPages[0].getFormXObjectForPage(false));
    QOH bbox = QOH::newArray();
    for (double v : {0.0, 0.0, double(r.width()), double(r.height())}) bbox.appendItem(QOH::newReal(v, 2));
    form.getDict().replaceKey("/BBox", bbox);
    form.getDict().removeKey("/Matrix");
    QOH ap = QOH::newDictionary();
    ap.replaceKey("/N", form);
    widget.replaceKey("/AP", ap);
    collectNew(form, [firstNew](const QPDFObjGen& g) { return g.getObj() >= firstNew; }, &created);
  }
  // page /Annots
  if (seal) {
    // The widget takes the stamp's place (same stacking order); popups of the stamp go with it.
    annots.setArrayItem(o.sealAnnot, widget);
    if (stamp.isIndirect())
      for (int i = annots.getArrayNItems(); i-- > 0;) {
        QOH x = annots.getArrayItem(i);
        if (x.isDictionary() && x.getKey("/Parent").isIndirect() && x.getKey("/Parent").getObjGen() == stamp.getObjGen())
          annots.eraseItem(i);
      }
    changed.insert(annots.isIndirect() ? annots.getObjGen() : page.getObjGen());
  } else if (annots.isArray() && annots.isIndirect()) {
    annots.appendItem(widget);
    changed.insert(annots.getObjGen());
  } else {
    if (!annots.isArray()) {
      annots = QOH::newArray();
      page.replaceKey("/Annots", annots);
    }
    annots.appendItem(widget);
    changed.insert(page.getObjGen());
  }
  // AcroForm /Fields and /SigFlags
  fields.appendItem(widget);
  if (fields.isIndirect()) changed.insert(fields.getObjGen());
  long long flags = acro.getKey("/SigFlags").isInteger() ? acro.getKey("/SigFlags").getIntValue() : 0;
  acro.replaceKey("/SigFlags", QOH::newInteger(flags | 3));
  changed.insert(acro.isIndirect() ? acro.getObjGen() : root.getObjGen());

  // ---- write the update
  Writer w;
  w.buf = in;
  if (!w.buf.empty() && w.buf.back() != '\n' && w.buf.back() != '\r') w.add("\n");
  long long brPos = -1, contentsPos = -1;
  const std::string brPlaceholder = "[0 ********** ********** **********]";
  std::set<QPDFObjGen> all = changed;
  all.insert(created.begin(), created.end());
  for (const QPDFObjGen& og : all) {
    QOH obj = q.getObject(og);
    w.xref[og.getObj()] = {w.pos(), og.getGen()};
    w.add(std::to_string(og.getObj()) + " " + std::to_string(og.getGen()) + " obj\n");
    if (og == sig.getObjGen()) {
      w.add("<< /Type /Sig /Filter /Adobe.PPKLite /SubFilter /adbe.pkcs7.detached /ByteRange ");
      brPos = w.pos();
      w.add(brPlaceholder);
      w.add(" /Contents ");
      contentsPos = w.pos();
      w.add("<");
      w.add(std::string(reserve * 2, '0'));
      w.add(">");
      w.add(" /M " + pdfString(date));
      if (!signerName.empty()) w.add(" /Name " + pdfString(signerName));
      if (!o.reason.empty()) w.add(" /Reason " + pdfString(o.reason));
      if (!o.location.empty()) w.add(" /Location " + pdfString(o.location));
      if (!o.contactInfo.empty()) w.add(" /ContactInfo " + pdfString(o.contactInfo));
      if (!o.sealTemplate.empty() || !o.sealText.empty() || !o.sealUser.empty() || !o.sealHost.empty() || seal ||
          !o.sealId.empty()) {
        w.add(" /EasyPdfSeal <<");
        if (!o.sealTemplate.empty()) w.add(" /Template " + pdfString(o.sealTemplate));
        if (!o.sealText.empty()) w.add(" /Text " + pdfString(o.sealText));
        if (!o.sealUser.empty()) w.add(" /User " + pdfString(o.sealUser));
        if (!o.sealHost.empty()) w.add(" /Host " + pdfString(o.sealHost));
        if (!o.sealId.empty()) w.add(" /Seal " + pdfString(o.sealId));
        if (!o.sealAuthorized.empty()) w.add(" /Authorized " + pdfString(o.sealAuthorized));
        if (!o.sealAuth.empty()) w.add(" /Auth " + pdfString(o.sealAuth));
        w.add(" >>");
      }
      w.add(" /Prop_Build << /App << /Name /EasyPdfEditor >> >> >>");
    } else if (obj.isStream()) {
      std::string data = rawData(obj);
      QOH dict = obj.getDict();
      dict.replaceKey("/Length", QOH::newInteger(static_cast<long long>(data.size())));
      w.add(dict.unparse());
      w.add("\nstream\n");
      w.add(data);
      w.add("\nendstream");
    } else {
      w.add(obj.unparseResolved());
    }
    w.add("\nendobj\n");
  }
  if (!q.getWarnings().empty()) {
    if (error) *error = "the file is damaged; save a full copy first, then sign that";
    return false;
  }
  // cross-reference section of the update
  std::string trailerKeys = " /Root " + ref(root) + " /Prev " + std::to_string(prev);
  if (trailer.getKey("/Info").isIndirect()) trailerKeys += " /Info " + ref(trailer.getKey("/Info"));
  if (trailer.getKey("/ID").isArray()) trailerKeys += " /ID " + trailer.getKey("/ID").unparse();
  long long xrefPos;
  if (classic) {
    xrefPos = w.pos();
    w.add("xref\n");
    for (auto it = w.xref.begin(); it != w.xref.end();) {
      auto run = it;
      int count = 0;
      for (int id = it->first; it != w.xref.end() && it->first == id; ++it, ++id) ++count;
      w.add(std::to_string(run->first) + " " + std::to_string(count) + "\n");
      for (int i = 0; i < count; ++i, ++run) {
        char e[24];
        std::snprintf(e, sizeof e, "%010lld %05d n\r\n", run->second.first, run->second.second);
        w.add(e, 20);
      }
    }
    long long newSize = std::max<long long>(size, w.xref.rbegin()->first + 1);
    w.add("trailer\n<< /Size " + std::to_string(newSize) + trailerKeys + " >>\n");
  } else {
    int xrefId = std::max(int(size), w.xref.rbegin()->first + 1);
    xrefPos = w.pos();
    w.xref[xrefId] = {xrefPos, 0};
    int ob = 4;  // bytes for offsets
    while (ob < 8 && (xrefPos >> (8 * ob)) != 0) ++ob;
    std::string index, data;
    for (auto it = w.xref.begin(); it != w.xref.end();) {
      int start = it->first, count = 0;
      for (int id = start; it != w.xref.end() && it->first == id; ++it, ++id) {
        ++count;
        data += char(1);
        for (int k = ob - 1; k >= 0; --k) data += char((it->second.first >> (8 * k)) & 0xFF);
        data += char((it->second.second >> 8) & 0xFF);
        data += char(it->second.second & 0xFF);
      }
      index += (index.empty() ? "" : " ") + std::to_string(start) + " " + std::to_string(count);
    }
    w.add(std::to_string(xrefId) + " 0 obj\n<< /Type /XRef /Size " + std::to_string(xrefId + 1) + " /Index [" +
          index + "] /W [1 " + std::to_string(ob) + " 2]" + trailerKeys + " /Length " +
          std::to_string(data.size()) + " >>\nstream\n");
    w.add(data);
    w.add("\nendstream\nendobj\n");
  }
  w.add("startxref\n" + std::to_string(xrefPos) + "\n%%EOF\n");

  // ---- byte range, then the signature itself
  const long long a = contentsPos, b = contentsPos + 2 + 2 * static_cast<long long>(reserve);
  const long long c = w.pos() - b;
  std::string br = "[0 " + std::to_string(a) + " " + std::to_string(b) + " " + std::to_string(c);
  br += std::string(brPlaceholder.size() - 1 - br.size(), ' ') + "]";
  std::memcpy(w.buf.data() + brPos, br.data(), br.size());
  Bytes data;
  data.reserve(size_t(a + c));
  data.insert(data.end(), w.buf.begin(), w.buf.begin() + a);
  data.insert(data.end(), w.buf.begin() + b, w.buf.end());
  EpBuffer cms{};
  char err[512] = {0};
  if (api->sign(o.certId.empty() ? nullptr : o.certId.c_str(), o.pfxPath.empty() ? nullptr : o.pfxPath.c_str(),
                o.password.c_str(), data.data(), data.size(), &cms, err, sizeof err) != 0) {
    if (error) *error = err[0] ? err : "signing failed";
    return false;
  }
  if (cms.size > reserve) {
    *needed = cms.size;
    api->freeBuffer(&cms);
    return false;
  }
  static const char hex[] = "0123456789ABCDEF";
  for (size_t i = 0; i < cms.size; ++i) {
    w.buf[size_t(a) + 1 + 2 * i] = uint8_t(hex[cms.data[i] >> 4]);
    w.buf[size_t(a) + 2 + 2 * i] = uint8_t(hex[cms.data[i] & 15]);
  }
  api->freeBuffer(&cms);
  *out = std::move(w.buf);
  return true;
}
}  // namespace

bool signPdf(const Bytes& in, const SignOptions& opt, Bytes* out, std::string* error) {
  if (in.empty()) {
    if (error) *error = "empty document";
    return false;
  }
  if (opt.certId.empty() && opt.pfxPath.empty()) {
    if (error) *error = "no certificate given";
    return false;
  }
  const EpSignApi* api = signApi(error);
  if (!api) return false;
  try {
    SignerFacts facts;
    if (!signerFacts(api, opt, &facts, error)) return false;
    size_t reserve = opt.reserve;
    if (reserve == 0) reserve = facts.cmsSize ? facts.cmsSize + 1024 : 16384;
    size_t needed = 0;
    if (signOnce(in, opt, api, facts, reserve, out, &needed, error)) return true;
    if (needed == 0) return false;
    // The CMS was larger than expected (long certificate chain): once more with room for it.
    size_t bigger = std::max(needed + 4096, reserve * 2);
    needed = 0;
    return signOnce(in, opt, api, facts, bigger, out, &needed, error);
  } catch (QPDFExc& e) {
    if (error)
      *error = e.getErrorCode() == qpdf_e_password
                   ? "signing encrypted documents is not supported: remove the password, then sign"
                   : std::string("qpdf: ") + e.what();
    return false;
  } catch (std::exception& e) {
    if (error) *error = std::string("qpdf: ") + e.what();
    return false;
  }
}

#else  // !EASYPDF_WITH_QPDF
std::vector<SignatureInfo> readSignatures(const Bytes&, std::string* error) {
  if (error) *error = "built without qpdf support";
  return {};
}
bool verifySignatures(const Bytes&, std::vector<SignatureInfo>* sigs, std::string* error) {
  sigs->clear();
  if (error) *error = "built without qpdf support";
  return false;
}
bool signPdf(const Bytes&, const SignOptions&, Bytes*, std::string* error) {
  if (error) *error = "built without qpdf support";
  return false;
}
#endif

// ================================================================ 0.7 key functions
// Wrappers over the plugin's protected-seal key functions (EpSignApi, ABI 2). Kept in their own
// section (merge note: the p8-keys branch may add the same names).
namespace {
const EpSignApi* keyApi(unsigned need, std::string* error) {
  const EpSignApi* api = signApi(error);
  if (!api) return nullptr;
  if (!(sealKeyFunctions() & need)) {
    if (error) *error = "the sign plugin is too old for protected seals";
    return nullptr;
  }
  return api;
}
const char* cstr(const std::string& s) { return s.empty() ? nullptr : s.c_str(); }
// Copies a plugin buffer into *out and wipes and frees it.
void take(const EpSignApi* api, EpBuffer& b, std::vector<uint8_t>* out) {
  out->assign(b.data, b.data + b.size);
  if (b.data) {
    volatile unsigned char* v = b.data;
    for (size_t i = 0; i < b.size; ++i) v[i] = 0;
  }
  api->freeBuffer(&b);
}
bool failed(const char* err, const char* fallback, std::string* error) {
  if (error) *error = err[0] ? err : fallback;
  return false;
}
}  // namespace

void setSignApiForTests(const void* api) { g_testApi = static_cast<const EpSignApi*>(api); }

unsigned sealKeyFunctions() {
  std::string e;
  const EpSignApi* a = signApi(&e);
  if (!a) return 0;
  return (a->certDer ? kSealCertDer : 0u) | (a->encryptTo ? kSealEncryptTo : 0u) | (a->decrypt ? kSealDecrypt : 0u) |
         (a->verifyWith ? kSealVerifyWith : 0u) | (a->createKey ? kSealCreateKey : 0u);
}

bool sealCertDer(const std::string& certId, const std::string& pfxPath, const std::string& password,
                 Bytes* der, std::string* error) {
  const EpSignApi* api = keyApi(kSealCertDer, error);
  if (!api) return false;
  char err[512] = {0};
  EpBuffer b{};
  if (api->certDer(cstr(certId), cstr(pfxPath), password.c_str(), &b, err, sizeof err) != 0)
    return failed(err, "cannot read the certificate", error);
  take(api, b, der);
  return !der->empty() || failed("", "cannot read the certificate", error);
}

bool sealEncryptTo(const Bytes& certDer, const Bytes& in, Bytes* out, std::string* error) {
  const EpSignApi* api = keyApi(kSealEncryptTo, error);
  if (!api) return false;
  char err[512] = {0};
  EpBuffer b{};
  if (api->encryptTo(certDer.data(), certDer.size(), in.data(), in.size(), &b, err, sizeof err) != 0)
    return failed(err, "cannot encrypt to the certificate", error);
  take(api, b, out);
  return true;
}

bool sealDecrypt(const std::string& certId, const std::string& pfxPath, const std::string& password, const Bytes& in,
                 Bytes* out, std::string* error) {
  const EpSignApi* api = keyApi(kSealDecrypt, error);
  if (!api) return false;
  char err[512] = {0};
  EpBuffer b{};
  if (api->decrypt(cstr(certId), cstr(pfxPath), password.c_str(), in.data(), in.size(), &b, err, sizeof err) != 0)
    return failed(err, "the key could not decrypt the seal", error);
  take(api, b, out);
  return true;
}

bool sealSign(const std::string& certId, const std::string& pfxPath, const std::string& password, const Bytes& data,
              Bytes* cms, std::string* error) {
  const EpSignApi* api = signApi(error);
  if (!api) return false;
  char err[512] = {0};
  EpBuffer b{};
  if (api->sign(cstr(certId), cstr(pfxPath), password.c_str(), data.data(), data.size(), &b, err, sizeof err) != 0)
    return failed(err, "signing failed", error);
  take(api, b, cms);
  return true;
}

bool sealVerifyWith(const Bytes& cms, const Bytes& data, const Bytes& certDer, std::string* error) {
  const EpSignApi* api = keyApi(kSealVerifyWith, error);
  if (!api) return false;
  EpVerifyInfo info{};
  if (api->verifyWith(cms.data(), cms.size(), data.data(), data.size(), certDer.data(), certDer.size(), &info) != 0) {
    if (error) *error = info.message[0] ? info.message : "the signature cannot be read";
    return false;
  }
  if (!info.signatureValid && error) *error = info.message[0] ? info.message : "the signature does not match";
  return info.signatureValid != 0;
}

bool sealCreateKey(const std::string& commonName, int where, std::string* certId, bool* onTpm, std::string* error) {
  const EpSignApi* api = keyApi(kSealCreateKey, error);
  if (!api) return false;
  char err[512] = {0}, id[512] = {0};
  int tpm = 0;
  if (api->createKey(commonName.c_str(), where, id, sizeof id, &tpm, err, sizeof err) != 0)
    return failed(err, "cannot create the key", error);
  if (certId) *certId = id;
  if (onTpm) *onTpm = tpm != 0;
  return true;
}

}  // namespace easypdf
