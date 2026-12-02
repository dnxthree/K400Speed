/*
 * K400Speed - switches Windows pointer speed / "Enhance pointer precision"
 * while the Logitech K400 Plus touchpad is the active pointing device, and
 * restores the original values as soon as any other mouse moves.
 *
 * Uses only the Raw Input API (no hooks, no injection, no drivers) and
 * SystemParametersInfo. Settings are applied for the current session only
 * (never written to the user profile), so a crash or reboot self-heals.
 *
 * Build (MinGW-w64; K400Speed.rc and K400Speed.ico must be in the same folder):
 *   windres K400Speed.rc -O coff -o K400Speed_res.o
 *   gcc -O2 -s -mwindows -municode K400Speed.c K400Speed_res.o -o K400Speed.exe \
 *       -lcomctl32 -ladvapi32 -lshell32 -luser32
 * Build (MSVC, Developer Command Prompt):
 *   rc K400Speed.rc
 *   cl /O2 /DUNICODE /D_UNICODE K400Speed.c K400Speed.res /link /SUBSYSTEM:WINDOWS
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <wchar.h>

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comctl32.lib")
#endif

#define APP_NAME     L"K400 Plus Speed Switcher"
#define CFG_KEY      L"Software\\K400Speed"
#define RUN_KEY      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_VALUE    L"K400Speed"
#define DEFAULT_MATCH L"VID_046D&PID_404D"

#define WM_TRAY      (WM_APP + 1)
#define IDM_OPEN     201
#define IDM_EXIT     202

enum { IDC_TRACK = 101, IDC_SPEEDLBL, IDC_PREC, IDC_MATCH, IDC_DETECT,
       IDC_DETECTLBL, IDC_STARTUP };

/* ---- settings ---- */
static int     g_speed = 14;              /* 1..20, applied while K400 active */
static int     g_prec  = 0;               /* enhance pointer precision on/off */
static wchar_t g_match[128] = DEFAULT_MATCH;

/* ---- state ---- */
static HWND    g_main, g_track, g_lbl, g_chkPrec, g_edit, g_btnDetect, g_lblDetect, g_chkStartup;
static NOTIFYICONDATAW g_nid;
static UINT    g_msgTaskbar;
static BOOL    g_inK400 = FALSE;
static BOOL    g_detect = FALSE;
static BOOL    g_ready  = FALSE;          /* UI fully built; ignore control notifications before */
static int     g_origSpeed = 10;
static int     g_origMouse[3] = {0, 0, 0};

/* tiny cache so we don't query the device name on every WM_INPUT */
static struct { HANDLE h; BOOL match; } g_cache[32];
static int g_cacheN = 0;

/* ------------------------------------------------------------------ */
/* registry config                                                     */
/* ------------------------------------------------------------------ */
static void LoadCfg(void)
{
    DWORD v, sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, CFG_KEY, L"Speed", RRF_RT_REG_DWORD, NULL, &v, &sz) == ERROR_SUCCESS)
        g_speed = (v >= 1 && v <= 20) ? (int)v : 14;
    sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, CFG_KEY, L"Precision", RRF_RT_REG_DWORD, NULL, &v, &sz) == ERROR_SUCCESS)
        g_prec = v ? 1 : 0;
    wchar_t buf[128]; sz = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, CFG_KEY, L"Match", RRF_RT_REG_SZ, NULL, buf, &sz) == ERROR_SUCCESS)
        lstrcpynW(g_match, buf, 128);
    if (!g_match[0]) lstrcpynW(g_match, DEFAULT_MATCH, 128);
}

static void SaveCfg(void)
{
    DWORD v = (DWORD)g_speed;
    RegSetKeyValueW(HKEY_CURRENT_USER, CFG_KEY, L"Speed", REG_DWORD, &v, sizeof v);
    v = (DWORD)g_prec;
    RegSetKeyValueW(HKEY_CURRENT_USER, CFG_KEY, L"Precision", REG_DWORD, &v, sizeof v);
    RegSetKeyValueW(HKEY_CURRENT_USER, CFG_KEY, L"Match", REG_SZ, g_match,
                    (DWORD)((lstrlenW(g_match) + 1) * sizeof(wchar_t)));
}

static BOOL IsStartupEnabled(void)
{
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE, RRF_RT_REG_SZ, NULL, NULL, NULL) == ERROR_SUCCESS;
}

static void SetStartup(BOOL on)
{
    if (on) {
        wchar_t exe[MAX_PATH], val[MAX_PATH + 4];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        wsprintfW(val, L"\"%s\"", exe);
        RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE, REG_SZ, val,
                        (DWORD)((lstrlenW(val) + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_VALUE);
    }
}

/* ------------------------------------------------------------------ */
/* Windows pointer settings                                            */
/* ------------------------------------------------------------------ */
static void ReadSystem(void)
{
    SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &g_origSpeed, 0);
    SystemParametersInfoW(SPI_GETMOUSE, 0, g_origMouse, 0);
}

static void SetSystem(int speed, int m[3])
{
    /* fWinIni = 0: change is NOT persisted to the user profile */
    SystemParametersInfoW(SPI_SETMOUSESPEED, 0, (PVOID)(INT_PTR)speed, 0);
    SystemParametersInfoW(SPI_SETMOUSE, 0, m, 0);
}

static void ApplyK400(void)
{
    int m[3];
    if (g_prec) { m[0] = 6; m[1] = 10; m[2] = 1; }   /* Windows' "precision on" values */
    else        { m[0] = 0; m[1] = 0;  m[2] = 0; }
    SetSystem(g_speed, m);
}

static void SwitchMode(BOOL k400)
{
    if (k400 == g_inK400) return;
    if (k400) {
        ReadSystem();          /* pick up any changes the user made in Windows meanwhile */
        ApplyK400();
    } else {
        int m[3] = { g_origMouse[0], g_origMouse[1], g_origMouse[2] };
        SetSystem(g_origSpeed, m);
    }
    g_inK400 = k400;
}

/* ------------------------------------------------------------------ */
/* device identification                                               */
/* ------------------------------------------------------------------ */
static BOOL GetDevicePath(HANDLE h, wchar_t *buf, UINT n)
{
    UINT sz = n;
    UINT r = GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, buf, &sz);
    return r != (UINT)-1 && r > 0;
}

static BOOL PathMatches(const wchar_t *path)
{
    wchar_t p[512], pat[128];
    if (!g_match[0]) return FALSE;
    lstrcpynW(p, path, 512);
    lstrcpynW(pat, g_match, 128);
    CharLowerW(p);
    CharLowerW(pat);
    return wcsstr(p, pat) != NULL;
}

static BOOL IsK400(HANDLE h)
{
    for (int i = 0; i < g_cacheN; i++)
        if (g_cache[i].h == h) return g_cache[i].match;

    wchar_t path[512];
    if (!h || !GetDevicePath(h, path, 512)) return FALSE;   /* don't cache failures */
    BOOL match = PathMatches(path);
    if (g_cacheN < 32) { g_cache[g_cacheN].h = h; g_cache[g_cacheN].match = match; g_cacheN++; }
    return match;
}

static void ClearCache(void) { g_cacheN = 0; }

/* "\\?\HID#VID_046D&PID_404D&MI_00#7&...#{guid}" -> "VID_046D&PID_404D&MI_00" */
static void ExtractId(const wchar_t *path, wchar_t *out, int n)
{
    const wchar_t *a = wcschr(path, L'#');
    if (!a) { lstrcpynW(out, path, n); return; }
    a++;
    const wchar_t *b = wcschr(a, L'#');
    int len = b ? (int)(b - a) : lstrlenW(a);
    if (len >= n) len = n - 1;
    wmemcpy(out, a, len);
    out[len] = 0;
}

/* ------------------------------------------------------------------ */
/* tray + UI                                                           */
/* ------------------------------------------------------------------ */
static void TrimMemory(void)
{
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

/* ---- tray icon: loaded from the icon embedded in the exe (K400Speed.rc) ---- */
#define IDI_APPICON 1
static HICON g_icon;

static HICON LoadTrayIcon(HINSTANCE hi)
{
    HICON ic = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                 GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                 LR_DEFAULTCOLOR);
    return ic ? ic : LoadIconW(NULL, IDI_APPLICATION);     /* fallback if no resource */
}

static void AddTray(void)
{
    ZeroMemory(&g_nid, sizeof g_nid);
    g_nid.cbSize = sizeof g_nid;
    g_nid.hWnd = g_main;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = g_icon;
    lstrcpynW(g_nid.szTip, APP_NAME, 128);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static void ShowSettings(void)
{
    ShowWindow(g_main, SW_SHOWNORMAL);
    SetForegroundWindow(g_main);
}

static void UpdateSpeedLabel(void)
{
    wchar_t t[64];
    wsprintfW(t, L"Touchpad pointer speed: %d / 20", g_speed);
    SetWindowTextW(g_lbl, t);
}

static HWND Make(HWND parent, LPCWSTR cls, LPCWSTR txt, DWORD style, DWORD ex,
                 int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                             parent, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
    return c;
}

static void BuildUI(HWND h)
{
    g_lbl = Make(h, L"STATIC", L"", 0, 0, 12, 12, 316, 20, IDC_SPEEDLBL);
    g_track = Make(h, TRACKBAR_CLASSW, L"", TBS_AUTOTICKS | WS_TABSTOP, 0, 8, 34, 324, 32, IDC_TRACK);
    SendMessageW(g_track, TBM_SETRANGE, TRUE, MAKELONG(1, 20));
    SendMessageW(g_track, TBM_SETPOS, TRUE, g_speed);
    UpdateSpeedLabel();

    g_chkPrec = Make(h, L"BUTTON", L"Enhance pointer precision", BS_AUTOCHECKBOX | WS_TABSTOP, 0,
                     12, 74, 316, 22, IDC_PREC);
    SendMessageW(g_chkPrec, BM_SETCHECK, g_prec ? BST_CHECKED : BST_UNCHECKED, 0);

    Make(h, L"STATIC", L"Device match (text found in the touchpad's HID path):", 0, 0, 12, 108, 316, 18, 0);
    g_edit = Make(h, L"EDIT", g_match, ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 12, 128, 210, 24, IDC_MATCH);
    g_btnDetect = Make(h, L"BUTTON", L"Detect...", BS_PUSHBUTTON | WS_TABSTOP, 0, 230, 127, 98, 26, IDC_DETECT);
    g_lblDetect = Make(h, L"STATIC", L"", 0, 0, 12, 158, 316, 34, IDC_DETECTLBL);

    g_chkStartup = Make(h, L"BUTTON", L"Launch at startup", BS_AUTOCHECKBOX | WS_TABSTOP, 0, 12, 200, 316, 22, IDC_STARTUP);
    SendMessageW(g_chkStartup, BM_SETCHECK, IsStartupEnabled() ? BST_CHECKED : BST_UNCHECKED, 0);
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == g_msgTaskbar && g_msgTaskbar) { AddTray(); return 0; }   /* explorer restarted */

    switch (m) {
    case WM_CREATE:
        g_main = h;
        BuildUI(h);
        g_ready = TRUE;
        AddTray();
        {
            RAWINPUTDEVICE rid = { 0x01, 0x02, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, h };
            RegisterRawInputDevices(&rid, 1, sizeof rid);
        }
        return 0;

    case WM_INPUT: {
        RAWINPUT ri;
        UINT sz = sizeof ri;
        if (GetRawInputData((HRAWINPUT)l, RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
            ri.header.dwType == RIM_TYPEMOUSE &&
            (ri.data.mouse.lLastX != 0 || ri.data.mouse.lLastY != 0))
        {
            if (g_detect) {
                wchar_t path[512], id[128], t[200];
                if (GetDevicePath(ri.header.hDevice, path, 512)) {
                    ExtractId(path, id, 128);
                    SetWindowTextW(g_edit, id);               /* triggers EN_CHANGE -> saved */
                    wsprintfW(t, L"Detected: %s", id);
                    SetWindowTextW(g_lblDetect, t);
                } else {
                    SetWindowTextW(g_lblDetect, L"Could not read device name; try again.");
                }
                g_detect = FALSE;
                SetWindowTextW(g_btnDetect, L"Detect...");
            } else {
                SwitchMode(IsK400(ri.header.hDevice));
            }
        }
        return DefWindowProcW(h, m, w, l);                    /* required for cleanup */
    }

    case WM_INPUT_DEVICE_CHANGE:
        ClearCache();
        return 0;

    case WM_HSCROLL:
        if ((HWND)l == g_track) {
            g_speed = (int)SendMessageW(g_track, TBM_GETPOS, 0, 0);
            UpdateSpeedLabel();
            SaveCfg();
            if (g_inK400) ApplyK400();
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_PREC:
            if (HIWORD(w) == BN_CLICKED) {
                g_prec = SendMessageW(g_chkPrec, BM_GETCHECK, 0, 0) == BST_CHECKED;
                SaveCfg();
                if (g_inK400) ApplyK400();
            }
            break;
        case IDC_STARTUP:
            if (HIWORD(w) == BN_CLICKED)
                SetStartup(SendMessageW(g_chkStartup, BM_GETCHECK, 0, 0) == BST_CHECKED);
            break;
        case IDC_MATCH:
            if (HIWORD(w) == EN_CHANGE && g_ready && g_edit) {
                GetWindowTextW(g_edit, g_match, 128);
                ClearCache();
                SaveCfg();
            }
            break;
        case IDC_DETECT:
            if (HIWORD(w) == BN_CLICKED) {
                g_detect = !g_detect;
                SetWindowTextW(g_btnDetect, g_detect ? L"Cancel" : L"Detect...");
                SetWindowTextW(g_lblDetect, g_detect
                    ? L"Now move ONLY the K400 Plus touchpad..." : L"");
            }
            break;
        case IDM_OPEN: ShowSettings(); break;
        case IDM_EXIT: DestroyWindow(h); break;
        }
        return 0;

    case WM_TRAY:
        if (l == WM_LBUTTONUP || l == WM_LBUTTONDBLCLK) {
            ShowSettings();
        } else if (l == WM_RBUTTONUP) {
            POINT pt; GetCursorPos(&pt);
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, IDM_OPEN, L"Settings");
            AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Exit");
            SetForegroundWindow(h);
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL);
            PostMessageW(h, WM_NULL, 0, 0);
            DestroyMenu(menu);
        }
        return 0;

    case WM_CLOSE:                       /* X button just hides to tray */
        g_detect = FALSE;
        SetWindowTextW(g_btnDetect, L"Detect...");
        ShowWindow(h, SW_HIDE);
        TrimMemory();
        return 0;

    case WM_DESTROY:
        SwitchMode(FALSE);               /* restore original settings */
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE hp, PWSTR cmd, int show)
{
    (void)hp; (void)cmd; (void)show;

    HANDLE mtx = CreateMutexW(NULL, TRUE, L"Local\\K400SpeedSwitcher");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_BAR_CLASSES };
    InitCommonControlsEx(&icc);

    LoadCfg();
    ReadSystem();                        /* remember the user's original settings */
    g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    g_icon = LoadTrayIcon(hi);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(IDI_APPICON));
    if (!wc.hIcon) wc.hIcon = g_icon;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"K400SpeedWnd";
    RegisterClassW(&wc);

    RECT r = { 0, 0, 340, 236 };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, style, FALSE);

    /* created hidden: the app lives in the tray until the user opens it */
    CreateWindowW(L"K400SpeedWnd", APP_NAME, style, CW_USEDEFAULT, CW_USEDEFAULT,
                  r.right - r.left, r.bottom - r.top, NULL, NULL, hi, NULL);
    TrimMemory();

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(g_main, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (g_icon) DestroyIcon(g_icon);
    if (mtx) CloseHandle(mtx);
    return 0;
}
