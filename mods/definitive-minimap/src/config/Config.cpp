/*****************************************************************************
 *
 *  PROJECT:     DefinitiveMinimap
 *  FILE:        src/config/Config.cpp
 *  PURPOSE:     Configuration and .ini management for 3D Definitive Minimap
 *
 *****************************************************************************/

#include "pch.h"
#include "Config.h"
#include "ModPaths.h"
#include "CClock.h"

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace RadarConfig
{
    static bool s_enabled          = true;
    static bool s_radar3D          = true;
    static int  s_radarShape       = 3; // 0 = Circle, 1 = Square, 2 = Rectangle, 3 = GTA6
    static bool s_shapeCircle      = false;
    static int  s_mapStyle         = 3; // 0 = Definitive, 1 = GTA6Day, 2 = GTA6Night, 3 = GTA6Auto, 4 = Classic
    static bool s_showGangZones    = true;
    static bool s_blipEdgeFade     = true;
    static bool s_radarRender      = true;
    static bool s_deIcons          = true;
    static bool s_customRadarTxd   = true;
    static bool s_gps              = true;
    static bool s_radioText        = false;

    static int  s_circleSize       = 252;
    static int  s_squareSizeX      = 252;
    static int  s_squareSizeY      = 252;
    static int  s_borderThickness  = 1;
    static int  s_offsetX          = 41;
    static int  s_offsetY          = 19;

    static int  s_zoomKeyVk        = 'G';
    static std::string s_zoomKeyStr = "G";
    static int  s_blipScalePercent = 70;
    static int  s_mapDistancePercent = 100;
    static int  s_language         = 0; // 0 = EN, 1 = RO

    static int  s_circleColorR     = 255;
    static int  s_circleColorG     = 255;
    static int  s_circleColorB     = 255;
    static int  s_circleColorA     = 217;

    static int  s_borderColorR     = 255;
    static int  s_borderColorG     = 255;
    static int  s_borderColorB     = 255;
    static int  s_borderColorA     = 110;

    static int  s_bgColorR         = 123;
    static int  s_bgColorG         = 196;
    static int  s_bgColorB         = 249;
    static int  s_bgColorA         = 255;

    static float s_cullRadiusMul   = 1.0f;
    static float s_cullRadiusAdd   = 0.0f;

    static RadarCamOffsets s_camOffsets[static_cast<size_t>(RadarCamContext::COUNT)]{};

    std::string GetIniPath()
    {
        // 1. Check next to the ASI module
        std::string path = ModPaths::GetPluginDirectory() + "DefinitiveMinimap.ini";
        if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES)
            return path;

        // 2. Check in game root directory
        std::string gameRootIni = ModPaths::GetGameDirectory() + "DefinitiveMinimap.ini";
        if (GetFileAttributesA(gameRootIni.c_str()) != INVALID_FILE_ATTRIBUTES)
            return gameRootIni;

        // 3. Check inside the asset folder
        std::string inFolder = ModPaths::GetModDataDirectory() + "DefinitiveMinimap.ini";
        if (GetFileAttributesA(inFolder.c_str()) != INVALID_FILE_ATTRIBUTES)
            return inFolder;

        return path;
    }

    static void ParseRgba(const char* str, int& r, int& g, int& b, int& a)
    {
        if (!str || str[0] == '\0')
            return;
        int tr = 255, tg = 255, tb = 255, ta = 255;
        if (sscanf_s(str, "%d %d %d %d", &tr, &tg, &tb, &ta) >= 3)
        {
            r = tr; g = tg; b = tb; a = ta;
        }
    }

    static const char* CamContextSection(RadarCamContext ctx)
    {
        switch (ctx)
        {
        case RadarCamContext::Ped:     return "CamPed";
        case RadarCamContext::Vehicle: return "CamVehicle";
        case RadarCamContext::Plane:   return "CamPlane";
        case RadarCamContext::Heli:    return "CamHeli";
        case RadarCamContext::ZoomMax: return "CamZoomMax";
        default:                       return "CamPed";
        }
    }

    void Load()
    {
        std::string ini = GetIniPath();

        s_enabled         = GetPrivateProfileIntA("Radar", "Enabled", 1, ini.c_str()) != 0;
        s_radar3D         = GetPrivateProfileIntA("Radar", "Radar3D", 1, ini.c_str()) != 0;
        int shapeVal      = GetPrivateProfileIntA("Radar", "RadarShape", -1, ini.c_str());
        if (shapeVal >= 0 && shapeVal <= 3)
        {
            s_radarShape  = shapeVal;
            s_shapeCircle = (s_radarShape == 0);
        }
        else
        {
            int legacyCircle = GetPrivateProfileIntA("Radar", "ShapeCircle", -1, ini.c_str());
            if (legacyCircle >= 0)
            {
                s_shapeCircle = (legacyCircle != 0);
                s_radarShape  = s_shapeCircle ? 0 : 1;
            }
            else
            {
                s_radarShape  = 3; // Default: GTA 6
                s_shapeCircle = false;
            }
        }
        s_showGangZones   = GetPrivateProfileIntA("Radar", "ShowGangZones", 1, ini.c_str()) != 0;
        s_gps             = GetPrivateProfileIntA("Radar", "Gps", 1, ini.c_str()) != 0;
        s_deIcons         = GetPrivateProfileIntA("Radar", "DeIcons", 1, ini.c_str()) != 0;
        s_customRadarTxd  = GetPrivateProfileIntA("Radar", "CustomRadarTxd", 1, ini.c_str()) != 0;
        int mapStyleVal   = GetPrivateProfileIntA("Radar", "MapStyle", -1, ini.c_str());
        if (mapStyleVal >= 0 && mapStyleVal <= 6)
        {
            s_mapStyle = mapStyleVal;
            s_customRadarTxd = (s_mapStyle != static_cast<int>(MapStyle::Classic));
        }
        else
        {
            s_mapStyle = s_customRadarTxd ? static_cast<int>(MapStyle::GTA6Auto)
                                          : static_cast<int>(MapStyle::Classic);
        }
        s_blipEdgeFade    = GetPrivateProfileIntA("Radar", "BlipEdgeFade", 1, ini.c_str()) != 0;

        s_circleSize      = GetPrivateProfileIntA("Radar", "CircleSize", 252, ini.c_str());
        s_squareSizeX     = GetPrivateProfileIntA("Radar", "SquareSizeX", 252, ini.c_str());
        s_squareSizeY     = GetPrivateProfileIntA("Radar", "SquareSizeY", 252, ini.c_str());
        s_borderThickness = GetPrivateProfileIntA("Radar", "BorderThickness", 1, ini.c_str());
        s_offsetX         = GetPrivateProfileIntA("Radar", "OffsetX", 41, ini.c_str());
        s_offsetY         = GetPrivateProfileIntA("Radar", "OffsetY", 19, ini.c_str());
        s_blipScalePercent= GetPrivateProfileIntA("Radar", "BlipIconScale", 70, ini.c_str());
        s_mapDistancePercent = std::clamp(static_cast<int>(GetPrivateProfileIntA("Radar", "MapDistance", 100, ini.c_str())), 70, 160);
        s_language        = GetPrivateProfileIntA("Settings", "Language", 0, ini.c_str());

        char zoomBuf[32]{};
        GetPrivateProfileStringA("Radar", "ZoomKey", "G", zoomBuf, sizeof(zoomBuf), ini.c_str());
        int savedVk = GetPrivateProfileIntA("Radar", "ZoomKeyVk", 0, ini.c_str());
        if (zoomBuf[0] != '\0')
        {
            s_zoomKeyStr = zoomBuf;
            s_zoomKeyVk = (savedVk > 0 && savedVk < 256) ? savedVk : toupper(static_cast<unsigned char>(zoomBuf[0]));
        }
        else if (savedVk > 0 && savedVk < 256)
        {
            s_zoomKeyVk = savedVk;
        }

        char buf[128]{};
        GetPrivateProfileStringA("Color", "CircleColor", "255 255 255 217", buf, sizeof(buf), ini.c_str());
        ParseRgba(buf, s_circleColorR, s_circleColorG, s_circleColorB, s_circleColorA);

        GetPrivateProfileStringA("Color", "BorderColor", "255 255 255 110", buf, sizeof(buf), ini.c_str());
        ParseRgba(buf, s_borderColorR, s_borderColorG, s_borderColorB, s_borderColorA);

        GetPrivateProfileStringA("Color", "BackgroundColor", "123 196 249 255", buf, sizeof(buf), ini.c_str());
        ParseRgba(buf, s_bgColorR, s_bgColorG, s_bgColorB, s_bgColorA);

        for (int i = 0; i < static_cast<int>(RadarCamContext::COUNT); ++i)
        {
            const char* sec = CamContextSection(static_cast<RadarCamContext>(i));
            char val[64]{};

            GetPrivateProfileStringA(sec, "OffsetX", "0.0", val, sizeof(val), ini.c_str());
            s_camOffsets[i].offsetX = static_cast<float>(atof(val));

            GetPrivateProfileStringA(sec, "OffsetY", "0.0", val, sizeof(val), ini.c_str());
            s_camOffsets[i].offsetY = static_cast<float>(atof(val));

            GetPrivateProfileStringA(sec, "OffsetZ", "0.0", val, sizeof(val), ini.c_str());
            s_camOffsets[i].offsetZ = static_cast<float>(atof(val));

            GetPrivateProfileStringA(sec, "PitchDeg", "0.0", val, sizeof(val), ini.c_str());
            s_camOffsets[i].pitchDeg = static_cast<float>(atof(val));

            GetPrivateProfileStringA(sec, "FovDeg", "0.0", val, sizeof(val), ini.c_str());
            s_camOffsets[i].fovDeg = static_cast<float>(atof(val));
        }
    }

    void Save()
    {
        std::string ini = GetIniPath();

        auto writeInt = [&](const char* sec, const char* key, int val) {
            char b[32];
            sprintf_s(b, "%d", val);
            WritePrivateProfileStringA(sec, key, b, ini.c_str());
        };

        auto writeStr = [&](const char* sec, const char* key, const char* val) {
            WritePrivateProfileStringA(sec, key, val, ini.c_str());
        };

        writeInt("Radar", "Enabled", s_enabled ? 1 : 0);
        writeInt("Radar", "Radar3D", s_radar3D ? 1 : 0);
        writeInt("Radar", "RadarShape", s_radarShape);
        writeInt("Radar", "ShapeCircle", (s_radarShape == 0) ? 1 : 0);
        writeInt("Radar", "MapStyle", s_mapStyle);
        writeInt("Radar", "ShowGangZones", s_showGangZones ? 1 : 0);
        writeInt("Radar", "Gps", s_gps ? 1 : 0);
        writeInt("Radar", "DeIcons", s_deIcons ? 1 : 0);
        writeInt("Radar", "CustomRadarTxd", s_customRadarTxd ? 1 : 0);
        writeInt("Radar", "BlipEdgeFade", s_blipEdgeFade ? 1 : 0);

        writeInt("Radar", "CircleSize", s_circleSize);
        writeInt("Radar", "SquareSizeX", s_squareSizeX);
        writeInt("Radar", "SquareSizeY", s_squareSizeY);
        writeInt("Radar", "BorderThickness", s_borderThickness);
        writeInt("Radar", "OffsetX", s_offsetX);
        writeInt("Radar", "OffsetY", s_offsetY);
        writeInt("Radar", "BlipIconScale", s_blipScalePercent);
        writeInt("Radar", "MapDistance", s_mapDistancePercent);
        writeStr("Radar", "ZoomKey", s_zoomKeyStr.c_str());
        writeInt("Radar", "ZoomKeyVk", s_zoomKeyVk);

        writeInt("Settings", "Language", s_language);

        char colBuf[64];
        sprintf_s(colBuf, "%d %d %d %d", s_borderColorR, s_borderColorG, s_borderColorB, s_borderColorA);
        writeStr("Color", "BorderColor", colBuf);

        sprintf_s(colBuf, "%d %d %d %d", s_circleColorR, s_circleColorG, s_circleColorB, s_circleColorA);
        writeStr("Color", "CircleColor", colBuf);
    }

    void ResetToDefaults()
    {
        s_enabled          = true;
        s_radar3D          = true;
        s_radarShape       = 3;
        s_shapeCircle      = false;
        s_mapStyle         = static_cast<int>(MapStyle::GTA6Auto);
        s_showGangZones    = true;
        s_blipEdgeFade     = true;
        s_radarRender      = true;
        s_deIcons          = true;
        s_customRadarTxd   = true;
        s_gps              = true;
        s_circleSize       = 252;
        s_squareSizeX      = 252;
        s_squareSizeY      = 252;
        s_borderThickness  = 1;
        s_offsetX          = 41;
        s_offsetY          = 19;
        s_blipScalePercent = 70;
        s_mapDistancePercent = 100;
        s_zoomKeyVk        = 'G';
        s_zoomKeyStr       = "G";
        s_circleColorR     = 255;
        s_circleColorG     = 255;
        s_circleColorB     = 255;
        s_circleColorA     = 217;
        s_borderColorR     = 255;
        s_borderColorG     = 255;
        s_borderColorB     = 255;
        s_borderColorA     = 110;
        Save();
    }

    bool GetEnabled() { return s_enabled; }
    bool GetRadar3D() { return s_radar3D; }
    RadarShape GetRadarShape() { return static_cast<RadarShape>(std::clamp(s_radarShape, 0, 3)); }
    bool GetShapeCircle() { return s_radarShape == 0; }
    bool IsGta6Shape() { return s_radarShape == static_cast<int>(RadarShape::GTA6); }
    MapStyle GetMapStyle() { return static_cast<MapStyle>(std::clamp(s_mapStyle, 0, 6)); }
    MapStyle GetEffectiveMapStyle()
    {
        MapStyle style = GetMapStyle();
        if (style == MapStyle::GTA6Auto)
        {
            const unsigned char hour = CClock::ms_nGameClockHours;
            return (hour >= 6 && hour < 20) ? MapStyle::GTA6Day : MapStyle::GTA6Night;
        }
        return style;
    }
    bool GetShowGangZones() { return s_showGangZones; }
    bool GetBlipEdgeFade() { return s_blipEdgeFade; }
    bool GetRadarRender() { return s_radarRender; }
    bool GetDeIcons() { return s_deIcons; }
    bool GetCustomRadarTxd() { return GetMapStyle() != MapStyle::Classic; }
    bool GetGps() { return s_gps; }
    bool GetRadioText() { return s_radioText; }

    int  GetCircleSize() { return s_circleSize; }
    int  GetSquareSizeX() { return s_squareSizeX; }
    int  GetSquareSizeY() { return s_squareSizeY; }
    int  GetBorderThickness() { return s_borderThickness; }
    int  GetOffsetX() { return s_offsetX; }
    int  GetOffsetY() { return s_offsetY; }

    int  GetZoomKeyVk() { return s_zoomKeyVk; }
    const std::string& GetZoomKeyStr() { return s_zoomKeyStr; }
    int  GetBlipIconScalePercent() { return s_blipScalePercent; }
    int  GetBorderOpacityPercent() { return std::clamp((s_borderColorA * 100 + 127) / 255, 0, 100); }
    int  GetMapOpacityPercent()    { return std::clamp((s_circleColorA * 100 + 127) / 255, 30, 100); }
    int  GetMapDistancePercent()   { return std::clamp(s_mapDistancePercent, 70, 160); }
    int  GetLanguage() { return s_language; }

    void GetCircleColor(int& r, int& g, int& b, int& a)
    {
        r = s_circleColorR; g = s_circleColorG; b = s_circleColorB; a = s_circleColorA;
    }

    void GetBorderColor(int& r, int& g, int& b, int& a)
    {
        r = s_borderColorR; g = s_borderColorG; b = s_borderColorB; a = s_borderColorA;
    }

    void GetBackgroundColor(int& r, int& g, int& b, int& a)
    {
        const MapStyle eff = GetEffectiveMapStyle();
        if (eff == MapStyle::GTA6Day)
        {
            r = 123; g = 153; b = 156; a = 255;
            return;
        }
        if (eff == MapStyle::GTA6Night)
        {
            r = 16; g = 28; b = 41; a = 255;
            return;
        }
        if (eff == MapStyle::Improved)
        {
            r = 172; g = 214; b = 246; a = 255;
            return;
        }
        if (eff == MapStyle::Winter)
        {
            r = 105; g = 148; b = 186; a = 255;
            return;
        }
        r = s_bgColorR; g = s_bgColorG; b = s_bgColorB; a = s_bgColorA;
    }

    RadarCamOffsets GetCamOffsets(RadarCamContext ctx)
    {
        const size_t idx = static_cast<size_t>(ctx);
        if (idx < static_cast<size_t>(RadarCamContext::COUNT))
            return s_camOffsets[idx];
        return {};
    }

    float GetCullRadiusMul() { return s_cullRadiusMul; }
    float GetCullRadiusAdd() { return s_cullRadiusAdd; }
    float GetCullNdcMargin() { return 0.05f; }

    void SetEnabled(bool enabled) { s_enabled = enabled; Save(); }
    void SetRadar3D(bool use3D) { s_radar3D = use3D; Save(); }
    void SetRadarShape(RadarShape shape)
    {
        const int prevShape = s_radarShape;
        s_radarShape = std::clamp(static_cast<int>(shape), 0, 3);
        s_shapeCircle = (s_radarShape == 0);

        // SixHUD (GTA6HUD.asi) extracted GTA 6 minimap metrics:
        //   Size: 208x115 at 720p (= 312x172.5 at 1080p) -> baseCircle 216 (216*1.44=311, 216*0.80=173)
        //   Border: Pure white (255,255,255) at 0.43137 alpha (110/255 = 43%), 1px hairline
        //   Map Opacity: 0.85 alpha (217/255 = 85%)
        constexpr int kGta6DefaultBorderAlpha = 110;
        constexpr int kGta6DefaultMapAlpha    = 217;

        switch (static_cast<RadarShape>(s_radarShape))
        {
        case RadarShape::Circle:
            s_circleSize       = 277;
            s_squareSizeX      = 277;
            s_squareSizeY      = 277;
            s_offsetX          = 39;
            s_offsetY          = 19;
            s_blipScalePercent = 88;
            s_mapStyle         = static_cast<int>(MapStyle::Definitive);
            s_customRadarTxd   = true;
            s_circleColorA     = 255;
            s_borderThickness  = 1;
            s_borderColorR     = 255;
            s_borderColorG     = 255;
            s_borderColorB     = 255;
            s_borderColorA     = 255;
            break;

        case RadarShape::Square:
            s_circleSize  = 253;
            s_squareSizeX = 253;
            s_squareSizeY = 253;
            if (prevShape == static_cast<int>(RadarShape::GTA6) && s_borderColorA == kGta6DefaultBorderAlpha)
                s_borderColorA = 255;
            if (prevShape == static_cast<int>(RadarShape::GTA6) && s_circleColorA == kGta6DefaultMapAlpha)
                s_circleColorA = 255;
            break;

        case RadarShape::Rectangle:
            s_circleSize  = 241;
            s_squareSizeX = 241;
            s_squareSizeY = 241;
            if (prevShape == static_cast<int>(RadarShape::GTA6) && s_borderColorA == kGta6DefaultBorderAlpha)
                s_borderColorA = 255;
            if (prevShape == static_cast<int>(RadarShape::GTA6) && s_circleColorA == kGta6DefaultMapAlpha)
                s_circleColorA = 255;
            break;

        case RadarShape::GTA6:
            s_circleSize       = 252;
            s_squareSizeX      = 252;
            s_squareSizeY      = 252;
            s_offsetX          = 41;
            s_blipScalePercent = 70;
            s_mapStyle         = static_cast<int>(MapStyle::GTA6Auto);
            s_customRadarTxd   = true;
            s_circleColorA     = kGta6DefaultMapAlpha;
            s_borderThickness  = 1;
            s_borderColorR     = 255;
            s_borderColorG     = 255;
            s_borderColorB     = 255;
            s_borderColorA     = kGta6DefaultBorderAlpha;
            break;
        }
        Save();
    }
    void SetShapeCircle(bool isCircle)
    {
        SetRadarShape(isCircle ? RadarShape::Circle : RadarShape::Square);
    }
    void SetMapStyle(MapStyle style)
    {
        s_mapStyle = std::clamp(static_cast<int>(style), 0, 6);
        s_customRadarTxd = (s_mapStyle != static_cast<int>(MapStyle::Classic));
        Save();
    }
    void SetShowGangZones(bool show) { s_showGangZones = show; Save(); }
    void SetCustomRadarTxd(bool custom)
    {
        s_customRadarTxd = custom;
        if (!custom)
            s_mapStyle = static_cast<int>(MapStyle::Classic);
        else if (s_mapStyle == static_cast<int>(MapStyle::Classic))
            s_mapStyle = static_cast<int>(MapStyle::Definitive);
        Save();
    }
    void SetDeIcons(bool deIcons) { s_deIcons = deIcons; Save(); }
    void SetGps(bool gps) { s_gps = gps; Save(); }

    void SetCircleSize(int size)
    {
        s_circleSize = std::clamp(size, 180, 500);
        s_squareSizeX = s_circleSize;
        s_squareSizeY = s_circleSize;
        Save();
    }

    void SetSquareSize(int sizeX, int sizeY)
    {
        s_squareSizeX = std::clamp(sizeX, 180, 500);
        s_squareSizeY = std::clamp(sizeY, 180, 500);
        Save();
    }

    void SetBorderThickness(int thickness)
    {
        s_borderThickness = std::clamp(thickness, 0, 10);
        Save();
    }

    void SetOffsetX(int x)
    {
        s_offsetX = std::clamp(x, 0, 500);
        Save();
    }

    void SetOffsetY(int y)
    {
        s_offsetY = std::clamp(y, 0, 500);
        Save();
    }

    void SetBlipIconScalePercent(int percent)
    {
        s_blipScalePercent = std::clamp(percent, 50, 250);
        Save();
    }

    void SetBorderOpacityPercent(int percent)
    {
        percent = std::clamp(percent, 0, 100);
        s_borderColorA = (percent * 255 + 50) / 100;
        Save();
    }

    void SetMapOpacityPercent(int percent)
    {
        percent = std::clamp(percent, 30, 100);
        s_circleColorA = (percent * 255 + 50) / 100;
        Save();
    }

    void SetMapDistancePercent(int percent)
    {
        s_mapDistancePercent = std::clamp(percent, 70, 160);
        Save();
    }

    void SetBorderColor(int r, int g, int b, int a)
    {
        s_borderColorR = std::clamp(r, 0, 255);
        s_borderColorG = std::clamp(g, 0, 255);
        s_borderColorB = std::clamp(b, 0, 255);
        s_borderColorA = std::clamp(a, 0, 255);
        Save();
    }

    void SetZoomKey(int vk, const std::string& keyName)
    {
        if (vk <= 0 || vk >= 256) return;
        s_zoomKeyVk = vk;
        if (!keyName.empty())
            s_zoomKeyStr = keyName;
        else if (vk >= '0' && vk <= 'Z')
            s_zoomKeyStr = std::string(1, static_cast<char>(vk));
        Save();
    }

    void SetLanguage(int lang)
    {
        s_language = (lang == 1) ? 1 : 0;
        Save();
    }
}

extern "C" __declspec(dllexport) int Moduri_GetMinimapStyle()
{
    return static_cast<int>(RadarConfig::GetMapStyle());
}

extern "C" __declspec(dllexport) void Moduri_SetMinimapStyle(int style)
{
    RadarConfig::SetMapStyle(static_cast<RadarConfig::MapStyle>(std::clamp(style, 0, 6)));
}
