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

static char *user_name_utf8(char *buf, size_t cap)
{
    wchar_t w[128];
    DWORD n = 128;
    if (!GetUserNameW(w, &n)) { snprintf(buf, cap, "当前用户"); return buf; }
    WideCharToMultiByte(CP_ACP, 0, w, -1, buf, (int)cap, NULL, NULL);
    return buf;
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
    char un[128];
    user_name_utf8(un, sizeof(un));
    wchar_t wun[128];
    W(wun, 128, un);

    wizClearPage();
    wizTitle(L"安装选项", L"为哪位用户安装该应用？");

    mkCtl(L"STATIC", L"请选择为当前用户还是所有用户安装该软件。", 0, PAD, 84, 440, 20, ID_BODY0, g_fBody);

    HWND r1 = mkCtl(L"BUTTON", L"为使用这台电脑的任何人安装（所有用户）", BS_AUTORADIOBUTTON | WS_GROUP,
                    34, 122, 420, 22, 1201, g_fBody);
    wchar_t rt[160];
    swprintf(rt, 160, L"仅为我安装（%s）", wun);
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
          L"Setup 将安装 " APP_NAME L" 在下列文件夹。要安装到不同文件夹，单击 [浏览(B)...] 并选择其他的文件夹。\r\n"
          L"单击 [安装(I)] 开始安装进程。",
          0, PAD, 76, 450, 42, ID_BODY0, g_fBody);

    mkCtl(L"BUTTON", L"目标文件夹", BS_GROUPBOX, PAD, 136, 450, 74, 1301, g_fBody);

    wchar_t wdir[MAX_PATH];
    W(wdir, MAX_PATH, g_dirBuf);
    g_hDirEdit = mkCtl(L"EDIT", wdir, WS_BORDER | ES_AUTOHSCROLL, PAD + 12, 166, 330, 24, ID_DIR_EDIT, g_fBody);
    mkCtl(L"BUTTON", L"浏览(B)...", BS_PUSHBUTTON, PAD + 352, 165, 86, 25, ID_DIR_BROW, g_fBody);

    wchar_t need[64], avail[64], line[220];
    humanSize((unsigned long long)POJIA_INSTALL_BYTES, need, 64);
    humanSize(free_space(g_dirBuf), avail, 64);
    swprintf(line, 220, L"所需空间: %s", need);
    mkCtl(L"STATIC", line, 0, PAD, 224, 200, 18, 1302, g_fBody);
    swprintf(line, 220, L"可用空间: %s", avail);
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
    g_hBar = mkCtl(L"msctls_progress32", L"", 0, PAD, 108, 450, 16, ID_BAR, NULL);
    SendMessageW(g_hBar, PBM_SETRANGE32, 0, 100);
    SendMessageW(g_hBar, PBM_SETPOS, 0, 0);
    g_hDetBtn = mkCtl(L"BUTTON", L"显示详细信息(D) >>", BS_PUSHBUTTON, PAD, 136, 156, 25, ID_DET_BTN, g_fBody);
    g_hDetail = mkCtl(L"EDIT", L"",
                      WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                      PAD, 170, 450, 96, ID_DETAIL, g_fSmall);
    ShowWindow(g_hDetail, SW_HIDE);
    g_log[0] = 0;
    wizFooterLabels(L"下一步(N) >", false, L"< 上一步(P)", false, L"取消(C)", false);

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
    swprintf(info, 512, L"安装位置：%s\r\n卸载：设置 → 应用 → " APP_NAME L"，或运行 --uninstall。", wdir);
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

        g_hIconBig = (HICON)LoadImageW(NULL, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR);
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
        SendMessageW(g_hBar, PBM_SETPOS, pct, 0);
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
    wc.hIcon = (HICON)LoadImageW(NULL, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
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

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(w, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
}
