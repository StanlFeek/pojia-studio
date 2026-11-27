/*
 * POJIA STUDIO — 原生桌面外壳（C++ / Win32 + WebView2）
 *
 * 这不是浏览器：界面跑在进程内嵌的 WebView2 里，窗口是独立的原生窗口
 * （自绘无边框、可拖动、可缩放、任务栏独立图标、无地址栏）。
 *
 * 一个 exe，两种身份：
 *   POJIA-STUDIO.exe        桌面程序：首次运行解出 app\ 资源与 node，拉起本地服务，窗口内加载界面
 *   POJIA-STUDIO-Setup.exe  安装包：复制自身到 %LOCALAPPDATA%\Programs\POJIA-STUDIO，建快捷方式与卸载项
 *   --uninstall             卸载
 */

#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <eventtoken.h>
#include <dwmapi.h>
#include <sddl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "WebView2.h"


#define IDR_PAYLOAD   1
#define APP_NAME      "POJIA STUDIO"
#define APP_NAME_W    L"POJIA STUDIO"
#define IDI_APP       101
#define APP_TITLE     "POJIA STUDIO"
#define APP_ID        "POJIA-STUDIO"
#define APP_VER       "1.0.0"
#define APP_BUILD     21
#define APP_PUB       "StanlFeek"
#define APP_URL       "https://github.com/StanlFeek/pojia-studio"
#define GROUP_ID      "1053023889"
#define DEFAULT_PORT  7799
#define STAMP_NAME    "payload.stamp"

/* ---------------- 基础 ---------------- */

static char g_exePath[MAX_PATH];
static char g_exeDir[MAX_PATH];
static char g_installDir[MAX_PATH];
static char g_appDir[MAX_PATH];
static char g_stateDir[MAX_PATH];
static int  g_port = DEFAULT_PORT;
static HWND g_hwnd = NULL;
static HWND g_splash = NULL;
static HANDLE g_srvProc = NULL;
static char g_nodePath[MAX_PATH];
static bool g_webReady = false;

static ICoreWebView2Controller* g_ctrl = nullptr;
static ICoreWebView2* g_web = nullptr;

static void W(wchar_t *out, size_t cap, const char *s)
{
    if (!s) { out[0] = 0; return; }
    MultiByteToWideChar(CP_ACP, 0, s, -1, out, (int)cap);
}

static void dief(const char *fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    wchar_t w[2048];
    W(w, 2048, buf);
    MessageBoxW(NULL, w, APP_NAME_W, MB_ICONERROR | MB_OK);
    ExitProcess(1);
}

static void die(const char *msg)
{
    wchar_t w[2048];
    W(w, 2048, msg);
    MessageBoxW(NULL, w, APP_NAME_W, MB_ICONERROR | MB_OK);
    ExitProcess(1);
}

static void joinp(char *out, size_t cap, const char *a, const char *b)
{
    if (b && b[0]) snprintf(out, cap, "%s\\%s", a, b);
    else snprintf(out, cap, "%s", a);
}

static bool file_exists(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool dir_exists(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static long file_size(const char *p)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExA(p, GetFileExInfoStandard, &d)) return -1;
    return (long)d.nFileSizeLow;
}

static bool mkdirs(const char *path)
{
    if (dir_exists(path)) return true;
    wchar_t wp[MAX_PATH * 2];
    if (!MultiByteToWideChar(CP_ACP, 0, path, -1, wp, (int)(sizeof(wp) / sizeof(wp[0])))) return false;
    wchar_t *p = wp;
    if (p[0] && p[1] == L':') p += 2;   /* 跳过盘符 */
    if (*p == L'\\') p++;               /* 跳过 "C:\" 里的反斜杠：别把 "C:" 当目录去建 */
    for (; *p; ++p) {
        if (*p == L'\\') {
            *p = 0;
            if (!CreateDirectoryW(wp, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) {
                *p = L'\\';
                return false;
            }
            *p = L'\\';
        }
    }
    if (CreateDirectoryW(wp, NULL)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}
static bool write_all(HANDLE h, const char *data, DWORD len)
{
    DWORD done = 0;
    while (done < len) {
        DWORD n = 0;
        if (!WriteFile(h, data + done, len - done, &n, NULL) || n == 0) return false;
        done += n;
    }
    return true;
}

static char *read_file(const char *p)
{
    HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    DWORD sz = GetFileSize(h, NULL), got = 0;
    char *buf = (char *)malloc(sz + 1);
    if (!buf) { CloseHandle(h); return NULL; }
    ReadFile(h, buf, sz, &got, NULL);
    buf[got] = 0;
    CloseHandle(h);
    return buf;
}

static bool write_file(const char *p, const char *data, DWORD len)
{
    HANDLE h = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = write_all(h, data, len);
    CloseHandle(h);
    return ok;
}

/* ---------------- 路径 ---------------- */

static void init_paths()
{
    DWORD n = GetModuleFileNameA(NULL, g_exePath, sizeof(g_exePath));
    if (!n) die("读取自身路径失败");
    snprintf(g_exeDir, sizeof(g_exeDir), "%s", g_exePath);
    char *slash = strrchr(g_exeDir, '\\');
    if (slash) *slash = 0;

    const char *local = getenv("LOCALAPPDATA");
    if (!local) local = getenv("USERPROFILE");
    if (!local) local = ".";

    char marker[MAX_PATH];
    joinp(marker, sizeof(marker), g_exeDir, "install.marker");
    bool installed = file_exists(marker);
    if (installed) snprintf(g_installDir, sizeof(g_installDir), "%s", g_exeDir);
    else snprintf(g_installDir, sizeof(g_installDir), "%s\\Programs\\" APP_ID, local);

    snprintf(g_stateDir, sizeof(g_stateDir), "%s\\" APP_ID, local);
    if (installed) {
        joinp(g_appDir, sizeof(g_appDir), g_installDir, "app");
    } else {
        char probe[MAX_PATH];
        joinp(probe, sizeof(probe), g_exeDir, ".wtest");
        bool portable_ok = false;
        HANDLE h = CreateFileA(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
        if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); DeleteFileA(probe); portable_ok = true; }
        if (portable_ok) joinp(g_appDir, sizeof(g_appDir), g_exeDir, "app");
        else snprintf(g_appDir, sizeof(g_appDir), "%s\\app", g_stateDir);
    }
}

/* ---------------- 解包（CAB + expand.exe） ---------------- */

/* 把指定 RCDATA 资源原样写到文件（安装包用它把桌面版 exe 落地） */
static bool extract_res(int id, const char *dst)
{
    HRSRC res = FindResourceA(NULL, MAKEINTRESOURCEA(id), (LPCSTR)RT_RCDATA);
    if (!res) return false;
    DWORD sz = SizeofResource(NULL, res);
    HGLOBAL hg = LoadResource(NULL, res);
    void *data = hg ? LockResource(hg) : NULL;
    if (!data || !sz) return false;
    HANDLE h = CreateFileA(dst, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = write_all(h, (const char *)data, sz);
    CloseHandle(h);
    return ok;
}

static bool extract_payload(const char *target, char *err, size_t errcap)
{
    HRSRC res = FindResourceA(NULL, MAKEINTRESOURCEA(IDR_PAYLOAD), (LPCSTR)RT_RCDATA);
    if (!res) { snprintf(err, errcap, "安装包损坏：找不到内嵌资源"); return false; }
    DWORD sz = SizeofResource(NULL, res);
    HGLOBAL hg = LoadResource(NULL, res);
    void *data = hg ? LockResource(hg) : NULL;
    if (!data || !sz) { snprintf(err, errcap, "安装包损坏：资源为空"); return false; }

    char cabDir[MAX_PATH], cabPath[MAX_PATH];
    snprintf(cabDir, sizeof(cabDir), "%s\\cache", g_stateDir);
    if (!mkdirs(cabDir)) { snprintf(err, errcap, "无法创建缓存目录：%s", cabDir); return false; }
    joinp(cabPath, sizeof(cabPath), cabDir, "payload.cab");

    if (file_size(cabPath) != (long)sz) {
        HANDLE h = CreateFileA(cabPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) { snprintf(err, errcap, "无法写入缓存：%s", cabPath); return false; }
        bool ok = write_all(h, (const char *)data, sz);
        CloseHandle(h);
        if (!ok) { snprintf(err, errcap, "写入缓存失败（磁盘空间不足？）"); return false; }
    }

    if (!mkdirs(target)) { snprintf(err, errcap, "无法创建目录：%s", target); return false; }

    char sysDir[MAX_PATH], expandExe[MAX_PATH], cmd[2048];
    GetSystemDirectoryA(sysDir, sizeof(sysDir));
    joinp(expandExe, sizeof(expandExe), sysDir, "expand.exe");
    snprintf(cmd, sizeof(cmd), "\"%s\" -F:* \"%s\" \"%s\"", expandExe, cabPath, target);

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    ZeroMemory(&pi, sizeof(pi));
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        snprintf(err, errcap, "无法调用 expand.exe");
        return false;
    }
    WaitForSingleObject(pi.hProcess, 300000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code != 0) { snprintf(err, errcap, "解包失败（expand 退出码 %lu）", code); return false; }

    char server[MAX_PATH];
    joinp(server, sizeof(server), target, "server.mjs");
    if (!file_exists(server)) { snprintf(err, errcap, "解包不完整：缺少 server.mjs"); return false; }
    return true;
}

static void stamp_text(char *out, size_t cap)
{
    snprintf(out, cap, "%s-%d", APP_VER, APP_BUILD);
}

static bool payload_ready()
{
    char stamp[MAX_PATH], want[64];
    joinp(stamp, sizeof(stamp), g_appDir, STAMP_NAME);
    snprintf(want, sizeof(want), "%s-%d", APP_VER, APP_BUILD);
    char *cur = read_file(stamp);
    if (!cur) return false;
    bool ok = strncmp(cur, want, strlen(want)) == 0;
    free(cur);
    return ok;
}

static bool ensure_payload(char *err, size_t errcap)
{
    if (payload_ready()) return true;
    if (!extract_payload(g_appDir, err, errcap)) return false;
    char stamp[MAX_PATH], want[64];
    joinp(stamp, sizeof(stamp), g_appDir, STAMP_NAME);
    stamp_text(want, sizeof(want));
    write_file(stamp, want, (DWORD)strlen(want));
    return true;
}

/* ---------------- node / 端口 ---------------- */

static bool find_node(char *out, size_t cap)
{
    char cand[MAX_PATH];
    joinp(cand, sizeof(cand), g_appDir, "runtime\\node.exe");
    if (file_exists(cand)) { snprintf(out, cap, "%s", cand); return true; }

    char buf[32767];
    DWORD n = SearchPathA(NULL, "node.exe", NULL, (DWORD)sizeof(buf), buf, NULL);
    if (n > 0 && n < sizeof(buf)) { snprintf(out, cap, "%s", buf); return true; }

    const char *envs[] = { "ProgramFiles", "ProgramFiles(x86)", "LOCALAPPDATA" };
    const char *rels[] = { "\\nodejs\\node.exe", "\\Programs\\nodejs\\node.exe", "\\nvm\\node.exe" };
    for (int i = 0; i < 3; i++) {
        const char *base = getenv(envs[i]);
        if (!base) continue;
        for (int j = 0; j < 3; j++) {
            snprintf(cand, sizeof(cand), "%s%s", base, rels[j]);
            if (file_exists(cand)) { snprintf(out, cap, "%s", cand); return true; }
        }
    }
    return false;
}

static bool port_open(int port)
{
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return false;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { WSACleanup(); return false; }
    sockaddr_in a;
    ZeroMemory(&a, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    a.sin_addr.s_addr = htonl(0x7F000001);
    bool ok = connect(s, (sockaddr *)&a, sizeof(a)) == 0;
    closesocket(s);
    WSACleanup();
    return ok;
}

static bool wait_port(int port, int ms)
{
    for (int t = 0; t < ms; t += 100) {
        if (port_open(port)) return true;
        Sleep(100);
    }
    return port_open(port);
}

static bool start_server(char *err, size_t errcap)
{
    if (port_open(g_port)) return true;
    if (!g_nodePath[0] && !find_node(g_nodePath, sizeof(g_nodePath))) {
        snprintf(err, errcap,
                 "没有找到 node.exe。\n\n"
                 "请安装 Node.js 18 或更高版本后重试：\nhttps://nodejs.org/zh-cn/download");
        return false;
    }
    if (!mkdirs(g_stateDir)) { snprintf(err, errcap, "无法创建数据目录：%s", g_stateDir); return false; }

    char logPath[MAX_PATH];
    joinp(logPath, sizeof(logPath), g_stateDir, "server.log");

    SECURITY_ATTRIBUTES sa;
    ZeroMemory(&sa, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hLog = CreateFileA(logPath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "\"%s\" \"server.mjs\"", g_nodePath);

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = (hLog == INVALID_HANDLE_VALUE) ? NULL : hLog;
    si.hStdError = si.hStdOutput;
    si.hStdInput = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);

    SetEnvironmentVariableA("POJIA_NO_OPEN", "1");
    char portEnv[16];
    snprintf(portEnv, sizeof(portEnv), "%d", g_port);
    SetEnvironmentVariableA("POJIA_PORT", portEnv);

    ZeroMemory(&pi, sizeof(pi));
    BOOL ok = CreateProcessA(g_nodePath, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, g_appDir, &si, &pi);
    if (hLog != INVALID_HANDLE_VALUE) CloseHandle(hLog);
    if (!ok) { snprintf(err, errcap, "启动本地服务失败（错误码 %lu）", GetLastError()); return false; }

    g_srvProc = pi.hProcess;
    CloseHandle(pi.hThread);

    if (!wait_port(g_port, 25000)) {
        snprintf(err, errcap, "本地服务启动超时。日志：%s", logPath);
        return false;
    }
    return true;
}

static void stop_server()
{
    if (g_srvProc) {
        TerminateProcess(g_srvProc, 0);
        CloseHandle(g_srvProc);
        g_srvProc = NULL;
    }
}

/* ---------------- 快捷方式 / 注册表 / 安装 ---------------- */

static void make_shortcut(const char *linkPath, const char *target, const char *workDir, const char *desc)
{
    IShellLinkA *sl = NULL;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, IID_IShellLinkA, (void **)&sl)))
        return;
    sl->SetPath(target);
    if (workDir && workDir[0]) sl->SetWorkingDirectory(workDir);
    if (desc) sl->SetDescription(desc);
    sl->SetIconLocation(target, 0);
    IPersistFile *pf = NULL;
    if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void **)&pf))) {
        wchar_t w[MAX_PATH];
        W(w, MAX_PATH, linkPath);
        pf->Save(w, TRUE);
        pf->Release();
    }
    sl->Release();
}

static void reg_write(const char *name, const char *value)
{
    HKEY k;
    if (RegCreateKeyExA(HKEY_CURRENT_USER,
                        "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_ID,
                        0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;
    RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)value, (DWORD)strlen(value) + 1);
    RegCloseKey(k);
}

static bool do_install(char *err, size_t errcap)
{
    if (!mkdirs(g_installDir)) { snprintf(err, errcap, "无法创建安装目录：%s", g_installDir); return false; }

    char targetExe[MAX_PATH];
    joinp(targetExe, sizeof(targetExe), g_installDir, APP_ID ".exe");
    /* 安装包里嵌着桌面版 exe（RCDATA 2）：优先释放它，千万别把自己的安装器副本当成程序 */
    if (!extract_res(2, targetExe)) {
        if (_stricmp(targetExe, g_exePath) != 0) {
            if (!CopyFileA(g_exePath, targetExe, FALSE)) {
                snprintf(err, errcap, "释放程序失败（错误码 %lu）", GetLastError());
                return false;
            }
        }
    }

    char marker[MAX_PATH];
    joinp(marker, sizeof(marker), g_installDir, "install.marker");
    write_file(marker, APP_VER, (DWORD)strlen(APP_VER));

    snprintf(g_appDir, sizeof(g_appDir), "%s\\app", g_installDir);
    if (!ensure_payload(err, errcap)) return false;

    char smDir[MAX_PATH], deskDir[MAX_PATH], link[MAX_PATH];
    if (SHGetFolderPathA(NULL, CSIDL_PROGRAMS, NULL, 0, smDir) == S_OK) {
        joinp(link, sizeof(link), smDir, APP_NAME ".lnk");
        make_shortcut(link, targetExe, g_installDir, APP_NAME " — 一键破甲");
    }
    if (SHGetFolderPathA(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, deskDir) == S_OK) {
        joinp(link, sizeof(link), deskDir, APP_NAME ".lnk");
        make_shortcut(link, targetExe, g_installDir, APP_NAME " — 一键破甲");
    }

    char uninst[MAX_PATH], icon[MAX_PATH], sizeBuf[32];
    snprintf(uninst, sizeof(uninst), "\"%s\" --uninstall", targetExe);
    snprintf(icon, sizeof(icon), "%s,0", targetExe);
    snprintf(sizeBuf, sizeof(sizeBuf), "%lu", (unsigned long)file_size(targetExe) / 1024);
    reg_write("DisplayName", APP_NAME " — 一键破甲");
    reg_write("DisplayVersion", APP_VER);
    reg_write("Publisher", APP_PUB);
    reg_write("DisplayIcon", icon);
    reg_write("InstallLocation", g_installDir);
    reg_write("UninstallString", uninst);
    reg_write("QuietUninstallString", uninst);
    reg_write("URLInfoAbout", APP_URL);
    reg_write("EstimatedSize", sizeBuf);
    reg_write("NoModify", "1");
    reg_write("NoRepair", "1");
    return true;
}

static void do_uninstall()
{
    char smDir[MAX_PATH], deskDir[MAX_PATH], link[MAX_PATH];
    if (SHGetFolderPathA(NULL, CSIDL_PROGRAMS, NULL, 0, smDir) == S_OK) {
        joinp(link, sizeof(link), smDir, APP_NAME ".lnk");
        DeleteFileA(link);
    }
    if (SHGetFolderPathA(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, deskDir) == S_OK) {
        joinp(link, sizeof(link), deskDir, APP_NAME ".lnk");
        DeleteFileA(link);
    }
    RegDeleteTreeA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_ID);

    char tmpDir[MAX_PATH], tmpExe[MAX_PATH], cmd[2048];
    GetTempPathA(sizeof(tmpDir), tmpDir);
    snprintf(tmpExe, sizeof(tmpExe), "%s" APP_ID "-uninstall.exe", tmpDir);
    if (CopyFileA(g_exePath, tmpExe, FALSE)) {
        snprintf(cmd, sizeof(cmd),
                 "cmd.exe /c ping -n 3 127.0.0.1 >nul & rmdir /s /q \"%s\" & del /f /q \"%s\"",
                 g_installDir, tmpExe);
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        ZeroMemory(&pi, sizeof(pi));
        if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    MessageBoxW(NULL, L"已卸载。\n\n备份仍保留在 %LOCALAPPDATA%\\" L"POJIA-STUDIO\\backups，可自行删除。",
                APP_NAME_W, MB_ICONINFORMATION | MB_OK);
    ExitProcess(0);
}

/* ---------------- WebView2 ---------------- */

typedef HRESULT(STDMETHODCALLTYPE *PFN_CreateEnv)(
    PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions *, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *);

static PFN_CreateEnv g_pCreateEnv = nullptr;

template <class T> struct CPtr {
    T *p;
    CPtr() : p(nullptr) {}
    ~CPtr() { reset(); }
    void reset() { if (p) { p->Release(); p = nullptr; } }
    T **operator&() { reset(); return &p; }
    T *operator->() const { return p; }
    operator T *() const { return p; }
};

struct EnvHandler : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
    ULONG ref = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void **ppv) override
    {
        if (!ppv) return E_POINTER;
        *ppv = this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --ref; if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Environment *env) override;
};

struct CtrlHandler : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
    ULONG ref = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void **ppv) override
    {
        if (!ppv) return E_POINTER;
        *ppv = this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --ref; if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Controller *ctrl) override;
};

static void resize_web()
{
    if (!g_ctrl || !g_hwnd) return;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    g_ctrl->put_Bounds(rc);
}

HRESULT STDMETHODCALLTYPE CtrlHandler::Invoke(HRESULT hr, ICoreWebView2Controller *ctrl)
{
    if (FAILED(hr) || !ctrl) {
        die("内嵌内核初始化失败（WebView2）。\n\n请确认系统已安装 Microsoft Edge WebView2 运行时：\n"
            "https://developer.microsoft.com/microsoft-edge/webview2/");
        return S_OK;
    }
    ctrl->AddRef();
    g_ctrl = ctrl;
    ctrl->get_CoreWebView2(&g_web);
    if (!g_web) { die("内嵌内核创建失败"); return S_OK; }

    CPtr<ICoreWebView2Settings> st;
    if (SUCCEEDED(g_web->get_Settings(&st)) && st.p) {
        st->put_AreDefaultContextMenusEnabled(FALSE);
        st->put_IsStatusBarEnabled(FALSE);
        st->put_AreDevToolsEnabled(FALSE);
        st->put_IsZoomControlEnabled(FALSE);
        st->put_AreDefaultScriptDialogsEnabled(TRUE);
    }

    resize_web();
    ctrl->put_IsVisible(TRUE);

    wchar_t url[128];
    swprintf(url, 128, L"http://127.0.0.1:%d/", g_port);
    g_web->Navigate(url);

    g_webReady = true;
    if (g_splash) { ShowWindow(g_splash, SW_HIDE); DestroyWindow(g_splash); g_splash = NULL; }
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    SetForegroundWindow(g_hwnd);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE EnvHandler::Invoke(HRESULT hr, ICoreWebView2Environment *env)
{
    if (FAILED(hr) || !env) {
        die("内嵌内核不可用（WebView2 运行时缺失）。\n\n"
            "请安装 Microsoft Edge WebView2 运行时后重试：\n"
            "https://developer.microsoft.com/microsoft-edge/webview2/");
        return S_OK;
    }
    env->CreateCoreWebView2Controller(g_hwnd, new CtrlHandler());
    return S_OK;
}

static bool init_webview(HWND hwnd)
{
    /* 先找 exe 同级，再找 app\ 目录 */
    char dll[MAX_PATH];
    joinp(dll, sizeof(dll), g_exeDir, "WebView2Loader.dll");
    if (!file_exists(dll)) joinp(dll, sizeof(dll), g_appDir, "WebView2Loader.dll");
    if (!file_exists(dll)) {
        die("缺少 WebView2Loader.dll（随程序分发的文件丢失）。");
        return false;
    }
    HMODULE h = LoadLibraryA(dll);
    if (!h) { die("无法加载 WebView2Loader.dll"); return false; }
    g_pCreateEnv = (PFN_CreateEnv)GetProcAddress(h, "CreateCoreWebView2EnvironmentWithOptions");
    if (!g_pCreateEnv) { die("WebView2Loader.dll 版本不匹配"); return false; }

    char udf[MAX_PATH];
    snprintf(udf, sizeof(udf), "%s\\webview", g_stateDir);
    mkdirs(udf);
    wchar_t wUdf[MAX_PATH];
    W(wUdf, MAX_PATH, udf);

    HRESULT hr = g_pCreateEnv(nullptr, wUdf, nullptr, new EnvHandler());
    if (FAILED(hr)) { dief("创建内嵌内核失败（HRESULT 0x%08lX）", (unsigned long)hr); return false; }
    return true;
}

/* ---------------- 窗口 ---------------- */

static LRESULT CALLBACK HostProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp) {
            /* 去掉系统标题栏；最大化时补回不可见边框，否则内容会溢出屏幕 */
            if (IsZoomed(hwnd)) {
                NCCALCSIZE_PARAMS *np = (NCCALCSIZE_PARAMS *)lp;
                int fx = GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                int fy = GetSystemMetrics(SM_CYSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                np->rgrc[0].left += fx;
                np->rgrc[0].right -= fx;
                np->rgrc[0].top += fy;
                np->rgrc[0].bottom -= fy;
            }
            return 0;
        }
        break;
    case WM_NCHITTEST: {
        LRESULT hit = DefWindowProcW(hwnd, msg, wp, lp);
        if (hit == HTCLIENT && !IsZoomed(hwnd)) {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            RECT rc;
            GetWindowRect(hwnd, &rc);
            const int b = 6;
            bool l = pt.x < rc.left + b, r = pt.x >= rc.right - b;
            bool t = pt.y < rc.top + b, bo = pt.y >= rc.bottom - b;
            if (t && l) return HTTOPLEFT;
            if (t && r) return HTTOPRIGHT;
            if (bo && l) return HTBOTTOMLEFT;
            if (bo && r) return HTBOTTOMRIGHT;
            if (l) return HTLEFT;
            if (r) return HTRIGHT;
            if (t) return HTTOP;
            if (bo) return HTBOTTOM;
        }
        return hit;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = 1000;
        mm->ptMinTrackSize.y = 660;
        return 0;
    }
    case WM_SIZE:
        resize_web();
        return 0;
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH b = CreateSolidBrush(RGB(245, 245, 247));
        FillRect((HDC)wp, &rc, b);
        DeleteObject(b);
        return 1;
    }
    case WM_DWMCOMPOSITIONCHANGED: {
        MARGINS m = { 1, 1, 1, 1 };
        DwmExtendFrameIntoClientArea(hwnd, &m);
        return 0;
    }
    case WM_CLOSE:
        if (g_srvProc) {
            int r = MessageBoxW(hwnd, L"退出 POJIA STUDIO？\n\n本地服务会一并停止。",
                                APP_NAME_W, MB_ICONQUESTION | MB_YESNO);
            if (r != IDYES) return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        stop_server();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK SplashProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static HBRUSH bg = CreateSolidBrush(RGB(15, 15, 17));
    switch (m) {
    case WM_CTLCOLORSTATIC:
        SetTextColor((HDC)wp, RGB(238, 238, 240));
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)bg;
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(h, &rc);
        FillRect((HDC)wp, &rc, bg);
        return 1;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static HWND create_splash(HINSTANCE hInst)
{
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.lpfnWndProc = SplashProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(RGB(15, 15, 17));
        wc.lpszClassName = L"PojiaSplash";
        RegisterClassW(&wc);
        reg = true;
    }
    int w = 460, h = 200;
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    HWND s = CreateWindowExW(WS_EX_TOPMOST, L"PojiaSplash", APP_NAME_W,
                             WS_POPUP, x, y, w, h, NULL, NULL, hInst, NULL);

    HWND icon = CreateWindowExW(0, L"STATIC", NULL, WS_CHILD | WS_VISIBLE | SS_ICON,
                                32, 34, 72, 72, s, NULL, hInst, NULL);
    HICON ic = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 64, 64, LR_SHARED);
    if (!ic) ic = LoadIcon(NULL, IDI_APPLICATION);
    SendMessageW(icon, WM_SETICON, IMAGE_ICON, (LPARAM)ic);

    HWND t1 = CreateWindowExW(0, L"STATIC", L"POJIA STUDIO", WS_CHILD | WS_VISIBLE,
                              124, 40, 300, 30, s, NULL, hInst, NULL);
    HWND t2 = CreateWindowExW(0, L"STATIC", L"正在启动本地服务…", WS_CHILD | WS_VISIBLE,
                              124, 74, 300, 24, s, NULL, hInst, NULL);

    HFONT f1 = CreateFontW(-22, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HFONT f2 = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    SendMessageW(t1, WM_SETFONT, (WPARAM)f1, TRUE);
    SendMessageW(t2, WM_SETFONT, (WPARAM)f2, TRUE);


    ShowWindow(s, SW_SHOWNOACTIVATE);
    UpdateWindow(s);
    return s;
}

/* ---------------- 安装器界面 ---------------- */

static HWND g_iprog = NULL;

/* 点「开始安装」后真正干活的地方：复制本体 → 解包运行时 → 快捷方式 → 注册表 */
static void trace(const char *fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    char path[MAX_PATH], tmp[MAX_PATH];
    GetTempPathA(sizeof(tmp), tmp);
    snprintf(path, sizeof(path), "%spojia-setup.log", tmp);
    FILE *f = fopen(path, "ab");
    if (f) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        fprintf(f, "[%02d:%02d:%02d] %s\n", st.wHour, st.wMinute, st.wSecond, buf);
        fclose(f);
    }
}

static void setup_do_install(HWND w)
{
    trace("setup_do_install enter, installDir=%s exe=%s", g_installDir, g_exePath);
    HWND go = GetDlgItem(w, 2001);
    SetWindowTextW(g_iprog, L"正在解压运行时…（约 30 秒）");
    UpdateWindow(g_iprog);
    EnableWindow(go, FALSE);

    char err[1024] = { 0 };
    if (!do_install(err, sizeof(err))) {
        trace("do_install failed: %s", err);
        wchar_t we[1200];
        W(we, 1200, err);
        MessageBoxW(w, we, APP_NAME_W, MB_ICONERROR | MB_OK);
        SetWindowTextW(g_iprog, L"安装失败，可重试");
        EnableWindow(go, TRUE);
        return;
    }

    trace("do_install ok");
    SetWindowTextW(g_iprog, L"安装完成");
    if (MessageBoxW(w, L"安装完成。\n\n桌面与开始菜单已创建快捷方式。\n现在启动？",
                    APP_NAME_W, MB_ICONINFORMATION | MB_YESNO) == IDYES) {
        char target[MAX_PATH], dir[MAX_PATH];
        joinp(target, sizeof(target), g_installDir, APP_ID ".exe");
        snprintf(dir, sizeof(dir), "%s", g_installDir);
        ShellExecuteA(NULL, "open", target, NULL, dir, SW_SHOWNORMAL);
    }
    DestroyWindow(w);
}

static LRESULT CALLBACK SetupProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == 2001) {
            setup_do_install(hwnd);
            return 0;
        }
        if (LOWORD(wp) == 2002) {
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void run_installer_ui(HINSTANCE hInst)
{
    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = SetupProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"PojiaSetup";
    RegisterClassW(&wc);

    HWND w = CreateWindowExW(0, L"PojiaSetup", APP_NAME_W L" — 安装",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             CW_USEDEFAULT, CW_USEDEFAULT, 540, 300, NULL, NULL, hInst, NULL);

    wchar_t wpath[MAX_PATH];
    W(wpath, MAX_PATH, g_installDir);

    HWND t1 = CreateWindowExW(0, L"STATIC", L"安装到：", WS_CHILD | WS_VISIBLE, 20, 18, 80, 20, w, NULL, hInst, NULL);
    HWND e1 = CreateWindowExW(0, L"EDIT", wpath, WS_CHILD | WS_VISIBLE | WS_BORDER | ES_READONLY,
                              100, 15, 400, 24, w, NULL, hInst, NULL);
    HWND t2 = CreateWindowExW(0, L"STATIC",
                              L"将写入：程序本体、内嵌界面、node 运行时、11 个能力段。\r\n"
                              L"卸载：设置 → 应用 → POJIA STUDIO，或运行 --uninstall。",
                              WS_CHILD | WS_VISIBLE, 20, 52, 480, 44, w, NULL, hInst, NULL);
    g_iprog = CreateWindowExW(0, L"STATIC", L"点「开始安装」继续", WS_CHILD | WS_VISIBLE,
                              20, 104, 480, 24, w, NULL, hInst, NULL);
    HWND go = CreateWindowExW(0, L"BUTTON", L"开始安装", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                              20, 146, 130, 36, w, (HMENU)2001, hInst, NULL);
    HWND cancel = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE,
                                  160, 146, 90, 36, w, (HMENU)2002, hInst, NULL);

    HFONT fu = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    SendMessageW(t1, WM_SETFONT, (WPARAM)fu, TRUE);
    SendMessageW(t2, WM_SETFONT, (WPARAM)fu, TRUE);
    SendMessageW(e1, WM_SETFONT, (WPARAM)fu, TRUE);
    SendMessageW(g_iprog, WM_SETFONT, (WPARAM)fu, TRUE);
    SendMessageW(go, WM_SETFONT, (WPARAM)fu, TRUE);
    SendMessageW(cancel, WM_SETFONT, (WPARAM)fu, TRUE);

    ShowWindow(w, SW_SHOW);
    UpdateWindow(w);

    (void)go;
    (void)cancel;
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

/* ---------------- 入口 ---------------- */

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int)
{
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    SetProcessDPIAware();
    init_paths();

    const char *portEnv = getenv("POJIA_PORT");
    if (portEnv && atoi(portEnv) > 0) g_port = atoi(portEnv);

    int argc = 0;
    LPWSTR *argvw = CommandLineToArgvW(GetCommandLineW(), &argc);
    char arg1[128] = { 0 };
    if (argvw && argc > 1) WideCharToMultiByte(CP_ACP, 0, argvw[1], -1, arg1, sizeof(arg1), NULL, NULL);
    if (argvw) LocalFree(argvw);

    if (arg1[0] && (_stricmp(arg1, "--uninstall") == 0 || _stricmp(arg1, "/uninstall") == 0)) do_uninstall();
    if (arg1[0] && (_stricmp(arg1, "--install") == 0 || _stricmp(arg1, "/install") == 0)) {
        run_installer_ui(hInst);
        return 0;
    }

    const char *base = strrchr(g_exePath, '\\');
    base = base ? base + 1 : g_exePath;
#ifdef POJIA_DEFAULT_SETUP
    bool isSetup = true;
#else
    bool isSetup = StrStrIA(base, "setup") != NULL;
#endif
    if (isSetup) { run_installer_ui(hInst); return 0; }

    /* ---- 桌面程序 ---- */
    char err[1024] = { 0 };
    g_splash = create_splash(hInst);

    if (!ensure_payload(err, sizeof(err))) die(err);
    find_node(g_nodePath, sizeof(g_nodePath));
    if (!start_server(err, sizeof(err))) die(err);

    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = HostProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(245, 245, 247));
    wc.lpszClassName = L"PojiaHost";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 256, 256, LR_SHARED);
    RegisterClassW(&wc);

    int sw = 1360, sh = 900;
    int x = (GetSystemMetrics(SM_CXSCREEN) - sw) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - sh) / 2;
    g_hwnd = CreateWindowExW(0, L"PojiaHost", L"" APP_TITLE,
                             WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
                             x, y, sw, sh, NULL, NULL, hInst, NULL);
    if (!g_hwnd) die("无法创建窗口");

    /* 系统会因 WS_SYSMENU|WS_THICKFRAME 自动补回 WS_CAPTION，这里强制剥掉，彻底无标题栏 */
    LONG_PTR st = GetWindowLongPtrW(g_hwnd, GWL_STYLE);
    SetWindowLongPtrW(g_hwnd, GWL_STYLE, st & ~(WS_CAPTION));
    SetWindowPos(g_hwnd, NULL, 0, 0, 0, 0,
                 SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    MARGINS m = { 1, 1, 1, 1 };
    DwmExtendFrameIntoClientArea(g_hwnd, &m);
    DWORD corner = 2; /* DWMWCP_ROUND */
    DwmSetWindowAttribute(g_hwnd, 33, &corner, sizeof(corner));

    if (!init_webview(g_hwnd)) return 1;

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    stop_server();
    return 0;
}
