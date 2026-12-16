#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>
#include <QTimer>

#include "easypdf/document.h"
#include "appicon.h"
#include "icons.h"
#include "theme.h"
#include "instance.h"
#include "mainwindow.h"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QApplication::setApplicationName("EasyPdf Editor");
  QApplication::setOrganizationName("EasyPdf");
  QApplication::setApplicationVersion(EASYPDF_VERSION);
  QGuiApplication::setDesktopFileName("easypdf-editor");
  theme::apply(app, theme::systemPrefersDark());  // Apple-style light/dark theme
  {
    const QIcon ic = easypdfAppIcon();
    QApplication::setWindowIcon(ic.isNull() ? makeIcon("app") : ic);
  }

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

  QCommandLineParser parser;
  parser.setApplicationDescription("EasyPdf Editor - a small, fast PDF editor");
  parser.addHelpOption();
  parser.addVersionOption();
  parser.addPositionalArgument("files", "PDF files to open (one tab each)", "[files...]");
  QCommandLineOption shot("screenshot", "Open the file, save a window screenshot to <png> and quit (testing aid).", "png");
  parser.addOption(shot);
  parser.addOption(QCommandLineOption("lang", "UI language, e.g. zh_CN or en.", "code"));
  parser.process(app);
  QStringList files;
  for (const QString& f : parser.positionalArguments()) files << QFileInfo(f).absoluteFilePath();
  // A PDF opened from Explorer / the file manager while a window runs: open it there as a tab.
  if (!parser.isSet(shot) && instance::forwardOrListen(files)) return 0;

  easypdf::initLibrary();
  int rc;
  {
    MainWindow w;
    w.show();
    w.openFiles(files);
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
    rc = app.exec();
  }
  easypdf::shutdownLibrary();
  return rc;
}
