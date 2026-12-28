/*****************************************************************************
 *
 *  PROJECT:     DefinitiveMinimap
 *  FILE:        src/config/Config.h
 *  PURPOSE:     Configuration and .ini management for 3D Definitive Minimap
 *
 *****************************************************************************/

#pragma once

#include <string>

namespace RadarConfig
{
    void Load();
    void Save();
    void ResetToDefaults();

    enum class RadarShape
    {
        Circle = 0,
        Square = 1,
        Rectangle = 2,
        GTA6 = 3
    };

    enum class MapStyle
    {
        Definitive = 0,
        GTA6Day = 1,
        GTA6Night = 2,
        GTA6Auto = 3,
        Classic = 4,
        Improved = 5,
        Winter = 6
    };

    bool GetEnabled();
    bool GetRadar3D();
    RadarShape GetRadarShape();
    bool GetShapeCircle();
    bool IsGta6Shape();
    MapStyle GetMapStyle();
    MapStyle GetEffectiveMapStyle();
    bool GetShowGangZones();
    bool GetBlipEdgeFade();
    bool GetRadarRender();
    bool GetDeIcons();
    bool GetCustomRadarTxd();
    bool GetGps();
    bool GetRadioText();

    int  GetCircleSize();
    int  GetSquareSizeX();
    int  GetSquareSizeY();
    int  GetBorderThickness();
    int  GetOffsetX();
    int  GetOffsetY();

    int  GetZoomKeyVk();
    const std::string& GetZoomKeyStr();
    std::string GetIniPath();
    int  GetBlipIconScalePercent();
    int  GetBorderOpacityPercent();
    int  GetMapOpacityPercent();
    int  GetMapDistancePercent();
    int  GetLanguage();

    void GetCircleColor(int& r, int& g, int& b, int& a);
    void GetBorderColor(int& r, int& g, int& b, int& a);
    void GetBackgroundColor(int& r, int& g, int& b, int& a);

    enum class RadarCamContext : int
    {
        Ped = 0,
        Vehicle,
        Plane,
        Heli,
        ZoomMax,
        COUNT
    };

    struct RadarCamOffsets
    {
        float offsetX = 0.0f;
        float offsetY = 0.0f;
        float offsetZ = 0.0f;
        float pitchDeg = 0.0f;
        float fovDeg = 0.0f;
    };

    RadarCamOffsets GetCamOffsets(RadarCamContext ctx);
    float GetCullRadiusMul();
    float GetCullRadiusAdd();
    float GetCullNdcMargin();

    void SetEnabled(bool enabled);
    void SetRadar3D(bool use3D);
    void SetRadarShape(RadarShape shape);
    void SetShapeCircle(bool isCircle);
    void SetMapStyle(MapStyle style);
    void SetShowGangZones(bool show);
    void SetCustomRadarTxd(bool custom);
    void SetDeIcons(bool deIcons);
    void SetGps(bool gps);
    void SetCircleSize(int size);
    void SetSquareSize(int sizeX, int sizeY);
    void SetBorderThickness(int thickness);
    void SetOffsetX(int x);
    void SetOffsetY(int y);
    void SetBlipIconScalePercent(int percent);
    void SetBorderOpacityPercent(int percent);
    void SetMapOpacityPercent(int percent);
    void SetMapDistancePercent(int percent);
    void SetBorderColor(int r, int g, int b, int a = 255);
    void SetZoomKey(int vk, const std::string& keyName);
    void SetLanguage(int lang);
}

namespace Config
{
    inline void Load() { RadarConfig::Load(); }
    inline void Save() { RadarConfig::Save(); }
    inline void ResetToDefaults() { RadarConfig::ResetToDefaults(); }
    inline bool GetEnabled() { return RadarConfig::GetEnabled(); }
    inline void SetEnabled(bool enabled) { RadarConfig::SetEnabled(enabled); }
    inline bool GetGps() { return RadarConfig::GetGps(); }
    inline int  GetLanguage() { return RadarConfig::GetLanguage(); }
    inline void SetLanguage(int lang) { RadarConfig::SetLanguage(lang); }
}
