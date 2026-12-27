#include "Config.h"
#include <cstdio>
#include <cstdlib>

bool Config::s_enabled = true;
int Config::s_language = 0; // 0 = EN, 1 = RO
int Config::s_unit = 0;     // 0 = KM/H, 1 = MPH
int Config::s_style = 9; // 9 = Digital Bold (Default)
float Config::s_scale = 1.0f;
float Config::s_offsetX = 40.0f;
float Config::s_offsetY = 40.0f;
bool Config::s_showRpm = true;
bool Config::s_showGear = false;
bool Config::s_showHealth = true;
bool Config::s_showFuel = true;
bool Config::s_showFuelBar = false;
bool Config::s_showLights = true;
bool Config::s_showOdometer = true;
bool Config::s_showBackground = false;
int Config::s_pulseBgOpacity = 34;
bool Config::s_hideServerSpeedo = true;

std::string Config::GetModuleDir()
{
    char dllDir[MAX_PATH] = { 0 };
    HMODULE hMod = NULL;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&Config::GetModuleDir), &hMod) && hMod)
    {
        GetModuleFileNameA(hMod, dllDir, MAX_PATH);
        char* s = strrchr(dllDir, '\\');
        if (s) *(s + 1) = '\0';
        return std::string(dllDir);
    }
    return std::string();
}

std::string Config::GetIniPath()
{
    std::string modDir = GetModuleDir();
    if (!modDir.empty())
    {
        std::string dllIni = modDir + "Speedometer.ini";
        if (GetFileAttributesA(dllIni.c_str()) != INVALID_FILE_ATTRIBUTES)
            return dllIni;
    }

    char root[MAX_PATH] = { 0 };
    GetModuleFileNameA(NULL, root, MAX_PATH);
    char* lastSlash = strrchr(root, '\\');
    if (lastSlash) *(lastSlash + 1) = '\0';
    std::string rootIni = std::string(root) + "Speedometer.ini";
    if (GetFileAttributesA(rootIni.c_str()) != INVALID_FILE_ATTRIBUTES)
        return rootIni;

    if (!modDir.empty())
        return modDir + "Speedometer.ini";
    return rootIni;
}

bool Config::Load()
{
    std::string path = GetIniPath();

    s_enabled = GetPrivateProfileIntA("Settings", "Enabled", 1, path.c_str()) != 0;
    s_language = GetPrivateProfileIntA("Settings", "Language", 0, path.c_str());
    s_unit = 0; // Always KM/H
    s_style = GetPrivateProfileIntA("Settings", "Style", 9, path.c_str());
    if (s_style < 0 || s_style > 9) s_style = 9;

    char buf[64];
    GetPrivateProfileStringA("Settings", "Scale", "1.0", buf, sizeof(buf), path.c_str());
    s_scale = static_cast<float>(atof(buf));
    if (s_scale < 0.5f || s_scale > 2.5f) s_scale = 1.0f;

    GetPrivateProfileStringA("Settings", "OffsetX", "40.0", buf, sizeof(buf), path.c_str());
    s_offsetX = static_cast<float>(atof(buf));

    GetPrivateProfileStringA("Settings", "OffsetY", "40.0", buf, sizeof(buf), path.c_str());
    s_offsetY = static_cast<float>(atof(buf));

    s_showRpm = GetPrivateProfileIntA("Settings", "ShowRPM", 1, path.c_str()) != 0;
    s_showGear = false;
    s_showHealth = GetPrivateProfileIntA("Settings", "ShowHealth", 1, path.c_str()) != 0;
    s_showFuel = GetPrivateProfileIntA("Settings", "ShowFuel", 1, path.c_str()) != 0;
    s_showFuelBar = GetPrivateProfileIntA("Settings", "ShowFuelBar", 0, path.c_str()) != 0;
    s_showLights = GetPrivateProfileIntA("Settings", "ShowLights", 1, path.c_str()) != 0;
    s_showOdometer = GetPrivateProfileIntA("Settings", "ShowOdometer", 1, path.c_str()) != 0;
    s_showBackground = false;
    s_pulseBgOpacity = GetPrivateProfileIntA("Settings", "PulseBgOpacity", 34, path.c_str());
    if (s_pulseBgOpacity < 0) s_pulseBgOpacity = 0;
    if (s_pulseBgOpacity > 100) s_pulseBgOpacity = 100;
    s_hideServerSpeedo = GetPrivateProfileIntA("Settings", "HideServerSpeedo", 1, path.c_str()) != 0;

    Save();
    return true;
}

void Config::Save()
{
    std::string path = GetIniPath();

    WritePrivateProfileStringA("Settings", "Enabled", s_enabled ? "1" : "0", path.c_str());

    char intBuf[16];
    sprintf_s(intBuf, "%d", s_language);
    WritePrivateProfileStringA("Settings", "Language", intBuf, path.c_str());

    sprintf_s(intBuf, "%d", s_unit);
    WritePrivateProfileStringA("Settings", "Unit", intBuf, path.c_str());

    sprintf_s(intBuf, "%d", s_style);
    WritePrivateProfileStringA("Settings", "Style", intBuf, path.c_str());

    char buf[64];
    sprintf_s(buf, "%.2f", s_scale);
    WritePrivateProfileStringA("Settings", "Scale", buf, path.c_str());

    sprintf_s(buf, "%.1f", s_offsetX);
    WritePrivateProfileStringA("Settings", "OffsetX", buf, path.c_str());

    sprintf_s(buf, "%.1f", s_offsetY);
    WritePrivateProfileStringA("Settings", "OffsetY", buf, path.c_str());

    WritePrivateProfileStringA("Settings", "ShowRPM", s_showRpm ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowHealth", s_showHealth ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowFuel", s_showFuel ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowFuelBar", s_showFuelBar ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowLights", s_showLights ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowOdometer", s_showOdometer ? "1" : "0", path.c_str());
    sprintf_s(intBuf, "%d", s_pulseBgOpacity);
    WritePrivateProfileStringA("Settings", "PulseBgOpacity", intBuf, path.c_str());
    WritePrivateProfileStringA("Settings", "HideServerSpeedo", s_hideServerSpeedo ? "1" : "0", path.c_str());
}

void Config::ResetToDefaults()
{
    s_enabled = true;
    s_unit = 0;
    s_style = 9;
    s_scale = 1.0f;
    s_offsetX = 40.0f;
    s_offsetY = 40.0f;
    s_showRpm = true;
    s_showGear = false;
    s_showHealth = true;
    s_showFuel = true;
    s_showFuelBar = false;
    s_showLights = true;
    s_showOdometer = true;
    s_showBackground = false;
    s_pulseBgOpacity = 34;
    s_hideServerSpeedo = true;
    Save();
}
