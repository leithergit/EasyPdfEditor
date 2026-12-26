#pragma once

#include <QActionGroup>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QComboBox>
#include <QElapsedTimer>
#include <QSpinBox>
#include <QToolButton>
#include <memory>
#include <vector>

#include "autosave.h"
#include "easypdf/document.h"
#include "easypdf/structure.h"
#include "pageview.h"
#include "sidebar.h"

class QDockWidget;
class QMenu;
class QSplitter;
class PropertyPanel;
class QStackedWidget;
class QTabBar;
class QTimer;
class ToolsPanel;

// One open PDF: everything that differs between tabs. The sidebar, toolbar and find field are
// shared by the window and follow the current tab.
struct DocumentTab {
  std::unique_ptr<easypdf::Document> doc;
  easypdf::History history;   // undo/redo of this document only
  QString path;               // empty = untitled
  bool dirty = false;
  PageView* view = nullptr;   // owned by the window's page stack; keeps position, zoom, marks
                              // (split view: the active pane; view->peer() is the other one)
  TextSearch search;          // the last find in this document
  QString findText;           // what the find field showed for it
  QString title;              // name of an untitled document (a recovered one)
  // Auto-save (autosave.cpp).
  DiskState disk;             // the file at `path` when it was opened or last saved
  QString recovery;           // its recovery copy, if there is one
  int edits = 0;              // counts the changes; `kept` = the ones a copy holds
  int kept = 0, keptTyping = 0;  // keptTyping: copied while a form field was being typed in
  bool told = false;          // why it is not saved in place was said once
  // The view holds a raw pointer to doc: it goes first. Closing the document's pages can still
  // report form repaints (a focused field), which must not reach the deleted view.
  ~DocumentTab() {
    if (doc) doc->onFormInvalidate = nullptr;
    if (view && view->peer()) delete view->peer();  // split view: the other pane
    delete view;
  }
  QString name() const;       // file name, or "Untitled"
};

class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;
  // Opens `path` in a new tab, or shows its tab when it is already open.
  bool openFile(const QString& path);
  void openFiles(const QStringList& paths);  // one tab each; waits while a dialog is open
  void offerRecovery();  // at start: asks about copies a crashed run left behind (autosave.cpp)

  // Tabs. Every action works on the current tab; plugin dialogs take *currentDoc().
  DocumentTab* currentTab() const { return cur_; }
  easypdf::Document* currentDoc() const { return cur_ ? cur_->doc.get() : nullptr; }
  int tabCount() const;
  int currentIndex() const;
  DocumentTab* tabAt(int index) const;
  void setCurrentIndex(int index);
  bool closeTab(int index);  // asks to save a modified document; false = cancelled
  // The document area's context menu for `pos` (current view, viewport coordinates), by what
  // is there: selected text, an annotation, a link, an image (any object with Edit Object), a
  // page, or the gray area. Page actions in it (rotate, delete, ...) work on that page while
  // the menu lives. The caller owns the menu (tests inspect and trigger it without exec).
  QMenu* contextMenu(const QPoint& pos);

 protected:
  void closeEvent(QCloseEvent*) override;
  void dragEnterEvent(QDragEnterEvent*) override;
  void dropEvent(QDropEvent*) override;

 private:
  void buildUi();
  QAction* toolAction(QMenu* menu, const QString& icon, const QString& text, PageView::Tool tool,
                      const QKeySequence& key = {}, const QColor& defColor = {});
  // Toolbar button that shows the last used action of a group and lists the rest in a menu.
  void addGroupButton(QToolBar* bar, const QList<QAction*>& actions);
  void setAnnotColor(const QColor& c);
  void updatePageIndicator(int page);
  // Run a bytes -> bytes structure transform (qpdf) on the document, with undo and an error
  // message. Returns false (and leaves the document alone) on failure.
  bool runTransform(const QString& title, const easypdf::Transform& fn);
  // Runs work(progress) on a worker thread behind a modal dialog that shows the percentage;
  // progress(done, total) returns false once Cancel is pressed. False when cancelled.
  // onGuiThread: work only waits on other processes (QProcess wants the thread that owns it to
  // have an event loop); it runs here and progress() keeps the window painted.
  bool runInBackground(const QString& title, const QString& label,
                       const std::function<void(const std::function<bool(int, int)>&)>& work,
                       bool onGuiThread = false);
  // Ask for another PDF (with password prompt); nullptr when cancelled or unreadable.
  std::unique_ptr<easypdf::Document> openOther(const QString& title);
  // Replaces the current tab's document (undo, transforms).
  void setDocument(std::unique_ptr<easypdf::Document> doc, const QString& path,
                   bool keepPosition = false);
  // A new tab for `doc`, made current.
  DocumentTab* addTab(std::unique_ptr<easypdf::Document> doc, const QString& path);
  void wireView(PageView* v);
  DocumentTab* tabOf(const PageView* v) const;
  int indexOf(const DocumentTab* t) const;
  void tabChanged(int index);
  void updateTabText(DocumentTab* t);
  // The "All Tools" pane, leftmost in `split`, with its toggle in the View menu and toolbar
  // (toolsactions.cpp).
  void buildToolsPanel(QSplitter* split, QMenu* viewMenu, QToolBar* bar);
  // Undo step / change bookkeeping, for the current tab unless `t` is given.
  void snapshot(DocumentTab* t = nullptr);
  void afterEdit(int page, DocumentTab* t = nullptr);
  void afterStructureChange(int gotoPage = -1);
  void updateTitle();
  void updateActions();
  bool maybeSave(DocumentTab* t);
  // Writes `t` to its file as Save does, without questions or messages; false = file unchanged.
  bool writeDocument(DocumentTab* t);
  void settled(DocumentTab* t);  // its file now holds all of it
  // Every change to a document goes through here (starts the auto-save timer).
  void markDirty(DocumentTab* t);
  enum class Autosave { Off, Copy, File };  // QSettings "autosave"; Copy is the default
  void addAutosaveMenu(QMenu* file);
  void setAutosave(Autosave mode);
  void autosave();
  qint64 autosaveTab(DocumentTab* t, bool inField);  // the bytes written
  bool recover(RecoveryCopy c);
  // File > Open Recent: the last files opened or saved, newest first (QSettings "recentFiles").
  void addRecent(const QString& path);
  void fillRecentMenu(QMenu* m);
  void openRecent(const QString& path);
  std::vector<int> targetPages() const;  // the context menu's page, sidebar selection or current

  // actions
  void open();
  bool save();
  bool saveAs();
  void saveOptimized();
  void protect();
  void removePassword();
  void createFromImages();
  void exportPages();
  void properties();
  void print();
  void undo();
  void redo();
  void rotate(int quarterTurns);
  void deletePages();
  void insertBlank();
  void insertFromFile();
  void movePage(int delta);
  void watermark();
  void pageNumbers();
  void flatten();
  void reversePages();
  void headerFooter();
  void background();
  void autotagDoc();
  void autoBookmarks();
  void writeBookmarks();
  void pageLabels();
  void sanitizeDoc();
  bool applyRedactions();  // false when cancelled (the marks are still pending)
  void searchRedact();
  void compareDoc();
  void exportXfdf();
  // Optional plugins (pluginactions.cpp).
  bool ensureSaved(const QString& title);
  void openResult(const QString& path);
  int tabOfFile(const QString& path) const;  // index of the tab showing that file, or -1
  void signDigitally();
  void showSignatures();
  // A stamp becomes a digital signature ("seal"); page < 0: the selected annotation.
  void stampAndSign(int page = -1, int index = -1);
  // A protected seal (0.7): checks, then its look on the stamp (or a new one), signed; the tab
  // is put back as it was (the look never stays unsigned). page < 0: a new stamp mid-page.
  void useProtectedSeal(const QString& name, int page = -1, int index = -1);
  QString sealDir() const;  // where the stamp templates are (the panel's folder)
  void showSealLog();
  void recognizeText();
  void recognizedText();
  void convertToPdf();
  void exportOffice();
  void xfaExportData();
  void xfaImportData();
  void xfaLayout();
  void importXfdf();
  void resetForm();
  void chooseFormField();
  void rectDrawn(PageView::Tool tool, int page, easypdf::RectF r);
  void setNightMode(bool on);
  void chooseColor();
  void chooseFont();
  void find(bool forward);
  void about();
  // Split view and rulers (splitview.cpp).
  void addSplitActions(QMenu* view);
  void splitView(Qt::Orientation o);  // Qt::Vertical: one pane above the other
  void removeSplit(DocumentTab* t = nullptr);
  void setActivePane(PageView* v);
  void setRulers(bool on);
  void updateSplitActions();

  std::vector<std::unique_ptr<DocumentTab>> docs_;  // in opening order; the bar has its own
  DocumentTab* cur_ = nullptr;
  QTabBar* tabs_;
  QStackedWidget* pages_;
  PageView* view_;  // the current tab's view; with no tab open, a spare empty one
  Sidebar* sidebar_;
  ToolsPanel* toolsPanel_ = nullptr;
  QSpinBox* pageSpin_;
  QLabel* pageCountLabel_;
  QComboBox* zoomCombo_;
  QLineEdit* searchEdit_;
  QLabel* searchLabel_;
  QToolButton* colorButton_;
  QActionGroup* toolGroup_;
  QAction* undoAct_;
  QAction* redoAct_;
  QAction* selectAct_;
  QAction* imageAct_;
  QAction* nightAct_;
  QAction* facingAct_;
  QAction* nextTabAct_;
  QAction* prevTabAct_;
  // Window actions the context menu reuses.
  struct {
    QAction *open, *copy, *zoomIn, *zoomOut, *fitWidth, *fitPage, *actualSize, *rotateLeft,
        *rotateRight, *insertBlank, *deletePages, *extract, *properties, *hand, *editObject;
  } ctx_{};
  int ctxPage_ = -1;  // the page a context menu was opened on, while it is open
  // Tool default colours (toolbar and context menu).
  static constexpr QRgb kYellow = 0xffffcc00, kRed = 0xffff3b30, kBlue = 0xff007aff,
                        kBlack = 0xff000000;
  QStringList pendingOpen_;  // files handed over while a dialog was open
  std::unique_ptr<RecoveryStore> recovery_;
  QTimer* autosaveTimer_ = nullptr;
  QElapsedTimer lastEdit_;
  Autosave autosaveMode_ = Autosave::Copy;
  int autosaveEvery_ = 30000, autosavePause_ = 30000;  // ms after a change; longer when slow
  int autosaveWaits_ = 0;
  float strokeWidth_ = 2.0f;
  QList<QAction*> docActions_;

  QString cjkFont_;
  QAction *splitHAct_ = nullptr, *splitVAct_ = nullptr, *unsplitAct_ = nullptr,
          *rulersAct_ = nullptr;
  easypdf::FieldSpec::Kind fieldKind_ = easypdf::FieldSpec::Kind::Text;

  // ---- Properties panel (0.5, propertypanel.cpp): built on first use.
  void createPanelAction(QMenu* viewMenu);
  void ensurePanel();
  void updatePanel(bool placed = false);  // follows the current view's selection and tool
  void applyToolStyle(PageView::Tool t, const QColor& fallback);  // a tool was chosen
  void toolStyleChanged();  // toolbar colour / line width -> the current tool's defaults
  PropertyPanel* panel_ = nullptr;
  QDockWidget* panelDock_ = nullptr;
  QAction* panelAct_ = nullptr;
  bool panelAuto_ = true;     // show the panel when there is something to edit
  bool syncingStyle_ = false;
};
