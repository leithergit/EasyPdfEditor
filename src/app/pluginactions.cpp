// EasyPdf Editor - menu actions for the optional plugins (sign, ocr, office, xfa).
// Each one only calls the plugin's own dialog (signdialogs.h, ocrdialogs.h, convertdialogs.h);
// nothing here loads a plugin, so the window starts as fast without them as with them.
#include <QMessageBox>
#include <QSettings>
#include <QStatusBar>

#include "convertdialogs.h"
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

void MainWindow::signDigitally() {
  QString signedPath;
  if (!signDocumentDialog(this, *cur_->doc, cur_->path, &signedPath, view_->currentPage(), nullptr, cjkFont_))
    return;
  // The dialog may have saved the tab's own file first.
  if (!cur_->path.isEmpty() && signedPath != cur_->path && cur_->dirty) cur_->dirty = false, updateTitle();
  openFile(signedPath);  // the signed copy, in a tab of its own (or the same tab, signed in place)
}

void MainWindow::showSignatures() { showSignaturesDialog(this, *cur_->doc, cur_->path); }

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
  if (!pdf.isEmpty()) openFile(pdf);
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
  if (!out.isEmpty()) openFile(out);
}

void MainWindow::xfaLayout() {
  if (!ensureSaved(tr("Lay Out XFA Form"))) return;
  const QString out = xfaLayoutDialog(this, cur_->path, QString::fromStdString(cur_->doc->password()));
  if (!out.isEmpty()) openFile(out);
}
