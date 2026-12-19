#include "SampFixesCommon.h"

// ----------------------------------------------------------------------------
// Windows 10/11 Startup Video Mode Fix (psSelectDevice call at 0x0074629C)
// Fixes:
//   - "Cannot find 800x600x32 video mode" on missing/fresh gta_sa.set
//   - 16-bit color depth modes saved in gta_sa.set (broken on Windows 10/11)
//   - Stale / out-of-range monitor mode index after changing displays
// Silently picks matching WxHx32 or native desktop WxHx32 and notifies in
// SA-MP chat once connected (no blocking MessageBox popup).
// ----------------------------------------------------------------------------
struct RwVideoModeInfoPartial
{
    int32_t  width;
    int32_t  height;
    int32_t  depth;
    uint32_t flags;
    int32_t  refRate;
    int32_t  format;
};

static void* g_origGetVideoModeList       = nullptr;
static void* g_origSetRefreshRate         = nullptr;
static void* g_origRwD3D9ChangeVideoMode  = nullptr;
static bool  g_bVideoModeFixed            = false;
static bool  g_bVideoModeNotified         = false;
static int   g_nFixedResW                 = 0;
static int   g_nFixedResH                 = 0;
static int   g_nOldResDepth               = 0;
static DWORD g_dwVideoFixNotifyTick       = 0;
static volatile LONG g_lD3D9VideoResetFixesState = 0;

static DWORD GetDesktopRefreshRateSafe()
{
    DEVMODEW dm = {};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
        return dm.dmDisplayFrequency;
    return 0xFFFFFFFFu;
}

static int __cdecl Hook_RwD3D9ChangeVideoMode(int modeIndex);
static bool IsVideoModeUnsafe(int modeIdx, RwVideoModeInfoPartial* outInfo, D3DFORMAT* outRawFmt);
static int  FindSafe32BitVideoMode(int wantedW, int wantedH, D3DFORMAT oldFmt, int oldDepth);

bool IsProperShadersDepthBufferActive()
{
    HMODULE hPS = GetModuleHandleA("ProperShaders.asi");
    if (!hPS)
        return false;

    PinModuleSafe(hPS);

    char iniPath[MAX_PATH] = {};
    DWORD len = GetModuleFileNameA(hPS, iniPath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
        return true;

    char* slash = strrchr(iniPath, '\\');
    if (!slash)
        return true;
    *(slash + 1) = '\0';
    strncat(iniPath, "settings\\ProperShaders - Base.ini", sizeof(iniPath) - strlen(iniPath) - 1);

    const UINT enabledMod = GetPrivateProfileIntA("Base", "EnabledMod", 1, iniPath);
    const UINT useProxy   = GetPrivateProfileIntA("Base", "UseD3D9Proxy", 1, iniPath);
    const UINT genDepth   = GetPrivateProfileIntA("Base", "GenerateDepthBuffer", 1, iniPath);
    return enabledMod != 0 && useProxy != 0 && genDepth != 0;
}

void EnforceNoMsaaForProperShaders()
{
    __try
    {
        // FrontEndMenuManager.m_nPrefsAntiAliasing (0x00BA6810) & Disp (0x00BA6814)
        // GTA SA uses 1-based values: 1 = OFF, 2 = 1x, 3 = 2x, 4 = 3x (0 is INVALID!).
        // Always heal 0 / out-of-range values loaded from an old gta_sa.set so deleting
        // Proper Shaders never leaves GTA with m_nPrefsAntiAliasing = 0.
        int32_t& prefsAA = *reinterpret_cast<int32_t*>(0x00BA6810);
        int32_t& dispAA  = *reinterpret_cast<int32_t*>(0x00BA6814);
        if (prefsAA < 1 || prefsAA > 4) prefsAA = 1;
        if (dispAA  < 1 || dispAA  > 4) dispAA  = 1;

        if (!IsProperShadersDepthBufferActive())
            return;

        prefsAA = 1;
        dispAA  = 1;
        // RwD3D9 MaxMultiSamplingLevels (0x008E242C), Selected (0x008E2430), Applied (0x008E2438)
        *reinterpret_cast<uint32_t*>(0x008E242C) = 1;
        *reinterpret_cast<uint32_t*>(0x008E2430) = 1;
        *reinterpret_cast<uint32_t*>(0x008E2438) = 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

static void __cdecl Hook_RwD3D9EngineSetRefreshRate(uint32_t hz)
{
    if (hz == 0)
        hz = GetDesktopRefreshRateSafe();

    using Fn = void(__cdecl*)(uint32_t);
    reinterpret_cast<Fn>(g_origSetRefreshRate)(hz);
}

static int __cdecl Hook_RwD3D9ChangeVideoMode(int modeIndex)
{
    __try
    {
        PinCriticalProxyModules();
        uint32_t* pRefresh = reinterpret_cast<uint32_t*>(0x008E243C);
        if (*pRefresh == 0)
            *pRefresh = GetDesktopRefreshRateSafe();
        EnforceNoMsaaForProperShaders();

        RwVideoModeInfoPartial reqInfo = {};
        D3DFORMAT reqFmt = D3DFMT_UNKNOWN;
        if (IsVideoModeUnsafe(modeIndex, &reqInfo, &reqFmt))
        {
            const int safeMode = FindSafe32BitVideoMode(reqInfo.width, reqInfo.height, reqFmt, reqInfo.depth);
            if (safeMode > 0 && safeMode != modeIndex)
            {
                modeIndex = safeMode;
                *reinterpret_cast<int*>(0x00BA6820) = safeMode; // m_nPrefsVideoMode
                *reinterpret_cast<int*>(0x00BA681C) = safeMode; // m_nDisplayVideoMode
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }

    using Fn = int(__cdecl*)(int);
    int res = reinterpret_cast<Fn>(g_origRwD3D9ChangeVideoMode)(modeIndex);
    Log("[SampFixes] _rwD3D9ChangeVideoMode(%d) -> %d\n", modeIndex, res);
    return res;
}

static HRESULT __cdecl SafeRwD3D9Reset()
{
    void* retAddr = _ReturnAddress();
    IDirect3DDevice9* dev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
    D3DPRESENT_PARAMETERS* pp = reinterpret_cast<D3DPRESENT_PARAMETERS*>(0x00C9C040);
    if (!dev || !pp)
        return E_FAIL;

    if (IsProperShadersDepthBufferActive() &&
        (pp->MultiSampleType != D3DMULTISAMPLE_NONE || pp->MultiSampleQuality != 0))
    {
        pp->MultiSampleType = D3DMULTISAMPLE_NONE;
        pp->MultiSampleQuality = 0;
        EnforceNoMsaaForProperShaders();
    }

    if (!pp->Windowed && pp->FullScreen_RefreshRateInHz == 0)
    {
        DWORD hz = GetDesktopRefreshRateSafe();
        if (hz != 0xFFFFFFFFu && hz > 1)
            pp->FullScreen_RefreshRateInHz = hz;
    }

    D3DPRESENT_PARAMETERS origPP = *pp;
    if (g_bEnableLog)
    {
        static LONG s_resetTraceCount = 0;
        const LONG trace = InterlockedIncrement(&s_resetTraceCount);
        if (trace <= 12)
        {
            const auto frameLimiter = *reinterpret_cast<const uint8_t*>(0x00BA6794);
            const HRESULT coop = dev->TestCooperativeLevel();
            Log("[SampFixes] Before D3D9 Reset #%ld caller=%p coop=0x%08X limiter=%u override=%d "
                "win=%d %ux%u fmt=%d cnt=%u ms=%d/%lu swp=%d wnd=%p ds=%d/%d flg=0x%lX hz=%u int=0x%08X\n",
                trace, retAddr, static_cast<unsigned>(coop), static_cast<unsigned>(frameLimiter),
                g_bDisableFrameLimiter ? 1 : 0, origPP.Windowed ? 1 : 0,
                origPP.BackBufferWidth, origPP.BackBufferHeight, static_cast<int>(origPP.BackBufferFormat),
                origPP.BackBufferCount, static_cast<int>(origPP.MultiSampleType), origPP.MultiSampleQuality,
                static_cast<int>(origPP.SwapEffect), origPP.hDeviceWindow,
                origPP.EnableAutoDepthStencil ? 1 : 0, static_cast<int>(origPP.AutoDepthStencilFormat),
                origPP.Flags, origPP.FullScreen_RefreshRateInHz, origPP.PresentationInterval);
        }
    }
    // RenderWare recovery only. Startup mode changes must keep their original
    // path. Borderless owns the actual window mode and the menu resources.
    if (reinterpret_cast<uintptr_t>(retAddr)==0x007F9710)
    {
        using Recover = BOOL (WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*, HRESULT*);
        HMODULE borderless = GetModuleHandleA("Borderless.asi");
        auto recover = borderless ? reinterpret_cast<Recover>(
            GetProcAddress(borderless, "Moduri_RecoverWindowedDevice")) : nullptr;
        if (recover)
        {
            HRESULT result = E_FAIL;
            D3DPRESENT_PARAMETERS local = *pp;
            BOOL handled = recover(dev, &local, &result);
            static DWORD lastFailure = 0;
            DWORD now = GetTickCount();
            if (!lastFailure || now-lastFailure>=2000 || (handled && SUCCEEDED(result)))
            {
                LogAlways("[SampFixes] Window recovery handled=%d result=%08X device=%p\n",
                    int(handled), unsigned(result), dev);
                lastFailure = handled && SUCCEEDED(result) ? 0 : now;
            }
            if (handled) return result;
        }
    }
    HRESULT hr = dev->Reset(pp);
    // Let the first startup Reset complete through the entire shader chain.
    // RW's fullscreen toggle at 7F99E5 compares exactly ONE vs IMMEDIATE.
    // DEFAULT leaves timing to Borderless and avoids a second teardown.
    if (SUCCEEDED(hr) && reinterpret_cast<uintptr_t>(retAddr)==0x007F9A16 &&
        origPP.PresentationInterval==D3DPRESENT_INTERVAL_ONE && !origPP.Windowed)
    {
        static bool checkedStartup=false;
        if (!checkedStartup)
        {
            checkedStartup=true;
            using IsImmediate=BOOL (WINAPI*)(HWND);
            HMODULE mod=GetModuleHandleA("Borderless.asi");
            auto immediate=mod ? reinterpret_cast<IsImmediate>(
                GetProcAddress(mod,"Moduri_IsImmediateWindow")) : nullptr;
            if (immediate && immediate(origPP.hDeviceWindow))
            {
                pp->PresentationInterval=D3DPRESENT_INTERVAL_DEFAULT;
                LogAlways("[SampFixes] Startup interval delegated to Borderless after first reset.\n");
            }
        }
    }
    Log("[SampFixes] SafeRwD3D9Reset caller=%p hr=0x%08X win=%d %ux%u fmt=%d swp=%d\n",
        retAddr, static_cast<unsigned>(hr), pp->Windowed ? 1 : 0,
        pp->BackBufferWidth, pp->BackBufferHeight,
        static_cast<int>(pp->BackBufferFormat), static_cast<int>(pp->SwapEffect));
    static LONG s_failCount = 0;
    if (SUCCEEDED(hr))
        s_failCount = 0;
    // After a few failed attempts, stop retrying/logging every frame (it stalls the game
    // and floods moduri_d3d9.log with hundreds of KB per second).
    if (FAILED(hr) && InterlockedIncrement(&s_failCount) > 3)
        return hr;
    if (FAILED(hr) && (!pp->Windowed || GetModuleHandleA("Borderless.asi") == nullptr))
    {
        HRESULT coop = dev->TestCooperativeLevel();
        RECT cr = {};
        if (pp->hDeviceWindow)
            GetClientRect(pp->hDeviceWindow, &cr);
        LogAlways(
            "[SampFixes] Reset FAILED caller=%p hr=0x%08X coop=0x%08X wnd=%p(vis=%d,min=%d,fg=%p,client=%ldx%ld) "
            "win=%d %ux%u fmt=%d cnt=%u ms=%d/%lu swp=%d ds=%d/%d flg=0x%X hz=%u int=0x%X gHz=%u gMSAA=%u\n",
            retAddr, static_cast<unsigned>(hr), static_cast<unsigned>(coop),
            pp->hDeviceWindow,
            pp->hDeviceWindow ? (IsWindowVisible(pp->hDeviceWindow) ? 1 : 0) : -1,
            pp->hDeviceWindow ? (IsIconic(pp->hDeviceWindow) ? 1 : 0) : -1,
            GetForegroundWindow(),
            cr.right - cr.left, cr.bottom - cr.top,
            pp->Windowed ? 1 : 0,
            pp->BackBufferWidth, pp->BackBufferHeight,
            static_cast<int>(pp->BackBufferFormat), pp->BackBufferCount,
            static_cast<int>(pp->MultiSampleType), pp->MultiSampleQuality,
            static_cast<int>(pp->SwapEffect),
            pp->EnableAutoDepthStencil ? 1 : 0, static_cast<int>(pp->AutoDepthStencilFormat),
            pp->Flags, pp->FullScreen_RefreshRateInHz, pp->PresentationInterval,
            *reinterpret_cast<uint32_t*>(0x008E243C),
            *reinterpret_cast<uint32_t*>(0x008E2438));

        if (pp->MultiSampleType != D3DMULTISAMPLE_NONE || pp->MultiSampleQuality != 0 ||
            pp->PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE)
        {
            pp->MultiSampleType = D3DMULTISAMPLE_NONE;
            pp->MultiSampleQuality = 0;
            if (pp->PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE)
                pp->PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;
            hr = dev->Reset(pp);
            LogAlways("[SampFixes] Reset retry1 (noMSAA/defInt) -> hr=0x%08X\n", static_cast<unsigned>(hr));
        }

        if (FAILED(hr))
        {
            dev->SetDepthStencilSurface(nullptr);
            for (DWORD rt = 1; rt < 4; ++rt)
                dev->SetRenderTarget(rt, nullptr);
            for (DWORD st = 0; st < 8; ++st)
                dev->SetTexture(st, nullptr);
            for (DWORD s = 0; s < 4; ++s)
                dev->SetStreamSource(s, nullptr, 0, 0);
            dev->SetIndices(nullptr);
            dev->SetVertexShader(nullptr);
            dev->SetPixelShader(nullptr);

            hr = dev->Reset(pp);
            LogAlways("[SampFixes] Reset retry2 (unbind targets/DSS) -> hr=0x%08X\n", static_cast<unsigned>(hr));
        }

        if (FAILED(hr))
        {
            pp->BackBufferFormat = D3DFMT_X8R8G8B8;
            pp->SwapEffect = D3DSWAPEFFECT_DISCARD;
            pp->MultiSampleType = D3DMULTISAMPLE_NONE;
            pp->MultiSampleQuality = 0;
            pp->PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;
            hr = dev->Reset(pp);
            LogAlways("[SampFixes] Reset retry3 (X8R8G8B8/DISCARD) -> hr=0x%08X\n", static_cast<unsigned>(hr));
        }

        if (FAILED(hr))
            *pp = origPP;
    }

    return hr;
}


void InstallD3D9VideoAndResetFixes()
{
    if (InterlockedCompareExchange(&g_lD3D9VideoResetFixesState, 1, 0) != 0)
        return;

    PinCriticalProxyModules();
    EnforceNoMsaaForProperShaders();

    if (InstallJumpHook(reinterpret_cast<void*>(0x007F8580), &Hook_RwD3D9EngineSetRefreshRate, &g_origSetRefreshRate, 7))
        Log("[SampFixes] Hooked RwD3D9EngineSetRefreshRate at 0x007F8580.\n");

    if (InstallJumpHook(reinterpret_cast<void*>(0x007F8640), &Hook_RwD3D9ChangeVideoMode, &g_origRwD3D9ChangeVideoMode, 8))
        Log("[SampFixes] Hooked _rwD3D9ChangeVideoMode at 0x007F8640.\n");

    auto patchReset16 = [](uintptr_t site, bool useEcxVtable) -> bool
    {
        const uint8_t expected[16] = {
            0xA1, 0x28, 0x7C, 0xC9, 0x00,
            0x68, 0x40, 0xC0, 0xC9, 0x00,
            0x50,
            0x8B, static_cast<uint8_t>(useEcxVtable ? 0x08 : 0x10),
            0xFF, static_cast<uint8_t>(useEcxVtable ? 0x51 : 0x52), 0x40
        };
        uint8_t repl[16] = {
            0xE8, 0,0,0,0,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90
        };
        int32_t disp = static_cast<int32_t>(
            reinterpret_cast<uint8_t*>(&SafeRwD3D9Reset) - (reinterpret_cast<uint8_t*>(site) + 5));
        *reinterpret_cast<int32_t*>(repl + 1) = disp;
        return PatchBytesChecked(site, expected, repl, 16);
    };

    auto patchReset11 = [](uintptr_t site, bool useEcxVtable) -> bool
    {
        const uint8_t expected[11] = {
            0x8B, static_cast<uint8_t>(useEcxVtable ? 0x08 : 0x10),
            0x68, 0x40, 0xC0, 0xC9, 0x00,
            0x50,
            0xFF, static_cast<uint8_t>(useEcxVtable ? 0x51 : 0x52), 0x40
        };
        uint8_t repl[11] = {
            0xE8, 0,0,0,0,
            0x90, 0x90, 0x90, 0x90, 0x90, 0x90
        };
        int32_t disp = static_cast<int32_t>(
            reinterpret_cast<uint8_t*>(&SafeRwD3D9Reset) - (reinterpret_cast<uint8_t*>(site) + 5));
        *reinterpret_cast<int32_t*>(repl + 1) = disp;
        return PatchBytesChecked(site, expected, repl, 11);
    };

    int resetPatched = 0;
    const uintptr_t reset16Edx[] = {
        0x007F798B, 0x007F8182, 0x007F81FA, 0x007F8322, 0x007F839A,
        0x007F970B, 0x007F9783, 0x007F9A11, 0x007F9B3E
    };
    for (uintptr_t s : reset16Edx)
        if (patchReset16(s, false)) ++resetPatched;
    if (patchReset16(0x007F9243, true)) ++resetPatched;
    if (patchReset11(0x007F86C2, true)) ++resetPatched;
    if (patchReset11(0x007F87C4, false)) ++resetPatched;
    if (patchReset11(0x007F8B79, true)) ++resetPatched;
    if (patchReset11(0x007F8C86, false)) ++resetPatched;

    Log("[SampFixes] Installed D3D9 SafeRwD3D9Reset guards (%d/14 sites).\n", resetPatched);
}

struct RwD3D9ModeRaw
{
    uint32_t  width;
    uint32_t  height;
    uint32_t  refreshRate;
    D3DFORMAT format;
    uint32_t  flags;
};

static D3DFORMAT GetRwRawVideoModeFormat(int modeIdx)
{
    __try
    {
        const int numModes = *reinterpret_cast<const int*>(0x00C97C40);
        const RwD3D9ModeRaw* modes = *reinterpret_cast<const RwD3D9ModeRaw* const*>(0x00C97C48);
        if (modes && modeIdx >= 0 && modeIdx < numModes)
            return modes[modeIdx].format;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return D3DFMT_UNKNOWN;
}

static bool IsVideoModeUnsafe(int modeIdx, RwVideoModeInfoPartial* outInfo, D3DFORMAT* outRawFmt)
{
    typedef int(__cdecl* GetNumModesFn)();
    typedef RwVideoModeInfoPartial* (__cdecl* GetModeInfoFn)(RwVideoModeInfoPartial*, int);
    GetNumModesFn pGetNum  = reinterpret_cast<GetNumModesFn>(0x007F2CC0);
    GetModeInfoFn pGetInfo = reinterpret_cast<GetModeInfoFn>(0x007F2CF0);

    const int numModes = pGetNum();
    if (modeIdx <= 0 || modeIdx >= numModes)
        return true;

    RwVideoModeInfoPartial info = {};
    if (!pGetInfo(&info, modeIdx))
        return true;

    const D3DFORMAT rawFmt = GetRwRawVideoModeFormat(modeIdx);
    if (outInfo)   *outInfo   = info;
    if (outRawFmt) *outRawFmt = rawFmt;

    // Avoid 16-bit modes and 10-bit A2R10G10B10 (fmt 35), which breaks
    // fullscreen D3D9 Reset / ProperShaders HDR targets on Windows 10/11.
    return info.depth < 32 || (info.flags & 1u) == 0 || rawFmt == D3DFMT_A2R10G10B10;
}

static int FindSafe32BitVideoMode(int wantedW, int wantedH, D3DFORMAT oldFmt, int oldDepth)
{
    typedef int(__cdecl* GetNumModesFn)();
    typedef RwVideoModeInfoPartial* (__cdecl* GetModeInfoFn)(RwVideoModeInfoPartial*, int);
    GetNumModesFn pGetNum  = reinterpret_cast<GetNumModesFn>(0x007F2CC0);
    GetModeInfoFn pGetInfo = reinterpret_cast<GetModeInfoFn>(0x007F2CF0);

    const int numModes = pGetNum();
    if (numModes <= 1)
        return -1;

    DEVMODEW dm = {};
    dm.dmSize = sizeof(dm);
    int deskW = 0, deskH = 0;
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm) &&
        dm.dmPelsWidth > 0 && dm.dmPelsHeight > 0)
    {
        deskW = static_cast<int>(dm.dmPelsWidth);
        deskH = static_cast<int>(dm.dmPelsHeight);
    }
    else
    {
        deskW = GetSystemMetrics(SM_CXSCREEN);
        deskH = GetSystemMetrics(SM_CYSCREEN);
    }

    int matchSameWH = -1;
    int matchDesk   = -1;
    int bestLargest = -1;
    long long bestArea = -1;

    for (int i = 1; i < numModes; ++i)
    {
        RwVideoModeInfoPartial info = {};
        if (!pGetInfo(&info, i))
            continue;
        if (info.depth != 32 || (info.flags & 1u) == 0)
            continue;
        if (GetRwRawVideoModeFormat(i) == D3DFMT_A2R10G10B10)
            continue;

        if (wantedW > 0 && wantedH > 0 && info.width == wantedW && info.height == wantedH)
            matchSameWH = i;
        if (info.width == deskW && info.height == deskH)
            matchDesk = i;

        const long long area = static_cast<long long>(info.width) * static_cast<long long>(info.height);
        if (area > bestArea)
        {
            bestArea = area;
            bestLargest = i;
        }
    }

    return (matchSameWH > 0) ? matchSameWH : ((matchDesk > 0) ? matchDesk : bestLargest);
}

void EnsureNvidiaThreadedOptDisabled()
{
    static volatile LONG s_attempted = 0;
    if (InterlockedCompareExchange(&s_attempted, 1, 0) != 0)
        return;
    if (!g_bDisableNvidiaThreadedOpt)
        return;

    struct NvDrsAppV1 {
        uint32_t version;
        uint32_t isPredefined;
        wchar_t  appName[2048];
        wchar_t  userFriendlyName[2048];
        wchar_t  launcher[2048];
    };
    struct NvDrsBin {
        uint32_t valueLength;
        uint8_t  valueData[4096];
    };
    struct NvDrsSetV1 {
        uint32_t version;
        wchar_t  settingName[2048];
        uint32_t settingId;
        uint32_t settingType;
        uint32_t settingLocation;
        uint32_t isCurrentPredefined;
        uint32_t isPredefinedValid;
        union { NvDrsBin binPredef; uint32_t u32PredefinedValue; wchar_t wszPredef[2048]; };
        union { NvDrsBin binCur;    uint32_t u32CurrentValue;    wchar_t wszCur[2048]; };
    };

    HMODULE hNv = LoadLibraryA("nvapi.dll");
    if (!hNv)
        return;

    __try
    {
        using QiFn           = void*(__cdecl*)(uint32_t);
        using InitFn         = int(__cdecl*)();
        using CreateSessFn   = int(__cdecl*)(void**);
        using DestroySessFn  = int(__cdecl*)(void*);
        using LoadSetFn      = int(__cdecl*)(void*);
        using SaveSetFn      = int(__cdecl*)(void*);
        using FindAppFn      = int(__cdecl*)(void*, const wchar_t*, void**, NvDrsAppV1*);
        using GetSetFn       = int(__cdecl*)(void*, void*, uint32_t, NvDrsSetV1*);
        using SetSetFn       = int(__cdecl*)(void*, void*, NvDrsSetV1*);

        auto qi = reinterpret_cast<QiFn>(GetProcAddress(hNv, "nvapi_QueryInterface"));
        if (!qi) { FreeLibrary(hNv); return; }

        auto fnInit        = reinterpret_cast<InitFn>(qi(0x0150E828u));
        auto fnCreateSess  = reinterpret_cast<CreateSessFn>(qi(0x0694D52Eu));
        auto fnDestroySess = reinterpret_cast<DestroySessFn>(qi(0xDAD9CFF8u));
        auto fnLoad        = reinterpret_cast<LoadSetFn>(qi(0x375DBD6Bu));
        auto fnSave        = reinterpret_cast<SaveSetFn>(qi(0xFCBC7E14u));
        auto fnFindApp     = reinterpret_cast<FindAppFn>(qi(0xEEE566B2u));
        auto fnGetSet      = reinterpret_cast<GetSetFn>(qi(0x73BF8338u));
        auto fnSetSet      = reinterpret_cast<SetSetFn>(qi(0x577DD202u));

        if (!fnInit || !fnCreateSess || !fnDestroySess || !fnLoad || !fnSave || !fnFindApp || !fnGetSet || !fnSetSet)
        {
            FreeLibrary(hNv);
            return;
        }

        if (fnInit() == 0)
        {
            void* sess = nullptr;
            if (fnCreateSess(&sess) == 0 && sess)
            {
                if (fnLoad(sess) == 0)
                {
                    HANDLE heap = GetProcessHeap();
                    auto* pApp = static_cast<NvDrsAppV1*>(HeapAlloc(heap, HEAP_ZERO_MEMORY, sizeof(NvDrsAppV1)));
                    auto* pSet = static_cast<NvDrsSetV1*>(HeapAlloc(heap, HEAP_ZERO_MEMORY, sizeof(NvDrsSetV1)));
                    if (pApp && pSet)
                    {
                        pApp->version = (1u << 16) | static_cast<uint32_t>(sizeof(NvDrsAppV1));
                        void* prof = nullptr;
                        if (fnFindApp(sess, L"gta_sa.exe", &prof, pApp) == 0 && prof)
                        {
                            constexpr uint32_t kOglThreadControlId = 0x20C1221Eu; // NVIDIA Threaded optimization
                            constexpr uint32_t kThreadControlOff   = 2u;          // OGL_THREAD_CONTROL_DISABLE

                            pSet->version = (1u << 16) | static_cast<uint32_t>(sizeof(NvDrsSetV1));
                            const int gs = fnGetSet(sess, prof, kOglThreadControlId, pSet);
                            if (gs != 0 || pSet->settingLocation != 0 || pSet->u32CurrentValue != kThreadControlOff)
                            {
                                memset(pSet, 0, sizeof(NvDrsSetV1));
                                pSet->version         = (1u << 16) | static_cast<uint32_t>(sizeof(NvDrsSetV1));
                                pSet->settingId       = kOglThreadControlId;
                                pSet->settingType     = 0; // NVDRS_DWORD_TYPE
                                pSet->u32CurrentValue = kThreadControlOff;
                                if (fnSetSet(sess, prof, pSet) == 0 && fnSave(sess) == 0)
                                    Log("[SampFixes] Set NVIDIA Threaded optimization = Off on gta_sa.exe profile.\n");
                            }
                        }
                    }
                    if (pApp) HeapFree(heap, 0, pApp);
                    if (pSet) HeapFree(heap, 0, pSet);
                }
                fnDestroySess(sess);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    FreeLibrary(hNv);
}

static char** __cdecl Hook_psSelectDevice_GetVideoModeList()
{
    EnsureNvidiaThreadedOptDisabled();
    InstallD3D9VideoAndResetFixes();
    EnforceNoMsaaForProperShaders();

    typedef char** (__cdecl* GetListFn)();
    typedef int(__cdecl* GetNumModesFn)();
    typedef RwVideoModeInfoPartial* (__cdecl* GetModeInfoFn)(RwVideoModeInfoPartial*, int);

    GetListFn origGetList = reinterpret_cast<GetListFn>(
        g_origGetVideoModeList ? g_origGetVideoModeList : reinterpret_cast<void*>(0x00745AF0));
    char** list = origGetList();

    // Clear m_bPrefsFrameLimiter BEFORE CreateDevice so GTA SA creates the D3D9 device
    // with D3DPRESENT_INTERVAL_IMMEDIATE (0x80000000) instead of triggering a mid-game
    // IDirect3DDevice9::Reset() inside RwD3D9RasterShowRaster (0x007F99B0 -> 0x007F9A3C crash).
    if (g_bDisableFrameLimiter)
        *reinterpret_cast<uint8_t*>(0x00BA6794) = 0;

    if (!g_bFixVideoMode || !list)
        return list;

    __try
    {
        GetNumModesFn pGetNum  = reinterpret_cast<GetNumModesFn>(0x007F2CC0);
        GetModeInfoFn pGetInfo = reinterpret_cast<GetModeInfoFn>(0x007F2CF0);
        const int numModes = pGetNum();
        if (numModes <= 1)
            return list;

        int& prefsMode   = *reinterpret_cast<int*>(0x00BA6820);
        int& currentMode = *reinterpret_cast<int*>(0x00BA681C);
        int& rwCurMode   = *reinterpret_cast<int*>(0x008D6220);

        RwVideoModeInfoPartial curInfo = {};
        D3DFORMAT oldFormat = D3DFMT_UNKNOWN;
        bool needsFix = (prefsMode <= 0 || prefsMode >= numModes || list[prefsMode] == nullptr ||
                         IsVideoModeUnsafe(prefsMode, &curInfo, &oldFormat));

        if (needsFix)
        {
            const int chosen = FindSafe32BitVideoMode(curInfo.width, curInfo.height, oldFormat, curInfo.depth);
            if (chosen > 0 && list[chosen] != nullptr)
            {
                RwVideoModeInfoPartial chosenInfo = {};
                int bestW = 0, bestH = 0;
                if (pGetInfo(&chosenInfo, chosen))
                {
                    bestW = chosenInfo.width;
                    bestH = chosenInfo.height;
                }

                prefsMode   = chosen;
                currentMode = chosen;
                rwCurMode   = chosen;

                g_bVideoModeFixed = true;
                g_nFixedResW      = bestW;
                g_nFixedResH      = bestH;
                g_nOldResDepth    = curInfo.depth;
                Log("[SampFixes] Auto-fixed video mode -> idx=%d (%dx%dx32, oldDepth=%d)\n",
                    chosen, bestW, bestH, curInfo.depth);

                // If we already applied the same fix last session, suppress the
                // chat notification — the user saw it once, no need to spam.
                const int lastW = static_cast<int>(GetPrivateProfileIntA("VisualFix", "LastFixedVideoW", 0, g_iniPath));
                const int lastH = static_cast<int>(GetPrivateProfileIntA("VisualFix", "LastFixedVideoH", 0, g_iniPath));
                if (lastW == bestW && lastH == bestH)
                {
                    g_bVideoModeNotified = true; // already told user last time
                    Log("[SampFixes] Same fix as last session (%dx%d) — suppressing chat message.\n", bestW, bestH);
                }
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }

    return list;
}


static void __cdecl SafeReleaseRwRenderTarget()
{
    __try {
        IUnknown* p = *reinterpret_cast<IUnknown**>(0x00C97C30);
        if (p && IsLikelyUserPtr(p))
            p->Release();
        else
            Log("[SampFixes] Guarded NULL g_pRenderTarget->Release() after failed D3D9 Reset\n");
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void __cdecl SafeReleaseRwDepthStencil()
{
    __try {
        IUnknown* p = *reinterpret_cast<IUnknown**>(0x00C97C2C);
        if (p && IsLikelyUserPtr(p))
            p->Release();
        else
            Log("[SampFixes] Guarded NULL g_pDepthStencil->Release() after failed D3D9 Reset\n");
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}


void InstallD3D9ResetNullGuards()
{
    // Both RwD3D9RasterShowRaster (0x007F9A36/54) and _rwD3D9TestState (0x007F9B63/81)
    // blindly call g_pRenderTarget->Release() / g_pDepthStencil->Release() without checking
    // for NULL after a failed IDirect3DDevice9::Reset(), causing the notorious 0x007F9A3C crash.
    static const uint8_t kOrigRT[11] = { 0xA1, 0x30, 0x7C, 0xC9, 0x00, 0x50, 0x8B, 0x10, 0xFF, 0x52, 0x08 };
    static const uint8_t kOrigDS[11] = { 0xA1, 0x2C, 0x7C, 0xC9, 0x00, 0x50, 0x8B, 0x10, 0xFF, 0x52, 0x08 };

    auto patchCall11 = [](uintptr_t site, const uint8_t expected[11], void* targetFn) -> bool
    {
        uint8_t* p = reinterpret_cast<uint8_t*>(site);
        if (memcmp(p, expected, 11) != 0)
            return false;
        uint8_t repl[11] = { 0xE8, 0,0,0,0, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
        int32_t disp = static_cast<int32_t>(reinterpret_cast<uint8_t*>(targetFn) - (p + 5));
        *reinterpret_cast<int32_t*>(repl + 1) = disp;
        return PatchBytesChecked(site, expected, repl, 11);
    };

    int patched = 0;
    if (patchCall11(0x007F9A36, kOrigRT, reinterpret_cast<void*>(&SafeReleaseRwRenderTarget))) ++patched;
    if (patchCall11(0x007F9A54, kOrigDS, reinterpret_cast<void*>(&SafeReleaseRwDepthStencil))) ++patched;
    if (patchCall11(0x007F9B63, kOrigRT, reinterpret_cast<void*>(&SafeReleaseRwRenderTarget))) ++patched;
    if (patchCall11(0x007F9B81, kOrigDS, reinterpret_cast<void*>(&SafeReleaseRwDepthStencil))) ++patched;
    if (patched > 0)
        Log("[SampFixes] Installed D3D9 Reset NULL-Release guards (%d/4 sites).\n", patched);

    // Guard CAnimManager::BlendAnimation crash at 0x004D463C (mov edi,[eax+ecx] with ecx=0)
    // Uses an inline code cave at 0x004D4636 that tests ECX (clump) before the dereference.
    // This is NOT an entry-point hook, so it works regardless of how many mods hook 0x004D4610.
    if (g_blendAnimCave)
        Log("[SampFixes] BlendAnimation inline NULL-guard active (cave=%p).\n", g_blendAnimCave);
    else
        Log("[SampFixes] WARNING: BlendAnimation inline guard was NOT installed!\n");
}


void InstallStartupVideoModeHookEarly()
{
    uint8_t* pCall = reinterpret_cast<uint8_t*>(0x0074629C);
    DWORD oldProt = 0;
    if (VirtualProtect(pCall, 5, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        if (pCall[0] == 0xE8)
        {
            int32_t oldDisp = *reinterpret_cast<int32_t*>(pCall + 1);
            g_origGetVideoModeList = pCall + 5 + oldDisp;
            int32_t newDisp = static_cast<int32_t>(
                reinterpret_cast<uint8_t*>(&Hook_psSelectDevice_GetVideoModeList) - (pCall + 5));
            *reinterpret_cast<int32_t*>(pCall + 1) = newDisp;
            FlushInstructionCache(GetCurrentProcess(), pCall, 5);
        }
        VirtualProtect(pCall, 5, oldProt, &oldProt);
    }
}

void NotifyVideoModeFixedInChatIfPending()
{
    if (!g_bVideoModeFixed || g_bVideoModeNotified)
        return;

    const DWORD now = GetTickCount();
    if (g_dwVideoFixNotifyTick == 0)
    {
        g_dwVideoFixNotifyTick = now;
        return;
    }
    if (now - g_dwVideoFixNotifyTick < 1500)
        return;

    char msg[160];
    if (g_nOldResDepth == 16)
        snprintf(msg, sizeof(msg), "[SampFixes] Resolution auto-fixed to %dx%dx32 (16-bit is unsupported on Windows 10/11).", g_nFixedResW, g_nFixedResH);
    else
        snprintf(msg, sizeof(msg), "[SampFixes] Resolution auto-set to monitor native %dx%dx32.", g_nFixedResW, g_nFixedResH);

    if (AddSampChatMessage(msg, 0xFFA78BFA))
    {
        g_bVideoModeNotified = true;
        char buf[32];
        snprintf(buf, sizeof(buf), "%d", g_nFixedResW);
        WritePrivateProfileStringA("VisualFix", "LastFixedVideoW", buf, g_iniPath);
        snprintf(buf, sizeof(buf), "%d", g_nFixedResH);
        WritePrivateProfileStringA("VisualFix", "LastFixedVideoH", buf, g_iniPath);
        Log("[SampFixes] Persisted video fix to SampFixes.ini (%dx%d)\n",
            g_nFixedResW, g_nFixedResH);
    }
    else
    {
        g_dwVideoFixNotifyTick = now;
    }
}
