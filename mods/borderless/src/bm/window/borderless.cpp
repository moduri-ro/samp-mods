#include "window/borderless.h"
#include "Config.h"
#include "d3d9/device_hooks.h"
#include "game/addresses.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace bm {
namespace {

bool g_borderlessApplied = false;
bool g_borderlessPending = false;
bool g_windowPutAway = false;
bool g_applyingStyle = false;

using SetThreadDpiContextFn = HANDLE (WINAPI*)(HANDLE);

class ScopedDpiAwareness {
public:
    ScopedDpiAwareness() {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (!user32) {
            return;
        }
        set_ = reinterpret_cast<SetThreadDpiContextFn>(
            GetProcAddress(user32, "SetThreadDpiAwarenessContext"));
        if (set_) {
            previous_ = set_(reinterpret_cast<HANDLE>(-4));
            if (!previous_) {
                previous_ = set_(reinterpret_cast<HANDLE>(-2));
            }
        }
    }

    ~ScopedDpiAwareness() {
        if (set_ && previous_) {
            set_(previous_);
        }
    }

    ScopedDpiAwareness(const ScopedDpiAwareness&) = delete;
    ScopedDpiAwareness& operator=(const ScopedDpiAwareness&) = delete;

private:
    SetThreadDpiContextFn set_ = nullptr;
    HANDLE previous_ = nullptr;
};

struct MonitorEntry {
    HMONITOR handle;
    RECT rect;
    RECT workRect;
    bool primary;
};

BOOL CALLBACK EnumMonitorsCallback(HMONITOR hMon, HDC, LPRECT, LPARAM lParam) {
    auto* list = reinterpret_cast<std::vector<MonitorEntry>*>(lParam);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        MonitorEntry e = {};
        e.handle = hMon;
        e.rect = mi.rcMonitor;
        e.workRect = mi.rcWork;
        e.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
        list->push_back(e);
    }
    return TRUE;
}

std::vector<MonitorEntry> QueryMonitorsPhysical() {
    ScopedDpiAwareness dpiAware;
    std::vector<MonitorEntry> list;
    EnumDisplayMonitors(nullptr, nullptr, EnumMonitorsCallback,
                        reinterpret_cast<LPARAM>(&list));
    std::sort(list.begin(), list.end(), [](const MonitorEntry& a, const MonitorEntry& b) {
        if (a.primary != b.primary)
            return a.primary > b.primary;
        if (a.rect.left != b.rect.left)
            return a.rect.left < b.rect.left;
        return a.rect.top < b.rect.top;
    });
    return list;
}

bool ResolveTargetMonitorRect(HWND window, RECT& outRect, RECT* outWorkRect = nullptr) {
    auto mons = QueryMonitorsPhysical();
    if (!mons.empty()) {
        int idx = std::clamp(Config::GetMonitorIndex(), 0,
                             static_cast<int>(mons.size()) - 1);
        outRect = mons[idx].rect;
        if (outWorkRect)
            *outWorkRect = mons[idx].workRect;
        return true;
    }

    ScopedDpiAwareness dpiAware;
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    HMONITOR handle = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    if (GetMonitorInfoW(handle, &monitor)) {
        outRect = monitor.rcMonitor;
        if (outWorkRect)
            *outWorkRect = monitor.rcWork;
        return true;
    }
    return false;
}

void AdjustWindowRectForTarget(HWND window, RECT& rc, DWORD style, DWORD exStyle) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using GetDpiForWindowFn = UINT (WINAPI*)(HWND);
        using AdjustWindowRectExForDpiFn = BOOL (WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
        auto getDpi = reinterpret_cast<GetDpiForWindowFn>(
            GetProcAddress(user32, "GetDpiForWindow"));
        auto adjustDpi = reinterpret_cast<AdjustWindowRectExForDpiFn>(
            GetProcAddress(user32, "AdjustWindowRectExForDpi"));
        if (getDpi && adjustDpi && window) {
            UINT dpi = getDpi(window);
            if (dpi != 0 && adjustDpi(&rc, style, FALSE, exStyle, dpi)) {
                return;
            }
        }
    }
    AdjustWindowRectEx(&rc, style, FALSE, exStyle);
}

void PaintUnpaintedAreaBlack(HWND window) {
    auto black = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    if (!black) {
        return;
    }
    SetClassLongPtrW(window, GCLP_HBRBACKGROUND, reinterpret_cast<LONG_PTR>(black));
}

void ComputePlacement(HWND window, const RECT& monRect, const RECT& workRect, int effectiveMode,
                      LONG baseStyle, LONG baseExStyle,
                      LONG& outStyle, LONG& outExStyle,
                      int& outX, int& outY, int& outW, int& outH) {
    const int monW = monRect.right - monRect.left;
    const int monH = monRect.bottom - monRect.top;

    if (effectiveMode == 2) {
        const int workW = workRect.right - workRect.left;
        const int workH = workRect.bottom - workRect.top;

        int clientW = 1600, clientH = 900;
        Config::GetWindowedSize(clientW, clientH);
        clientW = (std::min)(clientW, workW);
        clientH = (std::min)(clientH, workH);

        outStyle = (baseStyle & ~kFrameStyleBits) |
                   WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        outExStyle = (baseExStyle & ~kFrameExStyleBits) | WS_EX_APPWINDOW;

        RECT rc = { 0, 0, clientW, clientH };
        AdjustWindowRectForTarget(window, rc, static_cast<DWORD>(outStyle),
                                  static_cast<DWORD>(outExStyle));
        outW = (std::min)(static_cast<int>(rc.right - rc.left), workW);
        outH = (std::min)(static_cast<int>(rc.bottom - rc.top), workH);
        outX = static_cast<int>(workRect.left) + (workW - outW) / 2;
        outY = static_cast<int>(workRect.top) + (workH - outH) / 2;
    } else {
        outStyle = (baseStyle & ~kFrameStyleBits) | WS_POPUP;
        outExStyle = baseExStyle & ~kFrameExStyleBits;
        outX = monRect.left;
        outY = monRect.top;
        outW = monW;
        outH = monH;
    }
}

void TakeForeground(HWND window) {
    HWND foreground = GetForegroundWindow();
    const DWORD ourThread = GetCurrentThreadId();
    DWORD foregroundThread = 0;
    if (foreground && foreground != window) {
        foregroundThread = GetWindowThreadProcessId(foreground, nullptr);
    }
    if (foregroundThread && foregroundThread != ourThread) {
        AttachThreadInput(foregroundThread, ourThread, TRUE);
        SetForegroundWindow(window);
        AttachThreadInput(foregroundThread, ourThread, FALSE);
    } else {
        SetForegroundWindow(window);
    }
    BringWindowToTop(window);
    SetFocus(window);
}

}  // namespace

bool GameOwnsForeground() {
    HWND foreground = GetForegroundWindow();
    DWORD pid = 0;
    if (foreground) {
        GetWindowThreadProcessId(foreground, &pid);
    }
    return pid == GetCurrentProcessId();
}

bool BorderlessApplied() {
    return g_borderlessApplied;
}

bool BorderlessPending() {
    return g_borderlessPending;
}

void SetBorderlessPending(bool pending) {
    g_borderlessPending = pending;
}

bool WindowPutAway() {
    return g_windowPutAway;
}

void SetWindowPutAway(bool putAway) {
    g_windowPutAway = putAway;
}

void ResetBorderlessState() {
    g_borderlessApplied = false;
    g_borderlessPending = false;
    g_windowPutAway = false;
    g_applyingStyle = false;
}

bool IsApplyingStyle() {
    return g_applyingStyle;
}

int GetMonitorCount() {
    auto mons = QueryMonitorsPhysical();
    return (std::max)(1, static_cast<int>(mons.size()));
}

std::string GetMonitorLabel(int index) {
    auto mons = QueryMonitorsPhysical();
    if (mons.empty()) {
        return "Primary";
    }
    int idx = std::clamp(index, 0, static_cast<int>(mons.size()) - 1);
    int w = mons[idx].rect.right - mons[idx].rect.left;
    int h = mons[idx].rect.bottom - mons[idx].rect.top;
    char buf[64];
    sprintf_s(buf, "%s (%dx%d)",
              mons[idx].primary ? "Primary" : ("Monitor " + std::to_string(idx + 1)).c_str(),
              w, h);
    return buf;
}

void GetTargetMonitorSize(int& outW, int& outH) {
    RECT rc = {};
    if (ResolveTargetMonitorRect(nullptr, rc)) {
        outW = rc.right - rc.left;
        outH = rc.bottom - rc.top;
        if (outW > 0 && outH > 0)
            return;
    }
    outW = GetSystemMetrics(SM_CXSCREEN);
    outH = GetSystemMetrics(SM_CYSCREEN);
}

void ForceBringToFront(HWND window) {
    if (!window || !IsWindow(window)) {
        return;
    }

    if (IsIconic(window)) {
        ShowWindow(window, SW_RESTORE);
    }

    ScopedDpiAwareness dpiAware;
    g_applyingStyle = true;
    RECT monRect = {};
    RECT workRect = {};
    if (ResolveTargetMonitorRect(window, monRect, &workRect)) {
        LONG curStyle = GetWindowLongW(window, GWL_STYLE);
        LONG curExStyle = GetWindowLongW(window, GWL_EXSTYLE);
        LONG style = 0, exStyle = 0;
        int x = 0, y = 0, w = 0, h = 0;
        ComputePlacement(window, monRect, workRect, Config::GetMode(), curStyle, curExStyle, style, exStyle, x, y, w, h);
        style |= WS_VISIBLE;
        SetWindowLongW(window, GWL_STYLE, style);
        SetWindowLongW(window, GWL_EXSTYLE, exStyle);
        SetWindowPos(window, HWND_TOPMOST, x, y, w, h, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        SetWindowPos(window, HWND_NOTOPMOST, x, y, w, h, SWP_SHOWWINDOW);
    }
    g_applyingStyle = false;

    TakeForeground(window);

    if (!GameOwnsForeground()) {
        // Windows 11 ForegroundLockTimeout unlock fallback (one-time startup only)
        keybd_event(VK_MENU, 0, KEYEVENTF_EXTENDEDKEY, 0);
        SetForegroundWindow(window);
        keybd_event(VK_MENU, 0, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP, 0);
        BringWindowToTop(window);
        SetFocus(window);
    }
}

void ApplyBorderlessStyle(HWND window) {
    if (!window || !IsWindow(window) || Config::GetMode() == 0 || g_applyingStyle) {
        return;
    }

    const bool firstApply = !g_borderlessApplied;
    const bool iconic = IsIconic(window) != FALSE;
    const bool visible = IsWindowVisible(window) != FALSE;
    if (iconic) {
        g_borderlessPending = true;
        return;
    }

    ScopedDpiAwareness dpiAware;

    RECT monRect = {};
    RECT workRect = {};
    if (!ResolveTargetMonitorRect(window, monRect, &workRect)) {
        return;
    }

    // Before CGame::InitialiseRenderWare creates Scene.m_pRwCamera (0x00C1703C),
    // _rwD3D9RasterCreate checks GetClientRect(hWnd) >= camera raster size.
    // Keep the hidden window at full monitor dimensions until RenderWare init finishes.
    const bool cameraReady = game::IsSupportedExecutable()
        ? (*reinterpret_cast<void* const*>(0x00C1703C) != nullptr)
        : visible;
    const int activeMode = IsShaderProxyActive() ? Config::GetMode() : Config::GetStartupMode();
    const int effectiveMode = (!visible && !cameraReady) ? 1 : activeMode;

    if (visible && firstApply) {
        PaintUnpaintedAreaBlack(window);
    }

    LONG oldStyle = GetWindowLongW(window, GWL_STYLE);
    LONG oldExStyle = GetWindowLongW(window, GWL_EXSTYLE);
    LONG style = 0, exStyle = 0;
    int posX = 0, posY = 0, width = 0, height = 0;
    ComputePlacement(window, monRect, workRect, effectiveMode, oldStyle, oldExStyle, style, exStyle,
                     posX, posY, width, height);

    g_applyingStyle = true;
    style |= (oldStyle & WS_VISIBLE);
    SetWindowLongW(window, GWL_STYLE, style);
    SetWindowLongW(window, GWL_EXSTYLE, exStyle);

    const bool gameForeground = visible && GameOwnsForeground();
    UINT positionFlags = SWP_FRAMECHANGED | SWP_NOACTIVATE;
    if (!gameForeground) {
        positionFlags |= SWP_NOZORDER;
    }
    if (visible) {
        positionFlags |= SWP_SHOWWINDOW;
    }

    SetWindowPos(window, gameForeground ? HWND_TOP : nullptr,
                 posX, posY, width, height, positionFlags);
    g_applyingStyle = false;

    if (!visible) {
        g_borderlessPending = true;
        return;
    }

    g_borderlessPending = false;

    if (firstApply) {
        if (Config::GetTaskbarFix()) {
            ForceBringToFront(window);
        } else {
            TakeForeground(window);
        }
    }

    g_borderlessApplied = true;
}

}  // namespace bm
