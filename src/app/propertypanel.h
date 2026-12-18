#pragma once
// The right-side "Properties" panel (0.5): edits the selected annotation live, or the defaults
// of the active creation tool. Built on first use (MainWindow::ensurePanel) so an empty window
// starts no slower. The panel talks to the document only through Hooks, so its logic is tested
// with plain AnnotProps values.
#include <QElapsedTimer>
#include <QWidget>
#include <functional>
#include <utility>
#include <vector>

#include "easypdf/annotprops.h"
#include "pageview.h"

class QAction;
class QComboBox;
class QDial;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QToolButton;
class ColorRow;

class PropertyPanel : public QWidget {
  Q_OBJECT
 public:
  struct Hooks {
    std::function<bool(int page, int index, easypdf::AnnotProps* out)> get;
    std::function<bool(int page, int index, const easypdf::AnnotProps& p, QString* error)> set;
    std::function<void()> snapshot;          // undo step: once when an editing burst starts
    std::function<void(int page)> changed;   // after a successful set (repaint that page)
    std::function<void(PageView::Tool, const easypdf::AnnotProps&)> defaultsChanged;
    // A protected seal (0.7) was chosen: checks, stamp and sign (page < 0: no stamp selected).
    std::function<void(const QString& name, int page, int index)> useSeal;
  };
  enum class Mode { None, Annotation, NotEditable, Defaults };
  // Edits of the same field within this time are one undo step.
  static constexpr int kBurstMs = 1000;

  explicit PropertyPanel(QWidget* parent = nullptr);
  void setHooks(Hooks h) { hooks_ = std::move(h); }
  void setCjkFont(const QString& path);  // used when the text needs it and no font is chosen
  void setTemplateDir(const QString& dir) { templateDir_ = dir; }
  QString templateDir() const { return templateDir_; }

  // Targets. showAnnotation reads the properties through Hooks::get.
  void showAnnotation(int page, int index);
  void showToolDefaults(PageView::Tool t);
  void showNothing();
  Mode mode() const { return mode_; }
  int targetPage() const { return page_; }
  int targetIndex() const { return index_; }
  PageView::Tool targetTool() const { return tool_; }

  // Fills the widgets; only the fields in p.fields are shown. Emits nothing.
  void setProps(const easypdf::AnnotProps& p);
  const easypdf::AnnotProps& props() const { return props_; }
  bool fieldShown(uint32_t field) const;  // every bit of `field` has a visible row
  void endBurst() { burstField_ = 0; }    // the next edit starts a new undo step
  void focusText();                       // new text box / stamp / note: type to replace

  // Creation-tool defaults, kept in the settings INI ("annotDefaults/<Tool>").
  static uint32_t toolFields(PageView::Tool t);  // 0: the tool has no defaults
  static easypdf::AnnotProps toolDefaults(PageView::Tool t);
  static void saveToolDefaults(PageView::Tool t, const easypdf::AnnotProps& p);
  // Copies the style fields `from` sets (and `to` takes) into `to`; type, rect and text stay
  // unless `withText`. False when nothing changed.
  static bool mergeStyle(easypdf::AnnotProps* to, const easypdf::AnnotProps& from,
                         uint32_t fields, bool withText = false);
  static QString defaultTemplateDir();  // settings folder + "/stamps"
  static bool isTrueTypeFont(const QString& path);  // a font file the core can embed
  static QString kindName(const easypdf::AnnotProps& p);
  // A template that did not open, in words for the user (0.6).
  static QString templateProblem(easypdf::TemplateStatus s, const QString& name);

 signals:
  void applied(uint32_t field);  // an edit reached the annotation (or the defaults)

 private:
  void build();
  // props_ was edited through a widget. `key` tells editing bursts apart (default: field).
  void commit(uint32_t field, uint32_t key = 0);
  void fillFonts();
  void reloadTemplates();
  void applyTemplate(const QString& name);
  void saveTemplate();
  void deleteTemplate();
  void changeTemplatePassword();
  void lockTemplates();
  void newSeal();
  void importSeal();
  void updateTemplateActions();
  void setFontCombo(const std::string& file);

  Hooks hooks_;
  Mode mode_ = Mode::None;
  int page_ = -1, index_ = -1;
  PageView::Tool tool_ = PageView::Tool::Select;
  easypdf::AnnotProps props_;
  bool loading_ = false;
  QString cjkFont_, templateDir_;
  // editing burst
  uint32_t burstField_ = 0;
  int burstPage_ = -1, burstIndex_ = -1;
  QElapsedTimer burstClock_;

  QLabel *title_, *hint_, *status_;
  QFormLayout* form_;
  ColorRow *color_, *fill_;
  QSpinBox* opacity_;
  QDoubleSpinBox* width_;
  QComboBox *lineStyle_, *startEnd_, *endEnd_, *font_, *shape_, *templates_;
  QPlainTextEdit* text_;
  QDoubleSpinBox* fontSize_;
  QDial* dial_;
  QSpinBox* rotation_;
  QLineEdit *ringText_, *subText_;
  QToolButton *saveTemplate_, *deleteTemplate_, *templateMenu_;
  QAction *lockTemplates_, *changePassword_, *newSeal_, *importSeal_;
  QWidget *rotationRow_, *templateRow_;
  std::vector<std::pair<uint32_t, QWidget*>> rows_;  // form rows by field
  uint32_t shown_ = 0;
};
