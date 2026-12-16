// Digital signatures: incremental signing, reading, verification (needs the "sign" plugin,
// built into <build>/plugins/sign). Test certificates: tests/data/sign (make-test-certs.sh).
#include <fpdf_signature.h>
#include <fpdfview.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>

#include "easypdf/plugins.h"
#include "easypdf/signature.h"
#include "easypdf/structure.h"
#include "test_support.h"

#if EASYPDF_WITH_QPDF_TEST
#include <qpdf/QPDF.hh>
#endif
#ifdef _WIN32
#include <windows.h>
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

int main() {
#ifdef _WIN32
  _putenv_s("EASYPDF_SIGN_TRUST", (dataDir() + "/ca.pem").c_str());
#else
  setenv("EASYPDF_SIGN_TRUST", (dataDir() + "/ca.pem").c_str(), 1);
#endif
  initLibrary();
  return runAllTests();
}
