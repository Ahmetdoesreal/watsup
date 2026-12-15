#include "common.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <propkey.h>
#include <propvarutil.h>
#include <cstdint>
#include <vector>
#include <cstring>

static HWND g_identityAppliedHwnd = nullptr;
static ITaskbarList3* g_taskbarList = nullptr;
static HWND g_lastOverlayHwnd = nullptr;
static int g_lastOverlayUnread = -1;

void UpdateTaskbarOverlay(int unread, bool force) {
    if (!g_app.chromeHwnd || !IsWindow(g_app.chromeHwnd) || !IsWindowVisible(g_app.chromeHwnd)) {
        return;
    }
    if (!force && g_lastOverlayHwnd == g_app.chromeHwnd && g_lastOverlayUnread == unread) {
        return;
    }

    if (!g_taskbarList) {
        ITaskbarList3* tbl = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&tbl))) && tbl) {
            if (SUCCEEDED(tbl->HrInit())) {
                g_taskbarList = tbl;
            } else {
                tbl->Release();
            }
        }
    }
    if (!g_taskbarList) return;

    if (unread <= 0) {
        g_taskbarList->SetOverlayIcon(g_app.chromeHwnd, nullptr, L"");
    } else {
        HICON hOv = CreateOverlayBadgeIcon(unread);
        if (hOv) {
            wchar_t desc[32];
            swprintf_s(desc, L"%d okunmamış mesaj", unread);
            g_taskbarList->SetOverlayIcon(g_app.chromeHwnd, hOv, desc);
            DestroyIcon(hOv);
        }
    }
    g_lastOverlayHwnd = g_app.chromeHwnd;
    g_lastOverlayUnread = unread;
}

struct ReaderParams {
    HANDLE hRead;
    UINT generation;
};

static bool IsProcessInOurJob(DWORD pid) {
    if (pid == 0 || !g_app.jobHandle) return false;
    if (pid == g_app.chromePid) return true;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;
    BOOL inJob = FALSE;
    BOOL ok = IsProcessInJob(hProc, g_app.jobHandle, &inJob);
    CloseHandle(hProc);
    return ok && inJob;
}

static bool IsCandidateChromeWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return false;

    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, 64) == 0) return false;
    if (wcscmp(cls, L"Chrome_WidgetWin_1") != 0) return false;

    if (GetWindow(hwnd, GW_OWNER) != nullptr) return false;

    RECT rc = {};
    if (!GetWindowRect(hwnd, &rc)) return false;
    if ((rc.right - rc.left) <= 100) return false;

    wchar_t title[256] = {};
    GetWindowTextW(hwnd, title, 256);
    if (wcsncmp(title, L"DevTools", 8) == 0) return false;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return IsProcessInOurJob(pid);
}

static void ApplyWindowIcons(HWND hwnd) {
    HICON bigIcon = GetAppIconBig();
    HICON smallIcon = GetAppIconSmall();
    if (bigIcon) {
        SendMessageTimeoutW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(bigIcon),
                            SMTO_ABORTIFHUNG, 500, nullptr);
    }
    if (smallIcon) {
        SendMessageTimeoutW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon),
                            SMTO_ABORTIFHUNG, 500, nullptr);
    }
}

static void ApplyTaskbarIdentity(HWND hwnd) {
    wchar_t exeBuf[MAX_PATH] = {};
    DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    std::wstring exePath(exeBuf, exeLen);

    IPropertyStore* store = nullptr;
    HRESULT hr = SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&store));
    Log("taskbar identity store hr=0x%08lx", hr);
    if (SUCCEEDED(hr) && store) {
        auto setStr = [&](REFPROPERTYKEY key, const wchar_t* val) {
            PROPVARIANT pv;
            HRESULT h = InitPropVariantFromString(val, &pv);
            if (SUCCEEDED(h)) {
                h = store->SetValue(key, pv);
                PropVariantClear(&pv);
            }
            Log("taskbar identity set hr=0x%08lx", h);
        };

        std::wstring relaunchCmd = L"\"" + exePath + L"\"";
        std::wstring relaunchIcon = exePath + L",-1";
        setStr(PKEY_AppUserModel_RelaunchCommand, relaunchCmd.c_str());
        setStr(PKEY_AppUserModel_RelaunchDisplayNameResource, L"WhatsApp");
        setStr(PKEY_AppUserModel_RelaunchIconResource, relaunchIcon.c_str());
        setStr(PKEY_AppUserModel_ID, L"Deniz.Watsup");

        hr = store->Commit();
        Log("taskbar identity hr=0x%08lx", hr);
        store->Release();
    }

    ApplyWindowIcons(hwnd);
}

static void OnChromeWindowFound(HWND hwnd) {
    g_app.chromeHwnd = hwnd;
    if (hwnd != g_identityAppliedHwnd) {
        g_identityAppliedHwnd = hwnd;
        ApplyTaskbarIdentity(hwnd);
        UpdateTaskbarOverlay(g_app.unreadCount, true);
    }
}

static void CALLBACK WinEventProc(
    HWINEVENTHOOK /*hWinEventHook*/,
    DWORD event,
    HWND hwnd,
    LONG idObject,
    LONG idChild,
    DWORD /*idEventThread*/,
    DWORD /*dwmsEventTime*/)
{
    if (event == EVENT_OBJECT_SHOW) {
        if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF || !hwnd) return;
        if (IsCandidateChromeWindow(hwnd)) {
            OnChromeWindowFound(hwnd);
            if (g_app.startHidden && !g_app.userRequestedShow &&
                (GetTickCount64() - g_app.launchTick) < 10000) {
                ShowWindow(hwnd, SW_HIDE);
            }
        }
    } else if (event == EVENT_SYSTEM_MINIMIZESTART) {
        if (hwnd && hwnd == g_app.chromeHwnd) {
            PostMessageW(g_app.trayHwnd, WM_APP_MINIMIZE_TO_TRAY, 0, reinterpret_cast<LPARAM>(hwnd));
        }
    }
}

static BOOL CALLBACK EnumWindowsScanProc(HWND hwnd, LPARAM /*lParam*/) {
    if (IsCandidateChromeWindow(hwnd)) {
        OnChromeWindowFound(hwnd);
        if (g_app.startHidden && !g_app.userRequestedShow &&
            (GetTickCount64() - g_app.launchTick) < 10000 && IsWindowVisible(hwnd)) {
            ShowWindow(hwnd, SW_HIDE);
        }
        return FALSE;
    }
    return TRUE;
}

void ScanForChromeWindow() {
    if (!g_app.chromeProcess) return;
    if (g_app.chromeHwnd && IsWindow(g_app.chromeHwnd)) {
        if (g_app.startHidden && !g_app.userRequestedShow &&
            (GetTickCount64() - g_app.launchTick) < 10000 && IsWindowVisible(g_app.chromeHwnd)) {
            ShowWindow(g_app.chromeHwnd, SW_HIDE);
        }
        HICON expectedSmall = GetAppIconSmall();
        if (expectedSmall) {
            DWORD_PTR curIcon = 0;
            if (SendMessageTimeoutW(g_app.chromeHwnd, WM_GETICON, ICON_SMALL, 0,
                                    SMTO_ABORTIFHUNG, 200, &curIcon)) {
                if (reinterpret_cast<HICON>(curIcon) != expectedSmall) {
                    ApplyWindowIcons(g_app.chromeHwnd);
                }
            }
        }
        return;
    }
    g_app.chromeHwnd = nullptr;
    EnumWindows(EnumWindowsScanProc, 0);
}

static DWORD WINAPI ReaderThreadProc(LPVOID param) {
    ReaderParams* rp = static_cast<ReaderParams*>(param);
    HANDLE hRead = rp->hRead;
    UINT gen = rp->generation;
    delete rp;

    std::string buffer;
    char chunk[4096];
    for (;;) {
        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hRead, chunk, sizeof(chunk), &bytesRead, nullptr);
        if (!ok || bytesRead == 0) {
            break;
        }
        buffer.append(chunk, bytesRead);
        size_t start = 0;
        for (;;) {
            size_t nul = buffer.find('\0', start);
            if (nul == std::string::npos) break;
            if (nul > start) {
                auto* msg = new std::string(buffer.data() + start, nul - start);
                if (!PostMessageW(g_app.trayHwnd, WM_APP_CDP_MSG, static_cast<WPARAM>(gen),
                                  reinterpret_cast<LPARAM>(msg))) {
                    delete msg;
                }
            }
            start = nul + 1;
        }
        if (start > 0) {
            buffer.erase(0, start);
        }
    }

    if (g_app.trayHwnd) {
        PostMessageW(g_app.trayHwnd, WM_APP_CHROME_EXIT, static_cast<WPARAM>(gen), 0);
    }
    return 0;
}

static void CALLBACK WaitExitCallback(PVOID lpParameter, BOOLEAN /*TimerOrWaitFired*/) {
    UINT gen = static_cast<UINT>(reinterpret_cast<ULONG_PTR>(lpParameter));
    if (g_app.trayHwnd) {
        PostMessageW(g_app.trayHwnd, WM_APP_CHROME_EXIT, static_cast<WPARAM>(gen), 0);
    }
}

static void UnhookEvents() {
    if (g_app.hookShow) {
        UnhookWinEvent(g_app.hookShow);
        g_app.hookShow = nullptr;
    }
    if (g_app.hookMin) {
        UnhookWinEvent(g_app.hookMin);
        g_app.hookMin = nullptr;
    }
}

static void CleanupLaunchResources() {
    UnhookEvents();

    if (g_app.waitHandle) {
        UnregisterWaitEx(g_app.waitHandle, INVALID_HANDLE_VALUE);
        g_app.waitHandle = nullptr;
    }

    if (g_app.pipeWrite != INVALID_HANDLE_VALUE) {
        CloseHandle(g_app.pipeWrite);
        g_app.pipeWrite = INVALID_HANDLE_VALUE;
    }

    if (g_app.readerThread) {
        if (WaitForSingleObject(g_app.readerThread, 1500) == WAIT_TIMEOUT) {
            CancelSynchronousIo(g_app.readerThread);
            WaitForSingleObject(g_app.readerThread, 1000);
        }
        CloseHandle(g_app.readerThread);
        g_app.readerThread = nullptr;
    }

    if (g_app.pipeRead != INVALID_HANDLE_VALUE) {
        CloseHandle(g_app.pipeRead);
        g_app.pipeRead = INVALID_HANDLE_VALUE;
    }

    if (g_app.chromeProcess) {
        CloseHandle(g_app.chromeProcess);
        g_app.chromeProcess = nullptr;
    }

    g_app.chromePid = 0;
    g_app.chromeHwnd = nullptr;
    g_identityAppliedHwnd = nullptr;
    g_lastOverlayHwnd = nullptr;
    g_lastOverlayUnread = -1;
}

bool InitChromeJob() {
    g_app.jobHandle = CreateJobObjectW(nullptr, nullptr);
    if (!g_app.jobHandle) return false;

    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli = {};
    jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(g_app.jobHandle, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli))) {
        CloseHandle(g_app.jobHandle);
        g_app.jobHandle = nullptr;
        return false;
    }
    return true;
}

bool LaunchChrome(bool hidden) {
    if (g_app.exiting) return false;

    DWORD attr = GetFileAttributesW(g_app.chromePath.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        LogW(L"Chrome bulunamadi: %s", g_app.chromePath.c_str());
        g_app.gaveUp = true;
        UpdateTrayTooltip(L"WhatsApp – Chromium bulunamadı");
        return false;
    }

    SHCreateDirectoryExW(nullptr, g_app.profilePath.c_str(), nullptr);

    CleanupLaunchResources();
    CdpReset();

    g_app.generation++;
    g_app.launchTick = GetTickCount64();
    g_app.startHidden = hidden;
    g_app.userRequestedShow = !hidden;
    g_app.gaveUp = false;
    UpdateTrayTooltip(nullptr);

    std::wstring cmd = L"\"";
    cmd += g_app.chromePath;
    cmd += L"\" --app=https://web.whatsapp.com --user-data-dir=\"";
    cmd += g_app.profilePath;
    cmd += L"\"";
    if (g_app.cdpEnabled) {
        cmd += L" --remote-debugging-pipe";
    }
    cmd += L" --no-first-run --no-default-browser-check"
           L" --disable-background-timer-throttling"
           L" --disable-renderer-backgrounding"
           L" --disable-backgrounding-occluded-windows"
           L" --disable-features=IntensiveWakeUpThrottling,CalculateNativeWinOcclusion";

    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    HANDLE childIn3 = INVALID_HANDLE_VALUE;
    HANDLE childOut4 = INVALID_HANDLE_VALUE;
    HANDLE parentWrite = INVALID_HANDLE_VALUE;
    HANDLE parentRead = INVALID_HANDLE_VALUE;

    std::vector<BYTE> reservedBuf;

    if (g_app.cdpEnabled) {
        SECURITY_ATTRIBUTES sa = {};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;

        if (!CreatePipe(&childIn3, &parentWrite, &sa, 0) ||
            !CreatePipe(&parentRead, &childOut4, &sa, 0)) {
            Log("CreatePipe failed (%lu)", GetLastError());
            if (childIn3 != INVALID_HANDLE_VALUE) CloseHandle(childIn3);
            if (parentWrite != INVALID_HANDLE_VALUE) CloseHandle(parentWrite);
            if (parentRead != INVALID_HANDLE_VALUE) CloseHandle(parentRead);
            if (childOut4 != INVALID_HANDLE_VALUE) CloseHandle(childOut4);
            return false;
        }

        SetHandleInformation(parentWrite, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(parentRead, HANDLE_FLAG_INHERIT, 0);

        int count = 5;
        unsigned char flags[5] = { 0, 0, 0, 0x09, 0x09 };
        HANDLE handles[5] = {
            INVALID_HANDLE_VALUE,
            INVALID_HANDLE_VALUE,
            INVALID_HANDLE_VALUE,
            childIn3,
            childOut4
        };
        reservedBuf.resize(sizeof(int) + 5 + sizeof(handles));
        memcpy(reservedBuf.data(), &count, sizeof(int));
        memcpy(reservedBuf.data() + sizeof(int), flags, 5);
        memcpy(reservedBuf.data() + sizeof(int) + 5, handles, sizeof(handles));
    }

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = hidden ? SW_SHOWMINNOACTIVE : SW_SHOWNORMAL;
    if (g_app.cdpEnabled && !reservedBuf.empty()) {
        si.cbReserved2 = static_cast<WORD>(reservedBuf.size());
        si.lpReserved2 = reservedBuf.data();
    }

    PROCESS_INFORMATION pi = {};
    BOOL created = CreateProcessW(
        nullptr,
        cmdBuf.data(),
        nullptr,
        nullptr,
        g_app.cdpEnabled ? TRUE : FALSE,
        CREATE_SUSPENDED,
        nullptr,
        nullptr,
        &si,
        &pi);

    if (childIn3 != INVALID_HANDLE_VALUE) CloseHandle(childIn3);
    if (childOut4 != INVALID_HANDLE_VALUE) CloseHandle(childOut4);

    if (!created) {
        Log("CreateProcessW failed (%lu)", GetLastError());
        if (parentWrite != INVALID_HANDLE_VALUE) CloseHandle(parentWrite);
        if (parentRead != INVALID_HANDLE_VALUE) CloseHandle(parentRead);
        return false;
    }

    if (g_app.jobHandle) {
        AssignProcessToJobObject(g_app.jobHandle, pi.hProcess);
    }

    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    g_app.chromeProcess = pi.hProcess;
    g_app.chromePid = pi.dwProcessId;
    g_app.pipeWrite = parentWrite;
    g_app.pipeRead = parentRead;

    g_app.hookShow = SetWinEventHook(
        EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW,
        nullptr, WinEventProc, g_app.chromePid, 0, WINEVENT_OUTOFCONTEXT);
    g_app.hookMin = SetWinEventHook(
        EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZESTART,
        nullptr, WinEventProc, g_app.chromePid, 0, WINEVENT_OUTOFCONTEXT);

    RegisterWaitForSingleObject(
        &g_app.waitHandle,
        g_app.chromeProcess,
        WaitExitCallback,
        reinterpret_cast<PVOID>(static_cast<ULONG_PTR>(g_app.generation)),
        INFINITE,
        WT_EXECUTEONLYONCE);

    Log("launch pid=%lu hidden=%d cdp=%d", g_app.chromePid, hidden ? 1 : 0, g_app.cdpEnabled ? 1 : 0);

    if (g_app.cdpEnabled) {
        auto* rp = new ReaderParams{ g_app.pipeRead, g_app.generation };
        g_app.readerThread = CreateThread(nullptr, 0, ReaderThreadProc, rp, 0, nullptr);
        CdpStartDiscovery();
    }

    return true;
}

void OnChromeExitMsg(UINT gen) {
    if (gen != g_app.generation || g_app.exiting) return;

    g_app.generation++;

    DWORD pid = g_app.chromePid;
    DWORD exitCode = 0;
    if (g_app.chromeProcess) {
        WaitForSingleObject(g_app.chromeProcess, 3000);
        GetExitCodeProcess(g_app.chromeProcess, &exitCode);
    }
    ULONGLONG lifetime = GetTickCount64() - g_app.launchTick;
    Log("exit pid=%lu code=%lu lifetime_ms=%llu", pid, exitCode, lifetime);

    CdpReset();
    CleanupLaunchResources();

    if (lifetime < 15000) {
        g_app.quickExitCount++;
    } else {
        g_app.quickExitCount = 0;
    }

    if (g_app.quickExitCount >= 3) {
        g_app.gaveUp = true;
        Log("restart stopped after %d quick exits", g_app.quickExitCount);
        UpdateTrayTooltip(L"WhatsApp – Chromium başlatılamadı");
        return;
    }

    Log("restart hidden=1");
    LaunchChrome(true);
}

void ShutdownChrome() {
    g_app.exiting = true;
    g_app.generation++;
    UnhookEvents();

    if (g_app.waitHandle) {
        UnregisterWaitEx(g_app.waitHandle, INVALID_HANDLE_VALUE);
        g_app.waitHandle = nullptr;
    }

    if (g_app.chromeProcess) {
        if (g_app.cdpEnabled && g_app.pipeWrite != INVALID_HANDLE_VALUE) {
            CdpSendClose();
        } else if (g_app.chromeHwnd && IsWindow(g_app.chromeHwnd)) {
            PostMessageW(g_app.chromeHwnd, WM_CLOSE, 0, 0);
        }

        if (WaitForSingleObject(g_app.chromeProcess, 5000) == WAIT_TIMEOUT) {
            if (g_app.jobHandle) {
                TerminateJobObject(g_app.jobHandle, 0);
                WaitForSingleObject(g_app.chromeProcess, 2000);
            }
        }
    }

    CdpReset();
    CleanupLaunchResources();

    if (g_taskbarList) {
        g_taskbarList->Release();
        g_taskbarList = nullptr;
    }

    if (g_app.jobHandle) {
        CloseHandle(g_app.jobHandle);
        g_app.jobHandle = nullptr;
    }
}

bool IsWindowVisibleOnScreen(HWND hwnd) {
    return hwnd && IsWindow(hwnd) && IsWindowVisible(hwnd) && !IsIconic(hwnd);
}

void ShowChromeWindow() {
    g_app.userRequestedShow = true;
    g_app.startHidden = false;

    if (!g_app.chromeProcess) {
        g_app.quickExitCount = 0;
        LaunchChrome(false);
        return;
    }

    if (!g_app.chromeHwnd || !IsWindow(g_app.chromeHwnd)) {
        ScanForChromeWindow();
    }

    if (g_app.chromeHwnd && IsWindow(g_app.chromeHwnd)) {
        if (IsIconic(g_app.chromeHwnd) || !IsWindowVisible(g_app.chromeHwnd)) {
            ShowWindow(g_app.chromeHwnd, SW_RESTORE);
            UpdateTaskbarOverlay(g_app.unreadCount, true);
        }
        SetForegroundWindow(g_app.chromeHwnd);
    }
}

void HideChromeWindow() {
    if (!g_app.chromeHwnd || !IsWindow(g_app.chromeHwnd)) {
        ScanForChromeWindow();
    }
    if (g_app.chromeHwnd && IsWindow(g_app.chromeHwnd)) {
        ShowWindow(g_app.chromeHwnd, SW_HIDE);
    }
}

void ToggleChromeWindow() {
    if (!g_app.chromeProcess) {
        ShowChromeWindow();
        return;
    }
    if (!g_app.chromeHwnd || !IsWindow(g_app.chromeHwnd)) {
        ScanForChromeWindow();
    }
    if (IsWindowVisibleOnScreen(g_app.chromeHwnd)) {
        HideChromeWindow();
    } else {
        ShowChromeWindow();
    }
}

static void SendKeyCombo(WORD vk1, WORD vk2, WORD vk3) {
    INPUT inputs[6] = {};
    int idx = 0;

    auto pushKey = [&](WORD vk, DWORD flags) {
        inputs[idx].type = INPUT_KEYBOARD;
        inputs[idx].ki.wVk = vk;
        inputs[idx].ki.dwFlags = flags;
        idx++;
    };

    if (vk1) pushKey(vk1, 0);
    if (vk2) pushKey(vk2, 0);
    pushKey(vk3, 0);
    pushKey(vk3, KEYEVENTF_KEYUP);
    if (vk2) pushKey(vk2, KEYEVENTF_KEYUP);
    if (vk1) pushKey(vk1, KEYEVENTF_KEYUP);

    SendInput(static_cast<UINT>(idx), inputs, sizeof(INPUT));
}

void ReloadChrome() {
    if (g_app.cdpEnabled && CdpHasSession()) {
        CdpSendReload();
        return;
    }
    ShowChromeWindow();
    if (g_app.chromeHwnd && IsWindow(g_app.chromeHwnd)) {
        SendKeyCombo(0, 0, VK_F5);
    }
}

void OpenDevTools() {
    ShowChromeWindow();
    if (g_app.chromeHwnd && IsWindow(g_app.chromeHwnd)) {
        SetForegroundWindow(g_app.chromeHwnd);
        SendKeyCombo(VK_CONTROL, VK_SHIFT, 'I');
    }
}

void CheckTitleFallback() {
    if (g_app.cdpEnabled && CdpHasSession()) return;
    if (!g_app.chromeHwnd || !IsWindow(g_app.chromeHwnd)) return;

    wchar_t title[256] = {};
    if (GetWindowTextW(g_app.chromeHwnd, title, 256) == 0) return;

    int count = 0;
    const wchar_t* p = title;
    while (*p == L' ' || *p == L'\t' || *p == 0x200E || *p == 0x200F ||
           (*p >= 0x202A && *p <= 0x202E) || (*p >= 0x2066 && *p <= 0x2069)) {
        ++p;
    }
    if (p[0] == L'(' && p[1] >= L'0' && p[1] <= L'9') {
        wchar_t* endPtr = nullptr;
        long val = wcstol(p + 1, &endPtr, 10);
        if (endPtr && *endPtr == L')' && val > 0) {
            count = static_cast<int>(val);
        }
    }

    if (count != g_app.unreadCount) {
        Log("unread=%d (title)", count);
        UpdateTrayIcon(count);
    }
}
