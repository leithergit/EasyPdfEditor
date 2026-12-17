// EasyPdf Editor - menu actions for the optional plugins (sign, ocr, office, xfa).
// Each one only calls the plugin's own dialog (signdialogs.h, ocrdialogs.h, convertdialogs.h);
// nothing here loads a plugin, so the window starts as fast without them as with them.
#include <QMessageBox>
#include <QSettings>
#include <QStatusBar>

#include "convertdialogs.h"
#include "easypdf/annotprops.h"
#include "mainwindow.h"
#include "ocrdialogs.h"
#include "signdialogs.h"

using namespace easypdf;

// Plugins that read the file on disk need the current tab saved: asks, saves, false on cancel.
bool MainWindow::ensureSaved(const QString& title) {
  if (!cur_->dirty && !cur_->path.isEmpty()) return true;
  if (QMessageBox::question(this, title, tr("%1 works on the saved file. Save %2 first?").arg(title, cur_->name()),
                            QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Save) != QMessageBox::Save)
    return false;
  return save();
}

// A plugin wrote `path`: show it in a tab. When that file is already open (signed in place,
// or an output chosen over an open file), that tab is reloaded from disk, or its next save
// would write the old content back over the new file.
void MainWindow::openResult(const QString& path) {
  if (int i = tabOfFile(path); i >= 0) {
    DocumentTab* t = tabAt(i);
    std::string err;
    auto d = Document::open(path.toStdString(), t->doc->password(), &err);
    setCurrentIndex(i);
    if (!d) return;  // the tab stays as it was
    setDocument(std::move(d), path, true);
    t->history.clear();
    t->dirty = false;
    updateTitle();
    updateActions();
    statusBar()->showMessage(tr("Reloaded %1").arg(t->name()), 6000);
    return;
  }
  openFile(path);
}

// The sign dialogs read the saved file unless the document says it changed: an edit made
// through a transform, OCR or undo marks only the tab.
static void markChanged(DocumentTab* t) {
  if (t->dirty) t->doc->setModified(true);
}

void MainWindow::signDigitally() {
  markChanged(cur_);
  QString signedPath;
  if (signDocumentDialog(this, *cur_->doc, cur_->path, &signedPath, view_->currentPage(), nullptr, cjkFont_))
    openResult(signedPath);  // the signed copy, in a tab of its own (or this tab, signed in place)
}

// The text a seal is known by: ring text and centre text, or the stamp's comment (a picture).
static QString sealText(const AnnotProps& p, const std::string& contents) {
  QString ring = QString::fromStdString(p.ringText).simplified(), text = QString::fromStdString(p.text).simplified();
  QString t = ring.isEmpty() ? text : text.isEmpty() ? ring : ring + ' ' + text;
  return t.isEmpty() ? QString::fromStdString(contents).simplified() : t;
}

// The template a stamp was placed from. TODO(p7-vault merge): return the props' template id
// (QString::fromStdString(p.templateId)) once AnnotProps carries it.
static QString sealTemplateId(const AnnotProps& p) { return QString::fromStdString(p.templateId); }

void MainWindow::stampAndSign(int page, int index) {
  if (!cur_) return;
  if (page < 0) page = view_->selectedAnnotPage(), index = view_->selectedAnnotIndex();
  Document& d = *cur_->doc;
  AnnotProps props;
  std::string contents;
  bool stamp = false;
  if (page >= 0)
    for (const AnnotInfo& a : d.annotations(page))
      if (a.index == index) stamp = a.type == AnnotType::Stamp, contents = a.contents;
  if (stamp && d.annotProps(page, index, &props) && props.isTextBox) stamp = false;
  if (!stamp) {
    QMessageBox::information(this, tr("Stamp and Sign"),
                             tr("Select a stamp on the page first (or right-click it), then choose Stamp and Sign."));
    return;
  }
  SealRequest r;
  r.page = page;
  r.annot = index;
  r.text = sealText(props, contents);
  r.templateId = sealTemplateId(props);
  markChanged(cur_);
  QString signedPath;
  if (signDocumentDialog(this, d, cur_->path, &signedPath, page, nullptr, cjkFont_, &r))
    openResult(signedPath);  // the sealed copy (or this tab, sealed in place)
}

void MainWindow::showSealLog() { showSealLogDialog(this); }

void MainWindow::showSignatures() {
  markChanged(cur_);
  showSignaturesDialog(this, *cur_->doc, cur_->path);
}

void MainWindow::recognizeText() {
  std::vector<uint8_t> before;
  QString summary;
  auto nd = ocrDialog(this, *cur_->doc, view_->currentPage(), &before, &summary);
  if (!nd) return;
  cur_->history.push(std::move(before));
  setDocument(std::move(nd), cur_->path, true);
  cur_->dirty = true;
  updateTitle();
  statusBar()->showMessage(summary, 8000);
}

void MainWindow::recognizedText() { ocrTextDialog(this, *cur_->doc, view_->currentPage()); }

void MainWindow::convertToPdf() {
  const QString pdf = convertToPdfDialog(this);
  if (!pdf.isEmpty()) openResult(pdf);
}

void MainWindow::exportOffice() {
  if (ensureSaved(tr("Export to Office"))) exportOfficeDialog(this, cur_->path);
}

void MainWindow::xfaExportData() {
  if (ensureSaved(tr("Export XFA Data")))
    xfaExportDataDialog(this, cur_->path, QString::fromStdString(cur_->doc->password()));
}

void MainWindow::xfaImportData() {
  if (!ensureSaved(tr("Import XFA Data"))) return;
  const QString out = xfaImportDataDialog(this, cur_->path, QString::fromStdString(cur_->doc->password()));
  if (!out.isEmpty()) openResult(out);
}

void MainWindow::xfaLayout() {
  if (!ensureSaved(tr("Lay Out XFA Form"))) return;
  const QString out = xfaLayoutDialog(this, cur_->path, QString::fromStdString(cur_->doc->password()));
  if (!out.isEmpty()) openResult(out);
}
