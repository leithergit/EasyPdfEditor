// Office <-> PDF conversion via the "office" plugin; shared plugin-call helper.
#include "easypdf/convert.h"

#include <cctype>

#include "../plugin/easypdf_plugin.h"
#include "easypdf/document.h"
#include "easypdf/plugins.h"
#include "internal.h"

namespace easypdf {

namespace {
int progressThunk(void* ctx, int done, int total) {
  auto* c = static_cast<PluginCall*>(ctx);
  return !c->progress || !*c->progress || (*c->progress)(done, total) ? 1 : 0;
}
void logThunk(void* ctx, const char* msg) {
  auto* c = static_cast<PluginCall*>(ctx);
  if (c->log && msg) *c->log += std::string(msg) + "\n";
}
}  // namespace

PluginCall::PluginCall(const std::string& id, const std::function<bool(int, int)>* p, std::string* l)
    : progress(p), log(l) {
  if (EpHost* h = pluginHost(id)) host = *h;
  host.progress = progressThunk;
  host.log = logThunk;
  host.ctx = this;
}

bool officePluginAvailable() { return pluginAvailable("office"); }

namespace {
const EpConvertApi* officeApi(std::string* error) {
  std::string err;
  const EpPlugin* p = loadPlugin("office", &err);
  if (!p || p->kind != EP_KIND_CONVERT || !p->api) {
    if (error) *error = p ? "the office plugin is not a conversion plugin" : err;
    return nullptr;
  }
  return static_cast<const EpConvertApi*>(p->api);
}
}  // namespace

std::string conversionFormats(std::string* error) {
  const EpConvertApi* api = officeApi(error);
  return api && api->formats ? api->formats() : std::string();
}

std::string fileExtension(const std::string& path) {
  size_t slash = path.find_last_of("/\\"), dot = path.rfind('.');
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
  std::string e = path.substr(dot + 1);
  for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return e;
}

bool convertFile(const std::string& in, const std::string& out, std::string* error,
                 const std::function<bool(int, int)>& progress, std::string* log) {
  const EpConvertApi* api = officeApi(error);
  if (!api) return false;
  const std::string from = fileExtension(in), to = fileExtension(out);
  if (from.empty() || to.empty()) {
    if (error) *error = "cannot tell the formats from the file names (no extension)";
    return false;
  }
  if (from == "pdf") initLibrary();  // the exporter uses the app's PDFium
  PluginCall call("office", &progress, log);
  char buf[1024] = {0};
  if (api->convert(in.c_str(), out.c_str(), from.c_str(), to.c_str(), &call.host, buf, sizeof buf) != 0) {
    if (error) *error = buf[0] ? buf : "conversion failed";
    return false;
  }
  return true;
}

}  // namespace easypdf
