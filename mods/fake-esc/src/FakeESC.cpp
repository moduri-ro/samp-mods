#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>

// ============================================================================
// FakeESC.asi v1.0 by moduri.ro
//
// Transparent / Live ESC Menu & Anti-AFK (Work in Background) for SA-MP:
//   - Transparent ESC: keeps the live 3D game world running & visible behind
//     the native ESC pause menu (no black screen, no flash, free cursor).
//   - Fake ESC / Anti-AFK: prevents ESC and Alt-Tab / Minimize from pausing
//     simulation or SA-MP network sync (no AFK hourglass, earn seconds while
//     minimized or in ESC).
//   - Auto-Mute Audio: cleanly silences GTA SFX, music & SA-MP BASS streams
//     while in ESC or minimized/unfocused (keeps Audio Setup preview working).
//
// Compatible with SA-MP 0.3.7-R1..R5, 0.3.DL-R1, ModLoader, and Borderless.asi.
// ============================================================================

#pragma comment(linker, "/EXPORT:fake_esc_info=_fake_esc_info@0")

extern "C" __declspec(dllexport) const char* __stdcall fake_esc_info()
{
    return "FakeESC.asi v1.0 by moduri.ro - Transparent Live ESC & Anti-AFK";
}

namespace
{
    HMODULE g_hSelf = nullptr;
    HANDLE  g_hInitThread = nullptr;
    volatile LONG g_bShuttingDown = 0;

    char g_moduleDir[MAX_PATH] = {};
    char g_iniPath[MAX_PATH]   = {};

    // Configuration
    bool g_bTransparentEsc        = true;
    int  g_nEscBackdropOpacity    = 0;
    bool g_bAntiAfk               = true;
    bool g_bMuteAudioWhenInactive = true;

    // Hook originals / trampolines
    void* g_origFrontEndProcess  = nullptr;
    void* g_origMenuDrawBgRect   = nullptr;
    void* g_origCHudDraw         = nullptr;
    void* g_origIdleMouseCenter  = nullptr;

    // Audio mute state
    bool     g_bAudioMuted         = false;
    float    g_savedMusicFader     = 1.0f;
    float    g_savedEffectsFader   = 1.0f;
    float    g_savedStreamFader    = 1.0f;
    float    g_savedNonStreamFader = 1.0f;
    bool     g_bBassVolSaved       = false;
    uint32_t g_savedBassStreamVol  = 10000;
    bool     g_bPrevWindowFocused  = true;

    // Cross-module hook mutex (shared with SampFixes.asi & other moduri.ro ASIs)
    struct ScopedHookMutex
    {
        HANDLE hMutex;
        ScopedHookMutex()
        {
            hMutex = CreateMutexA(nullptr, FALSE, "Local\\ModuriAsiHookMutex");
            if (hMutex)
                WaitForSingleObject(hMutex, 5000);
        }
        ~ScopedHookMutex()
        {
            if (hMutex)
            {
                ReleaseMutex(hMutex);
                CloseHandle(hMutex);
            }
        }
    };

    void InitPaths()
    {
        char path[MAX_PATH] = {};
        if (GetModuleFileNameA(g_hSelf, path, MAX_PATH))
        {
            char* slash = strrchr(path, '\\');
            if (slash)
            {
                size_t len = static_cast<size_t>(slash - path);
                if (len < sizeof(g_moduleDir))
                {
                    memcpy(g_moduleDir, path, len);
                    g_moduleDir[len] = '\0';
                }
            }
        }
        if (g_moduleDir[0] == '\0')
            strcpy_s(g_moduleDir, ".");

        snprintf(g_iniPath, sizeof(g_iniPath), "%s\\FakeESC.ini", g_moduleDir);
    }

    void LoadConfig()
    {
        if (GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES)
        {
            FILE* f = fopen(g_iniPath, "w");
            if (f)
            {
                fputs(
                    "; ==============================================================================\n"
                    "; FakeESC.ini by moduri.ro\n"
                    "; Transparent / Live ESC & Anti-AFK (Work in Background) for SA-MP\n"
                    "; ==============================================================================\n\n"
                    "[FakeESC]\n"
                    "; Live transparent ESC menu (keeps 3D game running & visible behind ESC)\n"
                    "TransparentEsc=1\n\n"
                    "; Backdrop darkness behind ESC (0 = clear/same as game, 115 = subtle dim, 255 = black)\n"
                    "EscBackdropOpacity=0\n\n"
                    "; Anti-AFK / Work in Background (keeps game & SA-MP sync running when minimized/ESC)\n"
                    "AntiAfk=1\n\n"
                    "; Automatically mute game audio & server radio streams while in ESC or minimized\n"
                    "MuteAudioWhenInactive=1\n",
                    f);
                fclose(f);
            }
        }

        g_bTransparentEsc        = GetPrivateProfileIntA("FakeESC", "TransparentEsc", 1, g_iniPath) != 0;
        g_nEscBackdropOpacity    = std::clamp(static_cast<int>(GetPrivateProfileIntA("FakeESC", "EscBackdropOpacity", 0, g_iniPath)), 0, 255);
        g_bAntiAfk               = GetPrivateProfileIntA("FakeESC", "AntiAfk", 1, g_iniPath) != 0;
        g_bMuteAudioWhenInactive = GetPrivateProfileIntA("FakeESC", "MuteAudioWhenInactive", 1, g_iniPath) != 0;
    }

    bool PatchBytesChecked(uintptr_t addr, const uint8_t* expected, const uint8_t* replacement, size_t len)
    {
        ScopedHookMutex lock;
        uint8_t* p = reinterpret_cast<uint8_t*>(addr);
        if (expected && memcmp(p, expected, len) != 0)
            return false;

        DWORD oldProt = 0;
        if (!VirtualProtect(p, len, PAGE_EXECUTE_READWRITE, &oldProt))
            return false;

        memcpy(p, replacement, len);
        FlushInstructionCache(GetCurrentProcess(), p, len);
        VirtualProtect(p, len, oldProt, &oldProt);
        return true;
    }

    bool PatchRel32Call(void* callSite, void* newTarget, void** outOrigTarget)
    {
        ScopedHookMutex lock;
        uint8_t* p = reinterpret_cast<uint8_t*>(callSite);
        if (p[0] != 0xE8)
            return false;

        DWORD oldProt = 0;
        if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt))
            return false;

        int32_t oldDisp = *reinterpret_cast<int32_t*>(p + 1);
        if (outOrigTarget)
            *outOrigTarget = p + 5 + oldDisp;

        int32_t newDisp = static_cast<int32_t>(reinterpret_cast<uint8_t*>(newTarget) - (p + 5));
        *reinterpret_cast<int32_t*>(p + 1) = newDisp;
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        VirtualProtect(p, 5, oldProt, &oldProt);
        return true;
    }

    bool InstallJumpHook(void* targetAddr, void* detourAddr, void** outOrigTrampoline, size_t copyLen)
    {
        ScopedHookMutex lock;
        uint8_t* target = reinterpret_cast<uint8_t*>(targetAddr);
        DWORD oldProt = 0;
        if (!VirtualProtect(target, 16, PAGE_EXECUTE_READWRITE, &oldProt))
            return false;

        if (target[0] == 0xE9)
        {
            int32_t existingDisp = *reinterpret_cast<int32_t*>(target + 1);
            uint8_t* prevTarget = target + 5 + existingDisp;

            uint8_t* tramp = reinterpret_cast<uint8_t*>(
                VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
            if (!tramp)
            {
                VirtualProtect(target, 16, oldProt, &oldProt);
                return false;
            }
            tramp[0] = 0xE9;
            *reinterpret_cast<int32_t*>(tramp + 1) = static_cast<int32_t>(prevTarget - (tramp + 5));
            FlushInstructionCache(GetCurrentProcess(), tramp, 5);

            *reinterpret_cast<int32_t*>(target + 1) =
                static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));
            FlushInstructionCache(GetCurrentProcess(), target, 5);
            VirtualProtect(target, 16, oldProt, &oldProt);
            if (outOrigTrampoline)
                *outOrigTrampoline = tramp;
            return true;
        }

        if (copyLen < 5 || copyLen > 14)
        {
            VirtualProtect(target, 16, oldProt, &oldProt);
            return false;
        }

        uint8_t* tramp = reinterpret_cast<uint8_t*>(
            VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!tramp)
        {
            VirtualProtect(target, 16, oldProt, &oldProt);
            return false;
        }

        memcpy(tramp, target, copyLen);
        tramp[copyLen] = 0xE9;
        *reinterpret_cast<int32_t*>(tramp + copyLen + 1) =
            static_cast<int32_t>((target + copyLen) - (tramp + copyLen + 5));
        FlushInstructionCache(GetCurrentProcess(), tramp, copyLen + 5);

        target[0] = 0xE9;
        *reinterpret_cast<int32_t*>(target + 1) =
            static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));
        for (size_t i = 5; i < copyLen; ++i)
            target[i] = 0x90;
        FlushInstructionCache(GetCurrentProcess(), target, copyLen);
        VirtualProtect(target, 16, oldProt, &oldProt);

        if (outOrigTrampoline)
            *outOrigTrampoline = tramp;
        return true;
    }

    bool IsGameWindowFocusedNow()
    {
        HWND gameWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        if (!gameWnd || !IsWindow(gameWnd))
            return true;
        if (IsIconic(gameWnd))
            return false;
        HWND fg = GetForegroundWindow();
        if (!fg)
            return false;
        if (fg == gameWnd)
            return true;
        return GetAncestor(fg, GA_ROOT) == gameWnd;
    }

    void SetBassStreamVolumeMuted(bool mute)
    {
        HMODULE hBass = GetModuleHandleA("bass.dll");
        if (!hBass)
            return;

        using BassGetConfigFn = uint32_t(WINAPI*)(uint32_t option);
        using BassSetConfigFn = BOOL(WINAPI*)(uint32_t option, uint32_t value);
        auto fnGet = reinterpret_cast<BassGetConfigFn>(GetProcAddress(hBass, "BASS_GetConfig"));
        auto fnSet = reinterpret_cast<BassSetConfigFn>(GetProcAddress(hBass, "BASS_SetConfig"));
        if (!fnGet || !fnSet)
            return;

        constexpr uint32_t kBassConfigGvolStream = 5;
        if (mute)
        {
            if (!g_bBassVolSaved)
            {
                uint32_t cur = fnGet(kBassConfigGvolStream);
                if (cur != 0xFFFFFFFFu)
                {
                    g_savedBassStreamVol = cur;
                    g_bBassVolSaved = true;
                }
            }
            fnSet(kBassConfigGvolStream, 0);
        }
        else if (g_bBassVolSaved)
        {
            fnSet(kBassConfigGvolStream, g_savedBassStreamVol);
            g_bBassVolSaved = false;
        }
    }

    void UpdateAudioMute(bool wantMute)
    {
        float* pMusicFader     = reinterpret_cast<float*>(0x00B5F8B8 + 0x418);
        float* pEffectsFader   = reinterpret_cast<float*>(0x00B5F8B8 + 0x41C);
        float* pStreamFader    = reinterpret_cast<float*>(0x00B5F8B8 + 0x420);
        float* pNonStreamFader = reinterpret_cast<float*>(0x00B5F8B8 + 0x424);

        if (wantMute)
        {
            if (!g_bAudioMuted)
            {
                g_savedMusicFader     = (*pMusicFader > 0.001f) ? *pMusicFader : 1.0f;
                g_savedEffectsFader   = (*pEffectsFader > 0.001f) ? *pEffectsFader : 1.0f;
                g_savedStreamFader    = (*pStreamFader > 0.001f) ? *pStreamFader : 1.0f;
                g_savedNonStreamFader = (*pNonStreamFader > 0.001f) ? *pNonStreamFader : 1.0f;
                g_bAudioMuted = true;
                SetBassStreamVolumeMuted(true);
            }
            *pMusicFader     = 0.0f;
            *pEffectsFader   = 0.0f;
            *pStreamFader    = 0.0f;
            *pNonStreamFader = 0.0f;
        }
        else if (g_bAudioMuted)
        {
            *pMusicFader     = g_savedMusicFader;
            *pEffectsFader   = g_savedEffectsFader;
            *pStreamFader    = g_savedStreamFader;
            *pNonStreamFader = g_savedNonStreamFader;
            g_bAudioMuted = false;
            SetBassStreamVolumeMuted(false);
        }
    }

    void ClearPlayerPadInput(bool clearFullMouseAndKeys)
    {
        if (clearFullMouseAndKeys)
        {
            memset(reinterpret_cast<void*>(0x00B73418), 0, 0x14);
            memset(reinterpret_cast<void*>(0x00B73190), 0, 0x270);
        }
        else
        {
            // Zero only mouse delta z/x/y (+0x08..+0x13) so camera never spins
            // behind ESC while preserving lmb/rmb hold state for sliders & map drag.
            memset(reinterpret_cast<void*>(0x00B73420), 0, 0x0C);
        }

        using GetPadFn = void* (__cdecl*)(int);
        void* pad0 = reinterpret_cast<GetPadFn>(0x0053FB70)(0);
        if (pad0)
            memset(pad0, 0, 0x30);
    }

    void __cdecl Hook_IdleMouseCenter(void* pos)
    {
        if ((g_bTransparentEsc && *reinterpret_cast<uint8_t*>(0x00BA67A4) != 0) ||
            (g_bAntiAfk && !IsGameWindowFocusedNow()))
            return;

        if (g_origIdleMouseCenter)
        {
            using MouseSetPosFn = void(__cdecl*)(void*);
            reinterpret_cast<MouseSetPosFn>(g_origIdleMouseCenter)(pos);
        }
    }

    int __fastcall Hook_FrontEndProcess(void* thisPtr, void* /*edx*/)
    {
        const bool isFocused = IsGameWindowFocusedNow();

        if (g_bAntiAfk)
        {
            // Keep GTA's focus flag set so Borderless.asi doesn't trigger its
            // 500ms idle present timer while the real loop is already running.
            *reinterpret_cast<uint32_t*>(0x008D621C) = 1;
        }

        int ret = 0;
        if (!isFocused && g_bAntiAfk)
        {
            ClearPlayerPadInput(true);
            Sleep(25);
        }
        else
        {
            if (!g_bPrevWindowFocused)
                ClearPlayerPadInput(true);

            if (g_origFrontEndProcess)
            {
                using ProcessFn = int(__thiscall*)(void*);
                ret = reinterpret_cast<ProcessFn>(g_origFrontEndProcess)(thisPtr);
            }

            const bool menuActive = (*reinterpret_cast<uint8_t*>(0x00BA67A4) != 0);
            if (menuActive && (g_bTransparentEsc || g_bAntiAfk))
            {
                *reinterpret_cast<uint8_t*>(0x00B7CB49) = 0;
                ClearPlayerPadInput(false);
            }
        }

        g_bPrevWindowFocused = isFocused;

        if (g_bMuteAudioWhenInactive)
        {
            const bool menuActive = (*reinterpret_cast<uint8_t*>(0x00BA67A4) != 0);
            const int8_t menuPage = *reinterpret_cast<int8_t*>(0x00BA6748 + 0x15D);
            const bool wantMute = (!isFocused && g_bAntiAfk) ||
                                  (menuActive && (g_bTransparentEsc || g_bAntiAfk) && menuPage != 3);
            UpdateAudioMute(wantMute);
        }

        return ret;
    }

    void __cdecl Hook_MenuDrawBgRect(void* rect, uint8_t* rgba)
    {
        if (g_bTransparentEsc && rgba)
        {
            const int8_t menuPage = *reinterpret_cast<int8_t*>(0x00BA6748 + 0x15D);
            if (menuPage != 5 /* MENUPAGE_MAP */)
            {
                *reinterpret_cast<uint8_t*>(0x00BA8298) = 0;
                if (g_nEscBackdropOpacity <= 0)
                    return;
                rgba[3] = static_cast<uint8_t>(g_nEscBackdropOpacity);
            }
        }

        if (g_origMenuDrawBgRect)
        {
            using DrawRectFn = void(__cdecl*)(void*, uint8_t*);
            reinterpret_cast<DrawRectFn>(g_origMenuDrawBgRect)(rect, rgba);
        }
    }

    void __cdecl Hook_CHud_Draw()
    {
        if (g_bTransparentEsc && *reinterpret_cast<uint8_t*>(0x00BA67A4) != 0)
            return;

        if (g_origCHudDraw)
        {
            using DrawHudFn = void(__cdecl*)();
            reinterpret_cast<DrawHudFn>(g_origCHudDraw)();
        }
    }

    DWORD WINAPI InitThread(LPVOID)
    {
        // Wait for samp.dll so we only activate in SA-MP
        HMODULE hSamp = nullptr;
        for (int i = 0; i < 600 && !g_bShuttingDown; ++i)
        {
            hSamp = GetModuleHandleA("samp.dll");
            if (hSamp) break;
            Sleep(50);
        }

        if (!hSamp || g_bShuttingDown)
            return 0;

        Sleep(150);
        if (g_bShuttingDown)
            return 0;

        if (!g_bTransparentEsc && !g_bAntiAfk)
            return 0;

        // Hook FrontEndMenuManager.Process() call in CGame::Process (0x0053BF44)
        PatchRel32Call(reinterpret_cast<void*>(0x0053BF44), &Hook_FrontEndProcess, &g_origFrontEndProcess);

        // Prevent Idle()'s per-frame RsMouseSetPos(center) (0x0053E9F1) from trapping ESC/background cursor
        PatchRel32Call(reinterpret_cast<void*>(0x0053E9F1), &Hook_IdleMouseCenter, &g_origIdleMouseCenter);

        // Never freeze simulation/SA-MP sync when pressing ESC (CTimer::StartUserPause @ 0x00561AF0)
        static const uint8_t kStartPause[7] = { 0xC6, 0x05, 0x49, 0xCB, 0xB7, 0x00, 0x01 };
        static const uint8_t kRet[1]        = { 0xC3 };
        PatchBytesChecked(0x00561AF0, kStartPause, kRet, 1);

        if (g_bTransparentEsc)
        {
            // Idle (0x0053E9B3): keep rendering live 3D world behind ESC
            static const uint8_t kIdleJne[6] = { 0x0F, 0x85, 0x60, 0x01, 0x00, 0x00 };
            static const uint8_t kNop6[6]    = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
            PatchBytesChecked(0x0053E9B3, kIdleJne, kNop6, 6);

            // SwitchMenuOnAndOff (0x00576E1E..0x00576E38): remove 2-frame black flash on ESC
            static const uint8_t kNop5[5] = { 0x90, 0x90, 0x90, 0x90, 0x90 };
            const uintptr_t flashCalls[4] = { 0x00576E1E, 0x00576E23, 0x00576E33, 0x00576E38 };
            for (uintptr_t addr : flashCalls)
            {
                if (*reinterpret_cast<uint8_t*>(addr) == 0xE8)
                    PatchBytesChecked(addr, nullptr, kNop5, 5);
            }

            // SwitchMenuOnAndOff (0x00576E67): do not set CPad::DisablePlayerControls = 1
            // while ESC is open — GTA's vehicle physics slams the brakes hard when that flag
            // is set (unfair ESC-brake stop). ClearPlayerPadInput() already blocks all input
            // so vehicles coast naturally on momentum instead of braking!
            static const uint8_t kSetDisableCtrl[9] = { 0x66, 0xC7, 0x80, 0x0E, 0x01, 0x00, 0x00, 0x01, 0x00 };
            static const uint8_t kNop9[9]           = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
            PatchBytesChecked(0x00576E67, kSetDisableCtrl, kNop9, 9);

            // DrawBackground (0x0057B9BB): clear/translucent backdrop + hide static artwork
            PatchRel32Call(reinterpret_cast<void*>(0x0057B9BB), &Hook_MenuDrawBgRect, &g_origMenuDrawBgRect);

            // CHud::Draw (0x0058FAE0): hide native GTA HUD while ESC is open
            InstallJumpHook(reinterpret_cast<void*>(0x0058FAE0), &Hook_CHud_Draw, &g_origCHudDraw, 7);
        }

        if (g_bAntiAfk)
        {
            // Keep ForegroundApp (0x008D621C) = 1 on BOTH WM_ACTIVATE (0x00747FB0) and
            // WM_ACTIVATEAPP (0x00748054) so SA-MP never pauses sync / shows AFK hourglass.
            static const uint8_t kSetFgZero[10] = { 0xC7, 0x05, 0x1C, 0x62, 0x8D, 0x00, 0x00, 0x00, 0x00, 0x00 };
            static const uint8_t kSetFgOne[10]  = { 0xC7, 0x05, 0x1C, 0x62, 0x8D, 0x00, 0x01, 0x00, 0x00, 0x00 };
            PatchBytesChecked(0x00747FB0, kSetFgZero, kSetFgOne, 10);
            PatchBytesChecked(0x00748054, kSetFgZero, kSetFgOne, 10);

            // Disable background WaitMessage/focus-loss throttle (0x0074542B, 8 bytes)
            static const uint8_t kWaitMsg[8] = { 0x50, 0x51, 0xFF, 0x15, 0x00, 0x83, 0x85, 0x00 };
            static const uint8_t kNop8[8]    = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
            PatchBytesChecked(0x0074542B, kWaitMsg, kNop8, 8);

            // Idle() background pause skip (0x0053EA88, 6 bytes)
            static const uint8_t kIdleBgJe[6] = { 0x0F, 0x84, 0x7B, 0x01, 0x00, 0x00 };
            static const uint8_t kNop6[6]     = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
            PatchBytesChecked(0x0053EA88, kIdleBgJe, kNop6, 6);

            // WinMain (0x00748A8D): keep calling Idle() when unfocused/minimized
            static const uint8_t kWinMainJe[6] = { 0x0F, 0x84, 0x20, 0x03, 0x00, 0x00 };
            PatchBytesChecked(0x00748A8D, kWinMainJe, kNop6, 6);

            // WM_SETFOCUS auto-ESC trigger (0x0053BC60): never auto-open ESC on refocus
            static const uint8_t kSetFocusEsc[5] = { 0xA0, 0x31, 0x68, 0xBA, 0x00 };
            PatchBytesChecked(0x0053BC60, kSetFocusEsc, kRet, 1);
        }

        return 0;
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hSelf = hModule;
        DisableThreadLibraryCalls(hModule);
        InitPaths();
        LoadConfig();
        g_hInitThread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        InterlockedExchange(&g_bShuttingDown, 1);
        if (g_hInitThread)
        {
            CloseHandle(g_hInitThread);
            g_hInitThread = nullptr;
        }
    }
    return TRUE;
}
