#pragma once
#include <windows.h>
#include <unordered_map>
#include <string>
#include <vector>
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
        Graphics,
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
        { ModuriTab::Graphics,       "GRAPHICS",        "GRAFICA",        105.0f },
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
        const int idx = static_cast<int>(tab);
        if (idx < 0 || idx >= static_cast<int>(ModuriTab::Count))
            return NULL;

        static HMODULE s_cache[static_cast<int>(ModuriTab::Count)] = {};
        static DWORD   s_lastMissTick[static_cast<int>(ModuriTab::Count)] = {};
        static uint8_t s_missCount[static_cast<int>(ModuriTab::Count)] = {};

        if (s_cache[idx])
            return s_cache[idx];

        const DWORD now = GetTickCount();
        // After 2 failed lookups spaced 5s apart, stop hitting GetModuleHandleA every frame
        if (s_missCount[idx] >= 2 || (s_lastMissTick[idx] != 0 && (now - s_lastMissTick[idx]) < 5000u))
            return NULL;

        HMODULE h = NULL;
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
                h = GetModuleHandleA(name);
                if (h) break;
            }
        }
        else if (tab == ModuriTab::Fixes)
        {
            const char* fixesNames[] = {
                "PoliceLights.asi", "PoliceLights"
            };
            for (const char* name : fixesNames)
            {
                h = GetModuleHandleA(name);
                if (h) break;
            }
        }
        else
        {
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
                "ModManager",
                "ModManager"
            };
            h = GetModuleHandleA(namesWithExt[idx]);
            if (!h)
                h = GetModuleHandleA(namesNoExt[idx]);
        }

        if (h)
            s_cache[idx] = h;
        else
        {
            s_lastMissTick[idx] = now ? now : 1u;
            if (s_missCount[idx] < 255)
                s_missCount[idx]++;
        }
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
        static int     s_cacheCount = 0;
        static DWORD   s_lastScanTick = 0;
        static uint8_t s_scanPasses = 0;

        const DWORD now = GetTickCount();
        // Scan once at first query, and once more 5s later for any late-initialized .asi plugins.
        // Avoid calling CreateToolhelp32Snapshot every 2.5s forever on the main render thread.
        const bool needScan = (s_scanPasses == 0) ||
                              (s_scanPasses == 1 && (now - s_lastScanTick) >= 5000u);
        if (needScan)
        {
            s_lastScanTick = now ? now : 1u;
            s_scanPasses++;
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

    // Any plugin can own the SA-MP /mods registration. Keep the explicit
    // Commands link separate, and support installations with an older manager.
    inline FARPROC ResumeEntry(HMODULE manager) {
        auto resume=GetProcAddress(manager,"Moduri_ResumeSettings");
        return resume ? resume : GetProcAddress(manager,"Moduri_OpenModManagerSettings");
    }

    inline bool SwitchToDynamic(const DynamicModEntry* dyn, void (*closeCurrent)(), float curX, float curY)
    {
        if (!dyn || !dyn->info || !dyn->info->openFn)
            return false;

        static DWORD s_lastDynSwitchTick = 0;
        const DWORD now = GetTickCount();
        if (closeCurrent && now - s_lastDynSwitchTick < 60)
            return false;
        s_lastDynSwitchTick = now;

        HWND w = *reinterpret_cast<HWND*>(0x00C97C1C);
        if (w) SetPropW(w, L"Moduri.Menu.Switching.1", reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(1)));
        if (closeCurrent)
            closeCurrent();

        bool ok = true;
        __try { dyn->info->openFn(curX, curY); } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
        if (w) RemovePropW(w, L"Moduri.Menu.Switching.1");
        return ok;
    }

    inline bool IsTabAvailable(ModuriTab tab, ModuriTab currentMod)
    {
        if (tab == ModuriTab::Graphics)
        {
            HMODULE manager = GetModModule(tab);
            return manager && GetProcAddress(manager, "Moduri_OpenGraphicsSettings");
        }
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
        if (closeCurrent && now - s_lastSwitchTick < 60)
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
            "Moduri_OpenLowFpsSettings",
            "Moduri_OpenGraphicsSettings"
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

        HWND w = *reinterpret_cast<HWND*>(0x00C97C1C);
        if (w) SetPropW(w, L"Moduri.Menu.Switching.1", reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(1)));
        if (closeCurrent)
            closeCurrent();

        pOpen(curX, curY);
        if (w) RemovePropW(w, L"Moduri.Menu.Switching.1");
        return true;
    }

    // These pages share the manager's open/close state and default entry point.
    inline bool IsManagerSubpage(ModuriTab tab)
    {
        return tab == ModuriTab::Graphics || tab == ModuriTab::LowFps || tab == ModuriTab::FixesAntiAfk;
    }

    inline bool IsAnyMenuOpen(ModuriTab excludeMod = ModuriTab::Count)
    {
        typedef bool(*tIsOpen)();
        static constexpr int kTabCount = static_cast<int>(ModuriTab::Count);
        static HMODULE s_resolvedMod[kTabCount] = {};
        static tIsOpen s_resolvedProc[kTabCount] = {};

        static const char* const checkProcs[] = {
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
            "Moduri_IsModManagerSettingsOpen",
            "Moduri_IsModManagerSettingsOpen"
        };
        if (IsManagerSubpage(excludeMod)) excludeMod = ModuriTab::ModManager;
        for (int i = 0; i < kTabCount; ++i)
        {
            if (static_cast<ModuriTab>(i) == excludeMod || IsManagerSubpage(static_cast<ModuriTab>(i)))
                continue;
            HMODULE h = GetModModule(static_cast<ModuriTab>(i));
            if (h)
            {
                if (s_resolvedMod[i] != h)
                {
                    s_resolvedMod[i] = h;
                    tIsOpen pCheck = reinterpret_cast<tIsOpen>(GetProcAddress(h, checkProcs[i]));
                    if (!pCheck && static_cast<ModuriTab>(i) == ModuriTab::Fixes)
                        pCheck = reinterpret_cast<tIsOpen>(GetProcAddress(h, "Moduri_IsPoliceLightsSettingsOpen"));
                    s_resolvedProc[i] = pCheck;
                }
                if (s_resolvedProc[i] && s_resolvedProc[i]())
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
            "Moduri_CloseModManagerSettings",
            "Moduri_CloseModManagerSettings"
        };
        if (IsManagerSubpage(excludeMod)) excludeMod = ModuriTab::ModManager;
        for (int i = 0; i < static_cast<int>(ModuriTab::Count); ++i)
        {
            if (static_cast<ModuriTab>(i) == excludeMod || IsManagerSubpage(static_cast<ModuriTab>(i)))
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
            "Moduri_OpenLowFpsSettings",
            "Moduri_OpenGraphicsSettings"
        };
        for (int i = 0; i < static_cast<int>(ModuriTab::Count); ++i)
        {
            if (IsManagerSubpage(static_cast<ModuriTab>(i)))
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
    inline bool IsRailCollapsed(){return false;}
    inline float GetColWidthFactor(){return 296.f/314.f;}
    inline int GetCompactRailRows(ModuriTab,int rows=6){return (std::max)(rows,7);}
    inline void UpdateWindowResize(
        float mouseX, float mouseY, bool lmbClicked, bool lmbDown, bool lmbReleased, bool popupOpen,
        float padX, float splitGap, float colGap, float baseColW, float titleH, float scale,
        float& ioWinPosX, float winPosY, float& ioWinW, float winH,
        bool& ioRailCollapsed, float& ioColFactor,
        int& ioResizingEdge, float& ioResizeStartMouseX, float& ioResizeStartWinX, float& ioResizeStartWinW,
        bool& outResizeHover)
    {
        ioResizingEdge=0;outResizeHover=false;
    }
    inline void DrawRailHeader(
        IDirect3DDevice9* pDevice, ID3DXFont* pSmallFont,
        float rx, float secLabelY, float railW, bool railCollapsed,
        float mouseX, float mouseY, bool uiClicked, float scale,
        bool& outToggled, bool& outBtnHovered)
    {
        outToggled=outBtnHovered=false;
    }
    inline void DrawResizeGripAndTooltip(
        IDirect3DDevice9* pDevice, ID3DXFont* pFont,
        float winX, float winY, float winW, float winH,
        bool resizeHover, int resizingEdge,
        const char* tooltipText, float tooltipX, float tooltipCy, float scale)
    {
    }
    inline void SetStockChatHidden(bool hidden)
    {
        struct ChatHeader { int pageSize; const char* lastMessage; int mode; };
        static ChatHeader* s_owner = nullptr;
        static int s_savedMode = 0;
        if (!hidden && !s_owner) return;

        HMODULE hSamp = GetModuleHandleA("samp.dll");
        if (!hSamp) { s_owner = nullptr; return; }

        uintptr_t chatPtrOffset = 0;
        __try
        {
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(hSamp);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
                reinterpret_cast<uintptr_t>(hSamp) + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE) return;
            switch (nt->OptionalHeader.AddressOfEntryPoint)
            {
            case 0x31DF13: chatPtrOffset = 0x21A0E4; break; // 0.3.7-R1
            case 0x3195DD: chatPtrOffset = 0x21A0EC; break; // 0.3.7-R2
            case 0xCC490:
            case 0xCC4D0:  chatPtrOffset = 0x26E8C8; break; // 0.3.7-R3
            case 0xCBCB0:
            case 0xCBCD0:  chatPtrOffset = 0x26EA08; break; // 0.3.7-R4
            case 0xCBC90:  chatPtrOffset = 0x26EB80; break; // 0.3.7-R5
            case 0xFDB60:  chatPtrOffset = 0x2ACA10; break; // 0.3.DL-R1
            default: break;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { return; }

        if (!chatPtrOffset) { s_owner = nullptr; return; }
        __try
        {
            auto* chat = *reinterpret_cast<ChatHeader**>(reinterpret_cast<uintptr_t>(hSamp) + chatPtrOffset);
            if (s_owner != chat) s_owner = nullptr;
            if (!chat || chat->pageSize < 1 || chat->pageSize > 100 || chat->mode < 0 || chat->mode > 2)
                return;
            if (hidden)
            {
                if (!s_owner || chat->mode != 0) s_savedMode = chat->mode;
                s_owner = chat;
                if (chat->mode != 0) chat->mode = 0;
            }
            else
            {
                if (s_owner && chat->mode == 0) chat->mode = s_savedMode;
                s_owner = nullptr;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { s_owner = nullptr; }
    }
    inline void SetNameTagsHidden(bool hidden)
    {
        HWND hwnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        constexpr wchar_t kSavedProp[] = L"Moduri.Menu.SavedTags.1";
        constexpr wchar_t kSessProp[]  = L"Moduri.Menu.TagSess.1";
        const bool wasHiddenByUs = hwnd && (GetPropW(hwnd, kSavedProp) != nullptr);
        if (!hidden && !wasHiddenByUs) return;

        HMODULE hSamp = GetModuleHandleA("samp.dll");
        if (!hSamp)
        {
            if (hwnd) { RemovePropW(hwnd, kSavedProp); RemovePropW(hwnd, kSessProp); }
            return;
        }

        uintptr_t netGameOff = 0, settingsOff = 0;
        __try
        {
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(hSamp);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
                reinterpret_cast<uintptr_t>(hSamp) + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE) return;
            switch (nt->OptionalHeader.AddressOfEntryPoint)
            {
            case 0x31DF13: netGameOff = 0x21A0F8u; settingsOff = 0x3C5u; break; // 0.3.7-R1
            case 0x3195DD: netGameOff = 0x21A100u; settingsOff = 0x3C5u; break; // 0.3.7-R2
            case 0xCC490:
            case 0xCC4D0:  netGameOff = 0x26E8DCu; settingsOff = 0x3D5u; break; // 0.3.7-R3
            case 0xCBCB0:
            case 0xCBCD0:  netGameOff = 0x26EA1Cu; settingsOff = 0x3D5u; break; // 0.3.7-R4
            case 0xCBC90:  netGameOff = 0x26EB94u; settingsOff = 0x3D5u; break; // 0.3.7-R5
            case 0xFDB60:  netGameOff = 0x2ACA24u; settingsOff = 0x3D5u; break; // 0.3.DL-R1
            default: return;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { return; }

        __try
        {
            auto* ng = *reinterpret_cast<uint8_t**>(reinterpret_cast<uintptr_t>(hSamp) + netGameOff);
            if (!ng || reinterpret_cast<uintptr_t>(ng) < 0x10000u) return;
            auto* settings = *reinterpret_cast<uint8_t**>(ng + settingsOff);
            if (!settings || reinterpret_cast<uintptr_t>(settings) < 0x10000u) return;

            auto& showTags = *reinterpret_cast<volatile uint8_t*>(settings + 0x38);
            const uintptr_t curSess = reinterpret_cast<uintptr_t>(settings);
            const uintptr_t savedSess = hwnd ? reinterpret_cast<uintptr_t>(GetPropW(hwnd, kSessProp)) : 0;

            if (hidden)
            {
                if (showTags == 1)
                {
                    showTags = 0;
                    if (hwnd)
                    {
                        SetPropW(hwnd, kSavedProp, reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(1)));
                        SetPropW(hwnd, kSessProp, reinterpret_cast<HANDLE>(curSess));
                    }
                }
            }
            else
            {
                if (wasHiddenByUs && savedSess == curSess && showTags == 0)
                    showTags = 1;
                if (hwnd)
                {
                    RemovePropW(hwnd, kSavedProp);
                    RemovePropW(hwnd, kSessProp);
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            if (!hidden && hwnd) { RemovePropW(hwnd, kSavedProp); RemovePropW(hwnd, kSessProp); }
        }
    }
    inline DWORD& EscSuppressUntilTick()
    {
        static DWORD s_until = 0;
        return s_until;
    }
    inline void SetEscSuppressTick(DWORD untilTick)
    {
        if (untilTick > EscSuppressUntilTick())
            EscSuppressUntilTick() = untilTick;
    }
    using FrontEndProcessFn = int(__thiscall*)(void*);
    inline FrontEndProcessFn& OrigFrontEndProcess()
    {
        static FrontEndProcessFn s_orig = nullptr;
        return s_orig;
    }
    inline int __fastcall Hook_StandaloneFrontEndProcess(void* thisPtr, void* /*edx*/)
    {
        const DWORD now = GetTickCount();
        const bool suppressEsc = (now < EscSuppressUntilTick());
        const bool wasMenuInactive = (*reinterpret_cast<const uint8_t*>(0x00BA67A4) == 0);
        if (suppressEsc && wasMenuInactive)
        {
            *reinterpret_cast<int16_t*>(0x00B72CA0) = 0;        // CPad ESC key
            *reinterpret_cast<uint8_t*>(0x00BA6748 + 0x33) = 0; // m_bActivateMenuNextFrame
        }
        auto orig = OrigFrontEndProcess();
        int ret = orig ? orig(thisPtr) : 0;
        if (suppressEsc && wasMenuInactive && *reinterpret_cast<uint8_t*>(0x00BA67A4) != 0)
        {
            *reinterpret_cast<uint8_t*>(0x00BA67A4) = 0;
            *reinterpret_cast<uint8_t*>(0x00B7CB49) = 0;
        }
        return ret;
    }
    inline void EnsureEscPauseHook()
    {
        static bool s_checked = false;
        if (s_checked) return;
        s_checked = true;
        // Only install in pure standalone mode (never stack on SampFixes / FakeESC / ModManager)
        if (GetModuleHandleA("SampFixes.asi") || GetModuleHandleA("FakeESC.asi") || GetModuleHandleA("ModManager.asi"))
            return;
        uint8_t* p = reinterpret_cast<uint8_t*>(0x0053BF44);
        if (p[0] != 0xE8) return;
        DWORD oldProt = 0;
        if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt)) return;
        const int32_t origRel = *reinterpret_cast<int32_t*>(p + 1);
        OrigFrontEndProcess() = reinterpret_cast<FrontEndProcessFn>(0x0053BF44 + 5 + origRel);
        *reinterpret_cast<int32_t*>(p + 1) = static_cast<int32_t>(
            reinterpret_cast<uintptr_t>(&Hook_StandaloneFrontEndProcess) - (0x0053BF44 + 5));
        VirtualProtect(p, 5, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), p, 5);
    }
    namespace Find {
        inline bool focus=false, reset=false;
        inline std::string query;
        inline int tab=-1;
        inline const char* highlight=nullptr;
        inline DWORD until=0;
        inline bool matches(const char* label){
            return highlight && LONG(until-GetTickCount())>0 && label && !_stricmp(label,highlight);
        }
        inline HWND window(){ return *reinterpret_cast<HWND*>(0xC97C1C); }
        inline unsigned read(const wchar_t* name){
            return unsigned(reinterpret_cast<UINT_PTR>(GetPropW(window(),name)));
        }
        inline void save(const wchar_t* name,unsigned value){
            if(value!=read(name))SetPropW(window(),name,reinterpret_cast<HANDLE>(UINT_PTR(value)));
        }
        inline WNDPROC& OrigWheelWndProc(){ static WNDPROC p=nullptr; return p; }
        inline LRESULT CALLBACK WheelWndProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
            if(msg==WM_MOUSEWHEEL){
                const DWORD activeTick=read(L"Moduri.Menu.ActiveTick.1");
                if(activeTick && (GetTickCount()-activeTick)<200u){
                    const int delta=static_cast<int>(GET_WHEEL_DELTA_WPARAM(wp));
                    const int cur=static_cast<int>(reinterpret_cast<intptr_t>(GetPropW(hwnd,L"Moduri.Menu.WheelDelta.1")));
                    SetPropW(hwnd,L"Moduri.Menu.WheelDelta.1",reinterpret_cast<HANDLE>(static_cast<intptr_t>(cur+delta)));
                    if(GetPropW(hwnd,L"Moduri.Menu.OverList.1")!=nullptr)
                        return 0;
                }
            }
            WNDPROC orig=OrigWheelWndProc();
            return orig ? CallWindowProcA(orig,hwnd,msg,wp,lp) : DefWindowProcA(hwnd,msg,wp,lp);
        }
        inline void EnsureWheelHook(){
            HWND w=window();
            if(!w || OrigWheelWndProc() || GetPropW(w,L"Moduri.Menu.WheelHook.1"))return;
            WNDPROC prev=reinterpret_cast<WNDPROC>(SetWindowLongPtrA(w,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&WheelWndProc)));
            if(prev && prev!=&WheelWndProc){
                OrigWheelWndProc()=prev;
                SetPropW(w,L"Moduri.Menu.WheelHook.1",reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(1)));
            }
        }
        inline int ConsumeWheelDelta(){
            HWND w=window();
            if(!w)return 0;
            const int delta=static_cast<int>(reinterpret_cast<intptr_t>(GetPropW(w,L"Moduri.Menu.WheelDelta.1")));
            if(delta!=0)SetPropW(w,L"Moduri.Menu.WheelDelta.1",nullptr);
            return delta;
        }
        inline void RemoveWheelHook(){
            if(OrigWheelWndProc()){
                HWND w=window();
                if(w && reinterpret_cast<WNDPROC>(GetWindowLongPtrA(w,GWLP_WNDPROC))==&WheelWndProc){
                    SetWindowLongPtrA(w,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(OrigWheelWndProc()));
                    RemovePropW(w,L"Moduri.Menu.WheelHook.1");
                }
                OrigWheelWndProc()=nullptr;
            }
        }
        inline bool contains(const char* label,const char* q){
            const auto n=strlen(q);
            for(;*label;++label)if(!_strnicmp(label,q,n))return true;
            return false;
        }
        inline bool input(bool inside,bool click){
            static bool keys[128]{};
            const bool active=GetForegroundWindow()==window();
            auto edge=[&](int k){
                bool down=active && (GetAsyncKeyState(k)&0x8000);
                bool hit=down&&!keys[k];keys[k]=down;return hit;
            };
            if(click)focus=inside;
            bool ctrl=active && (GetAsyncKeyState(VK_CONTROL)&0x8000);
            bool f=edge('F');
            if(f&&ctrl)focus=true;
            bool enter=edge(VK_RETURN);
            if(!focus)return false;
            if(edge(VK_BACK)&&!query.empty())query.pop_back();
            for(int k='0';k<='Z';++k){
                if(k>'9'&&k<'A')continue;
                if((k=='F'?f:edge(k))&&!ctrl&&query.size()<32)
                    query+=char(k>='A'?k+32:k);
            }
            if(edge(VK_SPACE)&&query.size()<32)query+=' ';
            return enter;
        }
    }
    inline bool FooterReset(){return Find::reset;}
    inline void NotifyMenuClosed()
    {
        Find::focus=false; Find::query.clear(); Find::highlight=nullptr; Find::tab=-1;
        Find::save(L"Moduri.Menu.OverList.1", 0u);
        HWND w = Find::window();
        if (!w || !GetPropW(w, L"Moduri.Menu.Switching.1"))
            SetNameTagsHidden(false);
        if (!GetModuleHandleA("SampFixes.asi") && !GetModuleHandleA("FakeESC.asi") && !GetModuleHandleA("ModManager.asi"))
        {
            if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)
                SetEscSuppressTick(GetTickCount() + 280);
            SetStockChatHidden(false);
        }
    }
    namespace detail {
        inline IDirect3DTexture9*& BrandMarkTex()
        {
            static IDirect3DTexture9* s_tex = nullptr;
            return s_tex;
        }
        inline IDirect3DDevice9*& BrandMarkDev()
        {
            static IDirect3DDevice9* s_dev = nullptr;
            return s_dev;
        }
        inline void ClearFontAtlases();
        inline void Shutdown()
        {
            Find::RemoveWheelHook();
            SetNameTagsHidden(false);
            NotifyMenuClosed();
            ClearFontAtlases();
            if (BrandMarkTex()) { BrandMarkTex()->Release(); BrandMarkTex() = nullptr; }
            BrandMarkDev() = nullptr;
        }
        inline IDirect3DTexture9* EnsureBrandMarkTex(IDirect3DDevice9* dev)
        {
            if (BrandMarkTex() && BrandMarkDev() == dev) return BrandMarkTex();
            if (BrandMarkTex()) { BrandMarkTex()->Release(); BrandMarkTex() = nullptr; }
            BrandMarkDev() = dev;
            if (!dev) return nullptr;
            constexpr int S = 96;
            IDirect3DTexture9* tex = nullptr;
            if (FAILED(dev->CreateTexture(S, S, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) || !tex)
                return nullptr;
            D3DLOCKED_RECT lr{};
            if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0)))
            {
                // Exact moduri.ro M polygon in 0..64 space, 4x4 supersampled for smooth AA.
                struct Pt { float x, y; };
                const Pt poly[10] = {
                    {6.f, 56.f}, {19.5f, 8.f}, {32.f, 39.5f}, {44.5f, 8.f}, {58.f, 56.f},
                    {48.6f, 56.f}, {41.8f, 29.8f}, {32.f, 54.5f}, {22.2f, 29.8f}, {15.4f, 56.f}
                };
                auto inM = [&](float px, float py) -> bool {
                    bool inside = false;
                    for (int i = 0, j = 9; i < 10; j = i++)
                    {
                        if (((poly[i].y > py) != (poly[j].y > py)) &&
                            (px < (poly[j].x - poly[i].x) * (py - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x))
                            inside = !inside;
                    }
                    return inside;
                };
                for (int y = 0; y < S; ++y)
                {
                    auto* row = reinterpret_cast<DWORD*>(reinterpret_cast<uint8_t*>(lr.pBits) + y * lr.Pitch);
                    for (int x = 0; x < S; ++x)
                    {
                        // Rounded square SDF (radius 18 in 96x96)
                        const float cx = fabsf((x + 0.5f) - S * 0.5f) - (S * 0.5f - 18.f);
                        const float cy = fabsf((y + 0.5f) - S * 0.5f) - (S * 0.5f - 18.f);
                        const float d = sqrtf((std::max)(cx, 0.f) * (std::max)(cx, 0.f) + (std::max)(cy, 0.f) * (std::max)(cy, 0.f))
                                      + (std::min)((std::max)(cx, cy), 0.f) - 18.f;
                        const float bgAlpha = (std::clamp)(0.5f - d, 0.f, 1.f);
                        int mHits = 0;
                        for (int sy = 0; sy < 4; ++sy)
                        {
                            for (int sx = 0; sx < 4; ++sx)
                            {
                                const float u = ((x + (sx + 0.5f) * 0.25f) / S) * 64.f;
                                const float v = ((y + (sy + 0.5f) * 0.25f) / S) * 64.f;
                                // Map slightly inset inside badge
                                const float mx = (u - 8.f) * (64.f / 48.f);
                                const float my = (v - 8.f) * (64.f / 48.f);
                                if (mx >= 0.f && mx <= 64.f && my >= 0.f && my <= 64.f && inM(mx, my))
                                    ++mHits;
                            }
                        }
                        const float t = mHits / 16.f;
                        const uint8_t a = static_cast<uint8_t>(bgAlpha * 255.f + 0.5f);
                        const uint8_t r = static_cast<uint8_t>(255.f);
                        const uint8_t g = static_cast<uint8_t>(80.f + (255.f - 80.f) * t + 0.5f);
                        const uint8_t b = static_cast<uint8_t>(94.f + (255.f - 94.f) * t + 0.5f);
                        row[x] = (DWORD(a) << 24) | (DWORD(r) << 16) | (DWORD(g) << 8) | DWORD(b);
                    }
                }
                tex->UnlockRect(0);
            }
            BrandMarkTex() = tex;
            return tex;
        }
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

    }
    // Shared metrics are in logical pixels at 1080p.
    constexpr float RailWidth=240.f;
    constexpr float MainFont=22.f, CaptionFont=17.f, HeadingFont=27.f;
    constexpr DWORD Accent=0xFFFF505E;
    inline float Scale(float width,float height){
        return (std::min)(height/1110.f,width/1210.f);
    }
    inline std::string Preferences(){
        char path[MAX_PATH]={};
        HMODULE module=GetModModule(ModuriTab::ModManager);
        GetModuleFileNameA(module?module:GetSelfModule(),path,MAX_PATH);
        std::string s(path);
        return s.substr(0,s.find_last_of("\\/")+1)+"MenuLanguage.ini";
    }
    inline bool& CachedRomanianVal(){ static bool v=false; return v; }
    inline DWORD& CachedRomanianTick(){ static DWORD t=0; return t; }
    inline bool Romanian(){
        DWORD& lastTick=CachedRomanianTick();
        const DWORD now=GetTickCount();
        if(!lastTick || now-lastTick>=500){
            lastTick=now?now:1;
            char lang[8]={};
            if(!GetEnvironmentVariableA("MODURI_UI_LANG",lang,sizeof lang)){
                GetPrivateProfileStringA("Menu","Language","EN",lang,sizeof lang,Preferences().c_str());
                SetEnvironmentVariableA("MODURI_UI_LANG",lang);
            }
            CachedRomanianVal()=_stricmp(lang,"EN")!=0;
        }
        return CachedRomanianVal();
    }
    inline void SetRomanian(bool ro){
        CachedRomanianVal()=ro;
        CachedRomanianTick()=GetTickCount()?GetTickCount():1;
        const char* lang=ro?"RO":"EN";
        SetEnvironmentVariableA("MODURI_UI_LANG",lang);
        WritePrivateProfileStringA("Menu","Language",lang,Preferences().c_str());
    }
    inline const char* Label(const char* en){
        if(!en || !Romanian()) return en;
        static const std::unordered_map<std::string,const char*> labels={
#include "MenuRomanian.inc"
        };
        auto it=labels.find(en);
        return it==labels.end()?en:it->second;
    }
    namespace detail {
        struct FastGlyph {
            float u0, v0, u1, v1;
            float w, h;
            float advance;
        };
        struct FastFontAtlas {
            IDirect3DDevice9* dev = nullptr;
            IDirect3DTexture9* tex = nullptr;
            int height = 0, weight = 0;
            bool italic = false;
            char face[32] = {};
            float lineH = 16.f;
            FastGlyph g[96] = {}; // ASCII 32..127
        };
        struct FastFontMapEntry { ID3DXFont* font = nullptr; int height = 0; int weight = 0; FastFontAtlas* atlas = nullptr; };

        inline std::vector<FastFontAtlas*>& FontAtlases() { static std::vector<FastFontAtlas*> v; return v; }
        inline std::vector<FastFontMapEntry>& FontMap() { static std::vector<FastFontMapEntry> v; return v; }

        inline void ClearFontAtlases()
        {
            for (auto* a : FontAtlases())
            {
                if (a->tex) a->tex->Release();
                delete a;
            }
            FontAtlases().clear();
            FontMap().clear();
        }

        inline FastFontAtlas* GetOrBuildAtlas(ID3DXFont* f)
        {
            if (!f) return nullptr;
            D3DXFONT_DESCA desc{};
            if (FAILED(f->GetDescA(&desc))) return nullptr;

            auto& fmap = FontMap();
            for (auto& e : fmap)
            {
                if (e.font == f && e.height == desc.Height && e.weight == static_cast<int>(desc.Weight))
                    return e.atlas;
            }

            IDirect3DDevice9* dev = nullptr;
            if (FAILED(f->GetDevice(&dev)) || !dev) return nullptr;
            dev->Release(); // we don't hold a refcount so device teardown never blocks

            for (auto* a : FontAtlases())
            {
                if (a->dev == dev && a->height == desc.Height && a->weight == static_cast<int>(desc.Weight) &&
                    a->italic == (desc.Italic != 0) && _stricmp(a->face, desc.FaceName) == 0)
                {
                    if (fmap.size() > 64) fmap.clear();
                    fmap.push_back({ f, desc.Height, static_cast<int>(desc.Weight), a });
                    return a;
                }
            }

            // Build a single 512x512 D3DPOOL_MANAGED grayscale AA atlas for ASCII 32..126
            constexpr int TW = 512, TH = 512;
            HDC hdc = CreateCompatibleDC(nullptr);
            if (!hdc) return nullptr;

            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = TW;
            bmi.bmiHeader.biHeight = -TH;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            HBITMAP hbm = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (!hbm || !bits) { DeleteDC(hdc); return nullptr; }
            HGDIOBJ oldBm = SelectObject(hdc, hbm);
            memset(bits, 0, TW * TH * 4);

            HFONT hFont = CreateFontA(
                desc.Height, 0, 0, 0, static_cast<int>(desc.Weight),
                desc.Italic ? TRUE : FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, desc.FaceName);
            HGDIOBJ oldF = SelectObject(hdc, hFont);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(255, 255, 255));

            TEXTMETRICA tm{};
            GetTextMetricsA(hdc, &tm);
            const int cellH = (std::max)(8, static_cast<int>(tm.tmHeight));

            auto* atlas = new FastFontAtlas();
            atlas->dev = dev;
            atlas->height = desc.Height;
            atlas->weight = static_cast<int>(desc.Weight);
            atlas->italic = (desc.Italic != 0);
            strncpy_s(atlas->face, desc.FaceName, _TRUNCATE);
            atlas->lineH = static_cast<float>(cellH);

            int penX = 2, penY = 2;
            for (int c = 32; c <= 126; ++c)
            {
                char ch = static_cast<char>(c);
                SIZE sz{};
                GetTextExtentPoint32A(hdc, &ch, 1, &sz);
                int cw = (std::max)(1, static_cast<int>(sz.cx));
                int padW = cw + 4;
                if (penX + padW + 2 >= TW)
                {
                    penX = 2;
                    penY += cellH + 4;
                }
                if (penY + cellH + 2 >= TH)
                    break;

                TextOutA(hdc, penX + 1, penY, &ch, 1);

                FastGlyph& gl = atlas->g[c - 32];
                gl.u0 = static_cast<float>(penX) / static_cast<float>(TW);
                gl.v0 = static_cast<float>(penY) / static_cast<float>(TH);
                gl.u1 = static_cast<float>(penX + cw + 2) / static_cast<float>(TW);
                gl.v1 = static_cast<float>(penY + cellH) / static_cast<float>(TH);
                gl.w = static_cast<float>(cw + 2);
                gl.h = static_cast<float>(cellH);
                gl.advance = static_cast<float>(cw);

                penX += padW + 2;
            }
            GdiFlush();

            IDirect3DTexture9* tex = nullptr;
            if (SUCCEEDED(dev->CreateTexture(TW, TH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) && tex)
            {
                D3DLOCKED_RECT lr{};
                if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0)))
                {
                    const uint8_t* src = reinterpret_cast<const uint8_t*>(bits);
                    for (int y = 0; y < TH; ++y)
                    {
                        const uint32_t* srow = reinterpret_cast<const uint32_t*>(src + y * TW * 4);
                        uint32_t* drow = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(lr.pBits) + y * lr.Pitch);
                        for (int x = 0; x < TW; ++x)
                        {
                            // Grayscale luminance from GDI antialiased text -> alpha, white RGB for vertex color tinting
                            const uint32_t px = srow[x];
                            const uint32_t a = (px >> 16) & 0xFFu;
                            drow[x] = (a << 24) | 0x00FFFFFFu;
                        }
                    }
                    tex->UnlockRect(0);
                }
                atlas->tex = tex;
            }

            SelectObject(hdc, oldF);
            SelectObject(hdc, oldBm);
            DeleteObject(hFont);
            DeleteObject(hbm);
            DeleteDC(hdc);

            if (!atlas->tex) { delete atlas; return nullptr; }
            FontAtlases().push_back(atlas);
            if (fmap.size() > 64) fmap.clear();
            fmap.push_back({ f, desc.Height, static_cast<int>(desc.Weight), atlas });
            return atlas;
        }

        inline float MeasureFastString(const FastFontAtlas* a, const char* s, int len)
        {
            float w = 0.f;
            for (int i = 0; (len < 0 ? s[i] != '\0' : i < len); ++i)
            {
                unsigned char uc = static_cast<unsigned char>(s[i]);
                if (uc >= 32 && uc <= 126) w += a->g[uc - 32].advance;
            }
            return w;
        }

        struct GlyphVtx { float x, y, z, rhw; DWORD col; float u, v; };
        inline std::vector<GlyphVtx>& GlyphBatch() { static std::vector<GlyphVtx> b; return b; }

        inline void AppendFastLine(std::vector<GlyphVtx>& out, const FastFontAtlas* a, const char* s, int len,
                                   float x, float y, DWORD col, const RECT* clipRc)
        {
            float cx = floorf(x) - 0.5f;
            const float cy = floorf(y) - 0.5f;
            for (int i = 0; (len < 0 ? s[i] != '\0' : i < len); ++i)
            {
                unsigned char uc = static_cast<unsigned char>(s[i]);
                if (uc < 32 || uc > 126) continue;
                const FastGlyph& gl = a->g[uc - 32];
                if (uc != 32)
                {
                    const float x0 = cx - 1.f, y0 = cy;
                    const float x1 = x0 + gl.w, y1 = y0 + gl.h;
                    if (!clipRc || (x1 >= clipRc->left && x0 <= clipRc->right && y1 >= clipRc->top && y0 <= clipRc->bottom))
                    {
                        out.push_back({ x0, y0, 0.f, 1.f, col, gl.u0, gl.v0 });
                        out.push_back({ x1, y0, 0.f, 1.f, col, gl.u1, gl.v0 });
                        out.push_back({ x0, y1, 0.f, 1.f, col, gl.u0, gl.v1 });
                        out.push_back({ x1, y0, 0.f, 1.f, col, gl.u1, gl.v0 });
                        out.push_back({ x1, y1, 0.f, 1.f, col, gl.u1, gl.v1 });
                        out.push_back({ x0, y1, 0.f, 1.f, col, gl.u0, gl.v1 });
                    }
                }
                cx += gl.advance;
            }
        }

        inline void EmitFastTextToBatch(std::vector<GlyphVtx>& out, const FastFontAtlas* a,
                                        const char* s, int len, const RECT& r, DWORD flags, DWORD col)
        {
            const bool doClip = ((flags & DT_NOCLIP) == 0);
            const RECT* clipRc = doClip ? &r : nullptr;
            const float boxW = static_cast<float>(r.right - r.left);
            const float boxH = static_cast<float>(r.bottom - r.top);

            if (flags & DT_WORDBREAK)
            {
                const int n = (len >= 0) ? len : static_cast<int>(strlen(s));
                float y = static_cast<float>(r.top);
                int pos = 0;
                while (pos < n)
                {
                    while (pos < n && s[pos] == ' ') ++pos;
                    if (pos >= n) break;
                    int lineStart = pos, lastFit = pos;
                    float curW = 0.f;
                    while (pos < n)
                    {
                        if (s[pos] == '\n') { lastFit = pos; ++pos; break; }
                        int wStart = pos;
                        while (pos < n && s[pos] != ' ' && s[pos] != '\n') ++pos;
                        float wordW = MeasureFastString(a, s + wStart, pos - wStart);
                        float spW = (lastFit > lineStart) ? a->g[0].advance : 0.f;
                        if (lastFit > lineStart && curW + spW + wordW > boxW)
                        {
                            pos = wStart;
                            break;
                        }
                        curW += spW + wordW;
                        lastFit = pos;
                        if (pos < n && s[pos] == ' ') ++pos;
                    }
                    if (lastFit == lineStart) { lastFit = pos; }
                    AppendFastLine(out, a, s + lineStart, lastFit - lineStart, static_cast<float>(r.left), y, col, clipRc);
                    y += a->lineH;
                    if (doClip && y >= static_cast<float>(r.bottom)) break;
                }
                return;
            }

            const float tw = MeasureFastString(a, s, len);
            float x = static_cast<float>(r.left);
            if (flags & DT_CENTER)      x = static_cast<float>(r.left) + (boxW - tw) * 0.5f;
            else if (flags & DT_RIGHT)  x = static_cast<float>(r.right) - tw;

            float y = static_cast<float>(r.top);
            if (flags & DT_VCENTER)     y = static_cast<float>(r.top) + (boxH - a->lineH) * 0.5f;
            else if (flags & DT_BOTTOM) y = static_cast<float>(r.bottom) - a->lineH;

            AppendFastLine(out, a, s, len, x, y, col, clipRc);
        }

        inline void DrawGlyphBatch(IDirect3DDevice9* dev, IDirect3DTexture9* tex, const std::vector<GlyphVtx>& batch)
        {
            if (!dev || !tex || batch.empty()) return;
            dev->SetTexture(0, tex);
            dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
            dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
            dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
            dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
            dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
            dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
            dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(batch.size() / 3), batch.data(), sizeof(GlyphVtx));
            BeginFlat(dev);
        }
    }

    struct QueuedTextItem { ID3DXFont* f; std::string s; RECT r; DWORD flags; DWORD col; };
    inline std::vector<QueuedTextItem>& TextQueue(){ static std::vector<QueuedTextItem> q; return q; }
    inline bool& DeferTextEnabled(){ static bool on=false; return on; }
    inline ID3DXSprite*& TextSprite(){ static ID3DXSprite* s=nullptr; return s; }
    inline DWORD& TextSpriteTick(){ static DWORD t=0; return t; }
    inline void BeginDeferredText(ID3DXSprite* sp){
        TextSprite()=sp;
        TextSpriteTick()=GetTickCount();
        DeferTextEnabled()=true;
        TextQueue().clear();
    }
    inline void FlushDeferredText(){
        auto& q=TextQueue();
        if(q.empty()) return;
        detail::FastFontAtlas* seen[8]={};
        int nSeen=0;
        for(const auto& it : q){
            auto* a=detail::GetOrBuildAtlas(it.f);
            if(!a) continue;
            bool dup=false;
            for(int k=0;k<nSeen;++k) if(seen[k]==a){ dup=true; break; }
            if(!dup && nSeen<8) seen[nSeen++]=a;
        }
        auto& batch=detail::GlyphBatch();
        for(int k=0;k<nSeen;++k){
            batch.clear();
            for(const auto& it : q){
                auto* a=detail::GetOrBuildAtlas(it.f);
                if(a==seen[k])
                    detail::EmitFastTextToBatch(batch,a,it.s.c_str(),static_cast<int>(it.s.size()),it.r,it.flags,it.col);
            }
            detail::DrawGlyphBatch(seen[k]->dev,seen[k]->tex,batch);
        }
        q.clear();
    }
    inline void EndDeferredText(){
        FlushDeferredText();
        DeferTextEnabled()=false;
        TextSprite()=nullptr;
    }
    inline int Text(ID3DXFont* f,ID3DXSprite* sprite,const char* en,int len,RECT* r,DWORD flags,DWORD color){
        if(!f || !en) return 0;
        const char* str=len==-1?Label(en):en;
        if(len==-1 && Find::matches(en))color=0xffffc247;
        if(!sprite && r){
            if(auto* a=detail::GetOrBuildAtlas(f)){
                if(flags & DT_CALCRECT){
                    const float w=detail::MeasureFastString(a,str,len);
                    r->right=r->left+static_cast<LONG>(ceilf(w));
                    r->bottom=r->top+static_cast<LONG>(ceilf(a->lineH));
                    return static_cast<int>(ceilf(a->lineH));
                }
                if(DeferTextEnabled()){
                    std::string s=(len>=0)?std::string(str,static_cast<size_t>(len)):std::string(str);
                    TextQueue().push_back({f,std::move(s),*r,flags,color});
                    return 0;
                }
                auto& batch=detail::GlyphBatch();
                batch.clear();
                detail::EmitFastTextToBatch(batch,a,str,len,*r,flags,color);
                detail::DrawGlyphBatch(a->dev,a->tex,batch);
                return static_cast<int>(a->lineH);
            }
        }
        return f->DrawTextA(sprite,str,len,r,flags,color);
    }
    // The composer and game HUD keep their own scale. Menu coordinates are in logical pixels.
    inline float WindowScale(float w,float h){
        return (std::min)({1.35f,(std::max)(.64f,h/1600.f),h/1104.f,w/976.f});
    }
    // A window property holds two normalized 16-bit coordinates. No pointers or
    // file writes cross the ASI boundary. The position lives for this game window.
    struct MenuPosition {
        unsigned packed=0;
        bool moving=false;
        float grabX=0,grabY=0;
        static float clampAxis(float pos,float range){
            return (std::clamp)(pos,8.f,range-8.f);
        }
        float x(float w,float u)const{
            float range=w-900*u;
            return roundf(clampAxis(packed?(packed&65535)*range/65535.f:range-38*u,range));
        }
        float y(float h,float u)const{
            float range=h-1040*u;
            return roundf(clampAxis(packed?(packed>>16)*range/65535.f:range*.5f,range));
        }
        void update(float w,float h,float u,float mx,float my,bool pressed,bool click){
            if(!pressed){moving=false;return;}
            if(click){
                grabX=mx-x(w,u);grabY=my-y(h,u);
                moving=grabX>=0 && grabX<736*u && grabY>=0 && grabY<74*u;
            }
            if(!moving)return;
            auto encode=[](float pos,float range){
                return static_cast<unsigned>(roundf(clampAxis(pos,range)*65535.f/range));
            };
            packed=encode(mx-grabX,w-900*u)|(encode(my-grabY,h-1040*u)<<16);
        }
    };
    inline MenuPosition& Position(){static MenuPosition pos;return pos;}
    inline float WindowX(float width,float u){return Position().x(width,u);}
    inline float WindowY(float height,float u){return Position().y(height,u);}
    inline bool TrackWindow(float w,float h,float u,float mx,float my,bool pressed,bool click){
        constexpr wchar_t key[]=L"Moduri.ro.Settings.Position.v1";
        HWND hwnd=*reinterpret_cast<HWND*>(0x00C97C1C);
        auto& pos=Position();
        if(hwnd)pos.packed=static_cast<unsigned>(reinterpret_cast<UINT_PTR>(GetPropW(hwnd,key)));
        const auto old=pos.packed;
        pos.update(w,h,u,mx,my,pressed,click);
        if(hwnd && old!=pos.packed)SetPropW(hwnd,key,reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(pos.packed)));
        return pos.moving;
    }
    inline void PanelRect(IDirect3DDevice9* dev,float x,float y,float w,float h,float r,DWORD c){
        detail::NavVertex2D v[34];
        for(int i=0;i<17;++i){
            float a=((i%4)*.39269908f+(i/4)*1.57079633f);
            float px=x+(i<4||i>=12?w-r:r),py=y+(i<8?h-r:r);
            if(i==16){v[i]=v[0];break;}
            v[i]={px+r*cosf(a),py+r*sinf(a),0,1,c};
        }
        detail::BeginFlat(dev);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN,14,v,sizeof(v[0]));
    }
    inline void PanelRectCorners(IDirect3DDevice9* dev,float x,float y,float w,float h,float r,DWORD c,int corners=15){
        detail::NavVertex2D v[32]{};
        int n=0;
        for(int corner=0;corner<4;++corner){
            const float rad=(corners&(1<<corner))?r:0.f;
            const float cx=(corner<2?x+w-rad:x+rad);
            const float cy=(corner==0||corner==3?y+rad:y+h-rad);
            for(int i=0;i<=6;++i){
                const float a=(corner-1+i/6.f)*1.57079633f;
                v[n++]={cx+rad*cosf(a)-0.5f,cy+rad*sinf(a)-0.5f,0.f,1.f,c};
            }
        }
        detail::BeginFlat(dev);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN,n-2,v,sizeof(v[0]));
    }
    inline void Background(IDirect3DDevice9* dev,float,float u){
        D3DVIEWPORT9 vp{};dev->GetViewport(&vp);
        const float x=WindowX(float(vp.Width),u),y=WindowY(float(vp.Height),u);
        constexpr float W=900.f,H=996.f;
        PanelRectCorners(dev,x,y,W*u,H*u,12*u,0xf2111217,11);
        detail::FillRect(dev,x,y+74*u,W*u,1,0x14ffffff);
        detail::FillRect(dev,x+12*u,y,(W-24.f)*u,1,0x24ffffff);
        detail::FillRect(dev,x,y+12*u,1,(H-12.f)*u,0x24ffffff);
        detail::FillRect(dev,x+W*u-1,y+12*u,1,(H-24.f)*u,0x24ffffff);
    }
    // Draw the category icons in one batch, with an alpha fringe on both edges.
    inline void CategoryIcon(std::vector<detail::NavVertex2D>& v,int id,float cx,float cy,float u,DWORD c){
        auto stroke=[&](float x,float y,float X,float Y){
            float dx=X-x,dy=Y-y,len=sqrtf(dx*dx+dy*dy);
            if(len<.001f)return;
            dx/=len;dy/=len;
            const float r=(std::max)(.6f,u*.92f);
            auto pt=[&](float a,float b,float d,DWORD color){
                return detail::NavVertex2D{cx+(a-12)*u-d*dy,cy+(b-12)*u+d*dx,0,1,color};
            };
            const float edges[]={-r-.65f,-r+.45f,r-.45f,r+.65f};
            for(int i=0;i<3;i++){
                DWORD lo=i?c:c&0xffffff,hi=i<2?c:c&0xffffff;
                auto a=pt(x,y,edges[i],lo),b=pt(X,Y,edges[i],lo),d=pt(x,y,edges[i+1],hi),e=pt(X,Y,edges[i+1],hi);
                v.insert(v.end(),{a,b,d,d,b,e});
            }
        };
        auto arc=[&](float x,float y,float w,float h,float start=0,float end=6.2831853f){
            for(int i=0;i<28;i++){
                float a=start+(end-start)*i/28,b=start+(end-start)*(i+1)/28;
                stroke(x+w*cosf(a),y+h*sinf(a),x+w*cosf(b),y+h*sinf(b));
            }
        };
        switch(id){
        case 7:stroke(6,15,12,9);stroke(12,9,18,15);break;
        case 8:stroke(6,9,12,15);stroke(12,15,18,9);break;
        case 0:stroke(4,7,20,7);stroke(4,17,20,17);stroke(14,4,14,10);stroke(7,14,7,20);break;
        case 1:stroke(4,5,20,5);stroke(4,5,4,19);stroke(20,5,20,19);stroke(4,19,20,19);stroke(4,10,20,10);break;
        case 2:stroke(3,16,21,16);stroke(3,16,3,13);stroke(21,16,21,13);stroke(3,13,5,7);stroke(5,7,19,7);stroke(19,7,21,13);
            stroke(6,16,6,19);stroke(18,16,18,19);stroke(6,13,8,13);stroke(16,13,18,13);break;
        case 3:arc(12,9,7,7,3.141593f,6.283185f);stroke(5,9,6,13);stroke(19,9,18,13);stroke(6,13,12,21);stroke(18,13,12,21);arc(12,9,2,2);break;
        case 4:arc(12,12,9,9);arc(12,12,4,9);stroke(3,12,21,12);break;
        case 6:
            for(int i=0;i<6;++i){
                const float a=i*1.04719755f,dx=sinf(a),dy=cosf(a);
                stroke(12,12,12+10*dx,12+10*dy);
                for(float side:{-3.f,3.f})
                    stroke(12+5*dx,12+5*dy,12+8*dx+side*dy,12+8*dy-side*dx);
            }
            break;
        case 5:arc(12,8,4,4);arc(12,21,8,6,3.141593f,6.283185f);break;
        }
    }
    inline float& ContentInset(){static float inset=RailWidth;return inset;}
    inline bool Sidebar(IDirect3DDevice9* dev,ID3DXFont* font,ID3DXFont* smallFont,
        ModuriTab current,float mx,float my,bool click,float u,void (*close)(),bool snow=false,float offsetX=0.f,bool drawDist=false,bool embedded=false,float offsetY=0.f){
        using Tab=ModuriTab;
        EnsureEscPauseHook();
        Find::EnsureWheelHook();
        Find::save(L"Moduri.Menu.ActiveTick.1", GetTickCount() ? GetTickCount() : 1u);
        SetNameTagsHidden(true);
        if (!GetModuleHandleA("SampFixes.asi") && !GetModuleHandleA("FakeESC.asi") && !GetModuleHandleA("ModManager.asi"))
            SetEscSuppressTick(GetTickCount() + 80);
        if (auto manager=GetModModule(Tab::ModManager); manager && manager!=GetSelfModule()) {
            auto visibleFrame=reinterpret_cast<void(__cdecl*)()>(GetProcAddress(manager,"Moduri_MenuVisible"));
            if(visibleFrame) visibleFrame();
        }
        // Batch all sidebar text into 1 D3DPOOL_MANAGED glyph-atlas DrawPrimitiveUP per font
        const bool ownDefer=!DeferTextEnabled();
        if(ownDefer) BeginDeferredText(nullptr);
        D3DVIEWPORT9 vp{}; dev->GetViewport(&vp);
        if(!embedded){
            offsetX=WindowX(float(vp.Width),u)/u;
            offsetY=WindowY(float(vp.Height),u)/u;
        }
        my-=offsetY*u;
        constexpr float R=RailWidth;
        constexpr DWORD ink=0xFFF9F8FA,dim=0xFFB9BBC6;
        auto hit=[&](float x,float y,float w,float h){return mx>=(offsetX+x)*u&&mx<(offsetX+x+w)*u&&my>=y*u&&my<(y+h)*u;};
        auto box=[&](float x,float y,float w,float h,DWORD c){detail::FillRect(dev,(offsetX+x)*u,(offsetY+y)*u,w*u,h*u,c);};
        auto text=[&](ID3DXFont* f,const char* str,float x,float y,float w,float h,DWORD c,bool center=false){
            RECT r={LONG((offsetX+x)*u),LONG((offsetY+y)*u),LONG((offsetX+x+w)*u),LONG((offsetY+y+h)*u)};
            Text(f,nullptr,str,-1,&r,DT_SINGLELINE|DT_VCENTER|(center?DT_CENTER:DT_LEFT),c);
        };
        if(!embedded){
        // Classic moduri.ro sharp geometric M (supersampled texture, no MODURI.RO text) + [RO|EN] pill.
        const float bx=24.f, by=18.f, bs=38.f;
        if (auto* btex = detail::EnsureBrandMarkTex(dev))
        {
            struct TexVtx { float x, y, z, rhw; DWORD col; float u, v; };
            const float x0 = (offsetX + bx) * u - 0.5f, y0 = (offsetY+by) * u - 0.5f;
            const float x1 = x0 + bs * u, y1 = y0 + bs * u;
            TexVtx tv[4] = {
                { x0, y0, 0.f, 1.f, 0xFFFFFFFF, 0.f, 0.f },
                { x1, y0, 0.f, 1.f, 0xFFFFFFFF, 1.f, 0.f },
                { x0, y1, 0.f, 1.f, 0xFFFFFFFF, 0.f, 1.f },
                { x1, y1, 0.f, 1.f, 0xFFFFFFFF, 1.f, 1.f }
            };
            dev->SetTexture(0, btex);
            dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
            dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
            dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
            dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
            dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
            dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, tv, sizeof(tv[0]));
            detail::BeginFlat(dev);
        }
        for(int i=0;i<2;++i){
            const float sx=753.f+i*47.f;
            bool over=hit(sx,21,46,32),on=Romanian()==(i==0);
            if(on||over)PanelRect(dev,(offsetX+sx)*u,(offsetY+21)*u,46*u,32*u,6*u,on?Accent:0x20ffffff);
            text(smallFont,i?"EN":"RO",sx,21,46,32,on?ink:dim,true);
            if(over&&click)SetRomanian(i==0);
        }
        }
        DynamicModEntry dyn[16]{};
        int n=GetDynamicMods(dyn,16);
        // Keep private tools discoverable for close/isOpen, but out of player navigation.
        auto privateTool=[](const DynamicModEntry& e){
            return e.info && e.info->id && !_stricmp(e.info->id,"camhack");
        };
        if(auto manager=GetModModule(Tab::ModManager)){
            using Remember=void(__cdecl*)(int,const char*,bool);
            auto remember=reinterpret_cast<Remember>(GetProcAddress(manager,"Moduri_RememberPage"));
            if(remember){
                // Pre-Graphics managers expect the previous Count for plugin pages.
                auto pluginPage=[&](){return GetProcAddress(manager,"Moduri_OpenGraphicsSettings") ? int(Tab::Count) : 14;};
                if(drawDist) remember(pluginPage(),"drawdist",false);
                else if(snow || current!=Tab::Count) remember(int(current),nullptr,snow);
                else for(int i=0;i<n;++i)
                    if(dyn[i].hMod==GetSelfModule() && dyn[i].info && !privateTool(dyn[i]))
                        remember(pluginPage(),dyn[i].info->id,false);
            }
        }
        enum Category { General,Interface,Vehicle,Map,Visuals,Player,Season,Categories };
        const char* names[]={"General","Interface","Vehicle","Map","Graphics","Player","Winter"};
        enum Kind{Builtin,Winter,DrawDist,Dynamic};
        struct Entry {Category group;Tab tab;const char* title;Kind kind;const DynamicModEntry* plugin;};
        Entry entries[40]={};
        int count=0;
        auto add=[&](Category g,Tab t,const char* title){
            if(IsTabAvailable(t,current))entries[count++]={g,t,title,Builtin,nullptr};
        };
        auto plugin=[&](Category g,const char* id){
            for(int i=0;i<n;++i){
                auto info=dyn[i].info;
                if(!info||!info->id||!info->openFn||privateTool(dyn[i]))continue;
                if(id && _stricmp(id,info->id))continue;
                bool used=false;
                for(int j=0;j<count;++j)if(entries[j].plugin==&dyn[i])used=true;
                if(!used)entries[count++]={g,Tab::Count,info->label,Dynamic,&dyn[i]};
            }
        };
        add(General,Tab::ModManager,"Mod commands");plugin(General,"autologin");
        add(General,Tab::FixesAntiAfk,"Fixes & Anti-AFK");add(General,Tab::Borderless,"Borderless");add(General,Tab::Overwatch,"Overwatch");add(General,Tab::LowFps,"Low FPS?");
        plugin(Interface,"chat");add(Interface,Tab::Hud,"Card HUD");plugin(Interface,"scoreboard");
        add(Interface,Tab::Dialogs,"Dialogs");add(Interface,Tab::DamageInformer,"Damage informer");
        add(Vehicle,Tab::Speedo,"Speedometer");plugin(Vehicle,"cruise");add(Vehicle,Tab::Fixes,"Police lights");add(Vehicle,Tab::Neon,"Neon lights");
        add(Map,Tab::Minimap,"Minimap (3D)");add(Map,Tab::Map,"Map (M)");
        add(Visuals,Tab::Graphics,"Quality");add(Visuals,Tab::Grass,"3D Grass");
        auto manager=GetModModule(Tab::ModManager);
        if(manager && GetProcAddress(manager,"Moduri_OpenDrawDistanceSettings") && GetModuleHandleA("SampFixes.asi"))
            entries[count++]={Visuals,Tab::Count,"Draw distance",DrawDist,nullptr};
        if(manager && GetProcAddress(manager,"Moduri_OpenSnowSettings"))
            entries[count++]={Season,Tab::Count,"Winter & snow",Winter,nullptr};
        plugin(Visuals,"hdacc");plugin(Player,nullptr);
        auto active=[&](const Entry& e){
            return e.kind==Winter?snow:e.kind==DrawDist?drawDist:e.plugin?e.plugin->hMod==GetSelfModule():
                !snow && !drawDist && e.tab==current;
        };
        int visible[Categories]={};
        int page=-1;
        for(int i=0;i<count;++i){
            ++visible[entries[i].group];
            if(active(entries[i]))page=i;
        }
        #include "MenuBrowser.inc"
        if(!icons.empty()){
            detail::BeginFlat(dev);
            dev->SetRenderState(D3DRS_SHADEMODE,D3DSHADE_GOURAUD);
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,UINT(icons.size()/3),icons.data(),sizeof(icons[0]));
        }
        bool back=false;
        Find::reset=false;
        if(!embedded){
            const bool canReset=page>=0 && current!=Tab::ModManager && current!=Tab::LowFps && current!=Tab::FixesAntiAfk;
            const char* backLabel=Label("ESC  Back to game");
            const char* saveLabel=Label("Saved automatically");
            std::string resetLabel;
            if(canReset){
                const char* modLabel=Label(entries[page].title);
                resetLabel=Romanian()
                    ?(std::string("Resetare setari ")+modLabel)
                    :(std::string("Reset ")+modLabel+" to defaults");
            }
            auto measure=[&](const char* s){
                RECT b{};
                Text(smallFont,nullptr,s,int(strlen(s)),&b,DT_CALCRECT|DT_SINGLELINE,0);
                return ceilf(float(b.right)/u);
            };
            constexpr float padX=24.f, gap=26.f;
            const float backW=measure(backLabel);
            const float resetW=canReset?measure(resetLabel.c_str()):0.f;
            const float saveW=measure(saveLabel);
            float footW=padX+backW+gap+(canReset?resetW+gap:0.f)+saveW+padX;
            footW=(std::min)(footW,888.f);

            // Docked bottom tab matching ChatWindow.h (rounded bottom corners only)
            PanelRectCorners(dev,offsetX*u,(offsetY+996.f)*u,footW*u,44.f*u,10.f*u,0xf2111217,6);
            detail::FillRect(dev,(offsetX+footW)*u,(offsetY+996.f)*u-1.f,(900.f-footW-12.f)*u,1.f,0x24ffffff);
            detail::FillRect(dev,offsetX*u,(offsetY+996.f)*u,1.f,34.f*u,0x24ffffff);
            detail::FillRect(dev,(offsetX+footW)*u-1.f,(offsetY+996.f)*u,1.f,34.f*u,0x24ffffff);
            detail::FillRect(dev,(offsetX+10.f)*u,(offsetY+1040.f)*u-1.f,(footW-20.f)*u,1.f,0x24ffffff);

            auto rawText=[&](const char* str,float x,float y,float w,float h,DWORD c){
                RECT r{LONG((offsetX+x)*u),LONG((offsetY+y)*u),LONG((offsetX+x+w)*u),LONG((offsetY+y+h)*u)};
                Text(smallFont,nullptr,str,int(strlen(str)),&r,DT_SINGLELINE|DT_VCENTER|DT_LEFT,c);
            };
            float fx=padX;
            back=hit(fx-10.f,996.f,backW+20.f,44.f);
            rawText(backLabel,fx,996.f,backW+4.f,44.f,back?Accent:0xffd0d5df);
            fx+=backW+gap;
            if(canReset){
                const bool hover=hit(fx-10.f,996.f,resetW+20.f,44.f);
                rawText(resetLabel.c_str(),fx,996.f,resetW+4.f,44.f,hover?Accent:0xffd0d5df);
                Find::reset=hover&&click;
                fx+=resetW+gap;
            }
            rawText(saveLabel,fx,996.f,saveW+4.f,44.f,dim);
        }
        if(ownDefer){FlushDeferredText();DeferTextEnabled()=false;}
        if(back&&click){close();return true;}
        if(target<0 || target==page)return false;
        const auto& e=entries[target];
        if(e.kind==Winter||e.kind==DrawDist){
            auto open=reinterpret_cast<void(*)(float,float)>(GetProcAddress(manager,e.kind==Winter?"Moduri_OpenSnowSettings":"Moduri_OpenDrawDistanceSettings"));
            if(open){
                HWND w=Find::window();
                if(w)SetPropW(w,L"Moduri.Menu.Switching.1",reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(1)));
                close();open(-1,-1);
                if(w)RemovePropW(w,L"Moduri.Menu.Switching.1");
                return true;
            }
            return false;
        }
        if(e.plugin)return SwitchToDynamic(e.plugin,close,-1,-1);
        return SwitchTo(e.tab,(snow||drawDist)?Tab::Count:current,close,-1,-1);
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
        const char*& ioHoveredTip, float& ioHoveredTipCy,
        float railOffsetX = 0.0f)
    {
        return Sidebar(pDevice,pFont,pSmallFont,currentMod,mouseX,mouseY,uiClicked,scale,closeCurrent,false,railOffsetX);
    }
}

#include "MenuRows.h"
