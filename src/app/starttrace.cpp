#include "starttrace.h"

#include <QApplication>
#include <QEvent>
#include <QTimer>
#include <QWidget>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

#if defined(_WIN32)
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0602
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0602  // GetSystemTimePreciseAsFileTime (Windows 8+)
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/time.h>
#include <unistd.h>
#else
#include <time.h>
#include <unistd.h>
#endif

namespace starttrace {
namespace {

// All times are milliseconds on one clock; g_start is when the process was
// created (or main() was entered, where the OS does not tell us).
double nowMs() {
#if defined(_WIN32)
  FILETIME ft;
  GetSystemTimePreciseAsFileTime(&ft);
  return double((ULONGLONG(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 1e4;
#elif defined(__APPLE__)
  timeval tv;
  gettimeofday(&tv, nullptr);
  return tv.tv_sec * 1e3 + tv.tv_usec / 1e3;
#else
  timespec ts;
  clock_gettime(CLOCK_BOOTTIME, &ts);  // the clock /proc/<pid>/stat starttime uses
  return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
#endif
}

// Process creation time on the nowMs() clock; < 0 if unknown.
double processStartMs() {
#if defined(_WIN32)
  FILETIME c, e, k, u;
  if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return -1;
  return double((ULONGLONG(c.dwHighDateTime) << 32) | c.dwLowDateTime) / 1e4;
#elif defined(__APPLE__)
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, int(getpid())};
  kinfo_proc kp;
  size_t len = sizeof(kp);
  if (sysctl(mib, 4, &kp, &len, nullptr, 0) != 0 || len == 0) return -1;
  const timeval& tv = kp.kp_proc.p_starttime;
  return tv.tv_sec * 1e3 + tv.tv_usec / 1e3;
#else
  // Field 22 (starttime, clock ticks since boot); field 2 may contain spaces.
  FILE* f = std::fopen("/proc/self/stat", "r");
  if (!f) return -1;
  char buf[1024];
  const size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
  std::fclose(f);
  buf[n] = 0;
  const char* p = std::strrchr(buf, ')');
  if (!p) return -1;
  int field = 2;
  for (; *p && field < 22; ++p)
    if (*p == ' ') ++field;
  const long hz = sysconf(_SC_CLK_TCK);
  return hz > 0 ? std::strtod(p, nullptr) * 1e3 / double(hz) : -1;
#endif
}

// Taken during static initialisation of the executable, i.e. after every DLL
// it imports has been loaded and initialised. Always recorded (one clock read).
struct StaticInit {
  double t = nowMs();
};
#if defined(__GNUC__)
StaticInit g_staticInit __attribute__((init_priority(101)));
#else
StaticInit g_staticInit;
#endif

bool g_on = false;
bool g_written = false;
double g_start = 0, g_last = 0;
std::string g_log;

void line(double t, const char* what) {
  char b[160];
  std::snprintf(b, sizeof(b), "%9.1f ms  (+%7.1f)  %s\n", t - g_start, t - g_last, what);
  g_last = t;
  std::fputs(b, stderr);
  std::fflush(stderr);
  g_log += b;
}

std::string logPath() {
#if defined(_WIN32)
  wchar_t w[MAX_PATH + 1];
  const DWORD n = GetTempPathW(MAX_PATH + 1, w);
  std::wstring ws = n ? std::wstring(w, n) : std::wstring(L".\\");
  ws += L"easypdf-startup.log";
  const int len = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), -1, nullptr, 0, nullptr, nullptr);
  std::string s(len > 0 ? len - 1 : 0, '\0');
  if (len > 0) WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), -1, &s[0], len, nullptr, nullptr);
  return s;
#else
  const char* t = std::getenv("TMPDIR");
  std::string s = t && *t ? t : "/tmp";
  if (s.back() != '/') s += '/';
  return s + "easypdf-startup.log";
#endif
}

FILE* openAppend(const std::string& path) {
#if defined(_WIN32)
  const int len = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
  std::wstring w(len > 0 ? len : 1, L'\0');
  if (len > 0) MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], len);
  return _wfopen(w.c_str(), L"ab");
#else
  return std::fopen(path.c_str(), "ab");
#endif
}

class Watcher : public QObject {
 public:
  Watcher(QWidget* window, bool fileExpected) : window_(window), fileExpected_(fileExpected) {}
  bool fileOpened = false;

  bool eventFilter(QObject* o, QEvent* e) override {
    if (e->type() != QEvent::Paint) return false;
    if (!painted_ && o == window_) {
      painted_ = true;
      // Fires once this event-loop pass (painting and flushing) is done.
      QTimer::singleShot(0, this, [this] {
        mark("first paint (window visible)");
        if (!fileExpected_) done();
      });
    } else if (fileOpened && !pagePainted_ && o->parent() && o->parent()->inherits("PageView")) {
      pagePainted_ = true;
      QTimer::singleShot(0, this, [this] {
        mark("first page rendered");
        done();
      });
    }
    return false;
  }

 private:
  void done() {
    finish();
    qApp->removeEventFilter(this);
  }
  QWidget* window_;
  bool fileExpected_;
  bool painted_ = false, pagePainted_ = false;
};

Watcher* g_watcher = nullptr;

}  // namespace

bool begin(int argc, char** argv) {
  const char* env = std::getenv("EASYPDF_STARTUP_TRACE");
  g_on = env && *env && std::strcmp(env, "0") != 0;
  for (int i = 1; i < argc && !g_on; ++i)
    g_on = std::strcmp(argv[i], "--startup-trace") == 0;
  if (!g_on) return false;
  const double now = nowMs();
  const double created = processStartMs();
  g_start = created > 0 && created <= g_staticInit.t ? created : g_staticInit.t;
  g_last = g_start;
  char hdr[160];
  const std::time_t tt = std::time(nullptr);
  char when[32];
  std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", std::localtime(&tt));
  std::snprintf(hdr, sizeof(hdr), "EasyPdf Editor %s start-up trace, %s (times since %s)\n",
                EASYPDF_VERSION, when, created > 0 ? "process creation" : "static init");
  g_log = hdr;
  std::fputs(hdr, stderr);
  if (created > 0) line(g_staticInit.t, "DLLs loaded, static init");
  line(now, "main() entered");
  return true;
}

bool enabled() { return g_on; }

void mark(const char* what) {
  if (g_on) line(nowMs(), what);
}

void watch(QApplication& app, QWidget* window, bool fileExpected) {
  if (!g_on) return;
  g_watcher = new Watcher(window, fileExpected);
  g_watcher->setParent(&app);
  app.installEventFilter(g_watcher);
}

void fileOpened() {
  if (!g_on) return;
  mark("file opened");
  if (g_watcher) g_watcher->fileOpened = true;
}

void finish() {
  if (!g_on || g_written) return;
  g_written = true;
  const std::string path = logPath();
  if (FILE* f = openAppend(path)) {
    std::fputs(g_log.c_str(), f);
    std::fputs("\n", f);
    std::fclose(f);
    std::fprintf(stderr, "start-up trace appended to %s\n", path.c_str());
  }
}

}  // namespace starttrace
