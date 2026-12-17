#pragma once
// Document tabs drawn like a browser's tab strip: tabs with rounded top corners on a darker
// strip, the current tab in the toolbar's colour and joined to it, thin separators between
// the other tabs, a page icon, the elided title and a close button that turns red under the
// mouse. Tabs shrink towards a minimum width as more open, then the strip scrolls.
#include <QAbstractButton>
#include <QTabBar>

class QToolBar;

class DocTabBar : public QTabBar {
 public:
  explicit DocTabBar(QWidget* parent = nullptr);
  // Puts the bar into `strip` (a toolbar row above the main toolbar, object name "tabStrip"
  // for the theme's zero padding). The row shows only while two or more documents are open.
  void attachTo(QToolBar* strip);
  // A close button for a new tab (the caller connects clicked()).
  static QAbstractButton* makeCloseButton();
  int hoveredTab() const { return hover_; }      // -1 = none
  bool closeButtonHovered(int index) const;      // the mouse is over that tab's close button

  static constexpr int kTop = 6;        // strip above the tabs
  static constexpr int kHeight = 30;    // a tab, without kTop
  static constexpr int kMinWidth = 76;  // icon, a few letters and the close button
  static constexpr int kMaxWidth = 232;

 protected:
  QSize tabSizeHint(int index) const override;
  QSize minimumTabSizeHint(int index) const override;
  void tabInserted(int index) override;
  void tabRemoved(int index) override;
  bool event(QEvent* e) override;
  void paintEvent(QPaintEvent* e) override;
  void mouseReleaseEvent(QMouseEvent* e) override;  // a middle click closes a tab

 private:
  void updateStrip();
  void setHover(int index);
  QToolBar* strip_ = nullptr;
  int hover_ = -1;
  bool styled_ = false;
};
