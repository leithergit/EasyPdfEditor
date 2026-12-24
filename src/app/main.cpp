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

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#if defined(Q_OS_WIN)
#include <windows.h>
#endif

namespace {
// Once the window is closed the process must end, whatever a system component loaded into
// it (a printer driver, a shell extension from the file dialog) does at exit. A watchdog
// ends it 10 s after the close and notes in <temp>/easypdf-exit.log where it was stuck.
std::atomic<const char*> g_exitStage{"running"};
std::string g_exitLog;

void startExitWatchdog() {
  static std::atomic<bool> started{false};
  if (started.exchange(true)) return;
  std::thread([] {
    std::this_thread::sleep_for(std::chrono::seconds(10));
    if (FILE* f = std::fopen(g_exitLog.c_str(), "a")) {
      std::fprintf(f, "EasyPdf Editor " EASYPDF_VERSION ": still running 10 s after the window closed, at: %s\n",
                   g_exitStage.load());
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
  EasyApplication app(argc, argv);  // PDFium lock for background jobs (engineguard.h)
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
    if (!files.isEmpty())  // after the first paint, so the window shows before the document loads
      QTimer::singleShot(0, &w, [&w, files] {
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
  g_exitStage = "static destructors and DLL unloading";
  return rc;
}
