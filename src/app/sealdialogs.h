#pragma once
// Protected seals (0.7, easypdf/sealauth.h): creating one, importing one from another computer,
// and the checks before each use (authorised key + PIN, then the custodian's code). Free
// functions like signdialogs.h; the property panel and the main window call them.
#include <QIcon>
#include <QImage>
#include <QString>
#include <string>

#include "easypdf/annotprops.h"
#include "easypdf/sealauth.h"

class QWidget;

// A confirmed use: what stamping and signing it needs. The password (a .pfx key) is wiped
// when this goes.
struct SealUse {
  QString name, sealId;
  QString certId, pfxPath;  // the key that opened it: it signs too
  std::string password;
  QString authorized;       // its certificate's subject
  QString auth;             // "totp", "totp-recent" or "recovery"
  easypdf::AnnotProps look;
  ~SealUse();
};

// Picks the key (by itself when the plugin lists only one authorised key), decrypts the seal
// (the operating system asks for the PIN), asks for the code. False: refused or cancelled (a
// message was shown).
bool useProtectedSealDialog(QWidget* parent, const QString& dir, const QString& name, SealUse* out);
// Makes a protected seal with the stamp `look`: name, validity, authorised people, administrator,
// code length and policy; then the QR code, Base32 key and recovery codes once; a code from the
// phone before it is saved. *name: the template name.
bool newProtectedSealDialog(QWidget* parent, const QString& dir, const easypdf::AnnotProps& look, QString* name);
// Adds a protected seal file from another computer (after checking its administrator signature
// and, the first time, the administrator's fingerprint). *name: the template name.
bool importProtectedSealDialog(QWidget* parent, const QString& dir, QString* name);

// In the UI language. lockedUntil: for LockedOut (Unix seconds).
QString sealProblem(easypdf::SealStatus s, int64_t lockedUntil = 0);
// Validity and authorised people, for the template list.
QString sealToolTip(const easypdf::SealInfo& info);
// The shield-and-key mark of a protected seal in the template list.
QIcon sealIcon(const QColor& ink);
// `text` as a QR code (medium error correction), `scale` pixels a module, 4 modules of margin.
QImage qrCodeImage(const std::string& text, int scale);
