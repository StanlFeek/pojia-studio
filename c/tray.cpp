// POJIA-STUDIO · 托盘常驻程序
// 作用：开机后静默常驻，按需拉起 / 停止 网关(8848)、面板(7799)、cc-switch(15721)；
//      右键菜单可一键停止全部或退出。不产生任何可见窗口。
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <winsock2.h>
#include <iphlpapi.h>
#include <ws2tcpip.h>
#include <string>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "shell32.lib")

#define WM_TRAY (WM_APP + 1)
#define IDM_OPEN 1001
#define IDM_START 1002
#define IDM_STOP 1003
#define IDM_AUTO 1004
#define IDM_EXIT 1005
#define IDM_RESTART 1006

static const wchar_t* kClass = L"POJIA_TRAY_WND";
static const wchar_t* kMutex = L"POJIA_STUDIO_TRAY_SINGLE";
static NOTIFYICONDATAW g_nid = {};
static HWND g_hwnd = nullptr;
static UINT g_taskbarCreated = 0;

struct Proc { std::wstring key; HANDLE h = nullptr; DWORD pid = 0; };

static std::vector<Proc> g_procs;

static void Log(const std::wstring& msg);

static std::wstring Env(const wchar_t* name) {
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetEnvironmentVariableW(name, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
  if (n == 0 || n >= sizeof(buf) / sizeof(buf[0])) return L"";
  return std::wstring(buf, n);
}

static std::wstring AppDir() { return Env(L"LOCALAPPDATA") + L"\\POJIA-STUDIO\\app"; }
static std::wstring NodeExe() { return AppDir() + L"\\runtime\\node.exe"; }
static std::wstring GatewayJs() { return Env(L"USERPROFILE") + L"\\.pojia-studio\\gateway\\server.mjs"; }
static std::wstring StateDir() { return Env(L"USERPROFILE") + L"\\.pojia-studio"; }
static std::wstring CcSwitch() { return Env(L"LOCALAPPDATA") + L"\\Programs\\CC Switch\\cc-switch.exe"; }
static std::wstring StartupCmd() {
  return Env(L"APPDATA") + L"\\Microsoft\\Windows\\Start Menu\\Programs\\Startup\\POJIA-Studio.cmd";
}

// 按端口找 PID 再 TerminateProcess：不经过 cmd，避免引号/中文代码页问题（netstat+for 方案实测杀不掉）
static DWORD PidForPort(int port) {
  DWORD size = 0;
  GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
  std::vector<BYTE> buf(size ? size : 4096);
  auto* t = (PMIB_TCPTABLE_OWNER_PID)buf.data();
  if (GetExtendedTcpTable(t, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR) return 0;
  for (DWORD i = 0; i < t->dwNumEntries; i++) {
    if (ntohs((u_short)t->table[i].dwLocalPort) == (u_short)port) return t->table[i].dwOwningPid;
  }
  return 0;
}

static void KillPid(DWORD pid) {
  if (!pid) return;
  HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
  if (!h) { Log(L"kill open failed pid=" + std::to_wstring(pid)); return; }
  TerminateProcess(h, 0);
  WaitForSingleObject(h, 3000);
  CloseHandle(h);
  Log(L"killed pid=" + std::to_wstring(pid));
}

static void KillPort(int port) { KillPid(PidForPort(port)); }

static void Log(const std::wstring& msg) {
  std::wstring p = StateDir() + L"\\tray.log";
  CreateDirectoryW(StateDir().c_str(), nullptr);
  SYSTEMTIME st; GetLocalTime(&st);
  wchar_t line[1024];
  int n = swprintf_s(line, L"%04d-%02d-%02dT%02d:%02d:%02d %s\r\n", st.wYear, st.wMonth, st.wDay,
                     st.wHour, st.wMinute, st.wSecond, msg.c_str());
  int need = WideCharToMultiByte(CP_UTF8, 0, line, n, nullptr, 0, nullptr, nullptr);
  std::string utf8(need > 0 ? need : 0, '\0');
  if (need > 0) WideCharToMultiByte(CP_UTF8, 0, line, n, utf8.data(), need, nullptr, nullptr);
  HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD written = 0;
  WriteFile(h, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
  CloseHandle(h);
}
static bool PortOpen(int port) {
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) return false;
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons((u_short)port);
  inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
  u_long nb = 1;
  ioctlsocket(s, FIONBIO, &nb);
  bool ok = false;
  if (connect(s, (sockaddr*)&a, sizeof(a)) == 0) {
    ok = true;
  } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
    fd_set wf, ef;
    FD_ZERO(&wf); FD_SET(s, &wf);
    FD_ZERO(&ef); FD_SET(s, &ef);
    timeval tv = {0, 250 * 1000};
    int r = select(0, nullptr, &wf, &ef, &tv);
    if (r > 0 && FD_ISSET(s, &wf) && !FD_ISSET(s, &ef)) {
      int err = 0; int len = sizeof(err);
      getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &len);
      ok = (err == 0);
    }
  }
  closesocket(s);
  return ok;
}

static Proc* Find(const std::wstring& key) {
  for (auto& p : g_procs) if (p.key == key) return &p;
  return nullptr;
}

static bool StartHidden(const std::wstring& key, const std::wstring& exe,
                        const std::wstring& args, const std::wstring& cwd) {
  if (PortOpen(key == L"gateway" ? 8848 : key == L"panel" ? 7799 : 15721)) {
    Log(key + L" already listening");
    return true;
  }
  std::wstring cmd = L"\"" + exe + L"\"";
  if (!args.empty()) cmd += L" " + args;
  std::vector<wchar_t> buf(cmd.begin(), cmd.end());
  buf.push_back(0);
  STARTUPINFOW si = {}; si.cb = sizeof(si);
  si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi = {};
  DWORD flags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT;
  if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, flags, nullptr,
                      cwd.empty() ? nullptr : cwd.c_str(), &si, &pi)) {
    Log(key + L" start failed err=" + std::to_wstring(GetLastError()));
    return false;
  }
  Proc* old = Find(key);
  if (old) { if (old->h) CloseHandle(old->h); old->h = pi.hProcess; old->pid = pi.dwProcessId; }
  else g_procs.push_back({key, pi.hProcess, pi.dwProcessId});
  CloseHandle(pi.hThread);
  Log(key + L" started pid=" + std::to_wstring(pi.dwProcessId));
  return true;
}

static void StopKey(const std::wstring& key) {
  Proc* p = Find(key);
  if (p && p->h) {
    TerminateProcess(p->h, 0);
    WaitForSingleObject(p->h, 3000);
    CloseHandle(p->h);
    p->h = nullptr;
    Log(key + L" stopped pid=" + std::to_wstring(p->pid));
    p->pid = 0;
  }
}

static void StartAll() {
  StartHidden(L"ccswitch", CcSwitch(), L"", Env(L"LOCALAPPDATA") + L"\\Programs\\CC Switch");
  StartHidden(L"gateway", NodeExe(), L"\"" + GatewayJs() + L"\"", StateDir() + L"\\gateway");
  StartHidden(L"panel", NodeExe(), L"server.mjs", AppDir());
  Log(L"StartAll done");
}

static void StopAll() {
  StopKey(L"panel");
  KillPort(7799);
  StopKey(L"gateway");
  KillPort(8848);
  KillPort(11434);   // 写手：网关停了它也没有调用方
  Log(L"StopAll done");
}static bool AutostartOn() { return GetFileAttributesW(StartupCmd().c_str()) != INVALID_FILE_ATTRIBUTES; }

static void SetAutostart(bool on) {
  if (on) {
    std::wstring body =
        L"@echo off\r\n"
        L"rem POJIA-STUDIO tray autostart. Delete this file to disable.\r\n"
        L"start \"\" \"%LOCALAPPDATA%\\POJIA-STUDIO\\app\\tray.exe\"\r\n";
    HANDLE h = CreateFileW(StartupCmd().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      DWORD w = 0;
      WriteFile(h, body.data(), (DWORD)(body.size() * sizeof(wchar_t)), &w, nullptr);
      CloseHandle(h);
      Log(L"autostart on");
    }
  } else {
    DeleteFileW(StartupCmd().c_str());
    Log(L"autostart off");
  }
}

static void UpdateTip() {
  wchar_t tip[128];
  swprintf_s(tip, L"POJIA-STUDIO  网关%s  面板%s  代理%s",
             PortOpen(8848) ? L"●" : L"○",
             PortOpen(7799) ? L"●" : L"○",
             PortOpen(15721) ? L"●" : L"○");
  wcscpy_s(g_nid.szTip, tip);
  g_nid.uFlags = NIF_TIP | NIF_ICON | NIF_MESSAGE;
  Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void ShowMenu() {
  HMENU m = CreatePopupMenu();
  bool gw = PortOpen(8848), pn = PortOpen(7799);
  AppendMenuW(m, MF_STRING, IDM_OPEN, L"打开破甲面板");
  AppendMenuW(m, MF_STRING | (gw ? MF_GRAYED : 0), IDM_START, L"启动全部服务");
  AppendMenuW(m, MF_STRING | (!gw && !pn ? MF_GRAYED : 0), IDM_RESTART, L"重启网关");
  AppendMenuW(m, MF_STRING | (!gw && !pn ? MF_GRAYED : 0), IDM_STOP, L"停止全部服务");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING | (AutostartOn() ? MF_CHECKED : 0), IDM_AUTO, L"开机自启");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, IDM_EXIT, L"退出托盘");
  POINT pt; GetCursorPos(&pt);
  SetForegroundWindow(g_hwnd);
  TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, g_hwnd, nullptr);
  DestroyMenu(m);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == g_taskbarCreated && g_taskbarCreated) {
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    return 0;
  }
  switch (msg) {
    case WM_TRAY:
      if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) ShowMenu();
      else if (LOWORD(lp) == WM_LBUTTONDBLCLK) {
        if (!PortOpen(7799)) StartHidden(L"panel", NodeExe(), L"server.mjs", AppDir());
        ShellExecuteW(nullptr, L"open", L"http://127.0.0.1:7799/", nullptr, nullptr, SW_SHOWNORMAL);
      }
      return 0;
    case WM_COMMAND:
      switch (LOWORD(wp)) {
        case IDM_OPEN:
          if (!PortOpen(7799)) StartHidden(L"panel", NodeExe(), L"server.mjs", AppDir());
          ShellExecuteW(nullptr, L"open", L"http://127.0.0.1:7799/", nullptr, nullptr, SW_SHOWNORMAL);
          break;
        case IDM_START: StartAll(); break;
        case IDM_RESTART:
          StopKey(L"gateway");
          KillPort(8848);
          Sleep(700);
          StartHidden(L"gateway", NodeExe(), L"\"" + GatewayJs() + L"\"", StateDir() + L"\\gateway");
          break;
        case IDM_STOP: StopAll(); break;
        case IDM_AUTO: SetAutostart(!AutostartOn()); break;
        case IDM_EXIT:
          StopAll();
          Shell_NotifyIconW(NIM_DELETE, &g_nid);
          DestroyWindow(h);
          PostQuitMessage(0);
          break;
      }
      UpdateTip();
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdline, int) {
  // 命令行模式：给脚本/自检用，不建窗口。
  //   tray.exe --status / --start / --stop / --restart
  if (cmdline && *cmdline) {
    WSADATA wsa; WSAStartup(MAKEWORD(2, 2), &wsa);
    std::wstring arg(cmdline);
    if (arg == L"--status") {
      Log(L"status gw=" + std::to_wstring(PortOpen(8848)) + L" panel=" + std::to_wstring(PortOpen(7799)) +
          L" proxy=" + std::to_wstring(PortOpen(15721)));
      return 0;
    }
    if (arg == L"--start") { StartAll(); return 0; }
    if (arg == L"--stop") { StopAll(); return 0; }
    if (arg == L"--restart") {
      // 没有记录 PID 时按端口找进程杀掉：用 taskkill 交给系统更稳
      system("for /f \"tokens=5\" %a in ('netstat -ano ^| findstr :8848 ^| findstr LISTENING') do taskkill /PID %a /F >nul 2>&1");
      Sleep(600);
      StartHidden(L"gateway", NodeExe(), L"\"" + GatewayJs() + L"\"", StateDir() + L"\\gateway");
      return 0;
    }
  }

  HANDLE single = CreateMutexW(nullptr, TRUE, kMutex);
  if (single && GetLastError() == ERROR_ALREADY_EXISTS) return 0;

  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.lpszClassName = kClass;
  RegisterClassExW(&wc);

  g_hwnd = CreateWindowExW(0, kClass, L"POJIA-STUDIO", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
  if (!g_hwnd) return 1;
  g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

  g_nid.cbSize = sizeof(g_nid);
  g_nid.hWnd = g_hwnd;
  g_nid.uID = 1;
  g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  g_nid.uCallbackMessage = WM_TRAY;
  g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  wcscpy_s(g_nid.szTip, L"POJIA-STUDIO");
  Shell_NotifyIconW(NIM_ADD, &g_nid);

  Log(L"tray started");
  StartAll();
  UpdateTip();

  SetTimer(g_hwnd, 1, 5000, nullptr);
  MSG m;
  while (GetMessageW(&m, nullptr, 0, 0) > 0) {
    if (m.message == WM_TIMER && m.wParam == 1) { UpdateTip(); continue; }
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }
  Shell_NotifyIconW(NIM_DELETE, &g_nid);
  WSACleanup();
  return 0;
}
