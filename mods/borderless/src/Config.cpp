#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "Config.h"
#include <algorithm>
#include <cstdio>

namespace
{
    int  g_mode           = 1; // 1 = Borderless Fullscreen
    int  g_startupMode    = -1;
    int  g_monitorIndex   = 0;
    int  g_windowedPreset = 0; // 0 = 1600x900, 1 = 1920x1080, 2 = 2560x1440
    bool g_unlockFps      = true;
    bool g_tabGuard       = true;
    bool g_altEnterHotkey = true;
    bool g_taskbarFix     = true;

    std::string g_moduleDir;
    std::string g_iniPath;

    void DetectPaths()
    {
        if (!g_iniPath.empty())
            return;

        char dllPath[MAX_PATH] = { 0 };
        HMODULE hSelf = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(&DetectPaths), &hSelf) && hSelf)
        {
            GetModuleFileNameA(hSelf, dllPath, MAX_PATH);
            char* slash = strrchr(dllPath, '\\');
            if (slash) *(slash + 1) = '\0';
            g_moduleDir = dllPath;
        }
        else
        {
            GetModuleFileNameA(NULL, dllPath, MAX_PATH);
            char* slash = strrchr(dllPath, '\\');
            if (slash) *(slash + 1) = '\0';
            g_moduleDir = dllPath;
        }
        g_iniPath = g_moduleDir + "Borderless.ini";
    }
}

void Config::Load()
{
    DetectPaths();
    const char* p = g_iniPath.c_str();

    const bool exists = (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES);
    g_mode           = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "Mode", 1, p)), 0, 2);
    g_monitorIndex   = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "Monitor", 0, p)), 0, 15);
    g_windowedPreset = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "WindowedSize", 0, p)), 0, 2);
    g_unlockFps      = GetPrivateProfileIntA("Settings", "UnlockFps", 1, p) != 0;
    g_tabGuard       = true;
    g_altEnterHotkey = GetPrivateProfileIntA("Settings", "AltEnterHotkey", 1, p) != 0;
    g_taskbarFix     = true;

    if (g_startupMode < 0)
        g_startupMode = g_mode;

    if (!exists) {
        if (FILE* f = fopen(p, "w")) {
            fputs(
                "[Settings]\n"
                "; Display mode: 0 = Exclusive Fullscreen, 1 = Borderless Fullscreen (default), 2 = Windowed\n"
                "Mode=1\n"
                "; Target monitor index (0 = primary monitor, 1 = second monitor, etc.)\n"
                "Monitor=0\n"
                "; Windowed mode size preset: 0 = 1600x900, 1 = 1920x1080, 2 = 2560x1440\n"
                "WindowedSize=0\n"
                "; Unlock GTA SA's frame limiter delay (1 = unlocked FPS, 0 = stock delay)\n"
                "UnlockFps=1\n"
                "; Toggle Borderless <-> Windowed with Alt+Enter (1 = enabled, 0 = disabled)\n"
                "AltEnterHotkey=1\n",
                f);
            fclose(f);
        }
        Save();
    }
}

void Config::Save()
{
    DetectPaths();
    const char* p = g_iniPath.c_str();
    char buf[32];

    sprintf_s(buf, "%d", g_mode);
    WritePrivateProfileStringA("Settings", "Mode", buf, p);

    sprintf_s(buf, "%d", g_monitorIndex);
    WritePrivateProfileStringA("Settings", "Monitor", buf, p);

    sprintf_s(buf, "%d", g_windowedPreset);
    WritePrivateProfileStringA("Settings", "WindowedSize", buf, p);

    WritePrivateProfileStringA("Settings", "UnlockFps",      g_unlockFps      ? "1" : "0", p);
    WritePrivateProfileStringA("Settings", "AltEnterHotkey", g_altEnterHotkey ? "1" : "0", p);
}

void Config::ResetToDefaults()
{
    g_mode           = 1;
    g_monitorIndex   = 0;
    g_windowedPreset = 0;
    g_unlockFps      = true;
    g_tabGuard       = true;
    g_altEnterHotkey = true;
    g_taskbarFix     = true;
    Save();
}

int  Config::GetMode() { return g_mode; }
void Config::SetMode(int mode) { g_mode = std::clamp(mode, 0, 2); }
int  Config::GetStartupMode() { return (g_startupMode < 0) ? g_mode : g_startupMode; }

int  Config::GetMonitorIndex() { return g_monitorIndex; }
void Config::SetMonitorIndex(int idx) { g_monitorIndex = std::clamp(idx, 0, 15); }

int  Config::GetWindowedPreset() { return g_windowedPreset; }
void Config::SetWindowedPreset(int preset) { g_windowedPreset = std::clamp(preset, 0, 2); }

void Config::GetWindowedSize(int& outW, int& outH)
{
    if (g_windowedPreset == 2)      { outW = 2560; outH = 1440; }
    else if (g_windowedPreset == 1) { outW = 1920; outH = 1080; }
    else                            { outW = 1600; outH = 900; }
}

bool Config::GetUnlockFps() { return g_unlockFps; }
void Config::SetUnlockFps(bool v) { g_unlockFps = v; }

bool Config::GetTabGuard() { return g_tabGuard; }
void Config::SetTabGuard(bool v) { g_tabGuard = v; }

bool Config::GetAltEnterHotkey() { return g_altEnterHotkey; }
void Config::SetAltEnterHotkey(bool v) { g_altEnterHotkey = v; }

bool Config::GetTaskbarFix() { return g_taskbarFix; }
void Config::SetTaskbarFix(bool v) { g_taskbarFix = v; }

const std::string& Config::GetIniPath() { DetectPaths(); return g_iniPath; }
const std::string& Config::GetModuleDir() { DetectPaths(); return g_moduleDir; }
