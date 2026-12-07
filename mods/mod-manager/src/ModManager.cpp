#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include "ModLoaderConfig.h"
#include "SettingsMenu.h"
#include "../../../shared/ModuriD3D9ResetHook.h"

// ============================================================================
// ModManager.asi by moduri.ro
//
// In-game ModLoader Mod Manager (/modmanager, /mods):
//   - Auto-discovers third-party mods inside modloader/ (Proper Shaders,
//     MixSets, textures, vegetation, wheels, etc.).
//   - Toggles mods ON/OFF cleanly via modloader/modloader.ini
//     ([Profiles.<Profile>.IgnoreMods]) without deleting files.
// ============================================================================

#pragma comment(linker, "/EXPORT:mod_manager_info=_mod_manager_info@0")

extern "C" __declspec(dllexport) const char* __stdcall mod_manager_info()
{
    return "ModManager.asi v1.0 by moduri.ro - In-Game ModLoader Manager";
}

namespace
{
    volatile LONG g_bShuttingDown = 0;
    HANDLE g_hInitThread = nullptr;
    void* g_origDrawAfterFade = reinterpret_cast<void*>(0x0058D490);

    void __cdecl Hook_DrawAfterFade()
    {
        if (g_origDrawAfterFade)
            reinterpret_cast<void(__cdecl*)()>(g_origDrawAfterFade)();
        else
            reinterpret_cast<void(__cdecl*)()>(0x0058D490)();

        if (SettingsMenu::ShouldSuppressEscPause())
        {
            *reinterpret_cast<uint8_t*>(0x00BA67A4 + 0x5C) = 0; // FrontEndMenuManager.m_bMenuActive
            *reinterpret_cast<uint8_t*>(0x00B7CB49) = 0;        // CTimer::m_UserPause
            *reinterpret_cast<int16_t*>(0x00B72CA0) = 0;        // CPad ESC key
        }

        SettingsMenu::RecordFpsFrame();
        SettingsMenu::Render();
    }

    bool HookCall(void* callSite, void* newTarget, void** outOrigTarget)
    {
        HANDLE hMutex = CreateMutexA(nullptr, FALSE, "Local\\ModuriRo_GtaSaHookPatchMutex");
        if (hMutex)
            WaitForSingleObject(hMutex, 5000);

        uint8_t* p = reinterpret_cast<uint8_t*>(callSite);
        DWORD oldProt = 0;
        bool ok = false;
        if (VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt))
        {
            if (p[0] == 0xE8)
            {
                int32_t disp = *reinterpret_cast<int32_t*>(p + 1);
                if (outOrigTarget)
                    *outOrigTarget = p + 5 + disp;

                int32_t newDisp = static_cast<int32_t>(reinterpret_cast<uint8_t*>(newTarget) - (p + 5));
                *reinterpret_cast<int32_t*>(p + 1) = newDisp;
                FlushInstructionCache(GetCurrentProcess(), p, 5);
                ok = true;
            }
            VirtualProtect(p, 5, oldProt, &oldProt);
        }

        if (hMutex)
        {
            ReleaseMutex(hMutex);
            CloseHandle(hMutex);
        }
        return ok;
    }

    DWORD WINAPI InitThread(LPVOID)
    {
        HMODULE hSamp = nullptr;
        for (int i = 0; i < 600 && !g_bShuttingDown; ++i)
        {
            hSamp = GetModuleHandleA("samp.dll");
            if (hSamp) break;
            Sleep(50);
        }
        if (!hSamp || g_bShuttingDown)
            return 0;

        Sleep(200);
        if (g_bShuttingDown)
            return 0;

        ModLoaderConfig::Initialize();
        SettingsMenu::Initialize();
        HookCall(reinterpret_cast<void*>(0x0053EBA2), &Hook_DrawAfterFade, &g_origDrawAfterFade);
        ModuriD3D9Reset::Install(&SettingsMenu::OnLostDevice, &SettingsMenu::OnResetDevice);
        return 0;
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        g_hInitThread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        InterlockedExchange(&g_bShuttingDown, 1);
        ModuriD3D9Reset::Disable();
        SettingsMenu::Shutdown();
        if (g_hInitThread)
        {
            CloseHandle(g_hInitThread);
            g_hInitThread = nullptr;
        }
    }
    return TRUE;
}
