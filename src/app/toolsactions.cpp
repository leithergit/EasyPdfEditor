// EasyPdf Editor - the "All Tools" pane (toolspanel.h): which tools it lists and what they run.
// Every row runs an action the menus already have; nothing here adds a feature. Rows whose
// actions all need a missing plugin are left out.
#include <QAction>
#include <QCoreApplication>
#include <QHash>
#include <QMenu>
#include <QSettings>
#include <QSplitter>
#include <QToolBar>

#include <algorithm>
#include <string>

#include "easypdf/plugins.h"
#include "icons.h"
#include "mainwindow.h"
#include "toolspanel.h"

namespace {

// A tool group: label, icon and colour, and the menu texts (source strings) of its actions.
struct ToolDef {
  const char* label;
  const char* icon;
  QRgb color;
  const char* actions[12];
};

// In the order of the pane. Tools the editor does not have are not listed.
const ToolDef kTools[] = {
    {QT_TRANSLATE_NOOP("MainWindow", "Export PDF"), "export", 0xffe0533d,
     {"Export to O&ffice (Word, Excel, PowerPoint)...", "&Export Pages..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Fill & Sign"), "sign", 0xff8e5cd9,
     {"Select / Fill Forms", "Add Text", "Place Signature...", "&Reset Form"}},
    {QT_TRANSLATE_NOOP("MainWindow", "Edit PDF"), "edit-text", 0xffd6407a,
     {"Edit Object", "Add Text", "Text Box", "Add Image", "Link", "Add &Watermark...",
      "&Header && Footer / Bates...", "Back&ground Colour...", "Add Page &Numbers..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Create PDF"), "create-pdf", 0xffe5484d,
     {"New from &Images...", "Con&vert Office File to PDF..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Combine Files"), "merge", 0xff7d5cd6, {"Insert Pages from &File..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Organize Pages"), "organize", 0xff2fa36b,
     {"Rotate &Left", "Rotate &Right", "Insert &Blank Page", "Insert Pages from &File...", "&Delete Pages",
      "E&xtract Pages...", "Move Page &Up", "Move Page Do&wn", "Re&verse Pages", "Crop", "Page &Labels..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Add Comments"), "comment", 0xffd99a00,
     {"Highlight", "Underline", "Strikeout", "Squiggly Underline", "Sticky Note", "Text Box", "Pen", "Rectangle",
      "Ellipse", "Line", "Arrow", "Eraser (delete annotation)"}},
    {QT_TRANSLATE_NOOP("MainWindow", "Scan & OCR"), "ocr", 0xff1f9e8a,
     {"Recognise Te&xt (OCR)...", "Show Recognised Text (OC&R)..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Protect PDF"), "lock", 0xff2f6fde,
     {"&Protect with Password...", "&Remove Password...", "Remove &Hidden Information..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Redact PDF"), "redact", 0xffd63c7d,
     {"Mark for Redaction", "&Search && Redact...", "Apply &Redactions..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Compress PDF"), "compress", 0xffe5484d, {"Save &Optimized Copy..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Prepare Form"), "form-field", 0xff9b59d0,
     {"Add Form &Field...", "&Export Data (XFDF)...", "&Import Data (XFDF)...", "&Reset Form",
      "Export XFA &Data...", "Import XFA D&ata...", "&Lay Out XFA Form..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Add Stamp"), "stamp", 0xff7b61ff, {"Stamp"}},
    {QT_TRANSLATE_NOOP("MainWindow", "Use Certificate"), "certificate", 0xffc0399b,
     {"Sign &Digitally...", "Show Si&gnatures..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Measure Objects"), "measure", 0xff2a9d8f, {"Measure"}},
    {QT_TRANSLATE_NOOP("MainWindow", "Compare Files"), "compare", 0xff3a78e0, {"&Compare with Another PDF..."}},
    {QT_TRANSLATE_NOOP("MainWindow", "Prepare for Accessibility"), "accessibility", 0xff7c5cd8,
     {"Auto&tag (Tagged PDF)...", "Auto &Bookmarks from Headings"}},
};

// Actions that only work with an optional plugin.
const std::pair<const char*, const char*> kNeedsPlugin[] = {
    {"Export to O&ffice (Word, Excel, PowerPoint)...", "office"},
    {"Con&vert Office File to PDF...", "office"},
    {"Recognise Te&xt (OCR)...", "ocr"},
    {"Show Recognised Text (OC&R)...", "ocr"},
    {"Sign &Digitally...", "sign"},
    {"Show Si&gnatures...", "sign"},
    {"Export XFA &Data...", "xfa"},
    {"Import XFA D&ata...", "xfa"},
    {"&Lay Out XFA Form...", "xfa"},
};

}  // namespace

void MainWindow::buildToolsPanel(QSplitter* split, QMenu* viewMenu, QToolBar* bar) {
  // The window's actions by their menu text (the same translation as in the menus).
  QHash<QString, QAction*> byText;
  for (QAction* a : findChildren<QAction*>(Qt::FindDirectChildrenOnly)) byText.insert(a->text(), a);
  const std::vector<std::string> plugins = easypdf::availablePluginIds();  // one folder listing
  auto missingPlugin = [&](const char* src) {
    for (const auto& [text, id] : kNeedsPlugin)
      if (qstrcmp(text, src) == 0) return std::find(plugins.begin(), plugins.end(), id) == plugins.end();
    return false;
  };

  std::vector<ToolsPanel::Tool> tools;
  tools.reserve(std::size(kTools));
  for (const ToolDef& d : kTools) {
    ToolsPanel::Tool t;
    for (const char* src : d.actions) {
      if (!src) break;
      if (missingPlugin(src)) continue;
      if (QAction* a = byText.value(tr(src))) t.actions.push_back(a);
    }
    if (t.actions.empty()) continue;
    t.text = tr(d.label);
    t.icon = makeIcon(QLatin1String(d.icon), d.color);
    tools.push_back(std::move(t));
  }

  // Created in the splitter it lives in (no re-parenting); leftmost, as in other editors.
  toolsPanel_ = new ToolsPanel(split);
  toolsPanel_->setTools(std::move(tools));
  // An action that needs a document, with none open: open one first, then run the action.
  toolsPanel_->setPrepare([this](QAction* a) {
    if (cur_ || !docActions_.contains(a)) return false;
    open();
    return a->isEnabled();
  });
  split->insertWidget(0, toolsPanel_);
  split->setCollapsible(0, false);
  // Tools | sidebar | pages (+ any pane after them), out of the 1200 px default window width.
  // Not from sizes(): before the first show that polishes the splitter and gives no sizes yet.
  const int w = toolsPanel_->sizeHint().width();
  QList<int> sizes(split->count(), 0);
  sizes[0] = w;
  if (sizes.size() > 1) sizes[1] = 220;
  if (sizes.size() > 2) sizes[2] = 1200 - 220 - w;
  split->setSizes(sizes);

  QAction* toggle = new QAction(makeIcon("tools"), tr("All &Tools"), this);
  toggle->setCheckable(true);
  toggle->setToolTip(tr("Show or hide the tools pane"));
  const bool shown = QSettings().value("toolsPanel", true).toBool();
  toggle->setChecked(shown);
  toolsPanel_->setVisible(shown);
  connect(toggle, &QAction::toggled, this, [this](bool on) {
    toolsPanel_->setVisible(on);
    QSettings().setValue("toolsPanel", on);
  });
  connect(toolsPanel_, &ToolsPanel::collapseRequested, toggle, [toggle] { toggle->setChecked(false); });
  // Next to the sidebar button and menu item.
  const QList<QAction*> va = viewMenu->actions(), ba = bar->actions();
  viewMenu->insertAction(va.value(1), toggle);
  bar->insertAction(ba.value(1), toggle);
}
