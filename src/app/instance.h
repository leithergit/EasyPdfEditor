#pragma once

#include <QStringList>
#include <functional>

// Opening a PDF from Explorer or a file manager while EasyPdf Editor runs: the new launch hands
// its files to the running window (they open as tabs there) and quits. Plain OS IPC, no extra Qt
// module: Windows uses a message-only window and WM_COPYDATA, Linux an abstract unix socket
// (same user only: both ends check the other's uid with SO_PEERCRED, so a socket another user
// bound first under our name gets nothing). Only absolute paths of existing files are taken; anything else is ignored
// and nothing is ever run. macOS hands files to the running app as QFileOpenEvent: the first
// call installs a filter that passes them to the receiver the same way. Elsewhere: a no-op.
namespace instance {

// Call once, after QApplication exists. With `files` (absolute paths): true when a running
// instance took them, so this process should quit. Otherwise this process listens for later
// launches (unless another instance already does) and the result is false. A few system
// calls: nothing measurable at start-up. `key` names the channel (tests use their own).
bool forwardOrListen(const QStringList& files, const QString& key = QStringLiteral("EasyPdfEditor"));

// Stops taking files from later launches (the event loop has ended): from now on a new launch
// opens its files itself, even if this process still takes a while to exit.
void stopListening();

// Receives the files handed over by later launches (queued, on the GUI thread). Files that
// arrived before this call are delivered now.
void setReceiver(std::function<void(const QStringList&)> open);

}  // namespace instance
