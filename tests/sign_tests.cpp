// Digital signatures: incremental signing, reading, verification (needs the "sign" plugin,
// built into <build>/plugins/sign). Test certificates: tests/data/sign (make-test-certs.sh).
#include <fpdf_signature.h>
#include <fpdfview.h>

#include <chrono>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>

#include "../src/plugin/easypdf_plugin.h"
#include "easypdf/annotprops.h"
#include "easypdf/plugins.h"
#include "easypdf/seallog.h"
#include "fileio.h"
#include "stampvault.h"
#include "easypdf/signature.h"
#include "easypdf/structure.h"
#include "test_support.h"

#if EASYPDF_WITH_QPDF_TEST
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>
#endif
#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#include <ncrypt.h>
#endif

namespace {
std::string dataDir() {
  const char* d = std::getenv("EASYPDF_SIGN_TEST_DATA");
  return d && *d ? d : EASYPDF_SIGN_TEST_DATA;
}
std::string pfx(const char* name) { return dataDir() + "/" + name; }

// Wine's crypt32 cannot import EC keys from a .pfx (its PFX import handles RSA only).
bool underWine() {
#ifdef _WIN32
  HMODULE nt = GetModuleHandleA("ntdll.dll");
  return nt && GetProcAddress(nt, "wine_get_version");
#else
  return false;
#endif
}
const char* ecPfx() { return underWine() ? "alice.p12" : "bob-ec.p12"; }

Bytes baseDoc() {
  auto d = makeTextDoc(2);
  return d->saveToMemory(false);
}

SignOptions alice() {
  SignOptions o;
  o.pfxPath = pfx("alice.p12");
  o.password = "test123";
  o.reason = "Approved";
  o.location = "Edmonton";
  return o;
}

bool contains(const Bytes& b, size_t from, const char* s) {
  size_t n = std::strlen(s);
  for (size_t i = from; i + n <= b.size(); ++i)
    if (std::memcmp(b.data() + i, s, n) == 0) return true;
  return false;
}

// The output must be the input plus an update, parse without warnings in qpdf (every object
// resolved), and open in PDFium with the expected number of signatures.
void checkStructure(const Bytes& in, const Bytes& out, int expectSigs) {
  CHECK(out.size() > in.size());
  if (out.size() <= in.size()) return;
  CHECK(std::memcmp(out.data(), in.data(), in.size()) == 0);
#if EASYPDF_WITH_QPDF_TEST
  try {
    QPDF q;
    q.setSuppressWarnings(true);
    q.processMemoryFile("signed", reinterpret_cast<const char*>(out.data()), out.size());
    for (auto& o : q.getAllObjects()) {
      if (o.isStream()) o.getRawStreamData();
    }
    CHECK(q.getWarnings().empty());
  } catch (std::exception& e) {
    std::cerr << "  qpdf: " << e.what() << "\n";
    CHECK(false);
  }
#endif
  auto d = Document::openMemory(out);
  CHECK(d != nullptr);
  if (d) CHECK(FPDF_GetSignatureCount(d->handle()) == expectSigs);
}

std::vector<SignatureInfo> verify(const Bytes& b) {
  std::vector<SignatureInfo> s;
  std::string err;
  CHECK(verifySignatures(b, &s, &err));
  if (!err.empty()) std::cerr << "  verify: " << err << "\n";
  if (std::getenv("SIGN_TEST_VERBOSE"))
    for (auto& x : s) std::cerr << "  [" << signatureStatusName(x.status) << "] " << x.message << "\n";
  return s;
}
}  // namespace

TEST(sign_plugin_present) {
  CHECK(signPluginAvailable());
  std::string err;
  const EpPlugin* p = loadPlugin("sign", &err);
  CHECK(p != nullptr);
  std::vector<SigningCert> certs;
  CHECK(listSigningCerts(&certs, &err));  // may be empty
  CHECK(commonName("CN=Alice 123, O=Example") == "Alice 123");
  CHECK(commonName("O=Example, CN=Bob") == "Bob");
}

TEST(sign_invisible_and_verify) {
  Bytes in = baseDoc(), out;
  std::string err;
  CHECK(readSignatures(in).empty());
  CHECK(signPdf(in, alice(), &out, &err));
  if (!err.empty()) std::cerr << "  " << err << "\n";
  checkStructure(in, out, 1);
  CHECK(contains(out, in.size(), "/SubFilter /adbe.pkcs7.detached"));
  CHECK(contains(out, in.size(), "\nxref\n"));  // classic table, like the original
  auto s = verify(out);
  CHECK(s.size() == 1);
  if (s.size() != 1) return;
  CHECK(s[0].status == SignatureStatus::Valid);
  CHECK(s[0].signatureValid && s[0].certTrusted && !s[0].certExpired);
  CHECK(s[0].signer.find("CN=Alice 123") == 0);
  CHECK(s[0].reason == "Approved" && s[0].location == "Edmonton");
  CHECK(s[0].name == "Alice 123");
  CHECK(s[0].fieldName == "Signature1");
  CHECK(s[0].byteRangeValid && s[0].coversWholeFile && s[0].coversRevision);
  CHECK(s[0].revision == 2 && s[0].revisions == 2);
  CHECK(!s[0].visible && s[0].page == 0);
  CHECK(s[0].time.rfind("D:", 0) == 0);
  CHECK(!s[0].signingTime.empty());
}

TEST(sign_tamper_one_byte) {
  Bytes in = baseDoc(), out;
  CHECK(signPdf(in, alice(), &out));
  auto s = readSignatures(out);
  if (s.size() != 1) {
    CHECK(false);
    return;
  }
  // one byte of a stream in the original revision (first signed range)
  Bytes bad = out;
  size_t at = 0;
  for (size_t i = 0; i + 7 < in.size() && !at; ++i)
    if (std::memcmp(bad.data() + i, "stream", 6) == 0 && (bad[i + 6] == '\n' || bad[i + 6] == '\r')) at = i + 12;
  CHECK(at > 0 && at < size_t(s[0].byteRange[1]));
  bad[at] ^= 0x01;
  auto v = verify(bad);
  CHECK(v.size() == 1 && v[0].status == SignatureStatus::Invalid);
  // one byte of the signature dictionary after /Contents (second signed range)
  Bytes bad2 = out;
  at = 0;
  for (size_t i = in.size(); i + 8 < bad2.size() && !at; ++i)
    if (std::memcmp(bad2.data() + i, "Approved", 8) == 0) at = i;
  CHECK(at > size_t(s[0].byteRange[2]));
  bad2[at] = 'B';
  v = verify(bad2);
  CHECK(v.size() == 1 && v[0].status == SignatureStatus::Invalid);
  // a byte inside /Contents breaks the CMS
  Bytes bad3 = out;
  size_t a = size_t(s[0].byteRange[1]) + 40;
  bad3[a] = bad3[a] == '0' ? '1' : '0';
  v = verify(bad3);
  CHECK(v.size() == 1 && v[0].status == SignatureStatus::Invalid);
}

TEST(sign_twice_first_stays_valid) {
  Bytes in = baseDoc(), one, two;
  CHECK(signPdf(in, alice(), &one));
  SignOptions o;
  o.pfxPath = pfx(ecPfx());
  o.password = "test123";
  o.visible = true;
  o.page = 1;
  o.rect = RectF{300, 200, 500, 140};
  o.reason = "Second";
  std::string err;
  CHECK(signPdf(one, o, &two, &err));
  if (!err.empty()) std::cerr << "  " << err << "\n";
  checkStructure(one, two, 2);
  auto s = verify(two);
  CHECK(s.size() == 2);
  if (s.size() != 2) return;
  CHECK(s[0].status == SignatureStatus::Valid);
  CHECK(s[0].laterChanges == LaterChanges::Signatures);
  CHECK(!s[0].coversWholeFile && s[0].revision == 2 && s[0].revisions == 3);
  CHECK(s[1].status == SignatureStatus::Valid);
  CHECK(s[1].fieldName == "Signature2" && s[1].visible && s[1].page == 1);
  CHECK(s[1].signer.find(underWine() ? "CN=Alice 123" : "CN=Bob 456") == 0);
  CHECK(std::abs(s[1].rect.left - 300) < 0.5f && std::abs(s[1].rect.top - 200) < 0.5f);
  // the visible appearance is drawn on page 2
  auto d = Document::openMemory(two);
  CHECK(d && d->annotations(1).size() == 1);
}

TEST(sign_visible_with_image_and_cjk) {
  Bytes in = baseDoc(), out;
  SignOptions o = alice();
  o.visible = true;
  o.page = 0;
  o.rect = RectF{72, 160, 272, 100};
  for (const char* font : {"/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
                           "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
                           "C:/Windows/Fonts/simhei.ttf"}) {
    if (FILE* f = std::fopen(font, "rb")) {
      std::fclose(f);
      o.fontFile = font;
      o.reason = "同意 Hello World";
      break;
    }
  }
  // a small picture: the test certificate folder has none, so draw one
  Image img;
  img.width = 40;
  img.height = 20;
  img.stride = 160;
  img.pixels.assign(160 * 20, 0);
  for (size_t i = 0; i < img.pixels.size(); i += 4) img.pixels[i + 2] = 200, img.pixels[i + 3] = 255;
  std::string png = "sign_test_image.png";
  CHECK(img.savePng(png));
  o.imagePath = png;
  std::string err;
  bool ok = signPdf(in, o, &out, &err);
  CHECK(ok);
  if (!err.empty()) std::cerr << "  " << err << "\n";
  std::remove(png.c_str());
  if (!ok) return;
  checkStructure(in, out, 1);
  auto s = verify(out);
  CHECK(s.size() == 1 && s[0].status == SignatureStatus::Valid && s[0].visible);
  CHECK(s.size() == 1 && s[0].reason == o.reason);
  // the appearance shows up when rendered: red pixels from the picture inside the box
  auto d = Document::openMemory(out);
  if (d) {
    Image r = d->renderPage(0, 1.0f);
    int red = 0;
    for (int y = 792 - 160; y < 792 - 100; ++y)
      for (int x = 72; x < 272; ++x) {
        const uint8_t* px = r.pixels.data() + size_t(y) * r.stride + size_t(x) * 4;
        if (px[2] > 150 && px[1] < 80 && px[0] < 80) ++red;
      }
    CHECK(red > 100);
  }
}

TEST(sign_object_streams_xref_stream) {
#if EASYPDF_WITH_QPDF_TEST
  auto d = makeTextDoc(3);
  Document::WriteOptions w;
  w.optimize = true;  // object streams + cross-reference stream
  std::string path = "sign_objstm.pdf";
  CHECK(d->saveWithQpdf(path, w));
  Bytes in, out;
  {
    FILE* f = std::fopen(path.c_str(), "rb");
    CHECK(f != nullptr);
    if (!f) return;
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) in.insert(in.end(), buf, buf + n);
    std::fclose(f);
  }
  std::remove(path.c_str());
  CHECK(contains(in, 0, "/ObjStm"));
  std::string err;
  CHECK(signPdf(in, alice(), &out, &err));
  if (!err.empty()) std::cerr << "  " << err << "\n";
  checkStructure(in, out, 1);
  CHECK(contains(out, in.size(), "/Type /XRef"));      // update uses an xref stream too
  CHECK(!contains(out, in.size(), "\nxref\n"));
  auto s = verify(out);
  CHECK(s.size() == 1 && s[0].status == SignatureStatus::Valid);
  // and a second signature on top
  Bytes two;
  CHECK(signPdf(out, alice(), &two));
  checkStructure(out, two, 2);
  s = verify(two);
  CHECK(s.size() == 2 && s[0].status == SignatureStatus::Valid && s[1].status == SignatureStatus::Valid);

  // linearized input
  w.linearize = true;
  CHECK(d->saveWithQpdf(path, w));
  in.clear();
  FILE* f = std::fopen(path.c_str(), "rb");
  if (f) {
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) in.insert(in.end(), buf, buf + n);
    std::fclose(f);
  }
  std::remove(path.c_str());
  CHECK(contains(in, 0, "/Linearized"));
  CHECK(signPdf(in, alice(), &out, &err));
  checkStructure(in, out, 1);
  s = verify(out);
  CHECK(s.size() == 1 && s[0].status == SignatureStatus::Valid && s[0].revision == 1 && s[0].revisions == 1);
#endif
}

TEST(sign_after_incremental_updates) {
  // original + an incremental update made by PDFium
  auto d = makeTextDoc(1);
  Bytes base = d->saveToMemory(false);
  auto d2 = Document::openMemory(base);
  CHECK(d2->addNote(0, {100, 100}, "Hello World note"));
  Bytes in = d2->saveToMemory(true);
  CHECK(in.size() > base.size() && std::memcmp(in.data(), base.data(), base.size()) == 0);
  Bytes out;
  std::string err;
  CHECK(signPdf(in, alice(), &out, &err));
  if (!err.empty()) std::cerr << "  " << err << "\n";
  checkStructure(in, out, 1);
  auto s = verify(out);
  CHECK(s.size() == 1 && s[0].status == SignatureStatus::Valid);
  CHECK(s.size() == 1 && s[0].revision == s[0].revisions && s[0].revisions >= 3);
}

TEST(sign_then_modify_detected) {
  Bytes in = baseDoc(), out;
  CHECK(signPdf(in, alice(), &out));
  // someone edits the page afterwards with an incremental update
  auto d = Document::openMemory(out);
  CHECK(d->addText(0, {72, 400}, "Added later", 18, {255, 0, 0, 255}));
  Bytes changed = d->saveToMemory(true);
  CHECK(changed.size() > out.size() && std::memcmp(changed.data(), out.data(), out.size()) == 0);
  auto s = verify(changed);
  CHECK(s.size() == 1);
  if (s.size() != 1) return;
  if (s[0].status != SignatureStatus::ModifiedAfterSigning)
    std::cerr << "  status " << signatureStatusName(s[0].status) << ": " << s[0].message << " / " << s[0].changes << "\n";
  CHECK(s[0].signatureValid);
  CHECK(s[0].laterChanges == LaterChanges::Other);
  CHECK(s[0].status == SignatureStatus::ModifiedAfterSigning);
  CHECK(!s[0].changes.empty());
  // a full rewrite drops the byte range: the signature no longer matches
  Bytes rewritten = d->saveToMemory(false);
  s = verify(rewritten);
  CHECK(s.size() == 1 && s[0].status != SignatureStatus::Valid);
}

TEST(sign_pfx_errors) {
  Bytes in = baseDoc(), out;
  SignOptions o = alice();
  o.password = "wrong";
  std::string err;
  CHECK(!signPdf(in, o, &out, &err));
  CHECK(err.find("password") != std::string::npos);
  o.pfxPath = pfx("missing.p12");
  err.clear();
  CHECK(!signPdf(in, o, &out, &err));
  CHECK(!err.empty());
  // legacy (RC2/3DES) and ECDSA files sign fine
  for (const char* f : {"alice-legacy.p12", ecPfx()}) {
    o.pfxPath = pfx(f);
    o.password = "test123";
    err.clear();
    CHECK(signPdf(in, o, &out, &err));
    if (!err.empty()) std::cerr << "  " << f << ": " << err << "\n";
    auto s = verify(out);
    CHECK(s.size() == 1 && s[0].status == SignatureStatus::Valid);
  }
  // a self-signed certificate: the signature is fine, the signer unknown
  o.pfxPath = pfx("self.p12");
  CHECK(signPdf(in, o, &out));
  auto s = verify(out);
  CHECK(s.size() == 1 && s[0].status == SignatureStatus::UnknownSigner && s[0].signatureValid);
}

TEST(sign_refuses_encrypted) {
#if EASYPDF_WITH_QPDF_TEST
  auto d = makeTextDoc(1);
  Document::WriteOptions w;
  w.encrypt = true;
  w.userPassword = "";
  w.ownerPassword = "owner";
  std::string path = "sign_enc.pdf";
  CHECK(d->saveWithQpdf(path, w));
  Bytes in, out;
  FILE* f = std::fopen(path.c_str(), "rb");
  if (f) {
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) in.insert(in.end(), buf, buf + n);
    std::fclose(f);
  }
  std::remove(path.c_str());
  std::string err;
  CHECK(!signPdf(in, alice(), &out, &err));
  CHECK(err.find("encrypted") != std::string::npos);
  // with an open password too
  w.userPassword = "pw1";
  CHECK(d->saveWithQpdf(path, w));
  in.clear();
  if (FILE* g = std::fopen(path.c_str(), "rb")) {
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, g)) > 0) in.insert(in.end(), buf, buf + n);
    std::fclose(g);
  }
  std::remove(path.c_str());
  err.clear();
  CHECK(!signPdf(in, alice(), &out, &err));
  CHECK(err.find("encrypted") != std::string::npos);
#endif
}

TEST(sign_forged_byte_range) {
  Bytes in = baseDoc(), out;
  CHECK(signPdf(in, alice(), &out));
  auto s = readSignatures(out);
  if (s.size() != 1) {
    CHECK(false);
    return;
  }
  // shift the byte range by rewriting its digits: the gap no longer matches /Contents
  std::string br = "/ByteRange [0 " + std::to_string(s[0].byteRange[1]);
  for (size_t i = 0; i + br.size() < out.size(); ++i)
    if (std::memcmp(out.data() + i, br.data(), br.size()) == 0) {
      out[i + br.size() - 1] = out[i + br.size() - 1] == '9' ? '8' : out[i + br.size() - 1] + 1;
      break;
    }
  auto v = verify(out);
  CHECK(v.size() == 1 && v[0].status == SignatureStatus::Invalid && !v[0].byteRangeValid);
}

// A hostile form: a 20000-level /Kids chain. Signing and reading must stay linear and bounded.
TEST(sign_deep_field_tree) {
  const int depth = 20000;
  std::vector<std::string> objs = {
      "<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [4 0 R] >> >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>"};
  for (int i = 0; i < depth; ++i)
    objs.push_back("<< /T (f" + std::to_string(i) + ")" +
                   (i + 1 < depth ? " /Kids [" + std::to_string(i + 5) + " 0 R]" : std::string()) + " >>");
  std::string pdf = buildPdf(objs);
  Bytes in(pdf.begin(), pdf.end()), out;
  auto t0 = std::chrono::steady_clock::now();
  std::string err;
  CHECK(signPdf(in, alice(), &out, &err));
  if (!err.empty()) std::cerr << "  " << err << "\n";
  auto s = verify(out);
  double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  CHECK(s.size() == 1 && s[0].status == SignatureStatus::Valid && s[0].fieldName == "Signature1");
  CHECK(ms < 3000);
}

// A hybrid file (PDF 1.5): a classic xref table whose trailer points with /XRefStm to a
// cross-reference stream for an object that lives in an object stream.
TEST(sign_hybrid_xref) {
  std::string out = "%PDF-1.5\n";
  std::vector<size_t> off(7, 0);
  auto obj = [&](int n, const std::string& body) {
    off[size_t(n)] = out.size();
    out += std::to_string(n) + " 0 obj\n" + body + "\nendobj\n";
  };
  obj(1, "<< /Type /Catalog /Pages 2 0 R /Extra 5 0 R >>");
  obj(2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
  obj(3, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] >>");
  std::string objstm = "5 0 << /Note (Hello World) >>";
  obj(4, "<< /Type /ObjStm /N 1 /First 4 /Length " + std::to_string(objstm.size()) + " >>\nstream\n" + objstm +
             "\nendstream");
  std::string xs("\x02\x00\x04\x00", 4);
  obj(6, "<< /Type /XRef /Size 7 /W [1 2 1] /Index [5 1] /Length 4 >>\nstream\n" + xs + "\nendstream");
  size_t xref = out.size();
  out += "xref\n0 7\n0000000000 65535 f \n";
  for (int n = 1; n <= 6; ++n) {
    char buf[32];
    if (n == 5)
      std::snprintf(buf, sizeof buf, "0000000000 00001 f \n");
    else
      std::snprintf(buf, sizeof buf, "%010zu 00000 n \n", off[size_t(n)]);
    out += buf;
  }
  out += "trailer\n<< /Size 7 /Root 1 0 R /XRefStm " + std::to_string(off[6]) + " >>\nstartxref\n" +
         std::to_string(xref) + "\n%%EOF\n";
  Bytes in(out.begin(), out.end()), signedPdf;
  std::string err;
  CHECK(signPdf(in, alice(), &signedPdf, &err));
  if (!err.empty()) std::cerr << "  " << err << "\n";
  checkStructure(in, signedPdf, 1);
  CHECK(contains(signedPdf, in.size(), "\nxref\n"));  // the update follows the table form
  auto v = verify(signedPdf);
  CHECK(v.size() == 1 && v[0].status == SignatureStatus::Valid);
#if EASYPDF_WITH_QPDF_TEST
  QPDF q;  // the object in the object stream is still found through the old /XRefStm
  q.setSuppressWarnings(true);
  q.processMemoryFile("h", reinterpret_cast<const char*>(signedPdf.data()), signedPdf.size());
  CHECK(q.getRoot().getKey("/Extra").getKey("/Note").getUTF8Value() == "Hello World");
#endif
}

// ---------------------------------------------------------------- later changes (review fixes)
#if EASYPDF_WITH_QPDF_TEST
namespace {
// Facts about a file that a hand-written incremental update needs.
struct FileFacts {
  int size = 0;
  std::string root, acroForm, page0Ref, page0;  // references "n 0 R", page 0's dictionary
  std::string rootDict, acroDict;
  std::string widget;                           // first /Annots entry of page 0
};
FileFacts facts(const Bytes& b) {
  FileFacts f;
  QPDF q;
  q.setSuppressWarnings(true);
  q.processMemoryFile("f", reinterpret_cast<const char*>(b.data()), b.size());
  f.size = int(q.getTrailer().getKey("/Size").getIntValue());
  f.root = q.getTrailer().getKey("/Root").unparse();
  f.acroForm = q.getRoot().getKey("/AcroForm").unparse();
  f.rootDict = q.getRoot().unparseResolved();
  f.acroDict = q.getRoot().getKey("/AcroForm").unparseResolved();
  QPDFObjectHandle p = QPDFPageDocumentHelper(q).getAllPages().at(0).getObjectHandle();
  f.page0Ref = p.unparse();
  f.page0 = p.unparseResolved();  // its own dictionary; references in it stay references
  QPDFObjectHandle a = p.getKey("/Annots");
  if (a.isArray() && a.getArrayNItems() > 0) f.widget = a.getArrayItem(0).unparse();
  return f;
}

// Page 0's dictionary with `ref` appended to its /Annots array.
std::string withAnnot(const FileFacts& f, const std::string& ref) {
  std::string d = f.page0;
  size_t at = d.find("/Annots [");
  if (at == std::string::npos) return d.substr(0, d.size() - 2) + " /Annots [ " + ref + " ] >>";
  at = d.find(']', at);
  return d.substr(0, at) + ref + " " + d.substr(at);
}

// The AcroForm dictionary with `ref` appended to /Fields.
std::string withField(const FileFacts& f, const std::string& ref) {
  std::string d = f.acroDict;
  size_t at = d.find(']', d.find("/Fields ["));
  return d.substr(0, at) + ref + " " + d.substr(at);
}

// Appends a hand-written incremental update (classic cross-reference table).
Bytes appendUpdate(const Bytes& in, const std::vector<std::pair<int, std::string>>& objs, const std::string& root,
                   int size) {
  std::string s(in.begin(), in.end());
  size_t sx = s.rfind("startxref");
  long long prev = std::atoll(s.c_str() + sx + 9);
  if (s.back() != '\n') s += "\n";
  std::vector<std::pair<int, size_t>> offs;
  for (auto& [n, body] : objs) {
    offs.push_back({n, s.size()});
    s += std::to_string(n) + " 0 obj\n" + body + "\nendobj\n";
  }
  size_t xref = s.size();
  s += "xref\n";
  for (auto& [n, off] : offs) {
    char e[32];
    std::snprintf(e, sizeof e, "%010zu 00000 n \n", off);
    s += std::to_string(n) + " 1\n" + e;
  }
  s += "trailer\n<< /Size " + std::to_string(size) + " /Root " + root + " /Prev " + std::to_string(prev) +
       " >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
  return Bytes(s.begin(), s.end());
}

std::string ref(int n) { return std::to_string(n) + " 0 R"; }

const SignatureInfo* byName(const std::vector<SignatureInfo>& v, const char* name) {
  for (auto& s : v)
    if (s.fieldName == name) return &s;
  return nullptr;
}

void expectModified(const Bytes& b, const char* what) {
  auto s = verify(b);
  const SignatureInfo* x = byName(s, "Signature1");
  CHECK(x != nullptr);
  if (!x) return;
  if (x->status != SignatureStatus::ModifiedAfterSigning)
    std::cerr << "  " << what << ": status " << signatureStatusName(x->status) << " / " << x->changes << "\n";
  CHECK(x->signatureValid);
  CHECK(x->laterChanges == LaterChanges::Other);
  CHECK(x->status == SignatureStatus::ModifiedAfterSigning);
  CHECK(!x->changes.empty());
}
}  // namespace

// A later update points the trailer at a new catalog (new page tree), keeping the old form.
TEST(sign_later_root_swap) {
  Bytes in = baseDoc(), out;
  CHECK(signPdf(in, alice(), &out));
  FileFacts f = facts(out);
  const int n = f.size;
  std::string content = "BT /F1 24 Tf 72 700 Td (Hello World) Tj ET";
  Bytes evil = appendUpdate(
      out,
      {{n, "<< /Type /Catalog /Pages " + ref(n + 1) + " /AcroForm " + f.acroForm + " >>"},
       {n + 1, "<< /Type /Pages /Kids [" + ref(n + 2) + "] /Count 1 >>"},
       {n + 2, "<< /Type /Page /Parent " + ref(n + 1) + " /MediaBox [0 0 612 792] /Contents " + ref(n + 3) + " >>"},
       {n + 3, "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream"}},
      ref(n), n + 4);
  expectModified(evil, "root swap");
  auto s = verify(evil);
  CHECK(s.size() == 1 && s[0].changes.find("catalog") != std::string::npos);
}

// New annotations that are not signatures: a PDFium note, and one written by hand.
TEST(sign_later_plain_annotation) {
  Bytes in = baseDoc(), out;
  CHECK(signPdf(in, alice(), &out));
  auto d = Document::openMemory(out);
  CHECK(d && d->addNote(0, {100, 100}, "Hello World note"));
  if (d) expectModified(d->saveToMemory(true), "note");
  FileFacts f = facts(out);
  const int n = f.size;
  std::string ap = "1 0 0 rg 0 0 200 50 re f";
  Bytes evil = appendUpdate(
      out,
      {{n, "<< /Type /Annot /Subtype /FreeText /Rect [72 600 272 650] /F 4 /DA (/Helv 12 Tf 0 g) /AP << /N " +
               ref(n + 1) + " >> >>"},
       {n + 1, "<< /Type /XObject /Subtype /Form /BBox [0 0 200 50] /Length " + std::to_string(ap.size()) +
                   " >>\nstream\n" + ap + "\nendstream"},
       {std::atoi(f.page0Ref.c_str()), withAnnot(f, ref(n))}},
      f.root, n + 2);
  expectModified(evil, "free text");
}

// The "evil annotation": an annotation whose /Parent is the signed signature field, so that
// /FT /Sig is inherited. Neither a free-text annotation nor a widget without its own /FT /Sig
// may pass as a signature.
TEST(sign_later_annotation_via_parent) {
  Bytes in = baseDoc(), out;
  CHECK(signPdf(in, alice(), &out));
  FileFacts f = facts(out);
  CHECK(!f.widget.empty());
  const int n = f.size;
  std::string ap = "1 0 0 rg 0 0 200 50 re f";
  std::string form = "<< /Type /XObject /Subtype /Form /BBox [0 0 200 50] /Length " + std::to_string(ap.size()) +
                     " >>\nstream\n" + ap + "\nendstream";
  for (const char* subtype : {"/FreeText", "/Widget"}) {
    Bytes evil = appendUpdate(out,
                              {{n, std::string("<< /Type /Annot /Subtype ") + subtype + " /Parent " + f.widget +
                                       " /Rect [72 600 272 650] /F 4 /AP << /N " + ref(n + 1) + " >> >>"},
                               {n + 1, form},
                               {std::atoi(f.page0Ref.c_str()), withAnnot(f, ref(n))}},
                              f.root, n + 2);
    expectModified(evil, subtype);
  }
  // a widget with its own /FT /Sig but hung under the signed field
  Bytes evil = appendUpdate(out,
                            {{n, "<< /Type /Annot /Subtype /Widget /FT /Sig /Parent " + f.widget +
                                     " /Rect [72 600 272 650] /F 4 /AP << /N " + ref(n + 1) + " >> >>"},
                             {n + 1, form},
                             {std::atoi(f.page0Ref.c_str()), withAnnot(f, ref(n))}},
                            f.root, n + 2);
  expectModified(evil, "kid widget");
  // the same widget as a field of its own, with a signature value, is a signature being added:
  // allowed (the new signature itself is listed and checked on its own)
  std::string sigDict = "<< /Type /Sig /Filter /Adobe.PPKLite /SubFilter /adbe.pkcs7.detached "
                        "/ByteRange [0 10 20 30] /Contents <00> >>";
  Bytes fine = appendUpdate(out,
                            {{n, "<< /Type /Annot /Subtype /Widget /FT /Sig /T (Signature9) /V " + ref(n + 2) +
                                     " /Rect [72 600 272 650] /F 4 /AP << /N " + ref(n + 1) + " >> >>"},
                             {n + 1, form},
                             {n + 2, sigDict},
                             {std::atoi(f.page0Ref.c_str()), withAnnot(f, ref(n))},
                             {std::atoi(f.acroForm.c_str()), withField(f, ref(n))}},
                            f.root, n + 3);
  auto s = verify(fine);
  const SignatureInfo* x = byName(s, "Signature1");
  CHECK(s.size() == 2 && x && x->status == SignatureStatus::Valid && x->laterChanges == LaterChanges::Signatures);
  const SignatureInfo* y = byName(s, "Signature9");
  CHECK(y && y->status == SignatureStatus::Invalid);
  // the same signed widget on the page but not in the form would not be listed: not accepted
  Bytes hidden = appendUpdate(out,
                              {{n, "<< /Type /Annot /Subtype /Widget /FT /Sig /T (Signature9) /V " + ref(n + 2) +
                                       " /Rect [72 600 272 650] /F 4 /AP << /N " + ref(n + 1) + " >> >>"},
                               {n + 1, form},
                               {n + 2, sigDict},
                               {std::atoi(f.page0Ref.c_str()), withAnnot(f, ref(n))}},
                              f.root, n + 3);
  expectModified(hidden, "widget outside the form");
  // without a value it is an empty signature field drawn over the page: not accepted
  Bytes empty = appendUpdate(out,
                             {{n, "<< /Type /Annot /Subtype /Widget /FT /Sig /T (Signature9) "
                                  "/Rect [72 600 272 650] /F 4 /AP << /N " + ref(n + 1) + " >> >>"},
                              {n + 1, form},
                              {std::atoi(f.page0Ref.c_str()), withAnnot(f, ref(n))}},
                             f.root, n + 2);
  expectModified(empty, "empty field with appearance");
}

// The page draws an XObject that the signed revision does not define; a later update defines
// it as a signature appearance. The page's look changed, so this is a modification.
TEST(sign_later_dangling_reference_filled) {
  std::string content = "q /X Do Q";
  std::string pdf = buildPdf({"<< /Type /Catalog /Pages 2 0 R >>", "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
                              "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Contents 4 0 R "
                              "/Resources 5 0 R >>",
                              stream("", content), "<< /XObject << /X 900 0 R >> >>"});
  Bytes in(pdf.begin(), pdf.end()), out;
  std::string err;
  CHECK(signPdf(in, alice(), &out, &err));
  if (!err.empty()) std::cerr << "  " << err << "\n";
  auto s = verify(out);
  CHECK(s.size() == 1 && s[0].status == SignatureStatus::Valid);
  FileFacts f = facts(out);
  const int n = f.size;
  std::string ap = "1 0 0 rg 0 0 612 792 re f";
  Bytes evil = appendUpdate(
      out,
      {{n, "<< /Type /Annot /Subtype /Widget /FT /Sig /T (Signature9) /V " + ref(n + 1) +
               " /Rect [0 0 0 0] /F 4 /AP << /N 900 0 R >> >>"},
       {n + 1, "<< /Type /Sig /Filter /Adobe.PPKLite /SubFilter /adbe.pkcs7.detached /ByteRange [0 10 20 30] "
               "/Contents <00> >>"},
       {900, "<< /Type /XObject /Subtype /Form /BBox [0 0 612 792] /Length " + std::to_string(ap.size()) +
                 " >>\nstream\n" + ap + "\nendstream"},
       {std::atoi(f.page0Ref.c_str()), withAnnot(f, ref(n))},
       {std::atoi(f.acroForm.c_str()), withField(f, ref(n))}},
      f.root, std::max(901, n + 2));
  expectModified(evil, "dangling reference");
}

// A form with an empty signature field: another tool signs that field later (its /V and /AP
// change). The first signature stays valid.
TEST(sign_later_existing_field_signed) {
  std::string pdf = buildPdf({"<< /Type /Catalog /Pages 2 0 R /AcroForm << /Fields [4 0 R] >> >>",
                              "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
                              "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Annots [4 0 R] >>",
                              "<< /Type /Annot /Subtype /Widget /FT /Sig /T (Empty) /Rect [300 100 500 150] "
                              "/P 3 0 R /F 4 >>"});
  Bytes in(pdf.begin(), pdf.end()), out;
  CHECK(signPdf(in, alice(), &out));
  FileFacts f = facts(out);
  const int n = f.size;
  std::string ap = "0 0 1 rg 0 0 200 50 re f";
  Bytes later = appendUpdate(
      out,
      {{4, "<< /Type /Annot /Subtype /Widget /FT /Sig /T (Empty) /Rect [300 100 500 150] /P 3 0 R /F 4 /V " +
               ref(n) + " /AP << /N " + ref(n + 1) + " >> >>"},
       {n, "<< /Type /Sig /Filter /Adobe.PPKLite /SubFilter /adbe.pkcs7.detached /ByteRange [0 10 20 30] "
           "/Contents <00> >>"},
       {n + 1, "<< /Type /XObject /Subtype /Form /BBox [0 0 200 50] /Length " + std::to_string(ap.size()) +
                   " >>\nstream\n" + ap + "\nendstream"}},
      f.root, n + 2);
  auto s = verify(later);
  const SignatureInfo* x = byName(s, "Signature1");
  CHECK(x && x->status == SignatureStatus::Valid && x->laterChanges == LaterChanges::Signatures);
  if (x && x->status != SignatureStatus::Valid) std::cerr << "  " << x->changes << "\n";
  // but the same field getting a new rectangle is not a signature
  Bytes moved = appendUpdate(
      out,
      {{4, "<< /Type /Annot /Subtype /Widget /FT /Sig /T (Empty) /Rect [0 0 612 792] /P 3 0 R /F 4 /V " + ref(n) +
               " /AP << /N " + ref(n + 1) + " >> >>"},
       {n, "<< /Type /Sig /Filter /Adobe.PPKLite /SubFilter /adbe.pkcs7.detached /ByteRange [0 10 20 30] "
           "/Contents <00> >>"},
       {n + 1, "<< /Type /XObject /Subtype /Form /BBox [0 0 200 50] /Length " + std::to_string(ap.size()) +
                   " >>\nstream\n" + ap + "\nendstream"}},
      f.root, n + 2);
  expectModified(moved, "moved field");
}

// Validation data (DSS) added after signing, as long-term validation tools do: allowed. The
// same update changing the catalog's /OpenAction is not.
TEST(sign_later_dss) {
  Bytes in = baseDoc(), out;
  CHECK(signPdf(in, alice(), &out));
  FileFacts f = facts(out);
  const int n = f.size, rootId = std::atoi(f.root.c_str());
  std::string cert = "Hello World certificate bytes";
  std::string root = f.rootDict.substr(0, f.rootDict.size() - 2) + " /DSS " + ref(n) + " >>";
  std::vector<std::pair<int, std::string>> objs = {
      {rootId, root},
      {n, "<< /Certs [" + ref(n + 1) + "] /VRI << >> >>"},
      {n + 1, "<< /Length " + std::to_string(cert.size()) + " >>\nstream\n" + cert + "\nendstream"}};
  auto s = verify(appendUpdate(out, objs, f.root, n + 2));
  CHECK(s.size() == 1 && s[0].status == SignatureStatus::Valid && s[0].laterChanges == LaterChanges::Signatures);
  if (s.size() == 1 && s[0].status != SignatureStatus::Valid) std::cerr << "  " << s[0].changes << "\n";
  objs[0].second = root.substr(0, root.size() - 2) + " /OpenAction [" + f.page0Ref + " /Fit] >>";
  expectModified(appendUpdate(out, objs, f.root, n + 2), "open action");
}

// A trailer /Size far above the objects in use: the appearance's objects (fonts, image) must
// still be written, and the signature must verify.
TEST(sign_visible_large_trailer_size) {
  auto d = makeTextDoc(1);
  Bytes base = d->saveToMemory(false);
  std::string s(base.begin(), base.end());
  size_t at = s.rfind("/Size ");
  CHECK(at != std::string::npos);
  if (at == std::string::npos) return;
  size_t e = at + 6;
  while (e < s.size() && std::isdigit(static_cast<unsigned char>(s[e]))) ++e;
  s.replace(at, e - at, "/Size 500000");
  // a free entry for the highest number keeps the table consistent (qpdf counts free entries);
  // the startxref offset is unchanged (the table starts where it did)
  size_t tr = s.rfind("trailer");
  CHECK(tr != std::string::npos && tr < at);
  s.insert(tr, "499999 1\n0000000000 00001 f \n");
  Bytes in(s.begin(), s.end()), out;
  SignOptions o = alice();
  o.visible = true;
  o.rect = RectF{72, 160, 272, 100};
  Image img;
  img.width = 40;
  img.height = 20;
  img.stride = 160;
  img.pixels.assign(160 * 20, 0);
  for (size_t i = 0; i < img.pixels.size(); i += 4) img.pixels[i + 2] = 200, img.pixels[i + 3] = 255;
  std::string png = "sign_test_size.png";
  CHECK(img.savePng(png));
  o.imagePath = png;
  auto t0 = std::chrono::steady_clock::now();
  std::string err;
  bool ok = signPdf(in, o, &out, &err);
  double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  std::remove(png.c_str());
  CHECK(ok);
  if (!err.empty()) std::cerr << "  " << err << "\n";
  if (!ok) return;
  CHECK(ms < 2000);
  checkStructure(in, out, 1);
  // every resource of the appearance resolves to a written object
  QPDF q;
  q.setSuppressWarnings(true);
  q.processMemoryFile("o", reinterpret_cast<const char*>(out.data()), out.size());
  QPDFObjectHandle w = QPDFPageDocumentHelper(q).getAllPages().at(0).getObjectHandle().getKey("/Annots").getArrayItem(0);
  QPDFObjectHandle n = w.getKey("/AP").getKey("/N");
  CHECK(n.isStream() && n.getObjectID() >= 500000);
  if (!n.isStream()) return;
  QPDFObjectHandle res = n.getDict().getKey("/Resources");
  int streams = 0, fonts = 0;
  for (const char* cat : {"/XObject", "/Font"}) {
    QPDFObjectHandle c = res.getKey(cat);
    if (!c.isDictionary()) continue;
    for (auto& k : c.getKeys()) {
      QPDFObjectHandle x = c.getKey(k);
      if (x.isStream()) ++streams;
      if (x.isDictionary() && x.getKey("/Type").isName()) ++fonts;
    }
  }
  CHECK(streams >= 1 && fonts >= 1);
  CHECK(q.getWarnings().empty());
  auto v = verify(out);
  CHECK(v.size() == 1 && v[0].status == SignatureStatus::Valid);
  auto od = Document::openMemory(out);
  if (od) {
    Image r = od->renderPage(0, 1.0f);
    int red = 0;
    for (int y = 792 - 160; y < 792 - 100; ++y)
      for (int x = 72; x < 272; ++x) {
        const uint8_t* px = r.pixels.data() + size_t(y) * r.stride + size_t(x) * 4;
        if (px[2] > 150 && px[1] < 80 && px[0] < 80) ++red;
      }
    CHECK(red > 100);
  }
}
#endif

// The CMS reader must stay inside its buffer: a SignerInfo cut right after its version, every
// truncation of a real CMS, and lengths that run past the end. (Run under valgrind or ASan to
// see an over-read; here the calls must simply fail cleanly.)
TEST(sign_cms_truncated) {
  std::string err;
  const EpPlugin* p = loadPlugin("sign", &err);
  CHECK(p && p->api);
  if (!p || !p->api) return;
  const EpSignApi* api = static_cast<const EpSignApi*>(p->api);
  auto tlv = [](uint8_t tag, const Bytes& v) {
    Bytes o{tag};
    if (v.size() < 128) {
      o.push_back(uint8_t(v.size()));
    } else {
      o.push_back(0x82);
      o.push_back(uint8_t(v.size() >> 8));
      o.push_back(uint8_t(v.size()));
    }
    o.insert(o.end(), v.begin(), v.end());
    return o;
  };
  auto cat = [](std::initializer_list<Bytes> parts) {
    Bytes o;
    for (auto& x : parts) o.insert(o.end(), x.begin(), x.end());
    return o;
  };
  const Bytes oidSigned = {0x06, 0x09, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x07, 0x02};
  const Bytes oidData = {0x06, 0x09, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x07, 0x01};
  const Bytes one = {0x02, 0x01, 0x01};
  Bytes signerInfos = tlv(0x31, tlv(0x30, one));  // SignerInfo = SEQUENCE { version } and nothing else
  Bytes sd = tlv(0x30, cat({one, tlv(0x31, {}), tlv(0x30, oidData), signerInfos}));
  Bytes cms = tlv(0x30, cat({oidSigned, tlv(0xA0, sd)}));
  const unsigned char data[] = "Hello World";
  {
    Bytes exact(cms);  // the SignerInfo ends exactly at the end of the buffer
    EpVerifyInfo info{};
    CHECK(api->verify(exact.data(), exact.size(), data, sizeof data, &info) != 0);
    CHECK(!info.signatureValid);
  }
  // a real CMS, cut at every length and with a byte changed at every position
  Bytes signedPdf;
  CHECK(signPdf(baseDoc(), alice(), &signedPdf));
  auto s = readSignatures(signedPdf);
  CHECK(s.size() == 1);
  if (s.size() != 1) return;
  const Bytes real = s[0].contents;
  for (size_t n = 0; n < real.size(); ++n) {
    Bytes cut(real.begin(), real.begin() + long(n));
    EpVerifyInfo info{};
    int r = api->verify(cut.data(), cut.size(), data, sizeof data, &info);
    CHECK(r != 0 || !info.signatureValid);
  }
  for (size_t i = 0; i < real.size(); i += 3) {
    Bytes bad = real;
    bad[i] ^= 0x5A;
    EpVerifyInfo info{};
    api->verify(bad.data(), bad.size(), data, sizeof data, &info);
    CHECK(!info.signatureValid);
  }
}


// ---------------------------------------------------------------- seals (stamp and sign, 0.6)
namespace {
// A round seal (rotated, ring text) on page 1, after a note, so its index is 1.
Bytes sealedDocSource(int* stampIndex, RectF* stampRect) {
  auto d = makeTextDoc(1);
  d->addNote(0, {500, 700}, "Hello World note");
  AnnotProps p;
  p.type = AnnotType::Stamp;
  p.shape = StampShape::Circle;
  p.text = "CONTRACT";
  p.ringText = "EXAMPLE TRADING CO LTD";
  p.color = Color{208, 0, 0, 255};
  p.width = 2.5f;
  p.fontSize = 18;
  p.rotation = 15;
  p.rect = RectF{300, 300, 300, 300};  // natural size around (300, 300)
  std::string err;
  *stampIndex = d->addAnnot(0, p, &err);
  if (!err.empty()) std::cerr << "  " << err << "\n";
  for (const AnnotInfo& a : d->annotations(0))
    if (a.index == *stampIndex) *stampRect = a.rect;
  // As in the app, the page has been shown: PDFium has given the note its appearance and made
  // the page's annotations indirect objects, so a later save does not rewrite them.
  d->renderPage(0, 0.25f);
  return d->saveToMemory(false);
}

SignOptions sealOptions(int index) {
  SignOptions o = alice();
  o.page = 0;
  o.sealAnnot = index;
  o.reason = "Seal: EXAMPLE TRADING CO LTD CONTRACT";
  o.sealTemplate = "tpl-0001";
  o.sealText = "EXAMPLE TRADING CO LTD CONTRACT";
  o.sealUser = "tester";
  return o;
}

int redPixels(Document& d, const RectF& r) {
  Image img = d.renderPage(0, 1.0f);
  int red = 0;
  for (int y = int(792 - r.top); y < int(792 - r.bottom); ++y)
    for (int x = int(r.left); x < int(r.right); ++x) {
      if (x < 0 || y < 0 || x >= img.width || y >= img.height) continue;
      const uint8_t* px = img.pixels.data() + size_t(y) * img.stride + size_t(x) * 4;
      if (px[2] > 150 && px[1] < 90 && px[0] < 90) ++red;
    }
  return red;
}
}  // namespace

TEST(seal_sign_verifies) {
  int idx = -1;
  RectF sr;
  Bytes in = sealedDocSource(&idx, &sr), out;
  CHECK(idx == 1);
  std::string err;
  CHECK(signPdf(in, sealOptions(idx), &out, &err));
  if (!err.empty()) std::cerr << "  " << err << "\n";
  checkStructure(in, out, 1);
  CHECK(contains(out, in.size(), "/EasyPdfSeal"));
  auto s = verify(out);
  CHECK(s.size() == 1);
  if (s.size() != 1) return;
  CHECK(s[0].status == SignatureStatus::Valid);
  CHECK(s[0].visible && s[0].page == 0);
  CHECK(std::fabs(s[0].rect.left - sr.left) < 0.01f && std::fabs(s[0].rect.top - sr.top) < 0.01f);
  CHECK(std::fabs(s[0].rect.right - sr.right) < 0.01f && std::fabs(s[0].rect.bottom - sr.bottom) < 0.01f);
  CHECK(s[0].seal && s[0].sealTemplate == "tpl-0001" && s[0].sealUser == "tester" && s[0].sealHost.empty());
  CHECK(s[0].sealText == "EXAMPLE TRADING CO LTD CONTRACT");
  CHECK(s[0].reason == "Seal: EXAMPLE TRADING CO LTD CONTRACT" && s[0].name == "Alice 123");
  // the stamp became the signature: drawn once, same pixels, the note kept in its place
  auto before = Document::openMemory(in), after = Document::openMemory(out);
  CHECK(before && after);
  if (!before || !after) return;
  int stamps = 0;
  for (const AnnotInfo& a : after->annotations(0)) stamps += a.type == AnnotType::Stamp;
  CHECK(stamps == 0);
  CHECK(after->annotations(0).size() == 2);
  int r0 = redPixels(*before, sr), r1 = redPixels(*after, sr);
  CHECK(r0 > 500 && std::abs(r0 - r1) <= r0 / 50);
  if (std::abs(r0 - r1) > r0 / 50) std::cerr << "  red pixels " << r0 << " -> " << r1 << "\n";
  Image a = before->renderPage(0, 1.0f), b = after->renderPage(0, 1.0f);
  size_t diff = 0;
  for (size_t i = 0; i < a.pixels.size() && i < b.pixels.size(); ++i) diff += a.pixels[i] != b.pixels[i];
  CHECK(diff < a.pixels.size() / 1000);
  // independent of the plugin's /Name: no seal record when signing normally
  Bytes plain;
  CHECK(signPdf(in, alice(), &plain));
  auto p = readSignatures(plain);
  CHECK(p.size() == 1 && !p[0].seal);
}

TEST(seal_sign_errors) {
  int idx = -1;
  RectF sr;
  Bytes in = sealedDocSource(&idx, &sr), out;
  std::string err;
  CHECK(!signPdf(in, sealOptions(0), &out, &err));  // index 0 is the note
  CHECK(err == "the stamp to sign was not found");
  CHECK(!signPdf(in, sealOptions(7), &out, &err));
  SignOptions o = sealOptions(idx);
  o.page = 3;
  CHECK(!signPdf(in, o, &out, &err));
}

#if EASYPDF_WITH_QPDF_TEST
// The seal's appearance copied onto another file as a plain stamp: it looks the same, but it
// is no signature. The whole signed widget moved into another file's form: invalid.
TEST(seal_copied_appearance_is_unsigned) {
  int idx = -1;
  RectF sr;
  Bytes in = sealedDocSource(&idx, &sr), out;
  CHECK(signPdf(in, sealOptions(idx), &out));
  Bytes other = baseDoc();
  auto copy = [&](bool wholeWidget) {
    QPDF src, dst;
    src.setSuppressWarnings(true);
    dst.setSuppressWarnings(true);
    src.processMemoryFile("signed", reinterpret_cast<const char*>(out.data()), out.size());
    dst.processMemoryFile("other", reinterpret_cast<const char*>(other.data()), other.size());
    QPDFObjectHandle w;
    QPDFObjectHandle annots = QPDFPageDocumentHelper(src).getAllPages().at(0).getObjectHandle().getKey("/Annots");
    for (int i = 0; i < annots.getArrayNItems(); ++i)
      if (annots.getArrayItem(i).getKey("/Subtype").unparse() == "/Widget") w = annots.getArrayItem(i);
    CHECK(w.isDictionary());
    QPDFObjectHandle page = QPDFPageDocumentHelper(dst).getAllPages().at(0).getObjectHandle();
    QPDFObjectHandle a;
    if (wholeWidget) {
      a = dst.copyForeignObject(w);  // with its signature value
      a.removeKey("/P");
      QPDFObjectHandle acro = QPDFObjectHandle::newDictionary();
      acro.replaceKey("/Fields", QPDFObjectHandle::newArray());
      acro.getKey("/Fields").appendItem(a);
      acro.replaceKey("/SigFlags", QPDFObjectHandle::newInteger(3));
      dst.getRoot().replaceKey("/AcroForm", acro);
    } else {
      a = dst.makeIndirectObject(QPDFObjectHandle::newDictionary());
      a.replaceKey("/Type", QPDFObjectHandle::newName("/Annot"));
      a.replaceKey("/Subtype", QPDFObjectHandle::newName("/Stamp"));
      a.replaceKey("/Rect", QPDFObjectHandle::parse(w.getKey("/Rect").unparseResolved()));
      a.replaceKey("/F", QPDFObjectHandle::newInteger(4));
      QPDFObjectHandle ap = QPDFObjectHandle::newDictionary();
      ap.replaceKey("/N", dst.copyForeignObject(w.getKey("/AP").getKey("/N")));
      a.replaceKey("/AP", ap);
    }
    QPDFObjectHandle arr = QPDFObjectHandle::newArray();
    arr.appendItem(a);
    page.replaceKey("/Annots", arr);
    QPDFWriter wr(dst);
    wr.setOutputMemory();
    wr.write();
    auto buf = wr.getBufferSharedPointer();
    return Bytes(buf->getBuffer(), buf->getBuffer() + buf->getSize());
  };
  Bytes image = copy(false);
  auto d = Document::openMemory(image);
  CHECK(d && redPixels(*d, sr) > 500);  // the copy shows the seal...
  CHECK(readSignatures(image).empty());  // ...but there is no signature
  auto s = verify(copy(true));
  CHECK(s.size() == 1 && s[0].status == SignatureStatus::Invalid);
}
#endif

TEST(seal_edit_after_signing_detected) {
  int idx = -1;
  RectF sr;
  Bytes in = sealedDocSource(&idx, &sr), out;
  CHECK(signPdf(in, sealOptions(idx), &out));
  auto d = Document::openMemory(out);
  CHECK(d && d->addText(0, {72, 400}, "Added later", 18, {255, 0, 0, 255}));
  if (!d) return;
  auto s = verify(d->saveToMemory(true));
  CHECK(s.size() == 1 && s[0].status == SignatureStatus::ModifiedAfterSigning && s[0].seal);
  // saving again without changes keeps it valid (Ctrl+S after signing)
  auto e = Document::openMemory(out);
  if (e) {
    e->renderPage(0, 0.5f);  // PDFium makes the page's direct annotations (the note) indirect
    e->setModified(true);
    s = verify(e->saveToMemory(true));
    CHECK(s.size() == 1 && s[0].status == SignatureStatus::Valid);
  }
}

// Two seals, the second placed after the first was signed and saved (incrementally) before
// signing: the stamp left over from that save is not shown, so the first seal stays valid.
TEST(seal_twice_first_stays_valid) {
  int idx = -1;
  RectF sr;
  Bytes in = sealedDocSource(&idx, &sr), first, second;
  CHECK(signPdf(in, sealOptions(idx), &first));
  auto d = Document::openMemory(first);
  CHECK(d != nullptr);
  if (!d) return;
  AnnotProps p;
  p.type = AnnotType::Stamp;
  p.shape = StampShape::Ellipse;
  p.text = "APPROVED";
  p.rect = RectF{300, 600, 300, 600};
  const int i2 = d->addAnnot(0, p);
  CHECK(i2 >= 0);
  d->renderPage(0, 0.25f);  // shown: the new stamp becomes an indirect object, left over after signing
  Bytes mid = d->saveToMemory(true);
  SignOptions o = sealOptions(i2);
  o.sealText = "APPROVED";
  std::string err;
  CHECK(signPdf(mid, o, &second, &err));
  if (!err.empty()) std::cerr << "  " << err << "\n";
  auto s = verify(second);
  CHECK(s.size() == 2);
  if (s.size() != 2) return;
  for (auto& x : s)
    if (x.status != SignatureStatus::Valid) std::cerr << "  " << x.fieldName << ": " << x.changes << "\n";
  CHECK(s[0].status == SignatureStatus::Valid && s[0].laterChanges == LaterChanges::Signatures);
  CHECK(s[1].status == SignatureStatus::Valid && s[1].sealText == "APPROVED");
#if EASYPDF_WITH_QPDF_TEST
  // a left-over object that something new refers to still counts (here a signature widget's
  // /MK icon added after signing)
  FileFacts f = facts(first);
  const int n = f.size;
  std::string ap = "0 0 1 rg 0 0 10 10 re f";
  std::string icon = "<< /Type /XObject /Subtype /Form /BBox [0 0 10 10] /Length " + std::to_string(ap.size()) +
                     " >>\nstream\n" + ap + "\nendstream";
  std::vector<std::pair<int, std::string>> objs = {
      {n, "<< /Type /Annot /Subtype /Widget /FT /Sig /T (Signature9) /Rect [0 0 0 0] /F 132 /P " + f.page0Ref +
              " /MK << /I " + ref(n + 1) + " >> >>"},
      {n + 1, icon},
      {std::atoi(f.page0Ref.c_str()), withAnnot(f, ref(n))},
      {std::atoi(f.acroForm.c_str()), withField(f, ref(n))}};
  expectModified(appendUpdate(first, objs, f.root, n + 2), "widget icon");
  // ...while an object nothing refers to does not
  objs = {{n, icon}};
  auto t = verify(appendUpdate(first, objs, f.root, n + 1));
  CHECK(t.size() == 1 && t[0].status == SignatureStatus::Valid);
#endif
}

TEST(seal_usage_log_chain) {
  const std::string path = "seal_usage_test.log";
  fileio::remove(path);
  std::vector<SealLogEntry> got;
  int bad = 0;
  CHECK(readSealLog(path, &got, &bad) && got.empty() && bad == -1);  // no file: empty
  SealLogEntry e;
  e.file = "合同 contract.pdf";
  e.page = 2;
  e.templateId = "tpl-0001";
  e.text = "EXAMPLE TRADING\tCO\nLTD \\ 合同专用章";
  e.cert = "CN=Alice 123, O=Example";
  e.user = "tester";
  e.result = "signed";
  CHECK(appendSealLog(path, e));
  e.page = 3;
  e.result = "failed: wrong password";
  CHECK(appendSealLog(path, e));
  e.page = 4;
  e.result = "signed";
  CHECK(appendSealLog(path, e));
  CHECK(readSealLog(path, &got, &bad));
  CHECK(got.size() == 3 && bad == -1);
  if (got.size() != 3) return;
  CHECK(got[0].text == e.text && got[0].file == e.file && got[0].page == 2 && got[1].result == "failed: wrong password");
  CHECK(got[0].time.size() >= 19 && got[0].cert == e.cert && got[2].templateId == "tpl-0001");
  Bytes raw;
  CHECK(fileio::readAll(path, &raw));
  std::string text(raw.begin(), raw.end());
  auto rewrite = [&](const std::string& t) {
    Bytes b(t.begin(), t.end());
    CHECK(fileio::writeAll(path, b));
    CHECK(readSealLog(path, &got, &bad));
    return bad;
  };
  // an edited field in line 2 (page 3 -> 9)
  std::string edited = text;
  size_t l2 = edited.find('\n') + 1;
  size_t pageAt = edited.find("\t3\t", l2);
  edited[pageAt + 1] = '9';
  CHECK(rewrite(edited) == 1);
  // line 2 removed: line 3 no longer follows its predecessor
  std::string removed = text.substr(0, l2) + text.substr(text.find('\n', l2) + 1);
  CHECK(rewrite(removed) == 1);
  // lines swapped
  size_t l3 = text.find('\n', l2) + 1;
  std::string swapped = text.substr(l2, l3 - l2) + text.substr(0, l2) + text.substr(l3);
  CHECK(rewrite(swapped) == 0);
  // the intact log still checks, and appending after a damaged one records the use
  CHECK(rewrite(text) == -1);
  rewrite(edited);
  CHECK(appendSealLog(path, e));
  CHECK(readSealLog(path, &got, &bad) && got.size() == 4 && bad == 1);
  CHECK(text.find("\tm1:") != std::string::npos && text.find("\th1:") == std::string::npos);  // keyed
#ifndef _WIN32
  // the same file read by another computer or account: its key differs, nothing checks
  rewrite(text);
  vault::setTestHooks("another computer", 0);
  CHECK(readSealLog(path, &got, &bad) && got.size() == 3 && bad == 0);
  vault::setTestHooks("", 0);
  CHECK(readSealLog(path, &got, &bad) && bad == -1);
#endif
  // an older unkeyed ("h1:") line is still read before keyed ones, not after them
  auto h1 = [](const std::string& prev, const std::string& body) {
    std::string data = prev + "\n" + body, out = "h1:";
    uint8_t d[32];
    vault::sha256(data.data(), data.size(), d);
    for (uint8_t c : d) out += "0123456789abcdef"[c >> 4], out += "0123456789abcdef"[c & 15];
    return out;
  };
  const std::string old = "2026-12-01 09:00:00 +00:00\told.pdf\t1\t\tOLD\tCN=Alice 123\ttester\tsigned";
  const std::string oldTag = h1("", old);
  // ... but on a computer with a key only once a keyed line vouches for it: anyone can compute
  // an unkeyed chain, so a log rewritten as "h1:" lines alone (here: the keyed log above, its
  // line 2 edited and every tag replaced) is not reported as complete
  {
    std::string forged, prevTag;
    size_t at = 0;
    for (int i = 0; i < 3; ++i) {
      const size_t nl = text.find('\n', at);
      std::string body = text.substr(at, text.rfind('\t', nl) - at);
      at = nl + 1;
      if (i == 1) body.replace(body.find("\t3\t"), 3, "\t9\t");
      prevTag = h1(prevTag, body);
      forged += body + "\t" + prevTag + "\n";
    }
    CHECK(rewrite(forged) == 0 && got.size() == 3 && got[1].page == 9);
  }
  rewrite(old + "\t" + oldTag + "\n");
  CHECK(bad == 0 && got.size() == 1);
  CHECK(appendSealLog(path, e));
  CHECK(readSealLog(path, &got, &bad) && got.size() == 2 && bad == -1);
  {  // a keyed line that does not check vouches for nothing
    Bytes b;
    CHECK(fileio::readAll(path, &b));
    std::string t(b.begin(), b.end());
    t[t.rfind('\t') + 5] ^= 1;
    CHECK(rewrite(t) == 0);
    CHECK(fileio::writeAll(path, b));
  }
  Bytes now;
  CHECK(fileio::readAll(path, &now));
  std::string t2(now.begin(), now.end());
  const std::string lastTag = t2.substr(t2.rfind('\t') + 1, 67);
  CHECK(rewrite(t2 + old + "\t" + h1(lastTag, old) + "\n") == 2);
  fileio::remove(path);
  CHECK(!osUserName().empty());
}

// ---------------------------------------------------------------- keys for protected seals (0.7)
namespace {
const EpSignApi* keyApi() {
  std::string err;
  const EpPlugin* p = loadPlugin("sign", &err);
  return p && p->api ? static_cast<const EpSignApi*>(p->api) : nullptr;
}

// Calls a plugin function that fills an EpBuffer; returns its bytes (empty on failure).
Bytes take(const EpSignApi* api, std::string* err, const std::function<int(EpBuffer*, char*, int)>& f) {
  EpBuffer b{};
  char e[256] = "";
  Bytes out;
  if (f(&b, e, int(sizeof e)) == 0) out.assign(b.data, b.data + b.size);
  api->freeBuffer(&b);
  if (err) *err = e;
  return out;
}

Bytes pfxCertDer(const EpSignApi* api, const char* file, const char* password = "test123", std::string* err = nullptr) {
  std::string path = pfx(file);
  return take(api, err, [&](EpBuffer* b, char* e, int n) { return api->certDer(nullptr, path.c_str(), password, b, e, n); });
}

Bytes encryptTo(const EpSignApi* api, const Bytes& der, const Bytes& secret, std::string* err = nullptr) {
  return take(api, err, [&](EpBuffer* b, char* e, int n) {
    return api->encryptTo(der.data(), der.size(), secret.data(), secret.size(), b, e, n);
  });
}

Bytes decryptWith(const EpSignApi* api, const char* certId, const char* file, const char* password, const Bytes& in,
                  std::string* err = nullptr) {
  std::string path = file ? pfx(file) : std::string();
  return take(api, err, [&](EpBuffer* b, char* e, int n) {
    return api->decrypt(certId, file ? path.c_str() : nullptr, password, in.data(), in.size(), b, e, n);
  });
}

Bytes signWith(const EpSignApi* api, const char* certId, const char* file, const Bytes& data) {
  std::string path = file ? pfx(file) : std::string();
  std::string err;
  Bytes cms = take(api, &err, [&](EpBuffer* b, char* e, int n) {
    return api->sign(certId, file ? path.c_str() : nullptr, "test123", data.data(), data.size(), b, e, n);
  });
  if (cms.empty()) std::cerr << "  sign: " << err << "\n";
  return cms;
}

Bytes bytesOf(const char* s) { return Bytes(s, s + std::strlen(s)); }

bool contains(const Bytes& b, const char* s) { return contains(b, 0, s); }
}  // namespace

TEST(seal_keys_present) {
  const EpSignApi* api = keyApi();
  CHECK(api != nullptr);
  if (!api) return;
  CHECK(api->certDer && api->encryptTo && api->decrypt && api->verifyWith);
#ifdef _WIN32
  CHECK(api->createKey != nullptr);
#else
  CHECK(api->createKey == nullptr);  // Windows only: no TPM access without extra libraries
#endif
}

TEST(seal_keys_round_trip_pfx) {
  const EpSignApi* api = keyApi();
  if (!api || !api->decrypt) return;
  std::string err;
  Bytes der = pfxCertDer(api, "alice.p12", "test123", &err);
  CHECK(!der.empty());
  if (der.empty()) {
    std::cerr << "  certDer: " << err << "\n";
    return;
  }
  CHECK(der[0] == 0x30 && contains(der, "Alice 123"));
  CHECK(pfxCertDer(api, "alice-legacy.p12") == der);  // same certificate, RC2/3DES file
  Bytes secret(32);
  for (size_t i = 0; i < secret.size(); ++i) secret[i] = uint8_t(i * 7 + 1);
  Bytes c1 = encryptTo(api, der, secret, &err), c2 = encryptTo(api, der, secret);
  if (c1.empty() && underWine()) {
    std::cerr << "  SKIP encrypt/decrypt: Wine's bcrypt has no RSA-OAEP (" << err << ")\n";
    CHECK(err.find("OAEP") != std::string::npos);  // a clean error, not a crash
    return;
  }
  if (c1.empty()) std::cerr << "  encryptTo: " << err << "\n";
  CHECK(c1.size() == 256);   // RSA-2048
  CHECK(c1 != c2);           // OAEP is randomized
  CHECK(std::search(c1.begin(), c1.end(), secret.begin(), secret.end()) == c1.end());
  Bytes back = decryptWith(api, nullptr, "alice.p12", "test123", c1, &err);
  if (back.empty() && underWine()) {
    std::cerr << "  SKIP decrypt with a .pfx key: Wine keeps imported keys in CryptoAPI only (" << err << ")\n";
    return;
  }
  if (back.empty()) std::cerr << "  decrypt: " << err << "\n";
  CHECK(back == secret);
  CHECK(decryptWith(api, nullptr, "alice-legacy.p12", "test123", c2) == secret);
  // the largest secret RSA-2048 OAEP-SHA-256 takes is 190 bytes
  Bytes big(190, 0xA5);
  Bytes cb = encryptTo(api, der, big);
  CHECK(cb.size() == 256 && decryptWith(api, nullptr, "alice.p12", "test123", cb) == big);
  big.push_back(1);
  CHECK(encryptTo(api, der, big, &err).empty() && err.find("too long") != std::string::npos);
  CHECK(encryptTo(api, der, Bytes(), &err).empty());
}

TEST(seal_keys_errors) {
  const EpSignApi* api = keyApi();
  if (!api || !api->decrypt) return;
  std::string err;
  Bytes der = pfxCertDer(api, "alice.p12");
  Bytes secret = bytesOf("0123456789abcdef0123456789abcdef");
  // wrong password, missing file, unknown certificate id, not a certificate
  CHECK(pfxCertDer(api, "alice.p12", "wrong", &err).empty());
  CHECK(err.find("password") != std::string::npos);
  CHECK(pfxCertDer(api, "missing.p12", "test123", &err).empty() && !err.empty());
  CHECK(take(api, &err, [&](EpBuffer* b, char* e, int n) {
          return api->certDer("0000000000000000000000000000000000000000", nullptr, nullptr, b, e, n);
        }).empty());
  CHECK(err.find("not found") != std::string::npos);
  CHECK(take(api, &err, [&](EpBuffer* b, char* e, int n) { return api->certDer(nullptr, nullptr, nullptr, b, e, n); })
            .empty());
  CHECK(encryptTo(api, bytesOf("not a certificate"), secret, &err).empty() && !err.empty());
  CHECK(encryptTo(api, Bytes(), secret, &err).empty() && !err.empty());
  // EC keys: a clear "RSA only"
  if (underWine()) {
    std::cerr << "  SKIP EC certificate: Wine's crypt32 cannot import EC keys from a .pfx\n";
  } else {
    Bytes ec = pfxCertDer(api, "bob-ec.p12", "test123", &err);
    CHECK(!ec.empty() && contains(ec, "Bob 456"));
    CHECK(encryptTo(api, ec, secret, &err).empty());
    CHECK(err.find("RSA") != std::string::npos);
    CHECK(decryptWith(api, nullptr, "bob-ec.p12", "test123", Bytes(64, 1), &err).empty());
    CHECK(err.find("RSA") != std::string::npos);
  }
  Bytes ct = encryptTo(api, der, secret, &err);
  if (ct.empty() && underWine()) {
    // the decrypt path still has to fail cleanly
    CHECK(decryptWith(api, nullptr, "alice.p12", "test123", Bytes(256, 0x42), &err).empty() && !err.empty());
    std::cerr << "  SKIP decrypt errors: Wine's bcrypt has no RSA-OAEP (decrypt said: " << err << ")\n";
    return;
  }
  CHECK(!ct.empty());
  if (ct.empty()) {
    std::cerr << "  encryptTo: " << err << "\n";
    return;
  }
  CHECK(decryptWith(api, nullptr, "alice.p12", "wrong", ct, &err).empty());
  CHECK(err.find("password") != std::string::npos);
  // another person's key
  CHECK(decryptWith(api, nullptr, "self.p12", "test123", ct, &err).empty());
  CHECK(!err.empty());
  // tampered or cut ciphertext
  for (size_t i : {size_t(0), size_t(1), size_t(100), ct.size() - 1}) {
    Bytes bad = ct;
    bad[i] ^= 0x01;
    CHECK(decryptWith(api, nullptr, "alice.p12", "test123", bad, &err).empty());
    CHECK(!err.empty());
  }
  Bytes cut(ct.begin(), ct.end() - 1);
  CHECK(decryptWith(api, nullptr, "alice.p12", "test123", cut).empty());
  CHECK(decryptWith(api, nullptr, "alice.p12", "test123", Bytes()).empty());
  CHECK(decryptWith(api, "0000000000000000000000000000000000000000", nullptr, nullptr, ct, &err).empty());
  CHECK(err.find("not found") != std::string::npos);
}

TEST(seal_keys_verify_with) {
  const EpSignApi* api = keyApi();
  if (!api || !api->verifyWith) return;
  Bytes alice = pfxCertDer(api, "alice.p12"), other = pfxCertDer(api, "self.p12");
  CHECK(!alice.empty() && !other.empty() && alice != other);
  Bytes data = bytesOf("seal file: EXAMPLE TRADING CO LTD, template tpl-0001");
  Bytes cms = signWith(api, nullptr, "alice.p12", data);
  CHECK(!cms.empty());
  if (cms.empty()) return;
  auto check = [&](const Bytes& d, const Bytes& pin, EpVerifyInfo* info) {
    *info = EpVerifyInfo{};
    return api->verifyWith(cms.data(), cms.size(), d.data(), d.size(), pin.data(), pin.size(), info);
  };
  EpVerifyInfo info;
  CHECK(check(data, alice, &info) == 0);
  CHECK(info.signatureValid && info.certTrusted && !info.certExpired);
  CHECK(std::strstr(info.signer, "CN=Alice 123") == info.signer);
  CHECK(std::strlen(info.signingTime) == 20);
  // another certificate: refused, even though the CMS itself is fine
  CHECK(check(data, other, &info) == 0);
  CHECK(!info.signatureValid && !info.certTrusted);
  CHECK(std::strstr(info.message, "another certificate") != nullptr);
  // changed data
  Bytes changed = data;
  changed.back() ^= 1;
  CHECK(check(changed, alice, &info) == 0);
  CHECK(!info.signatureValid);
  // signed by someone else, checked against alice
  Bytes cms2 = signWith(api, nullptr, "self.p12", data);
  info = EpVerifyInfo{};
  CHECK(api->verifyWith(cms2.data(), cms2.size(), data.data(), data.size(), alice.data(), alice.size(), &info) == 0);
  CHECK(!info.signatureValid);
  // the self-signed certificate verifies when it is the pinned one (no trust store involved)
  CHECK(api->verifyWith(cms2.data(), cms2.size(), data.data(), data.size(), other.data(), other.size(), &info) == 0);
  CHECK(info.signatureValid && info.certTrusted);
  // a pinned certificate that is not one, and a CMS that is not one
  Bytes junk = bytesOf("junk");
  CHECK(check(data, junk, &info) != 0 && !info.signatureValid);
  CHECK(api->verifyWith(junk.data(), junk.size(), data.data(), data.size(), alice.data(), alice.size(), &info) != 0);
  CHECK(!info.signatureValid);
  // SHA-1 (a SHA-1 digest, or adbe.pkcs7.sha1's SHA-1 of the data as content), signed by alice
  // with OpenSSL (make-sha1-cms.sh): fine for verify, refused against a pin
  Bytes sha1Data;
  CHECK(fileio::readAll(pfx("sha1-signed.txt"), &sha1Data) && sha1Data == data);
  for (const char* f : {"sha1-digest.cms", "sha1-content.cms"}) {
    Bytes c;
    CHECK(fileio::readAll(pfx(f), &c) && !c.empty());
    info = EpVerifyInfo{};
    CHECK(api->verify(c.data(), c.size(), data.data(), data.size(), &info) == 0);
    CHECK(info.signatureValid);
    info = EpVerifyInfo{};
    CHECK(api->verifyWith(c.data(), c.size(), data.data(), data.size(), alice.data(), alice.size(), &info) == 0);
    CHECK(!info.signatureValid && std::strstr(info.message, "SHA-256") != nullptr);
  }
  // a CMS cut anywhere never verifies
  for (size_t n = 0; n < cms.size(); n += 7) {
    info = EpVerifyInfo{};
    int r = api->verifyWith(cms.data(), n, data.data(), data.size(), alice.data(), alice.size(), &info);
    CHECK(r != 0 || !info.signatureValid);
  }
}

#ifdef _WIN32
namespace {
// Removes the certificate and its key container that createKey made.
void removeKey(const char* id) {
  BYTE thumb[20];
  for (int i = 0; i < 20; ++i) {
    unsigned v = 0;
    std::sscanf(id + 2 * i, "%2x", &v);
    thumb[i] = BYTE(v);
  }
  HCERTSTORE my = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_CURRENT_USER, L"MY");
  if (!my) return;
  CRYPT_HASH_BLOB hb = {20, thumb};
  PCCERT_CONTEXT c = CertFindCertificateInStore(my, X509_ASN_ENCODING, 0, CERT_FIND_SHA1_HASH, &hb, nullptr);
  if (c) {
    HCRYPTPROV_OR_NCRYPT_KEY_HANDLE k = 0;
    DWORD spec = 0;
    BOOL freeIt = FALSE;
    if (CryptAcquireCertificatePrivateKey(c, CRYPT_ACQUIRE_ONLY_NCRYPT_KEY_FLAG | CRYPT_ACQUIRE_SILENT_FLAG, nullptr, &k,
                                          &spec, &freeIt))
      NCryptDeleteKey(k, 0);
    CertDeleteCertificateFromStore(c);
  }
  CertCloseStore(my, 0);
}

void createKeyCase(int where) {
  const EpSignApi* api = keyApi();
  if (!api || !api->createKey) return;
  char id[64] = "", err[256] = "";
  int onTpm = -1;
  int r = api->createKey("EasyPdf Test Seal Key, \"quoted\"", where, id, int(sizeof id), &onTpm, err, int(sizeof err));
  if (r != 0 && underWine()) {
    std::cerr << "  SKIP createKey(where=" << where << "): Wine's CNG cannot do it (" << err << ")\n";
    return;
  }
  CHECK(r == 0);
  if (r != 0) {
    std::cerr << "  createKey: " << err << "\n";
    return;
  }
  CHECK(std::strlen(id) == 40);
  CHECK(onTpm == (where == 1 ? 1 : where == 2 ? 0 : onTpm));
  std::vector<SigningCert> certs;
  CHECK(listSigningCerts(&certs));
  bool listed = false;
  for (auto& c : certs)
    if (c.id == id) listed = c.subject.find("EasyPdf Test Seal Key") != std::string::npos;
  CHECK(listed);
  std::string e;
  Bytes der = take(api, &e, [&](EpBuffer* b, char* m, int n) { return api->certDer(id, nullptr, nullptr, b, m, n); });
  CHECK(!der.empty());
  Bytes secret = bytesOf("0123456789abcdef0123456789abcdef");
  Bytes ct = encryptTo(api, der, secret, &e);
  CHECK(ct.size() == 256);
  Bytes back = decryptWith(api, id, nullptr, nullptr, ct, &e);
  if (back.empty()) std::cerr << "  decrypt: " << e << "\n";
  CHECK(back == secret);
  Bytes data = bytesOf("seal file");
  Bytes cms = signWith(api, id, nullptr, data);
  EpVerifyInfo info{};
  CHECK(api->verifyWith(cms.data(), cms.size(), data.data(), data.size(), der.data(), der.size(), &info) == 0);
  CHECK(info.signatureValid);
  removeKey(id);
  certs.clear();
  listSigningCerts(&certs);
  for (auto& c : certs) CHECK(c.id != id);
}
}  // namespace

TEST(seal_keys_create_software) { createKeyCase(2); }

// The TPM asks for a PIN when the key is made and used: only when a person runs it.
TEST(seal_keys_create_tpm) {
  if (!std::getenv("EASYPDF_TEST_TPM")) {
    std::cerr << "  SKIP TPM key: set EASYPDF_TEST_TPM=1 on a machine with a TPM (asks for a PIN)\n";
    return;
  }
  createKeyCase(1);
}
#endif

int main() {
#ifdef _WIN32
  _putenv_s("EASYPDF_SIGN_TRUST", (dataDir() + "/ca.pem").c_str());
#else
  setenv("EASYPDF_SIGN_TRUST", (dataDir() + "/ca.pem").c_str(), 1);
#endif
  initLibrary();
  return runAllTests();
}
