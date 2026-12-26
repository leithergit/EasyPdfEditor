#include <QApplication>
#include <QDir>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>
#include <QSettings>
#include <QTimer>

#include "easypdf/pluginstore.h"
#include "easypdf/document.h"
#include "appicon.h"
#include "icons.h"
#include "theme.h"
#include "instance.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
#include <memory>
#if defined(Q_OS_WIN)
#include <windows.h>
#include <psapi.h>
#endif

namespace {
// Once the window is closed the process must end, whatever a system component loaded into
// it (a printer driver, a shell extension from the file dialog) does at exit. A watchdog
// ends it 10 s after the close and notes in <temp>/easypdf-exit.log where it was stuck.
std::atomic<const char*> g_exitStage{"running"};
std::string g_exitLog;

#if defined(Q_OS_WIN)
HANDLE g_mainThread = nullptr;

// 0.7.6: names what the stuck main thread is in. The DLLs its stack points into (return
// addresses, nearest first; Windows' own DLLs left out), and every DLL loaded from outside the
// Windows and program folders (shell extensions, printer drivers, security tools).
void logModules(FILE* f) {
  HMODULE mods[1024];
  DWORD bytes = 0;
  if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &bytes)) return;
  const int n = int(std::min<DWORD>(bytes / sizeof(HMODULE), 1024));
  wchar_t win[MAX_PATH] = L"", app[MAX_PATH] = L"";
  const UINT wl = GetWindowsDirectoryW(win, MAX_PATH);
  // K32GetModuleFileNameExW reads the module list without the loader lock, which a thread
  // stuck in DLL unloading may hold.
  K32GetModuleFileNameExW(GetCurrentProcess(), nullptr, app, MAX_PATH);
  size_t al = wcslen(app);
  while (al > 0 && app[al - 1] != L'\\') --al;  // the program folder, with its backslash
  auto name = [](HMODULE m, wchar_t* buf) {
    return K32GetModuleFileNameExW(GetCurrentProcess(), m, buf, MAX_PATH) > 0;
  };
  auto own = [&](const wchar_t* p) {  // Windows or program folder
    return (wl && _wcsnicmp(p, win, wl) == 0) || (al && _wcsnicmp(p, app, al) == 0);
  };
  MODULEINFO info[1024];
  for (int i = 0; i < n; ++i)
    if (!K32GetModuleInformation(GetCurrentProcess(), mods[i], &info[i], sizeof info[i])) info[i] = {};
  // While the main thread is suspended it may hold the heap or loader lock: only read memory
  // into fixed arrays here, and print after ResumeThread.
  int order[12], count = 0;
  if (g_mainThread && SuspendThread(g_mainThread) != DWORD(-1)) {
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_CONTROL;
    if (GetThreadContext(g_mainThread, &ctx)) {
      // Values on the stack that fall in a DLL's image: mostly return addresses.
      const uint64_t* sp = reinterpret_cast<const uint64_t*>(ctx.Rsp);
      MEMORY_BASIC_INFORMATION mb{};
      size_t words = 0;
      if (VirtualQuery(sp, &mb, sizeof mb))
        words = std::min<size_t>((reinterpret_cast<const char*>(mb.BaseAddress) + mb.RegionSize -
                                  reinterpret_cast<const char*>(sp)) / 8, 16384);
      auto add = [&](uint64_t a) {
        for (int i = 0; i < n; ++i) {
          const uint64_t b = uint64_t(reinterpret_cast<uintptr_t>(info[i].lpBaseOfDll));
          if (a >= b && a < b + info[i].SizeOfImage) {
            if (std::find(order, order + count, i) == order + count) order[count++] = i;
            return;
          }
        }
      };
      add(ctx.Rip);
      for (size_t k = 0; k < words && count < 12; ++k) add(sp[k]);
    }
    ResumeThread(g_mainThread);
    std::fprintf(f, "  main thread is in:");
    wchar_t buf[MAX_PATH];
    for (int k = 0; k < count; ++k)
      if (name(mods[order[k]], buf)) {
        const wchar_t* base = wcsrchr(buf, L'\\');
        std::fprintf(f, " %ls", base ? base + 1 : buf);
      }
    std::fprintf(f, "\n");
  }
  wchar_t buf[MAX_PATH];
  for (int i = 0; i < n; ++i)
    if (name(mods[i], buf) && !own(buf)) std::fprintf(f, "  loaded from elsewhere: %ls\n", buf);
}
#endif

void startExitWatchdog() {
  static std::atomic<bool> started{false};
  if (started.exchange(true)) return;
#if defined(Q_OS_WIN)
  // A second, silent thread: if writing the log itself blocks (a lock held by the stuck
  // thread), the process still ends. Started now, while thread creation cannot block.
  std::thread([] {
    std::this_thread::sleep_for(std::chrono::seconds(15));
    TerminateProcess(GetCurrentProcess(), 0);
  }).detach();
#endif
  std::thread([] {
    std::this_thread::sleep_for(std::chrono::seconds(10));
    if (FILE* f = std::fopen(g_exitLog.c_str(), "a")) {
      std::fprintf(f, "EasyPdf Editor " EASYPDF_VERSION ": still running 10 s after the window closed, at: %s\n",
                   g_exitStage.load());
#if defined(Q_OS_WIN)
      logModules(f);
#endif
      std::fclose(f);
    }
    std::fflush(nullptr);
#if defined(Q_OS_WIN)
    TerminateProcess(GetCurrentProcess(), 0);  // skips the DLL detach code that hangs
#endif
    std::_Exit(0);
  }).detach();
}
}  // namespace
#include "engineguard.h"
#include "mainwindow.h"
#include "starttrace.h"

int main(int argc, char** argv) {
  starttrace::begin(argc, argv);  // EASYPDF_STARTUP_TRACE=1 or --startup-trace
  // Our Fusion-based style, set before QApplication so Qt does not load and
  // build its default platform style (Windows: the modern-windows style
  // plugin, which also looks up icon fonts) only to discard it.
  theme::installStyle();
#if defined(Q_OS_WIN)
  DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_mainThread,
                  THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
#endif
  auto appHolder = std::make_unique<EasyApplication>(argc, argv);  // PDFium lock for background jobs (engineguard.h)
  EasyApplication& app = *appHolder;
  starttrace::mark("QApplication constructed");
  QApplication::setApplicationName("EasyPdf Editor");
  QApplication::setOrganizationName("EasyPdf");
  QApplication::setApplicationVersion(EASYPDF_VERSION);
  // Portable: settings go to an INI file in the user's config folder, never the Windows registry.
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QGuiApplication::setDesktopFileName("easypdf-editor");
  theme::apply(app, theme::systemPrefersDark());  // Apple-style light/dark theme
  {
    const QIcon ic = easypdfAppIcon();
    QApplication::setWindowIcon(ic.isNull() ? makeIcon("app") : ic);
  }
  starttrace::mark("theme applied");

  // UI language: --lang zh_CN / en, else EASYPDF_LANG, else the system locale.
  QString lang = qEnvironmentVariable("EASYPDF_LANG");
  for (int i = 1; i + 1 < argc; ++i)
    if (QString::fromLocal8Bit(argv[i]) == "--lang") lang = QString::fromLocal8Bit(argv[i + 1]);
  QLocale locale = lang.isEmpty() ? QLocale::system() : QLocale(lang);
  QTranslator appTr, qtTr;
  if (appTr.load(locale, "easypdf", "_", ":/i18n")) app.installTranslator(&appTr);
  if (qtTr.load(locale, "qtbase", "_", QLibraryInfo::path(QLibraryInfo::TranslationsPath)) ||
      qtTr.load(locale, "qtbase", "_", QApplication::applicationDirPath() + "/translations") ||
      qtTr.load(locale, "qtbase", "_", QApplication::applicationDirPath() + "/../Resources/translations"))
    app.installTranslator(&qtTr);
  starttrace::mark("translators loaded");

  QCommandLineParser parser;
  parser.setApplicationDescription("EasyPdf Editor - a small, fast PDF editor");
  parser.addHelpOption();
  parser.addVersionOption();
  parser.addPositionalArgument("files", "PDF files to open (one tab each)", "[files...]");
  QCommandLineOption shot("screenshot", "Open the file, save a window screenshot to <png> and quit (testing aid).", "png");
  parser.addOption(shot);
  parser.addOption(QCommandLineOption("lang", "UI language, e.g. zh_CN or en.", "code"));
  parser.addOption(QCommandLineOption("startup-trace", "Print start-up times to stderr and <temp>/easypdf-startup.log."));
  parser.process(app);
  QStringList files;
  for (const QString& f : parser.positionalArguments()) files << QFileInfo(f).absoluteFilePath();
  // A PDF opened from Explorer / the file manager while a window runs: open it there as a tab.
  if (!parser.isSet(shot) && instance::forwardOrListen(files)) return 0;
  // Plugin updates / removals that waited for a restart (one folder check when there are none).
  if (!parser.isSet(shot)) easypdf::store::applyPendingPluginChanges();

  // PDFium is initialised by the first Document::open(), not here: starting
  // without a file does not touch pdfium.dll (delay-loaded on Windows).
  int rc;
  {
    MainWindow w;
    starttrace::mark("MainWindow constructed");
    starttrace::watch(app, &w, !files.isEmpty());
    w.show();
    starttrace::mark("window shown");
    // After the first paint, so the window shows before the document loads.
    QTimer::singleShot(0, &w, [&w, files, ask = !parser.isSet(shot)] {
      if (ask) w.offerRecovery();
      if (files.isEmpty()) return;
      w.openFiles(files);
      starttrace::fileOpened();
    });
    instance::setReceiver([&w](const QStringList& more) {
      if (w.isMinimized()) w.showNormal();
      w.raise();
      w.activateWindow();
      w.openFiles(more);
    });
    if (parser.isSet(shot)) {
      const QString out = parser.value(shot);
      QTimer::singleShot(1500, &w, [&w, out] {
        w.grab().save(out);
        QApplication::exit(0);
      });
    }
    g_exitLog = QDir::toNativeSeparators(QDir::temp().filePath("easypdf-exit.log")).toLocal8Bit().toStdString();
    QObject::connect(&app, &QGuiApplication::lastWindowClosed, [] {
      g_exitStage = "event loop after the window closed";
      startExitWatchdog();
    });
    rc = app.exec();
    startExitWatchdog();  // also when the loop ended another way
    instance::stopListening();  // a new launch opens its files itself from now on
    g_exitStage = "closing the documents";
  }
  g_exitStage = "PDFium shutdown";
  easypdf::shutdownLibrary();
  starttrace::finish();
#if defined(Q_OS_WIN)
  // 0.7.6: documents, settings, plugin changes and logs are written and closed by now. What
  // is left (Qt's teardown, static destructors, the detach code of every DLL, among them
  // shell extensions and printer drivers that the file and print dialogs load) changes
  // nothing on disk, and is where Lee's PC hung for 10 s: the process ends here. What was
  // copied stays on the clipboard (Qt would hand it over in its teardown).
  g_exitStage = "handing the clipboard over";
  using FlushFn = HRESULT(WINAPI*)();
  if (HMODULE ole = GetModuleHandleW(L"ole32.dll"))
    if (auto flush = reinterpret_cast<FlushFn>(reinterpret_cast<void*>(GetProcAddress(ole, "OleFlushClipboard"))))
      flush();
  std::fflush(nullptr);
  TerminateProcess(GetCurrentProcess(), UINT(rc));
#endif
  g_exitStage = "Qt shutdown";
  appHolder.reset();
  g_exitStage = "static destructors and DLL unloading";
  return rc;
}
