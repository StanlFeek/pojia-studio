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
#include <tlhelp32.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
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
#define APP_VER "1.3.12"
#define APP_BUILD 63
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
static bool g_allUsers = false;          /* 安装向导：所有用户 / 仅当前用户 */

static ICoreWebView2Controller* g_ctrl = nullptr;
static ICoreWebView2* g_web = nullptr;

// 无系统标题栏：拖动 / 双击最大化由页面通过 postMessage 通知宿主
static bool  g_dragging = false;
static POINT g_dragCursor0 = { 0, 0 };
static RECT  g_dragRect0   = { 0, 0, 0, 0 };
static void drag_begin(HWND hwnd);
static void drag_tick(HWND hwnd);
static void toggle_maximize(HWND hwnd);

/* WebView2 初始化：诊断与多级回退（实现在下方 WebView2 段） */
static const char *u8(const char *s)
{
    static char buf[4][MAX_PATH * 2];
    static int slot = 0;
    if (!s) return "";
    char *out = buf[slot++ & 3];
    wchar_t w[MAX_PATH];
    if (!MultiByteToWideChar(CP_ACP, 0, s, -1, w, MAX_PATH)) { snprintf(out, MAX_PATH * 2, "%s", s); return out; }
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, MAX_PATH * 2, NULL, NULL)) { snprintf(out, MAX_PATH * 2, "%s", s); return out; }
    return out;
}

static void wvlog(const char *fmt, ...);
static bool next_attempt(const char *why);
static void fail_webview(HRESULT hr);
static void start_env(void);
static ICoreWebView2Environment *g_env;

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

static void kill_procs_in(const char *dir);
static void rm_tree(const char *dir);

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

/* 目录可写性探测：能建目录、能落一个临时文件，才算真可写 */
static bool probe_writable_dir(const char *dir)
{
    if (!dir || !*dir) return false;
    if (!mkdirs(dir)) return false;
    char probe[MAX_PATH];
    joinp(probe, sizeof(probe), dir, ".wtest");
    HANDLE h = CreateFileA(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    DeleteFileA(probe);
    return true;
}

/* 数据目录按「本地 → 低完整性可写区 → 临时 → exe 同级」依次试，
   低权限沙箱里 %LOCALAPPDATA% 会被拒，必须能自己换地方，否则连缓存都写不进去 */
static void pick_state_dir(const char *exeDir)
{
    char cand[MAX_PATH];
    const char *loc = getenv("LOCALAPPDATA");
    const char *prof = getenv("USERPROFILE");
    const char *tmp = getenv("TEMP");
    if (!tmp || !*tmp) tmp = getenv("TMP");

    if (loc && *loc) {
        snprintf(cand, sizeof(cand), "%s\\" APP_ID, loc);
        if (probe_writable_dir(cand)) { snprintf(g_stateDir, sizeof(g_stateDir), "%s", cand); return; }
    }
    if (prof && *prof) {
        snprintf(cand, sizeof(cand), "%s\\AppData\\LocalLow\\" APP_ID, prof);
        if (probe_writable_dir(cand)) { snprintf(g_stateDir, sizeof(g_stateDir), "%s", cand); return; }
    }
    if (tmp && *tmp) {
        snprintf(cand, sizeof(cand), "%s\\" APP_ID, tmp);
        if (probe_writable_dir(cand)) { snprintf(g_stateDir, sizeof(g_stateDir), "%s", cand); return; }
    }
    snprintf(cand, sizeof(cand), "%s\\pojia-data", exeDir);
    if (probe_writable_dir(cand)) { snprintf(g_stateDir, sizeof(g_stateDir), "%s", cand); return; }
    if (loc && *loc) snprintf(g_stateDir, sizeof(g_stateDir), "%s\\" APP_ID, loc);
    else snprintf(g_stateDir, sizeof(g_stateDir), "%s\\pojia-data", exeDir);
}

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

    pick_state_dir(g_exeDir);
    if (installed) {
        joinp(g_appDir, sizeof(g_appDir), g_installDir, "app");
    } else {
        /* app 目录：默认解到 %LOCALAPPDATA%\POJIA-STUDIO\app。
           以前优先 exe 同级，结果从桌面双击运行时会在桌面上解出 app\（runtime\、
           public\、payloads\ 全在那儿），桌面被塞一堆目录。只有放了 portable.flag
           的免安装版（或 state 目录不可写）才解到 exe 旁边。 */
        char flag[MAX_PATH];
        joinp(flag, sizeof(flag), g_exeDir, "portable.flag");
        char probe[MAX_PATH];
        joinp(probe, sizeof(probe), g_exeDir, ".wtest");
        bool portable_ok = false;
        HANDLE h = CreateFileA(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
        if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); DeleteFileA(probe); portable_ok = true; }
        if (file_exists(flag) && portable_ok) joinp(g_appDir, sizeof(g_appDir), g_exeDir, "app");
        else if (probe_writable_dir(g_stateDir)) snprintf(g_appDir, sizeof(g_appDir), "%s\\app", g_stateDir);
        else joinp(g_appDir, sizeof(g_appDir), g_exeDir, "app");
        wvlog("app dir = %s (portable.flag=%d exe_ok=%d)", u8(g_appDir), (int)file_exists(flag), (int)portable_ok);
    }
}

/* ---------------- 低权限沙箱自愈 ---------------- */

/* 取当前进程的完整性级别（0x1000 低 / 0x2000 中 / 0x3000 高）。失败返回 0。 */
static DWORD proc_integrity()
{
    HANDLE tok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return 0;
    DWORD sz = 0, il = 0;
    GetTokenInformation(tok, TokenIntegrityLevel, NULL, 0, &sz);
    if (sz) {
        TOKEN_MANDATORY_LABEL *tml = (TOKEN_MANDATORY_LABEL *)malloc(sz);
        if (tml) {
            if (GetTokenInformation(tok, TokenIntegrityLevel, tml, sz, &sz)) {
                PSID sid = (PSID)tml->Label.Sid;
                DWORD cnt = *GetSidSubAuthorityCount(sid);
                if (cnt) il = *GetSidSubAuthority(sid, cnt - 1);
            }
            free(tml);
        }
    }
    CloseHandle(tok);
    return il;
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

static bool extract_payload(const char *targetIn, char *err, size_t errcap)
{
    char target[MAX_PATH];
    snprintf(target, sizeof(target), "%s", targetIn);
    HRSRC res = FindResourceA(NULL, MAKEINTRESOURCEA(IDR_PAYLOAD), (LPCSTR)RT_RCDATA);
    if (!res) { snprintf(err, errcap, "安装包损坏：找不到内嵌资源"); return false; }
    DWORD sz = SizeofResource(NULL, res);
    HGLOBAL hg = LoadResource(NULL, res);
    void *data = hg ? LockResource(hg) : NULL;
    if (!data || !sz) { snprintf(err, errcap, "安装包损坏：资源为空"); return false; }

    /* 缓存目录也要能换地方：低权限沙箱、被杀软锁文件、磁盘满，任何一种都不该让程序打不开 */
    char cabDir[MAX_PATH], cabPath[MAX_PATH];
    char tried[MAX_PATH * 2];
    tried[0] = 0;
    bool got_cab = false;
    const char *loc2 = getenv("LOCALAPPDATA");
    const char *prof2 = getenv("USERPROFILE");
    const char *tmp2 = getenv("TEMP");
    if (!tmp2 || !*tmp2) tmp2 = getenv("TMP");
    for (int pass = 0; pass < 4 && !got_cab; pass++) {
        cabDir[0] = 0;
        if (pass == 0) snprintf(cabDir, sizeof(cabDir), "%s\\cache", g_stateDir);
        else if (pass == 1 && prof2 && *prof2) snprintf(cabDir, sizeof(cabDir), "%s\\AppData\\LocalLow\\" APP_ID "\\cache", prof2);
        else if (pass == 2 && tmp2 && *tmp2) snprintf(cabDir, sizeof(cabDir), "%s\\" APP_ID "\\cache", tmp2);
        else if (pass == 3) snprintf(cabDir, sizeof(cabDir), "%s\\pojia-cache", g_exeDir);
        if (!cabDir[0]) continue;
        if (!mkdirs(cabDir)) { continue; }
        joinp(cabPath, sizeof(cabPath), cabDir, "payload.cab");
        if (file_size(cabPath) == (long)sz) { got_cab = true; break; }
        HANDLE h = CreateFileA(cabPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            size_t tl = strlen(tried);
            snprintf(tried + tl, sizeof(tried) - tl, "%s%s(错误 %lu)", tl ? "；" : "", cabDir, GetLastError());
            continue;
        }
        bool ok = write_all(h, (const char *)data, sz);
        CloseHandle(h);
        if (ok && file_size(cabPath) == (long)sz) { got_cab = true; break; }
        size_t tl2 = strlen(tried);
        snprintf(tried + tl2, sizeof(tried) - tl2, "%s%s(写入不完整)", tl2 ? "；" : "", cabDir);
    }
    if (!got_cab) {
        snprintf(err, errcap, "无法写入缓存，试过：%s。可把程序放到桌面或下载目录再运行。", tried[0] ? tried : "所有候选目录");
        return false;
    }
    wvlog("cache=%s", u8(cabPath));

    /* expand.exe 不会覆盖已存在的文件，退出码 1（"已有同名文件"）会让升级直接失败。
       所以解包前先清掉目标目录；清不掉（占用/只读）时再退回原地解包。 */
    kill_procs_in(target);
    if (dir_exists(target)) rm_tree(target);
    if (dir_exists(target)) {
        /* 仍有进程占用（例如上次异常退出留下的 node.exe）：再杀一轮并重试 */
        Sleep(250);
        kill_procs_in(target);
        rm_tree(target);
    }
    if (dir_exists(target)) {
        snprintf(err, errcap, "旧版本目录被占用，请先关闭正在运行的 POJIA STUDIO 再启动（%s）", target);
        return false;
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
    // 低完整性进程写不动用户目录：把事实告诉本地服务，界面就能直接给出人话提示。
    if (proc_integrity() == 0x1000) SetEnvironmentVariableA("POJIA_LOW_IL", "1");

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

/* 安装进度回调：pct = -1 表示只写日志行 */
typedef void (*ProgFn)(int pct, const wchar_t *text);
static ProgFn g_prog = NULL;
static void progSet(int pct, const wchar_t *text) { if (g_prog) g_prog(pct, text); }

static bool is_admin()
{
    BOOL ok = FALSE;
    PSID grp = NULL;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &grp)) {
        CheckTokenMembership(NULL, grp, &ok);
        FreeSid(grp);
    }
    return ok == TRUE;
}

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

static void reg_write(HKEY root, const char *name, const char *value)
{
    HKEY k;
    if (RegCreateKeyExA(root,
                        "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_ID,
                        0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS)
        return;
    RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)value, (DWORD)strlen(value) + 1);
    RegCloseKey(k);
}

static bool do_install(char *err, size_t errcap)
{
    progSet(8, L"正在创建安装目录…");
    progSet(-1, L"  创建安装目录");
    if (!mkdirs(g_installDir)) { snprintf(err, errcap, "无法创建安装目录：%s", g_installDir); return false; }

    char targetExe[MAX_PATH];
    joinp(targetExe, sizeof(targetExe), g_installDir, APP_ID ".exe");
    progSet(16, L"正在释放主程序…");
    progSet(-1, L"  释放主程序 POJIA-STUDIO.exe");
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
    progSet(28, L"正在解压运行时（node.exe 与界面资源，约 96 MB）…");
    progSet(-1, L"  调用 expand.exe 解压内嵌 payload.cab");
    if (!ensure_payload(err, errcap)) return false;
    progSet(80, L"运行时解压完成");
    progSet(-1, L"  运行时与界面资源已就位");

    char smDir[MAX_PATH], deskDir[MAX_PATH], link[MAX_PATH];
    int smCsidl = g_allUsers ? CSIDL_COMMON_PROGRAMS : CSIDL_PROGRAMS;
    int deskCsidl = g_allUsers ? CSIDL_COMMON_DESKTOPDIRECTORY : CSIDL_DESKTOPDIRECTORY;
    progSet(86, L"正在创建快捷方式…");
    if (SHGetFolderPathA(NULL, smCsidl, NULL, 0, smDir) == S_OK) {
        joinp(link, sizeof(link), smDir, APP_NAME ".lnk");
        make_shortcut(link, targetExe, g_installDir, APP_NAME " — 一键破甲");
        progSet(-1, L"  开始菜单快捷方式已创建");
    }
    if (SHGetFolderPathA(NULL, deskCsidl, NULL, 0, deskDir) == S_OK) {
        joinp(link, sizeof(link), deskDir, APP_NAME ".lnk");
        make_shortcut(link, targetExe, g_installDir, APP_NAME " — 一键破甲");
        progSet(-1, L"  桌面快捷方式已创建");
    }

    progSet(94, L"正在写入注册表…");
    HKEY root = g_allUsers ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    char uninst[MAX_PATH], icon[MAX_PATH], sizeBuf[32];
    snprintf(uninst, sizeof(uninst), "\"%s\" --uninstall", targetExe);
    snprintf(icon, sizeof(icon), "%s,0", targetExe);
    snprintf(sizeBuf, sizeof(sizeBuf), "%lu", (unsigned long)file_size(targetExe) / 1024);
    reg_write(root, "DisplayName", APP_NAME " — 一键破甲");
    reg_write(root, "DisplayVersion", APP_VER);
    reg_write(root, "Publisher", APP_PUB);
    reg_write(root, "DisplayIcon", icon);
    reg_write(root, "InstallLocation", g_installDir);
    reg_write(root, "UninstallString", uninst);
    reg_write(root, "QuietUninstallString", uninst);
    reg_write(root, "URLInfoAbout", APP_URL);
    reg_write(root, "EstimatedSize", sizeBuf);
    reg_write(root, "NoModify", "1");
    reg_write(root, "NoRepair", "1");
    progSet(-1, L"  卸载项已登记（设置 → 应用）");
    progSet(100, L"安装完成");
    return true;
}

static void do_uninstall()
{
    char smDir[MAX_PATH], deskDir[MAX_PATH], link[MAX_PATH];
    const int smCs[2] = { CSIDL_PROGRAMS, CSIDL_COMMON_PROGRAMS };
    const int deskCs[2] = { CSIDL_DESKTOPDIRECTORY, CSIDL_COMMON_DESKTOPDIRECTORY };
    for (int i = 0; i < 2; ++i) {
        if (SHGetFolderPathA(NULL, smCs[i], NULL, 0, smDir) == S_OK) {
            joinp(link, sizeof(link), smDir, APP_NAME ".lnk");
            DeleteFileA(link);
        }
        if (SHGetFolderPathA(NULL, deskCs[i], NULL, 0, deskDir) == S_OK) {
            joinp(link, sizeof(link), deskDir, APP_NAME ".lnk");
            DeleteFileA(link);
        }
    }
    RegDeleteTreeA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_ID);
    RegDeleteTreeA(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_ID);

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

/* 页面里 target=_blank / window.open 的链接：交给系统默认浏览器打开，
   否则 WebView2 会建一个从属本进程的弹窗，主程序一退它就跟着消失。 */
struct NewWinHandler : public ICoreWebView2NewWindowRequestedEventHandler {
    ULONG ref = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void **ppv) override
    {
        if (!ppv) return E_POINTER;
        *ppv = this; AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --ref; if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *args) override
    {
        if (args) {
            LPWSTR uri = NULL;
            if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
                ShellExecuteW(NULL, L"open", uri, NULL, NULL, SW_SHOWNORMAL);
                CoTaskMemFree(uri);
            }
            args->put_Handled(TRUE);
        }
        return S_OK;
    }
};

static void resize_web()
{
    if (!g_ctrl || !g_hwnd) return;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    g_ctrl->put_Bounds(rc);
}

struct WebMsgHandler : public ICoreWebView2WebMessageReceivedEventHandler {
    ULONG ref = 1;
    HWND  hwnd = nullptr;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void **ppv) override
    {
        if (!ppv) return E_POINTER;
        *ppv = this; AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --ref; if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *,
                                     ICoreWebView2WebMessageReceivedEventArgs *args) override
    {
        if (!args) return S_OK;
        LPWSTR m = NULL;
        if (SUCCEEDED(args->get_WebMessageAsJson(&m)) && m) {
            if (wcscmp(m, L"\"pojia-drag\"") == 0) drag_begin(hwnd);
            else if (wcscmp(m, L"\"pojia-max\"") == 0)  toggle_maximize(hwnd);
            else if (wcscmp(m, L"\"pojia-min\"") == 0)  ShowWindow(hwnd, SW_MINIMIZE);
            else if (wcscmp(m, L"\"pojia-close\"") == 0) PostMessageW(hwnd, WM_CLOSE, 0, 0);
            CoTaskMemFree(m);
        }
        return S_OK;
    }
};

HRESULT STDMETHODCALLTYPE CtrlHandler::Invoke(HRESULT hr, ICoreWebView2Controller *ctrl)
{
    if (FAILED(hr) || !ctrl) {
        wvlog("CreateCoreWebView2Controller failed: hr=0x%08lX", (unsigned long)hr);
        if (g_env) { g_env->Release(); g_env = nullptr; }
        if (next_attempt("controller creation failed")) { start_env(); return S_OK; }
        fail_webview(hr);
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

    {
        EventRegistrationToken tok;
        g_web->add_NewWindowRequested(new NewWinHandler(), &tok);
        WebMsgHandler *wm = new WebMsgHandler();
        wm->hwnd = g_hwnd;
        EventRegistrationToken tok2;
        g_web->add_WebMessageReceived(wm, &tok2);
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


/* ---- WebView2 初始化：诊断日志 + 多级回退 ---- */

static int g_wvTry = 0;                     /* 0 正常目录 / 1 清空重建 / 2 TEMP 独立目录 */
static bool g_wvExplicitRuntime = false;    /* 是否已改用显式运行时目录 */
static wchar_t g_wvUdf[MAX_PATH] = {0};
static char g_wvUdfA[MAX_PATH] = {0};
static char g_wvLogPath[MAX_PATH] = {0};
static wchar_t g_wvLogPathW[MAX_PATH] = {0};

static void wvlog(const char *fmt, ...)
{
    if (!g_wvLogPath[0]) snprintf(g_wvLogPath, sizeof(g_wvLogPath), "%s\\webview.log", g_stateDir);
    if (!g_wvLogPathW[0]) W(g_wvLogPathW, MAX_PATH, g_wvLogPath);
    FILE *f = fopen(g_wvLogPath, "ab");
    if (!f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(f, "[%04d-%02d-%02d %02d:%02d:%02d] ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

/* 选一个真的能写的日志位置：先 state 目录，再 %TEMP%，最后 exe 目录。
   沙箱里 state 目录常常写不进去，日志就此消失，排查时什么都看不到。 */
static void wvlog_open()
{
    const char *tmp = getenv("TEMP");
    if (!tmp) tmp = getenv("TMP");
    if (!tmp) tmp = ".";
    const char *up = getenv("USERPROFILE");

    char cand[4][MAX_PATH];
    snprintf(cand[0], MAX_PATH, "%s\\webview.log", g_stateDir);
    if (up) snprintf(cand[1], MAX_PATH, "%s\\AppData\\LocalLow\\POJIA-STUDIO-host\\webview.log", up);
    else cand[1][0] = 0;
    snprintf(cand[2], MAX_PATH, "%s\\POJIA-STUDIO-host\\webview.log", tmp);
    snprintf(cand[3], MAX_PATH, "%s\\webview.log", g_exeDir);

    g_wvLogPath[0] = 0;
    g_wvLogPathW[0] = 0;
    for (int i = 0; i < 4; i++) {
        if (!cand[i][0]) continue;
        char dir[MAX_PATH];
        snprintf(dir, sizeof(dir), "%s", cand[i]);
        char *s = strrchr(dir, '\\');
        if (s) { *s = 0; mkdirs(dir); }
        FILE *f = fopen(cand[i], "ab");
        if (!f) continue;
        fclose(f);
        snprintf(g_wvLogPath, sizeof(g_wvLogPath), "%s", cand[i]);
        W(g_wvLogPathW, MAX_PATH, g_wvLogPath);
        return;
    }
}

static bool dir_writable(const char *dir)
{
    if (!dir || !dir[0]) return false;
    if (!mkdirs(dir)) return false;
    char probe[MAX_PATH];
    joinp(probe, sizeof(probe), dir, ".wv-probe");
    HANDLE h = CreateFileA(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    WriteFile(h, "1", 1, &wrote, NULL);
    CloseHandle(h);
    DeleteFileA(probe);
    return true;
}

static void kill_procs_in(const char *dir)
{
    size_t dl = strlen(dir);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    DWORD me = GetCurrentProcessId();
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == me || pe.th32ProcessID == 0) continue;
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE,
                                   FALSE, pe.th32ProcessID);
            if (!h) continue;
            wchar_t wid[MAX_PATH * 2];
            DWORD n = MAX_PATH * 2;
            if (QueryFullProcessImageNameW(h, 0, wid, &n)) {
                char path[MAX_PATH * 2];
                WideCharToMultiByte(CP_ACP, 0, wid, -1, path, sizeof(path), NULL, NULL);
                if (_strnicmp(path, dir, dl) == 0 &&
                    (path[dl] == '\\' || path[dl] == '/')) {
                    TerminateProcess(h, 1);
                    wvlog("killed %s (pid %lu) holding %s", path, (unsigned long)pe.th32ProcessID, dir);
                }
            }
            CloseHandle(h);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

static void rm_tree(const char *dir)
{
    if (!dir || !dir[0]) return;
    char from[MAX_PATH + 2];
    size_t n = strlen(dir);
    if (n + 2 > sizeof(from)) return;
    memcpy(from, dir, n);
    from[n] = 0;
    from[n + 1] = 0;
    SHFILEOPSTRUCTA op;
    memset(&op, 0, sizeof(op));
    op.wFunc = FO_DELETE;
    op.pFrom = from;
    op.fFlags = FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR;
    SHFileOperationA(&op);
}

/* 找出已安装的 WebView2 运行时目录（Evergreen）。找不到返回 false。 */
static bool find_runtime_dir(wchar_t *out, int cap)
{
    const char *roots[] = {
        "C:\\Program Files (x86)\\Microsoft\\EdgeWebView\\Application",
        "C:\\Program Files\\Microsoft\\EdgeWebView\\Application"
    };
    char best[MAX_PATH] = {0};
    char bestName[64] = {0};
    for (int i = 0; i < 2; i++) {
        char pat[MAX_PATH];
        snprintf(pat, sizeof(pat), "%s\\*", roots[i]);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pat, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (fd.cFileName[0] < '0' || fd.cFileName[0] > '9') continue;
            char exe[MAX_PATH];
            snprintf(exe, sizeof(exe), "%s\\%s\\msedgewebview2.exe", roots[i], fd.cFileName);
            if (!file_exists(exe)) continue;
            if (strcmp(fd.cFileName, bestName) > 0) {
                snprintf(bestName, sizeof(bestName), "%s", fd.cFileName);
                snprintf(best, sizeof(best), "%s\\%s", roots[i], fd.cFileName);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (!best[0]) return false;
    W(out, (size_t)cap, best);
    return true;
}

static void pick_udf(void)
{
    char udf[MAX_PATH] = {0};
    const char *tmp = getenv("TEMP");
    if (!tmp) tmp = getenv("TMP");
    if (!tmp) tmp = ".";

    if (g_wvTry == 0) {
        snprintf(udf, sizeof(udf), "%s\\webview", g_stateDir);
    } else if (g_wvTry == 1) {
        /* 上一次初始化留下的配置目录可能被写坏或被别的实例占用，清掉重来 */
        snprintf(udf, sizeof(udf), "%s\\webview", g_stateDir);
        rm_tree(udf);
    } else {
        /* 受限环境（低权限沙箱）里只有 AppData\LocalLow 一定可写，
           配置目录落在不可写的位置会让 WebView2 报 0x8000FFFF。 */
        const char *up = getenv("USERPROFILE");
        char a[MAX_PATH] = {0}, b[MAX_PATH] = {0};
        if (up) snprintf(a, sizeof(a), "%s\\AppData\\LocalLow\\POJIA-STUDIO\\webview", up);
        snprintf(b, sizeof(b), "%s\\POJIA-STUDIO\\webview-%lu", tmp, (unsigned long)GetCurrentProcessId());
        if (a[0] && dir_writable(a)) snprintf(udf, sizeof(udf), "%s", a);
        else snprintf(udf, sizeof(udf), "%s", b);
    }

    if (!dir_writable(udf)) {
        wvlog("user data folder not writable: %s", u8(udf));
        const char *up = getenv("USERPROFILE");
        char a[MAX_PATH] = {0};
        if (up) snprintf(a, sizeof(a), "%s\\AppData\\LocalLow\\POJIA-STUDIO\\webview", up);
        if (a[0] && dir_writable(a)) snprintf(udf, sizeof(udf), "%s", a);
        else snprintf(udf, sizeof(udf), "%s\\POJIA-STUDIO\\webview-%lu", tmp, (unsigned long)GetCurrentProcessId());
        dir_writable(udf);
    }
    snprintf(g_wvUdfA, sizeof(g_wvUdfA), "%s", udf);
    W(g_wvUdf, MAX_PATH, udf);
    wvlog("attempt %d: user data folder = %s", g_wvTry, u8(udf));
}

static bool next_attempt(const char *why)
{
    if (!g_wvExplicitRuntime) {
        g_wvExplicitRuntime = true;
        wvlog("%s -> retry with explicit runtime folder", why);
        return true;
    }
    if (g_wvTry < 2) {
        g_wvTry++;
        wvlog("%s -> retry with attempt %d", why, g_wvTry);
        return true;
    }
    return false;
}

static void fail_webview(HRESULT hr)
{
    wchar_t rtDir[MAX_PATH] = {0};
    bool hasRt = find_runtime_dir(rtDir, MAX_PATH);
    wvlog("all attempts failed: hr=0x%08lX runtime=%s", (unsigned long)hr, hasRt ? "found" : "missing");

    /* 本地服务先留着：用户可以点「重试」，也可以手动用浏览器打开下面的地址 */
    wchar_t msg[1400];
    DWORD il = proc_integrity();
    swprintf(msg, 1400,
        L"内嵌内核初始化失败（WebView2），已自动换 4 种配置重试。\n\n"
        L"错误码：0x%08lX\n"
        L"配置目录：%ls\n"
        L"日志：%ls\n"
        L"运行时：%ls\n"
        L"进程权限：0x%lX（0x2000 为正常）\n\n"
        L"「重试」再初始化一次（杀软扫描、开机占满 CPU 时常是暂时的）；\n"
        L"「取消」退出。若反复失败，可先用浏览器打开 http://127.0.0.1:%d/ ，\n"
        L"并把上面的日志文件发给作者。%ls",
        (unsigned long)hr, g_wvUdf, g_wvLogPathW,
        hasRt ? rtDir : L"未在 Program Files 下找到", (unsigned long)il, g_port,
        il && il < SECURITY_MANDATORY_MEDIUM_RID
            ? L"\n\n当前进程运行在低权限沙箱中，请把程序复制到桌面或下载目录后再运行。"
            : L"");

    if (MessageBoxW(NULL, msg, APP_NAME_W, MB_RETRYCANCEL | MB_ICONERROR) == IDRETRY) {
        wvlog("user chose retry");
        g_wvTry = 0;
        g_wvExplicitRuntime = false;
        if (g_env) { g_env->Release(); g_env = nullptr; }
        start_env();
        return;
    }
    wvlog("user cancelled, exiting");
    stop_server();
    ExitProcess(1);
}

static void start_env(void)
{
    pick_udf();
    wchar_t broDir[MAX_PATH] = {0};
    bool useBro = g_wvExplicitRuntime && find_runtime_dir(broDir, MAX_PATH);
    HRESULT hr = g_pCreateEnv(useBro ? broDir : NULL, g_wvUdf, nullptr, new EnvHandler());
    wvlog("CreateCoreWebView2EnvironmentWithOptions(browserDir=%s, udf=%s) -> 0x%08lX",
          useBro ? "explicit" : "null", u8(g_wvUdfA), (unsigned long)hr);
    if (FAILED(hr)) {
        if (next_attempt("environment creation failed")) { start_env(); return; }
        fail_webview(hr);
    }
}

HRESULT STDMETHODCALLTYPE EnvHandler::Invoke(HRESULT hr, ICoreWebView2Environment *env)
{
    if (FAILED(hr) || !env) {
        wvlog("environment callback failed: hr=0x%08lX", (unsigned long)hr);
        if (next_attempt("environment callback failed")) { start_env(); return S_OK; }
        fail_webview(hr);
        return S_OK;
    }
    wvlog("environment ready");
    if (g_env) { g_env->Release(); g_env = nullptr; }
    g_env = env;
    if (g_env) g_env->AddRef();
    env->CreateCoreWebView2Controller(g_hwnd, new CtrlHandler());
    return S_OK;
}
static bool init_webview(HWND hwnd)
{
    (void)hwnd;
    snprintf(g_wvLogPath, sizeof(g_wvLogPath), "%s\\webview.log", g_stateDir);
    W(g_wvLogPathW, MAX_PATH, g_wvLogPath);
    wvlog_open();
    wvlog("---- start ----");
    wvlog("exe=%s", u8(g_exePath));
    wvlog("state=%s app=%s", u8(g_stateDir), u8(g_appDir));
    wvlog("integrity=0x%lX (0x1000=low sandbox, 0x2000=normal)", (unsigned long)proc_integrity());
    {
        wchar_t rt[MAX_PATH] = {0};
        wvlog("runtime=%s", find_runtime_dir(rt, MAX_PATH) ? "found" : "missing");
    }

    /* 先找 exe 同级，再找 app\ 目录 */
    char dll[MAX_PATH];
    joinp(dll, sizeof(dll), g_exeDir, "WebView2Loader.dll");
    if (!file_exists(dll)) joinp(dll, sizeof(dll), g_appDir, "WebView2Loader.dll");
    if (!file_exists(dll)) {
        wvlog("WebView2Loader.dll missing (looked in exe dir and app dir)");
        die("缺少 WebView2Loader.dll（随程序分发的文件丢失）。");
        return false;
    }
    HMODULE h = LoadLibraryA(dll);
    if (!h) { wvlog("LoadLibrary failed: %s err=%lu", u8(dll), (unsigned long)GetLastError()); die("无法加载 WebView2Loader.dll"); return false; }
    g_pCreateEnv = (PFN_CreateEnv)GetProcAddress(h, "CreateCoreWebView2EnvironmentWithOptions");
    if (!g_pCreateEnv) { wvlog("export missing in %s", u8(dll)); die("WebView2Loader.dll 版本不匹配"); return false; }
    wvlog("loader=%s", u8(dll));

    start_env();
    return true;
}


/* ---------------- 窗口 ---------------- */

static void drag_begin(HWND hwnd)
{
    if (!hwnd || IsZoomed(hwnd)) return;
    GetCursorPos(&g_dragCursor0);
    GetWindowRect(hwnd, &g_dragRect0);
    g_dragging = true;
    SetTimer(hwnd, 7, 12, NULL);
}

static void drag_tick(HWND hwnd)
{
    if (!g_dragging) { KillTimer(hwnd, 7); return; }
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        g_dragging = false;
        KillTimer(hwnd, 7);
        return;
    }
    POINT p;
    GetCursorPos(&p);
    SetWindowPos(hwnd, NULL,
                 g_dragRect0.left + (p.x - g_dragCursor0.x),
                 g_dragRect0.top  + (p.y - g_dragCursor0.y),
                 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void toggle_maximize(HWND hwnd)
{
    if (!hwnd) return;
    ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
}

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
    case WM_TIMER:
        if (wp == 7) { drag_tick(hwnd); return 0; }
        break;
    case WM_CLOSE:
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
    case WM_CTLCOLORSTATIC: {
        HWND c = (HWND)lp;
        int id = GetDlgCtrlID(c);
        SetTextColor((HDC)wp, id == 2002 ? RGB(150, 150, 158) : RGB(242, 242, 245));
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)bg;
    }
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

    /* 内容整块居中：56px 图标 + 标题 + 副标题，上下留白相等 */
    const int isz = 56;
    const int blockTop = 40;
    HWND icon = CreateWindowExW(0, L"STATIC", NULL, WS_CHILD | WS_VISIBLE | SS_ICON,
                                (w - isz) / 2, blockTop, isz, isz, s, NULL, hInst, NULL);
    HICON ic = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 56, 56, LR_SHARED);
    if (!ic) ic = LoadIcon(NULL, IDI_APPLICATION);
    SendMessageW(icon, 0x0170 /* STM_SETICON */, (WPARAM)ic, 0);

    HWND t1 = CreateWindowExW(0, L"STATIC", L"POJIA STUDIO",
                              WS_CHILD | WS_VISIBLE | SS_CENTER,
                              0, blockTop + isz + 10, w, 30, s, (HMENU)(INT_PTR)2001, hInst, NULL);
    HWND t2 = CreateWindowExW(0, L"STATIC", L"正在启动本地服务…",
                              WS_CHILD | WS_VISIBLE | SS_CENTER,
                              0, blockTop + isz + 42, w, 24, s, (HMENU)(INT_PTR)2002, hInst, NULL);

    HFONT f1 = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HFONT f2 = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    SendMessageW(t1, WM_SETFONT, (WPARAM)f1, TRUE);
    SendMessageW(t2, WM_SETFONT, (WPARAM)f2, TRUE);


    ShowWindow(s, SW_SHOWNOACTIVATE);
    UpdateWindow(s);
    return s;
}

/* ---------------- 安装器界面 ---------------- */

/* ==========================================================================
   安装向导：仿 NSIS / MUI2 四页向导（参照 ARTEX-Setup 的版式）
   页 0 安装选项  →  页 1 选定安装位置  →  页 2 正在安装  →  页 3 完成
   ========================================================================== */

#define WIZ_W        505
#define WIZ_H        372
#define HEAD_H       58
#define FOOT_H       46
#define PAD          18

#define ID_TITLE     1001
#define ID_SUB       1002
#define ID_BODY0     1100
#define ID_BTN_BACK  3001
#define ID_BTN_NEXT  3002
#define ID_BTN_CANC  3003
#define ID_DIR_EDIT  3101
#define ID_DIR_BROW  3102
#define ID_BAR       3103
#define ID_STATUS    3104
#define ID_DET_BTN   3105
#define ID_DETAIL    3106
#define ID_RUN_CHK   3107
#define ID_RUN_CHK2  3108
#define WM_WIZ_STAGE (WM_APP + 11)
#define WM_WIZ_LOG   (WM_APP + 12)
#define WM_WIZ_DONE  (WM_APP + 13)

static HWND g_wiz = NULL;
static HWND g_hTitle = NULL, g_hSub = NULL;
static HWND g_hBack = NULL, g_hNext = NULL, g_hCanc = NULL;
static HWND g_hDirEdit = NULL, g_hBar = NULL, g_hStatus = NULL;
static HWND g_hDetBtn = NULL, g_hDetail = NULL, g_hRunChk = NULL;
static HWND g_page[24];
static int  g_pageN = 0;
static int  g_curPage = 0;
static bool g_installing = false;
static bool g_installOK = false;
static bool g_detailsOpen = false;
static char g_dirBuf[MAX_PATH];
static char g_errBuf[1024];
static wchar_t g_stage[256];
static wchar_t g_log[8192];
static HFONT g_fTitle = NULL, g_fSub = NULL, g_fBody = NULL, g_fSmall = NULL;
static HBRUSH g_brWhite = NULL, g_brGray = NULL;
static HICON g_hIconBig = NULL;
static HANDLE g_job = NULL;
static RECT g_barRect;
static int  g_pct = 0;
static bool g_showBar = false;
static bool g_cancelReq = false;

#ifndef POJIA_INSTALL_BYTES
#define POJIA_INSTALL_BYTES (150u * 1024u * 1024u)
#endif

static void wizStage(int pct, const wchar_t *text);

/* ---------- 小工具 ---------- */

static HWND mkCtl(const wchar_t *cls, const wchar_t *text, DWORD style,
                  int x, int y, int w, int h, int id, HFONT f)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                             x, y, w, h, g_wiz, (HMENU)(INT_PTR)id, NULL, NULL);
    if (c && f) SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
    if (c && g_pageN < (int)(sizeof(g_page) / sizeof(g_page[0]))) g_page[g_pageN++] = c;
    return c;
}

static void wizClearPage()
{
    g_showBar = false;
    for (int i = 0; i < g_pageN; ++i) if (g_page[i]) DestroyWindow(g_page[i]);
    g_pageN = 0;
    g_hDirEdit = g_hBar = g_hStatus = g_hDetBtn = g_hDetail = g_hRunChk = NULL;
}

static void wizTitle(const wchar_t *title, const wchar_t *sub)
{
    SetWindowTextW(g_hTitle, title);
    SetWindowTextW(g_hSub, sub);
}

static void wizFooterLabels(const wchar_t *next, bool nextOn, const wchar_t *back, bool backOn,
                            const wchar_t *cancel, bool cancelOn)
{
    SetWindowTextW(g_hNext, next);
    SetWindowTextW(g_hBack, back);
    SetWindowTextW(g_hCanc, cancel);
    EnableWindow(g_hNext, nextOn);
    EnableWindow(g_hBack, backOn);
    EnableWindow(g_hCanc, cancelOn);
    ShowWindow(g_hCanc, cancelOn ? SW_SHOW : SW_HIDE);
    SetFocus(g_hNext);
}

static void humanSize(unsigned long long b, wchar_t *out, size_t cap)
{
    if (b >= 1024ull * 1024ull * 1024ull)
        swprintf(out, cap, L"%.1f GB", (double)b / (1024.0 * 1024.0 * 1024.0));
    else
        swprintf(out, cap, L"%.1f MB", (double)b / (1024.0 * 1024.0));
}

static unsigned long long free_space(const char *path)
{
    char root[MAX_PATH];
    snprintf(root, sizeof(root), "%s", path);
    char *p = strchr(root, '\\');
    if (p) *(p + 1) = 0;
    ULARGE_INTEGER avail;
    avail.QuadPart = 0;
    if (!GetDiskFreeSpaceExA(root, &avail, NULL, NULL)) return 0;
    return (unsigned long long)avail.QuadPart;
}

static const wchar_t *user_name_w()
{
    static wchar_t w[128];
    DWORD n = 128;
    if (!GetUserNameW(w, &n) || !w[0]) wcscpy(w, L"当前用户");
    return w;
}

static void preset_dirs()
{
    const char *local = getenv("LOCALAPPDATA");
    if (!local) local = getenv("USERPROFILE");
    if (!local) local = ".";
    if (g_allUsers) {
        const char *pf = getenv("ProgramW6432");
        if (!pf || !pf[0]) pf = getenv("ProgramFiles");
        if (!pf || !pf[0]) pf = "C:\\Program Files";
        snprintf(g_dirBuf, sizeof(g_dirBuf), "%s\\" APP_ID, pf);
    } else {
        snprintf(g_dirBuf, sizeof(g_dirBuf), "%s\\Programs\\" APP_ID, local);
    }
}

/* ---------- 页 0：安装选项 ---------- */

static void wizPage0()
{
    const wchar_t *wun = user_name_w();

    wizClearPage();
    wizTitle(L"安装选项", L"为哪位用户安装该应用？");

    mkCtl(L"STATIC", L"请选择为当前用户还是所有用户安装该软件。", 0, PAD, 84, 440, 20, ID_BODY0, g_fBody);

    HWND r1 = mkCtl(L"BUTTON", L"为使用这台电脑的任何人安装（所有用户）", BS_AUTORADIOBUTTON | WS_GROUP,
                    34, 122, 420, 22, 1201, g_fBody);
    wchar_t rt[160];
    swprintf(rt, 160, L"仅为我安装（%ls）", wun);
    HWND r2 = mkCtl(L"BUTTON", rt, BS_AUTORADIOBUTTON, 34, 150, 420, 22, 1202, g_fBody);
    SendMessageW(g_allUsers ? r1 : r2, BM_SETCHECK, BST_CHECKED, 0);

    const char *local = getenv("LOCALAPPDATA");
    if (!local) local = ".";
    char probe[MAX_PATH], note[600];
    snprintf(probe, sizeof(probe), "%s\\Programs\\" APP_ID, local);
    if (file_exists(probe)) {
        char mk[MAX_PATH];
        joinp(mk, sizeof(mk), probe, "install.marker");
        if (file_exists(mk))
            snprintf(note, sizeof(note),
                     "已经存在一个安装到当前用户的安装（%s）。\r\n继续将覆盖该安装。", probe);
        else
            snprintf(note, sizeof(note), "目标文件夹：%s", probe);
    } else {
        snprintf(note, sizeof(note), "目标文件夹：%s", probe);
    }
    wchar_t wnote[700];
    W(wnote, 700, note);
    mkCtl(L"STATIC", wnote, 0, PAD, 214, 450, 44, 1203, g_fSmall);

    wizFooterLabels(L"下一步(N) >", true, L"< 上一步(P)", false, L"取消(C)", true);
}

/* ---------- 页 1：选定安装位置 ---------- */

static void wizPage1()
{
    wizClearPage();
    wizTitle(L"选定安装位置", L"选定 " APP_NAME " 要安装的文件夹。");

    mkCtl(L"STATIC",
          L"Setup 将安装 " APP_NAME L" 在下列文件夹。要安装到不同文件夹，单击 [浏览(B)...] 并选择其他的文件夹。",
          0, PAD, 74, 452, 54, ID_BODY0, g_fBody);

    mkCtl(L"BUTTON", L"目标文件夹", BS_GROUPBOX, PAD, 136, 450, 74, 1301, g_fBody);

    wchar_t wdir[MAX_PATH];
    W(wdir, MAX_PATH, g_dirBuf);
    g_hDirEdit = mkCtl(L"EDIT", wdir, WS_BORDER | ES_AUTOHSCROLL, PAD + 12, 166, 338, 24, ID_DIR_EDIT, g_fBody);
    mkCtl(L"BUTTON", L"浏览(B)...", BS_PUSHBUTTON, PAD + 356, 165, 88, 25, ID_DIR_BROW, g_fBody);

    wchar_t need[64], avail[64], line[220];
    humanSize((unsigned long long)POJIA_INSTALL_BYTES, need, 64);
    humanSize(free_space(g_dirBuf), avail, 64);
    swprintf(line, 220, L"所需空间: %ls", need);
    mkCtl(L"STATIC", line, 0, PAD, 224, 200, 18, 1302, g_fBody);
    swprintf(line, 220, L"可用空间: %ls", avail);
    mkCtl(L"STATIC", line, 0, PAD, 244, 200, 18, 1303, g_fBody);

    wizFooterLabels(L"安装(I)", true, L"< 上一步(P)", true, L"取消(C)", true);
}

/* ---------- 页 2：正在安装 ---------- */

static DWORD WINAPI install_job(LPVOID)
{
    char err[1024] = { 0 };
    bool ok = do_install(err, sizeof(err));
    if (!ok) snprintf(g_errBuf, sizeof(g_errBuf), "%s", err);
    PostMessageW(g_wiz, WM_WIZ_DONE, ok ? 1 : 0, 0);
    return 0;
}

static void wizPage2()
{
    wizClearPage();
    wizTitle(L"正在安装", L"正在安装 " APP_NAME L"，请稍候。");

    g_hStatus = mkCtl(L"STATIC", L"正在准备…", 0, PAD, 80, 450, 20, ID_STATUS, g_fBody);
    RECT rc;
    GetClientRect(g_wiz, &rc);
    g_barRect.left = PAD;
    g_barRect.right = rc.right - PAD;
    g_barRect.top = 108;
    g_barRect.bottom = 122;
    g_pct = 0;
    g_showBar = true;
    g_hDetBtn = mkCtl(L"BUTTON", L"显示详细信息(D) >>", BS_PUSHBUTTON, PAD, 136, 156, 25, ID_DET_BTN, g_fBody);
    g_hDetail = mkCtl(L"EDIT", L"",
                      WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                      PAD, 170, 450, 96, ID_DETAIL, g_fSmall);
    ShowWindow(g_hDetail, SW_HIDE);
    g_log[0] = 0;
    wizFooterLabels(L"下一步(N) >", false, L"< 上一步(P)", false, L"取消(C)", true);
    ShowWindow(g_hNext, SW_HIDE);
    ShowWindow(g_hBack, SW_HIDE);

    g_cancelReq = false;
    g_installing = true;
    g_installOK = false;
    g_prog = wizStage;              /* 进度回调指向向导 */
    g_job = CreateThread(NULL, 0, install_job, NULL, 0, NULL);
}

/* ---------- 页 3：完成 ---------- */

static void wizPage3()
{
    wizClearPage();
    wizTitle(L"正在完成 " APP_NAME L" 安装", APP_NAME L" 已安装到您的计算机。");

    mkCtl(L"STATIC", L"单击 [完成(F)] 关闭此向导。", 0, PAD, 84, 450, 20, ID_BODY0, g_fBody);
    mkCtl(L"STATIC", L"如果勾选下面的选项，将立即启动 " APP_NAME L"。", 0, PAD, 108, 450, 20, 1401, g_fBody);

    g_hRunChk = mkCtl(L"BUTTON", L"运行 " APP_NAME L"(R)", BS_AUTOCHECKBOX | WS_TABSTOP,
                      34, 148, 300, 22, ID_RUN_CHK, g_fBody);
    SendMessageW(g_hRunChk, BM_SETCHECK, BST_CHECKED, 0);

    HKEY root = g_allUsers ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    (void)root;
    wchar_t info[512];
    wchar_t wdir[MAX_PATH];
    W(wdir, MAX_PATH, g_installDir);
    swprintf(info, 512, L"安装位置：%ls\r\n卸载：设置 → 应用 → " APP_NAME L"，或运行 --uninstall。", wdir);
    mkCtl(L"STATIC", info, 0, PAD, 190, 450, 44, 1402, g_fSmall);

    wizFooterLabels(L"完成(F)", true, L"< 上一步(P)", false, L"取消(C)", false);
}

/* ---------- 页面切换 ---------- */

static void wizGo(int page)
{
    g_curPage = page;
    switch (page) {
    case 0: wizPage0(); break;
    case 1: wizPage1(); break;
    case 2: wizPage2(); break;
    default: wizPage3(); break;
    }
    InvalidateRect(g_wiz, NULL, TRUE);
}

static void wizStage(int pct, const wchar_t *text)
{
    if (!g_wiz) return;
    if (text) { wcsncpy(g_stage, text, 255); g_stage[255] = 0; }
    if (pct >= 0) PostMessageW(g_wiz, WM_WIZ_STAGE, (WPARAM)pct, text ? 1 : 0);
    else if (text) PostMessageW(g_wiz, WM_WIZ_LOG, 0, 0);
}

static void wizAppendLog(const wchar_t *line)
{
    if (!g_hDetail) return;
    size_t cur = wcslen(g_log);
    size_t add = wcslen(line);
    if (cur + add + 3 >= sizeof(g_log) / sizeof(g_log[0])) return;
    memcpy(g_log + cur, line, (add + 1) * sizeof(wchar_t));
    g_log[cur + add] = L'\r';
    g_log[cur + add + 1] = L'\n';
    g_log[cur + add + 2] = 0;
    SetWindowTextW(g_hDetail, g_log);
    SendMessageW(g_hDetail, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
}

/* ---------- 安装动作 ---------- */

static void wizStartInstall(HWND hwnd)
{
    GetWindowTextA(g_hDirEdit, g_dirBuf, sizeof(g_dirBuf));
    while (strlen(g_dirBuf) > 3 && (g_dirBuf[strlen(g_dirBuf) - 1] == '\\'))
        g_dirBuf[strlen(g_dirBuf) - 1] = 0;
    if (!g_dirBuf[0]) { MessageBoxW(hwnd, L"请填写安装位置。", APP_NAME_W, MB_ICONWARNING | MB_OK); return; }
    snprintf(g_installDir, sizeof(g_installDir), "%s", g_dirBuf);

    /* 所有用户 = 需要管理员：重开一个提权实例，从「选定安装位置」继续 */
    if (g_allUsers && !is_admin()) {
        char params[512];
        snprintf(params, sizeof(params), "--install-allusers --elevated");
        wchar_t wp[512];
        W(wp, 512, params);
        wchar_t wexe[MAX_PATH];
        W(wexe, MAX_PATH, g_exePath);
        SHELLEXECUTEINFOW sei;
        ZeroMemory(&sei, sizeof(sei));
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        sei.lpFile = wexe;
        sei.lpParameters = wp;
        sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei)) {
            if (sei.hProcess) CloseHandle(sei.hProcess);
            DestroyWindow(hwnd);
        } else {
            MessageBoxW(hwnd, L"所有用户安装需要管理员权限。\r\n\r\n可以选择「仅为我安装」，或右键以管理员身份运行本安装程序。",
                        APP_NAME_W, MB_ICONWARNING | MB_OK);
        }
        return;
    }
    wizGo(2);
}

static void wizDone(HWND hwnd, bool ok)
{
    g_installing = false;
    g_prog = NULL;
    if (g_job) { CloseHandle(g_job); g_job = NULL; }
    if (g_cancelReq) { DestroyWindow(hwnd); return; }
    g_installOK = ok;
    if (!ok) {
        wchar_t we[1200];
        W(we, 1200, g_errBuf);
        MessageBoxW(hwnd, we, APP_NAME_W, MB_ICONERROR | MB_OK);
        wizGo(1);
        return;
    }
    wizGo(3);
}

static void wizFinish(HWND hwnd)
{
    bool run = g_hRunChk && SendMessageW(g_hRunChk, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (run && g_installOK) {
        char target[MAX_PATH];
        joinp(target, sizeof(target), g_installDir, APP_ID ".exe");
        ShellExecuteA(NULL, "open", target, NULL, g_installDir, SW_SHOWNORMAL);
    }
    DestroyWindow(hwnd);
}

static void wizBrowse(HWND hwnd)
{
    BROWSEINFOW bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = hwnd;
    bi.lpszTitle = L"选择安装位置";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    wchar_t wdir[MAX_PATH];
    if (SHGetPathFromIDListW(pidl, wdir)) {
        char dir[MAX_PATH];
        WideCharToMultiByte(CP_ACP, 0, wdir, -1, dir, sizeof(dir), NULL, NULL);
        char full[MAX_PATH];
        snprintf(full, sizeof(full), "%s\\" APP_ID, dir);
        SetWindowTextA(g_hDirEdit, full);
    }
    CoTaskMemFree(pidl);
}

/* ---------- 窗口过程 ---------- */

static LRESULT CALLBACK WizProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        g_wiz = hwnd;
        g_fTitle = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                               0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fSub = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                             0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fBody = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                              0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fSmall = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                               0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_brWhite = CreateSolidBrush(RGB(255, 255, 255));
        g_brGray = CreateSolidBrush(RGB(240, 240, 240));

        RECT rc;
        GetClientRect(hwnd, &rc);
        int cw = rc.right, ch = rc.bottom;

        g_hTitle = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                   PAD, 11, cw - 2 * PAD - 56, 22, hwnd, (HMENU)ID_TITLE, NULL, NULL);
        g_hSub = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                 PAD, 34, cw - 2 * PAD - 56, 18, hwnd, (HMENU)ID_SUB, NULL, NULL);
        SendMessageW(g_hTitle, WM_SETFONT, (WPARAM)g_fTitle, TRUE);
        SendMessageW(g_hSub, WM_SETFONT, (WPARAM)g_fSub, TRUE);

        int by = ch - 14 - 26;
        g_hCanc = CreateWindowExW(0, L"BUTTON", L"取消(C)", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                  cw - PAD - 76, by, 76, 26, hwnd, (HMENU)ID_BTN_CANC, NULL, NULL);
        g_hNext = CreateWindowExW(0, L"BUTTON", L"下一步(N) >",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                  cw - PAD - 76 - 8 - 92, by, 92, 26, hwnd, (HMENU)ID_BTN_NEXT, NULL, NULL);
        g_hBack = CreateWindowExW(0, L"BUTTON", L"< 上一步(P)", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                  cw - PAD - 76 - 8 - 92 - 8 - 80, by, 80, 26, hwnd, (HMENU)ID_BTN_BACK, NULL, NULL);
        SendMessageW(g_hCanc, WM_SETFONT, (WPARAM)g_fBody, TRUE);
        SendMessageW(g_hNext, WM_SETFONT, (WPARAM)g_fBody, TRUE);
        SendMessageW(g_hBack, WM_SETFONT, (WPARAM)g_fBody, TRUE);

        g_hIconBig = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR);
        wizGo(0);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        RECT head = { 0, 0, rc.right, HEAD_H };
        FillRect(dc, &head, g_brWhite);
        RECT body = { 0, HEAD_H, rc.right, rc.bottom - FOOT_H };
        FillRect(dc, &body, g_brGray);
        RECT foot = { 0, rc.bottom - FOOT_H, rc.right, rc.bottom };
        FillRect(dc, &foot, g_brGray);

        HPEN pen = CreatePen(PS_SOLID, 1, RGB(208, 208, 208));
        HGDIOBJ old = SelectObject(dc, pen);
        MoveToEx(dc, 0, HEAD_H, NULL); LineTo(dc, rc.right, HEAD_H);
        MoveToEx(dc, 0, rc.bottom - FOOT_H, NULL); LineTo(dc, rc.right, rc.bottom - FOOT_H);
        SelectObject(dc, old);
        DeleteObject(pen);

        if (g_hIconBig)
            DrawIconEx(dc, rc.right - PAD - 44, 8, g_hIconBig, 44, 44, 0, NULL, DI_NORMAL);

        wchar_t ver[64];
        swprintf(ver, 64, L"%hs %hs", APP_NAME, APP_VER);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(120, 120, 120));
        HGDIOBJ of = SelectObject(dc, g_fSmall);
        RECT fr = { PAD, rc.bottom - FOOT_H + 15, rc.right - 300, rc.bottom - 4 };
        DrawTextW(dc, ver, -1, &fr, DT_LEFT | DT_SINGLELINE);
        SelectObject(dc, of);

        if (g_showBar) {
            RECT br = g_barRect;
            HBRUSH track = CreateSolidBrush(RGB(229, 229, 229));
            HBRUSH border = CreateSolidBrush(RGB(206, 206, 206));
            FillRect(dc, &br, border);
            RECT inner = { br.left + 1, br.top + 1, br.right - 1, br.bottom - 1 };
            FillRect(dc, &inner, track);
            DeleteObject(track);
            DeleteObject(border);

            int span = inner.right - inner.left;
            int fillpx = span * (g_pct < 0 ? 0 : (g_pct > 100 ? 100 : g_pct)) / 100;
            if (fillpx > 0) {
                RECT fr2 = { inner.left, inner.top, inner.left + fillpx, inner.bottom };
                HBRUSH fill = CreateSolidBrush(RGB(0, 103, 192));
                FillRect(dc, &fr2, fill);
                DeleteObject(fill);
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        HWND c = (HWND)lp;
        int id = GetDlgCtrlID(c);
        SetBkMode(dc, TRANSPARENT);
        if (id == ID_TITLE) {
            SetTextColor(dc, RGB(24, 24, 27));
            return (LRESULT)g_brWhite;
        }
        if (id == ID_SUB) {
            SetTextColor(dc, RGB(90, 90, 96));
            return (LRESULT)g_brWhite;
        }
        SetTextColor(dc, RGB(60, 60, 66));
        return (LRESULT)g_brGray;
    }
    case WM_WIZ_STAGE: {
        int pct = (int)wp;
        g_pct = pct;
        if (g_showBar) InvalidateRect(hwnd, &g_barRect, FALSE);
        if (lp && g_hStatus) SetWindowTextW(g_hStatus, g_stage);
        return 0;
    }
    case WM_WIZ_LOG:
        wizAppendLog(g_stage);
        return 0;
    case WM_WIZ_DONE:
        wizDone(hwnd, wp == 1);
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        if (id == ID_BTN_CANC) {
            if (g_installing) {
                if (MessageBoxW(hwnd, L"确实要中止安装吗？已写入的文件会保留。", APP_NAME_W,
                                MB_ICONQUESTION | MB_YESNO) == IDYES) {
                    g_cancelReq = true;
                    if (g_hStatus) SetWindowTextW(g_hStatus, L"正在中止…");
                    EnableWindow(g_hCanc, FALSE);
                }
                return 0;
            }
            if (MessageBoxW(hwnd, L"确实要退出安装吗？", APP_NAME_W, MB_ICONQUESTION | MB_YESNO) == IDYES)
                DestroyWindow(hwnd);
            return 0;
        }
        if (id == ID_BTN_BACK) {
            if (g_curPage == 1) wizGo(0);
            return 0;
        }
        if (id == ID_BTN_NEXT) {
            if (g_curPage == 0) { wizGo(1); return 0; }
            if (g_curPage == 1) { wizStartInstall(hwnd); return 0; }
            if (g_curPage == 3) { wizFinish(hwnd); return 0; }
            return 0;
        }
        if (id == 1201 || id == 1202) {
            g_allUsers = (id == 1201);
            preset_dirs();
            return 0;
        }
        if (id == ID_DIR_BROW) { wizBrowse(hwnd); return 0; }
        if (id == ID_DET_BTN) {
            g_detailsOpen = !g_detailsOpen;
            ShowWindow(g_hDetail, g_detailsOpen ? SW_SHOW : SW_HIDE);
            SetWindowTextW(g_hDetBtn, g_detailsOpen ? L"<< 隐藏详细信息(D)" : L"显示详细信息(D) >>");
            return 0;
        }
        if (id == ID_RUN_CHK && code == BN_CLICKED) return 0;
        break;
    }
    case WM_CLOSE:
        if (g_installing) {
            MessageBoxW(hwnd, L"安装正在进行中，请稍候。", APP_NAME_W, MB_ICONINFORMATION | MB_OK);
            return 0;
        }
        if (!g_installOK) {
            if (MessageBoxW(hwnd, L"确实要退出安装吗？", APP_NAME_W, MB_ICONQUESTION | MB_YESNO) != IDYES)
                return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (g_fTitle) DeleteObject(g_fTitle);
        if (g_fSub) DeleteObject(g_fSub);
        if (g_fBody) DeleteObject(g_fBody);
        if (g_fSmall) DeleteObject(g_fSmall);
        if (g_brWhite) DeleteObject(g_brWhite);
        if (g_brGray) DeleteObject(g_brGray);
        if (g_hIconBig) DestroyIcon(g_hIconBig);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void run_installer_ui(HINSTANCE hInst)
{
    /* 安装目标默认值：所有用户 → Program Files；否则 → 当前用户 LocalAppData */
    preset_dirs();
    snprintf(g_installDir, sizeof(g_installDir), "%s", g_dirBuf);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WizProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"PojiaWizard";
    wc.hIcon = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    int sw = WIZ_W, sh = WIZ_H;
    int x = (GetSystemMetrics(SM_CXSCREEN) - sw) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - sh) / 2;
    HWND w = CreateWindowExW(WS_EX_APPWINDOW, L"PojiaWizard", APP_NAME_W L" 安装",
                             WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             x, y, sw, sh, NULL, NULL, hInst, NULL);
    if (!w) return;

    ShowWindow(w, SW_SHOW);
    UpdateWindow(w);
    SetForegroundWindow(w);
    SetFocus(g_hNext);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(w, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}

/* ---------------- 入口 ---------------- */

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int)
{
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    SetProcessDPIAware();
    {
        INITCOMMONCONTROLSEX icc;
        icc.dwSize = sizeof(icc);
        icc.dwICC = ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES;
        InitCommonControlsEx(&icc);
    }
    init_paths();

    const char *portEnv = getenv("POJIA_PORT");
    if (portEnv && atoi(portEnv) > 0) g_port = atoi(portEnv);

    int argc = 0;
    LPWSTR *argvw = CommandLineToArgvW(GetCommandLineW(), &argc);
    char arg1[128] = { 0 };
    if (argvw && argc > 1) WideCharToMultiByte(CP_ACP, 0, argvw[1], -1, arg1, sizeof(arg1), NULL, NULL);
    bool argAllUsers = false, argElevated = false;
    for (int i = 1; argvw && i < argc; ++i) {
        char a[128] = { 0 };
        WideCharToMultiByte(CP_ACP, 0, argvw[i], -1, a, sizeof(a), NULL, NULL);
        if (_stricmp(a, "--install-allusers") == 0) argAllUsers = true;
        if (_stricmp(a, "--elevated") == 0) argElevated = true;
    }
    if (argvw) LocalFree(argvw);
    if (argAllUsers) g_allUsers = true;

    if (arg1[0] && (_stricmp(arg1, "--uninstall") == 0 || _stricmp(arg1, "/uninstall") == 0)) do_uninstall();
    if (arg1[0] && (_stricmp(arg1, "--install") == 0 || _stricmp(arg1, "/install") == 0)) {
        run_installer_ui(hInst);
        return 0;
    }
    if (argAllUsers && argElevated) { run_installer_ui(hInst); return 0; }

    // 低完整性进程写不动用户配置目录（~/.codex、~/.dsh、~/.pojia-studio 全部 EPERM），
    // 这是「一键破甲」报 EPERM 的唯一原因。启动时先说清楚，并给一条能走的路。
    if (proc_integrity() == 0x1000) {
        wchar_t wpath[MAX_PATH * 2] = { 0 };
        MultiByteToWideChar(CP_ACP, 0, g_exePath, -1, wpath, MAX_PATH * 2);
        wchar_t msg[1400];
        swprintf(msg, 1400,
                 L"POJIA STUDIO 正以「低完整性」权限运行。\n\n"
                 L"原因：程序位于受限目录（例如工作区、同步盘或被策略限制的文件夹），"
                 L"系统会把它降权，导致无法写入 ~/.codex 与 ~/.dsh，"
                 L"点「一键破甲」就会出现 EPERM: operation not permitted。\n\n"
                 L"解决办法：把 POJIA-STUDIO.exe 复制到桌面（或安装到默认目录）后重新启动，"
                 L"再点「一键破甲」即可正常工作。\n\n"
                 L"当前路径：\n%s\n\n"
                 L"现在仍能打开界面查看状态，但破甲写入不会生效。",
                 wpath);
        /* 不弹模态框（会把启动卡住）：只在调试器里留一条，界面用底部横幅提示 */
        OutputDebugStringW(msg);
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

