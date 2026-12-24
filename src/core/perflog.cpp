#include "easypdf/perflog.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>

namespace easypdf::perf {
namespace {

std::atomic<bool> g_on{[] {
  const char* e = std::getenv("EASYPDF_PERF_LOG");
  return e && *e && *e != '0';
}()};
thread_local int t_depth = 0;

std::string tempDir() {
#ifdef _WIN32
  const char* keys[] = {"TEMP", "TMP"};
#else
  const char* keys[] = {"TMPDIR", "TMP"};
#endif
  for (const char* k : keys)
    if (const char* v = std::getenv(k); v && *v) return v;
#ifdef _WIN32
  return ".";
#else
  return "/tmp";
#endif
}

void write(int depth, const char* what, int64_t us, const std::string& detail) {
  static std::mutex m;
  std::lock_guard<std::mutex> lock(m);
  static FILE* f = [] {
    FILE* x = std::fopen(logPath().c_str(), "a");
    if (x) {
      std::time_t t = std::time(nullptr);
      char when[32];
      std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", std::localtime(&t));
      std::fprintf(x, "---- EasyPdf Editor %s, %s\n", EASYPDF_VERSION, when);
    }
    return x;
  }();
  if (!f) return;
  std::fprintf(f, "%10.1f ms  %*s%s%s%s\n", double(us) / 1000.0, depth * 2, "", what,
               detail.empty() ? "" : "  (", detail.empty() ? "" : (detail + ")").c_str());
  std::fflush(f);  // a crash or a kill keeps what was measured
}

}  // namespace

bool enabled() { return g_on.load(std::memory_order_relaxed); }
void setEnabled(bool on) { g_on = on; }

std::string logPath() {
#ifdef _WIN32
  return tempDir() + "\\easypdf-perf.log";
#else
  return tempDir() + "/easypdf-perf.log";
#endif
}

int64_t nowUs() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

Scope::Scope(const char* what) : what_(what) {
  if (!enabled()) return;
  t0_ = nowUs();
  ++t_depth;
}

Scope::~Scope() {
  if (t0_ < 0) return;
  --t_depth;
  write(t_depth, what_, nowUs() - t0_, detail_);
}

void note(const char* what, int64_t startUs, const std::string& detail) {
  if (enabled() && startUs >= 0) write(t_depth, what, nowUs() - startUs, detail);
}

}  // namespace easypdf::perf
