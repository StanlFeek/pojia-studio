/*
 * POJIA STUDIO — native launcher / installer (MinGW-w64, C11)
 *
 * 一个可执行文件，两种身份：
 *   POJIA-STUDIO.exe         启动器（免安装）：首次运行把内嵌 payload.cab 解到
 *                            %LOCALAPPDATA%\POJIA-STUDIO\app（若 exe 同级目录可写则解到 <exe>\app），
 *                            找到 node.exe，拉起 server.mjs，打开 http://127.0.0.1:7799
 *   POJIA-STUDIO-Setup-*.exe 安装包：同样内嵌 payload，把自身复制进
 *                            %LOCALAPPDATA%\Programs\POJIA-STUDIO，建快捷方式与卸载项
 *   --uninstall               卸载：删快捷方式、注册表项、安装目录
 *
 * 依赖：只有 Windows 自带的 expand.exe（解 CAB）与 node.exe（随包分发）。
 */

#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define IDR_PAYLOAD   1
#define APP_NAME      "POJIA STUDIO"
#define APP_ID        "POJIA-STUDIO"
#define APP_VER       "1.0.0"
#define APP_BUILD     3
#define APP_PUB       "StanlFeek"
#define APP_URL       "https://github.com/StanlFeek/pojia-studio"
#define GROUP_ID      "1053023889"
#define DEFAULT_PORT  7799
#define STAMP_NAME    "payload.stamp"

/* ---------------- 基础工具 ---------------- */

static char g_exePath[MAX_PATH];
static char g_exeDir[MAX_PATH];
static char g_installDir[MAX_PATH];
static char g_appDir[MAX_PATH];
static char g_stateDir[MAX_PATH];
static int  g_port = DEFAULT_PORT;
static int  g_isSetup = 0;

static void die(const char *msg)
{
    MessageBoxA(NULL, msg, APP_NAME, MB_ICONERROR | MB_OK);
    ExitProcess(1);
}

static void joinp(char *out, size_t cap, const char *a, const char *b)
{
    if (b && b[0])
        snprintf(out, cap, "%s\\%s", a, b);
    else
        snprintf(out, cap, "%s", a);
}

static int file_exists(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int dir_exists(const char *p)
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

static int mkdirs(const char *path)
{
    if (dir_exists(path)) return 1;
    int rc = SHCreateDirectoryExA(NULL, path, NULL);
    return rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS || rc == ERROR_FILE_EXISTS;
}

static int write_all(HANDLE h, const char *data, DWORD len)
{
    DWORD done = 0;
    while (done < len) {
        DWORD n = 0;
        if (!WriteFile(h, data + done, len - done, &n, NULL) || n == 0) return 0;
        done += n;
    }
    return 1;
}

static char *read_file(const char *p, DWORD *outLen)
{
    HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    DWORD sz = GetFileSize(h, NULL), got = 0;
    char *buf = (char *)malloc(sz + 1);
    if (!buf) { CloseHandle(h); return NULL; }
    if (!ReadFile(h, buf, sz, &got, NULL)) { free(buf); CloseHandle(h); return NULL; }
    buf[got] = 0;
    CloseHandle(h);
    if (outLen) *outLen = got;
    return buf;
}

static int write_file(const char *p, const char *data, DWORD len)
{
    HANDLE h = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int ok = write_all(h, data, len);
    CloseHandle(h);
    return ok;
}

/* 在 PATH 里找可执行文件 */
static int which(const char *name, char *out, size_t cap)
{
    char buf[32767];
    DWORD n = SearchPathA(NULL, name, ".exe", (DWORD)sizeof(buf), buf, NULL);
    if (n > 0 && n < sizeof(buf)) { snprintf(out, cap, "%s", buf); return 1; }
    return 0;
}

/* ---------------- 路径规划 ---------------- */

static void init_paths(void)
{
    DWORD n = GetModuleFileNameA(NULL, g_exePath, sizeof(g_exePath));
    if (n == 0) die("读取自身路径失败");
    snprintf(g_exeDir, sizeof(g_exeDir), "%s", g_exePath);
    char *slash = strrchr(g_exeDir, '\\');
    if (slash) *slash = 0;

    char *local = getenv("LOCALAPPDATA");
    if (!local) local = getenv("USERPROFILE");
    if (!local) local = ".";

    /* 是否安装态：exe 同级有 install.marker 或自身在 Programs\POJIA-STUDIO 下 */
    char marker[MAX_PATH];
    joinp(marker, sizeof(marker), g_exeDir, "install.marker");
    if (file_exists(marker)) {
        snprintf(g_installDir, sizeof(g_installDir), "%s", g_exeDir);
    } else {
        snprintf(g_installDir, sizeof(g_installDir), "%s\\Programs\\" APP_ID, local);
    }
    snprintf(g_stateDir, sizeof(g_stateDir), "%s\\" APP_ID, local);

    if (file_exists(marker)) {
        joinp(g_appDir, sizeof(g_appDir), g_installDir, "app");
    } else {
        /* 免安装：优先解到 exe 同级的 app\（U 盘可用），不可写则退回 LOCALAPPDATA */
        char local_app[MAX_PATH];
        joinp(local_app, sizeof(local_app), g_exeDir, "app");
        char probe[MAX_PATH];
        joinp(probe, sizeof(probe), g_exeDir, ".wtest");
        int portable_ok = 0;
        HANDLE h = CreateFileA(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
        if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); DeleteFileA(probe); portable_ok = 1; }
        if (portable_ok) snprintf(g_appDir, sizeof(g_appDir), "%s", local_app);
        else snprintf(g_appDir, sizeof(g_appDir), "%s\\app", g_stateDir);
    }
}

/* ---------------- 解包 ---------------- */

/* 把内嵌的 payload.cab 写出来，再用系统 expand.exe 解开 */
static int extract_payload(const char *target, char *err, size_t errcap)
{
    HRSRC res = FindResourceA(NULL, MAKEINTRESOURCEA(IDR_PAYLOAD), (LPCSTR)RT_RCDATA);
    if (!res) { snprintf(err, errcap, "安装包损坏：找不到内嵌资源"); return 0; }
    DWORD sz = SizeofResource(NULL, res);
    HGLOBAL hg = LoadResource(NULL, res);
    void *data = hg ? LockResource(hg) : NULL;
    if (!data || !sz) { snprintf(err, errcap, "安装包损坏：资源为空"); return 0; }

    char cabDir[MAX_PATH], cabPath[MAX_PATH];
    snprintf(cabDir, sizeof(cabDir), "%s\\cache", g_stateDir);
    if (!mkdirs(cabDir)) { snprintf(err, errcap, "无法创建缓存目录：%s", cabDir); return 0; }
    joinp(cabPath, sizeof(cabPath), cabDir, "payload.cab");

    if (file_size(cabPath) != (long)sz) {
        HANDLE h = CreateFileA(cabPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) { snprintf(err, errcap, "无法写入缓存文件：%s", cabPath); return 0; }
        int ok = write_all(h, (const char *)data, sz);
        CloseHandle(h);
        if (!ok) { snprintf(err, errcap, "写入缓存文件失败（磁盘空间？）"); return 0; }
    }

    if (!mkdirs(target)) { snprintf(err, errcap, "无法创建目录：%s", target); return 0; }

    char sysDir[MAX_PATH], expandExe[MAX_PATH];
    GetSystemDirectoryA(sysDir, sizeof(sysDir));
    joinp(expandExe, sizeof(expandExe), sysDir, "expand.exe");

    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "\"%s\" -F:* \"%s\" \"%s\"", expandExe, cabPath, target);

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    ZeroMemory(&pi, sizeof(pi));
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        snprintf(err, errcap, "无法调用 expand.exe 解包");
        return 0;
    }
    WaitForSingleObject(pi.hProcess, 180000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code != 0) { snprintf(err, errcap, "解包失败（expand 退出码 %lu）", code); return 0; }

    char server[MAX_PATH];
    joinp(server, sizeof(server), target, "server.mjs");
    if (!file_exists(server)) { snprintf(err, errcap, "解包不完整：缺少 server.mjs"); return 0; }
    return 1;
}

static int payload_ready(void)
{
    char stamp[MAX_PATH], want[128];
    joinp(stamp, sizeof(stamp), g_appDir, STAMP_NAME);
    snprintf(want, sizeof(want), "%s-%lu", APP_VER, APP_BUILD);
    char *cur = read_file(stamp, NULL);
    if (!cur) return 0;
    int ok = strncmp(cur, want, strlen(want)) == 0;
    free(cur);
    return ok;
}

static int ensure_payload(char *err, size_t errcap)
{
    if (payload_ready()) return 1;
    if (!extract_payload(g_appDir, err, errcap)) return 0;
    char stamp[MAX_PATH], want[128];
    joinp(stamp, sizeof(stamp), g_appDir, STAMP_NAME);
    snprintf(want, sizeof(want), "%s-%lu", APP_VER, APP_BUILD);
    write_file(stamp, want, (DWORD)strlen(want));
    return 1;
}

/* ---------------- node ---------------- */

static int find_node(char *out, size_t cap)
{
    char cand[MAX_PATH];

    /* 1. 随包 runtime\node.exe */
    joinp(cand, sizeof(cand), g_appDir, "runtime\\node.exe");
    if (file_exists(cand)) { snprintf(out, cap, "%s", cand); return 1; }

    /* 2. PATH */
    if (which("node", cand, sizeof(cand))) { snprintf(out, cap, "%s", cand); return 1; }

    /* 3. 常见安装位置 */
    const char *envs[] = { "ProgramFiles", "ProgramFiles(x86)", "LOCALAPPDATA" };
    const char *rels[] = { "\\nodejs\\node.exe", "\\Programs\\nodejs\\node.exe", "\\nvm\\node.exe" };
    for (int i = 0; i < 3; i++) {
        const char *base = getenv(envs[i]);
        if (!base) continue;
        for (int j = 0; j < 3; j++) {
            snprintf(cand, sizeof(cand), "%s%s", base, rels[j]);
            if (file_exists(cand)) { snprintf(out, cap, "%s", cand); return 1; }
        }
    }
    return 0;
}

/* ---------------- 端口 ---------------- */

static int port_open(int port)
{
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return 0;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { WSACleanup(); return 0; }
    struct sockaddr_in a;
    ZeroMemory(&a, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    a.sin_addr.s_addr = htonl(0x7F000001);
    int ok = connect(s, (struct sockaddr *)&a, sizeof(a)) == 0;
    closesocket(s);
    WSACleanup();
    return ok;
}

static int wait_port(int port, int ms)
{
    for (int t = 0; t < ms; t += 120) {
        if (port_open(port)) return 1;
        Sleep(120);
    }
    return port_open(port);
}

static void open_url(int port)
{
    char url[128];
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/", port);
    ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);
}

/* ---------------- 起服务 ---------------- */

static HANDLE g_srvProc = NULL;
static char   g_nodePath[MAX_PATH];

static int start_server(char *err, size_t errcap)
{
    if (port_open(g_port)) return 1;

    if (!g_nodePath[0] && !find_node(g_nodePath, sizeof(g_nodePath))) {
        snprintf(err, errcap,
                 "没有找到 node.exe。\n\n"
                 "请安装 Node.js（18 或更高）后重试：\n"
                 "https://nodejs.org/zh-cn/download");
        return 0;
    }

    char logPath[MAX_PATH];
    if (!mkdirs(g_stateDir)) { snprintf(err, errcap, "无法创建数据目录：%s", g_stateDir); return 0; }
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
    si.hStdInput = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                               OPEN_EXISTING, 0, NULL);

    /* 环境：关掉自动开浏览器，端口可覆盖 */
    SetEnvironmentVariableA("POJIA_NO_OPEN", "1");
    char portEnv[16];
    snprintf(portEnv, sizeof(portEnv), "%d", g_port);
    SetEnvironmentVariableA("POJIA_PORT", portEnv);

    ZeroMemory(&pi, sizeof(pi));
    BOOL ok = CreateProcessA(g_nodePath, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                             NULL, g_appDir, &si, &pi);
    if (hLog != INVALID_HANDLE_VALUE) CloseHandle(hLog);
    if (!ok) { snprintf(err, errcap, "启动 node 失败（错误码 %lu）", GetLastError()); return 0; }

    g_srvProc = pi.hProcess;
    CloseHandle(pi.hThread);

    if (!wait_port(g_port, 20000)) {
        snprintf(err, errcap,
                 "服务没有在 20 秒内起来。\n\n日志：%s\n\n"
                 "常见原因：端口 %d 被占用，或 node 版本过低。", logPath, g_port);
        return 0;
    }
    return 1;
}

static void stop_server(void)
{
    if (g_srvProc) {
        TerminateProcess(g_srvProc, 0);
        CloseHandle(g_srvProc);
        g_srvProc = NULL;
    }
}

/* ---------------- 快捷方式 / 注册表 ---------------- */

static void make_shortcut(const char *linkPath, const char *target, const char *args,
                          const char *workDir, const char *desc)
{
    IShellLinkA *sl = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                               &IID_IShellLinkA, (void **)&sl)))
        return;
    sl->lpVtbl->SetPath(sl, target);
    if (args && args[0]) sl->lpVtbl->SetArguments(sl, args);
    if (workDir && workDir[0]) sl->lpVtbl->SetWorkingDirectory(sl, workDir);
    if (desc) sl->lpVtbl->SetDescription(sl, desc);
    sl->lpVtbl->SetIconLocation(sl, target, 0);
    IPersistFile *pf = NULL;
    if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
        WCHAR w[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, linkPath, -1, w, MAX_PATH);
        pf->lpVtbl->Save(pf, w, TRUE);
        pf->lpVtbl->Release(pf);
    }
    sl->lpVtbl->Release(sl);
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

static void reg_delete_tree(void)
{
    RegDeleteTreeA(HKEY_CURRENT_USER,
                   "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_ID);
}

/* ---------------- 安装 / 卸载 ---------------- */

static int do_install(char *err, size_t errcap)
{
    if (!mkdirs(g_installDir)) { snprintf(err, errcap, "无法创建安装目录：%s", g_installDir); return 0; }

    char targetExe[MAX_PATH];
    joinp(targetExe, sizeof(targetExe), g_installDir, APP_ID ".exe");
    if (_stricmp(targetExe, g_exePath) != 0) {
        if (!CopyFileA(g_exePath, targetExe, FALSE)) {
            snprintf(err, errcap, "复制程序失败（错误码 %lu）", GetLastError());
            return 0;
        }
    }

    char marker[MAX_PATH];
    joinp(marker, sizeof(marker), g_installDir, "install.marker");
    write_file(marker, APP_VER, (DWORD)strlen(APP_VER));

    snprintf(g_appDir, sizeof(g_appDir), "%s\\app", g_installDir);
    if (!ensure_payload(err, errcap)) return 0;

    /* 快捷方式 */
    char smDir[MAX_PATH], deskDir[MAX_PATH], link[MAX_PATH];
    if (SHGetFolderPathA(NULL, CSIDL_PROGRAMS, NULL, 0, smDir) == S_OK) {
        joinp(link, sizeof(link), smDir, APP_NAME ".lnk");
        make_shortcut(link, targetExe, NULL, g_installDir, APP_NAME " — 一键破甲");
    }
    if (SHGetFolderPathA(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, deskDir) == S_OK) {
        joinp(link, sizeof(link), deskDir, APP_NAME ".lnk");
        make_shortcut(link, targetExe, NULL, g_installDir, APP_NAME " — 一键破甲");
    }

    /* 卸载项 */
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
    reg_write("NoModify", "");
    reg_write("NoRepair", "");

    return 1;
}

static void do_uninstall(void)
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
    reg_delete_tree();

    /* 自身在安装目录里删不掉自己：拷到 temp 再删 */
    char tmpDir[MAX_PATH], tmpExe[MAX_PATH];
    GetTempPathA(sizeof(tmpDir), tmpDir);
    snprintf(tmpExe, sizeof(tmpExe), "%s" APP_ID "-uninstall.exe", tmpDir);
    char cmd[2048];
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
    MessageBoxA(NULL, "已卸载。备份文件保存在 %LOCALAPPDATA%\\" APP_ID "\\backups，需要可自行删除。",
                APP_NAME, MB_ICONINFORMATION | MB_OK);
    ExitProcess(0);
}

/* ---------------- 启动器窗口 ---------------- */

#define IDC_OPEN    1001
#define IDC_RESTART 1002
#define IDC_QUIT    1003
#define IDC_STATUS  1004
#define IDC_INFO    1005
#define IDC_TIMER   1

static HWND g_hStatus, g_hInfo, g_hBtnOpen;

static BOOL CALLBACK set_btn_font(HWND child, LPARAM font)
{
    char cls[32];
    GetClassNameA(child, cls, sizeof(cls));
    if (lstrcmpiA(cls, "BUTTON") == 0) SendMessage(child, WM_SETFONT, (WPARAM)font, TRUE);
    return TRUE;
}

static void refresh_status(HWND hwnd)
{
    int up = port_open(g_port);
    char buf[512];
    if (up)
        snprintf(buf, sizeof(buf), "● 运行中　端口 %d　目录 %s", g_port, g_appDir);
    else
        snprintf(buf, sizeof(buf), "○ 已停止　端口 %d", g_port);
    SetWindowTextA(g_hStatus, buf);
    EnableWindow(g_hBtnOpen, up);
    (void)hwnd;
}

static LRESULT CALLBACK LaunchProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        LOGFONT lf;
        GetObject(f, sizeof(lf), &lf);
        lf.lfHeight = -15;
        strcpy(lf.lfFaceName, "Segoe UI");
        HFONT fu = CreateFontIndirect(&lf);
        lf.lfHeight = -12;
        HFONT fs = CreateFontIndirect(&lf);

        g_hStatus = CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE, 18, 16, 470, 20, hwnd, (HMENU)IDC_STATUS, NULL, NULL);
        g_hInfo = CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE | SS_EDITCONTROL, 18, 42, 470, 96, hwnd, (HMENU)IDC_INFO, NULL, NULL);

        g_hBtnOpen = CreateWindowA("BUTTON", "打开界面", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 18, 152, 120, 34, hwnd, (HMENU)IDC_OPEN, NULL, NULL);
        CreateWindowA("BUTTON", "重启服务", WS_CHILD | WS_VISIBLE, 148, 152, 110, 34, hwnd, (HMENU)IDC_RESTART, NULL, NULL);
        CreateWindowA("BUTTON", "退出", WS_CHILD | WS_VISIBLE, 268, 152, 90, 34, hwnd, (HMENU)IDC_QUIT, NULL, NULL);

        SendMessage(g_hStatus, WM_SETFONT, (WPARAM)fu, TRUE);
        SendMessage(g_hInfo, WM_SETFONT, (WPARAM)fs, TRUE);
        EnumChildWindows(hwnd, set_btn_font, (LPARAM)fu);

        char info[1024];
        snprintf(info, sizeof(info),
                 "Node　%s\r\n"
                 "应用　%s\r\n"
                 "日志　%s\\server.log\r\n"
                 "交流群 " GROUP_ID,
                 g_nodePath[0] ? g_nodePath : "(未检测到)",
                 g_appDir, g_stateDir);
        SetWindowTextA(g_hInfo, info);
        refresh_status(hwnd);
        SetTimer(hwnd, IDC_TIMER, 2000, NULL);
        return 0;
    }
    case WM_TIMER:
        refresh_status(hwnd);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_OPEN:
            open_url(g_port);
            return 0;
        case IDC_RESTART: {
            SetWindowTextA(g_hStatus, "正在重启…");
            stop_server();
            char err[512];
            if (!start_server(err, sizeof(err)))
                MessageBoxA(hwnd, err, APP_NAME, MB_ICONERROR | MB_OK);
            else
                open_url(g_port);
            refresh_status(hwnd);
            return 0;
        }
        case IDC_QUIT:
            DestroyWindow(hwnd);
            return 0;
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, IDC_TIMER);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

/* ---------------- 安装器窗口 ---------------- */

static HWND g_hPath, g_hProg, g_hBtnGo;

static int run_install_ui(void)
{
    char err[1024] = {0};
    SetWindowTextA(g_hProg, "正在解压运行时…（首次约 30 秒）");
    UpdateWindow(g_hProg);
    if (!do_install(err, sizeof(err))) {
        char m[1400];
        snprintf(m, sizeof(m), "安装失败：\n%s", err);
        MessageBoxA(NULL, m, APP_NAME, MB_ICONERROR | MB_OK);
        SetWindowTextA(g_hProg, "安装失败");
        return 0;
    }
    SetWindowTextA(g_hProg, "安装完成");
    char target[MAX_PATH];
    joinp(target, sizeof(target), g_installDir, APP_ID ".exe");
    if (MessageBoxA(NULL,
                    "安装完成。\n\n桌面与开始菜单都已创建快捷方式。\n现在打开 POJIA STUDIO？",
                    APP_NAME, MB_ICONINFORMATION | MB_YESNO) == IDYES) {
        ShellExecuteA(NULL, "open", target, NULL, g_installDir, SW_SHOWNORMAL);
    }
    return 1;
}

/* ---------------- 入口 ---------------- */

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmdLine, int nShow)
{
    (void)hPrev; (void)nShow;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    init_paths();

    const char *portEnv = getenv("POJIA_PORT");
    if (portEnv && atoi(portEnv) > 0) g_port = atoi(portEnv);

    /* 命令行 */
    int argc = 0;
    LPWSTR *argvw = CommandLineToArgvW(GetCommandLineW(), &argc);
    char arg1[128] = {0};
    if (argvw && argc > 1) WideCharToMultiByte(CP_ACP, 0, argvw[1], -1, arg1, sizeof(arg1), NULL, NULL);
    if (argvw) LocalFree(argvw);

    if (arg1[0] && (_stricmp(arg1, "--uninstall") == 0 || _stricmp(arg1, "/uninstall") == 0)) {
        do_uninstall();
        return 0;
    }

    int forceSetup = (_stricmp(arg1, "--install") == 0 || _stricmp(arg1, "/install") == 0);

    const char *base = strrchr(g_exePath, '\\');
    base = base ? base + 1 : g_exePath;
    int nameSaysSetup = StrStrIA(base, "setup") != NULL;

    /* ---- 安装器模式 ---- */
    if (forceSetup || nameSaysSetup) {
        WNDCLASSA wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = "PojiaSetupWnd";
        RegisterClassA(&wc);

        HWND w = CreateWindowExA(0, "PojiaSetupWnd", APP_NAME " — 安装",
                                 WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                 CW_USEDEFAULT, CW_USEDEFAULT, 520, 260,
                                 NULL, NULL, hInst, NULL);
        HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        LOGFONT lf;
        GetObject(f, sizeof(lf), &lf);
        lf.lfHeight = -14;
        strcpy(lf.lfFaceName, "Segoe UI");
        HFONT fu = CreateFontIndirect(&lf);

        HWND t1 = CreateWindowA("STATIC", "安装到：", WS_CHILD | WS_VISIBLE, 20, 18, 80, 20, w, NULL, NULL, NULL);
        g_hPath = CreateWindowA("EDIT", g_installDir, WS_CHILD | WS_VISIBLE | WS_BORDER | ES_READONLY,
                                100, 16, 380, 24, w, NULL, NULL, NULL);
        HWND t2 = CreateWindowA("STATIC",
                                "将写入：程序、运行时（node）、界面资源、11 个能力段。\r\n"
                                "卸载：设置 → 应用 → POJIA STUDIO，或再次运行 --uninstall。",
                                WS_CHILD | WS_VISIBLE, 20, 52, 470, 40, w, NULL, NULL, NULL);
        g_hProg = CreateWindowA("STATIC", "点「开始安装」继续", WS_CHILD | WS_VISIBLE, 20, 100, 470, 22, w, NULL, NULL, NULL);
        g_hBtnGo = CreateWindowA("BUTTON", "开始安装", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                 20, 140, 130, 36, w, (HMENU)2001, NULL, NULL);
        HWND cancel = CreateWindowA("BUTTON", "取消", WS_CHILD | WS_VISIBLE, 160, 140, 90, 36, w, (HMENU)2002, NULL, NULL);

        SendMessage(t1, WM_SETFONT, (WPARAM)fu, TRUE);
        SendMessage(t2, WM_SETFONT, (WPARAM)fu, TRUE);
        SendMessage(g_hPath, WM_SETFONT, (WPARAM)fu, TRUE);
        SendMessage(g_hProg, WM_SETFONT, (WPARAM)fu, TRUE);
        SendMessage(g_hBtnGo, WM_SETFONT, (WPARAM)fu, TRUE);
        SendMessage(cancel, WM_SETFONT, (WPARAM)fu, TRUE);

        ShowWindow(w, SW_SHOW);
        UpdateWindow(w);

        MSG msg;
        int installed = 0;
        while (GetMessageA(&msg, NULL, 0, 0) > 0) {
            if (msg.message == WM_COMMAND) {
                if (LOWORD(msg.wParam) == 2001) {
                    EnableWindow(g_hBtnGo, FALSE);
                    installed = run_install_ui();
                    if (installed) { DestroyWindow(w); PostQuitMessage(0); }
                } else if (LOWORD(msg.wParam) == 2002) {
                    DestroyWindow(w);
                    PostQuitMessage(0);
                }
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        (void)installed;
        return 0;
    }

    /* ---- 启动器模式 ---- */
    char err[1024] = {0};
    if (!ensure_payload(err, sizeof(err))) {
        char m[1400];
        snprintf(m, sizeof(m), "准备运行环境失败：\n%s", err);
        die(m);
    }
    find_node(g_nodePath, sizeof(g_nodePath));

    int already = port_open(g_port);
    if (!start_server(err, sizeof(err))) {
        if (!already) die(err);
    }

    if (!g_isSetup && !already) open_url(g_port);

    /* 控制窗 */
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = LaunchProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "PojiaLauncherWnd";
    RegisterClassA(&wc);

    HWND w = CreateWindowExA(0, "PojiaLauncherWnd", APP_NAME,
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             CW_USEDEFAULT, CW_USEDEFAULT, 520, 240,
                             NULL, NULL, hInst, NULL);
    ShowWindow(w, SW_SHOW);
    UpdateWindow(w);

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    stop_server();
    return 0;
}
