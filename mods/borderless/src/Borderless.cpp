#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

#include "Borderless.h"
#include "Config.h"
#include "SettingsMenu.h"
#include "../../tools/shared/ModuriD3D9ResetHook.h"

#include "MinHook.h"
#include "core/hook.h"
#include "core/memory.h"
#include "core/module.h"
#include "d3d9/device_hooks.h"
#include "game/addresses.h"
#include "game/patches.h"
#include "input/cursor.h"
#include "input/key_filter.h"
#include "input/message_pump.h"
#include "window/borderless.h"
#include "window/display_mode.h"
#include "window/window_proc.h"

#pragma comment(linker, "/EXPORT:borderless_mod_info=_borderless_mod_info@0")

extern "C" __declspec(dllexport) const char* __stdcall borderless_mod_info()
{
    return "Borderless.asi v2.0 by moduri.ro (powered by sa-borderless-mode v1.9.1)";
}

namespace
{
    void* g_origDrawAfterFade = reinterpret_cast<void*>(0x0058D490);
    bool  g_didInGamePopUp    = false;

    void __cdecl Hook_DrawAfterFade()
    {
        if (g_origDrawAfterFade)
            reinterpret_cast<void(__cdecl*)()>(g_origDrawAfterFade)();
        else
            reinterpret_cast<void(__cdecl*)()>(0x0058D490)();

        // One-time startup pop-up once SA-MP finishes loading into the world
        // (fixes Windows 11 ForegroundLockTimeout leaving GTA:SA:MP behind other windows)
        if (!g_didInGamePopUp && Config::GetStartupMode() != 0)
        {
            using FindPlayerPedFn = void* (__cdecl*)(int);
            auto pFindPlayerPed = reinterpret_cast<FindPlayerPedFn>(0x0056E210);
            const bool playerReady = (pFindPlayerPed && pFindPlayerPed(0) != nullptr);
            if (playerReady)
            {
                g_didInGamePopUp = true;
                if (Config::GetTaskbarFix() && !bm::WindowPutAway() && !bm::GameOwnsForeground())
                {
                    HWND wnd = bm::HookedWindow();
                    if (!wnd)
                        wnd = *reinterpret_cast<HWND*>(0x00C97C1C);
                    if (wnd && IsWindow(wnd))
                        bm::ForceBringToFront(wnd);
                }
            }
        }

        if (SettingsMenu::ShouldSuppressEscPause())
        {
            // FrontEndMenuManager (0x00BA6748) + 0x5C = m_bMenuActive (0x00BA67A4)
            *reinterpret_cast<uint8_t*>(0x00BA67A4) = 0;
            *reinterpret_cast<uint8_t*>(0x00B7CB49) = 0;
            *reinterpret_cast<int16_t*>(0x00B72CA0) = 0;
        }

        SettingsMenu::Render();
        if (Config::GetStartupMode() != 0 && Config::GetMode() != 0)
        {
            HWND wnd = bm::HookedWindow();
            if (!wnd)
                wnd = *reinterpret_cast<HWND*>(0x00C97C1C);
            bm::UpdateCursorClip(wnd);
        }
        else
        {
            bm::ReleaseCursorClip();
        }
        bm::CheckLiveDevice();
    }

    bool HookCallRel32(void* callSite, void* newTarget, void** outOrigTarget)
    {
        bm::ThreadFreezeLock lock;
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
        return ok;
    }

    DWORD WINAPI InitializeThread(LPVOID)
    {
        Config::Load();

        if (Config::GetStartupMode() != 0)
        {
            bm::MakeProcessDpiAware();

            MH_STATUS status = MH_Initialize();
            if (status == MH_OK || status == MH_ERROR_ALREADY_INITIALIZED)
            {
                bm::CaptureDesktopMode();
                bm::UpdateGameRefreshRate();

                bm::HookApplyVideoMode();
                bm::HookChangeDisplaySettings();
                bm::InstallD3D9Hooks();
                bm::HookSetCursorPos();
                bm::HookKeyStateApis();
                bm::HookMessagePump();
                bm::ApplyQueuedHooks();
            }
        }

        // Wait for samp.dll so /borderless and /mods menu commands can register cleanly
        HMODULE hSamp = nullptr;
        for (int i = 0; i < 600; ++i)
        {
            hSamp = GetModuleHandleA("samp.dll");
            if (hSamp)
                break;
            Sleep(50);
        }

        if (hSamp)
        {
            if (bm::game::IsSupportedExecutable())
            {
                if (!HookCallRel32(reinterpret_cast<void*>(0x0053EBA2), &Hook_DrawAfterFade, &g_origDrawAfterFade))
                {
                    if (MH_CreateHook(reinterpret_cast<void*>(0x0058D490),
                                      reinterpret_cast<void*>(&Hook_DrawAfterFade),
                                      &g_origDrawAfterFade) == MH_OK)
                    {
                        MH_EnableHook(reinterpret_cast<void*>(0x0058D490));
                    }
                }
                if (Config::GetStartupMode() == 0)
                {
                    ModuriD3D9Reset::Install(&SettingsMenu::OnLostDevice, &SettingsMenu::OnResetDevice);
                }
            }
            for (int i = 0; i < 60; ++i)
            {
                SettingsMenu::Initialize();
                Sleep(250);
            }
        }

        return 0;
    }
}

void Borderless::ApplyLiveWindowPlacement(bool forceForeground)
{
    if (Config::GetStartupMode() == 0 || Config::GetMode() == 0)
        return;

    HWND wnd = bm::HookedWindow();
    if (!wnd)
        wnd = *reinterpret_cast<HWND*>(0x00C97C1C);
    if (!wnd || !IsWindow(wnd))
        return;

    // Defer SetWindowPos out of Hook_DrawAfterFade (BeginScene/EndScene) so WM_SIZE / D3D9 Reset
    // never fires mid-frame with D3DERR_INVALIDCALL.
    PostMessageW(wnd, WM_APP + 0xB0, forceForeground ? 1 : 0, 0);
}

void Borderless::ApplyUnlockFpsLive()
{
    if (Config::GetStartupMode() == 0)
        return;
    bm::ApplyNoFrameDelay();
}

int Borderless::GetMonitorCount()
{
    return bm::GetMonitorCount();
}

std::string Borderless::GetMonitorLabel(int index)
{
    return bm::GetMonitorLabel(index);
}

void Borderless::GetCurrentDesktopSize(int& outW, int& outH)
{
    bm::GetTargetMonitorSize(outW, outH);
}

bool Borderless::IsRestartRequired()
{
    const int startMode = Config::GetStartupMode();
    const int curMode   = Config::GetMode();
    if (!bm::IsShaderProxyActive())
        return curMode != startMode;
    return (startMode == 0 && curMode != 0) || (startMode != 0 && curMode == 0);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_DETACH)
    {
        ModuriD3D9Reset::Disable();
        bm::RemoveGetMessageHook();
        return TRUE;
    }

    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;

    bm::SetSelfModule(instance);
    DisableThreadLibraryCalls(instance);
    bm::PinSelf();

    HANDLE thread = CreateThread(nullptr, 0, InitializeThread, nullptr, 0, nullptr);
    if (thread)
        CloseHandle(thread);

    return TRUE;
}
