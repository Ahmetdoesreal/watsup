#include "common.h"
#include <shellapi.h>
#include <shlobj.h>
#include <cstdarg>
#include <cstdio>

AppState g_app;

static UINT g_taskbarCreatedMsg = 0;
static NOTIFYICONDATAW g_nid = {};
static bool g_trayAdded = false;
static CRITICAL_SECTION g_logCs;
static bool g_logReady = false;

enum MenuIds {
    IDM_TOGGLE = 1001,
    IDM_RELOAD = 1002,
    IDM_DEVTOOLS = 1003,
    IDM_AUTOSTART = 1004,
    IDM_EXIT = 1005
};

static std::wstring GetExePath() {
    wchar_t buf[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::wstring(buf, len);
}

static std::wstring GetExeDir() {
    std::wstring path = GetExePath();
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : path.substr(0, pos);
}

static std::wstring GetLocalAppDataDir() {
    wchar_t* p = nullptr;
    std::wstring res;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) {
        res = p;
        CoTaskMemFree(p);
    }
    return res;
}

static void WriteLogLine(const char* line) {
    if (!g_logReady || g_app.logPath.empty()) return;
    EnterCriticalSection(&g_logCs);

    HANDLE hFile = CreateFileW(
        g_app.logPath.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        char prefix[64];
        int plen = snprintf(prefix, sizeof(prefix), "[%04d-%02d-%02d %02d:%02d:%02d.%03d] ",
                            st.wYear, st.wMonth, st.wDay,
                            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        DWORD written = 0;
        if (plen > 0) {
            WriteFile(hFile, prefix, static_cast<DWORD>(plen), &written, nullptr);
        }
        WriteFile(hFile, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
        WriteFile(hFile, "\r\n", 2, &written, nullptr);
        CloseHandle(hFile);
    }

    LeaveCriticalSection(&g_logCs);
}

void LogInit() {
    InitializeCriticalSection(&g_logCs);
    g_logReady = true;

    std::wstring baseDir = GetLocalAppDataDir() + L"\\watsup";
    SHCreateDirectoryExW(nullptr, baseDir.c_str(), nullptr);
    g_app.logPath = baseDir + L"\\watsup.log";

    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (GetFileAttributesExW(g_app.logPath.c_str(), GetFileExInfoStandard, &fad)) {
        ULONGLONG sz = (static_cast<ULONGLONG>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        if (sz > 1024ULL * 1024ULL) {
            DeleteFileW(g_app.logPath.c_str());
        }
    }
}

void Log(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    WriteLogLine(buf);
}

void LogW(const wchar_t* fmt, ...) {
    wchar_t wbuf[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(wbuf, _TRUNCATE, fmt, ap);
    va_end(ap);

    char u8[2048];
    int n = WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, u8, sizeof(u8), nullptr, nullptr);
    if (n > 0) {
        WriteLogLine(u8);
    }
}

static void LoadConfig() {
    std::wstring exeDir = GetExeDir();
    g_app.iniPath = exeDir + L"\\watsup.ini";

    std::wstring localApp = GetLocalAppDataDir();
    std::wstring defChrome = localApp + L"\\Chromium\\Application\\chrome.exe";
    std::wstring defProfile = localApp + L"\\watsup\\profile";

    wchar_t buf[1024] = {};
    GetPrivateProfileStringW(L"watsup", L"chrome", defChrome.c_str(), buf, 1024, g_app.iniPath.c_str());
    g_app.chromePath = buf;

    GetPrivateProfileStringW(L"watsup", L"profile", defProfile.c_str(), buf, 1024, g_app.iniPath.c_str());
    g_app.profilePath = buf;

    GetPrivateProfileStringW(L"watsup", L"icon", L"", buf, 1024, g_app.iniPath.c_str());
    g_app.iconPath = buf;

    UINT cdp = GetPrivateProfileIntW(L"watsup", L"cdp", 1, g_app.iniPath.c_str());
    g_app.cdpEnabled = (cdp != 0);
}

static bool IsAutostartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    LSTATUS st = RegQueryValueExW(hKey, L"watsup", nullptr, &type, nullptr, &size);
    RegCloseKey(hKey);
    return (st == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ));
}

static void SetAutostartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                        0, nullptr, 0, KEY_SET_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        std::wstring val = L"\"" + GetExePath() + L"\" --autostart";
        DWORD bytes = static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t));
        RegSetValueExW(hKey, L"watsup", 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()), bytes);
    } else {
        RegDeleteValueW(hKey, L"watsup");
    }
    RegCloseKey(hKey);
}

static void ApplyTrayUpdate() {
    if (!g_app.trayHwnd) return;

    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_app.trayHwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon = g_app.trayIcon;

    if (!g_app.statusText.empty()) {
        wcsncpy_s(g_nid.szTip, g_app.statusText.c_str(), _TRUNCATE);
    } else if (g_app.unreadCount > 0) {
        swprintf_s(g_nid.szTip, L"WhatsApp (%d)", g_app.unreadCount);
    } else {
        wcscpy_s(g_nid.szTip, L"WhatsApp");
    }

    if (!g_trayAdded) {
        if (Shell_NotifyIconW(NIM_ADD, &g_nid)) {
            g_trayAdded = true;
        }
    } else {
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    }
}

void UpdateTrayIcon(int unread, bool force) {
    if (unread < 0) unread = 0;
    g_app.unreadCount = unread;

    if (force || unread != g_app.currentIconUnread || !g_app.trayIcon) {
        HICON nextIcon = CreateBadgeIcon(unread);
        if (nextIcon) {
            HICON oldIcon = g_app.trayIcon;
            g_app.trayIcon = nextIcon;
            g_app.currentIconUnread = unread;
            ApplyTrayUpdate();
            UpdateTaskbarOverlay(unread);
            if (oldIcon) DestroyIcon(oldIcon);
            return;
        }
    }
    ApplyTrayUpdate();
    UpdateTaskbarOverlay(unread);
}

void UpdateTrayTooltip(const wchar_t* customText) {
    if (customText && *customText) {
        g_app.statusText = customText;
    } else {
        g_app.statusText.clear();
    }
    ApplyTrayUpdate();
}

static void ShowTrayMenu(HWND hwnd) {
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    AppendMenuW(hMenu, MF_STRING, IDM_TOGGLE, L"Göster / Gizle");
    AppendMenuW(hMenu, MF_STRING, IDM_RELOAD, L"Sayfayı Yenile");
    AppendMenuW(hMenu, MF_STRING, IDM_DEVTOOLS, L"DevTools Aç");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);

    UINT autoFlags = MF_STRING | (IsAutostartEnabled() ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(hMenu, autoFlags, IDM_AUTOSTART, L"Windows ile Başlat");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, IDM_EXIT, L"Çıkış");

    POINT pt = {};
    GetCursorPos(&pt);

    SetForegroundWindow(hwnd);
    UINT cmd = TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                              pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(hMenu);

    switch (cmd) {
        case IDM_TOGGLE:
            ToggleChromeWindow();
            break;
        case IDM_RELOAD:
            ReloadChrome();
            break;
        case IDM_DEVTOOLS:
            OpenDevTools();
            break;
        case IDM_AUTOSTART:
            SetAutostartEnabled(!IsAutostartEnabled());
            break;
        case IDM_EXIT:
            DestroyWindow(hwnd);
            break;
        default:
            break;
    }
}

static LRESULT CALLBACK TrayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_taskbarCreatedMsg != 0 && msg == g_taskbarCreatedMsg) {
        g_trayAdded = false;
        ApplyTrayUpdate();
        return 0;
    }

    switch (msg) {
        case WM_APP_TRAY:
            if (lParam == WM_LBUTTONUP) {
                ToggleChromeWindow();
            } else if (lParam == WM_RBUTTONUP) {
                ShowTrayMenu(hwnd);
            }
            return 0;

        case WM_APP_SHOW:
            ShowChromeWindow();
            return 0;

        case WM_APP_MINIMIZE_TO_TRAY: {
            HWND target = reinterpret_cast<HWND>(lParam);
            if (target && IsWindow(target)) {
                ShowWindow(target, SW_HIDE);
            }
            return 0;
        }

        case WM_APP_CDP_MSG: {
            auto* s = reinterpret_cast<std::string*>(lParam);
            if (s) {
                if (static_cast<UINT>(wParam) == g_app.generation) {
                    CdpHandleMessage(*s);
                }
                delete s;
            }
            return 0;
        }

        case WM_APP_CHROME_EXIT:
            OnChromeExitMsg(static_cast<UINT>(wParam));
            return 0;

        case WM_TIMER:
            if (wParam == IDT_WINDOW_SCAN) {
                ScanForChromeWindow();
            } else if (wParam == IDT_TITLE_FALLBACK) {
                CheckTitleFallback();
            }
            return 0;

        case WM_ENDSESSION:
            if (wParam == TRUE) {
                ShutdownChrome();
            }
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, IDT_WINDOW_SCAN);
            KillTimer(hwnd, IDT_TITLE_FALLBACK);
            if (g_trayAdded) {
                Shell_NotifyIconW(NIM_DELETE, &g_nid);
                g_trayAdded = false;
            }
            ShutdownChrome();
            if (g_app.trayIcon) {
                DestroyIcon(g_app.trayIcon);
                g_app.trayIcon = nullptr;
            }
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, PWSTR lpCmdLine, int /*nCmdShow*/) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    HANDLE hMutex = CreateMutexW(nullptr, FALSE, L"Local\\watsup_tray_mutex");
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"WatsupTrayWnd", nullptr);
        if (existing) {
            PostMessageW(existing, WM_APP_SHOW, 0, 0);
        }
        CloseHandle(hMutex);
        CoUninitialize();
        return 0;
    }

    LogInit();
    LoadConfig();
    InitIconEngine();

    g_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = TrayWndProc;
    wc.hInstance = hInstance;
    wc.hIcon = GetAppIconBig();
    wc.hIconSm = GetAppIconSmall();
    wc.lpszClassName = L"WatsupTrayWnd";
    RegisterClassExW(&wc);

    g_app.trayHwnd = CreateWindowExW(
        0, L"WatsupTrayWnd", L"watsup",
        WS_OVERLAPPEDWINDOW,
        0, 0, 0, 0,
        nullptr, nullptr, hInstance, nullptr);

    if (!g_app.trayHwnd) {
        Log("CreateWindowExW failed (%lu)", GetLastError());
        ShutdownIconEngine();
        if (hMutex) CloseHandle(hMutex);
        CoUninitialize();
        return 1;
    }

    UpdateTrayIcon(0, true);
    SetTimer(g_app.trayHwnd, IDT_WINDOW_SCAN, 1000, nullptr);
    SetTimer(g_app.trayHwnd, IDT_TITLE_FALLBACK, 2000, nullptr);

    if (!InitChromeJob()) {
        Log("InitChromeJob failed (%lu)", GetLastError());
    }

    bool autostart = (lpCmdLine && wcsstr(lpCmdLine, L"--autostart") != nullptr);
    LaunchChrome(autostart);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    ShutdownIconEngine();
    if (hMutex) CloseHandle(hMutex);
    CoUninitialize();
    return 0;
}
