// Office/WPS -> PDF with programs that are already on the machine. Nothing is installed and
// nothing is written to the registry (only read):
//   Windows: Microsoft Word / Excel / PowerPoint and WPS Office (KWps / KET / KWPP) through
//            COM automation (IDispatch, ExportAsFixedFormat / SaveAs PDF);
//   every platform: LibreOffice (installed, or a portable copy the user points to) run as
//            soffice --headless --convert-to pdf with a private profile in a per-user folder.
// Each job runs with a timeout; the user can cancel through EpHost::progress.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "office.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <tlhelp32.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace office {
namespace {

enum Family { Writer, Sheet, Slides, NoFamily };

Family familyOf(const std::string& ext) {
  static const char* w[] = {"doc", "docx", "docm", "dot", "dotx", "dotm", "rtf", "odt", "ott", "wps", "wpt", "txt", "fodt"};
  static const char* s[] = {"xls", "xlsx", "xlsm", "xlsb", "xlt", "xltx", "ods", "ots", "csv", "et", "ett", "fods"};
  static const char* p[] = {"ppt", "pptx", "pptm", "pps", "ppsx", "pot", "potx", "odp", "otp", "dps", "dpt", "fodp"};
  for (const char* e : w)
    if (ext == e) return Writer;
  for (const char* e : s)
    if (ext == e) return Sheet;
  for (const char* e : p)
    if (ext == e) return Slides;
  return NoFamily;
}

int timeoutSeconds(const EpHost* host) {
  int t = std::atoi(configValue(host, "office_timeout").c_str());
  return t > 0 ? t : 180;
}

std::string lowerStr(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

const EpHost* g_lastHost = nullptr;  // the loader's host block (lives as long as the plugin), for formats()

// ------------------------------------------------------------------ LibreOffice location
bool isDir(const std::string& p);

#ifdef _WIN32
std::wstring W(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}
std::string U(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}
bool isDir(const std::string& p) {
  DWORD a = GetFileAttributesW(W(p).c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
// Default value of a registry key (read only).
std::string regString(HKEY root, const wchar_t* key, REGSAM view) {
  HKEY h;
  if (RegOpenKeyExW(root, key, 0, KEY_READ | view, &h) != ERROR_SUCCESS) return {};
  wchar_t buf[1024];
  DWORD type = 0, size = sizeof buf - sizeof(wchar_t);
  std::string out;
  if (RegQueryValueExW(h, nullptr, nullptr, &type, reinterpret_cast<BYTE*>(buf), &size) == ERROR_SUCCESS &&
      (type == REG_SZ || type == REG_EXPAND_SZ)) {
    buf[size / sizeof(wchar_t)] = 0;
    out = U(buf);
  }
  RegCloseKey(h);
  return out;
}
#else
bool isDir(const std::string& p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
#endif

// A configured path may be soffice itself, an AppImage, or a LibreOffice folder (installed
// layout, or LibreOfficePortable).
std::string sofficeIn(const std::string& p) {
  if (p.empty()) return {};
  if (fileExists(p)) return p;
  if (!isDir(p)) return {};
#ifdef _WIN32
  const char* subs[] = {"/soffice.exe", "/program/soffice.exe", "/App/libreoffice/program/soffice.exe",
                        "/LibreOfficePortable/App/libreoffice/program/soffice.exe"};
#else
  const char* subs[] = {"/soffice", "/program/soffice", "/Contents/MacOS/soffice", "/opt/libreoffice/program/soffice"};
#endif
  for (const char* s : subs)
    if (fileExists(p + s)) return p + s;
  return {};
}

std::string findSoffice(const EpHost* host) {
  std::string configured = sofficeIn(configValue(host, "soffice"));
  if (!configured.empty()) return configured;
#ifdef _WIN32
  for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER})
    for (REGSAM view : {KEY_WOW64_64KEY, KEY_WOW64_32KEY}) {
      std::string p = regString(root, L"SOFTWARE\\LibreOffice\\UNO\\InstallPath", view);
      if (!p.empty() && fileExists(p + "\\soffice.exe")) return p + "\\soffice.exe";
    }
  for (const char* env : {"ProgramFiles", "ProgramFiles(x86)", "ProgramW6432"}) {
    std::string base = getEnv(env);
    if (!base.empty() && fileExists(base + "\\LibreOffice\\program\\soffice.exe"))
      return base + "\\LibreOffice\\program\\soffice.exe";
  }
#else
  std::string path = getEnv("PATH");
  size_t start = 0;
  while (start <= path.size()) {
    size_t e = path.find(':', start);
    if (e == std::string::npos) e = path.size();
    std::string dir = path.substr(start, e - start);
    start = e + 1;
    for (const char* n : {"/soffice", "/libreoffice"})
      if (!dir.empty() && fileExists(dir + n)) return dir + n;
  }
  for (const char* p : {"/usr/lib/libreoffice/program/soffice", "/usr/lib64/libreoffice/program/soffice",
                        "/opt/libreoffice/program/soffice", "/snap/bin/libreoffice",
                        "/Applications/LibreOffice.app/Contents/MacOS/soffice"})
    if (fileExists(p)) return p;
  if (DIR* d = opendir("/opt")) {  // /opt/libreoffice7.6/program/soffice
    std::string found;
    while (dirent* e = readdir(d))
      if (std::strncmp(e->d_name, "libreoffice", 11) == 0 && fileExists(std::string("/opt/") + e->d_name + "/program/soffice"))
        found = std::string("/opt/") + e->d_name + "/program/soffice";
    closedir(d);
    if (!found.empty()) return found;
  }
#endif
  return {};
}

// file:///... URL for -env:UserInstallation (percent-encoded UTF-8).
std::string fileUrl(std::string path) {
  for (char& c : path)
    if (c == '\\') c = '/';
  std::string out = path[0] == '/' ? "file://" : "file:///";
  static const char* hex = "0123456789ABCDEF";
  for (unsigned char c : path) {
    if (std::isalnum(c) || std::strchr("/-_.~:", c)) out += static_cast<char>(c);
    else out += '%', out += hex[c >> 4], out += hex[c & 15];
  }
  return out;
}

std::string baseStem(const std::string& path) {
  size_t s = path.find_last_of("/\\");
  std::string n = s == std::string::npos ? path : path.substr(s + 1);
  size_t d = n.rfind('.');
  return d == std::string::npos ? n : n.substr(0, d);
}

// Runs argv[0] with arguments; waits up to `timeout` s, calling progress every 0.2 s.
// Returns 0 when it exited with code 0, 1 on failure, 2 on timeout, 3 when cancelled.
int runProcess(const std::vector<std::string>& argv, int timeout, const EpHost* host, std::string* why) {
  const auto t0 = std::chrono::steady_clock::now();
#ifdef _WIN32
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
      if (w[i] == L'"') q.append(bs * 2 + 1, L'\\');
      else q.append(bs, L'\\');
      q += w[i];
    }
    cmd += (cmd.empty() ? L"" : L" ") + q + L"\"";
  }
  // A job object makes sure soffice.bin, started by soffice.exe, dies with it on timeout.
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
  lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (job) SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
  STARTUPINFOW si{};
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                      nullptr, &si, &pi)) {
    if (job) CloseHandle(job);
    *why = "cannot start " + argv[0] + " (error " + std::to_string(GetLastError()) + ")";
    return 1;
  }
  if (job) AssignProcessToJobObject(job, pi.hProcess);
  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  int rc = 1;
  for (;;) {
    if (WaitForSingleObject(pi.hProcess, 200) == WAIT_OBJECT_0) {
      DWORD code = 1;
      GetExitCodeProcess(pi.hProcess, &code);
      rc = code == 0 ? 0 : 1;
      if (rc) *why = argv[0] + " exited with code " + std::to_string(code);
      break;
    }
    const int s = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0).count());
    const bool cancel = !progress(host, s, timeout);
    if (cancel || s >= timeout) {
      if (job) TerminateJobObject(job, 1);
      TerminateProcess(pi.hProcess, 1);
      rc = cancel ? 3 : 2;
      break;
    }
  }
  CloseHandle(pi.hProcess);
  if (job) CloseHandle(job);  // kills anything left in the job
  return rc;
#else
  std::vector<char*> args;
  for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
  args.push_back(nullptr);
  pid_t pid = fork();
  if (pid < 0) {
    *why = "cannot start " + argv[0];
    return 1;
  }
  if (pid == 0) {
    setpgid(0, 0);  // own process group: a timeout kills soffice.bin too
    int nul = open("/dev/null", O_RDWR);
    if (nul >= 0) dup2(nul, 0), dup2(nul, 1), dup2(nul, 2);
    execv(args[0], args.data());
    _exit(127);
  }
  for (;;) {
    int st = 0;
    pid_t r = waitpid(pid, &st, WNOHANG);
    if (r == pid) {
      if (WIFEXITED(st) && WEXITSTATUS(st) == 0) return 0;
      *why = argv[0] + (WIFEXITED(st) ? " exited with code " + std::to_string(WEXITSTATUS(st)) : " crashed");
      return 1;
    }
    const int s = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0).count());
    const bool cancel = !progress(host, s, timeout);
    if (cancel || s >= timeout) {
      kill(-pid, SIGKILL);
      kill(pid, SIGKILL);
      waitpid(pid, &st, 0);
      return cancel ? 3 : 2;
    }
    usleep(200000);
  }
#endif
}

// LibreOffice runs macros and reads its settings from the profile, so it and the output folder
// live in a folder only this user can reach: <cache>/easypdf-office (XDG_CACHE_HOME or ~/.cache;
// <temp>/easypdf-office-<uid> without a home) on Linux/macOS, the per-user temp folder on Windows.
// An existing folder must be a real folder (not a link) of this user with no access for others.
bool privateDir(const std::string& path, std::string* why) {
#ifdef _WIN32
  if (!CreateDirectoryW(W(path).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
    *why = "cannot create the folder " + path + " (error " + std::to_string(GetLastError()) + ")";
    return false;
  }
  const DWORD a = GetFileAttributesW(W(path).c_str());
  if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY) || (a & FILE_ATTRIBUTE_REPARSE_POINT)) {
#else
  if (mkdir(path.c_str(), 0700) != 0 && errno != EEXIST) {
    *why = "cannot create the folder " + path + ": " + std::strerror(errno);
    return false;
  }
  struct stat st;
  if (lstat(path.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 077)) {
#endif
    *why = path + " is not a private folder of this user (a link, another owner or open to others); remove it "
                  "and try again";
    return false;
  }
  return true;
}

std::string officeWorkDir(std::string* why) {
#ifdef _WIN32
  const std::string root = tempDir() + "\\easypdf-office";
#else
  std::string base = getEnv("XDG_CACHE_HOME");
  if (base.empty() || base[0] != '/') {
    const std::string home = getEnv("HOME");
    base = home.size() > 1 && home[0] == '/' ? home + "/.cache" : std::string();
  }
  if (!base.empty()) mkdir(base.c_str(), 0700);  // ~/.cache may not exist yet
  const std::string root = base.empty() ? tempDir() + "/easypdf-office-" + std::to_string(geteuid())
                                        : base + "/easypdf-office";
#endif
  return privateDir(root, why) ? root : std::string();
}

bool libreOfficeToPdf(const std::string& soffice, const std::string& in, const std::string& out,
                      const EpHost* host, std::string* why) {
  const std::string root = officeWorkDir(why);
  if (root.empty()) return false;
  const std::string profile = root + "/profile";  // reused: later runs start faster
  std::string outDir;  // one per job, so two conversions never share it
#ifdef _WIN32
  for (unsigned n = 0; n < 100 && outDir.empty(); ++n) {
    const std::string d = root + "\\job-" + std::to_string(GetCurrentProcessId()) + "-" +
                          std::to_string((GetTickCount() + n) & 0xFFFF);
    if (CreateDirectoryW(W(d).c_str(), nullptr)) outDir = d;
  }
  if (outDir.empty()) {
    *why = "cannot create a folder in " + root + " (error " + std::to_string(GetLastError()) + ")";
    return false;
  }
#else
  std::string tmpl = root + "/job-XXXXXX";
  if (!mkdtemp(&tmpl[0])) {
    *why = "cannot create a folder in " + root + ": " + std::strerror(errno);
    return false;
  }
  outDir = tmpl;
#endif
  const std::string produced = outDir + "/" + baseStem(in) + ".pdf";
  removeFile(produced);
  const int timeout = timeoutSeconds(host);
  int rc = runProcess({soffice, "-env:UserInstallation=" + fileUrl(profile), "--headless", "--invisible",
                       "--nologo", "--norestore", "--nodefault", "--nolockcheck", "--convert-to", "pdf",
                       "--outdir", outDir, in},
                      timeout, host, why);
  bool ok = false;
  if (rc == 2) *why = "LibreOffice did not finish within " + std::to_string(timeout) + " s";
  else if (rc == 3) *why = "cancelled";
  else if (!fileExists(produced)) {
    if (why->empty()) *why = "LibreOffice produced no PDF (the file may be damaged, password protected, or "
                             "another LibreOffice window is using the same profile)";
  } else {
    ok = moveFile(produced, out);
    if (!ok) *why = "cannot write " + out;
  }
  removeFile(produced);
#ifdef _WIN32
  RemoveDirectoryW(W(outDir).c_str());
#else
  rmdir(outDir.c_str());
#endif
  return ok;
}

// ------------------------------------------------------------------ COM (Windows)
#ifdef _WIN32
struct ComEngine {
  const wchar_t* progId;
  const wchar_t* exe;  // server process image name
  Family family;
  bool wps;
  const char* label;
};
const ComEngine kCom[] = {
    {L"Word.Application", L"winword.exe", Writer, false, "Microsoft Word"},
    {L"Excel.Application", L"excel.exe", Sheet, false, "Microsoft Excel"},
    {L"PowerPoint.Application", L"powerpnt.exe", Slides, false, "Microsoft PowerPoint"},
    {L"KWps.Application", L"wps.exe", Writer, true, "WPS Writer"},
    {L"KET.Application", L"et.exe", Sheet, true, "WPS Spreadsheets"},
    {L"KWPP.Application", L"wpp.exe", Slides, true, "WPS Presentation"},
};

bool comRegistered(const wchar_t* progId) {
  CLSID clsid;
  return SUCCEEDED(CLSIDFromProgID(progId, &clsid));  // a registry read
}

std::vector<DWORD> processIds(const wchar_t* exe) {
  std::vector<DWORD> ids;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return ids;
  PROCESSENTRY32W e{};
  e.dwSize = sizeof e;
  if (Process32FirstW(snap, &e)) do {
      if (_wcsicmp(e.szExeFile, exe) == 0) ids.push_back(e.th32ProcessID);
    } while (Process32NextW(snap, &e));
  CloseHandle(snap);
  return ids;
}

// One IDispatch call. args in natural order; returns the result in *res (may be null).
HRESULT invoke(IDispatch* d, const wchar_t* name, WORD flags, std::vector<VARIANT> args, VARIANT* res,
               std::string* msg) {
  DISPID id;
  LPOLESTR n = const_cast<LPOLESTR>(name);
  HRESULT hr = d->GetIDsOfNames(IID_NULL, &n, 1, LOCALE_USER_DEFAULT, &id);
  if (FAILED(hr)) {
    if (msg) *msg = "no method " + U(name);
    return hr;
  }
  std::reverse(args.begin(), args.end());
  DISPPARAMS dp{args.empty() ? nullptr : args.data(), nullptr, static_cast<UINT>(args.size()), 0};
  DISPID put = DISPID_PROPERTYPUT;
  if (flags & DISPATCH_PROPERTYPUT) dp.rgdispidNamedArgs = &put, dp.cNamedArgs = 1;
  EXCEPINFO ei{};
  UINT argErr = 0;
  VARIANT tmp;
  VariantInit(&tmp);
  hr = d->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, flags, &dp, res ? res : &tmp, &ei, &argErr);
  VariantClear(&tmp);
  if (hr == DISP_E_EXCEPTION && msg) {
    *msg = U(name) + ": " + (ei.bstrDescription ? U(ei.bstrDescription) : std::string("error"));
  } else if (FAILED(hr) && msg) {
    char b[64];
    std::snprintf(b, sizeof b, "%s failed (0x%08lX)", U(name).c_str(), static_cast<unsigned long>(hr));
    *msg = b;
  }
  if (ei.bstrDescription) SysFreeString(ei.bstrDescription);
  if (ei.bstrSource) SysFreeString(ei.bstrSource);
  if (ei.bstrHelpFile) SysFreeString(ei.bstrHelpFile);
  return hr;
}

struct Args {  // owns the VARIANTs passed to invoke
  std::vector<VARIANT> v;
  Args& s(const std::wstring& x) {
    VARIANT a;
    VariantInit(&a);
    a.vt = VT_BSTR;
    a.bstrVal = SysAllocString(x.c_str());
    v.push_back(a);
    return *this;
  }
  Args& b(bool x) {
    VARIANT a;
    VariantInit(&a);
    a.vt = VT_BOOL;
    a.boolVal = x ? VARIANT_TRUE : VARIANT_FALSE;
    v.push_back(a);
    return *this;
  }
  Args& i(int x) {
    VARIANT a;
    VariantInit(&a);
    a.vt = VT_I4;
    a.lVal = x;
    v.push_back(a);
    return *this;
  }
  Args& missing() {
    VARIANT a;
    VariantInit(&a);
    a.vt = VT_ERROR;
    a.scode = DISP_E_PARAMNOTFOUND;
    v.push_back(a);
    return *this;
  }
  ~Args() {
    for (VARIANT& a : v) VariantClear(&a);
  }
};

struct Disp {  // IDispatch holder
  IDispatch* p = nullptr;
  ~Disp() {
    if (p) p->Release();
  }
  bool from(VARIANT& r) {
    if (r.vt == VT_DISPATCH && r.pdispVal) {
      p = r.pdispVal;
      p->AddRef();
    }
    VariantClear(&r);
    return p != nullptr;
  }
  HRESULT call(const wchar_t* name, const Args& a, std::string* msg, VARIANT* res = nullptr) {
    return invoke(p, name, DISPATCH_METHOD | (res ? DISPATCH_PROPERTYGET : 0), a.v, res, msg);
  }
  bool get(const wchar_t* name, Disp* out, std::string* msg) {
    VARIANT r;
    VariantInit(&r);
    if (FAILED(invoke(p, name, DISPATCH_PROPERTYGET, {}, &r, msg))) return false;
    return out->from(r);
  }
  void put(const wchar_t* name, const Args& a) { invoke(p, name, DISPATCH_PROPERTYPUT, a.v, nullptr, nullptr); }
};

struct ComJob {
  const ComEngine* engine;
  std::wstring in, out;
  std::atomic<bool> done{false};
  std::atomic<DWORD> serverPid{0};
  bool ok = false;
  std::string error;
};

void runComJob(std::shared_ptr<ComJob> job) {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  {
    const ComEngine& e = *job->engine;
    std::string& msg = job->error;
    CLSID clsid;
    Disp app;
    std::vector<DWORD> before = processIds(e.exe);
    if (FAILED(CLSIDFromProgID(e.progId, &clsid)) ||
        FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_IDispatch, reinterpret_cast<void**>(&app.p)))) {
      msg = std::string("cannot start ") + e.label;
    } else {
      bool ours = false;  // a new server process: ours to quit (never close the user's own window)
      for (DWORD id : processIds(e.exe))
        if (std::find(before.begin(), before.end(), id) == before.end()) job->serverPid = id, ours = true;
      if (e.family != Slides) app.put(L"Visible", Args().b(false));
      app.put(L"DisplayAlerts", e.family == Writer ? Args().i(0) : e.family == Sheet ? Args().b(false) : Args().i(1));
      app.put(L"AutomationSecurity", Args().i(3));  // msoAutomationSecurityForceDisable: no macros
      if (e.family == Sheet) app.put(L"AskToUpdateLinks", Args().b(false));
      const std::wstring pw = L"easypdf-no-password";  // a protected file fails instead of asking
      Disp coll, doc;
      VARIANT r;
      VariantInit(&r);
      if (e.family == Writer) {
        if (app.get(L"Documents", &coll, &msg) &&
            SUCCEEDED(coll.call(L"Open", Args().s(job->in).b(false).b(true).b(false).s(pw).s(pw).b(false).s(pw).s(pw),
                                &msg, &r)) &&
            doc.from(r)) {
          job->ok = SUCCEEDED(doc.call(L"ExportAsFixedFormat", Args().s(job->out).i(17), &msg)) ||
                    SUCCEEDED(doc.call(L"SaveAs2", Args().s(job->out).i(17), &msg)) ||
                    SUCCEEDED(doc.call(L"SaveAs", Args().s(job->out).i(17), &msg)) ||
                    SUCCEEDED(doc.call(L"ExportPdf", Args().s(job->out), &msg));
          doc.call(L"Close", Args().i(0), nullptr);
        }
      } else if (e.family == Sheet) {
        if (app.get(L"Workbooks", &coll, &msg) &&
            SUCCEEDED(coll.call(L"Open", Args().s(job->in).i(0).b(true).missing().s(pw).s(pw).b(true), &msg, &r)) &&
            doc.from(r)) {
          job->ok = SUCCEEDED(doc.call(L"ExportAsFixedFormat", Args().i(0).s(job->out), &msg)) ||
                    SUCCEEDED(doc.call(L"ExportPdf", Args().s(job->out), &msg));
          doc.call(L"Close", Args().b(false), nullptr);
        }
      } else {
        if (app.get(L"Presentations", &coll, &msg) &&
            SUCCEEDED(coll.call(L"Open", Args().s(job->in).i(-1).i(0).i(0), &msg, &r)) && doc.from(r)) {
          job->ok = SUCCEEDED(doc.call(L"SaveAs", Args().s(job->out).i(32), &msg)) ||
                    SUCCEEDED(doc.call(L"ExportAsFixedFormat", Args().s(job->out).i(2), &msg));
          doc.call(L"Close", Args(), nullptr);
        }
      }
      if (ours) app.call(L"Quit", Args(), nullptr);
    }
    if (job->ok) msg.clear();
  }
  CoUninitialize();
  job->done = true;
}

bool comToPdf(const ComEngine& e, const std::string& in, const std::string& out, const EpHost* host,
              std::string* why) {
  wchar_t full[32768];
  auto job = std::make_shared<ComJob>();
  job->engine = &e;
  job->in = GetFullPathNameW(W(in).c_str(), 32768, full, nullptr) ? full : W(in);
  job->out = GetFullPathNameW(W(out).c_str(), 32768, full, nullptr) ? full : W(out);
  DeleteFileW(job->out.c_str());
  std::thread worker(runComJob, job);
  const int timeout = timeoutSeconds(host);
  const auto t0 = std::chrono::steady_clock::now();
  while (!job->done) {
    Sleep(200);
    const int s = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0).count());
    const bool cancel = !progress(host, s, timeout);
    if (!job->done && (cancel || s >= timeout)) {
      // Stop the program we started (never one the user had open), then give the worker a moment.
      if (DWORD pid = job->serverPid) {
        if (HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) TerminateProcess(h, 1), CloseHandle(h);
      }
      for (int i = 0; i < 50 && !job->done; ++i) Sleep(100);
      if (job->done) worker.join();
      else worker.detach();  // the job object stays alive through the shared_ptr
      *why = cancel ? "cancelled" : std::string(e.label) + " did not finish within " + std::to_string(timeout) + " s";
      return false;
    }
  }
  worker.join();
  if (job->ok && GetFileAttributesW(job->out.c_str()) == INVALID_FILE_ATTRIBUTES) {
    job->ok = false;
    job->error = std::string(e.label) + " reported success but wrote no file";
  }
  if (!job->ok) *why = job->error.empty() ? std::string(e.label) + " failed" : job->error;
  return job->ok;
}
#endif  // _WIN32

// Engines to try for a format, best first. "lo" = LibreOffice; else index into kCom.
std::vector<std::string> enginesFor(const std::string& ext, const std::string& pref) {
  const Family f = familyOf(ext);
  std::vector<std::string> order;
  const bool openDoc = ext[0] == 'o' || ext[0] == 'f';  // odt/ods/odp/ott/... and flat XML
  const bool wpsOwn = ext == "wps" || ext == "wpt" || ext == "et" || ext == "ett" || ext == "dps" || ext == "dpt";
  if (openDoc) order = {"lo", "ms", "wps"};
  else if (wpsOwn) order = {"wps", "lo"};
  else order = {"ms", "wps", "lo"};
  if (pref == "ms" || pref == "wps" || pref == "lo") order = {pref};
  if (f == NoFamily) order.clear();
  return order;
}

}  // namespace

void rememberHost(const EpHost* host) { g_lastHost = host; }

std::string officeToPdfFormats() {
  const EpHost* host = g_lastHost;
  const bool lo = !findSoffice(host).empty();
  bool fam[3] = {lo, lo, lo};
  bool wpsFam[3] = {false, false, false};
#ifdef _WIN32
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  for (const ComEngine& e : kCom)
    if (comRegistered(e.progId)) (e.wps ? wpsFam : fam)[e.family] = true;
  CoUninitialize();
#endif
  static const char* exts[3][9] = {{"doc", "docx", "docm", "dotx", "rtf", "odt", "txt", nullptr, nullptr},
                                   {"xls", "xlsx", "xlsm", "xlsb", "ods", "csv", nullptr, nullptr, nullptr},
                                   {"ppt", "pptx", "pptm", "pps", "ppsx", "odp", nullptr, nullptr, nullptr}};
  static const char* wpsExts[3][2] = {{"wps", "wpt"}, {"et", "ett"}, {"dps", "dpt"}};
  std::string s;
  for (int f = 0; f < 3; ++f) {
    if (fam[f] || wpsFam[f])
      for (const char* const* e = exts[f]; *e; ++e) s += std::string(s.empty() ? "" : ",") + *e + ">pdf";
    if (wpsFam[f] || lo)
      for (const char* e : wpsExts[f]) s += std::string(s.empty() ? "" : ",") + e + ">pdf";
  }
  return s;
}

bool officeToPdf(const std::string& in, const std::string& out, const std::string& from, const EpHost* host,
                 const Err& err) {
  const std::string ext = lowerStr(from);
  if (familyOf(ext) == NoFamily) return err.set("cannot convert ." + ext + " files to PDF");
  const std::string pref = lowerStr(configValue(host, "office_engine"));
  std::string errors;
  bool tried = false;
  for (const std::string& eng : enginesFor(ext, pref)) {
    std::string why;
    if (eng == "lo") {
      const std::string soffice = findSoffice(host);
      if (soffice.empty()) continue;
      tried = true;
      logf(host, "converting with LibreOffice (" + soffice + ")");
      if (libreOfficeToPdf(soffice, in, out, host, &why)) {
        logf(host, "converted with LibreOffice");
        return true;
      }
    } else {
#ifdef _WIN32
      const ComEngine* e = nullptr;
      CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
      for (const ComEngine& c : kCom)
        if (c.family == familyOf(ext) && c.wps == (eng == "wps") && comRegistered(c.progId)) e = &c;
      CoUninitialize();
      if (!e) continue;
      tried = true;
      logf(host, std::string("converting with ") + e->label);
      if (comToPdf(*e, in, out, host, &why)) {
        logf(host, std::string("converted with ") + e->label);
        return true;
      }
#else
      continue;
#endif
    }
    if (why == "cancelled") return err.set(why);
    errors += (errors.empty() ? "" : "; ") + why;
  }
  if (!tried)
    return err.set(
        "no program for this conversion was found: Microsoft Office, WPS Office or LibreOffice is needed. "
        "EasyPdf installs nothing; if you have a portable LibreOffice, choose its folder "
        "(or set EASYPDF_SOFFICE)");
  return err.set(errors);
}

}  // namespace office
