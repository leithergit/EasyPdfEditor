// EasyPdf Editor - OCR (scanned page -> searchable PDF, or plain text) through the
// optional OCR plugin (plugins/ocr, loaded on first use; see easypdf/plugins.h).
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "easypdf/document.h"
#include "easypdf/structure.h"

namespace easypdf {

struct OcrOptions {
  std::vector<int> pages;    // 0-based; empty = all pages
  std::string lang = "zh+en";  // codes from ocrLanguages(), '+' separated
  int dpi = 300;             // render resolution handed to the plugin
  bool force = false;        // also pages that already have text
  std::string model;         // "" = the plugin's own PP-OCRv6 tiny; "small" / "medium" = that model pack
  // Progress in steps (100 per page); return false to cancel. Called on the caller's thread.
  std::function<bool(int done, int total)> progress;
};

// One recognised word, page space.
struct OcrWord {
  std::string text;
  PointF origin, end, top;  // bottom-left, bottom-right, top-left (follow page rotation)
  RectF box;                // bounding box
  int line = 0;             // line number on the page (reading order)
  float confidence = 0;
};
struct OcrPageResult {
  int page = 0;
  bool skipped = false;  // has text already (and not forced)
  std::vector<OcrWord> words;
};
struct OcrReport {
  int recognised = 0, skipped = 0, words = 0;
};

bool ocrAvailable();  // the plugin folder is present (does not load it)
// The larger recognition models, each an optional download of its own (plugins/ocr-<model>,
// model files only, read by the same plugin): "small" and "medium", most accurate last.
extern const char* const kOcrModels[2];
// Folder of an installed model pack, "" when it is not there (does not load anything).
std::string ocrModelDir(const std::string& model);
// Languages of the installed plugin, e.g. "zh,en"; loads the plugin. "" + error when missing.
std::string ocrLanguages(std::string* error = nullptr);
// True when the page has extractable text (other than white space).
bool pageHasText(Document& doc, int page);

// Renders the pages to grey at opt.dpi and recognises them. Pages with text are skipped
// (result marked skipped) unless opt.force. False on error or cancel ("cancelled").
bool ocrRecognize(Document& doc, const OcrOptions& opt, std::vector<OcrPageResult>* out,
                  std::string* error = nullptr);
// Plain text of the results: words joined by spaces, one line per text line, pages
// separated by a form feed.
std::string ocrResultText(const std::vector<OcrPageResult>& pages);
// Text-layer words (addTextLayer) for the results.
std::vector<TextLayerPage> ocrTextLayer(const std::vector<OcrPageResult>& pages);

// Recognise + add an invisible text layer. Returns the new document (nullptr with error on
// failure, cancel, or when no page needed OCR). `before` receives the serialised input (the
// undo step for the GUI).
std::unique_ptr<Document> ocrPages(Document& doc, const OcrOptions& opt, OcrReport* report = nullptr,
                                   Bytes* before = nullptr, std::string* error = nullptr);

}  // namespace easypdf
