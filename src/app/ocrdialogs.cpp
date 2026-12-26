// OCR dialogs: options, progress with cancel, result text window. See ocrdialogs.h.
#include "pluginmanager.h"
#include "ocrdialogs.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

#include "dialogs.h"
#include "easypdf/ocr.h"

using namespace easypdf;

namespace {
struct Ocr {  // translation context "Ocr" (these are free functions, not a QObject)
  Q_DECLARE_TR_FUNCTIONS(Ocr)
};

QString languageName(const QString& code) {
  if (code == "zh") return Ocr::tr("Chinese (Simplified)");
  if (code == "en") return Ocr::tr("English");
  return code;
}

// The option dialog shared by both commands. False when cancelled.
bool askOptions(QWidget* parent, Document& doc, int currentPage, const QString& title, OcrOptions* o) {
  std::string err;
  QStringList codes = QString::fromStdString(ocrLanguages(&err)).split(',', Qt::SkipEmptyParts);
  if (codes.isEmpty()) {
    QMessageBox::warning(parent, title, Ocr::tr("The OCR plugin could not be loaded:\n%1").arg(QString::fromStdString(err)));
    return false;
  }
  FormDialog dlg(parent, title);
  const int n = doc.pageCount();
  auto* pages = dlg.addText(Ocr::tr("Pages:"), n > 1 ? QStringLiteral("1-%1").arg(n) : QStringLiteral("1"));
  pages->setPlaceholderText(Ocr::tr("e.g. 1-3,7"));
  auto* lang = new QComboBox;
  QStringList names;
  for (const QString& c : codes) names << languageName(c);
  if (codes.size() > 1) lang->addItem(names.join(" + "), codes.join('+'));  // default: all of them
  for (int i = 0; i < codes.size(); ++i) lang->addItem(names[i], codes[i]);
  dlg.form()->addRow(Ocr::tr("Language:"), lang);
  auto* dpi = new QComboBox;
  for (int d : {150, 200, 300, 400}) dpi->addItem(QStringLiteral("%1 dpi").arg(d), d);
  dpi->setCurrentIndex(2);
  dlg.form()->addRow(Ocr::tr("Resolution:"), dpi);
  // Model: the plugin's own (tiny) plus the larger model packs that are installed.
  auto* model = new QComboBox;
  model->addItem(Ocr::tr("Standard (fastest)"), QString());
  for (const char* m : kOcrModels)
    if (!ocrModelDir(m).empty())
      model->addItem(QString(m) == "small" ? Ocr::tr("Small (more accurate, 3-4x slower)")
                                           : Ocr::tr("Medium (most accurate, slowest)"), QString(m));
  model->setCurrentIndex(std::max(0, model->findData(QSettings().value("ocr/model").toString())));
  model->setToolTip(Ocr::tr("Larger models read poor scans, small print and Traditional Chinese better. "
                            "They are separate downloads in Help > Plugins."));
  dlg.form()->addRow(Ocr::tr("Model:"), model);
  if (model->count() == 1) model->setEnabled(false);
  auto* force = dlg.addCheck(Ocr::tr("Also pages that already have text"), false);
  dlg.addNote(Ocr::tr("Recognises scanned pages and adds invisible text, so they can be searched and the "
                 "text copied. The pages look exactly as before."));
  auto* current = new QPushButton(Ocr::tr("Current Page"));
  QObject::connect(current, &QPushButton::clicked, [&] { pages->setText(QString::number(currentPage + 1)); });
  dlg.form()->addRow(QString(), current);
  if (!dlg.run()) return false;
  if (!parsePageRange(pages->text().trimmed().toStdString(), n, &o->pages) || o->pages.empty()) {
    QMessageBox::warning(parent, title, Ocr::tr("Invalid page range."));
    return askOptions(parent, doc, currentPage, title, o);  // ask again
  }
  o->lang = lang->currentData().toString().toStdString();
  o->dpi = dpi->currentData().toInt();
  o->force = force->isChecked();
  o->model = model->currentData().toString().toStdString();
  QSettings().setValue("ocr/model", model->currentData());
  return true;
}

// Runs `work` with a modal progress dialog wired to opt.progress (cancel stops the work).
bool withProgress(QWidget* parent, const QString& title, OcrOptions* o, const std::function<bool()>& work) {
  QProgressDialog pd(Ocr::tr("Recognising text..."), Ocr::tr("Cancel"), 0, int(o->pages.size()) * 100, parent);
  pd.setWindowTitle(title);
  pd.setWindowModality(Qt::WindowModal);
  pd.setMinimumDuration(0);
  pd.setAutoClose(false);
  pd.setAutoReset(false);
  const int pages = int(o->pages.size());
  o->progress = [&](int done, int total) {
    pd.setMaximum(total);
    pd.setValue(done);
    int page = std::min(pages, done / 100 + 1);
    pd.setLabelText(Ocr::tr("Recognising text: page %1 of %2...").arg(page).arg(pages));
    QCoreApplication::processEvents();
    return !pd.wasCanceled();
  };
  QApplication::setOverrideCursor(Qt::BusyCursor);
  bool ok = work();
  QApplication::restoreOverrideCursor();
  o->progress = nullptr;
  return ok;
}
}  // namespace

bool ocrPluginCheck(QWidget* parent) {
  if (ocrAvailable()) return true;
  return parent && offerPlugin(parent, Ocr::tr("OCR"), Ocr::tr("The OCR plugin is not installed."), "ocr");
}

std::unique_ptr<Document> ocrDialog(QWidget* parent, Document& doc, int currentPage, std::vector<uint8_t>* before,
                                    QString* summary) {
  const QString title = Ocr::tr("Recognise Text (OCR)");
  if (!ocrPluginCheck(parent)) return nullptr;
  OcrOptions o;
  if (!askOptions(parent, doc, currentPage, title, &o)) return nullptr;
  std::unique_ptr<Document> nd;
  OcrReport rep;
  std::string err;
  withProgress(parent, title, &o, [&] {
    try {
      nd = ocrPages(doc, o, &rep, before, &err);
    } catch (const std::exception& ex) {  // bad_alloc on huge pages, qpdf exceptions
      nd.reset();
      err = ex.what();
    }
    return nd != nullptr;
  });
  if (!nd) {
    if (err != "cancelled")
      QMessageBox::warning(parent, title, err.empty() ? Ocr::tr("The operation failed.") : QString::fromStdString(err));
    return nullptr;
  }
  if (summary)
    *summary = Ocr::tr("OCR: %1 page(s) recognised, %2 word(s); %3 page(s) with text skipped")
                   .arg(rep.recognised).arg(rep.words).arg(rep.skipped);
  return nd;
}

void ocrTextDialog(QWidget* parent, Document& doc, int currentPage) {
  const QString title = Ocr::tr("OCR to Text");
  if (!ocrPluginCheck(parent)) return;
  OcrOptions o;
  if (!askOptions(parent, doc, currentPage, title, &o)) return;
  o.force = true;  // text output: every chosen page, whatever it already has
  std::vector<OcrPageResult> res;
  std::string err;
  bool ok = withProgress(parent, title, &o, [&] { return ocrRecognize(doc, o, &res, &err); });
  if (!ok) {
    if (err != "cancelled")
      QMessageBox::warning(parent, title, err.empty() ? Ocr::tr("The operation failed.") : QString::fromStdString(err));
    return;
  }
  const QString text = QString::fromStdString(ocrResultText(res)).replace('\f', "\n\n");
  QDialog dlg(parent);
  dlg.setWindowTitle(title);
  auto* lay = new QVBoxLayout(&dlg);
  auto* edit = new QPlainTextEdit(text);
  edit->setReadOnly(true);
  edit->setMinimumSize(520, 420);
  lay->addWidget(edit);
  auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
  auto* copy = bb->addButton(Ocr::tr("Copy"), QDialogButtonBox::ActionRole);
  auto* save = bb->addButton(Ocr::tr("Save..."), QDialogButtonBox::ActionRole);
  QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  QObject::connect(copy, &QPushButton::clicked, [&] { QApplication::clipboard()->setText(text); });
  QObject::connect(save, &QPushButton::clicked, [&] {
    QString path = QFileDialog::getSaveFileName(&dlg, Ocr::tr("Save Text"), QString(), Ocr::tr("Text files (*.txt)"));
    if (path.isEmpty()) return;
    easypdf::Document::releaseFile(path.toStdString());  // the name may be that of an open PDF
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(text.toUtf8()) < 0 || !f.commit())
      QMessageBox::warning(&dlg, title, Ocr::tr("Cannot write %1").arg(path));
  });
  lay->addWidget(bb);
  dlg.exec();
}
