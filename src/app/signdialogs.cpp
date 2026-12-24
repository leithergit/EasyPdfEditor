// Digital signature dialogs: sign a document, list and check its signatures.
#include "pluginmanager.h"
#include "signdialogs.h"

#include <QApplication>
#include <algorithm>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "dialogs.h"
#include "sealdialogs.h"
#include "easypdf/seallog.h"
#include "easypdf/signature.h"

using namespace easypdf;

namespace {
struct SignDialogs {
  Q_DECLARE_TR_FUNCTIONS(SignDialogs)
};

QString pluginMissing() {
  return pluginMissingText(SignDialogs::tr("The digital signature plugin is not installed."), "sign");
}

// Known messages from the core / plugin, in the UI language; anything else as it is.
QString errorText(const std::string& e) {
  const QString s = QString::fromStdString(e);
  if (s.startsWith("wrong password")) return SignDialogs::tr("Wrong password.");
  if (s == "wrong PIN") return SignDialogs::tr("Wrong PIN.");
  if (s == "signing was cancelled") return SignDialogs::tr("Signing was cancelled.");
  if (s == "cannot read the .pfx/.p12 file") return SignDialogs::tr("The certificate file cannot be read.");
  if (s.startsWith("not a .pfx/.p12 file")) return SignDialogs::tr("This is not a .pfx / .p12 certificate file.");
  if (s == "certificate not found") return SignDialogs::tr("The certificate was not found (was the card removed?).");
  if (s.startsWith("signing encrypted documents"))
    return SignDialogs::tr("Password-protected documents cannot be signed. Remove the password first, then sign.");
  return s;
}

bool readFileBytes(const QString& path, std::vector<uint8_t>* out) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return false;
  QByteArray b = f.readAll();
  out->assign(b.begin(), b.end());
  return !out->empty();
}

// The bytes that represent the document as saved: the file when nothing changed since.
std::vector<uint8_t> savedBytes(Document& doc, const QString& path) {
  std::vector<uint8_t> b;
  if (!doc.modified() && !path.isEmpty() && readFileBytes(path, &b)) return b;
  return doc.sourceBytes();
}

bool latin1(const QString& s) {
  for (QChar c : s)
    if (c.unicode() > 0xFF) return false;
  return true;
}

QString statusText(const SignatureInfo& s) {
  switch (s.status) {
    case SignatureStatus::Valid: return SignDialogs::tr("Valid");
    case SignatureStatus::Invalid: return SignDialogs::tr("Invalid: the signed content does not match");
    case SignatureStatus::UnknownSigner: return SignDialogs::tr("Intact, but the signer is not trusted");
    case SignatureStatus::ModifiedAfterSigning: return SignDialogs::tr("Signed, but the document was changed afterwards");
    case SignatureStatus::CannotCheck: return SignDialogs::tr("Cannot be checked");
    case SignatureStatus::NotChecked: break;
  }
  return SignDialogs::tr("Not checked");
}

QColor statusColor(SignatureStatus s) {  // Apple system colours, readable in light and dark
  switch (s) {
    case SignatureStatus::Valid: return QColor(0x34, 0xC7, 0x59);
    case SignatureStatus::Invalid: return QColor(0xFF, 0x3B, 0x30);
    case SignatureStatus::UnknownSigner:
    case SignatureStatus::ModifiedAfterSigning: return QColor(0xFF, 0x95, 0x00);
    default: return QColor(0x8E, 0x8E, 0x93);
  }
}

QString displayTime(const SignatureInfo& s) {
  if (!s.signingTime.empty()) {  // "2026-12-16T10:23:45Z" -> local time
    QDateTime t = QDateTime::fromString(QString::fromStdString(s.signingTime), Qt::ISODate);
    if (t.isValid()) return QLocale().toString(t.toLocalTime(), QLocale::ShortFormat);
  }
  return QString::fromStdString(s.time);
}

QString details(const SignatureInfo& s) {
  QStringList l;
  auto add = [&](const QString& label, const QString& v) {
    if (!v.isEmpty()) l << label + (label.endsWith(QChar(0xFF1A)) ? "" : " ") + v;  // no space after '：'
  };
  add(SignDialogs::tr("Status:"), statusText(s));
  add(SignDialogs::tr("Signer:"), QString::fromStdString(s.signer.empty() ? s.name : s.signer));
  add(SignDialogs::tr("Signed on:"), displayTime(s));
  add(SignDialogs::tr("Reason:"), QString::fromStdString(s.reason));
  add(SignDialogs::tr("Location:"), QString::fromStdString(s.location));
  add(SignDialogs::tr("Contact:"), QString::fromStdString(s.contactInfo));
  if (s.seal) {
    QString what = QString::fromStdString(s.sealText);
    if (!s.sealTemplate.empty())
      what = (what + SignDialogs::tr(" (template %1)").arg(QString::fromStdString(s.sealTemplate))).trimmed();
    add(SignDialogs::tr("Seal:"), what.isEmpty() ? SignDialogs::tr("yes") : what);
    QString who = QString::fromStdString(s.sealUser);
    if (!s.sealHost.empty()) who = SignDialogs::tr("%1 on %2").arg(who, QString::fromStdString(s.sealHost));
    add(SignDialogs::tr("Used by:"), who);
  }
  if (s.page >= 0)
    add(SignDialogs::tr("Field:"), (s.visible ? SignDialogs::tr("%1, visible on page %2") : SignDialogs::tr("%1, not visible (page %2)"))
                             .arg(QString::fromStdString(s.fieldName))
                             .arg(s.page + 1));
  if (s.byteRangeValid)
    add(SignDialogs::tr("Covers:"), s.coversWholeFile ? SignDialogs::tr("the whole document")
                                            : SignDialogs::tr("revision %1 of %2").arg(s.revision).arg(s.revisions));
  if (s.laterChanges == LaterChanges::Signatures) add(SignDialogs::tr("Later:"), SignDialogs::tr("only signatures were added"));
  if (s.laterChanges == LaterChanges::Other) add(SignDialogs::tr("Later:"), QString::fromStdString(s.changes));
  if (s.status != SignatureStatus::Valid && s.certExpired) add(SignDialogs::tr("Certificate:"), SignDialogs::tr("expired"));
  add(SignDialogs::tr("Format:"), QString::fromStdString(s.subFilter));
  if (s.status != SignatureStatus::Valid) add(SignDialogs::tr("Details:"), QString::fromStdString(s.message));
  return l.join('\n');
}

// A choose-a-file row: line edit + "Choose..." button.
QLineEdit* addFileRow(FormDialog& dlg, const QString& label, const QString& value, const QString& title,
                      const QString& filter, QWidget** row) {
  auto* w = new QWidget;
  auto* h = new QHBoxLayout(w);
  h->setContentsMargins(0, 0, 0, 0);
  auto* e = new QLineEdit(value);
  e->setMinimumWidth(220);
  auto* b = new QPushButton(SignDialogs::tr("Choose..."));
  h->addWidget(e, 1);
  h->addWidget(b);
  QObject::connect(b, &QPushButton::clicked, &dlg, [&dlg, e, title, filter] {
    QString f = QFileDialog::getOpenFileName(&dlg, title, QFileInfo(e->text()).absolutePath(), filter);
    if (!f.isEmpty()) e->setText(f);
  });
  dlg.form()->addRow(label, w);
  *row = w;
  return e;
}
// One line in the seal usage log; warns when it cannot be written (the use itself happened).
void logSeal(QWidget* parent, const SealRequest& seal, const QString& outPath, const SignOptions& o,
             const std::vector<uint8_t>* out, const std::string& failure) {
  SealLogEntry e;
  e.file = QFileInfo(outPath).fileName().toStdString();
  e.page = seal.page + 1;
  e.templateId = o.sealTemplate;
  e.text = o.sealText;
  e.user = o.sealUser;
  e.auth = o.sealAuth;
  e.result = failure.empty() ? "signed" : "failed: " + failure;
  if (out) {  // the subject of the certificate that signed, from the signature itself
    std::vector<SignatureInfo> sigs;
    verifySignatures(*out, &sigs);
    if (!sigs.empty()) e.cert = sigs.back().signer.empty() ? sigs.back().name : sigs.back().signer;
  }
  const QString path = sealLogPath();
  QDir().mkpath(QFileInfo(path).absolutePath());
  std::string err;
  if (!appendSealLog(path.toStdString(), e, &err))
    QMessageBox::warning(parent, SignDialogs::tr("Seal Usage Log"),
                         SignDialogs::tr("The use of the seal could not be added to the usage log %1: %2")
                             .arg(QDir::toNativeSeparators(path), QString::fromStdString(err)));
}
}  // namespace

QString sealLogPath() {
  return QFileInfo(QSettings().fileName()).absolutePath() + QStringLiteral("/stamps/usage.log");
}

bool signingAvailable() { return signPluginAvailable(); }

bool signDocumentDialog(QWidget* parent, Document& doc, const QString& path, QString* signedPath, int page,
                        const RectF* rect, const QString& cjkFont, const SealRequest* seal) {
  const QString title = seal ? SignDialogs::tr("Stamp and Sign") : SignDialogs::tr("Sign Document");
  if (seal) rect = nullptr;
  if (!signPluginAvailable() &&
      !offerPlugin(parent, title, SignDialogs::tr("The digital signature plugin is not installed."), "sign"))
    return false;
  if (doc.isEncrypted()) {
    QMessageBox::information(parent, title,
                             SignDialogs::tr("Password-protected documents cannot be signed. Remove the password first, then sign."));
    return false;
  }
  std::vector<SigningCert> certs;
  std::string err;
  QApplication::setOverrideCursor(Qt::WaitCursor);
  listSigningCerts(&certs, &err);  // none is fine: a .pfx file still works
  QApplication::restoreOverrideCursor();

  QSettings set;
  FormDialog dlg(parent, title);
  auto* cert = new QComboBox;
  for (const auto& c : certs) {
    if (!c.hasPrivateKey) continue;
    QString issuer = QString::fromStdString(commonName(c.issuer));
    QString until = QString::fromStdString(c.notAfter).left(10);
    QString text = QString::fromStdString(commonName(c.subject));
    if (!issuer.isEmpty() && issuer != text) text += SignDialogs::tr(" (issued by %1)").arg(issuer);
    if (!until.isEmpty()) text += SignDialogs::tr(", until %1").arg(until);
    if (c.onHardware) text += SignDialogs::tr(", smart card");
    cert->addItem(text, QString::fromStdString(c.id));
  }
  cert->addItem(SignDialogs::tr("Certificate file (.pfx, .p12)"), QString());
  QString lastCert = set.value("sign/cert").toString();
  int idx = cert->findData(lastCert);
  cert->setCurrentIndex(idx >= 0 ? idx : 0);
  dlg.form()->addRow(SignDialogs::tr("Certificate:"), cert);
  QWidget* pfxRow = nullptr;
  QLineEdit* pfx = addFileRow(dlg, SignDialogs::tr("File:"), set.value("sign/pfx").toString(), SignDialogs::tr("Certificate File"),
                              SignDialogs::tr("Certificate files (*.pfx *.p12);;All files (*)"), &pfxRow);
  QLineEdit* pw = dlg.addText(SignDialogs::tr("Password:"));
  pw->setEchoMode(QLineEdit::Password);
  QLineEdit* reason = dlg.addText(SignDialogs::tr("Reason:"), seal ? SignDialogs::tr("Seal: %1").arg(seal->text)
                                                                    : set.value("sign/reason").toString());
  QLineEdit* location = dlg.addText(SignDialogs::tr("Location:"), set.value("sign/location").toString());

  QCheckBox* visible = dlg.addCheck(SignDialogs::tr("Show the signature on the page"), rect != nullptr);
  QDoubleSpinBox* pageBox = dlg.addNumber(SignDialogs::tr("Page:"), 1, std::max(1, doc.pageCount()), page + 1);
  QComboBox* corner = nullptr;
  if (!rect) {
    corner = new QComboBox;
    corner->addItems({SignDialogs::tr("Bottom right"), SignDialogs::tr("Bottom left"), SignDialogs::tr("Top right"), SignDialogs::tr("Top left")});
    dlg.form()->addRow(SignDialogs::tr("Position:"), corner);
  }
  QWidget* imageRow = nullptr;
  QLineEdit* image = addFileRow(dlg, SignDialogs::tr("Picture:"), set.value("sign/image").toString(), SignDialogs::tr("Signature Picture"),
                                SignDialogs::tr("Images (*.png *.jpg *.jpeg)"), &imageRow);
  image->setPlaceholderText(SignDialogs::tr("optional, e.g. a handwritten signature"));
  QCheckBox* recordHost = nullptr;
  const std::string user = osUserName(), host = seal ? hostName() : std::string();
  if (seal) {
    if (!host.empty())
      recordHost = dlg.addCheck(SignDialogs::tr("Also record this computer's name (%1)").arg(QString::fromStdString(host)),
                                set.value("seal/recordHost", false).toBool());
    dlg.addNote(SignDialogs::tr("The stamp becomes a digital signature that looks the same. Any PDF reader can check that "
                                "the seal is genuine and the document unchanged; a copy of its picture shows as unsigned."));
    dlg.addNote(SignDialogs::tr("The signature records the stamp, the time and your user name (%1); each use is also added "
                                "to the seal usage log on this computer.")
                    .arg(QString::fromStdString(user)));
  }

  bool hadSignatures = !readSignatures(savedBytes(doc, path)).empty();
  if (doc.modified())
    dlg.addNote(hadSignatures ? SignDialogs::tr("Unsaved changes are added to the signed copy; the existing signatures then "
                                      "show that the document changed after they were made.")
                              : SignDialogs::tr("Unsaved changes are saved into the signed copy."));
  dlg.addNote(SignDialogs::tr("The signed copy keeps the original bytes and adds the signature at the end, so earlier "
                    "signatures stay valid."));

  const SealUse* use = seal ? seal->use : nullptr;
  if (use)
    dlg.addNote(SignDialogs::tr("Signed with the key that opened the protected seal (%1).")
                    .arg(QString::fromStdString(commonName(use->authorized.toStdString()))));
  auto update = [&] {
    bool file = cert->currentData().toString().isEmpty();
    dlg.form()->setRowVisible(cert, !use);
    dlg.form()->setRowVisible(pw, !use);
    file = file && !use;
    dlg.form()->setRowVisible(pfxRow, file);
    if (auto* l = qobject_cast<QLabel*>(dlg.form()->labelForField(pw))) l->setText(file ? SignDialogs::tr("Password:") : SignDialogs::tr("PIN:"));
    pw->setPlaceholderText(file ? QString() : SignDialogs::tr("leave empty to be asked by the card"));
    bool v = visible->isChecked() && !seal;
    dlg.form()->setRowVisible(visible, !seal);
    dlg.form()->setRowVisible(pageBox, v);
    if (corner) dlg.form()->setRowVisible(corner, v);
    dlg.form()->setRowVisible(imageRow, v);
    if (dlg.isVisible()) dlg.adjustSize();
  };
  QObject::connect(cert, &QComboBox::currentIndexChanged, &dlg, update);
  QObject::connect(visible, &QCheckBox::toggled, &dlg, update);
  update();
  if (!cert->currentData().toString().isEmpty() || !pfx->text().isEmpty()) pw->setFocus();

  SignOptions o;
  for (;;) {
    if (!dlg.run()) return false;
    if (use) break;
    o.certId = cert->currentData().toString().toStdString();
    if (o.certId.empty()) {
      if (pfx->text().isEmpty() || !QFileInfo(pfx->text()).isFile()) {
        QMessageBox::warning(parent, title, SignDialogs::tr("Choose a certificate file (.pfx or .p12)."));
        continue;
      }
      o.pfxPath = pfx->text().toStdString();  // UTF-8, like every path the core takes
    }
    if (visible->isChecked() && !image->text().isEmpty() && !QFileInfo(image->text()).isFile()) {
      QMessageBox::warning(parent, title, SignDialogs::tr("The picture file was not found."));
      continue;
    }
    break;
  }
  o.reason = reason->text().trimmed().toStdString();
  o.location = location->text().trimmed().toStdString();
  if (use) {
    o.certId = use->certId.toStdString();
    o.pfxPath = use->pfxPath.toStdString();
    o.password = use->password;
    o.sealId = use->sealId.toStdString();
    o.sealAuthorized = use->authorized.toStdString();
    o.sealAuth = use->auth.toStdString();
  } else {
    o.password = pw->text().toStdString();
    set.setValue("sign/cert", cert->currentData().toString());
    if (o.certId.empty()) set.setValue("sign/pfx", pfx->text());
  }
  if (!seal) set.setValue("sign/reason", reason->text().trimmed());
  set.setValue("sign/location", location->text().trimmed());

  QString font = cjkFont.isEmpty() ? set.value("cjkFont").toString() : cjkFont;
  if (!QFileInfo(font).isFile()) font.clear();
  o.fontFile = font.toStdString();
  // Labels in the UI language when the font can draw them.
  QString dl = SignDialogs::tr("Date: "), rl = SignDialogs::tr("Reason: "), ll = SignDialogs::tr("Location: ");
  if (!font.isEmpty() || (latin1(dl) && latin1(rl) && latin1(ll))) {
    o.dateLabel = dl.toStdString();
    o.reasonLabel = rl.toStdString();
    o.locationLabel = ll.toStdString();
  }
  if (font.isEmpty() && !(latin1(reason->text()) && latin1(location->text())) && visible->isChecked() && !seal) {
    QMessageBox::warning(parent, title, SignDialogs::tr("Choose a font for Chinese text first (Tools > Text Font for CJK)."));
    return false;
  }
  if (seal) {
    o.page = seal->page;
    o.sealAnnot = seal->annot;
    o.sealText = seal->text.toStdString();
    o.sealTemplate = seal->templateId.toStdString();
    o.sealUser = user;
    if (recordHost && recordHost->isChecked()) o.sealHost = host;
    if (recordHost) set.setValue("seal/recordHost", recordHost->isChecked());
  } else if (visible->isChecked()) {
    o.visible = true;
    o.page = int(pageBox->value()) - 1;
    if (rect) {
      o.rect = *rect;
    } else {
      SizeF ps = doc.pageSize(o.page);
      // 200 x 60 pt half an inch from the edges, smaller on small pages
      const float w = std::min(200.f, ps.width * 0.6f), h = std::min(60.f, ps.height * 0.25f),
                  m = std::min(36.f, ps.width * 0.05f);
      int c = corner->currentIndex();
      float x = (c == 0 || c == 2) ? ps.width - m - w : m;
      float y = (c >= 2) ? ps.height - m : m + h;
      o.rect = RectF{x, y, x + w, y - h};
    }
    if (!image->text().isEmpty()) o.imagePath = image->text().toStdString();
    set.setValue("sign/image", image->text());
  }

  QFileInfo fi(path.isEmpty() ? SignDialogs::tr("Untitled") + ".pdf" : path);
  QString suggested = (path.isEmpty() ? set.value("lastDir").toString() : fi.absolutePath()) + "/" +
                      fi.completeBaseName() + (seal ? SignDialogs::tr("-sealed") : SignDialogs::tr("-signed")) + ".pdf";
  QString outPath = QFileDialog::getSaveFileName(parent, SignDialogs::tr("Save Signed Copy"), suggested,
                                                 SignDialogs::tr("PDF files (*.pdf)"));
  if (outPath.isEmpty()) return false;

  QApplication::setOverrideCursor(Qt::WaitCursor);
  std::vector<uint8_t> in;
  if (doc.modified() || path.isEmpty() || !readFileBytes(path, &in))
    in = doc.saveToMemory(hadSignatures && !doc.needsFullSave());
  std::vector<uint8_t> out;
  bool ok = !in.empty() && signPdf(in, o, &out, &err);
  std::fill(o.password.begin(), o.password.end(), '\0');  // a .pfx password or PIN: not kept
  o.password.clear();
  QApplication::restoreOverrideCursor();
  if (!ok) {
    if (seal) logSeal(parent, *seal, outPath, o, nullptr, err.empty() ? "signing failed" : err);
    QMessageBox::warning(parent, title, SignDialogs::tr("The document was not signed: %1").arg(errorText(err)));
    return false;
  }
  Document::releaseFile(outPath.toStdString());  // e.g. signed in place: our own open file
  QSaveFile f(outPath);
  if (!f.open(QIODevice::WriteOnly) ||
      f.write(reinterpret_cast<const char*>(out.data()), qint64(out.size())) != qint64(out.size()) || !f.commit()) {
    if (seal) logSeal(parent, *seal, outPath, o, nullptr, "cannot write the file");
    QMessageBox::warning(parent, title, SignDialogs::tr("Cannot write %1.").arg(QDir::toNativeSeparators(outPath)));
    return false;
  }
  if (seal) logSeal(parent, *seal, outPath, o, &out, {});
  if (signedPath) *signedPath = outPath;
  return true;
}

void showSignaturesDialog(QWidget* parent, Document& doc, const QString& path) {
  const QString title = SignDialogs::tr("Signatures");
  std::vector<uint8_t> bytes = savedBytes(doc, path);
  std::vector<SignatureInfo> sigs;
  std::string err;
  const bool plugin = signPluginAvailable();
  QApplication::setOverrideCursor(Qt::WaitCursor);
  if (plugin)
    verifySignatures(bytes, &sigs, &err);
  else
    sigs = readSignatures(bytes, &err);
  QApplication::restoreOverrideCursor();
  if (sigs.empty()) {
    QMessageBox::information(parent, title, SignDialogs::tr("This document has no digital signatures."));
    return;
  }

  QDialog dlg(parent);
  dlg.setWindowTitle(title);
  auto* v = new QVBoxLayout(&dlg);
  auto* list = new QListWidget;
  for (const auto& s : sigs) {
    QString who = QString::fromStdString(commonName(s.signer.empty() ? s.name : s.signer));
    auto* it = new QListWidgetItem(QStringLiteral("●  ") + (who.isEmpty() ? QString::fromStdString(s.fieldName) : who) +
                                   QStringLiteral("  —  ") + statusText(s));
    it->setForeground(statusColor(s.status));
    list->addItem(it);
  }
  list->setMinimumWidth(460);
  list->setMaximumHeight(qMax(80, int(sigs.size()) * 26 + 8));
  v->addWidget(list);
  auto* info = new QLabel;
  info->setWordWrap(true);
  info->setTextInteractionFlags(Qt::TextSelectableByMouse);
  info->setAlignment(Qt::AlignTop | Qt::AlignLeft);
  info->setMinimumHeight(170);
  v->addWidget(info, 1);
  if (!plugin) {
    auto* note = new QLabel(pluginMissing());
    note->setWordWrap(true);
    note->setForegroundRole(QPalette::PlaceholderText);
    v->addWidget(note);
  } else if (doc.modified()) {
    auto* note = new QLabel(SignDialogs::tr("Shows the saved file; unsaved changes are not included."));
    note->setWordWrap(true);
    note->setForegroundRole(QPalette::PlaceholderText);
    v->addWidget(note);
  }
  auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
  QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  v->addWidget(bb);
  QObject::connect(list, &QListWidget::currentRowChanged, &dlg, [&](int row) {
    info->setText(row >= 0 && row < int(sigs.size()) ? details(sigs[size_t(row)]) : QString());
  });
  list->setCurrentRow(0);
  dlg.exec();
}

void showSealLogDialog(QWidget* parent) {
  const QString title = SignDialogs::tr("Seal Usage Log");
  std::vector<SealLogEntry> log;
  int bad = -1;
  std::string err;
  const QString path = sealLogPath();
  if (!readSealLog(path.toStdString(), &log, &bad, &err)) {
    QMessageBox::warning(parent, title, QString::fromStdString(err));
    return;
  }
  QDialog dlg(parent);
  dlg.setWindowTitle(title);
  auto* v = new QVBoxLayout(&dlg);
  auto* state = new QLabel;
  state->setWordWrap(true);
  QPalette pal = state->palette();
  if (log.empty()) {
    state->setText(SignDialogs::tr("No seal has been used on this computer yet."));
  } else if (bad < 0) {
    state->setText(SignDialogs::tr("%n use(s) recorded. The log is complete: no entry was changed or removed.", nullptr,
                                   int(log.size())));
    pal.setColor(QPalette::WindowText, QColor(0x34, 0xC7, 0x59));
  } else {
    state->setText(SignDialogs::tr("Entry %1 was changed, or an entry before it was removed or moved. Entries from there on "
                                   "cannot be trusted.")
                       .arg(bad + 1));
    pal.setColor(QPalette::WindowText, QColor(0xFF, 0x3B, 0x30));
  }
  state->setPalette(pal);
  v->addWidget(state);
  auto* list = new QTreeWidget;
  list->setRootIsDecorated(false);
  list->setUniformRowHeights(true);
  static const char* const kColumns[] = {
      QT_TRANSLATE_NOOP("SignDialogs", "Time"), QT_TRANSLATE_NOOP("SignDialogs", "File"),
      QT_TRANSLATE_NOOP("SignDialogs", "Page"), QT_TRANSLATE_NOOP("SignDialogs", "Stamp"),
      QT_TRANSLATE_NOOP("SignDialogs", "Certificate"), QT_TRANSLATE_NOOP("SignDialogs", "User"),
      QT_TRANSLATE_NOOP("SignDialogs", "Result")};
  QStringList columns;
  for (const char* c : kColumns) columns << SignDialogs::tr(c);
  list->setHeaderLabels(columns);
  for (size_t i = log.size(); i-- > 0;) {  // newest first
    const SealLogEntry& e = log[i];
    QString stamp = QString::fromStdString(e.text);
    if (!e.templateId.empty()) stamp += " [" + QString::fromStdString(e.templateId) + "]";
    QString result = QString::fromStdString(e.result);
    if (e.result == "signed") result = SignDialogs::tr("Signed");
    else if (e.result.rfind("failed: ", 0) == 0) result = SignDialogs::tr("Failed: %1").arg(QString::fromStdString(e.result.substr(8)));
    const QString cells[] = {QString::fromStdString(e.time), QString::fromStdString(e.file), QString::number(e.page), stamp,
                             QString::fromStdString(commonName(e.cert)), QString::fromStdString(e.user), result};
    auto* it = new QTreeWidgetItem(list);
    for (int c = 0; c < 7; ++c) {
      it->setText(c, cells[c]);
      if (bad >= 0 && int(i) >= bad) it->setForeground(c, QColor(0xFF, 0x3B, 0x30));
    }
    it->setToolTip(4, QString::fromStdString(e.cert));
  }
  list->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  list->setMinimumSize(640, 240);
  v->addWidget(list, 1);
  auto* note = new QLabel(SignDialogs::tr("Kept on this computer in %1. EasyPdf only adds entries; the signed record in each "
                                          "PDF is the proof.")
                              .arg(QDir::toNativeSeparators(path)));
  note->setWordWrap(true);
  note->setForegroundRole(QPalette::PlaceholderText);
  note->setTextInteractionFlags(Qt::TextSelectableByMouse);
  v->addWidget(note);
  auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
  QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  v->addWidget(bb);
  dlg.exec();
}
