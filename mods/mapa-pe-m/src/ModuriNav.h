#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ModuriNav
{
    enum class ModuriTab
    {
        Hud = 0,
        Minimap,
        Speedo,
        Map,
        Overwatch,
        Dialogs,
        Grass,
        Fixes,
        Neon,
        Borderless,
        DamageInformer,
        FixesAntiAfk,
        ModManager,
        LowFps,
        Count
    };

    struct TabDef
    {
        ModuriTab id;
        const char* labelEn;
        const char* labelRo;
        float width;
    };

    static const TabDef kTabs[] = {
        { ModuriTab::Hud,            "HUD",             "HUD",             75.0f },
        { ModuriTab::Minimap,        "MINIMAP",         "MINIHARTA",       85.0f },
        { ModuriTab::Speedo,         "SPEEDOMETER",     "VITEZOMETRU",    115.0f },
        { ModuriTab::Map,            "MAP (M)",         "HARTA (M)",       90.0f },
        { ModuriTab::Overwatch,      "OVERWATCH",       "OVERWATCH",      105.0f },
        { ModuriTab::Dialogs,        "DIALOGS",         "DIALOGURI",       95.0f },
        { ModuriTab::Grass,          "3D GRASS",        "IARBA 3D",        95.0f },
        { ModuriTab::Fixes,          "POLICE LIGHTS",   "POLICE LIGHTS",  120.0f },
        { ModuriTab::Neon,           "NEON LIGHTS",     "NEON LIGHTS",    110.0f },
        { ModuriTab::Borderless,     "BORDERLESS",      "BORDERLESS",     105.0f },
        { ModuriTab::DamageInformer, "DMG INFORMER",    "DMG INFORMER",   115.0f },
        { ModuriTab::FixesAntiAfk,   "FIXES & AFK",     "FIXES & AFK",    115.0f },
        { ModuriTab::ModManager,     "MOD COMMANDS",    "MOD COMMANDS",   115.0f },
        { ModuriTab::LowFps,         "LOW FPS?",        "LOW FPS?",        95.0f },
    };

    // -------------------------------------------------------------------------
    // Runtime Self-Registration ABI (Moduri_GetModInfo)
    // Any future .asi mod exporting `Moduri_GetModInfo` automatically appears
    // in every updated mod's /mods rail without editing or rebuilding old mods.
    // -------------------------------------------------------------------------
    struct ModuriDynamicModInfo
    {
        int         abiVersion;  // must be 1
        const char* id;          // unique ASCII slug e.g. "hdpets"
        const char* label;       // left-rail label e.g. "Pets"
        const char* shortLabel;  // "More settings" spoiler text e.g. "Pets"
        bool        isSecondary; // true -> placed inside "More settings" drawer
        void (__cdecl* openFn)(float x, float y);
        void (__cdecl* closeFn)();
        bool (__cdecl* isOpenFn)();
        void (__cdecl* drawIconFn)(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col); // optional
    };

    struct DynamicModEntry
    {
        HMODULE                      hMod;
        const ModuriDynamicModInfo*  info;
    };

    inline HMODULE GetSelfModule()
    {
        static HMODULE s_self = NULL;
        if (!s_self)
        {
            GetModuleHandleExA(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCSTR>(&GetSelfModule),
                &s_self);
        }
        return s_self;
    }

    inline HMODULE GetModModule(ModuriTab tab)
    {
        if (tab == ModuriTab::Overwatch)
        {
            const char* owNames[] = {
                "overwatch.asi", "overwatch",
                "wh.asi", "wh",
                "overwatcher.asi", "overwatcher",
                "ultrawh.asi", "ultrawh"
            };
            for (const char* name : owNames)
            {
                HMODULE h = GetModuleHandleA(name);
                if (h) return h;
            }
            return NULL;
        }

        if (tab == ModuriTab::Fixes)
        {
            const char* fixesNames[] = {
                "PoliceLights.asi", "PoliceLights"
            };
            for (const char* name : fixesNames)
            {
                HMODULE h = GetModuleHandleA(name);
                if (h) return h;
            }
            return NULL;
        }

        const char* namesWithExt[] = {
            "CardHUD.asi",
            "DefinitiveMinimap.asi",
            "Speedometer.asi",
            "MapaPeM.asi",
            "overwatch.asi",
            "Dialogs.asi",
            "EnhancedGrass.asi",
            "SampFixes.asi",
            "Neon.asi",
            "Borderless.asi",
            "DamageInformer.asi",
            "ModManager.asi",
            "ModManager.asi",
            "ModManager.asi"
        };
        const char* namesNoExt[] = {
            "CardHUD",
            "DefinitiveMinimap",
            "Speedometer",
            "MapaPeM",
            "overwatch",
            "Dialogs",
            "EnhancedGrass",
            "SampFixes",
            "Neon",
            "Borderless",
            "DamageInformer",
            "ModManager",
            "ModManager",
            "ModManager"
        };
        int idx = static_cast<int>(tab);
        if (idx < 0 || idx >= static_cast<int>(ModuriTab::Count))
            return NULL;
        HMODULE h = GetModuleHandleA(namesWithExt[idx]);
        if (!h)
            h = GetModuleHandleA(namesNoExt[idx]);
        return h;
    }

    inline bool IsLowFpsWarning()
    {
        HMODULE h = GetModModule(ModuriTab::ModManager);
        if (!h) return false;
        typedef bool(*tIsLowFps)();
        tIsLowFps pFn = reinterpret_cast<tIsLowFps>(GetProcAddress(h, "Moduri_IsLowFps"));
        return pFn ? pFn() : false;
    }

    inline bool IsKnownBuiltinModule(HMODULE hMod)
    {
        if (!hMod) return true;
        for (int i = 0; i < static_cast<int>(ModuriTab::Count); ++i)
        {
            if (GetModModule(static_cast<ModuriTab>(i)) == hMod)
                return true;
        }
        return false;
    }

    inline int GetDynamicMods(DynamicModEntry* outArr, int maxCount)
    {
        static constexpr int kMaxDyn = 16;
        static DynamicModEntry s_cache[kMaxDyn] = {};
        static int   s_cacheCount = 0;
        static DWORD s_lastScanTick = 0;

        const DWORD now = GetTickCount();
        if (s_lastScanTick == 0 || (now - s_lastScanTick) > 2500)
        {
            s_lastScanTick = now;
            s_cacheCount = 0;

            HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
            if (hSnap != INVALID_HANDLE_VALUE)
            {
                MODULEENTRY32 me{};
                me.dwSize = sizeof(me);
                if (Module32First(hSnap, &me))
                {
                    do
                    {
                        HMODULE hMod = me.hModule;
                        if (!hMod || IsKnownBuiltinModule(hMod))
                            continue;

                        using GetModInfoFn = const ModuriDynamicModInfo* (__cdecl*)();
                        auto pGetInfo = reinterpret_cast<GetModInfoFn>(GetProcAddress(hMod, "Moduri_GetModInfo"));
                        if (!pGetInfo)
                            continue;

                        const ModuriDynamicModInfo* info = nullptr;
                        __try { info = pGetInfo(); } __except (EXCEPTION_EXECUTE_HANDLER) { info = nullptr; }

                        if (!info || info->abiVersion != 1 || !info->label || !info->label[0] || !info->openFn)
                            continue;

                        if (s_cacheCount < kMaxDyn)
                            s_cache[s_cacheCount++] = { hMod, info };
                    } while (Module32Next(hSnap, &me));
                }
                CloseHandle(hSnap);
            }
        }

        const int n = (std::min)(s_cacheCount, maxCount);
        for (int i = 0; i < n; ++i)
            outArr[i] = s_cache[i];
        return n;
    }

    inline bool SwitchToDynamic(const DynamicModEntry* dyn, void (*closeCurrent)(), float curX, float curY)
    {
        if (!dyn || !dyn->info || !dyn->info->openFn)
            return false;

        static DWORD s_lastDynSwitchTick = 0;
        const DWORD now = GetTickCount();
        if (now - s_lastDynSwitchTick < 350)
            return false;
        s_lastDynSwitchTick = now;

        if (closeCurrent)
            closeCurrent();

        __try { dyn->info->openFn(curX, curY); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        return true;
    }

    inline bool IsTabAvailable(ModuriTab tab, ModuriTab currentMod)
    {
        if (tab == ModuriTab::LowFps)
        {
            if (currentMod == ModuriTab::LowFps)
                return true;
            return IsLowFpsWarning();
        }
        if (tab == currentMod)
            return true;
        return GetModModule(tab) != NULL;
    }

    inline bool SwitchTo(ModuriTab target, ModuriTab currentMod, void (*closeCurrent)(), float curX, float curY)
    {
        if (target == currentMod)
            return false;

        static DWORD s_lastSwitchTick = 0;
        const DWORD now = GetTickCount();
        if (now - s_lastSwitchTick < 350)
            return false;

        HMODULE hTarget = GetModModule(target);
        if (!hTarget)
            return false;

        typedef void(*tOpenProc)(float, float);
        const char* openProcs[] = {
            "Moduri_OpenHudSettings",
            "Moduri_OpenMinimapSettings",
            "Moduri_OpenSpeedoSettings",
            "Moduri_OpenMapSettings",
            "Moduri_OpenOverwatchSettings",
            "Moduri_OpenDialogsSettings",
            "Moduri_OpenGrassSettings",
            "Moduri_OpenFixesSettings",
            "Moduri_OpenNeonSettings",
            "Moduri_OpenBorderlessSettings",
            "Moduri_OpenDamageInformerSettings",
            "Moduri_OpenFixesAntiAfkSettings",
            "Moduri_OpenModManagerSettings",
            "Moduri_OpenLowFpsSettings"
        };

        tOpenProc pOpen = reinterpret_cast<tOpenProc>(
            GetProcAddress(hTarget, openProcs[static_cast<int>(target)]));
        if (!pOpen && target == ModuriTab::Fixes)
        {
            pOpen = reinterpret_cast<tOpenProc>(
                GetProcAddress(hTarget, "Moduri_OpenPoliceLightsSettings"));
        }
        if (!pOpen)
            return false;

        s_lastSwitchTick = now;

        if (closeCurrent)
            closeCurrent();

        pOpen(curX, curY);
        return true;
    }

    inline bool IsAnyMenuOpen(ModuriTab excludeMod = ModuriTab::Count)
    {
        const char* checkProcs[] = {
            "Moduri_IsHudSettingsOpen",
            "Moduri_IsMinimapSettingsOpen",
            "Moduri_IsSpeedoSettingsOpen",
            "Moduri_IsMapSettingsOpen",
            "Moduri_IsOverwatchSettingsOpen",
            "Moduri_IsDialogsSettingsOpen",
            "Moduri_IsGrassSettingsOpen",
            "Moduri_IsFixesSettingsOpen",
            "Moduri_IsNeonSettingsOpen",
            "Moduri_IsBorderlessSettingsOpen",
            "Moduri_IsDamageInformerSettingsOpen",
            "Moduri_IsModManagerSettingsOpen",
            "Moduri_IsModManagerSettingsOpen",
            "Moduri_IsModManagerSettingsOpen"
        };
        for (int i = 0; i < static_cast<int>(ModuriTab::Count); ++i)
        {
            if (static_cast<ModuriTab>(i) == excludeMod || static_cast<ModuriTab>(i) == ModuriTab::LowFps || static_cast<ModuriTab>(i) == ModuriTab::FixesAntiAfk)
                continue;
            HMODULE h = GetModModule(static_cast<ModuriTab>(i));
            if (h)
            {
                typedef bool(*tIsOpen)();
                tIsOpen pCheck = reinterpret_cast<tIsOpen>(GetProcAddress(h, checkProcs[i]));
                if (!pCheck && static_cast<ModuriTab>(i) == ModuriTab::Fixes)
                {
                    pCheck = reinterpret_cast<tIsOpen>(GetProcAddress(h, "Moduri_IsPoliceLightsSettingsOpen"));
                }
                if (pCheck && pCheck())
                    return true;
            }
        }
        DynamicModEntry dynMods[16];
        const int dynCount = GetDynamicMods(dynMods, 16);
        const HMODULE hSelf = GetSelfModule();
        for (int i = 0; i < dynCount; ++i)
        {
            if (dynMods[i].hMod == hSelf)
                continue;
            if (dynMods[i].info && dynMods[i].info->isOpenFn)
            {
                bool open = false;
                __try { open = dynMods[i].info->isOpenFn(); } __except (EXCEPTION_EXECUTE_HANDLER) { open = false; }
                if (open) return true;
            }
        }
        return false;
    }

    inline void CloseAnyOpenMenu(ModuriTab excludeMod = ModuriTab::Count)
    {
        const char* closeProcs[] = {
            "Moduri_CloseHudSettings",
            "Moduri_CloseMinimapSettings",
            "Moduri_CloseSpeedoSettings",
            "Moduri_CloseMapSettings",
            "Moduri_CloseOverwatchSettings",
            "Moduri_CloseDialogsSettings",
            "Moduri_CloseGrassSettings",
            "Moduri_CloseFixesSettings",
            "Moduri_CloseNeonSettings",
            "Moduri_CloseBorderlessSettings",
            "Moduri_CloseDamageInformerSettings",
            "Moduri_CloseModManagerSettings",
            "Moduri_CloseModManagerSettings",
            "Moduri_CloseModManagerSettings"
        };
        for (int i = 0; i < static_cast<int>(ModuriTab::Count); ++i)
        {
            if (static_cast<ModuriTab>(i) == excludeMod || static_cast<ModuriTab>(i) == ModuriTab::LowFps || static_cast<ModuriTab>(i) == ModuriTab::FixesAntiAfk)
                continue;
            HMODULE h = GetModModule(static_cast<ModuriTab>(i));
            if (h)
            {
                typedef void(*tClose)();
                tClose pClose = reinterpret_cast<tClose>(GetProcAddress(h, closeProcs[i]));
                if (!pClose && static_cast<ModuriTab>(i) == ModuriTab::Fixes)
                {
                    pClose = reinterpret_cast<tClose>(GetProcAddress(h, "Moduri_ClosePoliceLightsSettings"));
                }
                if (pClose)
                    pClose();
            }
        }
        DynamicModEntry dynMods[16];
        const int dynCount = GetDynamicMods(dynMods, 16);
        const HMODULE hSelf = GetSelfModule();
        for (int i = 0; i < dynCount; ++i)
        {
            if (dynMods[i].hMod == hSelf)
                continue;
            if (dynMods[i].info && dynMods[i].info->closeFn)
            {
                __try { dynMods[i].info->closeFn(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
            }
        }
    }

    inline void OpenDefaultMenu(float x = -1.0f, float y = -1.0f)
    {
        const char* openProcs[] = {
            "Moduri_OpenHudSettings",
            "Moduri_OpenMinimapSettings",
            "Moduri_OpenSpeedoSettings",
            "Moduri_OpenMapSettings",
            "Moduri_OpenOverwatchSettings",
            "Moduri_OpenDialogsSettings",
            "Moduri_OpenGrassSettings",
            "Moduri_OpenFixesSettings",
            "Moduri_OpenNeonSettings",
            "Moduri_OpenBorderlessSettings",
            "Moduri_OpenDamageInformerSettings",
            "Moduri_OpenFixesAntiAfkSettings",
            "Moduri_OpenModManagerSettings",
            "Moduri_OpenLowFpsSettings"
        };
        for (int i = 0; i < static_cast<int>(ModuriTab::Count); ++i)
        {
            if (static_cast<ModuriTab>(i) == ModuriTab::LowFps || static_cast<ModuriTab>(i) == ModuriTab::FixesAntiAfk)
                continue;
            HMODULE h = GetModModule(static_cast<ModuriTab>(i));
            if (h)
            {
                typedef void(*tOpen)(float, float);
                tOpen pOpen = reinterpret_cast<tOpen>(GetProcAddress(h, openProcs[i]));
                if (!pOpen && static_cast<ModuriTab>(i) == ModuriTab::Fixes)
                {
                    pOpen = reinterpret_cast<tOpen>(GetProcAddress(h, "Moduri_OpenPoliceLightsSettings"));
                }
                if (pOpen)
                {
                    pOpen(x, y);
                    return;
                }
            }
        }
        DynamicModEntry dynMods[16];
        const int dynCount = GetDynamicMods(dynMods, 16);
        for (int i = 0; i < dynCount; ++i)
        {
            if (dynMods[i].info && dynMods[i].info->openFn)
            {
                __try { dynMods[i].info->openFn(x, y); } __except (EXCEPTION_EXECUTE_HANDLER) {}
                return;
            }
        }
    }

    // -------------------------------------------------------------------------
    // Cross-mod shared window width & collapsible left rail state (process PEB)
    // -------------------------------------------------------------------------
    inline bool IsRailCollapsed()
    {
        char buf[8] = {};
        DWORD n = GetEnvironmentVariableA("MODURI_RAIL_COLLAPSED", buf, sizeof(buf));
        return (n > 0 && buf[0] == '1');
    }

    inline void SetRailCollapsed(bool collapsed)
    {
        SetEnvironmentVariableA("MODURI_RAIL_COLLAPSED", collapsed ? "1" : "0");
    }

    inline float GetColWidthFactor()
    {
        char buf[16] = {};
        DWORD n = GetEnvironmentVariableA("MODURI_COL_FACTOR", buf, sizeof(buf));
        if (n > 0)
        {
            int milli = std::atoi(buf);
            if (milli >= 760 && milli <= 1120)
                return static_cast<float>(milli) / 1000.0f;
        }
        return 1.0f;
    }

    inline void SetColWidthFactor(float factor)
    {
        int milli = static_cast<int>(std::clamp(factor, 0.76f, 1.12f) * 1000.0f + 0.5f);
        char buf[16];
        sprintf_s(buf, "%d", milli);
        SetEnvironmentVariableA("MODURI_COL_FACTOR", buf);
    }

    namespace detail
    {
        inline int& LastHoverEdge()
        {
            static int s_edge = 0;
            return s_edge;
        }

        inline int& WheelAccum()
        {
            static int s_accum = 0;
            return s_accum;
        }

        inline WNDPROC& OrigWheelWndProc()
        {
            static WNDPROC s_orig = nullptr;
            return s_orig;
        }

        inline HWND& HookedWheelHwnd()
        {
            static HWND s_hwnd = nullptr;
            return s_hwnd;
        }

        inline LRESULT CALLBACK RailWheelWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
        {
            if (msg == WM_MOUSEWHEEL)
            {
                WheelAccum() += static_cast<int>(GET_WHEEL_DELTA_WPARAM(wParam));
            }
            if (OrigWheelWndProc())
                return CallWindowProcA(OrigWheelWndProc(), hWnd, msg, wParam, lParam);
            return DefWindowProcA(hWnd, msg, wParam, lParam);
        }

        inline int ConsumeWheelSteps()
        {
            HWND hWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
            if (!hWnd) hWnd = GetActiveWindow();
            if (hWnd && IsWindow(hWnd) && HookedWheelHwnd() != hWnd)
            {
                WNDPROC cur = reinterpret_cast<WNDPROC>(GetWindowLongPtrA(hWnd, GWLP_WNDPROC));
                if (cur && cur != RailWheelWndProc)
                {
                    OrigWheelWndProc() = reinterpret_cast<WNDPROC>(
                        SetWindowLongPtrA(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(RailWheelWndProc)));
                    HookedWheelHwnd() = hWnd;
                }
            }
            int& acc = WheelAccum();
            int steps = acc / WHEEL_DELTA;
            acc -= steps * WHEEL_DELTA;
            return steps;
        }

        inline void ResetWheelAccum()
        {
            WheelAccum() = 0;
        }

        inline void Shutdown()
        {
            HWND hWnd = HookedWheelHwnd();
            if (hWnd && IsWindow(hWnd) && OrigWheelWndProc())
            {
                SetWindowLongPtrA(hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(OrigWheelWndProc()));
            }
            HookedWheelHwnd() = nullptr;
            OrigWheelWndProc() = nullptr;
            WheelAccum() = 0;
        }
    }

    inline void UpdateWindowResize(
        float mouseX, float mouseY, bool lmbClicked, bool lmbDown, bool lmbReleased, bool popupOpen,
        float padX, float splitGap, float colGap, float baseColW, float titleH, float scale,
        float& ioWinPosX, float winPosY, float& ioWinW, float winH,
        bool& ioRailCollapsed, float& ioColFactor,
        int& ioResizingEdge, float& ioResizeStartMouseX, float& ioResizeStartWinX, float& ioResizeStartWinW,
        bool& outResizeHover)
    {
        const bool leftHit = !popupOpen &&
            (mouseX >= ioWinPosX - 6.0f * scale && mouseX <= ioWinPosX + 6.0f * scale &&
             mouseY >= winPosY + titleH && mouseY <= winPosY + winH + 4.0f * scale);
        const bool rightHit = !popupOpen &&
            (mouseX >= ioWinPosX + ioWinW - 7.0f * scale && mouseX <= ioWinPosX + ioWinW + 6.0f * scale &&
             mouseY >= winPosY + titleH && mouseY <= winPosY + winH + 4.0f * scale);
        const bool cornerHit = !popupOpen &&
            (mouseX >= ioWinPosX + ioWinW - 18.0f * scale && mouseX <= ioWinPosX + ioWinW + 6.0f * scale &&
             mouseY >= winPosY + winH - 18.0f * scale && mouseY <= winPosY + winH + 6.0f * scale);

        const int hovEdge = (rightHit || cornerHit) ? 2 : (leftHit ? 1 : 0);
        outResizeHover = (hovEdge != 0);
        if (hovEdge != 0)
            detail::LastHoverEdge() = hovEdge;

        if (lmbClicked && hovEdge != 0 && !popupOpen)
        {
            ioResizingEdge = hovEdge;
            ioResizeStartMouseX = mouseX;
            ioResizeStartWinX = ioWinPosX;
            ioResizeStartWinW = ioWinW;
        }

        if (lmbReleased || !lmbDown)
        {
            ioResizingEdge = 0;
        }

        if (ioResizingEdge != 0 && lmbDown)
        {
            const float targetWinW = (ioResizingEdge == 2)
                ? (ioResizeStartWinW + (mouseX - ioResizeStartMouseX))
                : (ioResizeStartWinW + (ioResizeStartMouseX - mouseX));

            const float collapseThreshold = padX + 192.0f * scale + splitGap * 2.0f + colGap + padX + 2.0f * baseColW * scale * 0.82f;
            const float expandThreshold = collapseThreshold + 44.0f * scale;

            if (!ioRailCollapsed && targetWinW < collapseThreshold)
            {
                ioRailCollapsed = true;
                SetRailCollapsed(true);
            }
            else if (ioRailCollapsed && targetWinW > expandThreshold)
            {
                ioRailCollapsed = false;
                SetRailCollapsed(false);
            }

            const float railW = (ioRailCollapsed ? 44.0f : 192.0f) * scale;
            const float fixedW = padX + railW + splitGap * 2.0f + colGap + padX;
            ioColFactor = std::clamp((targetWinW - fixedW) / (2.0f * baseColW * scale), 0.76f, 1.12f);
            SetColWidthFactor(ioColFactor);

            ioWinW = fixedW + 2.0f * baseColW * scale * ioColFactor;
            if (ioResizingEdge == 1)
            {
                ioWinPosX = (ioResizeStartWinX + ioResizeStartWinW) - ioWinW;
            }
        }
    }

    namespace detail
    {
        struct NavVertex2D
        {
            float x, y, z, rhw;
            DWORD color;
        };
        constexpr DWORD FVF_NAV2D = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE);

        inline void BeginFlat(IDirect3DDevice9* pDevice)
        {
            pDevice->SetTexture(0, nullptr);
            pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
            pDevice->SetFVF(FVF_NAV2D);
        }

        inline void FillRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD col)
        {
            NavVertex2D v[4] = {
                { x,     y,     0.0f, 1.0f, col },
                { x + w, y,     0.0f, 1.0f, col },
                { x,     y + h, 0.0f, 1.0f, col },
                { x + w, y + h, 0.0f, 1.0f, col }
            };
            BeginFlat(pDevice);
            pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(NavVertex2D));
        }

        inline void StrokeRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float t, DWORD col)
        {
            FillRect(pDevice, x, y, w, t, col);
            FillRect(pDevice, x, y + h - t, w, t, col);
            FillRect(pDevice, x, y, t, h, col);
            FillRect(pDevice, x + w - t, y, t, h, col);
        }

        inline void DrawThickLine(IDirect3DDevice9* pDevice, float x1, float y1, float x2, float y2, float thickness, DWORD col)
        {
            const float dx = x2 - x1;
            const float dy = y2 - y1;
            const float len = sqrtf(dx * dx + dy * dy);
            if (len < 0.001f) return;
            const float nx = -dy / len * (thickness * 0.5f);
            const float ny =  dx / len * (thickness * 0.5f);

            NavVertex2D v[4] = {
                { x1 + nx, y1 + ny, 0.0f, 1.0f, col },
                { x1 - nx, y1 - ny, 0.0f, 1.0f, col },
                { x2 + nx, y2 + ny, 0.0f, 1.0f, col },
                { x2 - nx, y2 - ny, 0.0f, 1.0f, col }
            };
            BeginFlat(pDevice);
            pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(NavVertex2D));
        }

        inline void DrawChevronLeft(IDirect3DDevice9* pDevice, float cx, float cy, float s, DWORD col)
        {
            const float t = (std::max)(1.3f, s * 0.42f);
            // Left chevron
            DrawThickLine(pDevice, cx - 0.8f * s, cy - s, cx - 2.0f * s, cy, t, col);
            DrawThickLine(pDevice, cx - 2.0f * s, cy,     cx - 0.8f * s, cy + s, t, col);
            // Right chevron
            DrawThickLine(pDevice, cx + 1.5f * s, cy - s, cx + 0.3f * s, cy, t, col);
            DrawThickLine(pDevice, cx + 0.3f * s, cy,     cx + 1.5f * s, cy + s, t, col);
        }

        inline void DrawChevronRight(IDirect3DDevice9* pDevice, float cx, float cy, float s, DWORD col)
        {
            const float t = (std::max)(1.3f, s * 0.42f);
            // Left chevron
            DrawThickLine(pDevice, cx - 1.5f * s, cy - s, cx - 0.3f * s, cy, t, col);
            DrawThickLine(pDevice, cx - 0.3f * s, cy,     cx - 1.5f * s, cy + s, t, col);
            // Right chevron
            DrawThickLine(pDevice, cx + 0.8f * s, cy - s, cx + 2.0f * s, cy, t, col);
            DrawThickLine(pDevice, cx + 2.0f * s, cy,     cx + 0.8f * s, cy + s, t, col);
        }
    }

    inline void DrawRailHeader(
        IDirect3DDevice9* pDevice, ID3DXFont* pSmallFont,
        float rx, float secLabelY, float railW, bool railCollapsed,
        float mouseX, float mouseY, bool uiClicked, float scale,
        bool& outToggled, bool& outBtnHovered)
    {
        outToggled = false;
        const float headerH = 18.0f * scale;
        outBtnHovered = (mouseX >= rx && mouseX <= rx + railW &&
                         mouseY >= secLabelY - 2.0f * scale && mouseY <= secLabelY + headerH + 2.0f * scale);

        const DWORD bgCol   = outBtnHovered ? 0xFF15151F : 0xFF050509;
        const DWORD borCol  = outBtnHovered ? 0xFF8B5CF6 : 0xFF23232F;
        const DWORD iconCol = outBtnHovered ? 0xFFE8E8F0 : 0xFF9A9AB0;

        if (!railCollapsed)
        {
            if (pSmallFont)
            {
                RECT rcMods = {
                    static_cast<LONG>(rx + 2.0f * scale),
                    static_cast<LONG>(secLabelY),
                    static_cast<LONG>(rx + railW - 28.0f * scale),
                    static_cast<LONG>(secLabelY + headerH)
                };
                pSmallFont->DrawTextA(nullptr, "MODS", -1, &rcMods, DT_LEFT | DT_VCENTER | DT_SINGLELINE, outBtnHovered ? 0xFFE8E8F0 : 0xFF9A9AB0);
            }

            const float bw = 26.0f * scale;
            const float bx = rx + railW - bw;
            detail::FillRect(pDevice, bx, secLabelY, bw, headerH, bgCol);
            detail::StrokeRect(pDevice, bx, secLabelY, bw, headerH, (std::max)(1.0f, 1.0f * scale), borCol);
            detail::DrawChevronLeft(pDevice, bx + bw * 0.5f, secLabelY + headerH * 0.5f, 3.2f * scale, iconCol);

            if (outBtnHovered && uiClicked)
            {
                SetRailCollapsed(true);
                outToggled = true;
            }
        }
        else
        {
            detail::FillRect(pDevice, rx, secLabelY, railW, headerH, bgCol);
            detail::StrokeRect(pDevice, rx, secLabelY, railW, headerH, (std::max)(1.0f, 1.0f * scale), borCol);
            detail::DrawChevronRight(pDevice, rx + railW * 0.5f, secLabelY + headerH * 0.5f, 3.2f * scale, iconCol);

            if (outBtnHovered && uiClicked)
            {
                SetRailCollapsed(false);
                outToggled = true;
            }
        }
    }

    inline void DrawResizeGripAndTooltip(
        IDirect3DDevice9* pDevice, ID3DXFont* pFont,
        float winX, float winY, float winW, float winH,
        bool resizeHover, int resizingEdge,
        const char* tooltipText, float tooltipX, float tooltipCy, float scale)
    {
        const DWORD gripCol = (resizeHover || resizingEdge != 0) ? 0xFF8B5CF6 : 0xFF52526B;
        const float thick = (std::max)(1.2f, 1.4f * scale);

        // Edge resize highlight
        const int activeEdge = (resizingEdge != 0) ? resizingEdge : (resizeHover ? detail::LastHoverEdge() : 0);
        if (activeEdge == 1)
        {
            detail::FillRect(pDevice, winX, winY + 2.0f * scale, 2.0f * scale, winH - 4.0f * scale, 0xFF8B5CF6);
        }
        else if (activeEdge == 2)
        {
            detail::FillRect(pDevice, winX + winW - 2.0f * scale, winY + 2.0f * scale, 2.0f * scale, winH - 4.0f * scale, 0xFF8B5CF6);
        }

        // Bottom-right diagonal resize grip (2 crisp parallel strokes)
        detail::DrawThickLine(
            pDevice,
            winX + winW - 4.0f * scale,  winY + winH - 12.0f * scale,
            winX + winW - 12.0f * scale, winY + winH - 4.0f * scale,
            thick, gripCol);
        detail::DrawThickLine(
            pDevice,
            winX + winW - 4.0f * scale,  winY + winH - 7.5f * scale,
            winX + winW - 7.5f * scale,  winY + winH - 4.0f * scale,
            thick, gripCol);

        // Floating tooltip pill for collapsed rail hover
        if (tooltipText && tooltipText[0] != '\0' && pFont)
        {
            RECT rcCalc = { 0, 0, 0, 0 };
            pFont->DrawTextA(nullptr, tooltipText, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
            const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
            const float tipW = textW + 20.0f * scale;
            const float tipH = 26.0f * scale;
            const float tipY = tooltipCy - tipH * 0.5f;

            detail::FillRect(pDevice, tooltipX, tipY, tipW, tipH, 0xF20E0E16);
            detail::StrokeRect(pDevice, tooltipX, tipY, tipW, tipH, (std::max)(1.0f, 1.0f * scale), 0xFF8B5CF6);

            RECT rcTip = {
                static_cast<LONG>(tooltipX),
                static_cast<LONG>(tipY),
                static_cast<LONG>(tooltipX + tipW),
                static_cast<LONG>(tipY + tipH)
            };
            pFont->DrawTextA(nullptr, tooltipText, -1, &rcTip, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFE8E8F0);
            detail::BeginFlat(pDevice);
        }
    }

    // -------------------------------------------------------------------------
    // Collapsible "More settings" drawer + scrollable left navigation rail
    // Keeps every mod's settings window compact (~6 rows) by default!
    // -------------------------------------------------------------------------
    inline bool IsSecondaryTab(ModuriTab tab)
    {
        return tab == ModuriTab::DamageInformer ||
               tab == ModuriTab::FixesAntiAfk ||
               tab == ModuriTab::Borderless ||
               tab == ModuriTab::Dialogs ||
               tab == ModuriTab::Grass ||
               tab == ModuriTab::Neon ||
               tab == ModuriTab::Fixes;
    }

    inline bool IsMoreExpanded()
    {
        char buf[8] = {};
        DWORD n = GetEnvironmentVariableA("MODURI_RAIL_MORE", buf, sizeof(buf));
        return (n > 0 && buf[0] == '1');
    }

    inline void SetMoreExpanded(bool expanded)
    {
        SetEnvironmentVariableA("MODURI_RAIL_MORE", expanded ? "1" : "0");
    }

    inline int GetRailScroll()
    {
        char buf[16] = {};
        DWORD n = GetEnvironmentVariableA("MODURI_RAIL_SCROLL", buf, sizeof(buf));
        if (n > 0) return (std::max)(0, std::atoi(buf));
        return 0;
    }

    inline void SetRailScroll(int offset)
    {
        char buf[16];
        sprintf_s(buf, "%d", (std::max)(0, offset));
        SetEnvironmentVariableA("MODURI_RAIL_SCROLL", buf);
    }

    struct RailItem
    {
        ModuriTab              tab;
        const char*            label;
        const char*            shortLabel;
        int                    icon;
        bool                   isMoreToggle;
        const DynamicModEntry* dyn = nullptr;
    };

    inline int GetCompactRailRows(ModuriTab currentMod, int minRows = 6)
    {
        static const ModuriTab kPrimary[] = {
            ModuriTab::Hud, ModuriTab::Minimap, ModuriTab::Speedo,
            ModuriTab::Map, ModuriTab::Overwatch, ModuriTab::ModManager, ModuriTab::LowFps
        };
        static const ModuriTab kSecondary[] = {
            ModuriTab::DamageInformer, ModuriTab::FixesAntiAfk, ModuriTab::Borderless, ModuriTab::Dialogs,
            ModuriTab::Grass, ModuriTab::Neon, ModuriTab::Fixes
        };
        int primCount = 0;
        for (ModuriTab t : kPrimary)
            if (IsTabAvailable(t, currentMod)) ++primCount;
        bool hasSec = false;
        for (ModuriTab t : kSecondary)
            if (IsTabAvailable(t, currentMod)) { hasSec = true; break; }

        DynamicModEntry dynMods[16];
        const int dynCount = GetDynamicMods(dynMods, 16);
        for (int i = 0; i < dynCount; ++i)
        {
            if (dynMods[i].info->isSecondary) hasSec = true;
            else ++primCount;
        }
        const int collapsedRows = primCount + (hasSec ? 1 : 0);
        return (std::max)(minRows, collapsedRows);
    }

    inline void DrawChevronDown(IDirect3DDevice9* pDevice, float cx, float cy, float s, DWORD col)
    {
        const float t = (std::max)(1.3f, s * 0.42f);
        detail::DrawThickLine(pDevice, cx - s, cy - s * 0.45f, cx, cy + s * 0.55f, t, col);
        detail::DrawThickLine(pDevice, cx, cy + s * 0.55f, cx + s, cy - s * 0.45f, t, col);
    }

    inline void DrawChevronUp(IDirect3DDevice9* pDevice, float cx, float cy, float s, DWORD col)
    {
        const float t = (std::max)(1.3f, s * 0.42f);
        detail::DrawThickLine(pDevice, cx - s, cy + s * 0.45f, cx, cy - s * 0.55f, t, col);
        detail::DrawThickLine(pDevice, cx, cy - s * 0.55f, cx + s, cy + s * 0.45f, t, col);
    }

    template <typename DrawIconFn>
    inline bool DrawLeftRail(
        IDirect3DDevice9* pDevice,
        ID3DXFont* pFont,
        ID3DXFont* pSmallFont,
        ModuriTab currentMod,
        float rx, float rowsTopY, float railW, float btnH, float gap,
        int maxVisibleRows,
        bool railCollapsed,
        float mouseX, float mouseY, bool uiDown, bool uiClicked,
        float scale,
        DrawIconFn drawIconFn,
        void (*closeCurrent)(),
        float winPosX, float winPosY,
        const char*& ioHoveredTip, float& ioHoveredTipCy)
    {
        static const RailItem kPrimaryDefs[] = {
            { ModuriTab::Hud,        "Card HUD",     "HUD",    0, false },
            { ModuriTab::Minimap,    "Minimap (3D)", "Map",    4, false },
            { ModuriTab::Speedo,     "Speedometer",  "Speedo", 1, false },
            { ModuriTab::Map,        "Map (M)",      "Map",    2, false },
            { ModuriTab::Overwatch,  "Overwatch",    "OW",     3, false },
            { ModuriTab::ModManager, "Mod Commands", "Mods",   8, false },
            { ModuriTab::LowFps,     "LOW FPS?",     "FPS",    1, false },
        };
        static const RailItem kSecondaryDefs[] = {
            { ModuriTab::DamageInformer, "Damage Informer", "DMG",        3, false },
            { ModuriTab::FixesAntiAfk,   "Fixes & Anti-AFK","Fixes",      8, false },
            { ModuriTab::Borderless,     "Borderless",      "Borderless",10, false },
            { ModuriTab::Dialogs,        "Dialogs",         "Dialogs",    5, false },
            { ModuriTab::Grass,          "3D Grass",        "Grass",      6, false },
            { ModuriTab::Neon,           "Neon Lights",     "Neon",       9, false },
            { ModuriTab::Fixes,          "Police Lights",   "Lights",     7, false },
        };

        RailItem items[32];
        int itemCount = 0;
        for (const auto& d : kPrimaryDefs)
        {
            if (IsTabAvailable(d.tab, currentMod) && itemCount < 28)
                items[itemCount++] = d;
        }

        RailItem secItems[20];
        int secCount = 0;
        for (const auto& d : kSecondaryDefs)
        {
            if (IsTabAvailable(d.tab, currentMod) && secCount < 18)
                secItems[secCount++] = d;
        }

        // Append dynamically discovered mods (Moduri_GetModInfo) without touching old .asi code
        DynamicModEntry dynMods[16];
        const int dynCount = GetDynamicMods(dynMods, 16);
        for (int i = 0; i < dynCount; ++i)
        {
            const ModuriDynamicModInfo* di = dynMods[i].info;
            const char* shortLbl = (di->shortLabel && di->shortLabel[0]) ? di->shortLabel : di->label;
            RailItem ri = { ModuriTab::Count, di->label, shortLbl, 8, false, &dynMods[i] };
            if (di->isSecondary)
            {
                if (secCount < 20) secItems[secCount++] = ri;
            }
            else
            {
                if (itemCount < 28) items[itemCount++] = ri;
            }
        }

        // Auto-expand if the currently open tab lives inside "More settings"
        bool selfIsSecDyn = false;
        int selfSecIdx = -1;
        if (currentMod == ModuriTab::Count)
        {
            const HMODULE hSelf = GetSelfModule();
            for (int i = 0; i < secCount; ++i)
            {
                if (secItems[i].dyn && secItems[i].dyn->hMod == hSelf)
                {
                    selfIsSecDyn = true;
                    selfSecIdx = i;
                    break;
                }
            }
        }
        static bool s_autoExpandedOnce = false;
        static ModuriTab s_lastActiveTab = ModuriTab::Count;
        if (currentMod != s_lastActiveTab || (selfIsSecDyn && !s_autoExpandedOnce))
        {
            s_lastActiveTab = currentMod;
            s_autoExpandedOnce = true;
            if (IsSecondaryTab(currentMod) || selfIsSecDyn)
            {
                SetMoreExpanded(true);
                const int targetIdx = itemCount + 1;
                int activeSecIdx = (selfSecIdx >= 0) ? selfSecIdx : 0;
                if (!selfIsSecDyn)
                {
                    for (int i = 0; i < secCount; ++i)
                        if (secItems[i].tab == currentMod) { activeSecIdx = i; break; }
                }
                const int activeFlat = targetIdx + activeSecIdx;
                if (activeFlat >= maxVisibleRows)
                    SetRailScroll(activeFlat - maxVisibleRows + 1);
            }
        }

        const bool moreExpanded = IsMoreExpanded();
        char spoilerBuf[96] = {};
        if (secCount > 0)
        {
            // Build concise spoiler subtitle (e.g. "DMG, Borderless, Grass...")
            int pos = 0;
            const int showN = (std::min)(secCount, 3);
            for (int i = 0; i < showN; ++i)
            {
                pos += snprintf(spoilerBuf + pos, sizeof(spoilerBuf) - pos, "%s%s", (i > 0) ? ", " : "", secItems[i].shortLabel);
            }
            if (secCount > showN && pos < static_cast<int>(sizeof(spoilerBuf)) - 4)
                snprintf(spoilerBuf + pos, sizeof(spoilerBuf) - pos, "...");

            items[itemCount++] = { ModuriTab::Count, "More settings", spoilerBuf, -1, true, nullptr };
            if (moreExpanded)
            {
                for (int i = 0; i < secCount && itemCount < 32; ++i)
                    items[itemCount++] = secItems[i];
            }
        }

        const int visRows = (std::max)(1, maxVisibleRows);
        const bool needScroll = (itemCount > visRows);
        const int maxScroll = needScroll ? (itemCount - visRows) : 0;
        int scrollOff = std::clamp(GetRailScroll(), 0, maxScroll);
        if (!needScroll && scrollOff != 0)
        {
            scrollOff = 0;
            SetRailScroll(0);
        }

        const float sbW = needScroll ? (6.0f * scale) : 0.0f;
        const float sbGap = needScroll ? (4.0f * scale) : 0.0f;
        const float rowW = railW - sbW - sbGap;
        const float listH = static_cast<float>(visRows) * btnH + static_cast<float>((std::max)(0, visRows - 1)) * gap;

        // Interactive scrollbar when expanded list exceeds visible rows
        static bool s_sbDragging = false;
        if (needScroll)
        {
            const float sbX = rx + rowW + sbGap;
            const float sbY = rowsTopY;
            const float thumbRatio = static_cast<float>(visRows) / static_cast<float>(itemCount);
            const float thumbH = (std::max)(24.0f * scale, listH * thumbRatio);
            const float trackRange = (std::max)(1.0f, listH - thumbH);
            const float thumbY = sbY + (static_cast<float>(scrollOff) / static_cast<float>(maxScroll)) * trackRange;

            const bool sbHov = (mouseX >= sbX - 4.0f * scale && mouseX <= sbX + sbW + 4.0f * scale &&
                                mouseY >= sbY && mouseY <= sbY + listH);
            if (sbHov && uiClicked) s_sbDragging = true;
            if (!uiDown) s_sbDragging = false;

            if (s_sbDragging && uiDown)
            {
                const float rel = std::clamp((mouseY - sbY - thumbH * 0.5f) / trackRange, 0.0f, 1.0f);
                scrollOff = static_cast<int>(roundf(rel * static_cast<float>(maxScroll)));
                SetRailScroll(scrollOff);
            }

            // Mouse wheel & keyboard up/down scrolling while hovering left rail
            const bool inRail = (mouseX >= rx && mouseX <= rx + railW && mouseY >= sbY && mouseY <= sbY + listH);
            const int wheelSteps = detail::ConsumeWheelSteps();
            if (inRail && wheelSteps != 0)
            {
                scrollOff = std::clamp(scrollOff - wheelSteps, 0, maxScroll);
                SetRailScroll(scrollOff);
            }
            if (inRail)
            {
                static DWORD s_lastKeyScroll = 0;
                const DWORD now = GetTickCount();
                if (now - s_lastKeyScroll > 110u)
                {
                    if (GetAsyncKeyState(VK_DOWN) & 0x8000) { scrollOff = (std::min)(maxScroll, scrollOff + 1); SetRailScroll(scrollOff); s_lastKeyScroll = now; }
                    else if (GetAsyncKeyState(VK_UP) & 0x8000) { scrollOff = (std::max)(0, scrollOff - 1); SetRailScroll(scrollOff); s_lastKeyScroll = now; }
                }
            }

            detail::FillRect(pDevice, sbX, sbY, sbW, listH, 0xFF0A0A12);
            detail::FillRect(pDevice, sbX, thumbY, sbW, thumbH, (sbHov || s_sbDragging) ? 0xFF8B5CF6 : 0xFF3B3B58);
        }
        else
        {
            s_sbDragging = false;
            detail::ResetWheelAccum();
        }

        // Render visible rail rows
        float ry = rowsTopY;
        const int endIdx = (std::min)(itemCount, scrollOff + visRows);
        for (int idx = scrollOff; idx < endIdx; ++idx)
        {
            const RailItem& m = items[idx];
            const bool isCurrent = (!m.isMoreToggle && (m.dyn ? (m.dyn->hMod == GetSelfModule()) : (m.tab == currentMod)));
            const bool isLowFpsBtn = (!m.isMoreToggle && !m.dyn && m.tab == ModuriTab::LowFps);
            const bool hov = !s_sbDragging && (mouseX >= rx && mouseX <= rx + rowW && mouseY >= ry && mouseY <= ry + btnH);

            DWORD bgCol = (hov && uiDown && !isCurrent) ? 0xFF1A1A26
                          : (isCurrent ? (hov ? 0xFF1A1A26 : 0xFF15151D)
                                       : (m.isMoreToggle ? (hov ? 0xFF161624 : 0xFF0E0E18)
                                                         : (hov ? 0xFF15151F : 0xFF050509)));
            DWORD borCol = hov ? 0xFF34364A
                               : (isCurrent ? 0xFF2E3044
                                            : (m.isMoreToggle && moreExpanded ? 0xFF4C3A78 : 0xFF23232F));

            detail::FillRect(pDevice, rx, ry, rowW, btnH, bgCol);
            detail::StrokeRect(pDevice, rx, ry, rowW, btnH, (std::max)(1.0f, 1.0f * scale), borCol);

            if (isCurrent)
                detail::FillRect(pDevice, rx + 4.0f * scale, ry + 8.0f * scale, 3.0f * scale, btnH - 16.0f * scale, 0xFF8B5CF6);

            if (m.isMoreToggle)
            {
                const DWORD colTitle = (hov || moreExpanded) ? 0xFFE8E8F0 : 0xFFC5CBDA;
                if (railCollapsed)
                {
                    if (moreExpanded)
                        DrawChevronUp(pDevice, rx + rowW * 0.5f, ry + btnH * 0.5f, 4.0f * scale, colTitle);
                    else
                        DrawChevronDown(pDevice, rx + rowW * 0.5f, ry + btnH * 0.5f, 4.0f * scale, colTitle);
                    if (hov)
                    {
                        ioHoveredTip = moreExpanded ? "Hide More Settings" : "More Settings";
                        ioHoveredTipCy = ry + btnH * 0.5f;
                    }
                }
                else
                {
                    if (moreExpanded)
                    {
                        if (pFont)
                        {
                            RECT rcLbl = { static_cast<LONG>(rx + 12.0f * scale), static_cast<LONG>(ry), static_cast<LONG>(rx + rowW - 24.0f * scale), static_cast<LONG>(ry + btnH) };
                            pFont->DrawTextA(nullptr, "More settings", -1, &rcLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE, colTitle);
                        }
                        DrawChevronUp(pDevice, rx + rowW - 14.0f * scale, ry + btnH * 0.5f, 3.5f * scale, 0xFF8B5CF6);
                    }
                    else
                    {
                        if (pFont)
                        {
                            RECT rcTop = { static_cast<LONG>(rx + 12.0f * scale), static_cast<LONG>(ry + 4.0f * scale), static_cast<LONG>(rx + rowW - 24.0f * scale), static_cast<LONG>(ry + btnH * 0.56f) };
                            pFont->DrawTextA(nullptr, "More settings", -1, &rcTop, DT_LEFT | DT_VCENTER | DT_SINGLELINE, colTitle);
                        }
                        if (pSmallFont && m.shortLabel && m.shortLabel[0])
                        {
                            // Truncate spoiler text manually so it never clips (no DT_END_ELLIPSIS in D3DX9!)
                            char fitBuf[96];
                            strncpy_s(fitBuf, m.shortLabel, _TRUNCATE);
                            const float maxSpW = rowW - 34.0f * scale;
                            RECT rcM = {};
                            pSmallFont->DrawTextA(nullptr, fitBuf, -1, &rcM, DT_CALCRECT | DT_SINGLELINE, 0);
                            if (static_cast<float>(rcM.right - rcM.left) > maxSpW)
                            {
                                size_t len = strlen(fitBuf);
                                while (len > 3)
                                {
                                    fitBuf[--len] = '\0';
                                    char tmp[100];
                                    snprintf(tmp, sizeof(tmp), "%s...", fitBuf);
                                    rcM = {};
                                    pSmallFont->DrawTextA(nullptr, tmp, -1, &rcM, DT_CALCRECT | DT_SINGLELINE, 0);
                                    if (static_cast<float>(rcM.right - rcM.left) <= maxSpW)
                                    {
                                        strncpy_s(fitBuf, tmp, _TRUNCATE);
                                        break;
                                    }
                                }
                            }
                            RECT rcSub = { static_cast<LONG>(rx + 12.0f * scale), static_cast<LONG>(ry + btnH * 0.52f), static_cast<LONG>(rx + rowW - 24.0f * scale), static_cast<LONG>(ry + btnH - 2.0f * scale) };
                            pSmallFont->DrawTextA(nullptr, fitBuf, -1, &rcSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE, 0xFF7E7E98);
                        }
                        DrawChevronDown(pDevice, rx + rowW - 14.0f * scale, ry + btnH * 0.5f, 3.5f * scale, hov ? 0xFFE8E8F0 : 0xFF9A9AB0);
                    }
                }

                if (hov && uiClicked)
                {
                    const bool nextExp = !moreExpanded;
                    SetMoreExpanded(nextExp);
                    if (nextExp)
                    {
                        // Auto-scroll slightly so the newly revealed items are immediately visible
                        const int totalAfter = itemCount + secCount;
                        const int newMaxScroll = (std::max)(0, totalAfter - visRows);
                        SetRailScroll((std::min)(newMaxScroll, (std::max)(1, secCount - 1)));
                    }
                    else
                    {
                        SetRailScroll(0);
                    }
                }
            }
            else
            {
                const DWORD iconCol = isLowFpsBtn ? 0xFFEF4444 : (isCurrent ? 0xFF8B5CF6 : (hov ? 0xFFE8E8F0 : 0xFF9A9AB0));
                auto renderItemIcon = [&](float icx, float icy) {
                    if (m.dyn && m.dyn->info && m.dyn->info->drawIconFn)
                        m.dyn->info->drawIconFn(pDevice, icx, icy, iconCol);
                    else
                        drawIconFn(pDevice, m.icon, icx, icy, iconCol);
                };
                if (railCollapsed)
                {
                    renderItemIcon(rx + rowW * 0.5f + (isCurrent ? 1.0f * scale : 0.0f), ry + btnH * 0.5f);
                    if (hov)
                    {
                        ioHoveredTip = m.label;
                        ioHoveredTipCy = ry + btnH * 0.5f;
                    }
                }
                else
                {
                    const bool isSecRow = m.dyn ? m.dyn->info->isSecondary : IsSecondaryTab(m.tab);
                    const float indent = isSecRow ? (6.0f * scale) : 0.0f;
                    renderItemIcon(rx + 22.0f * scale + indent, ry + btnH * 0.5f);
                    if (pFont)
                    {
                        RECT rcRail = {
                            static_cast<LONG>(rx + 40.0f * scale + indent),
                            static_cast<LONG>(ry),
                            static_cast<LONG>(rx + rowW - 6.0f * scale),
                            static_cast<LONG>(ry + btnH)
                        };
                        const DWORD txtCol = isLowFpsBtn ? (hov ? 0xFFFF8282 : 0xFFEF4444) : ((isCurrent || hov) ? 0xFFE8E8F0 : 0xFF9A9AB0);
                        pFont->DrawTextA(nullptr, m.label, -1, &rcRail, DT_LEFT | DT_VCENTER | DT_SINGLELINE, txtCol);
                    }
                }

                if (!isCurrent && hov && uiClicked)
                {
                    const bool switched = m.dyn
                        ? SwitchToDynamic(m.dyn, closeCurrent, winPosX, winPosY)
                        : SwitchTo(m.tab, currentMod, closeCurrent, winPosX, winPosY);
                    if (switched)
                        return true;
                }
            }

            ry += btnH + gap;
        }

        // Subtle scroll hint at very bottom of rail if more items exist below
        if (needScroll && scrollOff < maxScroll && !railCollapsed)
        {
            const float hintY = rowsTopY + listH + 2.0f * scale;
            DrawChevronDown(pDevice, rx + rowW * 0.5f, hintY + 3.0f * scale, 3.0f * scale, 0xFF8B5CF6);
        }
        return false;
    }
}
