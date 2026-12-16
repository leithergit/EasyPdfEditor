#include <QApplication>
#include <QCommandLineParser>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>
#include <QTimer>

#include "easypdf/document.h"
#include "appicon.h"
#include "icons.h"
#include "theme.h"
#include "mainwindow.h"
#include "starttrace.h"

int main(int argc, char** argv) {
  starttrace::begin(argc, argv);  // EASYPDF_STARTUP_TRACE=1 or --startup-trace
  // Our Fusion-based style, set before QApplication so Qt does not load and
  // build its default platform style (Windows: the modern-windows style
  // plugin, which also looks up icon fonts) only to discard it.
  theme::installStyle();
  QApplication app(argc, argv);
  starttrace::mark("QApplication constructed");
  QApplication::setApplicationName("EasyPdf Editor");
  QApplication::setOrganizationName("EasyPdf");
  QApplication::setApplicationVersion(EASYPDF_VERSION);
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
      qtTr.load(locale, "qtbase", "_", QApplication::applicationDirPath() + "/translations"))
    app.installTranslator(&qtTr);
  starttrace::mark("translators loaded");

  QCommandLineParser parser;
  parser.setApplicationDescription("EasyPdf Editor - a small, fast PDF editor");
  parser.addHelpOption();
  parser.addVersionOption();
  parser.addPositionalArgument("file", "PDF file to open");
  QCommandLineOption shot("screenshot", "Open the file, save a window screenshot to <png> and quit (testing aid).", "png");
  parser.addOption(shot);
  parser.addOption(QCommandLineOption("lang", "UI language, e.g. zh_CN or en.", "code"));
  parser.addOption(QCommandLineOption("startup-trace", "Print start-up times to stderr and <temp>/easypdf-startup.log."));
  parser.process(app);

  // PDFium is initialised by the first Document::open(), not here: starting
  // without a file does not touch pdfium.dll (delay-loaded on Windows).
  int rc;
  {
    MainWindow w;
    starttrace::mark("MainWindow constructed");
    const QStringList files = parser.positionalArguments();
    starttrace::watch(app, &w, !files.isEmpty());
    w.show();
    starttrace::mark("window shown");
    if (!files.isEmpty()) {
      w.openFile(files.first());
      starttrace::fileOpened();
    }
    if (parser.isSet(shot)) {
      const QString out = parser.value(shot);
      QTimer::singleShot(1500, &w, [&w, out] {
        w.grab().save(out);
        QApplication::exit(0);
      });
    }
    rc = app.exec();
  }
  easypdf::shutdownLibrary();
  starttrace::finish();
  return rc;
}
