// EasyPdf Editor - dialogs for the "office" (Office <-> PDF) and "xfa" plugins.
// Free functions, so the main window only adds menu actions that call them. Everything runs
// on the GUI thread (PDFium is not thread-safe); a progress dialog keeps the window alive.
#pragma once

#include <QString>

class QWidget;
namespace easypdf {
class Document;
}

// Asks for an Office / WPS / OpenDocument file and a PDF name, converts it with the Office,
// WPS or LibreOffice already on this machine, and returns the PDF's path ("" when cancelled
// or failed; errors are shown). Offers to pick a portable LibreOffice folder when none is found.
QString convertToPdfDialog(QWidget* parent);

// Exports the PDF file at pdfPath (as saved on disk) to DOCX, XLSX, PPTX, RTF, HTML or TXT.
void exportOfficeDialog(QWidget* parent, const QString& pdfPath);

// One line for an info bar when doc is an XFA form, "" otherwise (cheap: no XFA parsing).
QString xfaNotice(const easypdf::Document& doc);

// Saves the XFA form data (datasets XML) of the PDF at pdfPath.
void xfaExportDataDialog(QWidget* parent, const QString& pdfPath, const QString& password = {});
// Loads XFA form data from an XML file into a copy of the PDF; returns the copy's path, or "".
QString xfaImportDataDialog(QWidget* parent, const QString& pdfPath, const QString& password = {});
// Lays a dynamic XFA form out with the "xfa" plugin into a static PDF (page images) chosen by
// the user; returns its path, or "". Explains how to add the plugin when it is missing.
QString xfaLayoutDialog(QWidget* parent, const QString& pdfPath, const QString& password = {});
