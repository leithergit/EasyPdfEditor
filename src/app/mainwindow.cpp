#include "mainwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QPushButton>
#include <QCloseEvent>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QSettings>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>
#include <QPrintDialog>
#include <QPrinter>

#include "icons.h"

using namespace easypdf;

namespace {

QString findCjkTrueTypeFont() {
  const QStringList candidates = {
#if defined(Q_OS_WIN)
      "C:/Windows/Fonts/simhei.ttf",      "C:/Windows/Fonts/Deng.ttf",
      "C:/Windows/Fonts/msyh.ttc",        "C:/Windows/Fonts/simsun.ttc",
#elif defined(Q_OS_MACOS)
      "/System/Library/Fonts/STHeiti Medium.ttc",
      "/System/Library/Fonts/STHeiti Light.ttc",
      "/System/Library/Fonts/Hiragino Sans GB.ttc",
      "/Library/Fonts/Arial Unicode.ttf",
      "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
#else
      "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
      "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
      "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
      "/usr/share/fonts/truetype/arphic/uming.ttc",
#endif
  };
  for (const auto& c : candidates)
    if (QFileInfo::exists(c)) return c;
  return {};
}

Color toColor(const QColor& c) {
  return {uint8_t(c.red()), uint8_t(c.green()), uint8_t(c.blue()), uint8_t(c.alpha())};
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  setWindowIcon(makeIcon("app"));
  setAcceptDrops(true);
  QSettings s;
  cjkFont_ = s.value("cjkFont").toString();
  if (cjkFont_.isEmpty() || !QFileInfo::exists(cjkFont_)) cjkFont_ = findCjkTrueTypeFont();
  buildUi();
  view_->setCjkFont(cjkFont_);
  restoreGeometry(s.value("geometry").toByteArray());
  updateTitle();
  updateActions();
}

QAction* MainWindow::addToolAction(QMenu* menu, QToolBar* bar, const QString& icon,
                                   const QString& text, PageView::Tool tool,
                                   const QKeySequence& key, const QColor& defColor) {
  QAction* a = new QAction(makeIcon(icon), text, this);
  a->setCheckable(true);
  a->setShortcut(key);
  a->setToolTip(key.isEmpty() ? text : text + " (" + key.toString(QKeySequence::NativeText) + ")");
  toolGroup_->addAction(a);
  menu->addAction(a);
  bar->addAction(a);
  connect(a, &QAction::triggered, this, [this, tool, defColor] {
    view_->setTool(tool);
    if (defColor.isValid()) {
      view_->setAnnotColor(defColor);
      QPixmap pm(16, 16);
      pm.fill(defColor);
      colorButton_->setIcon(QIcon(pm));
    }
  });
  docActions_ << a;
  return a;
}

void MainWindow::buildUi() {
  view_ = new PageView;
  sidebar_ = new Sidebar;
  auto* split = new QSplitter;
  split->addWidget(sidebar_);
  split->addWidget(view_);
  split->setStretchFactor(1, 1);
  split->setSizes({230, 970});
  setCentralWidget(split);

  auto* tb = addToolBar(tr("Main"));
  tb->setObjectName("main");
  tb->setIconSize(QSize(20, 20));
  auto* tools = new QToolBar(tr("Tools"));
  tools->setObjectName("tools");
  tools->setIconSize(QSize(20, 20));
  addToolBarBreak();
  addToolBar(tools);

  // ---- File
  QMenu* file = menuBar()->addMenu(tr("&File"));
  auto act = [&](QMenu* m, const QString& text, auto slot, const QKeySequence& key = {},
                 const QString& icon = {}, bool needsDoc = true) {
    QAction* a = icon.isEmpty() ? new QAction(text, this) : new QAction(makeIcon(icon), text, this);
    if (!key.isEmpty()) a->setShortcut(key);
    connect(a, &QAction::triggered, this, slot);
    m->addAction(a);
    if (needsDoc) docActions_ << a;
    return a;
  };
  QAction* openAct = act(file, tr("&Open..."), &MainWindow::open, QKeySequence::Open, "open", false);
  act(file, tr("New from &Images..."), &MainWindow::createFromImages, {}, {}, false);
  file->addSeparator();
  QAction* saveAct = act(file, tr("&Save"), &MainWindow::save, QKeySequence::Save, "save");
  act(file, tr("Save &As..."), &MainWindow::saveAs, QKeySequence::SaveAs);
  act(file, tr("Save &Optimized Copy..."), &MainWindow::saveOptimized);
  file->addSeparator();
  act(file, tr("&Protect with Password..."), &MainWindow::protect);
  act(file, tr("&Remove Password..."), &MainWindow::removePassword);
  file->addSeparator();
  act(file, tr("&Export Pages..."), &MainWindow::exportPages);
  act(file, tr("Propert&ies..."), &MainWindow::properties, QKeySequence(tr("Ctrl+D")));
  act(file, tr("&Print..."), &MainWindow::print, QKeySequence::Print);
  file->addSeparator();
  act(file, tr("&Quit"), [this] { close(); }, QKeySequence::Quit, {}, false);

  // ---- Edit
  QMenu* edit = menuBar()->addMenu(tr("&Edit"));
  undoAct_ = act(edit, tr("&Undo"), &MainWindow::undo, QKeySequence::Undo, "undo");
  redoAct_ = act(edit, tr("&Redo"), &MainWindow::redo, QKeySequence::Redo, "redo");
  edit->addSeparator();
  act(edit, tr("&Copy Text"), [this] {
    if (view_->hasSelection()) QApplication::clipboard()->setText(view_->selectedText());
  }, QKeySequence::Copy);
  act(edit, tr("Delete Selected &Annotation"), [this] { view_->deleteSelectedAnnotation(); });
  edit->addSeparator();
  act(edit, tr("&Find..."), [this] { searchEdit_->setFocus(); searchEdit_->selectAll(); },
      QKeySequence::Find);
  act(edit, tr("Find &Next"), [this] { find(true); }, QKeySequence::FindNext);
  act(edit, tr("Find &Previous"), [this] { find(false); }, QKeySequence::FindPrevious);

  // ---- View
  QMenu* view = menuBar()->addMenu(tr("&View"));
  QAction* zin = act(view, tr("Zoom &In"), [this] { view_->zoomIn(); }, QKeySequence::ZoomIn, "zoom-in");
  QAction* zout = act(view, tr("Zoom &Out"), [this] { view_->zoomOut(); }, QKeySequence::ZoomOut, "zoom-out");
  QAction* fitw = act(view, tr("Fit &Width"), [this] { view_->setZoom(1, PageView::FitMode::Width); },
                      QKeySequence(tr("Ctrl+2")), "fit-width");
  act(view, tr("Fit &Page"), [this] { view_->setZoom(1, PageView::FitMode::Page); }, QKeySequence(tr("Ctrl+1")));
  act(view, tr("&Actual Size"), [this] { view_->setZoom(1.0f); }, QKeySequence(tr("Ctrl+0")));
  view->addSeparator();
  act(view, tr("&Go to Page..."), [this] {
    bool ok;
    int p = QInputDialog::getInt(this, tr("Go to Page"), tr("Page:"), view_->currentPage() + 1, 1,
                                 doc_->pageCount(), 1, &ok);
    if (ok) view_->goToPage(p - 1);
  }, QKeySequence(tr("Ctrl+G")));
  QAction* side = view->addAction(tr("&Sidebar"));
  side->setCheckable(true);
  side->setChecked(true);
  side->setShortcut(QKeySequence(tr("F4")));
  connect(side, &QAction::toggled, sidebar_, &QWidget::setVisible);

  // ---- Page
  QMenu* page = menuBar()->addMenu(tr("&Pages"));
  QAction* rl = act(page, tr("Rotate &Left"), [this] { rotate(-1); }, QKeySequence(tr("Ctrl+Shift+-")), "rotate-left");
  QAction* rr = act(page, tr("Rotate &Right"), [this] { rotate(1); }, QKeySequence(tr("Ctrl+Shift++")), "rotate-right");
  page->addSeparator();
  QAction* ins = act(page, tr("Insert &Blank Page"), &MainWindow::insertBlank, {}, "insert-page");
  act(page, tr("Insert Pages from &File..."), &MainWindow::insertFromFile, QKeySequence(tr("Ctrl+Shift+I")));
  QAction* del = act(page, tr("&Delete Pages"), &MainWindow::deletePages, QKeySequence(tr("Ctrl+Shift+D")), "delete-page");
  page->addSeparator();
  act(page, tr("Move Page &Up"), [this] { movePage(-1); });
  act(page, tr("Move Page Do&wn"), [this] { movePage(1); });
  act(page, tr("E&xtract Pages..."), &MainWindow::exportPages);

  // ---- Tools
  QMenu* toolMenu = menuBar()->addMenu(tr("&Tools"));
  toolGroup_ = new QActionGroup(this);
  QAction* sel = addToolAction(toolMenu, tools, "select", tr("Select / Fill Forms"), PageView::Tool::Select, QKeySequence(tr("V")), {});
  addToolAction(toolMenu, tools, "hand", tr("Hand"), PageView::Tool::Hand, QKeySequence(tr("H")), {});
  toolMenu->addSeparator();
  tools->addSeparator();
  addToolAction(toolMenu, tools, "highlight", tr("Highlight"), PageView::Tool::Highlight, QKeySequence(tr("Ctrl+Shift+H")), QColor(255, 220, 0));
  addToolAction(toolMenu, tools, "underline", tr("Underline"), PageView::Tool::Underline, {}, QColor(220, 0, 0));
  addToolAction(toolMenu, tools, "strikeout", tr("Strikeout"), PageView::Tool::StrikeOut, {}, QColor(220, 0, 0));
  addToolAction(toolMenu, tools, "ink", tr("Pen"), PageView::Tool::Ink, QKeySequence(tr("P")), QColor(0, 80, 220));
  addToolAction(toolMenu, tools, "rect", tr("Rectangle"), PageView::Tool::Rect, {}, QColor(220, 0, 0));
  addToolAction(toolMenu, tools, "ellipse", tr("Ellipse"), PageView::Tool::Ellipse, {}, QColor(220, 0, 0));
  addToolAction(toolMenu, tools, "note", tr("Sticky Note"), PageView::Tool::Note, QKeySequence(tr("N")), QColor(255, 220, 0));
  addToolAction(toolMenu, tools, "eraser", tr("Eraser (delete annotation)"), PageView::Tool::Eraser, QKeySequence(tr("E")), {});
  toolMenu->addSeparator();
  tools->addSeparator();
  addToolAction(toolMenu, tools, "text", tr("Add Text"), PageView::Tool::Text, QKeySequence(tr("T")), QColor(0, 0, 0));
  addToolAction(toolMenu, tools, "image", tr("Add Image"), PageView::Tool::Image, {}, {});
  QAction* signAct = new QAction(makeIcon("sign"), tr("Place Signature..."), this);
  connect(signAct, &QAction::triggered, this, [this] {
    QSettings s;
    QString path = QFileDialog::getOpenFileName(
        this, tr("Signature image (transparent PNG recommended)"), s.value("signature").toString(),
        tr("Images (*.png *.jpg *.jpeg)"));
    if (path.isEmpty()) return;
    s.setValue("signature", path);
    for (QAction* a : toolGroup_->actions())
      if (a->text() == tr("Add Image")) a->setChecked(true);
    view_->setTool(PageView::Tool::Image);
    view_->setPendingImage(path);
    statusBar()->showMessage(tr("Click on the page to place the signature, or drag to size it"));
  });
  toolMenu->addAction(signAct);
  tools->addAction(signAct);
  docActions_ << signAct;
  toolMenu->addSeparator();
  colorButton_ = new QToolButton;
  colorButton_->setToolTip(tr("Colour"));
  {
    QPixmap pm(16, 16);
    pm.fill(view_->annotColor());
    colorButton_->setIcon(QIcon(pm));
  }
  connect(colorButton_, &QToolButton::clicked, this, &MainWindow::chooseColor);
  tools->addSeparator();
  tools->addWidget(colorButton_);
  auto* widthSpin = new QDoubleSpinBox;
  widthSpin->setRange(0.5, 20);
  widthSpin->setValue(2);
  widthSpin->setSuffix(" pt");
  widthSpin->setToolTip(tr("Line width"));
  connect(widthSpin, &QDoubleSpinBox::valueChanged, this,
          [this](double v) { view_->setStrokeWidth(float(v)); });
  tools->addWidget(widthSpin);
  act(toolMenu, tr("&Colour..."), &MainWindow::chooseColor);
  act(toolMenu, tr("Text &Font for CJK..."), &MainWindow::chooseFont, {}, {}, false);
  sel->setChecked(true);

  // ---- Document
  QMenu* docMenu = menuBar()->addMenu(tr("&Document"));
  act(docMenu, tr("Add &Watermark..."), &MainWindow::watermark);
  act(docMenu, tr("Add Page &Numbers..."), &MainWindow::pageNumbers);
  act(docMenu, tr("&Flatten Annotations and Forms"), &MainWindow::flatten);

  // ---- Help
  QMenu* help = menuBar()->addMenu(tr("&Help"));
  act(help, tr("&About EasyPdf Editor"), &MainWindow::about, {}, {}, false);

  // ---- main toolbar
  tb->addAction(openAct);
  tb->addAction(saveAct);
  tb->addSeparator();
  tb->addAction(undoAct_);
  tb->addAction(redoAct_);
  tb->addSeparator();
  tb->addAction(zout);
  zoomCombo_ = new QComboBox;
  zoomCombo_->setEditable(true);
  for (int z : {50, 75, 100, 125, 150, 200, 300, 400}) zoomCombo_->addItem(QString("%1%").arg(z));
  zoomCombo_->setMinimumContentsLength(5);
  connect(zoomCombo_, &QComboBox::textActivated, this, [this](const QString& t) {
    QString s = t;
    s.remove('%');
    bool ok;
    float z = s.toFloat(&ok);
    if (ok && z > 0) view_->setZoom(z / 100.f);
  });
  tb->addWidget(zoomCombo_);
  tb->addAction(zin);
  tb->addAction(fitw);
  tb->addSeparator();
  pageSpin_ = new QSpinBox;
  pageSpin_->setRange(1, 1);
  pageSpin_->setKeyboardTracking(false);
  connect(pageSpin_, &QSpinBox::valueChanged, this, [this](int v) {
    if (view_->currentPage() != v - 1) view_->goToPage(v - 1);
  });
  tb->addWidget(pageSpin_);
  pageCountLabel_ = new QLabel(" / 0 ");
  tb->addWidget(pageCountLabel_);
  tb->addSeparator();
  tb->addAction(rl);
  tb->addAction(rr);
  tb->addAction(ins);
  tb->addAction(del);
  auto* spacer = new QWidget;
  spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  tb->addWidget(spacer);
  searchEdit_ = new QLineEdit;
  searchEdit_->setPlaceholderText(tr("Find in document"));
  searchEdit_->setClearButtonEnabled(true);
  searchEdit_->addAction(makeIcon("search"), QLineEdit::LeadingPosition);
  searchEdit_->setMaximumWidth(260);
  connect(searchEdit_, &QLineEdit::returnPressed, this, [this] {
    find(!(QApplication::keyboardModifiers() & Qt::ShiftModifier));
  });
  connect(searchEdit_, &QLineEdit::textChanged, this, [this](const QString& t) {
    if (t.isEmpty()) {
      hits_.clear();
      lastQuery_.clear();
      view_->clearSearch();
      searchLabel_->clear();
    }
  });
  tb->addWidget(searchEdit_);
  searchLabel_ = new QLabel;
  tb->addWidget(searchLabel_);

  // ---- wiring
  connect(view_, &PageView::currentPageChanged, this, [this](int p) {
    if (p < 0) return;
    QSignalBlocker b(pageSpin_);
    pageSpin_->setValue(p + 1);
    sidebar_->setCurrentPage(p);
  });
  connect(view_, &PageView::zoomChanged, this, [this](float z) {
    zoomCombo_->setEditText(QString("%1%").arg(qRound(z * 100)));
  });
  connect(view_, &PageView::aboutToModify, this, &MainWindow::snapshot);
  connect(view_, &PageView::modified, this, &MainWindow::afterEdit);
  connect(view_, &PageView::statusMessage, this,
          [this](const QString& m) { statusBar()->showMessage(m, 4000); });
  connect(sidebar_, &Sidebar::pageActivated, this,
          [this](int p, float y) { view_->goToPage(p, y); });
  connect(sidebar_, &Sidebar::pageMoveRequested, this, [this](int from, int to) {
    // Defer: the list widget is still inside its drop handler.
    QTimer::singleShot(0, this, [this, from, to] {
      if (!doc_ || from == to) return;
      snapshot();
      doc_->movePages({from}, to);
      afterStructureChange(to);
    });
  });
  statusBar()->showMessage(tr("Ready"));
  resize(1200, 850);
}

// ---------------------------------------------------------------- document state
void MainWindow::setDocument(std::unique_ptr<Document> doc, const QString& path, bool keepPosition) {
  // The view and sidebar hold raw pointers: detach them before the old document dies.
  view_->setDocument(nullptr);
  sidebar_->setDocument(nullptr);
  doc_ = std::move(doc);
  path_ = path;
  view_->setDocument(doc_.get(), keepPosition);
  sidebar_->setDocument(doc_.get());
  hits_.clear();
  hitIndex_ = -1;
  searchLabel_->clear();
  updateTitle();
  updateActions();
}

bool MainWindow::openFile(const QString& path) {
  if (!maybeSave()) return false;
  std::string err;
  bool needPw = false;
  auto d = Document::open(path.toStdString(), {}, &err, &needPw);
  while (!d && needPw) {
    bool ok;
    QString pw = QInputDialog::getText(this, tr("Password"),
                                       tr("%1 is protected. Password:").arg(QFileInfo(path).fileName()),
                                       QLineEdit::Password, {}, &ok);
    if (!ok) return false;
    d = Document::open(path.toStdString(), pw.toStdString(), &err, &needPw);
  }
  if (!d) {
    QMessageBox::critical(this, tr("Open"), tr("Cannot open %1:\n%2").arg(path, QString::fromStdString(err)));
    return false;
  }
  history_.clear();
  dirty_ = false;
  setDocument(std::move(d), path);
  view_->setZoom(1, PageView::FitMode::Width);
  QSettings().setValue("lastDir", QFileInfo(path).absolutePath());
  statusBar()->showMessage(tr("Opened %1 (%2 pages)").arg(QFileInfo(path).fileName()).arg(doc_->pageCount()), 4000);
  return true;
}

void MainWindow::snapshot() {
  if (!doc_) return;
  history_.push(doc_->saveToMemory());
  updateActions();
}

void MainWindow::afterEdit(int page) {
  dirty_ = true;
  sidebar_->refreshThumbnail(page);
  sidebar_->refreshComments();
  updateTitle();
  updateActions();
}

void MainWindow::afterStructureChange(int gotoPage) {
  dirty_ = true;
  int cur = gotoPage >= 0 ? gotoPage : view_->currentPage();
  view_->setDocument(doc_.get(), true);
  sidebar_->setDocument(doc_.get());
  if (gotoPage >= 0) view_->goToPage(std::min(cur, doc_->pageCount() - 1));
  updateTitle();
  updateActions();
}

void MainWindow::updateTitle() {
  QString name = path_.isEmpty() ? (doc_ ? tr("Untitled") : QString()) : QFileInfo(path_).fileName();
  QString t = name.isEmpty() ? QString("EasyPdf Editor") : name + (dirty_ ? " *" : "") + " - EasyPdf Editor";
  setWindowTitle(t);
}

void MainWindow::updateActions() {
  bool has = doc_ != nullptr;
  for (QAction* a : docActions_) a->setEnabled(has);
  undoAct_->setEnabled(has && history_.canUndo());
  redoAct_->setEnabled(has && history_.canRedo());
  pageSpin_->setRange(1, has ? std::max(1, doc_->pageCount()) : 1);
  pageCountLabel_->setText(QString(" / %1 ").arg(has ? doc_->pageCount() : 0));
}

bool MainWindow::maybeSave() {
  if (!doc_ || !dirty_) return true;
  auto r = QMessageBox::question(this, tr("Unsaved changes"),
                                 tr("Save changes to %1?").arg(path_.isEmpty() ? tr("Untitled") : QFileInfo(path_).fileName()),
                                 QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
  if (r == QMessageBox::Save) return save();
  return r == QMessageBox::Discard;
}

std::vector<int> MainWindow::targetPages() const {
  auto sel = sidebar_->selectedPages();
  if (sel.size() > 1) return sel;
  int p = view_->currentPage();
  return p >= 0 ? std::vector<int>{p} : std::vector<int>{};
}

void MainWindow::closeEvent(QCloseEvent* e) {
  if (!maybeSave()) {
    e->ignore();
    return;
  }
  QSettings().setValue("geometry", saveGeometry());
  view_->setDocument(nullptr);
  sidebar_->setDocument(nullptr);
  e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
  if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
  for (const QUrl& u : e->mimeData()->urls()) {
    if (u.isLocalFile() && u.toLocalFile().endsWith(".pdf", Qt::CaseInsensitive)) {
      openFile(u.toLocalFile());
      return;
    }
  }
}

// ---------------------------------------------------------------- file actions
void MainWindow::open() {
  QString path = QFileDialog::getOpenFileName(this, tr("Open PDF"), QSettings().value("lastDir").toString(),
                                              tr("PDF files (*.pdf);;All files (*)"));
  if (!path.isEmpty()) openFile(path);
}

bool MainWindow::save() {
  if (!doc_) return false;
  if (path_.isEmpty()) return saveAs();
  std::string err;
  if (!doc_->save(path_.toStdString(), false, &err)) {
    QMessageBox::critical(this, tr("Save"), QString::fromStdString(err));
    return false;
  }
  dirty_ = false;
  updateTitle();
  statusBar()->showMessage(tr("Saved %1").arg(path_), 4000);
  return true;
}

bool MainWindow::saveAs() {
  if (!doc_) return false;
  QString path = QFileDialog::getSaveFileName(this, tr("Save As"), path_.isEmpty() ? QSettings().value("lastDir").toString() : path_,
                                              tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return false;
  if (!path.endsWith(".pdf", Qt::CaseInsensitive)) path += ".pdf";
  path_ = path;
  return save();
}

void MainWindow::saveOptimized() {
  QString path = QFileDialog::getSaveFileName(this, tr("Save Optimized Copy"), path_, tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return;
  Document::WriteOptions o;
  o.optimize = true;
  std::string err;
  if (!doc_->saveWithQpdf(path.toStdString(), o, &err)) {
    QMessageBox::critical(this, tr("Save"), QString::fromStdString(err));
    return;
  }
  qint64 before = QFileInfo(path_).exists() ? QFileInfo(path_).size() : 0;
  qint64 after = QFileInfo(path).size();
  statusBar()->showMessage(before > 0 ? tr("Saved optimized copy: %1 KB -> %2 KB").arg(before / 1024).arg(after / 1024)
                                      : tr("Saved optimized copy: %1 KB").arg(after / 1024), 8000);
}

void MainWindow::protect() {
  QDialog dlg(this);
  dlg.setWindowTitle(tr("Protect with Password"));
  auto* form = new QFormLayout(&dlg);
  auto* user = new QLineEdit;
  user->setEchoMode(QLineEdit::Password);
  auto* user2 = new QLineEdit;
  user2->setEchoMode(QLineEdit::Password);
  auto* owner = new QLineEdit;
  owner->setEchoMode(QLineEdit::Password);
  auto* print = new QCheckBox(tr("Allow printing"));
  print->setChecked(true);
  auto* copy = new QCheckBox(tr("Allow copying text"));
  copy->setChecked(true);
  auto* modify = new QCheckBox(tr("Allow editing"));
  modify->setChecked(true);
  form->addRow(tr("Open password:"), user);
  form->addRow(tr("Confirm:"), user2);
  form->addRow(tr("Permissions password:"), owner);
  form->addRow(print);
  form->addRow(copy);
  form->addRow(modify);
  form->addRow(new QLabel(tr("Encryption: AES-256")));
  auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  form->addRow(bb);
  connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
  connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  if (dlg.exec() != QDialog::Accepted) return;
  if (user->text() != user2->text()) {
    QMessageBox::warning(this, dlg.windowTitle(), tr("The passwords do not match."));
    return;
  }
  if (user->text().isEmpty() && owner->text().isEmpty()) return;
  QString path = QFileDialog::getSaveFileName(this, tr("Save Protected Copy"), path_, tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return;
  Document::WriteOptions o;
  o.encrypt = true;
  o.userPassword = user->text().toStdString();
  o.ownerPassword = owner->text().toStdString();
  o.allowPrint = print->isChecked();
  o.allowCopy = copy->isChecked();
  o.allowModify = modify->isChecked();
  std::string err;
  if (!doc_->saveWithQpdf(path.toStdString(), o, &err))
    QMessageBox::critical(this, dlg.windowTitle(), QString::fromStdString(err));
  else
    statusBar()->showMessage(tr("Saved protected copy %1").arg(path), 5000);
}

void MainWindow::removePassword() {
  if (!doc_->isEncrypted()) {
    QMessageBox::information(this, tr("Remove Password"), tr("This document is not encrypted."));
    return;
  }
  QString path = QFileDialog::getSaveFileName(this, tr("Save Unprotected Copy"), path_, tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return;
  Document::WriteOptions o;
  std::string err;
  if (!doc_->saveWithQpdf(path.toStdString(), o, &err))
    QMessageBox::critical(this, tr("Remove Password"), QString::fromStdString(err));
  else
    statusBar()->showMessage(tr("Saved unprotected copy %1").arg(path), 5000);
}

void MainWindow::createFromImages() {
  QStringList files = QFileDialog::getOpenFileNames(this, tr("Images to PDF"), QSettings().value("lastDir").toString(),
                                                    tr("Images (*.png *.jpg *.jpeg *.bmp *.gif *.tga)"));
  if (files.isEmpty() || !maybeSave()) return;
  auto a4 = QMessageBox::question(this, tr("Images to PDF"), tr("Fit images onto A4 pages?"),
                                  QMessageBox::Yes | QMessageBox::No);
  auto d = Document::createNew();
  for (const QString& f : files) {
    std::string err;
    if (!d->appendImagePage(f.toStdString(), a4 == QMessageBox::Yes, &err)) {
      QMessageBox::warning(this, tr("Images to PDF"), f + ":\n" + QString::fromStdString(err));
      return;
    }
  }
  history_.clear();
  setDocument(std::move(d), {});
  dirty_ = true;
  updateTitle();
}

void MainWindow::exportPages() {
  auto pages = targetPages();
  QString def = pages.size() == 1 ? QString::number(pages[0] + 1)
                                  : QString("%1-%2").arg(pages.front() + 1).arg(pages.back() + 1);
  bool ok;
  QString spec = QInputDialog::getText(this, tr("Export Pages"), tr("Pages (e.g. 1-3,7):"), QLineEdit::Normal, def, &ok);
  if (!ok) return;
  std::vector<int> list;
  if (!parsePageRange(spec.toStdString(), doc_->pageCount(), &list)) {
    QMessageBox::warning(this, tr("Export Pages"), tr("Invalid page range."));
    return;
  }
  QString path = QFileDialog::getSaveFileName(this, tr("Export Pages"), QString(), tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return;
  auto out = doc_->extractPages(list);
  std::string err;
  if (!out || !out->save(path.toStdString(), false, &err))
    QMessageBox::critical(this, tr("Export Pages"), QString::fromStdString(err));
  else
    statusBar()->showMessage(tr("Exported %1 page(s) to %2").arg(list.size()).arg(path), 5000);
}

void MainWindow::properties() {
  QString info;
  info += tr("File: %1\n").arg(path_.isEmpty() ? tr("(unsaved)") : path_);
  if (!path_.isEmpty()) info += tr("Size: %1 KB\n").arg(QFileInfo(path_).size() / 1024);
  info += tr("PDF version: %1.%2\n").arg(doc_->fileVersion() / 10).arg(doc_->fileVersion() % 10);
  info += tr("Pages: %1\n").arg(doc_->pageCount());
  info += tr("Encrypted: %1\n").arg(doc_->isEncrypted() ? tr("yes") : tr("no"));
  info += tr("Form: %1\n").arg(doc_->hasForm() ? tr("yes") : tr("no"));
  for (const char* k : {"Title", "Author", "Subject", "Keywords", "Creator", "Producer", "CreationDate"}) {
    std::string v = doc_->metadata(k);
    if (!v.empty()) info += QString("%1: %2\n").arg(k, QString::fromStdString(v));
  }
  SizeF s = doc_->pageSize(std::max(0, view_->currentPage()));
  info += tr("Page size: %1 x %2 mm").arg(s.width / 72 * 25.4, 0, 'f', 0).arg(s.height / 72 * 25.4, 0, 'f', 0);
  QMessageBox::information(this, tr("Document Properties"), info);
}

void MainWindow::print() {
  QPrinter printer(QPrinter::HighResolution);
  printer.setDocName(QFileInfo(path_).fileName());
  printer.setFromTo(1, doc_->pageCount());
  QPrintDialog dlg(&printer, this);
  if (dlg.exec() != QDialog::Accepted) return;
  int from = printer.fromPage() > 0 ? printer.fromPage() - 1 : 0;
  int to = printer.toPage() > 0 ? printer.toPage() - 1 : doc_->pageCount() - 1;
  QPainter p(&printer);
  const float dpi = std::min(300, printer.resolution());
  QApplication::setOverrideCursor(Qt::WaitCursor);
  for (int i = from; i <= to; ++i) {
    if (i > from) printer.newPage();
    Image img = doc_->renderPage(i, dpi / 72.f, true, true);
    QImage qi(img.pixels.data(), img.width, img.height, img.stride, QImage::Format_ARGB32);
    QRect target = p.viewport();
    QSize sz = qi.size().scaled(target.size(), Qt::KeepAspectRatio);
    p.drawImage(QRect(target.topLeft(), sz), qi);
  }
  QApplication::restoreOverrideCursor();
}

// ---------------------------------------------------------------- edit
void MainWindow::undo() {
  if (!history_.canUndo()) return;
  auto bytes = history_.undo(doc_->saveToMemory());
  auto d = Document::openMemory(std::move(bytes), doc_->password());
  if (!d) return;
  setDocument(std::move(d), path_, true);
  dirty_ = true;
  updateTitle();
}

void MainWindow::redo() {
  if (!history_.canRedo()) return;
  auto bytes = history_.redo(doc_->saveToMemory());
  auto d = Document::openMemory(std::move(bytes), doc_->password());
  if (!d) return;
  setDocument(std::move(d), path_, true);
  dirty_ = true;
  updateTitle();
}

// ---------------------------------------------------------------- pages
void MainWindow::rotate(int q) {
  auto pages = targetPages();
  if (pages.empty()) return;
  snapshot();
  for (int p : pages) doc_->rotatePage(p, q);
  afterStructureChange();
}

void MainWindow::deletePages() {
  auto pages = targetPages();
  if (pages.empty()) return;
  if (int(pages.size()) >= doc_->pageCount()) {
    QMessageBox::warning(this, tr("Delete Pages"), tr("A document must keep at least one page."));
    return;
  }
  if (QMessageBox::question(this, tr("Delete Pages"), tr("Delete %n page(s)?", nullptr, int(pages.size()))) != QMessageBox::Yes)
    return;
  snapshot();
  doc_->deletePages(pages);
  afterStructureChange(std::min(pages.front(), doc_->pageCount() - 1));
}

void MainWindow::insertBlank() {
  int at = view_->currentPage() + 1;
  SizeF s = doc_->pageSize(std::max(0, at - 1));
  snapshot();
  doc_->insertBlankPage(at, s.width, s.height);
  afterStructureChange(at);
}

void MainWindow::insertFromFile() {
  QString path = QFileDialog::getOpenFileName(this, tr("Insert Pages from File"), QSettings().value("lastDir").toString(),
                                              tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return;
  std::string err;
  bool needPw = false;
  auto other = Document::open(path.toStdString(), {}, &err, &needPw);
  if (!other && needPw) {
    bool ok;
    QString pw = QInputDialog::getText(this, tr("Password"), tr("Password:"), QLineEdit::Password, {}, &ok);
    if (ok) other = Document::open(path.toStdString(), pw.toStdString(), &err);
  }
  if (!other) {
    QMessageBox::critical(this, tr("Insert"), QString::fromStdString(err));
    return;
  }
  QStringList where = {tr("After current page"), tr("Before current page"), tr("At the end"), tr("At the beginning")};
  bool ok;
  QString choice = QInputDialog::getItem(this, tr("Insert %n page(s)", nullptr, other->pageCount()), tr("Position:"), where, 0, false, &ok);
  if (!ok) return;
  int cur = view_->currentPage();
  int at = choice == where[0] ? cur + 1 : choice == where[1] ? cur : choice == where[2] ? doc_->pageCount() : 0;
  snapshot();
  doc_->importPages(*other, {}, at);
  afterStructureChange(at);
}

void MainWindow::movePage(int delta) {
  int p = view_->currentPage();
  int to = p + delta;
  if (p < 0 || to < 0 || to >= doc_->pageCount()) return;
  snapshot();
  doc_->movePages({p}, to);
  afterStructureChange(to);
}

// ---------------------------------------------------------------- document tools
void MainWindow::watermark() {
  QDialog dlg(this);
  dlg.setWindowTitle(tr("Add Watermark"));
  auto* form = new QFormLayout(&dlg);
  auto* text = new QLineEdit(tr("CONFIDENTIAL"));
  auto* size = new QSpinBox;
  size->setRange(8, 300);
  size->setValue(60);
  auto* angle = new QSpinBox;
  angle->setRange(-180, 180);
  angle->setValue(45);
  auto* opacity = new QSpinBox;
  opacity->setRange(5, 100);
  opacity->setValue(25);
  opacity->setSuffix("%");
  QColor color(220, 0, 0);
  auto* colorBtn = new QPushButton(tr("Colour..."));
  connect(colorBtn, &QPushButton::clicked, &dlg, [&] {
    QColor c = QColorDialog::getColor(color, &dlg);
    if (c.isValid()) color = c;
  });
  form->addRow(tr("Text:"), text);
  form->addRow(tr("Font size:"), size);
  form->addRow(tr("Angle:"), angle);
  form->addRow(tr("Opacity:"), opacity);
  form->addRow(colorBtn);
  auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  form->addRow(bb);
  connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
  connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  if (dlg.exec() != QDialog::Accepted || text->text().isEmpty()) return;
  bool latin = true;
  for (QChar c : text->text()) latin &= c.unicode() <= 0xFF;
  if (!latin && cjkFont_.isEmpty()) {
    QMessageBox::warning(this, dlg.windowTitle(), tr("Choose a CJK TrueType font first (Tools > Text Font for CJK)."));
    return;
  }
  Color c = toColor(color);
  c.a = uint8_t(255 * opacity->value() / 100);
  snapshot();
  if (!doc_->addWatermark(text->text().toStdString(), float(size->value()), c, float(angle->value()),
                          latin ? std::string() : cjkFont_.toStdString()))
    QMessageBox::warning(this, dlg.windowTitle(), tr("Could not add the watermark."));
  afterStructureChange();
}

void MainWindow::pageNumbers() {
  QStringList formats = {"{n}", "{n} / {N}", tr("Page {n} of {N}"), "- {n} -"};
  bool ok;
  QString fmt = QInputDialog::getItem(this, tr("Add Page Numbers"), tr("Format ({n} = page, {N} = total):"), formats, 1, true, &ok);
  if (!ok || fmt.isEmpty()) return;
  QStringList pos = {tr("Bottom centre"), tr("Bottom right"), tr("Top right")};
  QString p = QInputDialog::getItem(this, tr("Add Page Numbers"), tr("Position:"), pos, 0, false, &ok);
  if (!ok) return;
  snapshot();
  if (!doc_->addPageNumbers(fmt.toStdString(), 10, int(pos.indexOf(p))))
    QMessageBox::warning(this, tr("Add Page Numbers"), tr("Page numbers support Latin text only."));
  afterStructureChange();
}

void MainWindow::flatten() {
  if (QMessageBox::question(this, tr("Flatten"), tr("Merge all annotations and form fields into the page content? They will no longer be editable.")) != QMessageBox::Yes)
    return;
  snapshot();
  for (int i = 0; i < doc_->pageCount(); ++i) doc_->flattenPage(i);
  afterStructureChange();
}

void MainWindow::chooseColor() {
  QColor c = QColorDialog::getColor(view_->annotColor(), this, tr("Colour"));
  if (!c.isValid()) return;
  view_->setAnnotColor(c);
  QPixmap pm(16, 16);
  pm.fill(c);
  colorButton_->setIcon(QIcon(pm));
}

void MainWindow::chooseFont() {
  QString path = QFileDialog::getOpenFileName(this, tr("TrueType font for Chinese/Japanese/Korean text"),
                                              cjkFont_.isEmpty() ? QString() : QFileInfo(cjkFont_).absolutePath(),
                                              tr("TrueType fonts (*.ttf *.ttc)"));
  if (path.isEmpty()) return;
  cjkFont_ = path;
  QSettings().setValue("cjkFont", path);
  view_->setCjkFont(path);
  statusBar()->showMessage(tr("CJK text font: %1").arg(path), 5000);
}

void MainWindow::find(bool forward) {
  if (!doc_) return;
  QString q = searchEdit_->text();
  if (q.isEmpty()) return;
  if (q != lastQuery_) {
    lastQuery_ = q;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    hits_ = doc_->search(q.toStdString());
    QApplication::restoreOverrideCursor();
    // Start from the first hit at/after the current page.
    hitIndex_ = -1;
    int cur = view_->currentPage();
    for (int i = 0; i < int(hits_.size()); ++i)
      if (hits_[i].page >= cur) {
        hitIndex_ = i;
        break;
      }
    if (hitIndex_ < 0 && !hits_.empty()) hitIndex_ = 0;
  } else if (!hits_.empty()) {
    hitIndex_ = (hitIndex_ + (forward ? 1 : -1) + int(hits_.size())) % int(hits_.size());
  }
  if (hits_.empty()) {
    searchLabel_->setText(tr(" No matches "));
    view_->clearSearch();
    return;
  }
  searchLabel_->setText(QString(" %1/%2 ").arg(hitIndex_ + 1).arg(hits_.size()));
  view_->setSearchHits(hits_, hitIndex_);
}

void MainWindow::about() {
  QMessageBox::about(this, tr("About EasyPdf Editor"),
                     tr("<h3>EasyPdf Editor %1</h3>"
                        "<p>A small, fast PDF editor.</p>"
                        "<p>Built on PDFium (BSD/Apache-2.0), Qt %2 (LGPL-3.0), qpdf (Apache-2.0), "
                        "HarfBuzz (MIT) and stb (public domain).</p>")
                         .arg(QApplication::applicationVersion(), qVersion()));
}
