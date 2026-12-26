#include "pluginmanager.h"
#include "mainwindow.h"

#include <QDesktopServices>
#include <QUrl>

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QPushButton>
#include <QCloseEvent>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFile>
#include <QSaveFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTimer>
#include <QToolBar>
#include <QPrintDialog>
#include <QPrinter>
#include <QVBoxLayout>

#include "convertdialogs.h"
#include "easypdf/perflog.h"
#include "dialogs.h"
#include "doctabs.h"
#include "easypdf/xfa.h"
#include "icons.h"
#include "propertypanel.h"
#include "ruler.h"
#include "splitview.h"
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
  for (const auto& c : candidates)  // TrueType outlines only (Hiragino, Noto CJK are CFF)
    if (PropertyPanel::isTrueTypeFont(c)) return c;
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

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
constexpr Qt::CaseSensitivity kPathCase = Qt::CaseInsensitive;
#else
constexpr Qt::CaseSensitivity kPathCase = Qt::CaseSensitive;
#endif

// The HIG save alert: Save (All) / Don't Save / Cancel.
QMessageBox::StandardButton askToSave(QWidget* parent, const QString& text, const QString& names,
                                      bool all) {
  QMessageBox box(QMessageBox::Warning, MainWindow::tr("Unsaved changes"), text,
                  QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, parent);
  box.setInformativeText((names.isEmpty() ? QString() : names + "\n\n") +
                         MainWindow::tr("Your changes will be lost if you don't save them."));
  if (all) box.button(QMessageBox::Save)->setText(MainWindow::tr("Save All"));
  box.button(QMessageBox::Discard)->setText(MainWindow::tr("Don't Save"));
  box.setDefaultButton(QMessageBox::Save);
  return QMessageBox::StandardButton(box.exec());
}

}  // namespace

QString DocumentTab::name() const {
  if (path.isEmpty()) return title.isEmpty() ? MainWindow::tr("Untitled") : title;
  return QFileInfo(path).fileName();
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  // window icon comes from QApplication (see main.cpp)
  // 0.5: an untouched document is reopened once PDFium has parsed this much of it (memory).
  if (!Document::parseBudget()) {
    bool ok = false;
    const int mb = qEnvironmentVariableIntValue("EASYPDF_PARSE_BUDGET_MB", &ok);
    Document::setParseBudget(uint64_t(ok ? std::max(0, mb) : 256) << 20);
  }
  setAcceptDrops(true);
  QSettings s;
  cjkFont_ = s.value("cjkFont").toString();
  if (cjkFont_.isEmpty() || !QFileInfo::exists(cjkFont_)) cjkFont_ = findCjkTrueTypeFont();
  buildUi();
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
    applyToolStyle(tool, defColor);  // the tool's saved defaults (Properties panel)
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
  toolStyleChanged();
}

MainWindow::~MainWindow() {
  sidebar_->setDocument(nullptr);
  for (const auto& t : docs_) recovery_->remove(&t->recovery);
  docs_.clear();  // each tab deletes its view before its document
}

void MainWindow::buildUi() {
  setUnifiedTitleAndToolBarOnMac(true);
  // Parents first: a widget created inside the window resolves the style sheet once, while
  // re-parenting a finished subtree (the sidebar) resolves it again for every widget in it.
  auto* central = new QWidget;
  setCentralWidget(central);
  auto* box = new QVBoxLayout(central);
  box->setContentsMargins(0, 0, 0, 0);
  box->setSpacing(0);
  // Tab strip above the toolbar, as in a browser; it shows from two documents on.
  auto* strip = new QToolBar(tr("Tabs"), this);
  strip->setObjectName("tabStrip");  // before addToolBar(), which resolves the style sheet
  addToolBar(strip);
  auto* tabBar = new DocTabBar(strip);
  tabs_ = tabBar;
  tabs_->setObjectName("docTabs");
  tabs_->setDocumentMode(true);
  tabs_->setDrawBase(false);
  tabs_->setMovable(true);
  tabs_->setExpanding(false);  // tabs keep their width and shrink only when many are open
  tabs_->setElideMode(Qt::ElideMiddle);
  tabs_->setUsesScrollButtons(true);
  tabs_->setFocusPolicy(Qt::NoFocus);
  connect(tabs_, &QTabBar::currentChanged, this, &MainWindow::tabChanged);
  connect(tabs_, &QTabBar::tabCloseRequested, this, &MainWindow::closeTab);
  tabBar->attachTo(strip);
  addToolBarBreak();
  auto* split = new QSplitter(central);
  box->addWidget(split, 1);
  sidebar_ = new Sidebar(split);  // one sidebar for all tabs: it shows the current document
  pages_ = new QStackedWidget(split);
  // With no document open the stack shows a spare, empty view; the first tab takes it over, so
  // the empty window builds no more than before tabs existed.
  view_ = new PageView(pages_);
  view_->setCjkFont(cjkFont_);
  pages_->addWidget(view_);
  split->addWidget(sidebar_);
  split->addWidget(pages_);
  split->setStretchFactor(1, 1);
  split->setSizes({220, 980});
  split->setHandleWidth(1);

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
  ctx_.open = act(file, tr("&Open..."), &MainWindow::open, QKeySequence::Open, "open", false);
  QMenu* recent = file->addMenu(tr("Open &Recent"));
  recent->setToolTipsVisible(true);
  recent->addAction(tr("No Recent Files"))->setEnabled(false);
  connect(recent, &QMenu::aboutToShow, this, [this, recent] { fillRecentMenu(recent); });
  act(file, tr("New from &Images..."), &MainWindow::createFromImages, {}, {}, false);
  act(file, tr("Con&vert Office File to PDF..."), &MainWindow::convertToPdf, {}, {}, false);
  act(file, tr("&Close"), [this] { closeTab(currentIndex()); }, QKeySequence::Close);
  file->addSeparator();
  act(file, tr("&Save"), &MainWindow::save, QKeySequence::Save, "save");
  act(file, tr("Save &As..."), &MainWindow::saveAs, QKeySequence::SaveAs);
  act(file, tr("Save &Optimized Copy..."), &MainWindow::saveOptimized);
  addAutosaveMenu(file);
  file->addSeparator();
  act(file, tr("&Protect with Password..."), &MainWindow::protect, {}, "lock");
  act(file, tr("&Remove Password..."), &MainWindow::removePassword, {}, "unlock");
  file->addSeparator();
  act(file, tr("&Export Pages..."), &MainWindow::exportPages, {}, "export");
  act(file, tr("Export to O&ffice (Word, Excel, PowerPoint)..."), &MainWindow::exportOffice);
  ctx_.properties = act(file, tr("Propert&ies..."), &MainWindow::properties, QKeySequence(tr("Ctrl+D")), "info");
  act(file, tr("&Print..."), &MainWindow::print, QKeySequence::Print, "print");
  file->addSeparator();
  act(file, tr("&Quit"), [this] { close(); }, QKeySequence::Quit, {}, false);

  // ---- Edit
  QMenu* edit = menuBar()->addMenu(tr("&Edit"));
  undoAct_ = act(edit, tr("&Undo"), &MainWindow::undo, QKeySequence::Undo, "undo");
  redoAct_ = act(edit, tr("&Redo"), &MainWindow::redo, QKeySequence::Redo, "redo");
  edit->addSeparator();
  ctx_.copy = act(edit, tr("&Copy Text"), [this] {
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
  createPanelAction(view);
  view->addSeparator();
  QAction* zin = ctx_.zoomIn = act(view, tr("Zoom &In"), [this] { view_->zoomIn(); }, QKeySequence::ZoomIn, "zoom-in");
  QAction* zout = ctx_.zoomOut = act(view, tr("Zoom &Out"), [this] { view_->zoomOut(); }, QKeySequence::ZoomOut, "zoom-out");
  ctx_.fitWidth = act(view, tr("Fit &Width"), [this] { view_->setZoom(1, PageView::FitMode::Width); },
      QKeySequence(tr("Ctrl+2")), "fit-width");
  ctx_.fitPage = act(view, tr("Fit &Page"), [this] { view_->setZoom(1, PageView::FitMode::Page); }, QKeySequence(tr("Ctrl+1")));
  ctx_.actualSize = act(view, tr("&Actual Size"), [this] { view_->setZoom(1.0f); }, QKeySequence(tr("Ctrl+0")));
  view->addSeparator();
  facingAct_ = view->addAction(makeIcon("facing-pages"), tr("&Two Pages"));
  facingAct_->setCheckable(true);
  connect(facingAct_, &QAction::toggled, this, [this](bool on) {
    for (PageView* v : pages_->findChildren<PageView*>()) v->setFacingPages(on);
  });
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
                                 cur_->doc->pageCount(), 1, &ok);
    if (ok) view_->goToPage(p - 1);
  }, QKeySequence(tr("Ctrl+G")));
  view->addSeparator();
  nextTabAct_ = act(view, tr("Show &Next Tab"), [this] {
    if (tabCount() > 1) setCurrentIndex((currentIndex() + 1) % tabCount());
  }, {}, {}, false);
  nextTabAct_->setShortcuts({QKeySequence(QKeySequence::NextChild), QKeySequence(Qt::CTRL | Qt::Key_PageDown)});
  prevTabAct_ = act(view, tr("Show Pre&vious Tab"), [this] {
    if (tabCount() > 1) setCurrentIndex((currentIndex() + tabCount() - 1) % tabCount());
  }, {}, {}, false);
  prevTabAct_->setShortcuts({QKeySequence(QKeySequence::PreviousChild), QKeySequence(Qt::CTRL | Qt::Key_PageUp)});
  addSplitActions(view);

  // ---- Pages
  QMenu* page = menuBar()->addMenu(tr("&Pages"));
  QAction* rl = ctx_.rotateLeft = act(page, tr("Rotate &Left"), [this] { rotate(-1); }, QKeySequence(tr("Ctrl+Shift+-")), "rotate-left");
  QAction* rr = ctx_.rotateRight = act(page, tr("Rotate &Right"), [this] { rotate(1); }, QKeySequence(tr("Ctrl+Shift++")), "rotate-right");
  page->addSeparator();
  QAction* ins = ctx_.insertBlank = act(page, tr("Insert &Blank Page"), &MainWindow::insertBlank, {}, "insert-page");
  act(page, tr("Insert Pages from &File..."), &MainWindow::insertFromFile, QKeySequence(tr("Ctrl+Shift+I")), "merge");
  QAction* del = ctx_.deletePages = act(page, tr("&Delete Pages"), &MainWindow::deletePages, QKeySequence(tr("Ctrl+Shift+D")), "delete-page");
  page->addSeparator();
  act(page, tr("Move Page &Up"), [this] { movePage(-1); });
  act(page, tr("Move Page Do&wn"), [this] { movePage(1); });
  act(page, tr("Re&verse Pages"), &MainWindow::reversePages);
  QAction* ext = ctx_.extract = act(page, tr("E&xtract Pages..."), &MainWindow::exportPages, {}, "extract");
  sidebar_->setPageActions({rl, rr, ins, del, ext});

  // ---- Tools (grouped the way they appear in the toolbar)
  QMenu* toolMenu = menuBar()->addMenu(tr("&Tools"));
  toolGroup_ = new QActionGroup(this);
  using T = PageView::Tool;
  const QColor yellow(kYellow), red(kRed), blue(kBlue), black(kBlack);
  selectAct_ = toolAction(toolMenu, "select", tr("Select / Fill Forms"), T::Select, QKeySequence(tr("V")));
  QAction* hand = ctx_.hand = toolAction(toolMenu, "hand", tr("Hand"), T::Hand, QKeySequence(tr("H")));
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
  QAction* editObj = ctx_.editObject = toolAction(toolMenu, "edit-object", tr("Edit Object"), T::EditObject, QKeySequence(tr("O")));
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
    QAction* a = colorMenu->addAction(QString("%1 pt").arg(w), this, [this, w] {
      strokeWidth_ = w;
      view_->setStrokeWidth(w);
      toolStyleChanged();
    });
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
  act(docMenu, tr("Recognise Te&xt (OCR)..."), &MainWindow::recognizeText);
  act(docMenu, tr("Show Recognised Text (OC&R)..."), &MainWindow::recognizedText);
  docMenu->addSeparator();
  act(docMenu, tr("Sign &Digitally..."), &MainWindow::signDigitally, {}, "sign");
  act(docMenu, tr("Stamp and Sig&n..."), [this] { stampAndSign(); });
  act(docMenu, tr("Show Si&gnatures..."), &MainWindow::showSignatures);
  act(docMenu, tr("Seal &Usage Log..."), &MainWindow::showSealLog, {}, {}, false);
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
  forms->addSeparator();
  act(forms, tr("Export XFA &Data..."), &MainWindow::xfaExportData);
  act(forms, tr("Import XFA D&ata..."), &MainWindow::xfaImportData);
  act(forms, tr("&Lay Out XFA Form..."), &MainWindow::xfaLayout);
  act(docMenu, tr("&Flatten Annotations and Forms"), &MainWindow::flatten);
  docMenu->addSeparator();
  act(docMenu, tr("&Compare with Another PDF..."), &MainWindow::compareDoc, {}, "compare");

  // ---- Help
  QMenu* help = menuBar()->addMenu(tr("&Help"));
  // Performance log: timings of opening and showing files, to find what is slow on a machine.
  QAction* perfAct = help->addAction(tr("Record &Performance Log"));
  perfAct->setCheckable(true);
  perfAct->setChecked(perf::enabled() || QSettings().value("perfLog").toBool());
  perf::setEnabled(perfAct->isChecked());
  connect(perfAct, &QAction::toggled, this, [](bool on) {
    perf::setEnabled(on);
    QSettings().setValue("perfLog", on);
  });
  help->addAction(tr("Show Performance &Log"), this, [] {
    const QString f = QString::fromStdString(perf::logPath());
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo::exists(f) ? f : QFileInfo(f).absolutePath()));
  });
  help->addAction(tr("P&lugins..."), this, [this] {
    pluginManagerDialog(this);
  });
  help->addSeparator();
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
      if (cur_) cur_->search.reset();
      view_->clearSearch();
      searchLabel_->clear();
    }
  });
  searchLabel_ = new QLabel;
  tb->addWidget(searchLabel_);
  tb->addWidget(searchEdit_);
  tb->addAction(panelAct_);

  buildToolsPanel(split, view, tb);

  // ---- wiring
  wireView(view_);
  connect(sidebar_, &Sidebar::pageActivated, this,
          [this](int p, float y) { view_->goToPage(p, y); });
  connect(sidebar_, &Sidebar::pageMoveRequested, this, [this](int from, int to) {
    // Defer: the list widget is still inside its drop handler.
    QTimer::singleShot(0, this, [this, from, to] {
      if (!cur_ || from == to) return;
      snapshot();
      cur_->doc->movePages({from}, to);
      afterStructureChange(to);
    });
  });
  // Queued: the bookmark tree is still inside its context menu when it asks.
  connect(sidebar_, &Sidebar::outlineEdited, this, &MainWindow::writeBookmarks, Qt::QueuedConnection);
  connect(sidebar_, &Sidebar::aboutToModify, this, [this] { snapshot(); });
  connect(sidebar_, &Sidebar::modified, this, [this] {
    if (!cur_) return;
    markDirty(cur_);
    updateTitle();
    updateActions();
  });
  statusBar()->setSizeGripEnabled(false);
  statusBar()->showMessage(tr("Ready"));
  resize(1200, 850);
}

void MainWindow::updatePageIndicator(int p) {
  const int n = cur_ ? cur_->doc->pageCount() : 0;
  QString label = cur_ && p >= 0 ? QString::fromStdString(cur_->doc->pageLabel(p)) : QString();
  if (!label.isEmpty() && label != QString::number(p + 1))
    pageCountLabel_->setText(QString(" / %1  (%2) ").arg(n).arg(label));
  else
    pageCountLabel_->setText(QString(" / %1 ").arg(n));
}

void MainWindow::setNightMode(bool on) {
  theme::apply(*qApp, on || theme::systemPrefersDark());
  for (PageView* v : pages_->findChildren<PageView*>()) v->setNightMode(on);
  sidebar_->setNightMode(on);
  QSettings().setValue("night", on);
}

// ---------------------------------------------------------------- tabs and document state
int MainWindow::tabCount() const { return tabs_->count(); }
int MainWindow::currentIndex() const { return tabs_->currentIndex(); }
void MainWindow::setCurrentIndex(int index) { tabs_->setCurrentIndex(index); }

DocumentTab* MainWindow::tabAt(int index) const {
  return static_cast<DocumentTab*>(tabs_->tabData(index).value<void*>());
}

int MainWindow::indexOf(const DocumentTab* t) const {
  for (int i = 0; i < tabs_->count(); ++i)
    if (tabAt(i) == t) return i;
  return -1;
}

DocumentTab* MainWindow::tabOf(const PageView* v) const {
  for (const auto& t : docs_)
    if (t->view == v || (t->view && t->view->peer() == v)) return t.get();
  return nullptr;
}

void MainWindow::wireView(PageView* v) {
  // Only the shown view drives the toolbar; edits are booked to the view's own tab.
  connect(v, &PageView::currentPageChanged, this, [this, v](int p) {
    if (v != view_ || p < 0) return;
    QSignalBlocker b(pageSpin_);
    pageSpin_->setValue(p + 1);
    sidebar_->setCurrentPage(p);
    updatePageIndicator(p);
  });
  connect(v, &PageView::zoomChanged, this, [this, v](float z) {
    if (v == view_) zoomCombo_->setEditText(QString("%1%").arg(qRound(z * 100)));
  });
  connect(v, &PageView::aboutToModify, this, [this, v] {
    if (DocumentTab* t = tabOf(v)) snapshot(t);
  });
  connect(v, &PageView::modified, this, [this, v](int page) {
    if (DocumentTab* t = tabOf(v)) afterEdit(page, t);
  });
  connect(v, &PageView::rectDrawn, this, &MainWindow::rectDrawn);
  connect(v, &PageView::contextMenuRequested, this, [this, v](const QPoint& pos, const QPoint& global) {
    if (v != view_) return;
    std::unique_ptr<QMenu> m(contextMenu(pos));
    m->exec(global);
  });
  connect(v, &PageView::statusMessage, this,
          [this](const QString& m) { statusBar()->showMessage(m, 6000); });
  connect(v, &PageView::annotationSelected, this, [this, v](int, int, bool placed) {
    if (v == view_) updatePanel(placed);
  });
}

DocumentTab* MainWindow::addTab(std::unique_ptr<Document> doc, const QString& path) {
  auto tab = std::make_unique<DocumentTab>();
  DocumentTab* t = tab.get();
  t->doc = std::move(doc);
  t->path = path;
  t->disk = DiskState::of(path);
  if (docs_.empty() && !view_->document()) {
    t->view = view_;  // the spare view of the empty window
  } else {
    t->view = new PageView(pages_);
    t->view->setCjkFont(cjkFont_);
    t->view->setNightMode(nightAct_->isChecked());
    t->view->setFacingPages(facingAct_->isChecked());
    pages_->addWidget(t->view);
    wireView(t->view);
    ruler::apply(t->view);
  }
  {
    perf::Scope s("page view: page sizes and layout");
    const uint64_t b0 = t->doc->parsedBytes(), r0 = t->doc->fileReads(), d0 = t->doc->diskReads();
    t->view->setDocument(t->doc.get());
    if (perf::enabled())
      s.detail(std::to_string(t->doc->pageCount()) + " pages, PDFium read " +
               std::to_string((t->doc->parsedBytes() - b0) >> 10) + " KB in " +
               std::to_string(t->doc->fileReads() - r0) + " requests, " +
               std::to_string(t->doc->diskReads() - d0) + " from the disk");
  }
  docs_.push_back(std::move(tab));
  int i;
  {
    QSignalBlocker b(tabs_);  // tabChanged() below, once the tab knows its document
    i = tabs_->insertTab(tabs_->currentIndex() + 1, QString());  // next to the current one
    tabs_->setTabData(i, QVariant::fromValue<void*>(t));
    QAbstractButton* close = DocTabBar::makeCloseButton();
    connect(close, &QAbstractButton::clicked, this, [this, t] { closeTab(indexOf(t)); });
    tabs_->setTabButton(i, QTabBar::RightSide, close);
    tabs_->setCurrentIndex(i);
  }
  tabChanged(i);
  return t;
}

void MainWindow::tabChanged(int index) {
  DocumentTab* t = tabAt(index);  // nullptr: the last tab was closed
  if (t && t == cur_) return;
  if (cur_) cur_->findText = searchEdit_->text();
  perf::Scope ts("switch to the tab");
  cur_ = t;
  if (t && t->view != view_) {
    PageView* old = view_;
    // Tool, colour and line width belong to the window, not to a document.
    if (t->view->tool() != old->tool()) t->view->setTool(old->tool());
    t->view->setAnnotColor(old->annotColor());
    t->view->setStrokeWidth(strokeWidth_);
    pages_->setCurrentWidget(split::host(t->view));
    view_ = t->view;
  }
  {
    perf::Scope s("sidebar: thumbnails list, bookmarks, comments, attachments");
    sidebar_->setDocument(currentDoc());
  }
  {
    QSignalBlocker b(searchEdit_);  // textChanged would reset the tab's search
    searchEdit_->setText(t ? t->findText : QString());
  }
  if (t && t->search.index >= 0 && !t->search.hits.empty())
    searchLabel_->setText(QString(" %1/%2 ").arg(t->search.index + 1).arg(t->search.hits.size()));
  else
    searchLabel_->clear();
  zoomCombo_->setEditText(QString("%1%").arg(qRound(view_->zoom() * 100)));
  perf::Scope ps2("page number box, thumbnail of the page");
  const int p = t ? view_->currentPage() : -1;
  if (p >= 0) {
    QSignalBlocker b(pageSpin_);
    pageSpin_->setRange(1, std::max(1, t->doc->pageCount()));
    pageSpin_->setValue(p + 1);
    sidebar_->setCurrentPage(p);
  }
  {
    perf::Scope ps("title, menus, property panel");
    updateTitle();
    updateActions();
    if (panel_) panel_->endBurst();  // an edit in this tab is its own undo step
    updatePanel();  // the new tab's selection (kept per view)
  }
  if (t) view_->setFocus();
}

bool MainWindow::closeTab(int index) {
  DocumentTab* t = tabAt(index);
  if (!t) return false;
  if (t->dirty) {
    setCurrentIndex(index);  // show what the question is about
    if (!maybeSave(t)) return false;
  }
  recovery_->remove(&t->recovery);  // saved, or not wanted
  removeSplit(t);
  if (tabs_->count() == 1) {  // keep its view as the spare of the empty window
    view_->setDocument(nullptr);
    t->view = nullptr;
  }
  {
    QSignalBlocker b(tabs_);
    tabs_->removeTab(indexOf(t));
  }
  tabChanged(tabs_->currentIndex());  // moves the sidebar off t's document
  for (auto it = docs_.begin(); it != docs_.end(); ++it)
    if (it->get() == t) {
      docs_.erase(it);
      break;
    }
  updateTitle();
  updateActions();
  return true;
}

void MainWindow::updateTabText(DocumentTab* t) {
  const int i = indexOf(t);
  if (i < 0) return;
  QString name = t->name();
  name.replace('&', "&&");  // no mnemonics in file names
  tabs_->setTabText(i, t->dirty ? QString::fromUtf8("• ") + name : name);
  tabs_->setTabToolTip(i, t->path.isEmpty() ? t->name() : QDir::toNativeSeparators(t->path));
}

void MainWindow::setDocument(std::unique_ptr<Document> doc, const QString& path, bool keepPosition) {
  if (!cur_) return;
  // The view and sidebar hold raw pointers: detach them before the old document dies.
  view_->setDocument(nullptr, keepPosition);
  if (PageView* o = view_->peer()) o->setDocument(nullptr, true);  // split: both panes
  sidebar_->setDocument(nullptr);
  cur_->doc = std::move(doc);
  cur_->path = path;
  view_->setDocument(cur_->doc.get(), keepPosition);
  if (PageView* o = view_->peer()) o->setDocument(cur_->doc.get(), true);
  sidebar_->setDocument(cur_->doc.get());
  cur_->search.reset();  // the old hits (and query) belong to the old document
  searchLabel_->clear();
  updateTitle();
  updateActions();
}

int MainWindow::tabOfFile(const QString& path) const {
  const QString key = QFileInfo(path).canonicalFilePath();
  for (int i = 0; !key.isEmpty() && i < tabs_->count(); ++i) {
    const DocumentTab* t = tabAt(i);
    if (!t->path.isEmpty() && QFileInfo(t->path).canonicalFilePath().compare(key, kPathCase) == 0) return i;
  }
  return -1;
}

bool MainWindow::openFile(const QString& path) {
  perf::Scope ps("open a file (until the window is ready)");
  const int64_t t0 = perf::enabled() ? perf::nowUs() : -1;
  if (t0 >= 0) ps.detail(QString("%1 bytes").arg(QFileInfo(path).size()).toStdString());
  if (int i = tabOfFile(path); i >= 0) {
    setCurrentIndex(i);  // already open: show it
    addRecent(path);
    return true;
  }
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
  {
    perf::Scope s("new tab: page view, sidebar, toolbar");
    addTab(std::move(d), path);
  }
  {
    perf::Scope s("fit to width (page layout again)");
    view_->setZoom(1, PageView::FitMode::Width);
  }
  view_->notePaintAfter(t0);  // logs when the first page is on screen
  QSettings().setValue("lastDir", QFileInfo(path).absolutePath());
  addRecent(path);
  const QString xfa = xfaNotice(*cur_->doc);  // cheap: one PDFium call, no XFA parsing
  if (!xfa.isEmpty()) statusBar()->showMessage(xfa, 15000);
  else statusBar()->showMessage(tr("Opened %1 (%2 pages)").arg(QFileInfo(path).fileName()).arg(cur_->doc->pageCount()), 4000);
  return true;
}

// ---------------------------------------------------------------- recent files (0.7.9)
void MainWindow::addRecent(const QString& path) {
  constexpr int kMax = 10;
  const QString file = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
  QSettings s;
  QStringList list = s.value("recentFiles").toStringList();
  list.removeIf([&](const QString& p) { return p.compare(file, kPathCase) == 0; });
  list.prepend(file);
  s.setValue("recentFiles", list.mid(0, kMax));
}

// Filled each time it opens. No look at the disk: a network drive that is gone would hold up
// the menu; a missing file is reported when it is chosen.
void MainWindow::fillRecentMenu(QMenu* m) {
  m->clear();
  const QStringList list = QSettings().value("recentFiles").toStringList();
  int n = 0;
  for (const QString& p : list) {
    const QString full = QDir::toNativeSeparators(p);
    const QFontMetrics fm(m->font());
    QString text = fm.elidedText(QFileInfo(p).fileName(), Qt::ElideMiddle, 320) + QString::fromUtf8("  –  ") +
                   fm.elidedText(QDir::toNativeSeparators(QFileInfo(p).path()), Qt::ElideMiddle, 320);
    text.replace('&', "&&");
    ++n;
    QAction* a = m->addAction((n < 10 ? "&" + QString::number(n) : QString("1&0")) + "  " + text);
    a->setToolTip(full);
    connect(a, &QAction::triggered, this, [this, p] { openRecent(p); });
  }
  if (list.isEmpty()) {
    m->addAction(tr("No Recent Files"))->setEnabled(false);
    return;
  }
  m->addSeparator();
  connect(m->addAction(tr("&Clear List")), &QAction::triggered, this, [] { QSettings().remove("recentFiles"); });
}

void MainWindow::openRecent(const QString& path) {
  if (QFileInfo::exists(path)) {
    openFile(path);
    return;
  }
  if (QMessageBox::question(this, tr("Open Recent"),
                            tr("%1 was moved, renamed or deleted, or its drive is not connected.\n\nRemove it from the list?")
                                .arg(QDir::toNativeSeparators(path))) != QMessageBox::Yes)
    return;
  QSettings s;
  QStringList list = s.value("recentFiles").toStringList();
  list.removeAll(path);
  s.setValue("recentFiles", list);
}

void MainWindow::openFiles(const QStringList& paths) {
  pendingOpen_ += paths;
  // Files handed over by another launch can arrive while a dialog runs an operation on the
  // current tab: switching tabs under it would redirect the operation. Wait until it closes.
  if (QApplication::activeModalWidget()) {
    QTimer::singleShot(300, this, [this] { openFiles({}); });
    return;
  }
  const QStringList todo = std::exchange(pendingOpen_, {});
  for (const QString& p : todo) openFile(p);
}

void MainWindow::snapshot(DocumentTab* t) {
  if (!t) t = cur_;
  if (!t) return;
  // 0.5: an untouched document is still its file, so its bytes are the snapshot: a copy is
  // much faster than a rewrite, which would parse (and keep) every object of a big file.
  std::vector<uint8_t> bytes;
  if (t->doc->canReload()) bytes = t->doc->sourceBytes();
  if (bytes.empty()) bytes = t->doc->saveToMemory();
  t->doc->markEdited();  // from now on its PDFium state is not its file's: never reloaded
  t->history.push(std::move(bytes));
  // Any other undo step ends the panel's editing burst, so its next edit is a step of its own
  // (the panel itself starts the burst after asking for its snapshot).
  if (panel_) panel_->endBurst();
  if (t == cur_) updateActions();
}

void MainWindow::afterEdit(int page, DocumentTab* t) {
  if (!t) t = cur_;
  if (!t) return;
  markDirty(t);
  if (PageView* o = t->view ? t->view->peer() : nullptr) {  // split: the edit shows in both
    t->view->invalidatePage(page);
    o->invalidatePage(page);
  }
  if (t != cur_) {  // e.g. a form field committed while its tab was being left
    updateTabText(t);
    return;
  }
  sidebar_->refreshThumbnail(page);
  sidebar_->refreshComments(page);
  updateTitle();
  updateActions();
}

void MainWindow::afterStructureChange(int gotoPage) {
  if (!cur_) return;
  markDirty(cur_);
  int cur = gotoPage >= 0 ? gotoPage : view_->currentPage();
  view_->setDocument(cur_->doc.get(), true);
  if (PageView* o = view_->peer()) o->setDocument(cur_->doc.get(), true);
  sidebar_->setDocument(cur_->doc.get());
  if (gotoPage >= 0) view_->goToPage(std::min(cur, cur_->doc->pageCount() - 1));
  updateTitle();
  updateActions();
}

void MainWindow::updateTitle() {
  if (cur_) updateTabText(cur_);
  setWindowTitle(cur_ ? cur_->name() + (cur_->dirty ? " *" : "") + " - EasyPdf Editor"
                      : QString("EasyPdf Editor"));
}

void MainWindow::updateActions() {
  bool has = cur_ != nullptr;
  for (QAction* a : docActions_) a->setEnabled(has);
  undoAct_->setEnabled(has && cur_->history.canUndo());
  redoAct_->setEnabled(has && cur_->history.canRedo());
  nextTabAct_->setEnabled(tabs_->count() > 1);
  prevTabAct_->setEnabled(tabs_->count() > 1);
  pageSpin_->setRange(1, has ? std::max(1, cur_->doc->pageCount()) : 1);
  updatePageIndicator(has ? view_->currentPage() : -1);
  updateSplitActions();
}

bool MainWindow::maybeSave(DocumentTab* t) {
  if (!t || !t->dirty) return true;
  auto r = askToSave(this, tr("Do you want to save the changes you made to “%1”?").arg(t->name()),
                     {}, false);
  if (r == QMessageBox::Save) {
    setCurrentIndex(indexOf(t));
    return save();
  }
  return r == QMessageBox::Discard;
}

std::vector<int> MainWindow::targetPages() const {
  if (ctxPage_ >= 0) return {ctxPage_};
  auto sel = sidebar_->selectedPages();
  if (sel.size() > 1) return sel;
  int p = view_->currentPage();
  return p >= 0 ? std::vector<int>{p} : std::vector<int>{};
}

void MainWindow::closeEvent(QCloseEvent* e) {
  std::vector<DocumentTab*> dirty;
  QStringList names;
  for (int i = 0; i < tabs_->count(); ++i)
    if (tabAt(i)->dirty) {
      dirty.push_back(tabAt(i));
      names << tabAt(i)->name();
    }
  bool ok = true;
  if (dirty.size() == 1) {
    setCurrentIndex(indexOf(dirty[0]));
    ok = maybeSave(dirty[0]);
  } else if (dirty.size() > 1) {  // one question for all of them
    if (names.size() > 8) names = names.mid(0, 8) << QString::fromUtf8("…");
    auto r = askToSave(this, tr("Do you want to save the changes to %n documents?", nullptr, int(dirty.size())),
                       names.join('\n'), true);
    ok = r != QMessageBox::Cancel;
    for (size_t i = 0; ok && r == QMessageBox::Save && i < dirty.size(); ++i) {
      setCurrentIndex(indexOf(dirty[i]));
      ok = save();  // an untitled one asks where; cancelling that keeps the window open
    }
  }
  if (!ok) {
    e->ignore();
    return;
  }
  QSettings().setValue("geometry", saveGeometry());
  e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
  if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
  QStringList files;
  for (const QUrl& u : e->mimeData()->urls())
    if (u.isLocalFile() && u.toLocalFile().endsWith(".pdf", Qt::CaseInsensitive)) files << u.toLocalFile();
  if (files.isEmpty()) return;
  e->acceptProposedAction();
  // Not inside the drop handler: an open can show a dialog, and the source waits for us.
  QTimer::singleShot(0, this, [this, files] { openFiles(files); });
}

// ---------------------------------------------------------------- file actions
void MainWindow::open() {
  const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Open PDF"), QSettings().value("lastDir").toString(),
                                                          tr("PDF files (*.pdf);;All files (*)"));
  openFiles(paths);
}

bool MainWindow::save() {
  if (!cur_) return false;
  if (cur_->path.isEmpty()) return saveAs();
  Document& d = *cur_->doc;
  // A signed file is saved as an incremental update, which keeps the signed bytes and so the
  // signatures; a full rewrite (needed after redaction) would break them: ask first.
  const int sigs = d.signatureCount();
  if (sigs > 0 && d.needsFullSave() &&
      QMessageBox::warning(this, tr("Save"),
                           tr("%1 has %n digital signature(s). Saving after redaction rewrites the whole file, "
                              "and the signatures will no longer be valid. Save anyway?", nullptr, sigs).arg(cur_->name()),
                           QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Save)
    return false;
  if (!writeDocument(cur_)) {
    QMessageBox::critical(this, tr("Save"), tr("Cannot write %1").arg(QDir::toNativeSeparators(cur_->path)));
    return false;
  }
  addRecent(cur_->path);
  updateTitle();
  statusBar()->showMessage(tr("Saved %1").arg(cur_->path), 4000);
  return true;
}

void MainWindow::settled(DocumentTab* t) {
  t->dirty = false;
  t->kept = t->edits;
  t->disk = DiskState::of(t->path);
  recovery_->remove(&t->recovery);
}

bool MainWindow::writeDocument(DocumentTab* t) {
  Document& d = *t->doc;
  const bool isSigned = d.signatureCount() > 0;
  Bytes out = d.saveToMemory(isSigned);
  // A static XFA form: copy the filled field values into its XFA data too, so Adobe Reader
  // (which shows the XFA data) agrees with what was filled in here. Not on signed files: the
  // qpdf rewrite would break the signatures.
  if (!isSigned && xfaKind(d) == XfaKind::Static) {
    Bytes synced;
    if (syncXfaData(out, d.password(), &synced)) out = std::move(synced);
  }
  Document::releaseFile(t->path.toStdString());  // Windows: the open file cannot be replaced
  QSaveFile f(t->path);  // a failed write leaves the old file as it was
  if (out.empty() || !f.open(QIODevice::WriteOnly) ||
      f.write(reinterpret_cast<const char*>(out.data()), qint64(out.size())) != qint64(out.size()) || !f.commit())
    return false;
  d.setModified(false);
  settled(t);
  updateTabText(t);
  updateTitle();
  return true;
}

bool MainWindow::saveAs() {
  if (!cur_) return false;
  QString start = cur_->path;
  if (start.isEmpty()) {
    start = QSettings().value("lastDir").toString();
    if (!cur_->title.isEmpty()) start = QDir(start).filePath(cur_->title);
  }
  QString path = QFileDialog::getSaveFileName(this, tr("Save As"), start,
                                              tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return false;
  if (!path.endsWith(".pdf", Qt::CaseInsensitive)) path += ".pdf";
  const QString before = std::exchange(cur_->path, path);
  if (save()) return true;
  cur_->path = before;  // not written: later saves (auto-save too) go on with the old file
  return false;
}

void MainWindow::saveOptimized() {
  QString path = QFileDialog::getSaveFileName(this, tr("Save Optimized Copy"), cur_->path, tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return;
  Document::WriteOptions o;
  o.optimize = true;
  std::string err;
  if (!cur_->doc->saveWithQpdf(path.toStdString(), o, &err)) {
    QMessageBox::critical(this, tr("Save"), QString::fromStdString(err));
    return;
  }
  qint64 before = QFileInfo(cur_->path).exists() ? QFileInfo(cur_->path).size() : 0;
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
  QString path = QFileDialog::getSaveFileName(this, tr("Save Protected Copy"), cur_->path, tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return;
  Document::WriteOptions o;
  o.encrypt = true;
  o.userPassword = user->text().toStdString();
  o.ownerPassword = owner->text().toStdString();
  o.allowPrint = print->isChecked();
  o.allowCopy = copy->isChecked();
  o.allowModify = modify->isChecked();
  std::string err;
  if (!cur_->doc->saveWithQpdf(path.toStdString(), o, &err))
    QMessageBox::critical(this, dlg.windowTitle(), QString::fromStdString(err));
  else
    statusBar()->showMessage(tr("Saved protected copy %1").arg(path), 5000);
}

void MainWindow::removePassword() {
  if (!cur_->doc->isEncrypted()) {
    QMessageBox::information(this, tr("Remove Password"), tr("This document is not encrypted."));
    return;
  }
  QString path = QFileDialog::getSaveFileName(this, tr("Save Unprotected Copy"), cur_->path, tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return;
  Document::WriteOptions o;
  std::string err;
  if (!cur_->doc->saveWithQpdf(path.toStdString(), o, &err))
    QMessageBox::critical(this, tr("Remove Password"), QString::fromStdString(err));
  else
    statusBar()->showMessage(tr("Saved unprotected copy %1").arg(path), 5000);
}

void MainWindow::createFromImages() {
  QStringList files = QFileDialog::getOpenFileNames(this, tr("Images to PDF"), QSettings().value("lastDir").toString(),
                                                    tr("Images (*.png *.jpg *.jpeg *.bmp *.gif *.tga)"));
  if (files.isEmpty()) return;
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
  addTab(std::move(d), {});  // a new, untitled tab
  markDirty(cur_);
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
  if (!parsePageRange(spec.toStdString(), cur_->doc->pageCount(), &list)) {
    QMessageBox::warning(this, tr("Export Pages"), tr("Invalid page range."));
    return;
  }
  QString path = QFileDialog::getSaveFileName(this, tr("Export Pages"), QString(), tr("PDF files (*.pdf)"));
  if (path.isEmpty()) return;
  auto out = cur_->doc->extractPages(list);
  std::string err;
  if (!out || !out->save(path.toStdString(), false, &err))
    QMessageBox::critical(this, tr("Export Pages"), QString::fromStdString(err));
  else
    statusBar()->showMessage(tr("Exported %1 page(s) to %2").arg(list.size()).arg(path), 5000);
}

void MainWindow::print() {
  QPrinter printer(QPrinter::HighResolution);
  printer.setDocName(QFileInfo(cur_->path).fileName());
  printer.setFromTo(1, cur_->doc->pageCount());
  QPrintDialog dlg(&printer, this);
  if (dlg.exec() != QDialog::Accepted) return;
  int from = printer.fromPage() > 0 ? printer.fromPage() - 1 : 0;
  int to = printer.toPage() > 0 ? printer.toPage() - 1 : cur_->doc->pageCount() - 1;
  QPainter p(&printer);
  const float dpi = std::min(300, printer.resolution());
  QApplication::setOverrideCursor(Qt::WaitCursor);
  for (int i = from; i <= to; ++i) {
    if (i > from) printer.newPage();
    Image img = cur_->doc->renderPage(i, dpi / 72.f, true, true);
    QImage qi(img.pixels.data(), img.width, img.height, img.stride, QImage::Format_ARGB32);
    QRect target = p.viewport();
    QSize sz = qi.size().scaled(target.size(), Qt::KeepAspectRatio);
    p.drawImage(QRect(target.topLeft(), sz), qi);
  }
  QApplication::restoreOverrideCursor();
}

// ---------------------------------------------------------------- edit
void MainWindow::undo() {
  if (!cur_ || !cur_->history.canUndo()) return;
  auto bytes = cur_->history.undo(cur_->doc->saveToMemory());
  auto d = Document::openMemory(std::move(bytes), cur_->doc->password());
  if (!d) return;
  setDocument(std::move(d), cur_->path, true);
  markDirty(cur_);
  updateTitle();
}

void MainWindow::redo() {
  if (!cur_ || !cur_->history.canRedo()) return;
  auto bytes = cur_->history.redo(cur_->doc->saveToMemory());
  auto d = Document::openMemory(std::move(bytes), cur_->doc->password());
  if (!d) return;
  setDocument(std::move(d), cur_->path, true);
  markDirty(cur_);
  updateTitle();
}

// ---------------------------------------------------------------- pages
void MainWindow::rotate(int q) {
  auto pages = targetPages();
  if (pages.empty()) return;
  snapshot();
  for (int p : pages) cur_->doc->rotatePage(p, q);
  afterStructureChange();
}

void MainWindow::deletePages() {
  auto pages = targetPages();
  if (pages.empty()) return;
  if (int(pages.size()) >= cur_->doc->pageCount()) {
    QMessageBox::warning(this, tr("Delete Pages"), tr("A document must keep at least one page."));
    return;
  }
  if (QMessageBox::question(this, tr("Delete Pages"), tr("Delete %n page(s)?", nullptr, int(pages.size()))) != QMessageBox::Yes)
    return;
  snapshot();
  cur_->doc->deletePages(pages);
  afterStructureChange(std::min(pages.front(), cur_->doc->pageCount() - 1));
}

void MainWindow::insertBlank() {
  int at = (ctxPage_ >= 0 ? ctxPage_ : view_->currentPage()) + 1;
  SizeF s = cur_->doc->pageSize(std::max(0, at - 1));
  snapshot();
  cur_->doc->insertBlankPage(at, s.width, s.height);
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
  int at = choice == where[0] ? cur + 1 : choice == where[1] ? cur : choice == where[2] ? cur_->doc->pageCount() : 0;
  snapshot();
  cur_->doc->importPages(*other, {}, at);
  afterStructureChange(at);
}

void MainWindow::movePage(int delta) {
  int p = view_->currentPage();
  int to = p + delta;
  if (p < 0 || to < 0 || to >= cur_->doc->pageCount()) return;
  snapshot();
  cur_->doc->movePages({p}, to);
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
  if (!cur_->doc->addWatermark(text->text().toStdString(), float(size->value()), c, float(angle->value()),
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
  if (!cur_->doc->addPageNumbers(fmt.toStdString(), 10, int(pos.indexOf(p))))
    QMessageBox::warning(this, tr("Add Page Numbers"), tr("Page numbers support Latin text only."));
  afterStructureChange();
}

void MainWindow::flatten() {
  if (QMessageBox::question(this, tr("Flatten"), tr("Merge all annotations and form fields into the page content? They will no longer be editable.")) != QMessageBox::Yes)
    return;
  snapshot();
  for (int i = 0; i < cur_->doc->pageCount(); ++i) cur_->doc->flattenPage(i);
  afterStructureChange();
}

void MainWindow::chooseColor() {
  QColor c = QColorDialog::getColor(view_->annotColor(), this, tr("Colour"));
  if (c.isValid()) setAnnotColor(c);
}

void MainWindow::chooseFont() {
  QString path = QFileDialog::getOpenFileName(this, tr("TrueType font for Chinese/Japanese/Korean text"),
                                              cjkFont_.isEmpty() ? QString() : QFileInfo(cjkFont_).absolutePath(),
                                              tr("TrueType fonts (*.ttf *.ttc)"));
  if (path.isEmpty()) return;
  cjkFont_ = path;
  QSettings().setValue("cjkFont", path);
  for (PageView* v : pages_->findChildren<PageView*>()) v->setCjkFont(path);
  if (panel_) panel_->setCjkFont(path);
  statusBar()->showMessage(tr("CJK text font: %1").arg(path), 5000);
}

void MainWindow::find(bool forward) {
  if (!cur_) return;
  QString q = searchEdit_->text();
  if (q.isEmpty()) return;
  QApplication::setOverrideCursor(Qt::WaitCursor);
  int i = cur_->search.step(*cur_->doc, q, forward, view_->currentPage());
  QApplication::restoreOverrideCursor();
  if (i < 0) {
    searchLabel_->setText(tr(" No matches "));
    view_->clearSearch();
    return;
  }
  searchLabel_->setText(QString(" %1/%2 ").arg(i + 1).arg(cur_->search.hits.size()));
  view_->setSearchHits(cur_->search.hits, i);
}

void MainWindow::about() {
  QMessageBox::about(this, tr("About EasyPdf Editor"),
                     tr("<h3>EasyPdf Editor %1</h3>"
                        "<p>A small, fast PDF editor.</p>"
                        "<p>Built on PDFium (BSD/Apache-2.0), Qt %2 (LGPL-3.0), qpdf (Apache-2.0), "
                        "HarfBuzz (MIT) and stb (public domain).</p>")
                         .arg(QApplication::applicationVersion(), qVersion()));
}
