// OCR dialogs (Document > OCR). Free functions that only need the document, so
// any window can call them. They load the OCR plugin on first use.
#pragma once

#include <QString>
#include <cstdint>
#include <memory>
#include <vector>

#include "easypdf/document.h"

class QWidget;

// True when the OCR plugin folder is installed. Otherwise, with a parent, shows a
// message on how to add it (copy plugins/ocr next to the program).
bool ocrPluginCheck(QWidget* parent);

// Asks for pages, language, resolution and whether pages with text are redone, then
// recognises them with a cancellable progress dialog and adds an invisible text layer.
// Returns the new document, or nullptr when cancelled, failed (a message was shown) or
// nothing changed. `before` receives the old state as bytes (the undo step) and
// `summary` a one-line result for the status bar.
std::unique_ptr<easypdf::Document> ocrDialog(QWidget* parent, easypdf::Document& doc, int currentPage,
                                             std::vector<uint8_t>* before = nullptr,
                                             QString* summary = nullptr);

// Same choices, but shows the recognised text in a window (copy / save as .txt).
// The document is not changed.
void ocrTextDialog(QWidget* parent, easypdf::Document& doc, int currentPage);
