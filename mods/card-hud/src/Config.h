#pragma once
#include <string>
#include <windows.h>

class Config
{
public:
    static bool Load();
    static void Save();

    static bool IsEnabled() { return s_enabled; }
    static void SetEnabled(bool v) { s_enabled = v; Save(); }

    static int GetLanguage() { return s_language; }
    static void SetLanguage(int v) { s_language = v; Save(); }

    static int GetHudStyle() { return s_hudStyle; } // 0 = Standard, 1 = Minimalist (Arizona), 2 = GTA 6 (Vice City), 3 = RPG Compact, 4 = RPG 2, 5 = Essential
    static void SetHudStyle(int v, bool saveNow = true) { s_hudStyle = v; if (saveNow) Save(); }

    static bool MinShowArmour() { return true; }
    static void SetMinShowArmour(bool v) { s_minShowArmour = v; Save(); }

    static const int NUM_BAR_MODES = 3; // 0 = Separate (2 Rows), 1 = Twin Strips, 2 = Single 50/50 Bar
    static int GetHpArmourBarMode() { return s_hpArmourBarMode; }
    static void SetHpArmourBarMode(int v) { s_hpArmourBarMode = v; Save(); }
    static bool MergeHpArmour() { return s_hpArmourBarMode > 0; }
    static void SetMergeHpArmour(bool v) { s_hpArmourBarMode = v ? 1 : 0; Save(); }

    static bool MinShowMoney() { return true; }
    static void SetMinShowMoney(bool v) { s_minShowMoney = v; Save(); }

    static bool MinShowAmmo() { return true; }
    static void SetMinShowAmmo(bool v) { s_minShowAmmo = v; Save(); }

    static bool MinShowValues() { return true; }
    static void SetMinShowValues(bool v) { s_minShowValues = v; Save(); }

    static bool ShowBreath() { return true; }
    static void SetShowBreath(bool v) { s_showBreath = v; Save(); }

    static const int NUM_FIST_STYLES = 7;
    static int GetFistStyle() { return s_fistStyle; }
    static void SetFistStyle(int v) { s_fistStyle = v; Save(); }
    static const int NUM_RPG_MASCOT_STYLES = 9;
    static int GetRpgMascotStyle() { return s_rpgMascotStyle; }
    static void SetRpgMascotStyle(int v) { s_rpgMascotStyle = v; Save(); }

    static const int NUM_RPG_ANIM_MODES = 5; // 0 = Off, 1 = Border Tracer, 2 = Border Sweep, 3 = Body Sheen, 4 = Both
    static int GetRpgAnimMode() { return s_rpgAnimMode; }
    static void SetRpgAnimMode(int v) { s_rpgAnimMode = v; Save(); }

    static bool ShowRpgSheen() { return s_rpgAnimMode == 3 || s_rpgAnimMode == 4; }
    static void SetShowRpgSheen(bool v) { s_rpgAnimMode = v ? 3 : 0; Save(); }
    static int GetRpgBorderLightMode() {
        if (s_rpgAnimMode == 1 || s_rpgAnimMode == 4) return 1;
        if (s_rpgAnimMode == 2) return 2;
        return 0;
    }
    static void SetRpgBorderLightMode(int v) { s_rpgAnimMode = (v == 2) ? 2 : ((v > 0) ? 1 : 0); Save(); }

    static bool ShowWeaponBox() { return s_showWeaponBox; }
    static void SetShowWeaponBox(bool v) { s_showWeaponBox = v; Save(); }

    static const std::string& GetServerName() { return s_serverName; }
    static const std::string& GetServerSubtitle() { return s_serverSubtitle; }
    static bool IsAutoServerName() { return s_autoServerName; }

    static bool HideServerClock() { return s_hideServerClock; }
    static void SetHideServerClock(bool v) { s_hideServerClock = v; Save(); }

    static bool ShowClock() { return true; }
    static void SetShowClock(bool v) { s_showClock = v; Save(); }

    static bool ShowClockSeconds() { return s_showClockSeconds; }
    static void SetShowClockSeconds(bool v) { s_showClockSeconds = v; Save(); }

    static bool ShowFood() { return true; }
    static bool ShowStamina() { return s_showStamina; }
    static void SetShowStamina(bool v) { s_showStamina = v; Save(); }
    static bool ShowZone() { return s_showZone; }

    static bool ShowWeather() { return s_showWeather; }
    static void SetShowWeather(bool v) { s_showWeather = v; Save(); }

    static bool ShowWeatherRpg() { return s_showWeatherRpg; }
    static void SetShowWeatherRpg(bool v) { s_showWeatherRpg = v; Save(); }

    static bool ShowFPS() { return s_showFPS; }
    static void SetShowFPS(bool v) { s_showFPS = v; Save(); }

    static int GetFpsPosition() { return s_fpsPosition; } // 0 = Top-Left, 1 = Top-Right, 2 = Bottom-Left, 3 = Bottom-Right, 4 = Top-Center, 5 = Bottom-Center
    static void SetFpsPosition(int v) { s_fpsPosition = v; Save(); }

    static int GetFpsSize() { return s_fpsSize; } // 0 = Small, 1 = Medium, 2 = Large
    static void SetFpsSize(int v) { s_fpsSize = v; Save(); }

    static float GetFpsOffsetX() { return s_fpsOffsetX; }
    static void SetFpsOffsetX(float v, bool saveNow = true) { s_fpsOffsetX = v; if (saveNow) Save(); }

    static float GetFpsOffsetY() { return s_fpsOffsetY; }
    static void SetFpsOffsetY(float v, bool saveNow = true) { s_fpsOffsetY = v; if (saveNow) Save(); }

    static bool ShowStars() { return true; }
    static void SetShowStars(bool v) { s_showStars = v; Save(); }

    static bool ShowWeapon() { return s_showWeapon; }

    static const std::string& GetWeatherCity() { return s_weatherCity; }
    static const std::string& GetWeatherUnit() { return s_weatherUnit; }
    static void SetWeatherUnit(const std::string& u) { s_weatherUnit = u; Save(); }
    static int GetWeatherRefreshMinutes() { return s_weatherRefreshMinutes; }

    static float GetScale() { return s_scale; }
    static void SetScale(float v, bool saveNow = true) { s_scale = v; if (saveNow) Save(); }

    static float GetOffsetX() { return s_offsetX; }
    static void SetOffsetX(float v, bool saveNow = true) { s_offsetX = v; if (saveNow) Save(); }

    static float GetOffsetY() { return s_offsetY; }
    static void SetOffsetY(float v, bool saveNow = true) { s_offsetY = v; if (saveNow) Save(); }

    static void ResetToDefaults();

    static std::string GetModuleDir();
    static std::string GetIniPath();

private:
    static bool s_enabled;
    static int s_language;
    static int s_hudStyle;
    static bool s_minShowArmour;
    static int s_hpArmourBarMode;
    static bool s_minShowMoney;
    static bool s_minShowAmmo;
    static bool s_minShowValues;
    static bool s_showBreath;
    static int s_fistStyle;
    static int s_rpgMascotStyle;
    static int s_rpgAnimMode;
    static bool s_showRpgSheen;
    static int s_rpgBorderLightMode;
    static bool s_showWeaponBox;
    static std::string s_serverName;
    static std::string s_serverSubtitle;
    static bool s_autoServerName;
    static bool s_hideServerClock;
    static bool s_showClock;
    static bool s_showClockSeconds;
    static bool s_showFood;
    static bool s_showStamina;
    static bool s_showZone;
    static bool s_showWeather;
    static bool s_showWeatherRpg;
    static bool s_showFPS;
    static int s_fpsPosition;
    static int s_fpsSize;
    static float s_fpsOffsetX;
    static float s_fpsOffsetY;
    static bool s_showStars;
    static bool s_showWeapon;

    static std::string s_weatherCity;
    static std::string s_weatherUnit;
    static int s_weatherRefreshMinutes;

    static float s_scale;
    static float s_offsetX;
    static float s_offsetY;
};
