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

// Folders searched, in order: $EASYPDF_PLUGIN_PATH (';' or ':' separated),
// <exe dir>/plugins, <exe dir>/../lib/easypdf/plugins (Linux bundle layout).
std::vector<std::string> pluginSearchDirs();

// Lists the plugins that are present without loading them (file names only),
// so start-up never pays for plugins.
std::vector<std::string> availablePluginIds();
bool pluginAvailable(const std::string& id);

// Loads plugin `id` once and returns its descriptor, or nullptr (error set).
// The library stays loaded until process exit.
const EpPlugin* loadPlugin(const std::string& id, std::string* error = nullptr);
// Host block handed to the plugin (log/progress may be set by the caller
// before use; they are read on every call).
EpHost* pluginHost(const std::string& id);

// Path of the running executable's folder (UTF-8).
std::string executableDir();

}  // namespace easypdf
