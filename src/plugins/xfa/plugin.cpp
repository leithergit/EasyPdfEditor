// The "xfa" plugin: a few KB that start easypdf-xfa-helper, which sits in the same folder with an
// XFA-enabled PDFium (V8 build). The app never maps the 30-45 MB V8 PDFium itself: the helper
// loads it, lays the form out, writes page images and exits, so its memory goes with it.

#include "../../plugin/easypdf_plugin.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

void setErr(char* err, int len, const std::string& s) {
  if (err && len > 0) {
    std::strncpy(err, s.c_str(), size_t(len) - 1);
    err[len - 1] = '\0';
  }
}

std::string helperPath(const EpHost* host) {
  std::string dir = host && host->pluginDir ? host->pluginDir : ".";
#ifdef _WIN32
  return dir + "\\easypdf-xfa-helper.exe";
#else
  return dir + "/easypdf-xfa-helper";
#endif
}

int timeoutSeconds() {
  const char* e = std::getenv("EASYPDF_XFA_TIMEOUT");
  const int t = e ? std::atoi(e) : 0;
  return t > 0 ? t : 300;
}

// Reacts to one line of the helper's output; returns false when the user cancelled.
struct Session {
  const EpHost* host;
  int pages = -1;
  std::string error, buf;
  bool line(const std::string& l) {
    if (l.compare(0, 6, "pages ") == 0) pages = std::atoi(l.c_str() + 6);
    else if (l.compare(0, 5, "page ") == 0 && host && host->progress)
      return host->progress(host->ctx, std::atoi(l.c_str() + 5), pages) != 0;
    else if (l.compare(0, 7, "error: ") == 0) error = l.substr(7);
    else if (l.compare(0, 6, "note: ") == 0 && host && host->log) host->log(host->ctx, l.c_str() + 6);
    return true;
  }
  bool feed(const char* d, size_t n) {
    buf.append(d, n);
    size_t p;
    bool go = true;
    while ((p = buf.find('\n')) != std::string::npos) {
      std::string l = buf.substr(0, p);
      if (!l.empty() && l.back() == '\r') l.pop_back();
      buf.erase(0, p + 1);
      go = line(l) && go;
    }
    return go;
  }
};

// Runs the helper with the password on its stdin. 0 ok, 1 failed, 3 cancelled, 2 timed out.
int run(const std::vector<std::string>& argv, const std::string& password, Session& s) {
  const auto t0 = std::chrono::steady_clock::now();
  const int timeout = timeoutSeconds();
  auto elapsed = [&] {
    return int(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0).count());
  };
  const std::string input = password + "\n";
#ifdef _WIN32
  auto W = [](const std::string& a) {
    int n = MultiByteToWideChar(CP_UTF8, 0, a.c_str(), int(a.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, a.c_str(), int(a.size()), &w[0], n);
    return w;
  };
  std::wstring cmd;
  for (const std::string& a : argv) {
    std::wstring w = W(a), q = L"\"";
    for (size_t i = 0; i < w.size(); ++i) {  // CommandLineToArgvW quoting rules
      size_t bs = 0;
      while (i < w.size() && w[i] == L'\\') ++bs, ++i;
      if (i == w.size()) {
        q.append(bs * 2, L'\\');
        break;
      }
      q.append(w[i] == L'"' ? bs * 2 + 1 : bs, L'\\');
      q += w[i];
    }
    cmd += (cmd.empty() ? L"" : L" ") + q + L"\"";
  }
  SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
  HANDLE inR = nullptr, inW = nullptr, outR = nullptr, outW = nullptr;
  if (!CreatePipe(&inR, &inW, &sa, 0) || !CreatePipe(&outR, &outW, &sa, 0)) {
    s.error = "cannot start the XFA helper";
    return 1;
  }
  SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
  lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (job) SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof si;
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdInput = inR;
  si.StartupInfo.hStdOutput = outW;
  si.StartupInfo.hStdError = outW;
  // The helper inherits its two pipe ends and nothing else the app holds open (files, other
  // pipes): PROC_THREAD_ATTRIBUTE_HANDLE_LIST.
  HANDLE inherit[2] = {inR, outW};
  SIZE_T attrSize = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
  std::vector<char> attrBuf(attrSize);
  auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
  const bool inited = attrSize && InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize);
  const bool listed = inited && UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                                                         sizeof inherit, nullptr, nullptr);
  si.lpAttributeList = listed ? attrs : nullptr;
  PROCESS_INFORMATION pi{};
  const BOOL started =
      listed && CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE,
                               CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                               &si.StartupInfo, &pi);
  const DWORD startError = GetLastError();
  if (inited) DeleteProcThreadAttributeList(attrs);
  CloseHandle(inR);
  CloseHandle(outW);
  if (!started) {
    CloseHandle(inW);
    CloseHandle(outR);
    if (job) CloseHandle(job);
    s.error = "cannot start " + argv[0] + " (error " + std::to_string(startError) + ")";
    return 1;
  }
  if (job) AssignProcessToJobObject(job, pi.hProcess);
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  DWORD wrote = 0;
  WriteFile(inW, input.data(), DWORD(input.size()), &wrote, nullptr);
  CloseHandle(inW);
  int rc = 1;
  char buf[4096];
  for (;;) {
    DWORD avail = 0, got = 0;
    bool go = true;
    while (PeekNamedPipe(outR, nullptr, 0, nullptr, &avail, nullptr) && avail > 0 &&
           ReadFile(outR, buf, avail < sizeof buf ? avail : sizeof buf, &got, nullptr) && got > 0)
      go = s.feed(buf, got) && go;
    if (WaitForSingleObject(pi.hProcess, go ? 100 : 0) == WAIT_OBJECT_0) {
      while (PeekNamedPipe(outR, nullptr, 0, nullptr, &avail, nullptr) && avail > 0 &&
             ReadFile(outR, buf, avail < sizeof buf ? avail : sizeof buf, &got, nullptr) && got > 0)
        s.feed(buf, got);
      DWORD code = 1;
      GetExitCodeProcess(pi.hProcess, &code);
      rc = code == 0 ? 0 : 1;
      if (rc && s.error.empty()) s.error = "the XFA helper stopped (code " + std::to_string(code) + ")";
      break;
    }
    if (!go || elapsed() >= timeout) {
      if (job) TerminateJobObject(job, 1);
      TerminateProcess(pi.hProcess, 1);
      WaitForSingleObject(pi.hProcess, 5000);
      rc = go ? 2 : 3;
      break;
    }
  }
  CloseHandle(outR);
  CloseHandle(pi.hProcess);
  if (job) CloseHandle(job);
  return rc;
#else
  int in[2], out[2];
  if (pipe(in) != 0) return s.error = "cannot start the XFA helper", 1;
  if (pipe(out) != 0) {
    close(in[0]), close(in[1]);
    return s.error = "cannot start the XFA helper", 1;
  }
  for (int fd : {in[1], out[0]}) fcntl(fd, F_SETFD, FD_CLOEXEC);
  std::vector<char*> args;
  for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);
  const pid_t pid = fork();
  if (pid == 0) {
    dup2(in[0], 0), dup2(out[1], 1), dup2(out[1], 2);
    close(in[0]), close(out[1]);
    execv(args[0], args.data());
    _exit(127);
  }
  close(in[0]);
  close(out[1]);
  if (pid < 0) {
    close(in[1]), close(out[0]);
    return s.error = "cannot start the XFA helper", 1;
  }
  void (*old)(int) = signal(SIGPIPE, SIG_IGN);
  if (write(in[1], input.data(), input.size()) < 0) { /* the helper died early: its exit code says why */ }
  close(in[1]);
  signal(SIGPIPE, old);
  int rc = -1;
  bool go = true, eof = false;
  char buf[4096];
  for (;;) {
    if (!eof) {
      pollfd p{out[0], POLLIN, 0};
      if (poll(&p, 1, 200) > 0) {
        const ssize_t n = read(out[0], buf, sizeof buf);
        if (n > 0) go = s.feed(buf, size_t(n)) && go;
        else eof = true;
      }
    } else {
      usleep(20000);
    }
    int st = 0;
    if (waitpid(pid, &st, WNOHANG) == pid) {
      for (ssize_t n; !eof && (n = read(out[0], buf, sizeof buf)) > 0;) s.feed(buf, size_t(n));
      rc = WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : 1;
      if (rc && s.error.empty())
        s.error = WIFEXITED(st) && WEXITSTATUS(st) == 127 ? "cannot start " + argv[0] : std::string("the XFA helper stopped");
      break;
    }
    if (!go || elapsed() >= timeout) {
      kill(pid, SIGKILL);
      waitpid(pid, &st, 0);
      rc = go ? 2 : 3;
      break;
    }
  }
  close(out[0]);
  return rc;
#endif
}

int finish(int rc, const Session& s, char* err, int errLen) {
  if (rc == 0) return 0;
  setErr(err, errLen,
         rc == 3 ? "cancelled" : rc == 2 ? "the XFA helper timed out" : s.error.empty() ? "XFA layout failed" : s.error);
  return 1;
}

const EpHost* g_host = nullptr;  // the host given at load time (pluginDir)

int flatten(const char* inPath, const char* password, const char* outPath, int dpi, const EpHost* host, char* err,
            int errLen) {
  Session s{host};
  const EpHost* h = host && host->pluginDir ? host : g_host;
  const int rc = run({helperPath(h), "flatten", inPath, outPath, std::to_string(dpi)}, password ? password : "", s);
  return finish(rc, s, err, errLen);
}

int pageCount(const char* inPath, const char* password, char* err, int errLen) {
  Session s{nullptr};
  const int rc = run({helperPath(g_host), "count", inPath}, password ? password : "", s);
  if (finish(rc, s, err, errLen) != 0) return -1;
  return s.pages;
}

const EpXfaApi kApi = {flatten, pageCount};
const EpPlugin kPlugin = {EP_ABI_VERSION, EP_KIND_XFA, "xfa", "XFA forms", "1.0",
                          "PDFium (V8/XFA build) Apache-2.0/BSD-3; V8 BSD-3; stb_image_write public domain", &kApi};

}  // namespace

extern "C" EP_EXPORT const EpPlugin* easypdf_plugin_entry(const EpHost* host) {
  static std::string dir;
  static EpHost copy{};
  if (host) {
    copy = *host;
    dir = host->pluginDir ? host->pluginDir : "";
    copy.pluginDir = dir.c_str();
    copy.log = nullptr, copy.progress = nullptr, copy.ctx = nullptr;  // only pluginDir is kept
    g_host = &copy;
  }
  return &kPlugin;
}
