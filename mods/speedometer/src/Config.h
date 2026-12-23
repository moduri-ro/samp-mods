#pragma once
#include <string>
#include <windows.h>

class Config
{
public:
    static bool Load();
    static void Save();
    static void ResetToDefaults();

    static bool IsEnabled() { return s_enabled; }
    static void SetEnabled(bool v) { s_enabled = v; Save(); }

    static int GetLanguage() { return s_language; } // 0 = EN, 1 = RO
    static void SetLanguage(int v) { s_language = v; Save(); }

    static int GetUnit() { return 0; } // Always KM/H
    static void SetUnit(int) { s_unit = 0; Save(); }

    static int GetStyle() { return s_style; } // 0 = Linear, 1 = GTA 6, 2 = Classic Analog, 3 = Racing Dial, 4 = Lime Arc, 5 = Minimal Arc, 6 = Linear Strip, 7 = Plain, 8 = Pulse, 9 = Digital Bold (Default)
    static void SetStyle(int v) { s_style = (v >= 0 && v <= 9) ? v : 9; Save(); }

    static float GetScale() { return s_scale; }
    static void SetScale(float v) { s_scale = v; Save(); }

    static float GetOffsetX() { return s_offsetX; }
    static void SetOffsetX(float v) { s_offsetX = v; Save(); }

    static float GetOffsetY() { return s_offsetY; }
    static void SetOffsetY(float v) { s_offsetY = v; Save(); }

    static bool ShowRpm() { return s_showRpm; }
    static void SetShowRpm(bool v) { s_showRpm = v; Save(); }

    static bool ShowGear() { return false; }
    static void SetShowGear(bool) { s_showGear = false; Save(); }

    static bool ShowHealth() { return s_showHealth; }
    static void SetShowHealth(bool v) { s_showHealth = v; Save(); }

    static bool ShowFuel() { return s_showFuel; }
    static void SetShowFuel(bool v) { s_showFuel = v; Save(); }

    static bool ShowFuelBar() { return s_showFuelBar; }
    static void SetShowFuelBar(bool v) { s_showFuelBar = v; Save(); }

    static bool ShowLights() { return s_showLights; }
    static void SetShowLights(bool v) { s_showLights = v; Save(); }

    static bool ShowOdometer() { return s_showOdometer; }
    static void SetShowOdometer(bool v) { s_showOdometer = v; Save(); }

    static bool ShowBackground() { return false; }
    static void SetShowBackground(bool) { s_showBackground = false; Save(); }

    static int GetPulseBgOpacity() { return s_pulseBgOpacity; } // 0..100 (default 34 -> subtle translucent glass)
    static void SetPulseBgOpacity(int v) { s_pulseBgOpacity = (v < 0) ? 0 : (v > 100 ? 100 : v); Save(); }

    static bool HideServerSpeedo() { return s_hideServerSpeedo; }
    static void SetHideServerSpeedo(bool v) { s_hideServerSpeedo = v; Save(); }

    static std::string GetModuleDir();
    static std::string GetIniPath();

private:
    static bool s_enabled;
    static int s_language;
    static int s_unit;
    static int s_style;
    static float s_scale;
    static float s_offsetX;
    static float s_offsetY;
    static bool s_showRpm;
    static bool s_showGear;
    static bool s_showHealth;
    static bool s_showFuel;
    static bool s_showFuelBar;
    static bool s_showLights;
    static bool s_showOdometer;
    static bool s_showBackground;
    static int s_pulseBgOpacity;
    static bool s_hideServerSpeedo;
};
