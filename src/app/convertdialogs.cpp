#include "convertdialogs.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include "dialogs.h"
#include "easypdf/convert.h"
#include "easypdf/xfa.h"

namespace {

struct Convert {
  Q_DECLARE_TR_FUNCTIONS(Convert)
};

QString lastDir() { return QSettings().value("lastDir").toString(); }

// Modal progress for work done on this thread; the callback pumps events so Cancel works.
class Progress {
 public:
  Progress(QWidget* parent, const QString& text) : dlg_(text, Convert::tr("Cancel"), 0, 0, parent) {
    dlg_.setWindowModality(Qt::WindowModal);
    dlg_.setMinimumDuration(300);
    dlg_.setAutoClose(false);
    dlg_.setAutoReset(false);
    dlg_.setValue(0);
  }
  std::function<bool(int, int)> callback() {
    return [this](int done, int total) {
      if (total > 0 && dlg_.maximum() != total) dlg_.setMaximum(total);
      dlg_.setValue(total > 0 ? std::min(done, total) : 0);
      QCoreApplication::processEvents();
      return !dlg_.wasCanceled();
    };
  }
  bool cancelled() const { return dlg_.wasCanceled(); }

 private:
  QProgressDialog dlg_;
};

bool readFile(const QString& path, std::vector<uint8_t>* out) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return false;
  const QByteArray d = f.readAll();
  out->assign(d.begin(), d.end());
  return true;
}

// Through a temporary file, so a failed write leaves the old file; an open document that
// streams from `path` is read into memory first (needed on Windows).
bool writeFile(const QString& path, const char* d, size_t n) {
  easypdf::Document::releaseFile(path.toStdString());
  QSaveFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(d, qint64(n)) == qint64(n) && f.commit();
}

// Points the office plugin at a LibreOffice the user picked earlier (portable or installed).
void applySofficeSetting() {
  const QString dir = QSettings().value("convert/soffice").toString();
  if (!dir.isEmpty() && qEnvironmentVariableIsEmpty("EASYPDF_SOFFICE")) qputenv("EASYPDF_SOFFICE", dir.toUtf8());
}

void showDone(QWidget* parent, const QString& title, const QString& path) {
  QMessageBox box(QMessageBox::Information, title, Convert::tr("Saved %1").arg(QFileInfo(path).fileName()),
                  QMessageBox::Close, parent);
  QPushButton* open = box.addButton(Convert::tr("Open"), QMessageBox::AcceptRole);
  box.setDefaultButton(open);
  box.exec();
  if (box.clickedButton() == open) QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

}  // namespace

QString convertToPdfDialog(QWidget* parent) {
  const QString title = Convert::tr("Convert to PDF");
  if (!easypdf::officePluginAvailable()) {
    QMessageBox::warning(parent, title,
                         pluginMissingText(Convert::tr("The Office conversion plugin is not installed."), "office"));
    return {};
  }
  const QString in = QFileDialog::getOpenFileName(
      parent, title, lastDir(),
      Convert::tr("Documents (*.doc *.docx *.docm *.dot *.dotx *.rtf *.odt *.wps *.wpt *.xls *.xlsx *.xlsm *.ods *.csv "
                  "*.et *.ppt *.pptx *.pps *.ppsx *.odp *.dps *.txt);;All files (*)"));
  if (in.isEmpty()) return {};
  QFileInfo fi(in);
  const QString out = QFileDialog::getSaveFileName(parent, title, fi.absolutePath() + "/" + fi.completeBaseName() + ".pdf",
                                                   Convert::tr("PDF files (*.pdf)"));
  if (out.isEmpty()) return {};
  for (;;) {
    applySofficeSetting();
    std::string err, log;
    bool ok;
    {
      Progress progress(parent, Convert::tr("Converting %1...").arg(fi.fileName()));
      easypdf::Document::releaseFile(out.toStdString(), true);  // the converter writes in place
      ok = easypdf::convertFile(in.toStdString(), out.toStdString(), &err, progress.callback(), &log);
      if (!ok && progress.cancelled()) return {};
    }
    if (ok) return out;
    if (err.find("no program") == std::string::npos) {
      QMessageBox::warning(parent, title, QString::fromStdString(err));
      return {};
    }
    // Nothing found: EasyPdf installs nothing, but a portable LibreOffice folder works.
    QMessageBox box(QMessageBox::Warning, title,
                    Convert::tr("No program to convert this file was found. Microsoft Office, WPS Office or "
                                "LibreOffice is needed; EasyPdf does not install anything.\n\nIf you have a "
                                "portable LibreOffice, choose its folder."),
                    QMessageBox::Cancel, parent);
    QPushButton* pick = box.addButton(Convert::tr("Choose LibreOffice Folder..."), QMessageBox::AcceptRole);
    box.setDefaultButton(pick);
    box.exec();
    if (box.clickedButton() != pick) return {};
    const QString dir = QFileDialog::getExistingDirectory(parent, Convert::tr("LibreOffice folder"));
    if (dir.isEmpty()) return {};
    QSettings().setValue("convert/soffice", dir);
    qputenv("EASYPDF_SOFFICE", dir.toUtf8());
  }
}

void exportOfficeDialog(QWidget* parent, const QString& pdfPath) {
  const QString title = Convert::tr("Export to Office");
  if (!easypdf::officePluginAvailable()) {
    QMessageBox::warning(parent, title,
                         pluginMissingText(Convert::tr("The Office conversion plugin is not installed."), "office"));
    return;
  }
  if (pdfPath.isEmpty()) {
    QMessageBox::warning(parent, title, Convert::tr("Save the document first."));
    return;
  }
  QFileInfo fi(pdfPath);
  const QString word = Convert::tr("Word document (*.docx)"), excel = Convert::tr("Excel workbook (*.xlsx)"),
                ppt = Convert::tr("PowerPoint presentation (*.pptx)"), rtf = Convert::tr("Rich Text (*.rtf)"),
                html = Convert::tr("Web page (*.html)"), txt = Convert::tr("Plain text (*.txt)");
  QString filter = word;
  QString out = QFileDialog::getSaveFileName(parent, title, fi.absolutePath() + "/" + fi.completeBaseName() + ".docx",
                                             QStringList{word, excel, ppt, rtf, html, txt}.join(";;"), &filter);
  if (out.isEmpty()) return;
  static const char* exts[] = {"docx", "xlsx", "pptx", "rtf", "html", "txt"};
  const QStringList filters{word, excel, ppt, rtf, html, txt};
  QString ext = QFileInfo(out).suffix().toLower();
  if (!QStringList{"docx", "xlsx", "pptx", "rtf", "html", "htm", "txt"}.contains(ext)) {
    ext = exts[std::max<qsizetype>(0, filters.indexOf(filter))];
    out += "." + ext;
  }
  std::string err;
  bool ok;
  {
    Progress progress(parent, Convert::tr("Exporting %1...").arg(QFileInfo(out).fileName()));
    ok = easypdf::convertFile(pdfPath.toStdString(), out.toStdString(), &err, progress.callback());
    if (!ok && progress.cancelled()) return;
  }
  if (!ok) QMessageBox::warning(parent, title, QString::fromStdString(err));
  else showDone(parent, title, out);
}

QString xfaNotice(const easypdf::Document& doc) {
  switch (easypdf::xfaKind(const_cast<easypdf::Document&>(doc))) {
    case easypdf::XfaKind::None:
      return {};
    case easypdf::XfaKind::Static:
      return Convert::tr("This is an XFA form. Its standard form fields are shown and can be filled; "
                         "XFA data can be exported and imported.");
    case easypdf::XfaKind::Dynamic:
      break;
  }
  return easypdf::xfaEngineInstalled()
             ? Convert::tr("This is a dynamic XFA form: only its placeholder page is shown. Use \"Lay Out XFA "
                           "Form\" to see it, or exchange its data.")
             : Convert::tr("This is a dynamic XFA form: only its placeholder page is shown. Its data can be "
                           "exported and imported; to see the form, add the XFA plugin.");
}

void xfaExportDataDialog(QWidget* parent, const QString& pdfPath, const QString& password) {
  const QString title = Convert::tr("Export XFA Data");
  std::vector<uint8_t> in;
  if (!readFile(pdfPath, &in)) {
    QMessageBox::warning(parent, title, Convert::tr("Cannot read %1.").arg(pdfPath));
    return;
  }
  QFileInfo fi(pdfPath);
  const QString out = QFileDialog::getSaveFileName(parent, title, fi.absolutePath() + "/" + fi.completeBaseName() + ".xml",
                                                   Convert::tr("XML files (*.xml)"));
  if (out.isEmpty()) return;
  std::string xml, err;
  if (!easypdf::exportXfaData(in, password.toStdString(), &xml, &err))
    QMessageBox::warning(parent, title, QString::fromStdString(err));
  else if (!writeFile(out, xml.data(), xml.size()))
    QMessageBox::warning(parent, title, Convert::tr("Cannot write %1.").arg(out));
}

QString xfaImportDataDialog(QWidget* parent, const QString& pdfPath, const QString& password) {
  const QString title = Convert::tr("Import XFA Data");
  QFileInfo fi(pdfPath);
  const QString xmlPath = QFileDialog::getOpenFileName(parent, title, fi.absolutePath(), Convert::tr("XML files (*.xml)"));
  if (xmlPath.isEmpty()) return {};
  const QString out = QFileDialog::getSaveFileName(
      parent, title, fi.absolutePath() + "/" + fi.completeBaseName() + "-filled.pdf", Convert::tr("PDF files (*.pdf)"));
  if (out.isEmpty()) return {};
  std::vector<uint8_t> in, xml, result;
  if (!readFile(pdfPath, &in) || !readFile(xmlPath, &xml)) {
    QMessageBox::warning(parent, title, Convert::tr("Cannot read the files."));
    return {};
  }
  std::string err;
  easypdf::XfaImportReport report;
  if (!easypdf::importXfaData(in, password.toStdString(), std::string(xml.begin(), xml.end()), &result, &report, &err)) {
    QMessageBox::warning(parent, title, QString::fromStdString(err));
    return {};
  }
  if (!writeFile(out, reinterpret_cast<const char*>(result.data()), result.size())) {
    QMessageBox::warning(parent, title, Convert::tr("Cannot write %1.").arg(out));
    return {};
  }
  return out;
}

QString xfaLayoutDialog(QWidget* parent, const QString& pdfPath, const QString& password) {
  const QString title = Convert::tr("Lay Out XFA Form");
  if (!easypdf::xfaEngineInstalled()) {
    QMessageBox::information(
        parent, title,
        easypdf::xfaPluginAvailable()
            ? Convert::tr("The XFA engine is missing. Run fetch-pdfium-xfa in the plugins/xfa folder to download "
                          "it (about 30 MB, nothing is installed).")
            : pluginMissingText(Convert::tr("Dynamic XFA forms need the XFA plugin and its engine. Without "
                                            "them, the form data can still be exported and imported."),
                                "xfa"));
    return {};
  }
  QFileInfo fi(pdfPath);
  const QString out = QFileDialog::getSaveFileName(
      parent, title, fi.absolutePath() + "/" + fi.completeBaseName() + "-static.pdf", Convert::tr("PDF files (*.pdf)"));
  if (out.isEmpty()) return {};
  std::string err;
  bool ok;
  {
    Progress progress(parent, Convert::tr("Laying out %1...").arg(fi.fileName()));
    easypdf::Document::releaseFile(out.toStdString(), true);  // the helper writes in place
    ok = easypdf::xfaFlatten(pdfPath.toStdString(), password.toStdString(), out.toStdString(), 150, &err,
                             progress.callback());
    if (!ok && progress.cancelled()) return {};
  }
  if (!ok) {
    QMessageBox::warning(parent, title, QString::fromStdString(err));
    return {};
  }
  return out;
}
