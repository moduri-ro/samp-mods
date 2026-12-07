#pragma once
#include <windows.h>
#include <string>
#include "SampUtils.h"

namespace ModuriWelcome
{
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
            // 1. Check moduri.ini in current folder
            std::string ini1 = modDir + "moduri.ini";
            if (GetFileAttributesA(ini1.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                int val = GetPrivateProfileIntA("General", "ShowChatTip", -1, ini1.c_str());
                if (val != -1) return val != 0;
            }

            // 2. Check moduri.ini in parent folder (e.g. modloader\ASI mods (by moduri.ro)\moduri.ini)
            std::string parentIni = modDir + "..\\moduri.ini";
            if (GetFileAttributesA(parentIni.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                int val = GetPrivateProfileIntA("General", "ShowChatTip", -1, parentIni.c_str());
                if (val != -1) return val != 0;
            }
        }

        // 3. Check current mod's ini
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

        return true; // Default ON
    }

    inline void SetTipEnabled(bool enabled, const char* currentIniPath = nullptr)
    {
        const char* valStr = enabled ? "1" : "0";

        // 1. Save to current mod's ini
        if (currentIniPath && currentIniPath[0] != '\0')
        {
            WritePrivateProfileStringA("General", "ShowChatTip", valStr, currentIniPath);
            WritePrivateProfileStringA("Settings", "ShowChatTip", valStr, currentIniPath);
        }

        // 2. Save to moduri.ini in current and parent directory so all other installed mods stay in sync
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
        static bool s_done = false;
        if (s_done)
            return true;
        char envBuf[4] = { 0 };
        if (GetEnvironmentVariableA("MODURI_WELCOME_SENT", envBuf, sizeof(envBuf)) > 0)
        {
            s_done = true;
            return true;
        }
        return false;
    }

    inline bool Update(const char* currentIniPath = nullptr)
    {
        // 1. Process-wide session flag: if already sent this session, nothing to do
        if (IsDone())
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

        // 7. Dynamically list only installed mods, strictly under SA-MP's 144-byte chat limit
        struct WelcomeMod { const char* dllA; const char* dllB; const char* label; };
        const WelcomeMod knownMods[] = {
            { "CardHUD.asi",           "CardHUD",           "HUD" },
            { "DefinitiveMinimap.asi", "DefinitiveMinimap", "minimap" },
            { "MapaPeM.asi",           "MapaPeM",           "mapa pe M" },
            { "Dialogs.asi",           "Dialogs",           "dialoguri" },
            { "Speedometer.asi",       "Speedometer",       "speedo" },
            { "PoliceLights.asi",      "PoliceLights",      "police lights" },
            { "EnhancedGrass.asi",     "EnhancedGrass",     "iarba 3D" },
            { "Neon.asi",              "Neon",              "neon" },
            { "Borderless.asi",        "Borderless",        "borderless" },
            { "ModManager.asi",        "ModManager",        "comenzi" },
            { "DamageInformer.asi",    "DamageInformer",    "dmg info" }
        };

        const char* installed[16] = { nullptr };
        int installedCount = 0;
        for (const auto& km : knownMods)
        {
            if (GetModuleHandleA(km.dllA) != NULL || GetModuleHandleA(km.dllB) != NULL)
                installed[installedCount++] = km.label;
        }

        std::string msg = "{8B5CF6}[moduri.ro] {FFFFFF}Foloseste {A78BFA}/mods {FFFFFF}pentru setari";
        if (installedCount > 0)
        {
            msg += ": ";
            constexpr size_t MAX_SAMP_CHAT = 140; // Safe margin under SA-MP's 144-byte limit
            for (int i = 0; i < installedCount; ++i)
            {
                std::string piece = (i > 0 ? ", " : "") + std::string(installed[i]);
                const bool hasMore = (i + 1 < installedCount);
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
