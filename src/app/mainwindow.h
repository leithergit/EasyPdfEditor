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
  QAction* addToolAction(QMenu* menu, QToolBar* bar, const QString& icon, const QString& text,
                         PageView::Tool tool, const QKeySequence& key, const QColor& defColor);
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
  QList<QAction*> docActions_;

  std::vector<easypdf::SearchHit> hits_;
  int hitIndex_ = -1;
  QString lastQuery_;
  QString cjkFont_;
};
