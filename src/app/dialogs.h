#pragma once

#include <QColor>
#include <QDialog>

#include "easypdf/document.h"
#include "easypdf/structure.h"

class QCheckBox;
class QDoubleSpinBox;
class QFormLayout;
class QLineEdit;

// The one small form dialog every option dialog is built from: add rows, then run().
// OK is the default button (Apple HIG); help text is shown in the secondary text colour.
class FormDialog : public QDialog {
 public:
  FormDialog(QWidget* parent, const QString& title);
  QFormLayout* form() const { return form_; }
  QLineEdit* addText(const QString& label, const QString& value = {});
  QCheckBox* addCheck(const QString& text, bool checked);
  QDoubleSpinBox* addNumber(const QString& label, double min, double max, double value,
                            int decimals = 0, const QString& suffix = {});
  void addNote(const QString& text);
  bool run();  // adds OK / Cancel and shows the dialog modally; true when accepted

 private:
  QFormLayout* form_;
};

easypdf::Color toColor(const QColor& c);

// For a missing plugin `id`: `what` (e.g. "The OCR plugin is not installed.") followed by how
// to add it (unpack its archive into the program folder), in the UI language.
QString pluginMissingText(const QString& what, const char* id);
