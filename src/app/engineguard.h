// EasyPdf Editor - the GUI side of the PDFium lock (easypdf::engineMutex). While a worker
// thread reads a document (engineJobs() > 0), every event the GUI handles runs under the lock,
// so painting, timers and clicks never call PDFium at the same time as the worker.
#pragma once

#include <QApplication>

#include "easypdf/document.h"

class EasyApplication : public QApplication {
 public:
  using QApplication::QApplication;
  bool notify(QObject* o, QEvent* e) override {
    if (easypdf::engineJobs().load(std::memory_order_acquire) == 0) return QApplication::notify(o, e);
    std::lock_guard<std::recursive_mutex> lock(easypdf::engineMutex());
    return QApplication::notify(o, e);
  }
};
