#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>

// ============================================================================
// weather_time.asi by moduri.ro
// Clean multi-version SA-MP /sett & /setw plugin:
//   - Defaults to weather=-1, time=-1 (server weather & time untouched)
//   - /sett <0-23 | off>  (configurable via cmd_time in weather_time.ini)
//   - /setw <0-255 | off> (configurable via cmd_weather in weather_time.ini)
// Supports SA-MP 0.3.7-R1, R2, R3, R3-1, R4, R4-2, R5-1, and 0.3.DL-R1.
// ============================================================================

namespace
{
    HMODULE g_hSelf = nullptr;
    HANDLE  g_hInitThread = nullptr;
    volatile LONG g_bShuttingDown = 0;

    char g_iniPath[MAX_PATH] = {};
    char g_cmdWeather[32] = "setw";
    char g_cmdTime[32]    = "sett";

    int g_lockedWeather = -1; // -1 = server default
    int g_lockedTime    = -1; // -1 = server default

    bool  g_cmdsRegistered = false;
    void* g_origFrameTarget = nullptr;

    enum class SampVersion { Unknown, R1, R2, R3, R4, R5, DL };

    SampVersion GetSampVersion(HMODULE hSamp)
    {
        if (!hSamp) return SampVersion::Unknown;
        const uint8_t* base = reinterpret_cast<const uint8_t*>(hSamp);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return SampVersion::Unknown;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return SampVersion::Unknown;

        switch (nt->OptionalHeader.AddressOfEntryPoint)
        {
        case 0x31DF13: return SampVersion::R1;
        case 0x3195DD: return SampVersion::R2;
        case 0xCC490:
        case 0xCC4D0:  return SampVersion::R3;
        case 0xCBCB0:
        case 0xCBCD0:  return SampVersion::R4;
        case 0xCBC90:  return SampVersion::R5;
        case 0xFDB60:  return SampVersion::DL;
        default:       return SampVersion::Unknown;
        }
    }

    typedef void(__cdecl* CMDPROC)(const char*);

    bool RegisterSampCommand(const char* cmdName, CMDPROC fn)
    {
        HMODULE hSamp = GetModuleHandleA("samp.dll");
        if (!hSamp || !cmdName || !cmdName[0] || !fn) return false;

        uintptr_t inputPtrOff = 0;
        uintptr_t addCmdOff   = 0;
        switch (GetSampVersion(hSamp))
        {
        case SampVersion::R1: inputPtrOff = 0x21A0E8; addCmdOff = 0x65AD0; break;
        case SampVersion::R2: inputPtrOff = 0x21A0F0; addCmdOff = 0x65BA0; break;
        case SampVersion::R3: inputPtrOff = 0x26E8CC; addCmdOff = 0x69000; break;
        case SampVersion::R4: inputPtrOff = 0x26EA0C; addCmdOff = 0x69730; break;
        case SampVersion::R5: inputPtrOff = 0x26EB84; addCmdOff = 0x69770; break;
        case SampVersion::DL: inputPtrOff = 0x2ACA14; addCmdOff = 0x691B0; break;
        default: return false;
        }

        __try
        {
            void** ppInput = reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(hSamp) + inputPtrOff);
            if (!ppInput || !*ppInput) return false;

            typedef void(__thiscall* tAddCmd)(void*, const char*, CMDPROC);
            reinterpret_cast<tAddCmd>(reinterpret_cast<uintptr_t>(hSamp) + addCmdOff)(*ppInput, cmdName, fn);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    void AddChatMessage(const char* msg, DWORD color = 0xFFFFFFFF)
    {
        HMODULE hSamp = GetModuleHandleA("samp.dll");
        if (!hSamp || !msg || !msg[0]) return;

        uintptr_t chatPtrOff = 0;
        uintptr_t addMsgOff  = 0;
        switch (GetSampVersion(hSamp))
        {
        case SampVersion::R1: chatPtrOff = 0x21A0E4; addMsgOff = 0x645A0; break;
        case SampVersion::R2: chatPtrOff = 0x21A0EC; addMsgOff = 0x64670; break;
        case SampVersion::R3: chatPtrOff = 0x26E8C8; addMsgOff = 0x679F0; break;
        case SampVersion::R4: chatPtrOff = 0x26EA08; addMsgOff = 0x68130; break;
        case SampVersion::R5: chatPtrOff = 0x26EB80; addMsgOff = 0x68170; break;
        case SampVersion::DL: chatPtrOff = 0x2ACA10; addMsgOff = 0x67B50; break;
        default: return;
        }

        __try
        {
            void** ppChat = reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(hSamp) + chatPtrOff);
            if (!ppChat || !*ppChat) return;

            char safeBuf[145];
            if (strlen(msg) > 144)
            {
                strncpy_s(safeBuf, msg, 144);
                safeBuf[144] = '\0';
                msg = safeBuf;
            }
            typedef void(__thiscall* tAddMsg)(void*, DWORD, const char*);
            reinterpret_cast<tAddMsg>(reinterpret_cast<uintptr_t>(hSamp) + addMsgOff)(*ppChat, color, msg);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }

    void InitPathsAndLoadConfig()
    {
        char modPath[MAX_PATH] = {};
        if (GetModuleFileNameA(g_hSelf, modPath, MAX_PATH))
        {
            char* slash = strrchr(modPath, '\\');
            if (slash) *(slash + 1) = '\0';
            snprintf(g_iniPath, sizeof(g_iniPath), "%sweather_time.ini", modPath);
        }
        else
        {
            strcpy_s(g_iniPath, "weather_time.ini");
        }

        int w = GetPrivateProfileIntA("config", "weather", -1, g_iniPath);
        int t = GetPrivateProfileIntA("config", "time", -1, g_iniPath);
        g_lockedWeather = (w >= 0 && w <= 255) ? w : -1;
        g_lockedTime    = (t >= 0 && t <= 23)  ? t : -1;

        char buf[32] = {};
        if (GetPrivateProfileStringA("config", "cmd_weather", "setw", buf, sizeof(buf), g_iniPath) > 0 && buf[0] != '\0')
            strncpy_s(g_cmdWeather, buf, _TRUNCATE);
        if (GetPrivateProfileStringA("config", "cmd_time", "sett", buf, sizeof(buf), g_iniPath) > 0 && buf[0] != '\0')
            strncpy_s(g_cmdTime, buf, _TRUNCATE);
    }

    void SaveConfig()
    {
        char buf[32];
        snprintf(buf, sizeof(buf), "%d", g_lockedWeather);
        WritePrivateProfileStringA("config", "weather", buf, g_iniPath);
        snprintf(buf, sizeof(buf), "%d", g_lockedTime);
        WritePrivateProfileStringA("config", "time", buf, g_iniPath);
        WritePrivateProfileStringA("config", "cmd_weather", g_cmdWeather, g_iniPath);
        WritePrivateProfileStringA("config", "cmd_time", g_cmdTime, g_iniPath);
    }

    std::string TrimArg(const char* raw)
    {
        if (!raw) return "";
        std::string s(raw);
        while (!s.empty() && isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
        while (!s.empty() && isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        return s;
    }

    bool IsOffArg(const std::string& s)
    {
        std::string lo = s;
        for (char& c : lo) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        return lo == "off" || lo == "reset" || lo == "auto" || lo == "server" || lo == "-1";
    }

    void ApplyWeather(int id)
    {
        if (id >= 0 && id <= 255)
        {
            *reinterpret_cast<int16_t*>(0x00C81318) = static_cast<int16_t>(id); // CWeather::ForcedWeatherType
            *reinterpret_cast<int16_t*>(0x00C8131C) = static_cast<int16_t>(id); // CWeather::NewWeatherType
            *reinterpret_cast<int16_t*>(0x00C81320) = static_cast<int16_t>(id); // CWeather::OldWeatherType
            *reinterpret_cast<float*>(0x00C8130C)   = 0.0f;                     // CWeather::InterpolationValue
        }
        else
        {
            *reinterpret_cast<int16_t*>(0x00C81318) = -1; // Release forced weather back to server/game
        }
    }

    void ApplyTime(int hour)
    {
        if (hour >= 0 && hour <= 23)
        {
            *reinterpret_cast<uint8_t*>(0x00B70153)  = static_cast<uint8_t>(hour); // CClock::ms_nGameClockHours
            *reinterpret_cast<uint8_t*>(0x00B70152)  = 0;                          // CClock::ms_nGameClockMinutes
            *reinterpret_cast<uint16_t*>(0x00B70150) = 0;                          // CClock::ms_nGameClockSeconds
        }
    }

    void __cdecl CmdSetWeather(const char* param)
    {
        std::string arg = TrimArg(param);
        char msg[144];
        if (arg.empty())
        {
            if (g_lockedWeather >= 0)
                snprintf(msg, sizeof(msg), "{8B5CF6}[moduri.ro] {FFFFFF}Weather: {A78BFA}%d {FFFFFF}| /%s <0-45 | off>", g_lockedWeather, g_cmdWeather);
            else
                snprintf(msg, sizeof(msg), "{8B5CF6}[moduri.ro] {FFFFFF}Weather: {22C55E}Server {FFFFFF}| /%s <0-45 | off>", g_cmdWeather);
            AddChatMessage(msg);
            return;
        }

        if (IsOffArg(arg))
        {
            g_lockedWeather = -1;
            ApplyWeather(-1);
            SaveConfig();
            AddChatMessage("{8B5CF6}[moduri.ro] {FFFFFF}Weather reset to {22C55E}server default{FFFFFF}.");
            return;
        }

        char* endPtr = nullptr;
        long val = strtol(arg.c_str(), &endPtr, 10);
        if (!endPtr || *endPtr != '\0' || val < 0 || val > 255)
        {
            snprintf(msg, sizeof(msg), "{8B5CF6}[moduri.ro] {FFFFFF}Usage: /%s <0-45 | off>", g_cmdWeather);
            AddChatMessage(msg);
            return;
        }

        const bool wasDefault = (g_lockedWeather < 0);
        g_lockedWeather = static_cast<int>(val);
        ApplyWeather(g_lockedWeather);
        SaveConfig();
        snprintf(msg, sizeof(msg), "{8B5CF6}[moduri.ro] {FFFFFF}Weather set to {A78BFA}%d{FFFFFF}. Use /%s off to reset.", g_lockedWeather, g_cmdWeather);
        AddChatMessage(msg);
        if (wasDefault)
        {
            snprintf(msg, sizeof(msg), "{8B5CF6}[moduri.ro] {FFFFFF}From now on, the game will start with weather {A78BFA}%d{FFFFFF}.", g_lockedWeather);
            AddChatMessage(msg);
        }
    }

    void __cdecl CmdSetTime(const char* param)
    {
        std::string arg = TrimArg(param);
        char msg[144];
        if (arg.empty())
        {
            if (g_lockedTime >= 0)
                snprintf(msg, sizeof(msg), "{8B5CF6}[moduri.ro] {FFFFFF}Time: {A78BFA}%02d:00 {FFFFFF}| /%s <0-23 | off>", g_lockedTime, g_cmdTime);
            else
                snprintf(msg, sizeof(msg), "{8B5CF6}[moduri.ro] {FFFFFF}Time: {22C55E}Server {FFFFFF}| /%s <0-23 | off>", g_cmdTime);
            AddChatMessage(msg);
            return;
        }

        if (IsOffArg(arg))
        {
            g_lockedTime = -1;
            SaveConfig();
            AddChatMessage("{8B5CF6}[moduri.ro] {FFFFFF}Time reset to {22C55E}server default{FFFFFF}.");
            return;
        }

        char* endPtr = nullptr;
        long val = strtol(arg.c_str(), &endPtr, 10);
        if (!endPtr || *endPtr != '\0' || val < 0 || val > 23)
        {
            snprintf(msg, sizeof(msg), "{8B5CF6}[moduri.ro] {FFFFFF}Usage: /%s <0-23 | off>", g_cmdTime);
            AddChatMessage(msg);
            return;
        }

        const bool wasDefault = (g_lockedTime < 0);
        g_lockedTime = static_cast<int>(val);
        ApplyTime(g_lockedTime);
        SaveConfig();
        snprintf(msg, sizeof(msg), "{8B5CF6}[moduri.ro] {FFFFFF}Time set to {A78BFA}%02d:00{FFFFFF}. Use /%s off to reset.", g_lockedTime, g_cmdTime);
        AddChatMessage(msg);
        if (wasDefault)
        {
            snprintf(msg, sizeof(msg), "{8B5CF6}[moduri.ro] {FFFFFF}From now on, the game will start at {A78BFA}%02d:00{FFFFFF}.", g_lockedTime);
            AddChatMessage(msg);
        }
    }

    void __cdecl Hook_OnFrame()
    {
        if (g_origFrameTarget)
            reinterpret_cast<void(__cdecl*)()>(g_origFrameTarget)();

        if (!g_cmdsRegistered)
        {
            if (RegisterSampCommand(g_cmdWeather, CmdSetWeather))
            {
                RegisterSampCommand(g_cmdTime, CmdSetTime);
                g_cmdsRegistered = true;
            }
        }

        if (g_lockedWeather >= 0)
            ApplyWeather(g_lockedWeather);
        if (g_lockedTime >= 0)
            ApplyTime(g_lockedTime);
    }

    bool HookCall(void* callSite, void* newTarget, void** outOrigTarget)
    {
        HANDLE hMutex = CreateMutexA(nullptr, FALSE, "Local\\ModuriAsiHookMutex");
        if (hMutex) WaitForSingleObject(hMutex, 5000);

        bool ok = false;
        uint8_t* p = reinterpret_cast<uint8_t*>(callSite);
        DWORD oldProt = 0;
        if (p[0] == 0xE8 && VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt))
        {
            int32_t oldDisp = *reinterpret_cast<int32_t*>(p + 1);
            if (outOrigTarget)
                *outOrigTarget = p + 5 + oldDisp;
            *reinterpret_cast<int32_t*>(p + 1) = static_cast<int32_t>(reinterpret_cast<uint8_t*>(newTarget) - (p + 5));
            FlushInstructionCache(GetCurrentProcess(), p, 5);
            VirtualProtect(p, 5, oldProt, &oldProt);
            ok = true;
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
        for (int i = 0; i < 600 && !g_bShuttingDown; ++i)
        {
            if (GetModuleHandleA("samp.dll")) break;
            Sleep(50);
        }
        if (g_bShuttingDown || !GetModuleHandleA("samp.dll"))
            return 0;

        Sleep(150);
        if (g_bShuttingDown) return 0;

        HookCall(reinterpret_cast<void*>(0x0053EBA2), &Hook_OnFrame, &g_origFrameTarget);
        return 0;
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hSelf = hModule;
        DisableThreadLibraryCalls(hModule);
        InitPathsAndLoadConfig();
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
