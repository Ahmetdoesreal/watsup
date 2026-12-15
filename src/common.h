#pragma once
#include <windows.h>
#include <string>

#define WM_APP_TRAY             (WM_APP + 1)
#define WM_APP_SHOW             (WM_APP + 2)
#define WM_APP_CDP_MSG          (WM_APP + 3)
#define WM_APP_CHROME_EXIT      (WM_APP + 4)
#define WM_APP_MINIMIZE_TO_TRAY (WM_APP + 5)

#define IDT_TITLE_FALLBACK      1
#define IDT_WINDOW_SCAN         2

struct AppState {
    HWND trayHwnd = nullptr;
    HWND chromeHwnd = nullptr;

    HANDLE jobHandle = nullptr;
    HANDLE chromeProcess = nullptr;
    DWORD chromePid = 0;

    HANDLE pipeWrite = INVALID_HANDLE_VALUE;
    HANDLE pipeRead = INVALID_HANDLE_VALUE;
    HANDLE readerThread = nullptr;
    HANDLE waitHandle = nullptr;

    HWINEVENTHOOK hookShow = nullptr;
    HWINEVENTHOOK hookMin = nullptr;

    UINT generation = 0;
    ULONGLONG launchTick = 0;

    bool startHidden = false;
    bool userRequestedShow = false;
    bool exiting = false;
    bool gaveUp = false;
    int quickExitCount = 0;

    int unreadCount = 0;
    int currentIconUnread = -1;
    HICON trayIcon = nullptr;
    std::wstring statusText;

    std::wstring chromePath;
    std::wstring profilePath;
    std::wstring logPath;
    std::wstring iniPath;
    std::wstring iconPath;
    bool cdpEnabled = true;
};

extern AppState g_app;

// Logging (main.cpp)
void LogInit();
void Log(const char* fmt, ...);
void LogW(const wchar_t* fmt, ...);

// Tray UI (main.cpp)
void UpdateTrayIcon(int unread, bool force = false);
void UpdateTrayTooltip(const wchar_t* customText = nullptr);

// Icon (icon.cpp)
void InitIconEngine();
void ShutdownIconEngine();
HICON CreateBadgeIcon(int unread);
HICON CreateOverlayBadgeIcon(int unread);
HICON GetAppIconBig();
HICON GetAppIconSmall();

// Chrome management (chrome.cpp)
void UpdateTaskbarOverlay(int unread, bool force = false);
bool InitChromeJob();
bool LaunchChrome(bool hidden);
void ShutdownChrome();
void ToggleChromeWindow();
void ShowChromeWindow();
void HideChromeWindow();
void ReloadChrome();
void OpenDevTools();
void OnChromeExitMsg(UINT gen);
void ScanForChromeWindow();
void CheckTitleFallback();
bool IsWindowVisibleOnScreen(HWND hwnd);

// CDP (cdp.cpp)
void CdpReset();
void CdpStartDiscovery();
void CdpHandleMessage(const std::string& msg);
bool CdpHasSession();
void CdpSendReload();
void CdpSendClose();
bool CdpSendRaw(const std::string& json);
