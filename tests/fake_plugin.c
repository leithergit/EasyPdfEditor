/* Libraries that look like plugins but are not usable ones, for tests/feature_tests.cpp:
 * "noentry" exports no entry point, "badabi" answers for another ABI version (and keeps the
 * host pointer, as a plugin may). The loader must unload both. */
#include "../src/plugin/easypdf_plugin.h"

#ifdef EP_FAKE_BAD_ABI
static const EpPlugin kDesc = {EP_ABI_VERSION + 1000, EP_KIND_OCR, "badabi", "Bad ABI", "0", "", 0};
const EpHost* g_keptHost;
EP_EXPORT const EpPlugin* easypdf_plugin_entry(const EpHost* host) {
  g_keptHost = host;
  return &kDesc;
}
#else
EP_EXPORT int easypdf_not_a_plugin(void) { return 1; }
#endif
