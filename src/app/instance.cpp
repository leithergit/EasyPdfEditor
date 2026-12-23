#include "instance.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <utility>

#if defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <QFileOpenEvent>
#elif defined(Q_OS_LINUX)
#include <QSocketNotifier>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#endif

namespace instance {
namespace {

constexpr int kMaxBytes = 256 * 1024;  // far more than 64 paths need
constexpr int kMaxFiles = 64;
std::function<void(const QStringList&)> g_receiver;
QStringList g_pending;
#if defined(Q_OS_WIN)
HANDLE g_mutex = nullptr;
HWND g_window = nullptr;
#elif defined(Q_OS_LINUX)
int g_listener = -1;
QSocketNotifier* g_notifier = nullptr;
#endif

// Paths, one per line. Only absolute paths of existing regular files pass.
QStringList acceptPaths(const QString& text) {
  QStringList out;
  for (const QString& p : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
    const QFileInfo fi(p);
    if (fi.isAbsolute() && fi.isFile()) out << fi.absoluteFilePath();
    if (out.size() == kMaxFiles) break;
  }
  return out;
}

void deliver(const QStringList& files) {
  if (files.isEmpty()) return;
  // Queued: the sender waits for our answer, and opening a file can show a dialog.
  QMetaObject::invokeMethod(qApp, [files] {
    if (g_receiver) g_receiver(files);
    else g_pending += files;
  }, Qt::QueuedConnection);
}

#if defined(Q_OS_WIN)
constexpr ULONG_PTR kMagic = 0x45504446;  // "EPDF"

LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
  if (msg != WM_COPYDATA) return DefWindowProcW(h, msg, w, l);
  const auto* cd = reinterpret_cast<const COPYDATASTRUCT*>(l);
  if (!cd || cd->dwData != kMagic || !cd->lpData || cd->cbData == 0 || cd->cbData > DWORD(kMaxBytes) ||
      cd->cbData % sizeof(wchar_t))
    return FALSE;
  deliver(acceptPaths(QString::fromWCharArray(static_cast<const wchar_t*>(cd->lpData),
                                              int(cd->cbData / sizeof(wchar_t)))));
  return TRUE;
}
#elif defined(Q_OS_MACOS)
// macOS starts the app once and hands it files (Finder, Dock, "open") as QFileOpenEvent.
struct FileOpenFilter : QObject {
  using QObject::QObject;
  bool eventFilter(QObject* o, QEvent* e) override {
    if (e->type() != QEvent::FileOpen) return QObject::eventFilter(o, e);
    deliver(acceptPaths(static_cast<QFileOpenEvent*>(e)->file()));
    return true;
  }
};
#elif defined(Q_OS_LINUX)
socklen_t address(const QString& key, sockaddr_un* a) {
  // Abstract namespace (leading NUL): no file, gone with the process.
  const QByteArray name = (key + QLatin1String(".Instance.") + QString::number(getuid())).toUtf8();
  *a = {};
  a->sun_family = AF_UNIX;
  const size_t n = std::min(size_t(name.size()), sizeof(a->sun_path) - 1);
  memcpy(a->sun_path + 1, name.constData(), n);
  return socklen_t(offsetof(sockaddr_un, sun_path) + 1 + n);
}

void acceptOne(int listener) {
  const int c = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
  if (c < 0) return;
  ucred cr{};
  socklen_t cl = sizeof cr;
  QByteArray data;
  if (getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cr, &cl) == 0 && cr.uid == getuid()) {
    char buf[4096];
    for (;;) {  // the sender writes everything, then shuts its side down
      pollfd p{c, POLLIN, 0};
      if (poll(&p, 1, 500) <= 0) break;
      const ssize_t n = read(c, buf, sizeof buf);
      if (n <= 0) break;
      data.append(buf, int(n));
      if (data.size() > kMaxBytes) {
        data.clear();
        break;
      }
    }
    deliver(acceptPaths(QString::fromUtf8(data)));
    (void)!write(c, "1", 1);
  }
  close(c);
}

bool listenOn(const sockaddr_un& a, socklen_t len) {
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0) return false;
  if (bind(fd, reinterpret_cast<const sockaddr*>(&a), len) != 0 || listen(fd, 8) != 0) {
    close(fd);
    return false;
  }
  auto* n = new QSocketNotifier(qintptr(fd), QSocketNotifier::Read, qApp);
  QObject::connect(n, &QSocketNotifier::activated, qApp, [fd] { acceptOne(fd); });
  g_listener = fd;
  g_notifier = n;
  return true;
}

// 1 = taken, 0 = an instance listens but did not answer, -1 = nobody listens,
// -2 = another user holds the name.
int sendTo(const sockaddr_un& a, socklen_t len, const QByteArray& data) {
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return 0;
  if (connect(fd, reinterpret_cast<const sockaddr*>(&a), len) != 0) {
    close(fd);
    return -1;
  }
  // Any local user may bind an abstract name, so check who listens before sending a path.
  ucred cr{};
  socklen_t cl = sizeof cr;
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cr, &cl) != 0 || cr.uid != getuid()) {
    close(fd);
    return -2;
  }
  bool ok = true;
  for (qsizetype off = 0; ok && off < data.size();) {
    const ssize_t n = send(fd, data.constData() + off, size_t(data.size() - off), MSG_NOSIGNAL);
    ok = n > 0;
    off += ok ? n : 0;
  }
  char ack = 0;
  if (ok) {
    shutdown(fd, SHUT_WR);
    pollfd p{fd, POLLIN, 0};  // a starting instance answers once its event loop runs
    ok = poll(&p, 1, 15000) > 0 && read(fd, &ack, 1) == 1 && ack == '1';
  }
  close(fd);
  return ok ? 1 : 0;
}
#endif

}  // namespace

bool forwardOrListen(const QStringList& files, const QString& key) {
#if defined(Q_OS_WIN)
  const std::wstring name = (key + QLatin1String(".Instance")).toStdWString();
  HANDLE mutex = CreateMutexW(nullptr, FALSE, (L"Local\\" + name).c_str());
  const bool other = mutex && GetLastError() == ERROR_ALREADY_EXISTS;
  if (other) {
    CloseHandle(mutex);  // only the listening instance keeps it
    if (files.isEmpty()) return false;
    // The other instance makes its window right after the mutex: allow for that moment.
    HWND target = nullptr;
    for (int i = 0; i < 40 && !(target = FindWindowExW(HWND_MESSAGE, nullptr, name.c_str(), nullptr)); ++i)
      Sleep(50);
    if (!target) return false;
    const std::wstring text = files.join(QLatin1Char('\n')).toStdWString();
    COPYDATASTRUCT cd{kMagic, DWORD(text.size() * sizeof(wchar_t)), const_cast<wchar_t*>(text.data())};
    DWORD pid = 0;
    GetWindowThreadProcessId(target, &pid);
    AllowSetForegroundWindow(pid);  // so it may come to the front
    DWORD_PTR res = 0;  // a starting instance answers once its event loop runs
    // ABORTIFHUNG: an instance that stopped answering (stuck while exiting) gets nothing, and
    // this launch opens the files itself at once instead of after the timeout.
    return SendMessageTimeoutW(target, WM_COPYDATA, 0, LPARAM(&cd), SMTO_NORMAL | SMTO_ABORTIFHUNG, 15000,
                               &res) &&
           res;
  }
  if (!mutex) return false;
  WNDCLASSW wc{};
  wc.lpfnWndProc = wndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = name.c_str();
  if (RegisterClassW(&wc))
    g_window = CreateWindowExW(0, name.c_str(), L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
  g_mutex = mutex;  // held until stopListening()
  return false;
#elif defined(Q_OS_LINUX)
  sockaddr_un a;
  const socklen_t len = address(key, &a);
  if (files.isEmpty()) {
    listenOn(a, len);
    return false;
  }
  const QByteArray data = files.join(QLatin1Char('\n')).toUtf8();
  for (int attempt = 0; attempt < 2; ++attempt) {
    const int r = sendTo(a, len, data);
    if (r >= 0) return r == 1;
    if (r == -2) return false;  // not ours: this launch opens its files itself
    if (attempt == 0 && listenOn(a, len)) return false;  // nobody listens: we are the first
    usleep(100000);  // another instance is just starting to listen
  }
  return false;
#elif defined(Q_OS_MACOS)
  Q_UNUSED(files);
  Q_UNUSED(key);
  static bool installed = false;  // untested: no Mac to run it on
  if (!installed) qApp->installEventFilter(new FileOpenFilter(qApp));
  installed = true;
  return false;
#else
  Q_UNUSED(files);
  Q_UNUSED(key);
  return false;
#endif
}

void stopListening() {
#if defined(Q_OS_WIN)
  if (g_window) DestroyWindow(g_window);
  if (g_mutex) CloseHandle(g_mutex);
  g_window = nullptr;
  g_mutex = nullptr;
#elif defined(Q_OS_LINUX)
  delete g_notifier;
  if (g_listener >= 0) close(g_listener);
  g_notifier = nullptr;
  g_listener = -1;
#endif
  g_receiver = nullptr;
}

void setReceiver(std::function<void(const QStringList&)> open) {
  g_receiver = std::move(open);
  if (g_receiver && !g_pending.isEmpty()) g_receiver(std::exchange(g_pending, {}));
}

}  // namespace instance
