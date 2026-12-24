// EasyPdf Editor - getting optional plugins from the project's GitHub release: the list of
// packages, download, SHA-256 check, and adding / replacing / removing a plugin folder.
// Nothing here runs at start-up except applyPendingPluginChanges(), which is one folder check.
// Unpacking an archive is the app's job (zip or tar.xz); it unpacks into stagingDir(id).
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace easypdf {
namespace store {

// One downloadable archive of a plugin (the XFA plugin has two: the plugin and its engine).
struct Archive {
  std::string plugin;  // folder it fills, e.g. "xfa"
  std::string file;    // file name in the release, e.g. EasyPdfEditor-0.7.4-plugin-ocr-windows-x64.zip
  uint64_t size = 0;
  std::string sha256;  // lower-case hex
};

// "<base>/<file>" where base is $EASYPDF_PLUGIN_URL or this version's GitHub release.
std::string url(const std::string& file);
const char* version();  // this build's version, e.g. "0.7.4"
// Name of the list in the release: EasyPdfEditor-<version>-plugins-<platform>.txt
std::string manifestName();
// Lines "plugin file size sha256" (blank lines and # comments skipped); false on a bad line.
bool parseManifest(const std::string& text, std::vector<Archive>* out, std::string* error);

// Downloads `url` to `path` (https, or http only to 127.0.0.1 for tests). progress(done, total)
// returns false to cancel; total is 0 when the server does not say. Windows: WinHTTP (loaded
// on first use); elsewhere the system curl.
using Progress = std::function<bool(uint64_t done, uint64_t total)>;
bool download(const std::string& url, const std::string& path, const Progress& progress, std::string* error);
bool fileSha256(const std::string& path, std::string* hex);

// The plugins folder new plugins go to: the first EASYPDF_PLUGIN_PATH folder when set, else
// <program>/plugins when it can be written, otherwise userPluginDir(). "" when none can be made.
std::string installDir();
// Where the app unpacks a plugin before commit(): <installDir>/.easypdf-pending/<id> (made empty).
std::string stagingDir(const std::string& id);
// Puts the unpacked plugin in place (writes `record`, the archives' hashes, beside it). When
// the plugin is loaded on Windows its files cannot be replaced: the change then waits for the
// next start and *later is set.
bool commit(const std::string& id, const std::string& record, bool* later, std::string* error);
// Removes the plugin's folder from installDir() (or, when loaded on Windows, at the next start).
bool remove(const std::string& id, bool* later, std::string* error);
// Finishes changes that waited for a restart. Called before anything loads a plugin.
void applyPendingPluginChanges();

// What commit() recorded ("" for a plugin unpacked by hand), and the folder's size in bytes.
std::string installedRecord(const std::string& id);
uint64_t installedSize(const std::string& id);
bool pendingRestart(const std::string& id);

}  // namespace store
}  // namespace easypdf
