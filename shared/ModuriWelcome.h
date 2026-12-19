#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <cstring>
#include <string>
#include <vector>
#include "SampUtils.h"

namespace ModuriWelcome
{
    namespace detail
    {
        struct DynamicModInfoAbi1
        {
            int         abiVersion;
            const char* id;
            const char* label;
            const char* shortLabel;
            bool        isSecondary;
            void (__cdecl* openFn)(float, float);
            void (__cdecl* closeFn)();
            bool (__cdecl* isOpenFn)();
            void* drawIconFn;
        };

        inline bool EqualsI(const char* a, const char* b)
        {
            return a && b && _stricmp(a, b) == 0;
        }

        inline bool IsHiddenWelcomeId(const char* id)
        {
            return EqualsI(id, "camhack") || EqualsI(id, "overwatch");
        }
    }

    inline std::string GetModuleDir()
    {
        char modPath[MAX_PATH] = { 0 };
        HMODULE hSelf = NULL;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&GetModuleDir), &hSelf);
        if (hSelf && GetModuleFileNameA(hSelf, modPath, MAX_PATH))
        {
            char* slash = strrchr(modPath, '\\');
            if (slash)
            {
                *(slash + 1) = '\0';
                return std::string(modPath);
            }
        }
        return "";
    }

    inline bool IsTipEnabled(const char* currentIniPath = nullptr)
    {
        const std::string modDir = GetModuleDir();
        if (!modDir.empty())
        {
            std::string ini1 = modDir + "moduri.ini";
            if (GetFileAttributesA(ini1.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                int val = GetPrivateProfileIntA("General", "ShowChatTip", -1, ini1.c_str());
                if (val != -1) return val != 0;
            }

            std::string parentIni = modDir + "..\\moduri.ini";
            if (GetFileAttributesA(parentIni.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                int val = GetPrivateProfileIntA("General", "ShowChatTip", -1, parentIni.c_str());
                if (val != -1) return val != 0;
            }
        }

        if (currentIniPath && currentIniPath[0] != '\0')
        {
            if (GetFileAttributesA(currentIniPath) != INVALID_FILE_ATTRIBUTES)
            {
                int val = GetPrivateProfileIntA("General", "ShowChatTip", -1, currentIniPath);
                if (val == -1)
                    val = GetPrivateProfileIntA("Settings", "ShowChatTip", 1, currentIniPath);
                return val != 0;
            }
        }

        return true;
    }

    inline void SetTipEnabled(bool enabled, const char* currentIniPath = nullptr)
    {
        const char* valStr = enabled ? "1" : "0";

        if (currentIniPath && currentIniPath[0] != '\0')
        {
            WritePrivateProfileStringA("General", "ShowChatTip", valStr, currentIniPath);
            WritePrivateProfileStringA("Settings", "ShowChatTip", valStr, currentIniPath);
        }

        const std::string modDir = GetModuleDir();
        if (!modDir.empty())
        {
            std::string ini1 = modDir + "moduri.ini";
            WritePrivateProfileStringA("General", "ShowChatTip", valStr, ini1.c_str());

            std::string parentIni = modDir + "..\\moduri.ini";
            WritePrivateProfileStringA("General", "ShowChatTip", valStr, parentIni.c_str());
        }
    }

    inline bool IsDone()
    {
        char envBuf[4] = { 0 };
        return GetEnvironmentVariableA("MODURI_WELCOME_SENT", envBuf, sizeof(envBuf)) > 0;
    }

    inline bool Update(const char* currentIniPath = nullptr)
    {
        // 1. Process-wide session flag: if already sent this session, nothing to do
        char envBuf[4] = { 0 };
        if (GetEnvironmentVariableA("MODURI_WELCOME_SENT", envBuf, sizeof(envBuf)) > 0)
            return true;

        // 2. Check if SA-MP is available
        if (!SampUtils::IsSampAvailable())
            return false;

        // 3. Check if player ped is spawned in game
        typedef void* (__cdecl* tFindPlayerPed)(int);
        tFindPlayerPed pFindPlayerPed = reinterpret_cast<tFindPlayerPed>(0x56E210);
        if (!pFindPlayerPed || !pFindPlayerPed(0))
            return false;

        static DWORD s_readyTick = 0;
        const DWORD now = GetTickCount();

        // 4. Do not show while typing in chat, in a dialog (e.g. login dialog), or console
        if (SampUtils::IsInputActive())
        {
            s_readyTick = 0;
            return false;
        }

        // 5. Require a 3-second grace period after player spawn and dialog close
        if (s_readyTick == 0)
        {
            s_readyTick = now;
            return false;
        }

        if (now - s_readyTick < 3000)
            return false;

        // 6. Check if enabled in ini
        if (!IsTipEnabled(currentIniPath))
        {
            SetEnvironmentVariableA("MODURI_WELCOME_SENT", "1");
            return true;
        }

        // 7. List installed built-in mods + dynamically discovered Moduri_GetModInfo mods
        struct WelcomeMod { const char* dllA; const char* dllB; const char* label; };
        const WelcomeMod knownMods[] = {
            { "CardHUD.asi",           "CardHUD",           "HUD" },
            { "DefinitiveMinimap.asi", "DefinitiveMinimap", "minimap" },
            { "MapaPeM.asi",           "MapaPeM",           "mapa pe M" },
            { "Dialogs.asi",           "Dialogs",           "dialoguri" },
            { "Speedometer.asi",       "Speedometer",       "speedo" },
            { "AutoLogin.asi",         "AutoLogin",         "autologin" },
            { "PoliceLights.asi",      "SampFixes.asi",     "police lights" },
            { "EnhancedGrass.asi",     "EnhancedGrass",     "iarba 3D" },
            { "Neon.asi",              "Neon",              "neon" },
            { "Borderless.asi",        "Borderless",        "borderless" },
            { "ModManager.asi",        "ModManager",        "comenzi" },
            { "DamageInformer.asi",    "DamageInformer",    "dmg info" },
            { "CruiseControl.asi",     "CruiseControl",     "cruise" },
            { "Scoreboard.asi",        "Scoreboard",        "TAB" }
        };

        std::vector<std::string> installed;
        std::vector<HMODULE> seenModules;
        auto addLabelUnique = [&](const char* lbl) {
            if (!lbl || !lbl[0]) return;
            for (const auto& existing : installed)
            {
                if (_stricmp(existing.c_str(), lbl) == 0)
                    return;
            }
            installed.emplace_back(lbl);
        };

        for (const auto& km : knownMods)
        {
            HMODULE h = GetModuleHandleA(km.dllA);
            if (!h) h = GetModuleHandleA(km.dllB);
            if (h)
            {
                seenModules.push_back(h);
                addLabelUnique(km.label);
            }
        }

        // Auto-discover any future Moduri_GetModInfo .asi mods without needing recompiles
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
        if (snap != INVALID_HANDLE_VALUE)
        {
            MODULEENTRY32 me{};
            me.dwSize = sizeof(me);
            if (Module32First(snap, &me))
            {
                do
                {
                    HMODULE h = me.hModule;
                    bool already = false;
                    for (HMODULE sm : seenModules)
                    {
                        if (sm == h) { already = true; break; }
                    }
                    if (already) continue;

                    using GetModInfoFn = const detail::DynamicModInfoAbi1* (__cdecl*)();
                    auto fn = reinterpret_cast<GetModInfoFn>(GetProcAddress(h, "Moduri_GetModInfo"));
                    if (!fn) continue;
                    const auto* info = fn();
                    if (!info || info->abiVersion != 1 || info->isSecondary || detail::IsHiddenWelcomeId(info->id))
                        continue;

                    const char* lbl = (info->shortLabel && info->shortLabel[0]) ? info->shortLabel : info->label;
                    seenModules.push_back(h);
                    addLabelUnique(lbl);
                } while (Module32Next(snap, &me));
            }
            CloseHandle(snap);
        }

        std::string msg = "{8B5CF6}[moduri.ro] {FFFFFF}Foloseste {A78BFA}/mods {FFFFFF}pentru setari";
        if (!installed.empty())
        {
            msg += ": ";
            constexpr size_t MAX_SAMP_CHAT = 140; // Safe margin under SA-MP's 144-byte limit
            for (size_t i = 0; i < installed.size(); ++i)
            {
                std::string piece = (i > 0 ? ", " : "") + installed[i];
                const bool hasMore = (i + 1 < installed.size());
                const size_t reserveForEtc = hasMore ? 5 : 0; // " etc."
                if (msg.size() + piece.size() + reserveForEtc > MAX_SAMP_CHAT)
                {
                    if (i > 0) msg += " etc.";
                    break;
                }
                msg += piece;
            }
        }
        else
        {
            msg += " moduri";
        }

        if (SampUtils::AddChatMessage(msg.c_str()))
        {
            SetEnvironmentVariableA("MODURI_WELCOME_SENT", "1");
            return true;
        }

        return false;
    }
}
