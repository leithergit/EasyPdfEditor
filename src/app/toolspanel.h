#pragma once
// The "All Tools" pane: a list of the editor's tool groups, each a coloured line icon and a
// label. A group with one action runs it; a larger group opens the list of its actions, with
// a way back. The whole pane is one painted widget (no child widgets), so it costs start-up
// next to nothing.
#include <QIcon>
#include <QStaticText>
#include <QWidget>
#include <functional>
#include <vector>

class QAction;

class ToolsPanel : public QWidget {
  Q_OBJECT
 public:
  struct Tool {
    QString text;
    QIcon icon;
    std::vector<QAction*> actions;  // one: the row runs it; more: the row opens them
  };
  explicit ToolsPanel(QWidget* parent = nullptr);
  void setTools(std::vector<Tool> tools);
  const std::vector<Tool>& tools() const { return tools_; }
  // Asked before running a disabled action (e.g. no document is open yet); it may open one.
  // true = run the action now.
  void setPrepare(std::function<bool(QAction*)> f) { prepare_ = std::move(f); }

  // The rows shown now: the tools, or the actions of the open tool.
  int rowCount() const;
  QString rowText(int row) const;
  QRect rowRect(int row) const;  // widget coordinates (scrolled), empty when out of sight
  int openTool() const { return open_; }  // -1 = the list of all tools
  void activate(int row);                 // what a click on the row does
  void showAll();                         // back to the list of all tools
  QRect collapseRect() const;             // the "Collapse" link at the bottom
  QRect headerButtonRect() const;         // collapse (all tools) or back (a tool's actions)

  QSize sizeHint() const override { return {216, 480}; }
  QSize minimumSizeHint() const override { return {150, 120}; }

 signals:
  void collapseRequested();

 protected:
  void paintEvent(QPaintEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void leaveEvent(QEvent*) override;
  void wheelEvent(QWheelEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void resizeEvent(QResizeEvent*) override;
  void changeEvent(QEvent*) override;
  bool event(QEvent*) override;  // tooltips for elided rows

 private:
  enum Hit { None = -100, Header = -2, Collapse = -3 };
  int hitTest(const QPoint& p) const;  // a row, or Header / Collapse / None
  QAction* rowAction(int row) const;   // the action a row runs directly, or nullptr
  int listTop() const;
  int listHeight() const;
  void scrollBy(int dy);
  void setHover(int h);
  const QStaticText& label(int row, int width) const;  // laid out once, elided to `width`

  struct Label {
    QStaticText text;
    int width = -1;  // the width it was elided for
  };
  mutable std::vector<Label> labels_;  // the rows shown now; cleared when they change

  std::vector<Tool> tools_;
  std::function<bool(QAction*)> prepare_;
  int open_ = -1;
  int hover_ = None;
  int pressed_ = None;
  int focusRow_ = 0;
  int scroll_ = 0;
};
