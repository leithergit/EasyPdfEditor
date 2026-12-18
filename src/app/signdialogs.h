#pragma once
// Digital signature dialogs (sign, list/verify). Free functions, independent of MainWindow:
// the main window wires them into its menus. Both need the optional "sign" plugin
// (<app>/plugins/sign); without it they say in one sentence how to add it.
#include <QString>

#include "easypdf/document.h"

class QWidget;

// Asks for a certificate (Windows store / smart card, or a .pfx/.p12 file), reason,
// location and an optional visible signature, then where to save, and writes a signed
// copy. The signed bytes are the file at `path` when the document has no unsaved changes;
// otherwise the document is saved first (incrementally when it is already signed, so the
// earlier signatures stay checkable). `page` (0-based) and `rect` (page space) preset a
// visible signature, e.g. from a rectangle drawn on the page; rect == nullptr places it in a
// page corner. `cjkFont`: .ttf/.ttc for Chinese text in the visible signature.
// Returns true when a signed copy was written; *signedPath is its path.
// A seal (stamp and sign): the stamp annotation `annot` (index as in Document::annotations) on
// `page` becomes the visible signature with the same look, and its use is recorded.
struct SealRequest {
  int page = 0, annot = -1;
  QString text;        // what the stamp says (ring text and centre text)
  QString templateId;  // the stamp template it came from, if known
  // A protected seal (0.7): the key that opened it signs (no certificate is asked for), and the
  // seal id, the authorised person and how the use was confirmed are recorded.
  const struct SealUse* use = nullptr;
};

// seal != nullptr: stamp and sign (no appearance options; page and rect are ignored). Every
// attempt that gets past the dialogs (signed or failed) is added to the seal usage log.
bool signDocumentDialog(QWidget* parent, easypdf::Document& doc, const QString& path, QString* signedPath,
                        int page = 0, const easypdf::RectF* rect = nullptr, const QString& cjkFont = {},
                        const SealRequest* seal = nullptr);

// <settings folder>/stamps/usage.log
QString sealLogPath();
// Lists the seal usage log (read only) and says whether its chain is intact.
void showSealLogDialog(QWidget* parent);

// Lists the signatures of the saved file (`path`, or the bytes the document was opened from)
// with their status, and shows the details of the selected one.
void showSignaturesDialog(QWidget* parent, easypdf::Document& doc, const QString& path = {});

// True when the "sign" plugin is installed (cheap: looks for the file, does not load it).
bool signingAvailable();
