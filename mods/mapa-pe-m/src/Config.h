#pragma once
#include <string>
#include <vector>
#include <windows.h>
#include <d3d9.h>

struct ColorPreset
{
    const char* name;
    DWORD color;
};

class Config
{
public:
    static int s_mapKey;
    static int s_settingsKey;
    static float s_mapSizePercent;
    static int s_mapOpacity;
    static float s_gpsLineWidth;
    static DWORD s_gpsLineColor;
    static int s_lineColorIndex;
    static DWORD s_arrowColor;
    static int s_arrowColorIndex;
    static int s_playerIconType; // 0 = Radar Icon (default), 1 = Arrow
    static int s_mapStyle; // 0..6
    static int s_language; // 0 = EN, 1 = RO
    static bool s_showGpsDistance;

    static std::string GetIniPath();
    static const std::vector<ColorPreset>& GetColorPresets();
    static const std::vector<float>& GetLineWidthPresets();
    static const std::vector<float>& GetMapSizePresets();
    static const std::vector<int>& GetOpacityPresets();
    static const std::vector<char>& GetKeyPresets();

    static void Load();
    static void Save();
    static void ResetToDefaults();
    static std::string GetModuleDir();

    static int GetMapKey() { return s_mapKey; }
    static int GetSettingsKey() { return s_settingsKey; }
    static float GetMapSizePercent() { return s_mapSizePercent; }
    static int GetMapOpacity() { return s_mapOpacity; }
    static float GetGpsLineWidth() { return s_gpsLineWidth; }
    static DWORD GetGpsLineColor() { return s_gpsLineColor; }
    static DWORD GetArrowColor() { return s_arrowColor; }
    static int GetArrowColorIndex() { return s_arrowColorIndex; }
    static int GetPlayerIconType() { return s_playerIconType; }
    static int GetMapStyle() { return s_mapStyle; }
    static int GetLineColorIndex() { return s_lineColorIndex; }
    static int GetLanguage() { return s_language; }
    static bool ShowGpsDistance() { return s_showGpsDistance; }
};
