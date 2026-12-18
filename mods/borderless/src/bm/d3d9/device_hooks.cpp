#include "d3d9/device_hooks.h"

#include "Config.h"
#include "SettingsMenu.h"
#include "core/hook.h"
#include "core/memory.h"
#include "d3d9/present_params.h"
#include "game/patches.h"
#include "input/message_pump.h"
#include "window/borderless.h"
#include "window/window_proc.h"

#include <intrin.h>
#include <windows.h>

namespace bm {
namespace {

// IDirect3D9::CreateDevice and IDirect3DDevice9::Reset happen to share the
// same vtable slot in their respective interfaces.
constexpr int kVtableCreateDevice = 16;
constexpr int kVtableReset = 16;

using Direct3DCreate9Fn = IDirect3D9* (WINAPI*)(UINT sdkVersion);
using CreateDeviceFn = HRESULT (WINAPI*)(IDirect3D9* self, UINT adapter,
                                         D3DDEVTYPE deviceType, HWND focusWindow,
                                         DWORD behaviorFlags,
                                         D3DPRESENT_PARAMETERS* params,
                                         IDirect3DDevice9** device);
using ResetFn = HRESULT (WINAPI*)(IDirect3DDevice9* self,
                                  D3DPRESENT_PARAMETERS* params);

Direct3DCreate9Fn g_originalDirect3DCreate9 = nullptr;
CreateDeviceFn g_originalCreateDevice = nullptr;
ResetFn g_originalReset = nullptr;
using CreateDepthStencilSurfaceFn = HRESULT (WINAPI*)(
    IDirect3DDevice9* self, UINT width, UINT height, D3DFORMAT format,
    D3DMULTISAMPLE_TYPE multiSample, DWORD multiSampleQuality, BOOL discard,
    IDirect3DSurface9** surface, HANDLE* sharedHandle);
CreateDepthStencilSurfaceFn g_originalProxyDepth = nullptr;
volatile LONG g_proxyActive = 0;
bool g_menuLost = false;
bool g_shaderProxy = false;
volatile LONG g_driverCalls = 0;
DWORD g_creationThread = 0;
bool g_triedNativeRecovery = false;

LONG g_createDeviceHookState = 0;
bool g_haveForwardedReset = false;

// The device PresentIdleFrame() presents, and the window it presents to. The
// plugin holds its own reference: GTA destroys and rebuilds its window and
// device while it settles on a video mode, and a pointer taken from
// CreateDevice would otherwise dangle until the next CreateDevice replaces
// it. Only windowed devices are held; keeping an exclusive one alive would
// stop the game from creating its replacement.
IDirect3DDevice9* g_idleDevice = nullptr;
HWND g_idleWindow = nullptr;

void TrackIdleDevice(IDirect3DDevice9* device, HWND window) {
    if (!device || device == g_idleDevice) {
        g_idleWindow = window;
        return;
    }
    ReleaseIdleDevice();
    __try {
        device->AddRef();
        g_idleDevice = device;
        g_idleWindow = window;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_idleDevice = nullptr;
        g_idleWindow = nullptr;
    }
}

HWND GetDeviceWindow(IDirect3DDevice9* device,
                     D3DPRESENT_PARAMETERS* params,
                     HWND focusWindow) {
    if (params && params->hDeviceWindow) {
        return params->hDeviceWindow;
    }

    D3DDEVICE_CREATION_PARAMETERS creation = {};
    if (device &&
        SUCCEEDED(device->GetCreationParameters(&creation)) &&
        creation.hFocusWindow) {
        return creation.hFocusWindow;
    }

    return focusWindow;
}

bool IsProperShadersDepthBufferActive() {
    HMODULE psModule = GetModuleHandleW(L"ProperShaders.asi");
    if (!psModule) {
        return false;
    }

    wchar_t iniPath[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(psModule, iniPath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return true;
    }

    wchar_t* slash = wcsrchr(iniPath, L'\\');
    if (!slash) {
        return true;
    }
    *(slash + 1) = L'\0';
    wcscat_s(iniPath, L"settings\\ProperShaders - Base.ini");

    const UINT enabledMod = GetPrivateProfileIntW(L"Base", L"EnabledMod", 1, iniPath);
    const UINT useProxy   = GetPrivateProfileIntW(L"Base", L"UseD3D9Proxy", 1, iniPath);
    const UINT genDepth   = GetPrivateProfileIntW(L"Base", L"GenerateDepthBuffer", 1, iniPath);
    return enabledMod != 0 && useProxy != 0 && genDepth != 0;
}

void SanitizeMsaaIfNeeded(const D3DPRESENT_PARAMETERS* current,
                          D3DPRESENT_PARAMETERS* scratch,
                          D3DPRESENT_PARAMETERS*& effective) {
    if (!current || !scratch || !IsProperShadersDepthBufferActive()) {
        return;
    }
    if (current->MultiSampleType != D3DMULTISAMPLE_NONE ||
        current->MultiSampleQuality != 0) {
        *scratch = *current;
        scratch->MultiSampleType = D3DMULTISAMPLE_NONE;
        scratch->MultiSampleQuality = 0;
        effective = scratch;
    }
}

HRESULT WINAPI HookedReset(IDirect3DDevice9* device,
                           D3DPRESENT_PARAMETERS* params);

HRESULT WINAPI HookedProxyCreateDepthStencilSurface(
    IDirect3DDevice9* dev, UINT w, UINT h, D3DFORMAT fmt,
    D3DMULTISAMPLE_TYPE ms, DWORD q, BOOL discard,
    IDirect3DSurface9** out, HANDLE* shared) {
    void* caller = _ReturnAddress();
    HRESULT hr = g_originalProxyDepth(dev, w, h, fmt, ms, q, discard, out, shared);
    IDirect3DSurface9* result = (SUCCEEDED(hr) && out) ? *out : nullptr;
    // GTA SA 1.0 US raster restore: RenderWare treats aliases of its global
    // depth buffer (0x00C97C2C) as borrowed at both raster release (0x004CB6AD)
    // and destruction (0x004CBC5D). ProperShaders' proxy returns an owned
    // reference even for this alias; balance that extra reference on exit.
    if (result && caller == reinterpret_cast<void*>(0x004CCBD4) &&
        GetModuleHandleW(nullptr) == reinterpret_cast<HMODULE>(0x400000) &&
        !shared && !discard &&
        dev == *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28) &&
        !memcmp(reinterpret_cast<void*>(0x004CB6AD), "\x3B\x05\x2C\x7C\xC9\x00\x74\x1B", 8) &&
        !memcmp(reinterpret_cast<void*>(0x004CBC5D), "\x3B\x3D\x2C\x7C\xC9\x00\x74\x24", 8)) {
        auto global = reinterpret_cast<IDirect3DSurface9**>(0x00C97C2C);
        if (out != global && result == *global) {
            result->Release();
        }
    }
    return hr;
}

void InstallProxyDepthHook(IDirect3DDevice9* live) {
    if (!live || g_originalProxyDepth) {
        return;
    }
    void* target = (*reinterpret_cast<void***>(live))[29];
    HMODULE owner = nullptr;
    HMODULE psAsi = GetModuleHandleW(L"ProperShaders.asi");
    HMODULE psDll = GetModuleHandleW(L"ProperShaders.dll");
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(target), &owner) ||
        (owner != psAsi && owner != psDll)) {
        return;
    }
    if (InstallHook(target,
                    reinterpret_cast<void*>(&HookedProxyCreateDepthStencilSurface),
                    reinterpret_cast<void**>(&g_originalProxyDepth))) {
        ApplyQueuedHooks();
    }
}

void HookDeviceReset(IDirect3DDevice9* device) {
    if (g_originalReset || !device) {
        return;
    }

    void** vtable = *reinterpret_cast<void***>(device);
    if (InstallHook(vtable[kVtableReset], reinterpret_cast<void*>(&HookedReset),
                    reinterpret_cast<void**>(&g_originalReset))) {
        ApplyQueuedHooks();
    }
}

void AfterCreateDevice(IDirect3DDevice9* device,
                       D3DPRESENT_PARAMETERS* params,
                       HWND focusWindow,
                       ConvertMode mode) {
    __try {
        // First safe point on the game thread: the video mode has been chosen
        // and the patched function is not on the stack here.
        ApplyNoFrameDelay();
        HookDeviceReset(device);

        HWND window = GetDeviceWindow(device, params, focusWindow);
        g_haveForwardedReset = true;
        InstallWindowHook(window);
        InstallGetMessageHook(window);
        if (mode != ConvertNone && HookedWindow() == window) {
            TrackIdleDevice(device, window);
        }
        if (mode == ConvertFullscreen) {
            ApplyBorderlessStyle(window);
            if (BorderlessPending()) {
                // The game has not shown its window yet. Wait for it rather
                // than forcing it on screen from inside CreateDevice.
                ScheduleBorderlessRetry(window);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void AfterReset(IDirect3DDevice9* device,
                D3DPRESENT_PARAMETERS* params,
                ConvertMode mode) {
    __try {
        if (mode == ConvertFullscreen) {
            HWND window = GetDeviceWindow(device, params, nullptr);
            if (window && IsWindow(window)) {
                if (BorderlessApplied()) {
                    PostMessageW(window, WM_APP + 0xB0, 0, 0);
                } else {
                    ApplyBorderlessStyle(window);
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

HRESULT WINAPI HookedReset(IDirect3DDevice9* device,
                           D3DPRESENT_PARAMETERS* params) {
    // The proxy owns the outer reset, including the menu's device lifecycle.
    if (device == g_idleDevice && InterlockedCompareExchange(&g_proxyActive, 0, 0)) {
        HRESULT result = g_originalReset(device, params);
        InterlockedIncrement(&g_driverCalls);
        return result;
    }
    D3DPRESENT_PARAMETERS converted = {};
    ConvertMode mode = ConvertPresentParams(params, &converted);
    D3DPRESENT_PARAMETERS* effective =
        mode == ConvertNone ? params : &converted;
    D3DPRESENT_PARAMETERS noMsaa = {};
    SanitizeMsaaIfNeeded(effective, &noMsaa, effective);

    // In borderless/windowed mode a D3D9 device never truly loses cooperative
    // level on Alt+Tab — there is no exclusive mode to leave. GTA's RenderWare
    // still fires a Reset every time the window deactivates and reactivates,
    // though, releasing all DEFAULT-pool resources along the way.  Other ASI
    // mods (SAMPFUNCS, Proper Shaders) hook Present/EndScene and hold their
    // own D3D9 textures; when the Reset is forwarded to the driver those
    // resources are invalidated, and mods that do not expect it crash
    // (SAMPFUNCS access violation at +0x2D142 during the window-message pump).
    //
    // Skip the Reset entirely when:
    //   1. We already forwarded at least one successful Reset, AND
    //   2. The cooperative level is D3D_OK (no actual device loss), AND
    //   3. The effective present parameters are identical to the ones the
    //      device is already running with.
    // This keeps every other mod's resources alive across Alt+Tab, while still
    // allowing genuine resets (resolution changes, 16-bit fallback, first
    // device setup, or a real device-lost recovery).
    if (g_haveForwardedReset && IsRedundantReset(device, effective)) {
        return D3D_OK;
    }

    SettingsMenu::OnLostDevice();
    HRESULT result = g_originalReset(device, effective);

    D3DPRESENT_PARAMETERS compatible = {};
    if (FAILED(result) && mode == ConvertFullscreen &&
        Is16BitFormat(effective->BackBufferFormat)) {
        compatible = *effective;
        compatible.BackBufferFormat = D3DFMT_X8R8G8B8;
        result = g_originalReset(device, &compatible);
        if (SUCCEEDED(result)) {
            effective = &compatible;
        }
    }

    D3DPRESENT_PARAMETERS fallbackNoMsaa = {};
    if (FAILED(result) && effective &&
        (effective->MultiSampleType != D3DMULTISAMPLE_NONE ||
         effective->MultiSampleQuality != 0)) {
        fallbackNoMsaa = *effective;
        fallbackNoMsaa.MultiSampleType = D3DMULTISAMPLE_NONE;
        fallbackNoMsaa.MultiSampleQuality = 0;
        result = g_originalReset(device, &fallbackNoMsaa);
        if (SUCCEEDED(result)) {
            effective = &fallbackNoMsaa;
        }
    }

    D3DPRESENT_PARAMETERS fallbackDefaultInterval = {};
    if (FAILED(result) && effective &&
        effective->PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE) {
        fallbackDefaultInterval = *effective;
        fallbackDefaultInterval.PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;
        result = g_originalReset(device, &fallbackDefaultInterval);
        if (SUCCEEDED(result)) {
            effective = &fallbackDefaultInterval;
        }
    }

    if (FAILED(result) && mode != ConvertNone) {
        result = g_originalReset(device, params);
        mode = ConvertNone;
        effective = params;
    }

    if (SUCCEEDED(result)) {
        if (!g_haveForwardedReset && params &&
            params->PresentationInterval == D3DPRESENT_INTERVAL_ONE &&
            !params->Windowed) {
            // RenderWare's 0x007F99E5 compares ONE vs IMMEDIATE and triggers a
            // second teardown on Alt+Tab; DEFAULT avoids it when standalone.
            params->PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;
        }
        SettingsMenu::OnResetDevice();
        RememberAppliedParams(effective);
        g_haveForwardedReset = true;
        ApplyNoFrameDelay();
        if (mode != ConvertNone) {
            AfterReset(device, effective, mode);
        }
        CheckLiveDevice();
    }

    return result;
}

HRESULT WINAPI HookedCreateDevice(IDirect3D9* self,
                                  UINT adapter,
                                  D3DDEVTYPE deviceType,
                                  HWND focusWindow,
                                  DWORD behaviorFlags,
                                  D3DPRESENT_PARAMETERS* params,
                                  IDirect3DDevice9** device) {
    D3DPRESENT_PARAMETERS converted = {};
    ConvertMode mode = ConvertPresentParams(params, &converted);
    D3DPRESENT_PARAMETERS* effective = mode == ConvertNone ? params : &converted;
    D3DPRESENT_PARAMETERS noMsaa = {};
    SanitizeMsaaIfNeeded(effective, &noMsaa, effective);

    HRESULT result = g_originalCreateDevice(self, adapter, deviceType, focusWindow,
                                            behaviorFlags, effective, device);

    D3DPRESENT_PARAMETERS compatible = {};
    if (FAILED(result) && mode == ConvertFullscreen &&
        effective && Is16BitFormat(effective->BackBufferFormat)) {
        compatible = *effective;
        compatible.BackBufferFormat = D3DFMT_X8R8G8B8;
        result = g_originalCreateDevice(self, adapter, deviceType, focusWindow,
                                        behaviorFlags, &compatible, device);
        if (SUCCEEDED(result)) {
            effective = &compatible;
        }
    }

    if (FAILED(result) && mode != ConvertNone) {
        result = g_originalCreateDevice(self, adapter, deviceType, focusWindow,
                                        behaviorFlags, params, device);
        mode = ConvertNone;
        effective = params;
    }

    if (SUCCEEDED(result) && device && *device) {
        g_creationThread = GetCurrentThreadId();
        g_triedNativeRecovery = false;
        RememberAppliedParams(effective);
        AfterCreateDevice(*device, effective, focusWindow, mode);
    }

    return result;
}

void HookCreateDevice(IDirect3D9* d3d) {
    if (!d3d || InterlockedCompareExchange(&g_createDeviceHookState, 1, 0) != 0) {
        return;
    }

    __try {
        void** vtable = *reinterpret_cast<void***>(d3d);
        if (InstallHook(vtable[kVtableCreateDevice],
                        reinterpret_cast<void*>(&HookedCreateDevice),
                        reinterpret_cast<void**>(&g_originalCreateDevice)) &&
            ApplyQueuedHooks()) {
            // The game creates its device immediately after Direct3DCreate9
            // returns, so this one cannot wait for a batch either.
            return;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    InterlockedExchange(&g_createDeviceHookState, 0);
    g_originalCreateDevice = nullptr;
}

IDirect3D9* WINAPI HookedDirect3DCreate9(UINT sdkVersion) {
    IDirect3D9* d3d = g_originalDirect3DCreate9(sdkVersion);
    HookCreateDevice(d3d);
    return d3d;
}

void TryHookCreateDeviceThroughTemporaryObject(Direct3DCreate9Fn createD3D9) {
    __try {
        IDirect3D9* d3d = createD3D9(D3D_SDK_VERSION);
        if (d3d) {
            HookCreateDevice(d3d);
            d3d->Release();
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

}  // namespace

void RequireNextReset() {
    g_haveForwardedReset = false;
}

void PresentIdleFrame() {
    // The overlay keepalive bypasses the shader proxy. Never present its
    // underlying swap chain from the window timer during desktop switches.
    if (g_shaderProxy || g_menuLost) return;
    if (!g_idleDevice || !g_idleWindow || !IsWindow(g_idleWindow)) {
        return;
    }
    __try {
        if (g_idleDevice->TestCooperativeLevel() != D3D_OK) {
            return;
        }
        // The swap chain's Present rather than the device's: the device's is
        // where SA-MP, CLEO scripts and other mods hook in to draw their
        // interfaces, and the frame being shown again already carries them.
        // A windowed DISCARD chain with one back buffer keeps the last frame
        // in place, so nothing but the presentation itself changes.
        IDirect3DSwapChain9* swapChain = nullptr;
        if (FAILED(g_idleDevice->GetSwapChain(0, &swapChain)) || !swapChain) {
            return;
        }
        swapChain->Present(nullptr, nullptr, nullptr, nullptr, 0);
        swapChain->Release();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ReleaseIdleDevice() {
    IDirect3DDevice9* device = g_idleDevice;
    g_idleDevice = nullptr;
    g_idleWindow = nullptr;
    if (!device) {
        return;
    }
    __try {
        device->Release();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

#pragma comment(linker, "/EXPORT:Moduri_IsImmediateWindow=_Moduri_IsImmediateWindow@4")
extern "C" BOOL WINAPI Moduri_IsImmediateWindow(HWND window) {
    CheckLiveDevice();
    if (!window || window != g_idleWindow || !g_idleDevice ||
        (!GetModuleHandleW(L"ProperShaders.asi") &&
         !GetModuleHandleW(L"ProperShaders.dll"))) {
        return FALSE;
    }
    IDirect3DSwapChain9* chain = nullptr;
    if (FAILED(g_idleDevice->GetSwapChain(0, &chain)) || !chain) {
        return FALSE;
    }
    D3DPRESENT_PARAMETERS actual = {};
    HRESULT hr = chain->GetPresentParameters(&actual);
    chain->Release();
    return SUCCEEDED(hr) && actual.Windowed &&
           actual.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE;
}

// Called only by SampFixes at RenderWare's lost-device recovery site.
// Keep the live device chain intact even if another wrapper took over.
#pragma comment(linker, "/EXPORT:Moduri_RecoverWindowedDevice=_Moduri_RecoverWindowedDevice@12")
extern "C" BOOL WINAPI Moduri_RecoverWindowedDevice(IDirect3DDevice9* device,
                                                      D3DPRESENT_PARAMETERS* params,
                                                      HRESULT* status) {
    CheckLiveDevice();
    if (!g_shaderProxy || !g_idleDevice || !device || !params || !status ||
        device != *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28)) {
        return FALSE;
    }
    const HRESULT coop = device->TestCooperativeLevel();
    if (coop != D3DERR_DEVICENOTRESET && !g_menuLost) {
        return FALSE;
    }
    D3DPRESENT_PARAMETERS converted = {}, noMsaa = {};
    ConvertMode mode = ConvertPresentParams(params, &converted);
    auto* effective = mode == ConvertNone ? params : &converted;
    SanitizeMsaaIfNeeded(effective, &noMsaa, effective);
    if (!g_menuLost) {
        SettingsMenu::OnLostDevice();
        g_menuLost = true;
        // Only before the first Reset. Subsequent failed-reset retries must
        // not issue state changes. Never release a shader-owned reference.
        if (GetCurrentThreadId() == g_creationThread &&
            g_idleDevice->TestCooperativeLevel() == D3DERR_DEVICENOTRESET) {
            for (DWORD i = 0; i < 16; ++i) {
                g_idleDevice->SetTexture(i, nullptr);
            }
            g_idleDevice->SetDepthStencilSurface(nullptr);
            for (DWORD i = 1; i < 4; ++i) {
                g_idleDevice->SetRenderTarget(i, nullptr);
            }
            IDirect3DSurface9* back = nullptr;
            if (SUCCEEDED(g_idleDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) && back) {
                g_idleDevice->SetRenderTarget(0, back);
                back->Release();
            }
        }
    }
    const BOOL windowed = effective->Windowed;
    const D3DPRESENT_PARAMETERS requested = *effective;
    InterlockedExchange(&g_driverCalls, 0);
    InterlockedIncrement(&g_proxyActive);
    HRESULT result = device->Reset(effective);
    // The proxy has now run its lost-device cleanup. Only try the underlying
    // windowed device once per loss, on its creation thread. Reset may mutate
    // its arguments, so each layer gets a fresh copy. Only a successful
    // proxy call can signal that the shader resources are ready again.
    if (result == D3DERR_INVALIDCALL && !g_driverCalls && !g_triedNativeRecovery &&
        windowed && g_idleDevice && g_idleWindow && IsWindow(g_idleWindow) &&
        (!requested.hDeviceWindow || requested.hDeviceWindow == g_idleWindow) &&
        GetCurrentThreadId() == g_creationThread && g_originalReset &&
        g_idleDevice->TestCooperativeLevel() == D3DERR_DEVICENOTRESET) {
        g_triedNativeRecovery = true;
        D3DPRESENT_PARAMETERS native = requested;
        native.hDeviceWindow = g_idleWindow;
        if (SUCCEEDED(g_originalReset(g_idleDevice, &native))) {
            *effective = requested;
            result = device->Reset(effective);
        }
    }
    InterlockedDecrement(&g_proxyActive);
    if (SUCCEEDED(result)) {
        g_triedNativeRecovery = false;
        SettingsMenu::OnResetDevice();
        g_menuLost = false;
        RememberAppliedParams(effective);
        g_haveForwardedReset = true;
        ApplyNoFrameDelay();
        AfterReset(device, effective, mode);
    }
    *status = result;
    return TRUE;
}

void CheckLiveDevice() {
    static bool checked = false;
    if (checked || !g_originalReset || !g_idleDevice) {
        return;
    }
    auto* live = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
    if (!live || live == g_idleDevice) {
        return;
    }
    void* target = (*reinterpret_cast<void***>(live))[kVtableReset];
    HMODULE owner = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(target), &owner)) {
        return;
    }
    checked = true;
    char name[MAX_PATH] = {};
    GetModuleFileNameA(owner, name, MAX_PATH - 1);
    const char* base = strrchr(name, '\\');
    base = base ? base + 1 : name;
    bool proper = !_stricmp(base, "ProperShaders.asi") || !_stricmp(base, "ProperShaders.dll");
    g_shaderProxy = proper;
    if (proper) {
        InstallProxyDepthHook(live);
    }
}

bool IsShaderProxyActive() {
    return g_shaderProxy;
}

void InstallD3D9Hooks() {
    // The game imports d3d9.dll statically, so by the time this runs it is
    // already loaded. Take the handle instead of calling LoadLibrary: many
    // modpacks ship a proxy d3d9.dll of their own (ENB, mod_sa and friends),
    // and there is no reason for this plugin to add a reference to it, let
    // alone force one to load that the game itself never asked for.
    HMODULE d3d9 = GetModuleHandleW(L"d3d9.dll");
    if (!d3d9) {
        d3d9 = LoadLibraryW(L"d3d9.dll");
        if (!d3d9) {
            return;
        }
    } else {
    }

    auto createD3D9 = reinterpret_cast<Direct3DCreate9Fn>(
        GetProcAddress(d3d9, "Direct3DCreate9"));
    if (!createD3D9) {
        return;
    }

    if (InstallHook(reinterpret_cast<void*>(createD3D9),
                    reinterpret_cast<void*>(&HookedDirect3DCreate9),
                    reinterpret_cast<void**>(&g_originalDirect3DCreate9))) {
        return;
    }

    // Only worth the risk when the export hook is unavailable. Creating a
    // D3D9 object here means running the display-driver and AppCompat
    // (DWM8And16BitMitigation) initialization paths on this thread while
    // the game thread may be running the very same code, and releasing
    // the object can unload the driver DLL underneath it. With the export
    // hook in place every future Direct3DCreate9 comes through us anyway.
    TryHookCreateDeviceThroughTemporaryObject(createD3D9);
}

}  // namespace bm
