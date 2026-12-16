#pragma once
// Opt-in start-up trace (EASYPDF_STARTUP_TRACE=1 or --startup-trace).
//
// Prints the time elapsed since the process was created (on Windows the
// kernel's creation time, so DLL loading before main() counts) at a few
// milestones, to stderr and appended to <temp>/easypdf-startup.log.
// When off, mark() is one test of a global flag.

class QApplication;
class QWidget;

namespace starttrace {

// Call first thing in main(); returns whether tracing is on.
bool begin(int argc, char** argv);
bool enabled();
void mark(const char* what);
// Watches paint events (only while tracing): records "first paint" of
// `window` and, after fileOpened(), "first page rendered" (first paint of a
// PageView viewport). Writes the log file at the last milestone: the first
// page, or the first paint when no file is to be opened.
void watch(QApplication& app, QWidget* window, bool fileExpected);
void fileOpened();
void finish();  // writes the log file if not written yet

}  // namespace starttrace
