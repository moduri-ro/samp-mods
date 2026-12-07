#include "Config.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>

namespace
{
    char g_moduleDir[MAX_PATH] = {};
    char g_iniPath[MAX_PATH] = {};

    bool g_ro = false;

    constexpr float kDefaultLightRadius  = 6.5f;
    constexpr float kDefaultCoronaRadius = 0.14f;
    constexpr int   kDefaultCoronaType   = 6;
    constexpr float kDefaultFlashSpeed   = 1.8f;

    // EmergencyLights
    bool  g_emergencyLights      = true;
    bool  g_dynamicPointLights   = true;
    bool  g_highIntensityCoronas = true;
    bool  g_hdLightbarTexture    = true;
    float g_lightRadius          = kDefaultLightRadius;
    float g_coronaRadius         = kDefaultCoronaRadius;
    int   g_coronaType           = kDefaultCoronaType;
    float g_flashSpeed           = kDefaultFlashSpeed;

    // Diagnostics (default OFF to eliminate disk I/O for players)
    bool g_enableLog = false;

    void InitPaths()
    {
        if (g_iniPath[0] != '\0')
            return;

        HMODULE hSelf = nullptr;
        GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&InitPaths),
            &hSelf);

        char path[MAX_PATH] = {};
        if (GetModuleFileNameA(hSelf, path, MAX_PATH))
        {
            char* slash = strrchr(path, '\\');
            if (slash)
            {
                size_t dirLen = static_cast<size_t>(slash - path);
                if (dirLen < sizeof(g_moduleDir))
                {
                    memcpy(g_moduleDir, path, dirLen);
                    g_moduleDir[dirLen] = '\0';
                }
            }
        }
        if (g_moduleDir[0] == '\0')
            strcpy_s(g_moduleDir, ".");

        snprintf(g_iniPath, sizeof(g_iniPath), "%s\\PoliceLights.ini", g_moduleDir);
    }
}

namespace Config
{
    const char* GetModuleDir()
    {
        InitPaths();
        return g_moduleDir;
    }

    const char* GetIniPath()
    {
        InitPaths();
        return g_iniPath;
    }

    void Load()
    {
        InitPaths();

        g_ro = GetPrivateProfileIntA("Language", "Romanian", 0, g_iniPath) != 0;

        // EmergencyLights
        g_emergencyLights      = GetPrivateProfileIntA("EmergencyLights", "Enabled", 1, g_iniPath) != 0;
        g_dynamicPointLights   = GetPrivateProfileIntA("EmergencyLights", "DynamicPointLights", 1, g_iniPath) != 0;
        g_highIntensityCoronas = GetPrivateProfileIntA("EmergencyLights", "HighIntensityCoronas", 1, g_iniPath) != 0;
        g_hdLightbarTexture    = GetPrivateProfileIntA("EmergencyLights", "HDLightbarTexture", 1, g_iniPath) != 0;

        char buf[64] = {};
        if (GetPrivateProfileStringA("EmergencyLights", "LightRadius", "6.5", buf, sizeof(buf), g_iniPath) > 0)
            g_lightRadius = static_cast<float>(atof(buf));
        g_lightRadius = std::clamp(g_lightRadius, 1.0f, 30.0f);

        if (GetPrivateProfileStringA("EmergencyLights", "CoronaRadius", "0.14", buf, sizeof(buf), g_iniPath) > 0)
            g_coronaRadius = static_cast<float>(atof(buf));
        g_coronaRadius = std::clamp(g_coronaRadius, 0.05f, 1.0f);

        g_coronaType = GetPrivateProfileIntA("EmergencyLights", "CoronaType", kDefaultCoronaType, g_iniPath);
        if (g_coronaType != 0 && g_coronaType != 6) g_coronaType = kDefaultCoronaType;

        if (GetPrivateProfileStringA("EmergencyLights", "FlashSpeed", "1.8", buf, sizeof(buf), g_iniPath) > 0)
            g_flashSpeed = static_cast<float>(atof(buf));
        g_flashSpeed = std::clamp(g_flashSpeed, 0.2f, 3.0f);

        // Diagnostics
        g_enableLog = GetPrivateProfileIntA("Diagnostics", "EnableLog", 0, g_iniPath) != 0;
    }

    void Save()
    {
        InitPaths();

        char buf[64];

        WritePrivateProfileStringA("Language", "Romanian", g_ro ? "1" : "0", g_iniPath);

        // EmergencyLights
        WritePrivateProfileStringA("EmergencyLights", "Enabled", g_emergencyLights ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("EmergencyLights", "DynamicPointLights", g_dynamicPointLights ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("EmergencyLights", "HighIntensityCoronas", g_highIntensityCoronas ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("EmergencyLights", "HDLightbarTexture", g_hdLightbarTexture ? "1" : "0", g_iniPath);

        snprintf(buf, sizeof(buf), "%.2f", g_lightRadius);
        WritePrivateProfileStringA("EmergencyLights", "LightRadius", buf, g_iniPath);

        snprintf(buf, sizeof(buf), "%.2f", g_coronaRadius);
        WritePrivateProfileStringA("EmergencyLights", "CoronaRadius", buf, g_iniPath);

        snprintf(buf, sizeof(buf), "%d", g_coronaType);
        WritePrivateProfileStringA("EmergencyLights", "CoronaType", buf, g_iniPath);

        snprintf(buf, sizeof(buf), "%.2f", g_flashSpeed);
        WritePrivateProfileStringA("EmergencyLights", "FlashSpeed", buf, g_iniPath);

        // Diagnostics
        WritePrivateProfileStringA("Diagnostics", "EnableLog", g_enableLog ? "1" : "0", g_iniPath);
    }

    void ResetToDefaults()
    {
        g_emergencyLights      = true;
        g_dynamicPointLights   = true;
        g_highIntensityCoronas = true;
        g_hdLightbarTexture    = true;
        g_lightRadius          = kDefaultLightRadius;
        g_coronaRadius         = kDefaultCoronaRadius;
        g_coronaType           = kDefaultCoronaType;
        g_flashSpeed           = kDefaultFlashSpeed;

        g_enableLog = false;

        Save();
    }

    bool IsRomanian() { return g_ro; }
    void SetRomanian(bool ro) { g_ro = ro; }

    bool GetEmergencyLights() { return g_emergencyLights; }
    void SetEmergencyLights(bool v) { g_emergencyLights = v; }

    bool GetDynamicPointLights() { return g_dynamicPointLights; }
    void SetDynamicPointLights(bool v) { g_dynamicPointLights = v; }

    bool GetHighIntensityCoronas() { return g_highIntensityCoronas; }
    void SetHighIntensityCoronas(bool v) { g_highIntensityCoronas = v; }

    bool GetHDLightbarTexture() { return g_hdLightbarTexture; }
    void SetHDLightbarTexture(bool v) { g_hdLightbarTexture = v; }

    float GetLightRadius() { return g_lightRadius; }
    void SetLightRadius(float v) { g_lightRadius = v; }

    float GetCoronaRadius() { return g_coronaRadius; }
    void SetCoronaRadius(float v) { g_coronaRadius = v; }

    int GetCoronaType() { return g_coronaType; }
    void SetCoronaType(int v) { g_coronaType = v; }

    float GetFlashSpeed() { return g_flashSpeed; }
    void SetFlashSpeed(float v) { g_flashSpeed = v; }

    bool GetEnableLog() { return g_enableLog; }
    void SetEnableLog(bool v) { g_enableLog = v; }
}
