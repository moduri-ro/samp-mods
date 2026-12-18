#include "Config.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>

uint32_t Config::s_revision     = 1;
bool     Config::s_enabled      = true;
float    Config::s_viewDistance = 400.0f;
float    Config::s_densityScale = 1.00f;
float    Config::s_heightScale  = 1.00f;
float    Config::s_windScale    = 1.00f;
bool     Config::s_trample      = true;
int      Config::s_colorTone    = 0;

std::string Config::GetGameRootDir()
{
    char root[MAX_PATH] = { 0 };
    GetModuleFileNameA(NULL, root, MAX_PATH);
    char* lastSlash = strrchr(root, '\\');
    if (lastSlash) *(lastSlash + 1) = '\0';
    return std::string(root);
}

std::string Config::GetModuleDir()
{
    char dllDir[MAX_PATH] = { 0 };
    HMODULE hMod = NULL;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&Config::GetGameRootDir), &hMod) && hMod)
    {
        GetModuleFileNameA(hMod, dllDir, MAX_PATH);
        char* s = strrchr(dllDir, '\\');
        if (s) *(s + 1) = '\0';
        return std::string(dllDir);
    }
    return GetGameRootDir();
}

std::string Config::GetIniPath()
{
    std::string modDir = GetModuleDir();
    std::string modIni = modDir + "EnhancedGrass.ini";
    if (GetFileAttributesA(modIni.c_str()) != INVALID_FILE_ATTRIBUTES)
        return modIni;

    std::string rootIni = GetGameRootDir() + "EnhancedGrass.ini";
    if (GetFileAttributesA(rootIni.c_str()) != INVALID_FILE_ATTRIBUTES)
        return rootIni;

    return modIni;
}

std::string Config::GetLogPath()
{
    return GetModuleDir() + "EnhancedGrass.log";
}

static float ReadIniFloat(const char* section, const char* key, const char* defVal, float minV, float maxV, const char* path)
{
    char buf[64] = { 0 };
    GetPrivateProfileStringA(section, key, defVal, buf, sizeof(buf), path);
    return std::clamp(static_cast<float>(atof(buf)), minV, maxV);
}

static void WriteIniFloat(const char* section, const char* key, float val, const char* fmt, const char* path)
{
    char buf[64] = { 0 };
    sprintf_s(buf, fmt, val);
    WritePrivateProfileStringA(section, key, buf, path);
}

bool Config::Load()
{
    std::string path = GetIniPath();
    const char* p = path.c_str();

    s_enabled      = GetPrivateProfileIntA("Grass", "Enabled", 1, p) != 0;
    s_viewDistance = ReadIniFloat("Grass", "ViewDistance", "400.0", 80.0f, 600.0f, p);
    s_densityScale = ReadIniFloat("Grass", "Density",      "1.00",  0.25f, 2.00f,  p);
    s_heightScale  = ReadIniFloat("Grass", "Height",       "1.00",  0.40f, 2.00f,  p);
    s_windScale    = ReadIniFloat("Grass", "Wind",         "1.00",  0.00f, 2.00f,  p);
    s_trample      = GetPrivateProfileIntA("Grass", "Trample", 1, p) != 0;
    s_colorTone    = (GetPrivateProfileIntA("Grass", "ColorTone", 0, p) != 0) ? 1 : 0;

    ++s_revision;
    Save();
    return true;
}

void Config::Save()
{
    std::string path = GetIniPath();
    const char* p = path.c_str();

    WritePrivateProfileStringA("Grass", "Enabled", s_enabled ? "1" : "0", p);
    WriteIniFloat("Grass", "ViewDistance", s_viewDistance, "%.1f", p);
    WriteIniFloat("Grass", "Density",      s_densityScale, "%.2f", p);
    WriteIniFloat("Grass", "Height",       s_heightScale,  "%.2f", p);
    WriteIniFloat("Grass", "Wind",         s_windScale,    "%.2f", p);
    WritePrivateProfileStringA("Grass", "Trample", s_trample ? "1" : "0", p);
    WritePrivateProfileStringA("Grass", "ColorTone", s_colorTone ? "1" : "0", p);
}

void Config::ResetToDefaults()
{
    s_enabled      = true;
    s_viewDistance = 400.0f;
    s_densityScale = 1.00f;
    s_heightScale  = 1.00f;
    s_windScale    = 1.00f;
    s_trample      = true;
    s_colorTone    = 0;
    ++s_revision;
    Save();
}
