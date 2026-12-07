#include "Config.h"
#include <cstdio>
#include <cstring>

int Config::s_mapKey = 'M';
int Config::s_settingsKey = VK_F2;
float Config::s_mapSizePercent = 90.0f;
int Config::s_mapOpacity = 230; // 90% default
float Config::s_gpsLineWidth = 6.0f;
int Config::s_lineColorIndex = 0;
DWORD Config::s_gpsLineColor = D3DCOLOR_ARGB(240, 0, 230, 80);
int Config::s_arrowColorIndex = 4; // Purple-Pink default from lua mod
DWORD Config::s_arrowColor = D3DCOLOR_ARGB(255, 255, 77, 204);
int Config::s_playerIconType = 0; // 0 = Radar Icon (default), 1 = Arrow
int Config::s_mapStyle = 0;
int Config::s_language = 0; // 0 = EN, 1 = RO
bool Config::s_showGpsDistance = true;

static const std::vector<ColorPreset> g_colorPresets = {
    { "Green",       D3DCOLOR_ARGB(240, 0, 230, 80) },
    { "Red",         D3DCOLOR_ARGB(240, 240, 50, 50) },
    { "Blue",        D3DCOLOR_ARGB(240, 50, 150, 255) },
    { "Yellow",      D3DCOLOR_ARGB(240, 255, 220, 0) },
    { "Pink-Purple", D3DCOLOR_ARGB(255, 255, 77, 204) },
    { "Orange",      D3DCOLOR_ARGB(240, 255, 140, 0) },
    { "Cyan",        D3DCOLOR_ARGB(240, 0, 230, 230) },
    { "White",       D3DCOLOR_ARGB(240, 255, 255, 255) }
};

static const std::vector<float> g_widthPresets = { 3.0f, 6.0f, 9.0f, 12.0f };
static const std::vector<float> g_sizePresets = { 60.0f, 70.0f, 75.0f, 80.0f, 90.0f };
static const std::vector<int> g_opacityPresets = { 26, 77, 128, 191, 255 };
static const std::vector<char> g_keyPresets = { 'M', 'N', 'B', 'V', 'C', 'X', 'Z' };

const std::vector<ColorPreset>& Config::GetColorPresets() { return g_colorPresets; }
const std::vector<float>& Config::GetLineWidthPresets() { return g_widthPresets; }
const std::vector<float>& Config::GetMapSizePresets() { return g_sizePresets; }
const std::vector<int>& Config::GetOpacityPresets() { return g_opacityPresets; }
const std::vector<char>& Config::GetKeyPresets() { return g_keyPresets; }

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
    std::string modDir = Config::GetModuleDir();
    if (!modDir.empty())
    {
        std::string dllIni = modDir + "MapaPeM.ini";
        if (GetFileAttributesA(dllIni.c_str()) != INVALID_FILE_ATTRIBUTES)
            return dllIni;
    }

    char iniPath[MAX_PATH] = { 0 };
    GetModuleFileNameA(NULL, iniPath, MAX_PATH);
    char* lastSlash = strrchr(iniPath, '\\');
    if (lastSlash)
        *(lastSlash + 1) = '\0';
    strcat_s(iniPath, "MapaPeM.ini");
    if (GetFileAttributesA(iniPath) != INVALID_FILE_ATTRIBUTES)
        return iniPath;

    if (!modDir.empty())
        return modDir + "MapaPeM.ini";
    return iniPath;
}

void Config::ResetToDefaults()
{
    s_mapKey = 'M';
    s_mapStyle = 0;
    s_mapSizePercent = 90.0f;
    s_mapOpacity = 230; // 90%
    s_gpsLineWidth = 6.0f;
    s_lineColorIndex = 0;
    s_gpsLineColor = g_colorPresets[0].color;
    s_arrowColorIndex = 4;
    s_arrowColor = g_colorPresets[4].color;
    s_playerIconType = 0;
    s_showGpsDistance = true;
    Save();
}

void Config::Load()
{
    std::string iniPath = GetIniPath();

    int keyVk = GetPrivateProfileIntA("Settings", "KeyVK", -1, iniPath.c_str());
    if (keyVk > 0 && keyVk <= 255)
    {
        s_mapKey = keyVk;
    }
    else
    {
        char keyStr[32] = "M";
        GetPrivateProfileStringA("Settings", "Key", "M", keyStr, sizeof(keyStr), iniPath.c_str());
        if (keyStr[0] >= 'a' && keyStr[0] <= 'z')
            s_mapKey = toupper(keyStr[0]);
        else if (keyStr[0] >= 'A' && keyStr[0] <= 'Z')
            s_mapKey = keyStr[0];
        else if (keyStr[0] >= '0' && keyStr[0] <= '9')
            s_mapKey = keyStr[0];
        else
            s_mapKey = 'M';
    }

    s_mapStyle = GetPrivateProfileIntA("Settings", "MapStyle", 0, iniPath.c_str());
    if (s_mapStyle < 0 || s_mapStyle > 7) s_mapStyle = 0;

    s_mapSizePercent = static_cast<float>(GetPrivateProfileIntA("Settings", "MapSizePercent", 90, iniPath.c_str()));
    if (s_mapSizePercent < 10.0f) s_mapSizePercent = 10.0f;
    if (s_mapSizePercent > 98.0f) s_mapSizePercent = 98.0f;

    s_mapOpacity = GetPrivateProfileIntA("Settings", "MapOpacity", 230, iniPath.c_str());
    if (s_mapOpacity < 20) s_mapOpacity = 20;
    if (s_mapOpacity > 255) s_mapOpacity = 255;

    s_lineColorIndex = GetPrivateProfileIntA("Settings", "LineColorIndex", 0, iniPath.c_str());
    if (s_lineColorIndex < 0 || s_lineColorIndex >= static_cast<int>(g_colorPresets.size()))
        s_lineColorIndex = 0;
    s_gpsLineColor = g_colorPresets[s_lineColorIndex].color;

    char lineColStr[64] = "";
    GetPrivateProfileStringA("Settings", "GpsLineColor", "", lineColStr, sizeof(lineColStr), iniPath.c_str());
    int r = 0, g = 230, b = 80, a = 240;
    if (sscanf_s(lineColStr, "%d,%d,%d,%d", &r, &g, &b, &a) == 4 ||
        sscanf_s(lineColStr, "%d, %d, %d, %d", &r, &g, &b, &a) == 4)
    {
        s_gpsLineColor = D3DCOLOR_ARGB(a, r, g, b);
    }

    s_arrowColorIndex = GetPrivateProfileIntA("Settings", "ArrowColorIndex", 4, iniPath.c_str());
    if (s_arrowColorIndex < 0 || s_arrowColorIndex >= static_cast<int>(g_colorPresets.size()))
        s_arrowColorIndex = 4;
    s_arrowColor = g_colorPresets[s_arrowColorIndex].color;

    char arrowColStr[64] = "";
    GetPrivateProfileStringA("Settings", "ArrowColor", "", arrowColStr, sizeof(arrowColStr), iniPath.c_str());
    int ar = 255, ag = 77, ab = 204, aa = 255;
    if (sscanf_s(arrowColStr, "%d,%d,%d,%d", &ar, &ag, &ab, &aa) == 4 ||
        sscanf_s(arrowColStr, "%d, %d, %d, %d", &ar, &ag, &ab, &aa) == 4)
    {
        s_arrowColor = D3DCOLOR_ARGB(aa, ar, ag, ab);
    }

    s_playerIconType = GetPrivateProfileIntA("Settings", "PlayerIconType", 0, iniPath.c_str());
    if (s_playerIconType < 0 || s_playerIconType > 1) s_playerIconType = 0;

    int widthInt = GetPrivateProfileIntA("Settings", "GpsLineWidth", 6, iniPath.c_str());
    s_gpsLineWidth = static_cast<float>(widthInt);
    if (s_gpsLineWidth < 1.0f) s_gpsLineWidth = 6.0f;

    s_language = GetPrivateProfileIntA("Settings", "Language", 0, iniPath.c_str());
    if (s_language < 0 || s_language > 1) s_language = 0;

    s_showGpsDistance = (GetPrivateProfileIntA("Settings", "ShowGpsDistance", 1, iniPath.c_str()) != 0);
}

void Config::Save()
{
    std::string iniPath = GetIniPath();

    char keyBuf[8];
    if (s_mapKey >= 32 && s_mapKey < 127)
        keyBuf[0] = static_cast<char>(s_mapKey);
    else
        keyBuf[0] = '?';
    keyBuf[1] = '\0';
    WritePrivateProfileStringA("Settings", "Key", keyBuf, iniPath.c_str());

    char vkBuf[16];
    sprintf_s(vkBuf, "%d", s_mapKey);
    WritePrivateProfileStringA("Settings", "KeyVK", vkBuf, iniPath.c_str());

    char buf[32];
    sprintf_s(buf, "%d", s_mapStyle);
    WritePrivateProfileStringA("Settings", "MapStyle", buf, iniPath.c_str());

    sprintf_s(buf, "%d", static_cast<int>(s_mapSizePercent));
    WritePrivateProfileStringA("Settings", "MapSizePercent", buf, iniPath.c_str());

    sprintf_s(buf, "%d", s_mapOpacity);
    WritePrivateProfileStringA("Settings", "MapOpacity", buf, iniPath.c_str());

    sprintf_s(buf, "%d", s_lineColorIndex);
    WritePrivateProfileStringA("Settings", "LineColorIndex", buf, iniPath.c_str());

    sprintf_s(buf, "%d", s_arrowColorIndex);
    WritePrivateProfileStringA("Settings", "ArrowColorIndex", buf, iniPath.c_str());

    sprintf_s(buf, "%d", s_playerIconType);
    WritePrivateProfileStringA("Settings", "PlayerIconType", buf, iniPath.c_str());

    sprintf_s(buf, "%d", static_cast<int>(s_gpsLineWidth));
    WritePrivateProfileStringA("Settings", "GpsLineWidth", buf, iniPath.c_str());

    sprintf_s(buf, "%d", s_language);
    WritePrivateProfileStringA("Settings", "Language", buf, iniPath.c_str());

    WritePrivateProfileStringA("Settings", "ShowGpsDistance", s_showGpsDistance ? "1" : "0", iniPath.c_str());

    DWORD c = s_gpsLineColor;
    int a = (c >> 24) & 0xFF;
    int r = (c >> 16) & 0xFF;
    int g = (c >> 8) & 0xFF;
    int b = c & 0xFF;
    char colBuf[64];
    sprintf_s(colBuf, "%d, %d, %d, %d", r, g, b, a);
    WritePrivateProfileStringA("Settings", "GpsLineColor", colBuf, iniPath.c_str());

    DWORD ac = s_arrowColor;
    int aa = (ac >> 24) & 0xFF;
    int ar = (ac >> 16) & 0xFF;
    int ag = (ac >> 8) & 0xFF;
    int ab = ac & 0xFF;
    char arrowColBuf[64];
    sprintf_s(arrowColBuf, "%d, %d, %d, %d", ar, ag, ab, aa);
    WritePrivateProfileStringA("Settings", "ArrowColor", arrowColBuf, iniPath.c_str());
}
