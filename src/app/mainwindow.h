#pragma once

#include <QActionGroup>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QComboBox>
#include <QSpinBox>
#include <QToolButton>
#include <memory>

#include "easypdf/document.h"
#include "easypdf/structure.h"
#include "pageview.h"
#include "sidebar.h"

class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  explicit MainWindow(QWidget* parent = nullptr);
  bool openFile(const QString& path);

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
  // Ask for another PDF (with password prompt); nullptr when cancelled or unreadable.
  std::unique_ptr<easypdf::Document> openOther(const QString& title);
  void setDocument(std::unique_ptr<easypdf::Document> doc, const QString& path,
                   bool keepPosition = false);
  void snapshot();
  void afterEdit(int page);
  void afterStructureChange(int gotoPage = -1);
  void updateTitle();
  void updateActions();
  bool maybeSave();
  std::vector<int> targetPages() const;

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
  void importXfdf();
  void resetForm();
  void chooseFormField();
  void rectDrawn(PageView::Tool tool, int page, easypdf::RectF r);
  void setNightMode(bool on);
  void chooseColor();
  void chooseFont();
  void find(bool forward);
  void about();

  std::unique_ptr<easypdf::Document> doc_;
  easypdf::History history_;
  QString path_;
  bool dirty_ = false;

  PageView* view_;
  Sidebar* sidebar_;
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
  QList<QAction*> docActions_;

  TextSearch search_;
  QString cjkFont_;
  easypdf::FieldSpec::Kind fieldKind_ = easypdf::FieldSpec::Kind::Text;
};
