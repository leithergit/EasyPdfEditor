// EasyPdf Editor - optional plugins (OCR, signing, Office conversion, XFA).
// Loaded lazily on first use; see src/plugin/easypdf_plugin.h for the ABI.
#pragma once

#include <string>
#include <vector>

struct EpPlugin;
struct EpHost;

namespace easypdf {

struct PluginInfo {
  std::string id, name, version, licenses, path;
  int kind = 0;
};

// Folders searched, in order: $EASYPDF_PLUGIN_PATH (';' or ':' separated; relative entries
// are taken from the current folder), <exe dir>/plugins, <exe dir>/../lib/easypdf/plugins
// (Linux install layout).
// Last comes userPluginDir(), where downloaded plugins go when the program folder is read-only.
std::vector<std::string> pluginSearchDirs();
// %LOCALAPPDATA%/EasyPdfEditor/plugins, ~/Library/Application Support/EasyPdfEditor/plugins
// or $XDG_DATA_HOME (~/.local/share)/EasyPdfEditor/plugins; "" when there is no such folder.
std::string userPluginDir();
bool pluginLoaded(const std::string& id);  // loadPlugin() succeeded in this process

// Lists the plugins that are present without loading them (file names only),
// so start-up never pays for plugins.
std::vector<std::string> availablePluginIds();
bool pluginAvailable(const std::string& id);

// How to add a missing plugin: unpack `archive` (its download's file name) into `into` (the
// program folder); that adds the folder `adds`, e.g. "plugins/ocr".
struct PluginPackage {
  std::string archive, into, adds;
};
PluginPackage pluginPackage(const std::string& id);

// Loads plugin `id` once and returns its descriptor, or nullptr (error set; for a missing
// plugin it says how to add it). The library stays loaded until process exit; a library that
// turns out not to be a usable plugin is unloaded again.
const EpPlugin* loadPlugin(const std::string& id, std::string* error = nullptr);
// Host block handed to the plugin (log/progress may be set by the caller
// before use; they are read on every call).
EpHost* pluginHost(const std::string& id);

// Path of the running executable's folder (UTF-8).
std::string executableDir();

}  // namespace easypdf
