// Protected seals (0.7): the dialogs around easypdf/sealauth.h. See sealdialogs.h.
#include "sealdialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateEdit>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cstring>

#include "dialogs.h"
#include "easypdf/seallog.h"
#include "easypdf/signature.h"
#include "qrcodegen.h"

using namespace easypdf;

namespace {
struct SealDialogs {
  Q_DECLARE_TR_FUNCTIONS(SealDialogs)
};

void wipe(std::string& s) {
  volatile char* p = s.empty() ? nullptr : &s[0];
  for (size_t i = 0; i < s.size(); ++i) p[i] = 0;
  s.clear();
}
std::string take(QLineEdit* e) {  // the text, and the field emptied
  std::string s = e->text().toStdString();
  e->setText(QString(e->text().size(), QChar(' ')));
  e->clear();
  return s;
}
int64_t now() { return QDateTime::currentSecsSinceEpoch(); }
QString q(const std::string& s) { return QString::fromStdString(s); }
QString cn(const std::string& subject) { return q(commonName(subject)); }

// OK / Cancel added by hand, so the dialog can be shown again after a refused answer.
QPushButton* buttons(FormDialog& dlg, const QString& ok) {
  auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  QPushButton* b = bb->button(QDialogButtonBox::Ok);
  b->setText(ok);
  bb->button(QDialogButtonBox::Cancel)->setText(SealDialogs::tr("Cancel"));
  QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
  QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  dlg.form()->addRow(bb);
  for (QPushButton* other : dlg.findChildren<QPushButton*>()) other->setAutoDefault(false);  // Return: OK only
  b->setDefault(true);  // once it is in the dialog
  return b;
}
QLabel* label(const QString& text, const char* name = nullptr) {
  auto* l = new QLabel(text);
  l->setWordWrap(true);
  if (name) l->setObjectName(name);
  return l;
}

// The plugin with the key functions protected seals need; false after saying what is missing.
bool keyPlugin(QWidget* parent, const QString& title, unsigned need) {
  if (!signPluginAvailable()) {
    QMessageBox::information(parent, title,
                             pluginMissingText(SealDialogs::tr("The digital signature plugin is not installed."), "sign"));
    return false;
  }
  if ((sealKeyFunctions() & need) != need) {
    QMessageBox::information(parent, title, SealDialogs::tr("The digital signature plugin is too old for protected seals. "
                                                  "Install the one that came with this version."));
    return false;
  }
  return true;
}

QString keyError(const std::string& e) {
  const QString s = q(e);
  if (s == "signing was cancelled") return SealDialogs::tr("The PIN prompt was cancelled.");
  if (s.startsWith("wrong password")) return SealDialogs::tr("Wrong password.");
  if (s == "wrong PIN") return SealDialogs::tr("Wrong PIN.");
  if (s == "certificate not found") return SealDialogs::tr("The certificate was not found (was the card removed?).");
  return s;
}

QString dateText(int64_t t) { return QLocale().toString(QDateTime::fromSecsSinceEpoch(t).date(), QLocale::ShortFormat); }

// Certificate rows: the plugin's (by certId) and files (by index into `files`).
constexpr int kIdRole = Qt::UserRole, kFileRole = Qt::UserRole + 1;
}  // namespace

SealUse::~SealUse() {
  wipe(password);
  look.text.assign(look.text.size(), '\0');
  look.ringText.assign(look.ringText.size(), '\0');
}

// ------------------------------------------------------------------ texts and pictures
QString sealProblem(SealStatus s, int64_t lockedUntil) {
  switch (s) {
    case SealStatus::NotFound: return SealDialogs::tr("The protected seal was not found.");
    case SealStatus::Damaged: return SealDialogs::tr("The protected seal file is damaged or was changed.");
    case SealStatus::Unsupported: return SealDialogs::tr("The protected seal needs a newer version of EasyPdf Editor.");
    case SealStatus::NoPlugin:
      return SealDialogs::tr("Protected seals need the digital signature plugin of this version.");
    case SealStatus::Unsigned: return SealDialogs::tr("The protected seal carries no administrator signature, so it cannot be used.");
    case SealStatus::BadSignature:
      return SealDialogs::tr("The administrator signature of the protected seal is not valid: the file was changed.");
    case SealStatus::AdminNotTrusted:
      return SealDialogs::tr("The administrator of this seal is not trusted on this computer. Import the seal again and "
                   "compare the administrator's fingerprint.");
    case SealStatus::NotYetValid: return SealDialogs::tr("The protected seal is not valid yet.");
    case SealStatus::Expired: return SealDialogs::tr("The protected seal has expired.");
    case SealStatus::ClockBack:
      return SealDialogs::tr("This computer's clock was moved back. Set the right time, then try again.");
    case SealStatus::LockedOut:
      return SealDialogs::tr("Too many wrong codes. The seal is locked until %1.")
          .arg(QDateTime::fromSecsSinceEpoch(lockedUntil).toString("HH:mm"));
    case SealStatus::StateDamaged: return SealDialogs::tr("The seal use record on this computer was changed.");
    case SealStatus::NotAuthorized: return SealDialogs::tr("This certificate is not authorised to use the seal.");
    case SealStatus::KeyFailed: return SealDialogs::tr("The key could not open the seal.");
    case SealStatus::WrongCode: return SealDialogs::tr("Wrong code.");
    case SealStatus::CodeUsed: return SealDialogs::tr("This code was already used. Wait for the next code on the phone.");
    case SealStatus::WriteFailed: return SealDialogs::tr("Cannot write the protected seal.");
    default: return QString();
  }
}

QString sealToolTip(const SealInfo& i) {
  QString valid = i.notAfter ? SealDialogs::tr("Valid %1 to %2").arg(dateText(i.notBefore), dateText(i.notAfter))
                             : SealDialogs::tr("Valid from %1, permanent").arg(dateText(i.notBefore));
  QStringList people;
  for (const SealCert& c : i.authorized) people << cn(c.subject);
  return SealDialogs::tr("Protected seal: each use needs an authorised key and a code") + "\n" + valid + "\n" +
         SealDialogs::tr("Authorised: %1").arg(people.join(", ")) + "\n" + SealDialogs::tr("Administrator: %1").arg(cn(i.admin.subject));
}

// A shield with a key cut out of it (drawn, 14 x 14).
QIcon sealIcon(const QColor& ink) {
  QPixmap pm(QSize(14, 14) * 2);
  pm.setDevicePixelRatio(2);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing);
  QPainterPath shield;
  shield.moveTo(7, 0.8);
  shield.cubicTo(8.8, 2.0, 10.6, 2.4, 12.4, 2.4);
  shield.lineTo(12.4, 6.6);
  shield.cubicTo(12.4, 9.8, 10.2, 12.0, 7, 13.3);
  shield.cubicTo(3.8, 12.0, 1.6, 9.8, 1.6, 6.6);
  shield.lineTo(1.6, 2.4);
  shield.cubicTo(3.4, 2.4, 5.2, 2.0, 7, 0.8);
  p.setPen(Qt::NoPen);
  p.setBrush(ink);
  p.drawPath(shield);
  p.setCompositionMode(QPainter::CompositionMode_Clear);
  p.setBrush(Qt::black);
  p.drawEllipse(QPointF(7, 5.3), 1.9, 1.9);       // the key's bow
  p.drawRect(QRectF(6.35, 6.6, 1.3, 4.6));         // shaft
  p.drawRect(QRectF(7.5, 8.6, 1.5, 1.0));          // bit
  p.drawRect(QRectF(7.5, 10.2, 1.1, 1.0));
  p.setCompositionMode(QPainter::CompositionMode_SourceOver);
  p.setBrush(ink);
  p.drawEllipse(QPointF(7, 5.3), 0.7, 0.7);        // the bow's hole
  return QIcon(pm);
}

QImage qrCodeImage(const std::string& text, int scale) {
  static uint8_t qr[qrcodegen_BUFFER_LEN_MAX], tmp[qrcodegen_BUFFER_LEN_MAX];
  QImage img;
  if (qrcodegen_encodeText(text.c_str(), tmp, qr, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX,
                           qrcodegen_Mask_AUTO, true)) {
    const int n = qrcodegen_getSize(qr), m = 4;
    img = QImage((n + 2 * m) * scale, (n + 2 * m) * scale, QImage::Format_Grayscale8);
    img.fill(255);
    for (int y = 0; y < n; ++y)
      for (int x = 0; x < n; ++x)
        if (qrcodegen_getModule(qr, x, y))
          for (int dy = 0; dy < scale; ++dy)
            std::memset(img.scanLine((y + m) * scale + dy) + (x + m) * scale, 0, size_t(scale));
  }
  volatile uint8_t* a = qr;  // the text holds the seal's key
  volatile uint8_t* b = tmp;
  for (size_t i = 0; i < sizeof qr; ++i) a[i] = 0, b[i] = 0;
  return img;
}

// ------------------------------------------------------------------ using
bool useProtectedSealDialog(QWidget* parent, const QString& dir, const QString& name, SealUse* out) {
  const QString title = SealDialogs::tr("Use Protected Seal");
  if (!keyPlugin(parent, title, kSealDecrypt | kSealVerifyWith)) return false;
  const std::string d = dir.toStdString(), n = name.toStdString();
  SealInfo info;
  SealStatus st = readSealInfo(sealFile(d, n), sealAdminsDir(d), false, &info);
  if (st != SealStatus::Ok) {
    QMessageBox::warning(parent, title, sealProblem(st));
    return false;
  }
  // the key: by itself when the plugin lists exactly one authorised key
  const std::vector<std::string> keys = authorizedKeys(info);
  QString certId, pfx;
  std::string pw;
  if (keys.size() == 1) {
    certId = q(keys[0]);
  } else {
    std::vector<SigningCert> certs;
    listSigningCerts(&certs);
    FormDialog dlg(parent, title);
    dlg.setObjectName("sealKeyDialog");
    dlg.addNote(SealDialogs::tr("Choose your key for the seal “%1”.").arg(name));
    auto* key = new QComboBox;
    key->setObjectName("sealKey");
    for (const std::string& k : keys)
      for (const SigningCert& c : certs)
        if (c.id == k) key->addItem(cn(c.subject), q(k));
    key->addItem(SealDialogs::tr("Certificate file (.pfx, .p12)"), QString());
    dlg.form()->addRow(SealDialogs::tr("Key:"), key);
    auto* fileRow = new QWidget;
    auto* fl = new QHBoxLayout(fileRow);
    fl->setContentsMargins(0, 0, 0, 0);
    auto* file = new QLineEdit(QSettings().value("sign/pfx").toString());
    file->setObjectName("sealPfx");
    auto* choose = new QPushButton(SealDialogs::tr("Choose..."));
    fl->addWidget(file, 1);
    fl->addWidget(choose);
    QObject::connect(choose, &QPushButton::clicked, &dlg, [&dlg, file] {
      const QString f = QFileDialog::getOpenFileName(&dlg, SealDialogs::tr("Certificate File"), QFileInfo(file->text()).absolutePath(),
                                                     SealDialogs::tr("Certificate files (*.pfx *.p12);;All files (*)"));
      if (!f.isEmpty()) file->setText(f);
    });
    dlg.form()->addRow(SealDialogs::tr("File:"), fileRow);
    QLineEdit* pass = dlg.addText(SealDialogs::tr("Password:"));
    pass->setEchoMode(QLineEdit::Password);
    if (keys.empty())
      dlg.addNote(SealDialogs::tr("None of the keys on this computer is authorised for this seal; a certificate file of an "
                        "authorised person works too."));
    auto update = [&] {
      const bool f = key->currentData().toString().isEmpty();
      dlg.form()->setRowVisible(fileRow, f);
      dlg.form()->setRowVisible(pass, f);
    };
    QObject::connect(key, &QComboBox::currentIndexChanged, &dlg, update);
    update();
    buttons(dlg, SealDialogs::tr("Continue"));
    for (;;) {
      if (dlg.exec() != QDialog::Accepted) return false;
      certId = key->currentData().toString();
      if (!certId.isEmpty() || QFileInfo(file->text()).isFile()) break;
      QMessageBox::warning(&dlg, title, SealDialogs::tr("Choose a certificate file (.pfx or .p12)."));
    }
    if (certId.isEmpty()) pfx = file->text(), pw = take(pass);
  }
  // the key decrypts (the operating system asks for its PIN), then the code
  SealSession s;
  std::string err;
  st = openProtectedSeal(d, n, certId.toStdString(), pfx.toStdString(), pw, now(), &s, &err);
  if (st != SealStatus::Ok) {
    wipe(pw);
    QString m = sealProblem(st, s.lockedUntil());
    if (st == SealStatus::KeyFailed && !err.empty()) m += ' ' + keyError(err);
    QMessageBox::warning(parent, title, m);
    return false;
  }
  std::string auth;
  if (!s.needsCode()) {
    st = confirmSealUse(d, s, std::string(), now(), &auth);
  } else {
    FormDialog dlg(parent, title);
    dlg.setObjectName("sealCodeDialog");
    dlg.form()->addRow(label(SealDialogs::tr("<b>%1</b>, used by %2").arg(name.toHtmlEscaped(), cn(s.authorized()).toHtmlEscaped())));
    dlg.addNote(SealDialogs::tr("Enter the %1-digit code that the authenticator app on the custodian's phone shows for this seal, "
                      "or one of its recovery codes.").arg(s.info().digits));
    QLineEdit* code = dlg.addText(SealDialogs::tr("Code:"));
    code->setObjectName("sealCode");
    code->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    QLabel* problem = label(QString(), "sealCodeProblem");
    problem->setStyleSheet("color: #d70015;");  // the system red
    dlg.form()->addRow(problem);
    problem->hide();
    buttons(dlg, SealDialogs::tr("Stamp and Sign"));
    for (;;) {
      if (dlg.exec() != QDialog::Accepted) {
        wipe(pw);
        return false;
      }
      std::string c = take(code);
      st = confirmSealUse(d, s, c, now(), &auth);
      wipe(c);
      if (st != SealStatus::WrongCode && st != SealStatus::CodeUsed) break;
      problem->setText(sealProblem(st));
      problem->show();
    }
  }
  if (st != SealStatus::Ok) {
    wipe(pw);
    QMessageBox::warning(parent, title, sealProblem(st, s.lockedUntil()));
    return false;
  }
  out->name = name;
  out->sealId = q(s.info().id);
  out->certId = certId, out->pfxPath = pfx;
  out->password.swap(pw);
  out->authorized = q(s.authorized());
  out->auth = q(auth);
  out->look = s.look();
  return true;
}

// ------------------------------------------------------------------ creating
bool newProtectedSealDialog(QWidget* parent, const QString& dir, const AnnotProps& look, QString* nameOut) {
  const QString title = SealDialogs::tr("New Protected Seal");
  if (!keyPlugin(parent, title, kSealCertDer | kSealEncryptTo | kSealVerifyWith)) return false;
  std::vector<SigningCert> certs;
  listSigningCerts(&certs);
  std::vector<SealCert> files;  // certificates added from files
  QSettings set;

  FormDialog dlg(parent, title);
  dlg.setObjectName("newSealDialog");
  QLineEdit* name = dlg.addText(SealDialogs::tr("Name:"), QString::fromStdString(look.text).simplified());
  name->setObjectName("sealName");
  auto* from = new QDateEdit(QDate::currentDate());
  from->setObjectName("sealFrom");
  from->setCalendarPopup(true);
  dlg.form()->addRow(SealDialogs::tr("Valid from:"), from);
  auto* untilRow = new QWidget;
  auto* ul = new QHBoxLayout(untilRow);
  ul->setContentsMargins(0, 0, 0, 0);
  auto* until = new QDateEdit(QDate::currentDate().addYears(1));
  until->setObjectName("sealUntil");
  until->setCalendarPopup(true);
  auto* permanent = new QCheckBox(SealDialogs::tr("Permanent"));
  permanent->setObjectName("sealPermanent");
  ul->addWidget(until, 1);
  ul->addWidget(permanent);
  QObject::connect(permanent, &QCheckBox::toggled, until, &QWidget::setDisabled);
  dlg.form()->addRow(SealDialogs::tr("Valid until:"), untilRow);

  auto* peopleBox = new QWidget;
  auto* pl = new QVBoxLayout(peopleBox);
  pl->setContentsMargins(0, 0, 0, 0);
  auto* people = new QListWidget;
  people->setObjectName("sealPeople");
  people->setFixedHeight(96);
  auto addPerson = [people](const QString& text, const QString& id, int file, bool checked) {
    auto* it = new QListWidgetItem(text, people);
    it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
    it->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    it->setData(kIdRole, id);
    it->setData(kFileRole, file);
  };
  for (const SigningCert& c : certs) addPerson(cn(c.subject), q(c.id), -1, false);
  auto* pb = new QHBoxLayout;
  auto* addFile = new QPushButton(SealDialogs::tr("Add Certificate File..."));
  addFile->setObjectName("sealAddCert");
  pb->addWidget(addFile);
  QPushButton* makeKey = nullptr;
  if (sealKeyFunctions() & kSealCreateKey) {
    makeKey = new QPushButton(SealDialogs::tr("Make a TPM Key on This Computer..."));
    makeKey->setObjectName("sealMakeKey");
    pb->addWidget(makeKey);
  }
  pb->addStretch(1);
  pl->addWidget(people);
  pl->addLayout(pb);
  dlg.form()->addRow(SealDialogs::tr("Authorised people:"), peopleBox);

  auto* admin = new QComboBox;
  admin->setObjectName("sealAdmin");
  for (const SigningCert& c : certs)
    if (c.hasPrivateKey) admin->addItem(cn(c.subject), q(c.id));
  admin->addItem(SealDialogs::tr("Certificate file (.pfx, .p12)"), QString());
  const int last = admin->findData(set.value("sign/cert").toString());
  admin->setCurrentIndex(last >= 0 ? last : 0);
  dlg.form()->addRow(SealDialogs::tr("Administrator:"), admin);
  auto* fileRow = new QWidget;
  auto* fl = new QHBoxLayout(fileRow);
  fl->setContentsMargins(0, 0, 0, 0);
  auto* adminFile = new QLineEdit(set.value("sign/pfx").toString());
  adminFile->setObjectName("sealAdminPfx");
  auto* choose = new QPushButton(SealDialogs::tr("Choose..."));
  fl->addWidget(adminFile, 1);
  fl->addWidget(choose);
  dlg.form()->addRow(SealDialogs::tr("File:"), fileRow);
  QLineEdit* adminPw = dlg.addText(SealDialogs::tr("Password:"));
  adminPw->setObjectName("sealAdminPassword");
  adminPw->setEchoMode(QLineEdit::Password);
  auto* digits = new QComboBox;
  digits->setObjectName("sealDigits");
  digits->addItem(SealDialogs::tr("6 digits"), 6);
  digits->addItem(SealDialogs::tr("8 digits"), 8);
  dlg.form()->addRow(SealDialogs::tr("Code length:"), digits);
  auto* every = new QSpinBox;
  every->setObjectName("sealEvery");
  every->setRange(0, 480);
  every->setSpecialValueText(SealDialogs::tr("every use"));
  every->setSuffix(SealDialogs::tr(" min"));
  dlg.form()->addRow(SealDialogs::tr("One code covers continuous use for:"), every);
  dlg.addNote(SealDialogs::tr("Each use needs the key of an authorised person (with its PIN) and a code from the custodian's "
                    "phone, and is stamped, signed and logged. The administrator signs the seal file; nobody can "
                    "change it unnoticed."));
  auto update = [&] {
    const bool f = admin->currentData().toString().isEmpty();
    dlg.form()->setRowVisible(fileRow, f);
    dlg.form()->setRowVisible(adminPw, f);
  };
  QObject::connect(admin, &QComboBox::currentIndexChanged, &dlg, update);
  update();
  QObject::connect(choose, &QPushButton::clicked, &dlg, [&dlg, adminFile] {
    const QString f = QFileDialog::getOpenFileName(&dlg, SealDialogs::tr("Certificate File"), QFileInfo(adminFile->text()).absolutePath(),
                                                   SealDialogs::tr("Certificate files (*.pfx *.p12);;All files (*)"));
    if (!f.isEmpty()) adminFile->setText(f);
  });
  QObject::connect(addFile, &QPushButton::clicked, &dlg, [&] {
    const QString f = QFileDialog::getOpenFileName(&dlg, SealDialogs::tr("Certificate File"), QString(),
                                                   SealDialogs::tr("Certificates (*.cer *.crt *.der *.pem *.pfx *.p12);;All files (*)"));
    if (f.isEmpty()) return;
    std::string pw, e;
    const QString ext = QFileInfo(f).suffix().toLower();
    if (ext == "pfx" || ext == "p12") {
      bool ok = false;
      const QString p = QInputDialog::getText(&dlg, SealDialogs::tr("Certificate File"), SealDialogs::tr("Password of %1:").arg(QFileInfo(f).fileName()),
                                              QLineEdit::Password, QString(), &ok);
      if (!ok) return;
      pw = p.toStdString();
    }
    SealCert c;
    const bool loaded = loadSealCert(f.toStdString(), pw, &c, &e);
    wipe(pw);
    if (!loaded) {
      QMessageBox::warning(&dlg, title, SealDialogs::tr("This is not a certificate file: %1").arg(keyError(e)));
      return;
    }
    files.push_back(c);
    addPerson(cn(c.subject), QString(), int(files.size() - 1), true);
  });
  if (makeKey)
    QObject::connect(makeKey, &QPushButton::clicked, &dlg, [&] {
      bool ok = false;
      const QString who = QInputDialog::getText(&dlg, SealDialogs::tr("Make a Key"), SealDialogs::tr("Name on the certificate:"), QLineEdit::Normal,
                                                q(osUserName()), &ok).trimmed();
      if (!ok || who.isEmpty()) return;
      std::string id, e;
      bool onTpm = false;
      if (!sealCreateKey(who.toStdString(), 0, &id, &onTpm, &e)) {
        QMessageBox::warning(&dlg, title, SealDialogs::tr("The key was not made: %1").arg(keyError(e)));
        return;
      }
      addPerson(who, q(id), -1, true);
      admin->insertItem(admin->count() - 1, who, q(id));
      QMessageBox::information(&dlg, title, onTpm ? SealDialogs::tr("The key “%1” was made in this computer's TPM: it cannot be "
                                                           "copied off this computer.").arg(who)
                                                  : SealDialogs::tr("This computer has no TPM; the key “%1” was made in the "
                                                          "Windows certificate store instead.").arg(who));
    });
  buttons(dlg, SealDialogs::tr("Next"));

  NewSeal ns;
  QString listed;
  for (;;) {
    if (dlg.exec() != QDialog::Accepted) return false;
    QString problem;
    listed = q(stampTemplateName(name->text().trimmed().toStdString()));
    int checked = 0;
    for (int i = 0; i < people->count(); ++i) checked += people->item(i)->checkState() == Qt::Checked;
    if (listed.isEmpty()) problem = SealDialogs::tr("Choose a name for the seal.");
    else if (!checked) problem = SealDialogs::tr("Tick at least one person who may use the seal.");
    else if (!permanent->isChecked() && until->date() < from->date()) problem = SealDialogs::tr("The seal would end before it starts.");
    else if (admin->currentData().toString().isEmpty() && !QFileInfo(adminFile->text()).isFile())
      problem = SealDialogs::tr("Choose the administrator's certificate file (.pfx or .p12).");
    if (problem.isEmpty() && stampTemplateInfo(dir.toStdString(), listed.toStdString()).exists &&
        QMessageBox::question(&dlg, title, SealDialogs::tr("Replace the template “%1”?").arg(listed)) != QMessageBox::Yes)
      continue;
    if (problem.isEmpty()) {
      ns = NewSeal();
      for (int i = 0; i < people->count() && problem.isEmpty(); ++i) {
        const QListWidgetItem* it = people->item(i);
        if (it->checkState() != Qt::Checked) continue;
        const int f = it->data(kFileRole).toInt();
        SealCert c;
        std::string e;
        if (f >= 0) ns.authorized.push_back(files[size_t(f)]);
        else if (sealCertOfKey(it->data(kIdRole).toString().toStdString(), "", "", &c, &e)) ns.authorized.push_back(c);
        else problem = SealDialogs::tr("Cannot read the certificate of %1: %2").arg(it->text(), keyError(e));
      }
    }
    if (problem.isEmpty()) break;
    QMessageBox::warning(&dlg, title, problem);
  }
  ns.name = listed.toStdString();
  ns.look = look;
  ns.look.rect = RectF{};
  ns.look.templateId.clear();
  ns.notBefore = QDateTime(from->date(), QTime(0, 0)).toSecsSinceEpoch();
  ns.notAfter = permanent->isChecked() ? 0 : QDateTime(until->date(), QTime(23, 59, 59)).toSecsSinceEpoch();
  ns.digits = digits->currentData().toInt();
  ns.everyMinutes = every->value();
  ns.adminCertId = admin->currentData().toString().toStdString();
  if (ns.adminCertId.empty()) ns.adminPfx = adminFile->text().toStdString(), ns.adminPassword = take(adminPw);
  struct Wipe {
    NewSeal& s;
    ~Wipe() { wipe(s.adminPassword); }
  } wiper{ns};

  // Step 2: the key for the phone and the recovery codes, shown this once.
  SealSecrets sec;
  if (!newSealSecrets(&sec)) {
    QMessageBox::warning(parent, title, sealProblem(SealStatus::Unsupported));
    return false;
  }
  FormDialog show(parent, title);
  show.setObjectName("sealSecretsDialog");
  show.form()->addRow(label(SealDialogs::tr("<b>Scan this code with the authenticator app on the custodian's phone</b> "
                                  "(Google Authenticator, Microsoft Authenticator, Authy, ...).")));
  {
    std::string uri = otpauthUri(ns.name, sec.totp, ns.digits);
    QImage qr = qrCodeImage(uri, 4);
    wipe(uri);
    auto* pic = label(QString(), "sealQr");
    pic->setPixmap(QPixmap::fromImage(qr));
    pic->setAlignment(Qt::AlignCenter);
    show.form()->addRow(pic);
  }
  const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
  QString key = q(base32Encode(sec.totp)), grouped;
  for (int i = 0; i < key.size(); i += 4) grouped += key.mid(i, 4) + (i + 4 < key.size() ? " " : "");
  key.fill(QChar(' '));
  QLabel* keyLabel = label(grouped, "sealSecret");
  keyLabel->setFont(mono);
  keyLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
  show.form()->addRow(SealDialogs::tr("Or type this key:"), keyLabel);
  QString codes;
  for (size_t i = 0; i < sec.recovery.size(); ++i) codes += q(sec.recovery[i]) + (i % 2 ? "\n" : "    ");
  QLabel* codesLabel = label(codes.trimmed(), "sealRecovery");
  codesLabel->setFont(mono);
  codesLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
  show.form()->addRow(SealDialogs::tr("Recovery codes:"), codesLabel);
  QLabel* warn = label(SealDialogs::tr("Shown only this once. Write the recovery codes down and keep them apart from the phone: "
                             "each one works once instead of a code, e.g. when the phone is lost."));
  warn->setStyleSheet("color: #c93400;");  // the system orange
  show.form()->addRow(warn);
  auto* scanned = new QCheckBox(SealDialogs::tr("I have scanned the code with the phone"));
  scanned->setObjectName("sealScanned");
  show.form()->addRow(scanned);
  QLineEdit* code = show.addText(SealDialogs::tr("Code on the phone:"));
  code->setObjectName("sealSetupCode");
  code->setFont(mono);
  QPushButton* ok = buttons(show, SealDialogs::tr("Create Seal"));
  const int need = ns.digits;
  auto ready = [=] { ok->setEnabled(scanned->isChecked() && code->text().trimmed().size() == need); };
  QObject::connect(scanned, &QCheckBox::toggled, &show, ready);
  QObject::connect(code, &QLineEdit::textChanged, &show, ready);
  ready();
  for (;;) {
    if (show.exec() != QDialog::Accepted) {
      grouped.fill(QChar(' '));
      codes.fill(QChar(' '));
      return false;
    }
    std::string c = take(code);
    int64_t step = 0;
    const int64_t t = now();
    const bool good = checkSetupCode(sec, ns.digits, c, t, &step);
    wipe(c);
    if (!good) {
      QMessageBox::warning(&show, title, SealDialogs::tr("Wrong code. Check that the phone shows the code for “%1” and that "
                                               "its clock is right.").arg(listed));
      continue;
    }
    std::string id, err;
    const SealStatus st = createProtectedSeal(dir.toStdString(), ns, sec, step, t, &id, &err);
    if (st == SealStatus::Ok) break;
    QString m = sealProblem(st);
    if (!err.empty()) m += ' ' + keyError(err);
    QMessageBox::warning(&show, title, SealDialogs::tr("The seal was not created. %1").arg(m));
    if (st != SealStatus::KeyFailed) return false;
  }
  grouped.fill(QChar(' '));
  codes.fill(QChar(' '));
  keyLabel->clear();
  codesLabel->clear();
  if (nameOut) *nameOut = listed;
  return true;
}

// ------------------------------------------------------------------ importing
bool importProtectedSealDialog(QWidget* parent, const QString& dir, QString* nameOut) {
  const QString title = SealDialogs::tr("Import Protected Seal");
  if (!keyPlugin(parent, title, kSealVerifyWith)) return false;
  const QString f = QFileDialog::getOpenFileName(parent, title, QString(), SealDialogs::tr("Protected seals (*.stamp)"));
  if (f.isEmpty()) return false;
  const std::string d = dir.toStdString();
  SealInfo info;
  SealStatus st = readSealInfo(f.toStdString(), sealAdminsDir(d), true, &info);
  if (st == SealStatus::Ok && !info.signatureValid) st = SealStatus::BadSignature;
  if (st != SealStatus::Ok) {
    QMessageBox::warning(parent, title, sealProblem(st));
    return false;
  }
  const QString name = q(info.name);
  if (stampTemplateInfo(d, info.name).exists &&
      QMessageBox::question(parent, title, SealDialogs::tr("Replace the template “%1”?").arg(name)) != QMessageBox::Yes)
    return false;
  if (!info.adminTrusted) {
    QMessageBox box(QMessageBox::Question, title,
                    SealDialogs::tr("The seal “%1” was made by the administrator %2. Trust this administrator on this computer?")
                        .arg(name, cn(info.admin.subject)),
                    QMessageBox::Yes | QMessageBox::No, parent);
    box.setObjectName("sealTrustAdmin");
    box.setInformativeText(SealDialogs::tr("Compare this fingerprint with the administrator (e.g. by phone) first:\n%1")
                               .arg(q(fingerprintText(info.admin.thumbprint))));
    box.setDetailedText(sealToolTip(info));
    box.setDefaultButton(QMessageBox::No);
    if (box.exec() != QMessageBox::Yes) return false;
    std::string e;
    if (!trustSealAdmin(d, info.admin, &e)) {
      QMessageBox::warning(parent, title, q(e));
      return false;
    }
  }
  QDir().mkpath(dir);
  const QString dest = q(sealFile(d, info.name));
  if (QFileInfo(dest) != QFileInfo(f)) {
    QFile::remove(dest);
    if (!QFile::copy(f, dest)) {
      QMessageBox::warning(parent, title, sealProblem(SealStatus::WriteFailed));
      return false;
    }
  }
  if (nameOut) *nameOut = name;
  return true;
}
