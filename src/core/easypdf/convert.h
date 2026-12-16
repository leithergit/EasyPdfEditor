// EasyPdf Editor - Office <-> PDF conversion through the optional "office" plugin
// (plugins/office/). Formats are taken from the file extensions.
#pragma once

#include <functional>
#include <string>

namespace easypdf {

bool officePluginAvailable();  // file check only; nothing is loaded
// "from>to" pairs the plugin can do on this machine right now, e.g. "docx>pdf,pdf>docx";
// "" with error set when the plugin is missing.
std::string conversionFormats(std::string* error = nullptr);
// Lower-case extension without the dot ("" when none).
std::string fileExtension(const std::string& path);
// Converts `in` to `out`. progress(done, total) is called during long work and returns false
// to cancel. `log` receives the plugin's notes (e.g. which program did an Office -> PDF job).
bool convertFile(const std::string& in, const std::string& out, std::string* error = nullptr,
                 const std::function<bool(int, int)>& progress = nullptr, std::string* log = nullptr);

}  // namespace easypdf
