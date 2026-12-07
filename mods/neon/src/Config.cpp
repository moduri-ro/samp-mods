#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include "Config.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
    char  g_moduleDir[MAX_PATH] = {};
    char  g_iniPath[MAX_PATH]   = {};
    bool  g_pathsInit           = false;

    bool  g_enabled             = true;
    int   g_glowStyle           = 0;      // 0 = Undercar, 1 = Side Tubes, 2 = 4-Side
    bool  g_hotCore             = false;
    bool  g_daytimeDimming      = true;
    bool  g_breathingPulse      = false;
    bool  g_rimBounce           = false;
    int   g_colorMode           = 0;      // 0 = Modern LED, 1 = Vanilla RGB
    float g_brightness          = 1.00f;
    float g_widthSpread         = 1.20f;
    float g_lengthSpread        = 0.88f;
    float g_coreIntensity       = 0.35f;
    float g_projectionDepth     = 2.60f;
    bool  g_enableLog           = false;

    void EnsurePaths()
    {
        if (g_pathsInit)
            return;
        g_pathsInit = true;

        HMODULE hSelf = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(&Config::Load), &hSelf) && hSelf)
        {
            char path[MAX_PATH] = {};
            if (GetModuleFileNameA(hSelf, path, MAX_PATH))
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
        }
        if (g_moduleDir[0] == '\0')
            strcpy_s(g_moduleDir, ".");

        snprintf(g_iniPath, sizeof(g_iniPath), "%s\\Neon.ini", g_moduleDir);
    }

    float ReadFloat(const char* sec, const char* key, float defVal)
    {
        char buf[64] = {};
        char defBuf[64] = {};
        snprintf(defBuf, sizeof(defBuf), "%.3f", defVal);
        GetPrivateProfileStringA(sec, key, defBuf, buf, sizeof(buf), g_iniPath);
        return static_cast<float>(atof(buf));
    }
}

const char* Config::GetModuleDir() { EnsurePaths(); return g_moduleDir; }
const char* Config::GetIniPath()   { EnsurePaths(); return g_iniPath; }

void Config::Load()
{
    EnsurePaths();
    if (GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES)
    {
        Save();
        return;
    }

    g_enabled         = GetPrivateProfileIntA("Neon", "Enabled", 1, g_iniPath) != 0;
    g_glowStyle       = std::clamp(static_cast<int>(GetPrivateProfileIntA("Neon", "GlowStyle", 0, g_iniPath)), 0, 2);
    g_hotCore         = GetPrivateProfileIntA("Neon", "HotCore", 0, g_iniPath) != 0;
    g_daytimeDimming  = GetPrivateProfileIntA("Neon", "DaytimeDimming", 1, g_iniPath) != 0;
    g_breathingPulse  = GetPrivateProfileIntA("Neon", "BreathingPulse", 0, g_iniPath) != 0;
    g_rimBounce       = GetPrivateProfileIntA("Neon", "RimBounce", 0, g_iniPath) != 0;
    g_colorMode       = std::clamp(static_cast<int>(GetPrivateProfileIntA("Neon", "ColorMode", 0, g_iniPath)), 0, 1);

    g_brightness      = std::clamp(ReadFloat("Tuning", "Brightness", 1.00f), 0.20f, 1.80f);
    g_widthSpread     = std::clamp(ReadFloat("Tuning", "WidthSpread", 1.20f), 0.75f, 1.60f);
    g_lengthSpread    = std::clamp(ReadFloat("Tuning", "LengthSpread", 0.88f), 0.55f, 1.25f);
    g_coreIntensity   = std::clamp(ReadFloat("Tuning", "CoreIntensity", 0.35f), 0.00f, 1.00f);
    g_projectionDepth = std::clamp(ReadFloat("Tuning", "ProjectionDepth", 2.60f), 1.00f, 4.50f);

    g_enableLog       = GetPrivateProfileIntA("Diagnostics", "EnableLog", 0, g_iniPath) != 0;
}

void Config::Save()
{
    EnsurePaths();
    FILE* f = fopen(g_iniPath, "w");
    if (!f)
        return;

    fprintf(f,
        "; ==============================================================================\n"
        "; Neon.ini by moduri.ro\n"
        "; Modern GTA V Ground-Projected Underglow for SA-MP (models 18647-18652)\n"
        "; ==============================================================================\n\n"
        "[Neon]\n"
        "Enabled=%d\n"
        "GlowStyle=%d\n"
        "HotCore=%d\n"
        "DaytimeDimming=%d\n"
        "BreathingPulse=%d\n"
        "RimBounce=%d\n"
        "ColorMode=%d\n\n"
        "[Tuning]\n"
        "Brightness=%.2f\n"
        "WidthSpread=%.2f\n"
        "LengthSpread=%.2f\n"
        "CoreIntensity=%.2f\n"
        "ProjectionDepth=%.2f\n\n"
        "[Diagnostics]\n"
        "EnableLog=%d\n",
        g_enabled ? 1 : 0,
        g_glowStyle,
        g_hotCore ? 1 : 0,
        g_daytimeDimming ? 1 : 0,
        g_breathingPulse ? 1 : 0,
        g_rimBounce ? 1 : 0,
        g_colorMode,
        g_brightness,
        g_widthSpread,
        g_lengthSpread,
        g_coreIntensity,
        g_projectionDepth,
        g_enableLog ? 1 : 0);

    fclose(f);
}

void Config::ResetToDefaults()
{
    g_enabled         = true;
    g_glowStyle       = 0;
    g_hotCore         = false;
    g_daytimeDimming  = true;
    g_breathingPulse  = false;
    g_rimBounce       = false;
    g_colorMode       = 0;
    g_brightness      = 1.00f;
    g_widthSpread     = 1.20f;
    g_lengthSpread    = 0.88f;
    g_coreIntensity   = 0.35f;
    g_projectionDepth = 2.60f;
    g_enableLog       = false;
    Save();
}

bool  Config::GetEnabled()             { return g_enabled; }
void  Config::SetEnabled(bool v)       { g_enabled = v; }
int   Config::GetGlowStyle()           { return g_glowStyle; }
void  Config::SetGlowStyle(int v)      { g_glowStyle = std::clamp(v, 0, 2); }
bool  Config::GetHotCore()             { return g_hotCore; }
void  Config::SetHotCore(bool v)       { g_hotCore = v; }
bool  Config::GetDaytimeDimming()      { return g_daytimeDimming; }
void  Config::SetDaytimeDimming(bool v){ g_daytimeDimming = v; }
bool  Config::GetBreathingPulse()      { return g_breathingPulse; }
void  Config::SetBreathingPulse(bool v){ g_breathingPulse = v; }
bool  Config::GetRimBounce()           { return g_rimBounce; }
void  Config::SetRimBounce(bool v)     { g_rimBounce = v; }
int   Config::GetColorMode()           { return g_colorMode; }
void  Config::SetColorMode(int v)      { g_colorMode = std::clamp(v, 0, 1); }

float Config::GetBrightness()            { return g_brightness; }
void  Config::SetBrightness(float v)     { g_brightness = std::clamp(v, 0.20f, 1.80f); }
float Config::GetWidthSpread()           { return g_widthSpread; }
void  Config::SetWidthSpread(float v)    { g_widthSpread = std::clamp(v, 0.75f, 1.60f); }
float Config::GetLengthSpread()          { return g_lengthSpread; }
void  Config::SetLengthSpread(float v)   { g_lengthSpread = std::clamp(v, 0.55f, 1.25f); }
float Config::GetCoreIntensity()         { return g_coreIntensity; }
void  Config::SetCoreIntensity(float v)  { g_coreIntensity = std::clamp(v, 0.00f, 1.00f); }
float Config::GetProjectionDepth()       { return g_projectionDepth; }
void  Config::SetProjectionDepth(float v){ g_projectionDepth = std::clamp(v, 1.00f, 4.50f); }
bool  Config::GetEnableLog()             { return g_enableLog; }
void  Config::SetEnableLog(bool v)       { g_enableLog = v; }
