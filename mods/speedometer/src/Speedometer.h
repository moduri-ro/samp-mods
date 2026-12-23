#pragma once
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <string>

class Speedometer
{
public:
    static void Initialize();
    static void Shutdown();
    static void Render();
    static void OnLostDevice();
    static void OnResetDevice();

    static void EnsureFonts(IDirect3DDevice9* pDevice);
    static void ReleaseFonts();

    static void DrawFilledRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color);
    static void DrawBorderRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color);
    static void DrawRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float radius, DWORD color);
    static void DrawSectorWedge(IDirect3DDevice9* pDevice, float cx, float cy, float radius, float startAngleRad, float endAngleRad, DWORD centerColor, DWORD rimColor, int segments = 36);
    static void DrawArc(IDirect3DDevice9* pDevice, float cx, float cy, float radius, float thickness, float startAngleRad, float endAngleRad, DWORD color, int segments = 32);
    static void DrawFilledCircle(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD color, int segments = 36);
    static void DrawRadialTick(IDirect3DDevice9* pDevice, float cx, float cy, float rInner, float rOuter, float angleRad, float thickness, DWORD color);
    static void DrawVectorHeart(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD fillColor, DWORD outlineColor);
    static void DrawVectorLightning(IDirect3DDevice9* pDevice, float cx, float cy, float w, float h, DWORD fillColor, DWORD outlineColor);
    static void DrawVectorLock(IDirect3DDevice9* pDevice, float cx, float cy, float sz, bool locked, DWORD fillColor, DWORD outlineColor);
    static void DrawVectorFuelPump(IDirect3DDevice9* pDevice, float cx, float cy, float sz, DWORD color);
    static void DrawHeadlightIndicator(IDirect3DDevice9* pDevice, float cx, float cy, float radius, bool lightsOn);
    static void DrawEngineIndicator(IDirect3DDevice9* pDevice, float cx, float cy, float radius, bool engineOn);
    static void DrawTextWithOutline(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD outlineColor = 0xFF000000, DWORD format = DT_LEFT | DT_SINGLELINE, float outlineDist = 1.5f);
    static void DrawTextWithShadow(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD format = DT_LEFT | DT_SINGLELINE);

    static void DrawPulse(IDirect3DDevice9* dev, float x, float y, float s, int speed,
                          int hp, int fuel, bool locked, bool lights, bool engine, float distance,
                          ID3DXFont* number, ID3DXFont* smallFont);
    static void DrawDigitalBold(IDirect3DDevice9* dev, float x, float y, float s, int speed,
                                int hp, int fuel, bool locked, bool lights, bool engine, float distance,
                                ID3DXFont* spdFont, ID3DXFont* unitFont, ID3DXFont* hpFont, ID3DXFont* odoFont, ID3DXFont* kmFont);
private:
    static ID3DXFont* s_pFontSpeed;
    static ID3DXFont* s_pFontSpeedLight;
    static ID3DXFont* s_pFontMedium;
    static ID3DXFont* s_pFontUnit;
    static ID3DXFont* s_pFontGear;
    static ID3DXFont* s_pFontSmall;
    static ID3DXFont* s_pFontOdo;

    // Dedicated CSS/SVG EM-sized fonts for Minimal Arc (Style 5)
    static ID3DXFont* s_pFontMinNum;
    static ID3DXFont* s_pFontMinUnit;
    static ID3DXFont* s_pFontMinOdo;
    static ID3DXFont* s_pFontMinTiny;
    static ID3DXFont* s_pFontStripNum;

    // Dedicated fonts for Plain (Style 7)
    static ID3DXFont* s_pFontPlainNum;
    static ID3DXFont* s_pFontPlainUnit;
    static ID3DXFont* s_pFontPlainOdo;
    static ID3DXFont* s_pFontPlainLabel;

    // Dedicated fonts for Digital Bold (Style 9)
    static ID3DXFont* s_pFontBoldSpd;
    static ID3DXFont* s_pFontBoldUnit;
    static ID3DXFont* s_pFontBoldHp;
    static ID3DXFont* s_pFontBoldOdo;
    static ID3DXFont* s_pFontBoldKm;

    static bool s_fontsLoaded;
    static float s_lastFontScale;
    static float s_smoothedSpeed;
    static float s_smoothedRpm;
    static float s_simulatedFuel;

    static void RenderLinearCluster(IDirect3DDevice9* pDevice, class CVehicle* pVeh, float scale, float screenW, float screenH,
                                   int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist);
    static void RenderGta6Cluster(IDirect3DDevice9* pDevice, class CVehicle* pVeh, float scale, float screenW, float screenH,
                                 int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist);
    static void RenderClassicAnalogCluster(IDirect3DDevice9* pDevice, class CVehicle* pVeh, float scale, float screenW, float screenH,
                                          int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist);
    static void RenderRacingCluster(IDirect3DDevice9* pDevice, class CVehicle* pVeh, float scale, float screenW, float screenH,
                                   int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist);
    static void RenderLimeArcCluster(IDirect3DDevice9* pDevice, class CVehicle* pVeh, float scale, float screenW, float screenH,
                                    int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist);
    static void RenderMinimalArcCluster(IDirect3DDevice9* pDevice, class CVehicle* pVeh, float scale, float screenW, float screenH,
                                       int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist);
    static void RenderLinearStripCluster(IDirect3DDevice9* pDevice, class CVehicle* pVeh, float scale, float screenW, float screenH,
                                        int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist);
    static void RenderPlainCluster(IDirect3DDevice9* pDevice, class CVehicle* pVeh, float scale, float screenW, float screenH,
                                   int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist);
};
