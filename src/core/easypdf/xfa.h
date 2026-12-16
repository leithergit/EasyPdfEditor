// EasyPdf Editor - XFA forms without an XFA engine (no V8).
// PDFium is built without XFA, so it shows AcroForm fields only. These functions read and
// write the XFA form data (the "datasets" packet) with qpdf, keep it in step with the
// AcroForm fields of static XFA forms, and call the optional "xfa" plugin (an XFA-capable
// PDFium in a helper process) to turn a dynamic form into a static PDF.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "easypdf/document.h"

namespace easypdf {

using Bytes = std::vector<uint8_t>;

enum class XfaKind {
  None,     // no XFA
  Static,   // XFA plus AcroForm fields (XFAF / "static" form): PDFium shows the AcroForm
  Dynamic,  // NeedsRendering, or no AcroForm fields: only an XFA engine can show the form
};

struct XfaInfo {
  XfaKind kind = XfaKind::None;
  bool needsRendering = false;          // /NeedsRendering true in the catalog
  int acroFields = 0;                   // terminal AcroForm fields
  std::vector<std::string> packets;     // XFA packet names in file order, e.g. template, datasets
  size_t datasetsSize = 0;              // bytes of the datasets packet (0 = none)
};

// Cheap check on an open document (PDFium's FPDF_GetFormType; no parsing of XFA).
XfaKind xfaKind(Document& doc);
// Full report (qpdf). Returns false only when the file cannot be read.
bool xfaInfo(const Bytes& in, const std::string& password, XfaInfo* info, std::string* error = nullptr);

// The datasets packet (<xfa:datasets>...</xfa:datasets>), i.e. the form data, as XML.
bool exportXfaData(const Bytes& in, const std::string& password, std::string* xml,
                   std::string* error = nullptr);

struct XfaImportReport {
  int fieldsSet = 0;      // AcroForm fields filled from the data (static forms)
  int fieldsMissing = 0;  // AcroForm fields with no value in the data
};
// Replaces the form data. `xml` is a datasets packet as exported, or a bare data document
// (<form1>...</form1>), which is wrapped into <xfa:datasets><xfa:data>. AcroForm fields that
// map to a data value (normal XFA binding by name; see docs/PLUGINS.md) are filled too, so
// viewers without XFA show the same values.
bool importXfaData(const Bytes& in, const std::string& password, const std::string& xml, Bytes* out,
                   XfaImportReport* report = nullptr, std::string* error = nullptr);

// Writes the AcroForm field values into the datasets packet (static XFA forms), so Adobe
// Reader, which shows the XFA data, agrees with the values filled in here. Returns false on
// error; *written = number of data values written.
bool syncXfaData(const Bytes& in, const std::string& password, Bytes* out, int* written = nullptr,
                 std::string* error = nullptr);

// Removes the XFA part (and NeedsRendering), leaving a plain AcroForm document that every
// viewer shows the same way. For static forms only; a dynamic form has no AcroForm to keep.
bool removeXfa(const Bytes& in, const std::string& password, Bytes* out, std::string* error = nullptr);

// XFA field name -> data path of the normal binding: "form1[0].#subform[0].Name[1]" ->
// {"form1#0", "Name#1"} (unnamed "#..." levels dropped, index kept after '#').
std::vector<std::string> xfaDataPath(const std::string& fieldName);

// ---- optional "xfa" plugin (XFA-capable PDFium in a helper process) ------------------------
bool xfaPluginAvailable();
// True when the plugin is present AND its XFA engine (PDFium V8 build, fetched separately by
// scripts/fetch-pdfium-xfa.*) sits next to the helper, or EASYPDF_XFA_PDFIUM names one.
// File checks only: nothing is loaded.
bool xfaEngineInstalled();
// Draws every page of an XFA form, with its current data, into a new PDF (one image per page
// at `dpi`). progress(done, total) returns false to cancel.
bool xfaFlatten(const std::string& inPath, const std::string& password, const std::string& outPath,
                int dpi, std::string* error = nullptr,
                const std::function<bool(int, int)>& progress = nullptr);

}  // namespace easypdf
