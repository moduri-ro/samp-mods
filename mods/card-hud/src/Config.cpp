#include "Config.h"
#include <cstdio>
#include <cstdlib>

bool Config::s_enabled = true;
int Config::s_language = 0;
int Config::s_hudStyle = 3;
bool Config::s_minShowArmour = true;
int Config::s_hpArmourBarMode = 0;
bool Config::s_minShowMoney = true;
bool Config::s_minShowAmmo = true;
bool Config::s_minShowValues = true;
bool Config::s_showBreath = true;
int Config::s_fistStyle = 0;
int Config::s_rpgMascotStyle = 0;
int Config::s_rpgAnimMode = 1; // Default: 1 = Border Tracer
bool Config::s_showRpgSheen = false;
int Config::s_rpgBorderLightMode = 1;
bool Config::s_showWeaponBox = false;
std::string Config::s_serverName = "Arizona Online";
std::string Config::s_serverSubtitle = "SaintRose";
bool Config::s_autoServerName = true;
bool Config::s_hideServerClock = true;
bool Config::s_showClock = true;
bool Config::s_showClockSeconds = true;
bool Config::s_showFood = true;
bool Config::s_showStamina = false;
bool Config::s_showZone = true;
bool Config::s_showWeather = false;
bool Config::s_showWeatherRpg = true;
bool Config::s_showFPS = false;
int Config::s_fpsPosition = 2;
int Config::s_fpsSize = 0;
float Config::s_fpsOffsetX = 20.0f;
float Config::s_fpsOffsetY = 14.0f;
bool Config::s_showStars = true;
bool Config::s_showWeapon = true;

std::string Config::s_weatherCity = "Auto";
std::string Config::s_weatherUnit = "C";
int Config::s_weatherRefreshMinutes = 15;

float Config::s_scale = 1.20f;
float Config::s_offsetX = 38.0f;
float Config::s_offsetY = 24.0f;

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
    static std::string s_cachedPath;
    if (!s_cachedPath.empty())
        return s_cachedPath;

    std::string modDir = GetModuleDir();
    if (!modDir.empty())
    {
        std::string dllIni = modDir + "CardHUD.ini";
        if (GetFileAttributesA(dllIni.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            s_cachedPath = dllIni;
            return s_cachedPath;
        }
    }

    char root[MAX_PATH] = { 0 };
    GetModuleFileNameA(NULL, root, MAX_PATH);
    char* lastSlash = strrchr(root, '\\');
    if (lastSlash) *(lastSlash + 1) = '\0';
    std::string rootIni = std::string(root) + "CardHUD.ini";
    if (GetFileAttributesA(rootIni.c_str()) != INVALID_FILE_ATTRIBUTES)
    {
        s_cachedPath = rootIni;
        return s_cachedPath;
    }

    if (!modDir.empty())
        return modDir + "CardHUD.ini";
    return rootIni;
}

bool Config::Load()
{
    std::string path = GetIniPath();

    char buf[256];
    s_enabled = GetPrivateProfileIntA("Settings", "Enabled", 1, path.c_str()) != 0;
    s_language = GetPrivateProfileIntA("Settings", "Language", 0, path.c_str());
    if (s_language < 0 || s_language > 1) s_language = 0;

    s_hudStyle = GetPrivateProfileIntA("Settings", "HudStyle", 3, path.c_str());
    if (s_hudStyle < 0 || s_hudStyle > 5) s_hudStyle = 0;

    s_minShowArmour = GetPrivateProfileIntA("Settings", "MinShowArmour", 1, path.c_str()) != 0;
    s_hpArmourBarMode = GetPrivateProfileIntA("Settings", "HpArmourBarMode", -1, path.c_str());
    if (s_hpArmourBarMode < 0 || s_hpArmourBarMode >= NUM_BAR_MODES)
    {
        bool legacyMerge = GetPrivateProfileIntA("Settings", "MergeHpArmour", 0, path.c_str()) != 0;
        s_hpArmourBarMode = legacyMerge ? 1 : 0;
    }
    s_minShowMoney = GetPrivateProfileIntA("Settings", "MinShowMoney", 1, path.c_str()) != 0;
    s_minShowAmmo = GetPrivateProfileIntA("Settings", "MinShowAmmo", 1, path.c_str()) != 0;
    s_minShowValues = GetPrivateProfileIntA("Settings", "MinShowValues", 1, path.c_str()) != 0;
    s_showBreath = GetPrivateProfileIntA("Settings", "ShowBreath", 1, path.c_str()) != 0;

    s_fistStyle = GetPrivateProfileIntA("Settings", "FistStyle", 0, path.c_str());
    if (s_fistStyle < 0 || s_fistStyle >= NUM_FIST_STYLES) s_fistStyle = 0;

    s_rpgMascotStyle = GetPrivateProfileIntA("Settings", "RpgMascotStyle", 0, path.c_str());
    if (s_rpgMascotStyle < 0 || s_rpgMascotStyle >= NUM_RPG_MASCOT_STYLES) s_rpgMascotStyle = 0;
    s_rpgAnimMode = GetPrivateProfileIntA("Settings", "RpgAnimMode", -1, path.c_str());
    if (s_rpgAnimMode < 0 || s_rpgAnimMode >= NUM_RPG_ANIM_MODES)
    {
        // Legacy fallback from separate keys
        bool legacySheen = GetPrivateProfileIntA("Settings", "RpgSheenEffect", 0, path.c_str()) != 0;
        int legacyBorder = GetPrivateProfileIntA("Settings", "RpgBorderLightMode", 1, path.c_str());
        if (legacySheen && legacyBorder > 0) s_rpgAnimMode = 4; // Both
        else if (legacySheen) s_rpgAnimMode = 3; // Sheen
        else if (legacyBorder == 2) s_rpgAnimMode = 2; // Sweep
        else if (legacyBorder == 1) s_rpgAnimMode = 1; // Tracer
        else s_rpgAnimMode = 0; // Off
    }
    s_showRpgSheen = (s_rpgAnimMode == 3 || s_rpgAnimMode == 4);
    s_rpgBorderLightMode = (s_rpgAnimMode == 1 || s_rpgAnimMode == 4) ? 1 : ((s_rpgAnimMode == 2) ? 2 : 0);

    s_showWeaponBox = GetPrivateProfileIntA("Settings", "ShowWeaponBox", 0, path.c_str()) != 0;

    GetPrivateProfileStringA("Settings", "ServerName", "Arizona Online", buf, sizeof(buf), path.c_str());
    s_serverName = buf;

    GetPrivateProfileStringA("Settings", "ServerSubtitle", "SaintRose", buf, sizeof(buf), path.c_str());
    s_serverSubtitle = buf;

    s_autoServerName = GetPrivateProfileIntA("Settings", "AutoServerName", 1, path.c_str()) != 0;
    s_hideServerClock = GetPrivateProfileIntA("Settings", "HideServerClock", 1, path.c_str()) != 0;
    s_showClock = GetPrivateProfileIntA("Settings", "ShowClock", 1, path.c_str()) != 0;
    s_showClockSeconds = GetPrivateProfileIntA("Settings", "ShowClockSeconds", 1, path.c_str()) != 0;
    s_showFood = GetPrivateProfileIntA("Settings", "ShowFood", 1, path.c_str()) != 0;
    s_showStamina = GetPrivateProfileIntA("Settings", "ShowStamina", 0, path.c_str()) != 0;
    s_showZone = GetPrivateProfileIntA("Settings", "ShowZone", 1, path.c_str()) != 0;
    s_showWeather = GetPrivateProfileIntA("Settings", "ShowWeather", 0, path.c_str()) != 0;
    s_showWeatherRpg = GetPrivateProfileIntA("Settings", "ShowWeatherRpg", 1, path.c_str()) != 0;
    s_showFPS = GetPrivateProfileIntA("Settings", "ShowFPS", 0, path.c_str()) != 0;
    s_fpsPosition = GetPrivateProfileIntA("Settings", "FpsPosition", 2, path.c_str());
    if (s_fpsPosition < 0 || s_fpsPosition > 5) s_fpsPosition = 2;
    s_fpsSize = GetPrivateProfileIntA("Settings", "FpsSize", 0, path.c_str());
    if (s_fpsSize < 0 || s_fpsSize > 2) s_fpsSize = 0;
    s_showStars = GetPrivateProfileIntA("Settings", "ShowStars", 1, path.c_str()) != 0;
    s_showWeapon = GetPrivateProfileIntA("Settings", "ShowWeapon", 1, path.c_str()) != 0;

    const char* defaultScale = s_hudStyle == 5 ? "1.00" : (s_hudStyle == 3) ? "1.52" : ((s_hudStyle == 4) ? "1.00" : "1.20");
    const char* defaultOffX = s_hudStyle == 5 ? "32.0" : (s_hudStyle == 3) ? "18.0" : ((s_hudStyle == 4) ? "24.0" : "38.0");
    const char* defaultOffY = s_hudStyle == 5 ? "32.0" : (s_hudStyle == 3) ? "12.0" : ((s_hudStyle == 4) ? "18.0" : "24.0");

    GetPrivateProfileStringA("Settings", "Scale", defaultScale, buf, sizeof(buf), path.c_str());
    s_scale = static_cast<float>(atof(buf));
    if (s_scale < 0.5f || s_scale > 3.0f) s_scale = static_cast<float>(atof(defaultScale));

    GetPrivateProfileStringA("Settings", "OffsetX", defaultOffX, buf, sizeof(buf), path.c_str());
    s_offsetX = static_cast<float>(atof(buf));

    GetPrivateProfileStringA("Settings", "OffsetY", defaultOffY, buf, sizeof(buf), path.c_str());
    s_offsetY = static_cast<float>(atof(buf));

    GetPrivateProfileStringA("Settings", "FpsOffsetX", "20.0", buf, sizeof(buf), path.c_str());
    s_fpsOffsetX = static_cast<float>(atof(buf));
    if (s_fpsOffsetX < 0.0f) s_fpsOffsetX = 0.0f;
    if (s_fpsOffsetX > 600.0f) s_fpsOffsetX = 600.0f;

    GetPrivateProfileStringA("Settings", "FpsOffsetY", "14.0", buf, sizeof(buf), path.c_str());
    s_fpsOffsetY = static_cast<float>(atof(buf));
    if (s_fpsOffsetY < 0.0f) s_fpsOffsetY = 0.0f;
    if (s_fpsOffsetY > 400.0f) s_fpsOffsetY = 400.0f;

    // Weather section
    GetPrivateProfileStringA("Weather", "City", "Auto", buf, sizeof(buf), path.c_str());
    s_weatherCity = buf;

    GetPrivateProfileStringA("Weather", "Unit", "C", buf, sizeof(buf), path.c_str());
    s_weatherUnit = buf;

    s_weatherRefreshMinutes = GetPrivateProfileIntA("Weather", "RefreshMinutes", 15, path.c_str());
    if (s_weatherRefreshMinutes < 1) s_weatherRefreshMinutes = 15;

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

    sprintf_s(intBuf, "%d", s_hudStyle);
    WritePrivateProfileStringA("Settings", "HudStyle", intBuf, path.c_str());

    WritePrivateProfileStringA("Settings", "MinShowArmour", s_minShowArmour ? "1" : "0", path.c_str());
    sprintf_s(intBuf, "%d", s_hpArmourBarMode);
    WritePrivateProfileStringA("Settings", "HpArmourBarMode", intBuf, path.c_str());
    WritePrivateProfileStringA("Settings", "MergeHpArmour", (s_hpArmourBarMode > 0) ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "MinShowMoney", s_minShowMoney ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "MinShowAmmo", s_minShowAmmo ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "MinShowValues", s_minShowValues ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowBreath", s_showBreath ? "1" : "0", path.c_str());

    sprintf_s(intBuf, "%d", s_fistStyle);
    WritePrivateProfileStringA("Settings", "FistStyle", intBuf, path.c_str());

    sprintf_s(intBuf, "%d", s_rpgMascotStyle);
    WritePrivateProfileStringA("Settings", "RpgMascotStyle", intBuf, path.c_str());
    sprintf_s(intBuf, "%d", s_rpgAnimMode);
    WritePrivateProfileStringA("Settings", "RpgAnimMode", intBuf, path.c_str());
    WritePrivateProfileStringA("Settings", "RpgSheenEffect", (s_rpgAnimMode == 3 || s_rpgAnimMode == 4) ? "1" : "0", path.c_str());
    int legacyB = (s_rpgAnimMode == 1 || s_rpgAnimMode == 4) ? 1 : ((s_rpgAnimMode == 2) ? 2 : 0);
    sprintf_s(intBuf, "%d", legacyB);
    WritePrivateProfileStringA("Settings", "RpgBorderLightMode", intBuf, path.c_str());

    WritePrivateProfileStringA("Settings", "ShowWeaponBox", s_showWeaponBox ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ServerName", s_serverName.c_str(), path.c_str());
    WritePrivateProfileStringA("Settings", "ServerSubtitle", s_serverSubtitle.c_str(), path.c_str());
    WritePrivateProfileStringA("Settings", "AutoServerName", s_autoServerName ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "HideServerClock", s_hideServerClock ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowClock", s_showClock ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowClockSeconds", s_showClockSeconds ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowStamina", s_showStamina ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowFood", s_showFood ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowZone", s_showZone ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowWeather", s_showWeather ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowWeatherRpg", s_showWeatherRpg ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowFPS", s_showFPS ? "1" : "0", path.c_str());
    sprintf_s(intBuf, "%d", s_fpsPosition);
    WritePrivateProfileStringA("Settings", "FpsPosition", intBuf, path.c_str());
    sprintf_s(intBuf, "%d", s_fpsSize);
    WritePrivateProfileStringA("Settings", "FpsSize", intBuf, path.c_str());
    WritePrivateProfileStringA("Settings", "ShowStars", s_showStars ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Settings", "ShowWeapon", s_showWeapon ? "1" : "0", path.c_str());

    char buf[64];
    sprintf_s(buf, "%.2f", s_scale);
    WritePrivateProfileStringA("Settings", "Scale", buf, path.c_str());

    sprintf_s(buf, "%.1f", s_offsetX);
    WritePrivateProfileStringA("Settings", "OffsetX", buf, path.c_str());

    sprintf_s(buf, "%.1f", s_offsetY);
    WritePrivateProfileStringA("Settings", "OffsetY", buf, path.c_str());

    sprintf_s(buf, "%.1f", s_fpsOffsetX);
    WritePrivateProfileStringA("Settings", "FpsOffsetX", buf, path.c_str());

    sprintf_s(buf, "%.1f", s_fpsOffsetY);
    WritePrivateProfileStringA("Settings", "FpsOffsetY", buf, path.c_str());

    // Weather
    WritePrivateProfileStringA("Weather", "City", s_weatherCity.c_str(), path.c_str());
    WritePrivateProfileStringA("Weather", "Unit", s_weatherUnit.c_str(), path.c_str());
    sprintf_s(buf, "%d", s_weatherRefreshMinutes);
    WritePrivateProfileStringA("Weather", "RefreshMinutes", buf, path.c_str());
}

void Config::ResetToDefaults()
{
    s_hudStyle = 3;
    s_minShowArmour = true;
    s_hpArmourBarMode = 0;
    s_minShowMoney = true;
    s_minShowAmmo = true;
    s_minShowValues = true;
    s_showBreath = true;
    s_fistStyle = 0;
    s_rpgMascotStyle = 0;
    s_rpgAnimMode = 1; // Border Tracer
    s_showRpgSheen = false;
    s_rpgBorderLightMode = 1;
    s_showWeaponBox = false;
    s_scale = 1.52f;
    s_offsetX = 18.0f;
    s_offsetY = 12.0f;
    s_hideServerClock = true;
    s_showClock = true;
    s_showClockSeconds = true;
    s_showStamina = false;
    s_showWeather = false;
    s_showWeatherRpg = true;
    s_showFPS = false;
    s_fpsPosition = 2;
    s_fpsSize = 0;
    s_fpsOffsetX = 20.0f;
    s_fpsOffsetY = 14.0f;
    s_showStars = true;
    s_weatherUnit = "C";
    Save();
}
