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

#include "dialogs.h"
#include "icons.h"
#include "theme.h"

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

// Round colour swatch for the colour menu and button.
QIcon swatch(const QColor& c) {
  QPixmap pm(32, 32);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(QColor(0, 0, 0, 60), 1.5));
  p.setBrush(c);
  p.drawEllipse(QRectF(4, 4, 24, 24));
  return QIcon(pm);
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  // window icon comes from QApplication (see main.cpp)
  setAcceptDrops(true);
  QSettings s;
  cjkFont_ = s.value("cjkFont").toString();
  if (cjkFont_.isEmpty() || !QFileInfo::exists(cjkFont_)) cjkFont_ = findCjkTrueTypeFont();
  buildUi();
  view_->setCjkFont(cjkFont_);
  if (s.value("night").toBool()) nightAct_->setChecked(true);
  restoreGeometry(s.value("geometry").toByteArray());
  updateTitle();
  updateActions();
}

QAction* MainWindow::toolAction(QMenu* menu, const QString& icon, const QString& text,
                                PageView::Tool tool, const QKeySequence& key,
                                const QColor& defColor) {
  QAction* a = new QAction(makeIcon(icon), text, this);
  a->setCheckable(true);
  a->setShortcut(key);
  a->setToolTip(key.isEmpty() ? text : text + " (" + key.toString(QKeySequence::NativeText) + ")");
  toolGroup_->addAction(a);
  menu->addAction(a);
  connect(a, &QAction::triggered, this, [this, tool, defColor] {
    view_->setTool(tool);
    if (defColor.isValid()) setAnnotColor(defColor);
  });
  docActions_ << a;
  return a;
}

void MainWindow::addGroupButton(QToolBar* bar, const QList<QAction*>& actions) {
  auto* b = new QToolButton;
  auto* m = new QMenu(b);
  m->addActions(actions);
  b->setMenu(m);
  b->setPopupMode(QToolButton::MenuButtonPopup);
  b->setDefaultAction(actions.first());
  for (QAction* a : actions)  // also when picked from the Tools menu or by shortcut
    connect(a, &QAction::triggered, b, [b, a] { b->setDefaultAction(a); });
  bar->addWidget(b);
}

void MainWindow::setAnnotColor(const QColor& c) {
  view_->setAnnotColor(c);
  colorButton_->setIcon(swatch(c));
}

void MainWindow::buildUi() {
  setUnifiedTitleAndToolBarOnMac(true);
  view_ = new PageView;
  sidebar_ = new Sidebar;
  auto* split = new QSplitter;
  split->addWidget(sidebar_);
  split->addWidget(view_);
  split->setStretchFactor(1, 1);
  split->setSizes({220, 980});
  split->setHandleWidth(1);
  setCentralWidget(split);

  // One clean, unified toolbar; everything else lives in the menus.
  auto* tb = addToolBar(tr("Main"));
  tb->setObjectName("main");
  tb->setIconSize(QSize(20, 20));
  tb->setMovable(false);
  tb->setFloatable(false);
  tb->setContextMenuPolicy(Qt::PreventContextMenu);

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
  act(file, tr("&Open..."), &MainWindow::open, QKeySequence::Open, "open", false);
  act(file, tr("New from &Images..."), &MainWindow::createFromImages, {}, {}, false);
  file->addSeparator();
  act(file, tr("&Save"), &MainWindow::save, QKeySequence::Save, "save");
  act(file, tr("Save &As..."), &MainWindow::saveAs, QKeySequence::SaveAs);
  act(file, tr("Save &Optimized Copy..."), &MainWindow::saveOptimized);
  file->addSeparator();
  act(file, tr("&Protect with Password..."), &MainWindow::protect, {}, "lock");
  act(file, tr("&Remove Password..."), &MainWindow::removePassword, {}, "unlock");
  file->addSeparator();
  act(file, tr("&Export Pages..."), &MainWindow::exportPages, {}, "export");
  act(file, tr("Propert&ies..."), &MainWindow::properties, QKeySequence(tr("Ctrl+D")), "info");
  act(file, tr("&Print..."), &MainWindow::print, QKeySequence::Print, "print");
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
      QKeySequence::Find, "search");
  act(edit, tr("Find &Next"), [this] { find(true); }, QKeySequence::FindNext);
  act(edit, tr("Find &Previous"), [this] { find(false); }, QKeySequence::FindPrevious);

  // ---- View
  QMenu* view = menuBar()->addMenu(tr("&View"));
  QAction* side = view->addAction(makeIcon("sidebar"), tr("&Sidebar"));
  side->setCheckable(true);
  side->setChecked(true);
  side->setShortcut(QKeySequence(tr("F4")));
  side->setToolTip(tr("Show or hide the sidebar (F4)"));
  connect(side, &QAction::toggled, sidebar_, &QWidget::setVisible);
  view->addSeparator();
  QAction* zin = act(view, tr("Zoom &In"), [this] { view_->zoomIn(); }, QKeySequence::ZoomIn, "zoom-in");
  QAction* zout = act(view, tr("Zoom &Out"), [this] { view_->zoomOut(); }, QKeySequence::ZoomOut, "zoom-out");
  act(view, tr("Fit &Width"), [this] { view_->setZoom(1, PageView::FitMode::Width); },
      QKeySequence(tr("Ctrl+2")), "fit-width");
  act(view, tr("Fit &Page"), [this] { view_->setZoom(1, PageView::FitMode::Page); }, QKeySequence(tr("Ctrl+1")));
  act(view, tr("&Actual Size"), [this] { view_->setZoom(1.0f); }, QKeySequence(tr("Ctrl+0")));
  view->addSeparator();
  QAction* facing = view->addAction(makeIcon("facing-pages"), tr("&Two Pages"));
  facing->setCheckable(true);
  connect(facing, &QAction::toggled, view_, &PageView::setFacingPages);
  nightAct_ = view->addAction(makeIcon("night"), tr("&Night Mode"));
  nightAct_->setCheckable(true);
  nightAct_->setShortcut(QKeySequence(tr("Ctrl+Shift+N")));
  connect(nightAct_, &QAction::toggled, this, &MainWindow::setNightMode);
  QAction* full = view->addAction(makeIcon("fullscreen"), tr("&Full Screen"));
  full->setCheckable(true);
  full->setShortcuts({QKeySequence(QKeySequence::FullScreen), QKeySequence(Qt::Key_F11)});
  connect(full, &QAction::toggled, this, [this](bool on) { on ? showFullScreen() : showNormal(); });
  view->addSeparator();
  act(view, tr("&Go to Page..."), [this] {
    bool ok;
    int p = QInputDialog::getInt(this, tr("Go to Page"), tr("Page:"), view_->currentPage() + 1, 1,
                                 doc_->pageCount(), 1, &ok);
    if (ok) view_->goToPage(p - 1);
  }, QKeySequence(tr("Ctrl+G")));

  // ---- Pages
  QMenu* page = menuBar()->addMenu(tr("&Pages"));
  QAction* rl = act(page, tr("Rotate &Left"), [this] { rotate(-1); }, QKeySequence(tr("Ctrl+Shift+-")), "rotate-left");
  QAction* rr = act(page, tr("Rotate &Right"), [this] { rotate(1); }, QKeySequence(tr("Ctrl+Shift++")), "rotate-right");
  page->addSeparator();
  QAction* ins = act(page, tr("Insert &Blank Page"), &MainWindow::insertBlank, {}, "insert-page");
  act(page, tr("Insert Pages from &File..."), &MainWindow::insertFromFile, QKeySequence(tr("Ctrl+Shift+I")), "merge");
  QAction* del = act(page, tr("&Delete Pages"), &MainWindow::deletePages, QKeySequence(tr("Ctrl+Shift+D")), "delete-page");
  page->addSeparator();
  act(page, tr("Move Page &Up"), [this] { movePage(-1); });
  act(page, tr("Move Page Do&wn"), [this] { movePage(1); });
  act(page, tr("Re&verse Pages"), &MainWindow::reversePages);
  QAction* ext = act(page, tr("E&xtract Pages..."), &MainWindow::exportPages, {}, "extract");
  sidebar_->setPageActions({rl, rr, ins, del, ext});

  // ---- Tools (grouped the way they appear in the toolbar)
  QMenu* toolMenu = menuBar()->addMenu(tr("&Tools"));
  toolGroup_ = new QActionGroup(this);
  using T = PageView::Tool;
  const QColor yellow(255, 204, 0), red(255, 59, 48), blue(0, 122, 255), black(0, 0, 0);
  selectAct_ = toolAction(toolMenu, "select", tr("Select / Fill Forms"), T::Select, QKeySequence(tr("V")));
  QAction* hand = toolAction(toolMenu, "hand", tr("Hand"), T::Hand, QKeySequence(tr("H")));
  toolMenu->addSeparator();
  QList<QAction*> markup = {
      toolAction(toolMenu, "highlight", tr("Highlight"), T::Highlight, QKeySequence(tr("Ctrl+Shift+H")), yellow),
      toolAction(toolMenu, "underline", tr("Underline"), T::Underline, {}, red),
      toolAction(toolMenu, "strikeout", tr("Strikeout"), T::StrikeOut, {}, red),
      toolAction(toolMenu, "squiggly", tr("Squiggly Underline"), T::Squiggly, {}, red)};
  toolMenu->addSeparator();
  QList<QAction*> draw = {
      toolAction(toolMenu, "ink", tr("Pen"), T::Ink, QKeySequence(tr("P")), blue),
      toolAction(toolMenu, "rect", tr("Rectangle"), T::Rect, {}, red),
      toolAction(toolMenu, "ellipse", tr("Ellipse"), T::Ellipse, {}, red),
      toolAction(toolMenu, "line", tr("Line"), T::Line, QKeySequence(tr("L")), red),
      toolAction(toolMenu, "arrow", tr("Arrow"), T::Arrow, {}, red)};
  toolMenu->addSeparator();
  QList<QAction*> text = {
      toolAction(toolMenu, "text", tr("Add Text"), T::Text, QKeySequence(tr("T")), black),
      toolAction(toolMenu, "textbox", tr("Text Box"), T::TextBox, {}, black),
      toolAction(toolMenu, "note", tr("Sticky Note"), T::Note, QKeySequence(tr("N")), yellow),
      toolAction(toolMenu, "stamp", tr("Stamp"), T::Stamp, {}, red)};
  toolMenu->addSeparator();
  imageAct_ = toolAction(toolMenu, "image", tr("Add Image"), T::Image);
  QAction* signAct = new QAction(makeIcon("sign"), tr("Place Signature..."), this);
  connect(signAct, &QAction::triggered, this, [this] {
    QSettings s;
    QString path = QFileDialog::getOpenFileName(
        this, tr("Signature image (transparent PNG recommended)"), s.value("signature").toString(),
        tr("Images (*.png *.jpg *.jpeg)"));
    if (path.isEmpty()) return;
    s.setValue("signature", path);
    imageAct_->setChecked(true);
    view_->setTool(PageView::Tool::Image);
    view_->setPendingImage(path);
    statusBar()->showMessage(tr("Click on the page to place the signature, or drag to size it"));
  });
  toolMenu->addAction(signAct);
  docActions_ << signAct;
  QList<QAction*> insert = {imageAct_, signAct,
                            toolAction(toolMenu, "link", tr("Link"), T::Link, {}, blue)};
  toolMenu->addSeparator();
  QAction* editObj = toolAction(toolMenu, "edit-object", tr("Edit Object"), T::EditObject, QKeySequence(tr("O")));
  toolAction(toolMenu, "eraser", tr("Eraser (delete annotation)"), T::Eraser, QKeySequence(tr("E")));
  QAction* redact = toolAction(toolMenu, "redact", tr("Mark for Redaction"), T::Redact);
  toolAction(toolMenu, "crop", tr("Crop"), T::Crop, QKeySequence(tr("C")));
  toolAction(toolMenu, "measure", tr("Measure"), T::Measure, QKeySequence(tr("M")));
  toolMenu->addSeparator();

  // Colour + line width: one pop-up button, like the shape style menu in Preview.
  colorButton_ = new QToolButton;
  colorButton_->setToolTip(tr("Colour and line width"));
  colorButton_->setPopupMode(QToolButton::InstantPopup);
  auto* colorMenu = new QMenu(colorButton_);
  const std::pair<QColor, QString> palette[] = {
      {red, tr("Red")}, {QColor(255, 149, 0), tr("Orange")}, {yellow, tr("Yellow")},
      {QColor(52, 199, 89), tr("Green")}, {blue, tr("Blue")}, {QColor(175, 82, 222), tr("Purple")},
      {black, tr("Black")}};
  for (const auto& [c, name] : palette)
    colorMenu->addAction(swatch(c), name, this, [this, c] { setAnnotColor(c); });
  colorMenu->addAction(tr("Other Colour..."), this, &MainWindow::chooseColor);
  colorMenu->addSection(tr("Line Width"));
  auto* widths = new QActionGroup(colorMenu);
  for (float w : {1.f, 2.f, 3.f, 5.f, 8.f}) {
    QAction* a = colorMenu->addAction(QString("%1 pt").arg(w), this, [this, w] { view_->setStrokeWidth(w); });
    a->setCheckable(true);
    a->setChecked(w == 2.f);
    widths->addAction(a);
  }
  colorButton_->setMenu(colorMenu);
  setAnnotColor(view_->annotColor());
  act(toolMenu, tr("&Colour..."), &MainWindow::chooseColor);
  act(toolMenu, tr("Text &Font for CJK..."), &MainWindow::chooseFont, {}, {}, false);
  selectAct_->setChecked(true);

  // ---- Document
  QMenu* docMenu = menuBar()->addMenu(tr("&Document"));
  act(docMenu, tr("Add &Watermark..."), &MainWindow::watermark, {}, "watermark");
  act(docMenu, tr("Add Page &Numbers..."), &MainWindow::pageNumbers);
  act(docMenu, tr("&Header && Footer / Bates..."), &MainWindow::headerFooter, {}, "header-footer");
  act(docMenu, tr("Back&ground Colour..."), &MainWindow::background, {}, "background");
  docMenu->addSeparator();
  act(docMenu, tr("Auto&tag (Tagged PDF)..."), &MainWindow::autotagDoc, {}, "tag");
  act(docMenu, tr("Auto &Bookmarks from Headings"), &MainWindow::autoBookmarks, {}, "bookmark-auto");
  act(docMenu, tr("Page &Labels..."), &MainWindow::pageLabels);
  docMenu->addSeparator();
  act(docMenu, tr("Apply &Redactions..."), &MainWindow::applyRedactions, {}, "redact");
  act(docMenu, tr("&Search && Redact..."), &MainWindow::searchRedact, {}, "find-replace");
  act(docMenu, tr("Remove &Hidden Information..."), &MainWindow::sanitizeDoc, {}, "sanitize");
  docMenu->addSeparator();
  QMenu* forms = docMenu->addMenu(makeIcon("form-field"), tr("F&orms"));
  QAction* field = toolAction(forms, "form-field", tr("Add Form &Field..."), T::FormField);
  connect(field, &QAction::triggered, this, &MainWindow::chooseFormField);
  act(forms, tr("&Export Data (XFDF)..."), &MainWindow::exportXfdf);
  act(forms, tr("&Import Data (XFDF)..."), &MainWindow::importXfdf);
  act(forms, tr("&Reset Form"), &MainWindow::resetForm);
  act(docMenu, tr("&Flatten Annotations and Forms"), &MainWindow::flatten);
  docMenu->addSeparator();
  act(docMenu, tr("&Compare with Another PDF..."), &MainWindow::compareDoc, {}, "compare");

  // ---- Help
  QMenu* help = menuBar()->addMenu(tr("&Help"));
  act(help, tr("&About EasyPdf Editor"), &MainWindow::about, {}, {}, false);

  // ---- toolbar: view controls | tools | colour ... search
  tb->addAction(side);
  tb->addSeparator();
  tb->addAction(zout);
  zoomCombo_ = new QComboBox;
  zoomCombo_->setEditable(true);
  for (int z : {50, 75, 100, 125, 150, 200, 300, 400}) zoomCombo_->addItem(QString("%1%").arg(z));
  zoomCombo_->setMinimumContentsLength(4);
  zoomCombo_->setToolTip(tr("Zoom"));
  connect(zoomCombo_, &QComboBox::textActivated, this, [this](const QString& t) {
    QString s = t;
    s.remove('%');
    bool ok;
    float z = s.toFloat(&ok);
    if (ok && z > 0) view_->setZoom(z / 100.f);
  });
  tb->addWidget(zoomCombo_);
  tb->addAction(zin);
  tb->addSeparator();
  pageSpin_ = new QSpinBox;
  pageSpin_->setRange(1, 1);
  pageSpin_->setKeyboardTracking(false);
  pageSpin_->setButtonSymbols(QAbstractSpinBox::NoButtons);
  pageSpin_->setAlignment(Qt::AlignCenter);
  pageSpin_->setMinimumWidth(44);
  pageSpin_->setToolTip(tr("Page"));
  connect(pageSpin_, &QSpinBox::valueChanged, this, [this](int v) {
    if (view_->currentPage() != v - 1) view_->goToPage(v - 1);
  });
  tb->addWidget(pageSpin_);
  pageCountLabel_ = new QLabel(" / 0 ");
  tb->addWidget(pageCountLabel_);
  tb->addSeparator();
  tb->addAction(selectAct_);
  tb->addAction(hand);
  tb->addSeparator();
  addGroupButton(tb, markup);
  addGroupButton(tb, draw);
  addGroupButton(tb, text);
  addGroupButton(tb, insert);
  tb->addAction(editObj);
  tb->addAction(redact);
  tb->addWidget(colorButton_);
  auto* spacer = new QWidget;
  spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  tb->addWidget(spacer);
  searchEdit_ = new QLineEdit;
  searchEdit_->setPlaceholderText(tr("Find in document"));
  searchEdit_->setClearButtonEnabled(true);
  searchEdit_->addAction(makeIcon("search"), QLineEdit::LeadingPosition);
  searchEdit_->setMaximumWidth(220);
  connect(searchEdit_, &QLineEdit::returnPressed, this, [this] {
    find(!(QApplication::keyboardModifiers() & Qt::ShiftModifier));
  });
  connect(searchEdit_, &QLineEdit::textChanged, this, [this](const QString& t) {
    if (t.isEmpty()) {
      search_.reset();
      view_->clearSearch();
      searchLabel_->clear();
    }
  });
  searchLabel_ = new QLabel;
  tb->addWidget(searchLabel_);
  tb->addWidget(searchEdit_);

  // ---- wiring
  connect(view_, &PageView::currentPageChanged, this, [this](int p) {
    if (p < 0) return;
    QSignalBlocker b(pageSpin_);
    pageSpin_->setValue(p + 1);
    sidebar_->setCurrentPage(p);
    updatePageIndicator(p);
  });
  connect(view_, &PageView::zoomChanged, this, [this](float z) {
    zoomCombo_->setEditText(QString("%1%").arg(qRound(z * 100)));
  });
  connect(view_, &PageView::aboutToModify, this, &MainWindow::snapshot);
  connect(view_, &PageView::modified, this, &MainWindow::afterEdit);
  connect(view_, &PageView::rectDrawn, this, &MainWindow::rectDrawn);
  connect(view_, &PageView::statusMessage, this,
          [this](const QString& m) { statusBar()->showMessage(m, 6000); });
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
  // Queued: the bookmark tree is still inside its context menu when it asks.
  connect(sidebar_, &Sidebar::outlineEdited, this, &MainWindow::writeBookmarks, Qt::QueuedConnection);
  connect(sidebar_, &Sidebar::aboutToModify, this, &MainWindow::snapshot);
  connect(sidebar_, &Sidebar::modified, this, [this] {
    dirty_ = true;
    updateTitle();
    updateActions();
  });
  statusBar()->setSizeGripEnabled(false);
  statusBar()->showMessage(tr("Ready"));
  resize(1200, 850);
}

void MainWindow::updatePageIndicator(int p) {
  const int n = doc_ ? doc_->pageCount() : 0;
  QString label = doc_ && p >= 0 ? QString::fromStdString(doc_->pageLabel(p)) : QString();
  if (!label.isEmpty() && label != QString::number(p + 1))
    pageCountLabel_->setText(QString(" / %1  (%2) ").arg(n).arg(label));
  else
    pageCountLabel_->setText(QString(" / %1 ").arg(n));
}

void MainWindow::setNightMode(bool on) {
  theme::apply(*qApp, on || theme::systemPrefersDark());
  view_->setNightMode(on);
  sidebar_->setNightMode(on);
  QSettings().setValue("night", on);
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
  search_.reset();  // the old hits (and query) belong to the old document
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
  updatePageIndicator(has ? view_->currentPage() : -1);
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
  FormDialog dlg(this, tr("Protect with Password"));
  QLineEdit* user = dlg.addText(tr("Open password:"));
  QLineEdit* user2 = dlg.addText(tr("Confirm:"));
  QLineEdit* owner = dlg.addText(tr("Permissions password:"));
  for (QLineEdit* e : {user, user2, owner}) e->setEchoMode(QLineEdit::Password);
  QCheckBox* print = dlg.addCheck(tr("Allow printing"), true);
  QCheckBox* copy = dlg.addCheck(tr("Allow copying text"), true);
  QCheckBox* modify = dlg.addCheck(tr("Allow editing"), true);
  dlg.addNote(tr("Encryption: AES-256"));
  if (!dlg.run()) return;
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
  auto other = openOther(tr("Insert Pages from File"));
  if (!other) return;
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
  FormDialog dlg(this, tr("Add Watermark"));
  QLineEdit* text = dlg.addText(tr("Text:"), tr("CONFIDENTIAL"));
  auto* size = dlg.addNumber(tr("Font size:"), 8, 300, 60);
  auto* angle = dlg.addNumber(tr("Angle:"), -180, 180, 45);
  auto* opacity = dlg.addNumber(tr("Opacity:"), 5, 100, 25, 0, "%");
  QColor color(220, 0, 0);
  auto* colorBtn = new QPushButton(tr("Colour..."));
  connect(colorBtn, &QPushButton::clicked, &dlg, [&] {
    QColor c = QColorDialog::getColor(color, &dlg);
    if (c.isValid()) color = c;
  });
  dlg.form()->addRow(QString(), colorBtn);
  if (!dlg.run() || text->text().isEmpty()) return;
  const bool latin = PageView::isLatin(text->text());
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
  QApplication::setOverrideCursor(Qt::WaitCursor);
  int i = search_.step(*doc_, q, forward, view_->currentPage());
  QApplication::restoreOverrideCursor();
  if (i < 0) {
    searchLabel_->setText(tr(" No matches "));
    view_->clearSearch();
    return;
  }
  searchLabel_->setText(QString(" %1/%2 ").arg(i + 1).arg(search_.hits.size()));
  view_->setSearchHits(search_.hits, i);
}

void MainWindow::about() {
  QMessageBox::about(this, tr("About EasyPdf Editor"),
                     tr("<h3>EasyPdf Editor %1</h3>"
                        "<p>A small, fast PDF editor.</p>"
                        "<p>Built on PDFium (BSD/Apache-2.0), Qt %2 (LGPL-3.0), qpdf (Apache-2.0), "
                        "HarfBuzz (MIT) and stb (public domain).</p>")
                         .arg(QApplication::applicationVersion(), qVersion()));
}
