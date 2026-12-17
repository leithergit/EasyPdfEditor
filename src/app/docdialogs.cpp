// MainWindow: the Document menu (structure features, forms, redaction, comparing) and the
// shared FormDialog every option dialog uses.
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QVBoxLayout>

#include "dialogs.h"
#include "easypdf/plugins.h"
#include "mainwindow.h"

using namespace easypdf;

// ---------------------------------------------------------------- FormDialog
FormDialog::FormDialog(QWidget* parent, const QString& title) : QDialog(parent) {
  setWindowTitle(title);
  form_ = new QFormLayout(this);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form_->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);  // macOS-style forms
}

QLineEdit* FormDialog::addText(const QString& label, const QString& value) {
  auto* e = new QLineEdit(value);
  e->setMinimumWidth(240);
  form_->addRow(label, e);
  return e;
}

QCheckBox* FormDialog::addCheck(const QString& text, bool checked) {
  auto* c = new QCheckBox(text);
  c->setChecked(checked);
  form_->addRow(QString(), c);
  return c;
}

QDoubleSpinBox* FormDialog::addNumber(const QString& label, double min, double max, double value,
                                      int decimals, const QString& suffix) {
  auto* s = new QDoubleSpinBox;
  s->setRange(min, max);
  s->setDecimals(decimals);
  s->setValue(value);
  s->setSuffix(suffix);
  form_->addRow(label, s);
  return s;
}

void FormDialog::addNote(const QString& text) {
  auto* l = new QLabel(text);
  l->setWordWrap(true);
  l->setForegroundRole(QPalette::PlaceholderText);  // secondary label colour, theme-safe
  form_->addRow(l);
}

bool FormDialog::run() {
  auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  bb->button(QDialogButtonBox::Ok)->setDefault(true);
  connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
  form_->addRow(bb);
  return exec() == QDialog::Accepted;
}

Color toColor(const QColor& c) {
  return {uint8_t(c.red()), uint8_t(c.green()), uint8_t(c.blue()), uint8_t(c.alpha())};
}

namespace {
int countItems(const std::vector<OutlineItem>& v) {
  int n = int(v.size());
  for (const auto& o : v) n += countItems(o.children);
  return n;
}
}  // namespace

// ---------------------------------------------------------------- shared helpers
bool MainWindow::runTransform(const QString& title, const Transform& fn) {
  if (!cur_) return false;
  std::string err;
  Bytes before;  // the serialised input doubles as the undo step: no second save
  std::unique_ptr<Document> nd;
  // Runs on the UI thread (qpdf transforms are fast): show that it is busy.
  statusBar()->showMessage(tr("%1: working...").arg(title));
  statusBar()->repaint();
  QApplication::setOverrideCursor(Qt::WaitCursor);
  try {
    nd = applyTransform(*cur_->doc, [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
      before = in;
      return fn(in, pw, out, e);
    }, &err);
  } catch (const std::exception& ex) {  // bad_alloc on huge files, qpdf exceptions
    nd.reset();
    err = ex.what();
  }
  QApplication::restoreOverrideCursor();
  statusBar()->clearMessage();
  if (!nd) {
    QMessageBox::warning(this, title, err.empty() ? tr("The operation failed.") : QString::fromStdString(err));
    return false;
  }
  cur_->history.push(std::move(before));  // the current (old) state becomes the undo step
  setDocument(std::move(nd), cur_->path, true);
  cur_->dirty = true;
  updateTitle();
  return true;
}

std::unique_ptr<Document> MainWindow::openOther(const QString& title) {
  QString path = QFileDialog::getOpenFileName(this, title, QSettings().value("lastDir").toString(),
                                              tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return nullptr;
  std::string err;
  bool needPw = false;
  auto other = Document::open(path.toStdString(), {}, &err, &needPw);
  if (!other && needPw) {
    bool ok;
    QString pw = QInputDialog::getText(this, tr("Password"), tr("Password:"), QLineEdit::Password, {}, &ok);
    if (ok) other = Document::open(path.toStdString(), pw.toStdString(), &err);
  }
  if (!other && !err.empty()) QMessageBox::critical(this, title, QString::fromStdString(err));
  return other;
}

// ---------------------------------------------------------------- properties / metadata
void MainWindow::properties() {
  FormDialog dlg(this, tr("Document Properties"));
  const char* keys[] = {"Title", "Author", "Subject", "Keywords", "Creator", "Producer"};
  const QString labels[] = {tr("Title:"), tr("Author:"), tr("Subject:"), tr("Keywords:"),
                            tr("Creator:"), tr("Producer:")};
  QLineEdit* edits[6];
  for (int i = 0; i < 6; ++i)
    edits[i] = dlg.addText(labels[i], QString::fromStdString(cur_->doc->metadata(keys[i])));
  SizeF s = cur_->doc->pageSize(std::max(0, view_->currentPage()));
  QString info = tr("File: %1\n").arg(cur_->path.isEmpty() ? tr("(unsaved)") : QFileInfo(cur_->path).fileName());
  if (!cur_->path.isEmpty()) info += tr("Size: %1 KB\n").arg(QFileInfo(cur_->path).size() / 1024);
  info += tr("PDF version: %1.%2\n").arg(cur_->doc->fileVersion() / 10).arg(cur_->doc->fileVersion() % 10);
  info += tr("Pages: %1\n").arg(cur_->doc->pageCount());
  info += tr("Encrypted: %1\n").arg(cur_->doc->isEncrypted() ? tr("yes") : tr("no"));
  info += tr("Form: %1\n").arg(cur_->doc->hasForm() ? tr("yes") : tr("no"));
  info += tr("Page size: %1 x %2 mm").arg(s.width / 72 * 25.4, 0, 'f', 0).arg(s.height / 72 * 25.4, 0, 'f', 0);
  dlg.addNote(info);
  if (!dlg.run()) return;
  std::map<std::string, std::string> meta;
  bool changed = false;
  for (int i = 0; i < 6; ++i) {
    meta[keys[i]] = edits[i]->text().trimmed().toStdString();
    changed |= meta[keys[i]] != cur_->doc->metadata(keys[i]);
  }
  if (changed &&
      runTransform(dlg.windowTitle(), [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
        return setMetadata(in, pw, meta, out, e);
      }))
    statusBar()->showMessage(tr("Document properties updated"), 4000);
}

// ---------------------------------------------------------------- pages and decoration
void MainWindow::reversePages() {
  snapshot();
  cur_->doc->reversePages();
  afterStructureChange(0);
}

void MainWindow::background() {
  QColor c = QColorDialog::getColor(QColor(255, 250, 230), this, tr("Background Colour"));
  if (!c.isValid()) return;
  snapshot();
  cur_->doc->setBackground(toColor(c));
  afterStructureChange();
}

void MainWindow::headerFooter() {
  FormDialog dlg(this, tr("Header & Footer"));
  QLineEdit* slot[6];
  for (int row = 0; row < 2; ++row) {
    auto* h = new QHBoxLayout;
    for (int k = 0; k < 3; ++k) {
      slot[row * 3 + k] = new QLineEdit;
      slot[row * 3 + k]->setPlaceholderText(k == 0 ? tr("Left") : k == 1 ? tr("Centre") : tr("Right"));
      h->addWidget(slot[row * 3 + k]);
    }
    dlg.form()->addRow(row == 0 ? tr("Header:") : tr("Footer:"), h);
  }
  slot[4]->setText("{n} / {N}");
  auto* size = dlg.addNumber(tr("Font size:"), 4, 72, 10, 0, " pt");
  auto* start = dlg.addNumber(tr("First page number:"), -9999, 99999, 1);
  auto* prefix = dlg.addText(tr("Bates prefix:"));
  auto* bstart = dlg.addNumber(tr("Bates start:"), 0, 1e9, 1);
  auto* digits = dlg.addNumber(tr("Bates digits:"), 1, 12, 6);
  dlg.addNote(tr("Tokens: {n} page number, {N} page count, {date} today, {file} file name, "
                 "{bates} Bates number (prefix + zero-padded counter)."));
  if (!dlg.run()) return;
  HeaderFooterOptions o;
  std::string* dst[6] = {&o.headerLeft, &o.headerCenter, &o.headerRight,
                         &o.footerLeft, &o.footerCenter, &o.footerRight};
  bool latin = true;
  for (int i = 0; i < 6; ++i) {
    *dst[i] = slot[i]->text().toStdString();
    latin &= PageView::isLatin(slot[i]->text());
  }
  if (!latin && cjkFont_.isEmpty()) {
    QMessageBox::warning(this, dlg.windowTitle(), tr("Choose a CJK TrueType font first (Tools > Text Font for CJK)."));
    return;
  }
  o.fontSize = float(size->value());
  o.startNumber = int(start->value());
  o.batesPrefix = prefix->text().toStdString();
  o.batesStart = int(bstart->value());
  o.batesDigits = int(digits->value());
  o.fileName = QFileInfo(cur_->path).fileName().toStdString();
  if (!latin) o.fontFile = cjkFont_.toStdString();
  std::string err;
  snapshot();
  if (!cur_->doc->addHeaderFooter(o, &err)) QMessageBox::warning(this, dlg.windowTitle(), QString::fromStdString(err));
  afterStructureChange();
}

// ---------------------------------------------------------------- structure
void MainWindow::autotagDoc() {
  const bool tagged = cur_->doc->isTagged();
  FormDialog dlg(this, tr("Autotag (Tagged PDF)"));
  dlg.addNote(tr("Adds a structure tree (headings, paragraphs, figures) so screen readers and "
                 "reflow can follow the reading order."));
  auto* lang = dlg.addText(tr("Language:"), QLocale::system().bcp47Name());
  auto* ratio = dlg.addNumber(tr("Heading size ratio:"), 1.05, 3, 1.2, 2, " x");
  auto* retag = dlg.addCheck(tr("Replace the existing tags"), tagged);
  if (!dlg.run()) return;
  AutotagOptions o;
  o.lang = lang->text().trimmed().toStdString();
  o.headingRatio = float(ratio->value());
  o.retag = retag->isChecked();
  o.title = QFileInfo(cur_->path).completeBaseName().toStdString();
  AutotagReport rep;
  if (!runTransform(dlg.windowTitle(), [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
        return autotag(in, pw, o, out, &rep, e);
      }))
    return;
  QMessageBox::information(this, dlg.windowTitle(),
                           tr("Tagged %1 page(s): %2 heading(s), %3 paragraph(s), %4 figure(s).")
                               .arg(rep.pages).arg(rep.headings).arg(rep.paragraphs).arg(rep.figures));
}

void MainWindow::autoBookmarks() {
  auto items = detectHeadings(*cur_->doc);
  if (items.empty()) {
    QMessageBox::information(this, tr("Auto Bookmarks"), tr("No headings were found (all text has the same size)."));
    return;
  }
  if (!cur_->doc->outlineChildren().empty() &&
      QMessageBox::question(this, tr("Auto Bookmarks"), tr("Replace the existing bookmarks?")) != QMessageBox::Yes)
    return;
  if (runTransform(tr("Auto Bookmarks"), [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
        return writeOutline(in, pw, items, out, e);
      }))
    statusBar()->showMessage(tr("Created %n bookmark(s)", nullptr, countItems(items)), 5000);
}

void MainWindow::writeBookmarks() {
  if (!cur_) return;
  const auto edits = sidebar_->takeBookmarkEdits();
  if (edits.empty()) return;
  // In place, one undo step for all pending edits: the other bookmarks keep their actions
  // (web links, named actions), colours, styles and zoom.
  runTransform(tr("Bookmarks"), [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
    Bytes cur = in, next;
    for (const auto& ed : edits) {
      if (!editOutline(cur, pw, ed, &next, e)) return false;
      cur.swap(next);
    }
    *out = std::move(cur);
    return true;
  });
}

void MainWindow::pageLabels() {
  FormDialog dlg(this, tr("Page Labels"));
  auto* spec = dlg.addText(tr("Ranges:"), "1:r,5:D");
  dlg.addNote(tr("page:style[:prefix[:first number]], separated by commas. Styles: D 1 2 3, "
                 "R I II III, r i ii iii, A A B C, a a b c, 0 prefix only.\nExample: 1:r,5:D "
                 "numbers pages 1-4 i-iv and restarts at 1 on page 5. Leave empty to remove the "
                 "labels."));
  if (!dlg.run()) return;
  std::vector<PageLabelRange> ranges;
  if (!spec->text().trimmed().isEmpty() && !parsePageLabelSpec(spec->text().trimmed().toStdString(), &ranges)) {
    QMessageBox::warning(this, dlg.windowTitle(), tr("Invalid page label ranges."));
    return;
  }
  if (runTransform(dlg.windowTitle(), [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
        return setPageLabels(in, pw, ranges, out, e);
      }))
    updatePageIndicator(view_->currentPage());
}

void MainWindow::sanitizeDoc() {
  FormDialog dlg(this, tr("Remove Hidden Information"));
  SanitizeOptions o;
  struct Opt { bool* v; QString text; QCheckBox* box; } opts[] = {
      {&o.metadata, tr("Metadata (author, title, XMP)")},
      {&o.attachments, tr("Attached files")},
      {&o.javascript, tr("JavaScript")},
      {&o.hiddenLayers, tr("Hidden layers")},
      {&o.privateData, tr("Private application data")},
      {&o.comments, tr("Comments and markup")},
      {&o.bookmarks, tr("Bookmarks")},
      {&o.formFields, tr("Form fields")}};
  for (auto& op : opts) op.box = dlg.addCheck(op.text, *op.v);
  dlg.addNote(tr("Form fields: the pages with fields are flattened first, so filled-in values "
                 "stay visible as page content. Links, and comments that are kept, on those "
                 "pages become part of the page as well."));
  if (!dlg.run()) return;
  for (auto& op : opts) *op.v = op.box->isChecked();
  SanitizeReport r;
  if (!runTransform(dlg.windowTitle(), [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
        if (!o.formFields) return sanitize(in, pw, o, out, &r, e);
        Bytes flat;
        return flattenFormPages(in, pw, o.comments, &flat, e) && sanitize(flat, pw, o, out, &r, e);
      }))
    return;
  QString msg = r.total() == 0 ? tr("Nothing to remove - the document was already clean.")
                               : tr("Removed %1 item(s): metadata %2, attachments %3, scripts %4, layers %5, "
                                    "private data %6, comments %7, bookmarks %8, form fields %9.")
                                     .arg(r.total()).arg(r.metadata).arg(r.attachments).arg(r.javascript)
                                     .arg(r.layers).arg(r.privateData).arg(r.comments).arg(r.bookmarks)
                                     .arg(r.formFields);
  if (r.keptUnsafe)
    msg += "\n\n" + tr("%n hidden item(s) could not be removed safely; they stay hidden by the "
                        "document's layer settings.", nullptr, r.keptUnsafe);
  QMessageBox::information(this, dlg.windowTitle(), msg);
}

// ---------------------------------------------------------------- redaction
bool MainWindow::applyRedactions() {
  const int n = view_->redactionCount();
  if (n == 0) {
    QMessageBox::information(this, tr("Redact"), tr("Mark areas with the Redact tool (or use Search & Redact) first."));
    return false;
  }
  QMessageBox box(QMessageBox::Warning, tr("Redact"),
                  tr("Permanently remove the text, images and drawings under %n marked area(s)?", nullptr, n),
                  QMessageBox::Cancel, this);
  box.setInformativeText(tr("Once the document is saved this cannot be undone."));
  QPushButton* apply = box.addButton(tr("Redact"), QMessageBox::DestructiveRole);
  QPushButton* clear = box.addButton(tr("Remove Marks"), QMessageBox::ResetRole);
  box.setDefaultButton(QMessageBox::Cancel);
  box.exec();
  if (box.clickedButton() == clear) {
    view_->clearRedactions();
    return true;
  }
  if (box.clickedButton() != apply) return false;
  int removed = view_->applyRedactions();
  if (removed < 0) QMessageBox::warning(this, tr("Redact"), tr("Some areas could not be redacted."));
  else statusBar()->showMessage(tr("Redacted %n object(s)", nullptr, removed), 5000);
  return true;
}

void MainWindow::searchRedact() {
  bool ok;
  QString q = QInputDialog::getText(this, tr("Search & Redact"), tr("Text to redact everywhere:"),
                                    QLineEdit::Normal, searchEdit_->text(), &ok);
  if (!ok || q.isEmpty()) return;
  QApplication::setOverrideCursor(Qt::WaitCursor);
  auto hits = cur_->doc->search(q.toStdString());
  QApplication::restoreOverrideCursor();
  if (hits.empty()) {
    QMessageBox::information(this, tr("Search & Redact"), tr("No matches."));
    return;
  }
  view_->addRedactMarks(hits);
  view_->setSearchHits(hits, 0);
  // Cancel takes back exactly this search's marks, so a later Apply Redactions cannot remove them.
  if (!applyRedactions()) view_->removeRedactMarks(hits);
  view_->clearSearch();
}

// ---------------------------------------------------------------- compare
void MainWindow::compareDoc() {
  auto other = openOther(tr("Compare with"));
  if (!other) return;
  std::vector<TextDiffLine> diff;
  QApplication::setOverrideCursor(Qt::WaitCursor);
  try {
    diff = compareText(*cur_->doc, *other);
  } catch (const std::exception& e) {  // e.g. bad_alloc on very large documents
    QApplication::restoreOverrideCursor();
    QMessageBox::warning(this, tr("Compare Text"),
                         tr("The documents could not be compared:\n%1").arg(QString::fromLocal8Bit(e.what())));
    return;
  }
  QApplication::restoreOverrideCursor();
  QDialog dlg(this);
  dlg.setWindowTitle(tr("Compare Text"));
  dlg.resize(720, 520);
  auto* v = new QVBoxLayout(&dlg);
  auto* list = new QListWidget;
  list->setAlternatingRowColors(false);
  int added = 0, removed = 0;
  QColor plus(52, 199, 89, 60), minus(255, 59, 48, 60);  // translucent tints: fine on light and dark
  for (const auto& d : diff) {
    if (d.op == ' ') continue;
    (d.op == '+' ? added : removed)++;
    int page = d.op == '+' ? d.pageB : d.pageA;
    auto* it = new QListWidgetItem(QString("%1  %2   %3").arg(QChar(d.op == '+' ? '+' : 0x2212))
                                       .arg(tr("p. %1").arg(page + 1), -6)
                                       .arg(QString::fromStdString(d.text)));
    it->setBackground(d.op == '+' ? plus : minus);
    list->addItem(it);
  }
  v->addWidget(new QLabel(added + removed == 0 ? tr("The text of both documents is the same.")
                                               : tr("%1 line(s) only in the other document (+), %2 line(s) only in this one (-).")
                                                     .arg(added).arg(removed)));
  v->addWidget(list);
  auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
  connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  v->addWidget(bb);
  dlg.exec();
}

// ---------------------------------------------------------------- forms
void MainWindow::exportXfdf() {
  QString path = QFileDialog::getSaveFileName(this, tr("Export Form Data"), QFileInfo(cur_->path).completeBaseName() + ".xfdf",
                                              tr("XFDF files (*.xfdf)"));
  if (path.isEmpty()) return;
  QFile f(path);
  std::string xml = cur_->doc->exportFormXfdf(QFileInfo(cur_->path).fileName().toStdString());
  if (!f.open(QIODevice::WriteOnly) || f.write(xml.data(), qint64(xml.size())) != qint64(xml.size()))
    QMessageBox::warning(this, tr("Export Form Data"), f.errorString());
  else
    statusBar()->showMessage(tr("Saved form data to %1").arg(path), 5000);
}

void MainWindow::importXfdf() {
  QString path = QFileDialog::getOpenFileName(this, tr("Import Form Data"), QFileInfo(cur_->path).absolutePath(),
                                              tr("XFDF files (*.xfdf);;All files (*)"));
  QFile f(path);
  if (path.isEmpty() || !f.open(QIODevice::ReadOnly)) return;
  snapshot();
  int n = cur_->doc->importFormXfdf(f.readAll().toStdString());
  afterStructureChange();
  if (n < 0) QMessageBox::warning(this, tr("Import Form Data"), tr("The file is not valid XFDF."));
  else statusBar()->showMessage(tr("Filled %n field(s)", nullptr, n), 5000);
}

void MainWindow::resetForm() {
  if (QMessageBox::question(this, tr("Reset Form"), tr("Clear all form fields?")) != QMessageBox::Yes) return;
  snapshot();
  int n = cur_->doc->resetForm();
  afterStructureChange();
  statusBar()->showMessage(tr("Cleared %n field(s)", nullptr, n), 5000);
}

void MainWindow::chooseFormField() {
  const QStringList kinds = {tr("Text field"), tr("Check box"), tr("Multi-line text")};
  bool ok;
  QString k = QInputDialog::getItem(this, tr("Add Form Field"), tr("Field type:"), kinds, 0, false, &ok);
  if (!ok) {
    selectAct_->trigger();
    return;
  }
  fieldKind_ = FieldSpec::Kind(kinds.indexOf(k));
  view_->setTool(PageView::Tool::FormField);
  statusBar()->showMessage(tr("Drag a rectangle on the page for the new field"), 5000);
}

void MainWindow::rectDrawn(PageView::Tool tool, int page, RectF r) {
  if (tool == PageView::Tool::Crop) {
    QMessageBox box(QMessageBox::Question, tr("Crop"), tr("Crop to the selected area?"), QMessageBox::Cancel, this);
    QPushButton* one = box.addButton(tr("This Page"), QMessageBox::AcceptRole);
    QPushButton* all = box.addButton(tr("All Pages"), QMessageBox::AcceptRole);
    box.setDefaultButton(one);
    box.exec();
    if (box.clickedButton() == one || box.clickedButton() == all) {
      view_->cropPages(page, r, box.clickedButton() == all);
      selectAct_->trigger();
    }
    return;
  }
  if (tool != PageView::Tool::FormField) return;
  FieldSpec spec;
  spec.kind = fieldKind_;
  spec.page = page;
  spec.rect = r;
  if (spec.kind == FieldSpec::Kind::CheckBox) {  // square box at the top-left of the drag
    float s = std::min({r.width(), r.height(), 14.f});
    spec.rect = {r.left, r.top, r.left + s, r.top - s};
  }
  bool ok;
  QString name = QInputDialog::getText(this, tr("Add Form Field"), tr("Field name:"), QLineEdit::Normal,
                                       QString("Field%1").arg(cur_->doc->formFields().size() + 1), &ok);
  if (!ok || name.trimmed().isEmpty()) return;
  spec.name = name.trimmed().toStdString();
  runTransform(tr("Add Form Field"), [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
    return addFormField(in, pw, spec, out, e);
  });
}

QString pluginMissingText(const QString& what, const char* id) {
  const easypdf::PluginPackage p = easypdf::pluginPackage(id);
  return QCoreApplication::translate("Plugins", "%1\n\nTo add it, unpack %2 into the program folder %3 (it adds "
                                                "the folder %4), then try again.")
      .arg(what, QString::fromStdString(p.archive), QDir::toNativeSeparators(QString::fromStdString(p.into)),
           QString::fromStdString(p.adds));
}
