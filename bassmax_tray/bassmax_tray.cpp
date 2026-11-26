// bassmax_tray.cpp  —  BassMax 独立托盘图标 (不依赖任何播放器)
//
// 为什么需要它: DShow 版的托盘是滤镜 DLL 内部起的线程, 只有 DirectShow 播放器
// (MPC-HC / PotPlayer) 建了图才会出现。mpv 用的是内置滤镜 af_bassmax, 没有 DShow
// 实例, 所以右下角什么都不显示。这个程序独立常驻, 谁在放音都管。
//
// 交互 (刻意极简):
//   左键单击  -> 开/关总开关
//   右键单击  -> 开/关总开关   (两个键都只切开关, 不弹菜单)
//   左键双击  -> 同中键: 弹菜单 (设置 / 退出)
//   中键单击  -> 菜单 (设置 / 退出)   <- 唯一的退出入口
//   菜单里的「设置」才打开设置窗口, 双击不直接开, 保证两种手势看到的 UI 完全一致。
//
// 由 mplayerl.exe 启动时带 --follow <exe名[,exe名]>: 播放器退出后自己也退出,
// 所以不需要开机自启, 也不会留下一个没人用的常驻图标。
// 不带 --follow 手动启动 = 原来的常驻行为。
//
// 状态来源与出口都是 HKCU\Software\BassMax\Enabled (REG_SZ "0"/"1"),
// 和 DShow 滤镜、bassmax_relay.exe、mpv 的 af_bassmax 读的是同一份值:
//   - 托盘切了 -> 各处 200/400 ms 内自己跟上
//   - 别处改了 -> 托盘的 500 ms 轮询跟上 (图标跟着变色)
//
// 双击为什么不会把状态来回切两次: 双击的消息序列是
//   LBUTTONUP(切一次) -> LBUTTONDBLCLK(弹菜单) -> LBUTTONUP(又切一次)
// 正好抵消, 净效果是"状态不变 + 弹出菜单"。所以不用加 500ms 延时去等双击判定。
//
// 2026-11-26: 双击原本直接调 OpenSettings() 打开 rundll32 的设置窗口, 和中键弹菜单
// 是两套 UI, 用户看到"两种显示不一样"。统一成双击 = 中键, 都走 ShowMenu(),
// 菜单里点「设置」才进 OpenSettings() —— 两种手势走到设置窗口的路径从此完全相同。

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define IDI_ON        101
#define IDI_OFF       102

#define WM_TRAY       (WM_APP + 1)
#define TIMER_POLL    1
#define POLL_MS       500

#define IDM_SETTINGS  40001
#define IDM_QUIT      40003

static const wchar_t* kKey       = L"Software\\BassMax";
static const wchar_t* kRunKey    = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunVal    = L"BassMaxTray";
static const wchar_t* kAxClsid   =
    L"CLSID\\{C41F7D22-6B18-4A93-8E52-1D7A4F60C9B1}\\InprocServer32";
static const wchar_t* kWndClass  = L"BassMaxTrayWnd";

static NOTIFYICONDATAW g_nid     = {};
static HICON            g_icoOn  = nullptr;
static HICON            g_icoOff = nullptr;
static HMENU            g_menu   = nullptr;
static bool             g_on     = true;
static UINT             g_taskbarCreated = 0;

// ---------------------------------------------------------------- 注册表读写
// 值类型与 bassmax_settings.cpp 保持一致: REG_SZ 的 "0"/"1"
// (手改注册表 / CLI / DShow 三边都这么写, 这里跟着走)
static bool ReadEnabled()
{
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kKey, 0, KEY_READ, &hk) != ERROR_SUCCESS)
        return true;                       // 键都没有: 当开启 (与默认值一致)

    wchar_t buf[64] = {};
    DWORD  cb = sizeof(buf) - sizeof(wchar_t), type = 0;
    bool   on = true;
    if (RegQueryValueExW(hk, L"Enabled", nullptr, &type, (BYTE*)buf, &cb) == ERROR_SUCCESS) {
        if (type == REG_SZ || type == REG_EXPAND_SZ) {
            on = wcstod(buf, nullptr) != 0.0;
        } else if (type == REG_DWORD && cb >= sizeof(DWORD)) {
            on = *(const DWORD*)buf != 0;
        }
    }
    RegCloseKey(hk);
    return on;
}

static void WriteEnabled(bool on)
{
    HKEY hk = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kKey, 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &hk, nullptr) != ERROR_SUCCESS)
        return;
    const wchar_t* v = on ? L"1" : L"0";
    RegSetValueExW(hk, L"Enabled", 0, REG_SZ, (const BYTE*)v,
                   (DWORD)((wcslen(v) + 1) * sizeof(wchar_t)));
    RegCloseKey(hk);
}

// ---------------------------------------------------------------- 图标与提示
static void RefreshIcon(bool repaint)
{
    wchar_t* tip = nullptr;
    wchar_t  buf[128];
    swprintf_s(buf, L"BassMax · %s\n左键/右键 开关　　双击/中键 菜单",
               g_on ? L"已开启" : L"已关闭");
    tip = buf;

    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.hIcon  = g_on ? g_icoOn : g_icoOff;
    if (!g_nid.hIcon) g_nid.hIcon = g_icoOn;
    if (!g_nid.hIcon) g_nid.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
    wcscpy_s(g_nid.szTip, tip);

    if (repaint && g_nid.hWnd)
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void Toggle()
{
    g_on = !g_on;
    WriteEnabled(g_on);
    RefreshIcon(true);
}

// ---------------------------------------------------------------- 设置窗口
// 设置对话框在 bassmax_dshow.ax 里 (同一份 UI/同一份注册表), 用系统自带的
// rundll32 调它的导出 BassMaxConfig。ax 路径按三级兜底找。
static bool FindAx(wchar_t* out, DWORD cch)
{
    // 1) 已注册的 CLSID 路径 (最准: 跟着实际安装位置走)
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, kAxClsid, 0, KEY_READ, &hk) == ERROR_SUCCESS) {
        DWORD cb = cch * sizeof(wchar_t), type = 0;
        LONG  r  = RegQueryValueExW(hk, nullptr, nullptr, &type, (BYTE*)out, &cb);
        RegCloseKey(hk);
        if (r == ERROR_SUCCESS && out[0] && GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES)
            return true;
    }

    // 2) 和自己的 exe 放一起
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    wchar_t* slash = wcsrchr(self, L'\\');
    if (slash) {
        *(slash + 1) = 0;
        swprintf_s(out, cch, L"%sbassmax_dshow.ax", self);
        if (GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES)
            return true;
    }

    // 3) 注册表里手写的兜底项
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kKey, 0, KEY_READ, &hk) == ERROR_SUCCESS) {
        DWORD cb = cch * sizeof(wchar_t), type = 0;
        LONG  r  = RegQueryValueExW(hk, L"AxPath", nullptr, &type, (BYTE*)out, &cb);
        RegCloseKey(hk);
        if (r == ERROR_SUCCESS && out[0] && GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES)
            return true;
    }
    return false;
}

static void OpenSettings()
{
    wchar_t ax[MAX_PATH] = {};
    if (!FindAx(ax, MAX_PATH)) {
        MessageBoxW(nullptr,
            L"找不到 bassmax_dshow.ax。\n\n"
            L"设置窗口在滤镜 DLL 里, 请确认 BassMax 已经安装"
            L"(注册表里应有 CLSID\\{C41F7D22-...}\\InprocServer32)。",
            L"BassMax", MB_ICONINFORMATION);
        return;
    }
    wchar_t args[MAX_PATH + 64];
    swprintf_s(args, L"\"%s\",BassMaxConfig", ax);
    ShellExecuteW(nullptr, L"open", L"rundll32.exe", args, nullptr, SW_SHOWNORMAL);
}

// ---------------------------------------------------------------- 跟随播放器
// 托盘现在由 mplayerl.exe 拉起, 生命周期跟着播放器走, 所以不再需要开机自启;
// 老版本写进 Run 的值顺手清掉, 免得开机留一个空跑的图标。
static void DeleteLegacyStartup()
{
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
        RegDeleteValueW(hk, kRunVal);
        RegCloseKey(hk);
    }
}

// --follow 的进程名白名单 (逗号分隔, 大小写不敏感)
static wchar_t   g_follow[512] = {};
static bool      g_followArmed = false;      // 已经见过播放器
static ULONGLONG g_followStart = 0;
static ULONGLONG g_absentSince = 0;

static bool PlayerRunning()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return true;                         // 查不到就当作还在, 不要误杀自己

    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    bool found = false;

    if (Process32FirstW(snap, &pe)) {
        do {
            const wchar_t* p = g_follow;
            while (*p && !found) {
                const wchar_t* q = p;
                while (*q && *q != L',') q++;
                size_t n = (size_t)(q - p);
                if (n && _wcsnicmp(pe.szExeFile, p, n) == 0 && pe.szExeFile[n] == 0)
                    found = true;
                p = (*q == L',') ? q + 1 : q;
            }
        } while (!found && Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

// 返回 false = 该收工了
static bool FollowTick()
{
    ULONGLONG now = GetTickCount64();

    if (PlayerRunning()) {
        g_followArmed = true;
        g_absentSince = 0;
        return true;
    }
    if (!g_followArmed)                      // 播放器还没起来: 最多等 30 s
        return now - g_followStart <= 30000;
    if (g_absentSince == 0) {                // 刚消失, 先记时间 (播放器切歌/重开有间隙)
        g_absentSince = now;
        return true;
    }
    return now - g_absentSince <= 2500;      // 连续 2.5 s 没有播放器进程才退
}

// ---------------------------------------------------------------- 菜单 (中键)
static void ShowMenu(HWND hwnd)
{
    if (!g_menu) {
        g_menu = CreatePopupMenu();
        AppendMenuW(g_menu, MF_STRING, IDM_SETTINGS, L"设置(&S)…");
        AppendMenuW(g_menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(g_menu, MF_STRING, IDM_QUIT,     L"退出(&X)");
    }

    POINT pt;
    GetCursorPos(&pt);
    // 菜单要能被关掉: 先 SetForegroundWindow, 否则点空白处不消失
    SetForegroundWindow(hwnd);
    TrackPopupMenu(g_menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
}

// ---------------------------------------------------------------- 窗口过程
static LRESULT CALLBACK TrayProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_TRAY:
        switch (LOWORD(l)) {
        case WM_LBUTTONUP:      Toggle();       return 0;   // 左键: 开关
        case WM_RBUTTONUP:      Toggle();       return 0;   // 右键: 开关
        case WM_LBUTTONDBLCLK:  ShowMenu(hwnd); return 0;   // 双击: 同中键, 弹菜单
        case WM_MBUTTONUP:      ShowMenu(hwnd); return 0;   // 中键: 菜单
        }
        return 0;

    case WM_TIMER:
        if (w == TIMER_POLL) {
            // 别处改了注册表 (DShow 属性页 / mpv 滤镜 / CLI) -> 图标跟着变
            bool on = ReadEnabled();
            if (on != g_on) {
                g_on = on;
                RefreshIcon(true);
            }
            if (g_follow[0] && !FollowTick())
                DestroyWindow(hwnd);         // 播放器没了: 自己收工
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDM_SETTINGS: OpenSettings();               return 0;
        case IDM_QUIT:     DestroyWindow(hwnd);          return 0;
        }
        return 0;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, TIMER_POLL);
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }

    // 资源管理器重启后托盘会清空, 收到广播就重新挂上
    if (g_taskbarCreated && msg == g_taskbarCreated) {
        Shell_NotifyIconW(NIM_ADD, &g_nid);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

// ---------------------------------------------------------------- 入口
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int)
{
    // --follow <exe名[,exe名]>  : 跟随播放器 (由 mplayerl.exe 传入)
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; i++) {
            if (_wcsicmp(argv[i], L"--follow") == 0 && i + 1 < argc) {
                wcsncpy_s(g_follow, argv[++i], _TRUNCATE);
            } else if (_wcsnicmp(argv[i], L"--follow=", 9) == 0) {
                wcsncpy_s(g_follow, argv[i] + 9, _TRUNCATE);
            }
        }
        LocalFree(argv);
    }

    // 单实例: 已经有一个在跑就直接退出 (不弹窗, 免得开机时烦人)
    HANDLE once = CreateMutexW(nullptr, FALSE, L"Local\\BassMaxTraySingleton");
    if (once && GetLastError() == ERROR_ALREADY_EXISTS)
        return 0;

    if (g_follow[0]) {
        g_followStart = GetTickCount64();
        DeleteLegacyStartup();
    }

    // 让 SM_CXSMICON 按真实 DPI 给尺寸, 高分屏图标才不发虚
    SetProcessDPIAware();

    const int cx = GetSystemMetrics(SM_CXSMICON);
    const int cy = GetSystemMetrics(SM_CYSMICON);
    g_icoOn  = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_ON),  IMAGE_ICON, cx, cy, 0);
    g_icoOff = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_OFF), IMAGE_ICON, cx, cy, 0);
    if (!g_icoOff) g_icoOff = g_icoOn;
    if (!g_icoOn)  g_icoOn  = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc   = TrayProc;
    wc.hInstance     = hInst;
    wc.lpszClassName = kWndClass;
    RegisterClassExW(&wc);

    // 普通隐藏窗口 (不用 HWND_MESSAGE: 那类窗口在部分系统上收不到托盘回调)
    HWND hwnd = CreateWindowExW(0, kWndClass, L"BassMaxTray", 0, 0, 0, 0, 0,
                                nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;

    g_on = ReadEnabled();

    g_nid = {};
    g_nid.cbSize           = sizeof(g_nid);
    g_nid.hWnd             = hwnd;
    g_nid.uID              = 1;
    g_nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    RefreshIcon(false);
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    SetTimer(hwnd, TIMER_POLL, POLL_MS, nullptr);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    if (g_menu) DestroyMenu(g_menu);
    if (g_icoOn  && g_icoOn  != g_icoOff) DestroyIcon(g_icoOn);
    if (g_icoOff) DestroyIcon(g_icoOff);
    if (once) CloseHandle(once);
    return 0;
}
