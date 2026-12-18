// Helpers shared between the core's translation units (not part of the public API).
#pragma once

#include <fpdfview.h>

#include "../plugin/easypdf_plugin.h"

#include <functional>
#include <string>
#include <vector>

#include "easypdf/document.h"

namespace easypdf {
FPDF_WIDESTRING wide(const std::u16string& s);
bool readFile(const std::string& path, std::vector<uint8_t>* out);
// Text object with Helvetica (Latin) or an embedded, subset TrueType font.
FPDF_PAGEOBJECT makeText(FPDF_DOCUMENT doc, const std::string& utf8, float size, Color c,
                         const std::string& fontFile, std::string* error);
// Bounds of a page object (page space).
RectF objBounds(FPDF_PAGEOBJECT o);
// Adds a character box (or a run) to `runs`, joined with the last run when it continues it on
// the same line: one rect per run, inter-character gaps filled (shapes.cpp).
void mergeTextRun(std::vector<RectF>* runs, RectF r);
// Colour EasyPdf stored for an annotation (FPDFAnnot_GetColor fails once it has an appearance).
bool storedAnnotColor(FPDF_ANNOTATION a, Color* c);
// Stamp template files (shapes.cpp): the file of a template name (empty: invalid), the
// template's key=value text (no position) and the props it describes (false: not a stamp).
std::string stampTemplatePath(const std::string& dir, const std::string& name);
std::string stampTemplateText(const AnnotProps& p);
bool stampTemplateFromText(const std::string& text, AnnotProps* out);
// True when every character fits Latin-1 (drawable with the standard Helvetica).
bool isLatin1Text(const std::u16string& s);
// Content mark on page objects EasyPdf added (text from addText), so the Select tool can
// tell them from the page's own text (0.7.1).
inline constexpr char kAddedMark[] = "EasyPdfAdded";
bool hasAddedMark(FPDF_PAGEOBJECT o);
// Calls a PDFium "get UTF-16 string" function twice (size, then data) and returns the text
// without its terminator. `get(buffer, bytes)` returns the byte length incl. terminator.
std::u16string readUtf16(const std::function<unsigned long(unsigned short*, unsigned long)>& get);
// XML text escaping (&, <, >, ") and unescaping (named and numeric entities).
std::string xmlEscape(const std::string& s);
std::string xmlUnescape(const std::string& s);
inline std::string readUtf8(const std::function<unsigned long(unsigned short*, unsigned long)>& get) {
  return utf16ToUtf8(readUtf16(get));
}
// Host block for one plugin call: progress and log go to the given callbacks.
struct PluginCall {
  PluginCall(const std::string& id, const std::function<bool(int, int)>* progress, std::string* log);
  PluginCall(const PluginCall&) = delete;
  PluginCall& operator=(const PluginCall&) = delete;
  EpHost host{};
  const std::function<bool(int, int)>* progress;
  std::string* log;
};
}  // namespace easypdf
