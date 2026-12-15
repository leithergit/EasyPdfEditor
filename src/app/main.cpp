#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

#include "easypdf/document.h"
#include "icons.h"
#include "mainwindow.h"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QApplication::setApplicationName("EasyPdf Editor");
  QApplication::setOrganizationName("EasyPdf");
  QApplication::setApplicationVersion(EASYPDF_VERSION);
  QApplication::setWindowIcon(makeIcon("app"));

  QCommandLineParser parser;
  parser.setApplicationDescription("EasyPdf Editor - a small, fast PDF editor");
  parser.addHelpOption();
  parser.addVersionOption();
  parser.addPositionalArgument("file", "PDF file to open");
  QCommandLineOption shot("screenshot", "Open the file, save a window screenshot to <png> and quit (testing aid).", "png");
  parser.addOption(shot);
  parser.process(app);

  easypdf::initLibrary();
  int rc;
  {
    MainWindow w;
    w.show();
    const QStringList files = parser.positionalArguments();
    if (!files.isEmpty()) w.openFile(files.first());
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
