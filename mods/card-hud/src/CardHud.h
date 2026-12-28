#pragma once
#include <d3d9.h>
#include <d3dx9.h>
#include <string>
#include "Config.h"

class CardHud
{
public:
    static void Initialize();
    static void Shutdown();
    static void Update();
    static void Render();
    static void RecordFpsFrame();
    static void OnLostDevice();
    static void OnResetDevice();

    static IDirect3DTexture9* GetFistTexture(IDirect3DDevice9* pDevice, int style = -1);
    static IDirect3DTexture9* GetWeaponTexture(IDirect3DDevice9* pDevice, class CPlayerPed* pPed);
    static IDirect3DTexture9* GetGameWeaponTexture(int weaponType);
    static IDirect3DTexture9* GetRpgMascotTexture(IDirect3DDevice9* pDevice, int style = -1);
    static IDirect3DTexture9* GetRpgBorderTexture(IDirect3DDevice9* pDevice, int style = -1);
    static IDirect3DTexture9* GetRpgMoonTexture(IDirect3DDevice9* pDevice);
    static IDirect3DTexture9* GetRpgSunTexture(IDirect3DDevice9* pDevice);
    static IDirect3DTexture9* GetCurrentWeatherTexture(IDirect3DDevice9* pDevice, int displayHour);
    static void TriggerRpgSheen();
    static void TriggerRpgBorderSweep();
    static void DrawSheenEffect(IDirect3DDevice9* pDevice, IDirect3DTexture9* pTexture, float x, float y, float w, float h, float scale);
    static void DrawBorderLightEffect(IDirect3DDevice9* pDevice, IDirect3DTexture9* pBorderTexture, float x, float y, float w, float h, float scale, int overrideMode = -1);
    static std::string FormatMoneyCommas(int money);
    static std::string GetLiveClockTime();
    static std::string GetLiveClockSeconds();

private:
    friend class SettingsMenu;
    static void EnsureFonts(IDirect3DDevice9* pDevice, UINT viewportHeight = 0);
    static void ReleaseFonts();
    static void InstallHudHooks();
    static void RestoreHudHooks();

    static void RenderCardHud(IDirect3DDevice9* pDevice, class CPlayerPed* pPed, float scale, float screenW);
    static void RenderMinimalistHud(IDirect3DDevice9* pDevice, class CPlayerPed* pPed, float scale, float screenW);
    static void RenderGta6Hud(IDirect3DDevice9* pDevice, class CPlayerPed* pPed, float scale, float screenW);
    static void RenderRpgHud(IDirect3DDevice9* pDevice, class CPlayerPed* pPed, float scale, float screenW);
    static void RenderEssentialHud(IDirect3DDevice9*, class CPlayerPed*, float, float);
    static void RenderDigitalBoldHud(IDirect3DDevice9* pDevice, class CPlayerPed* pPed, float scale, float screenW);
    static void RenderAdminReportsBadge(IDirect3DDevice9* pDevice, float rightEdge, float curY, float scale);
    static void RenderFPSCounter(IDirect3DDevice9* pDevice, float scale);

    static void EnsureFistTextures(IDirect3DDevice9* pDevice);
    static void ReleaseFistTextures();
    static void EnsureCustomWeaponTextures(IDirect3DDevice9* pDevice, int weaponType);
    static void ReleaseCustomWeaponTextures();

    static void DrawFilledRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color);
    static void DrawBorderRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color);
    static void DrawRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float radius, DWORD color);
    static void DrawHalfRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float radius, bool roundLeft, bool roundRight, DWORD color);
    static void DrawUnifiedHpArmourBar(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float hpRatio, float apRatio, DWORD hpColor, DWORD apColor);
    static void DrawRoundedBorder(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float radius, float thickness, DWORD color);
    static void DrawCircleSolid(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD color, int segments = 24);
    static void DrawCircleBorder(IDirect3DDevice9* pDevice, float cx, float cy, float radius, float thickness, DWORD color, int segments = 24);
    static void DrawVectorStar(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD fillColor, DWORD outlineColor);
    static void DrawVectorShield(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD fillColor, DWORD outlineColor);
    static void DrawVectorHeart(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD fillColor, DWORD outlineColor);
    static void DrawVectorBullet(IDirect3DDevice9* pDevice, float cx, float cy, float w, float h, DWORD color, DWORD outlineColor);
    static void DrawVectorLightning(IDirect3DDevice9* pDevice, float cx, float cy, float w, float h, DWORD fillColor, DWORD outlineColor);
    static void DrawVectorEye(IDirect3DDevice9* pDevice, float cx, float cy, float sz, DWORD fillColor, DWORD outlineColor);
    static void DrawVectorOxygen(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD fillColor, DWORD outlineColor);
    static void DrawPill(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD fillColor, DWORD outlineColor);
    static std::string FormatMoneySpaces(int money);
    static std::string FormatMoneyDots(int money);
    static void DrawTexturedRect(IDirect3DDevice9* pDevice, IDirect3DTexture9* pTexture, float x, float y, float w, float h, DWORD color = 0xFFFFFFFF);
    static void DrawTextWithOutline(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD outlineColor = 0xFF000000, DWORD format = DT_LEFT | DT_SINGLELINE, float outlineDist = 1.5f);
    static void DrawTextWithShadow(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD format = DT_LEFT | DT_SINGLELINE);
    static void DrawTextWithSoftShadow(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, BYTE shadowAlpha = 140, DWORD format = DT_LEFT | DT_SINGLELINE);
    static void DrawTextWithCrispOutline(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD outlineColor = D3DCOLOR_ARGB(235, 0, 0, 0), DWORD format = DT_LEFT | DT_SINGLELINE);

    static int GetPlayerWantedLevelSafe(class CPlayerPed* pPed);

    static ID3DXFont* s_pFontClock;
    static ID3DXFont* s_pFontDate;
    static ID3DXFont* s_pFontMoney;
    static ID3DXFont* s_pFontWeaponClip;
    static ID3DXFont* s_pFontLabel;
    static ID3DXFont* s_pFontMetaVal;
    static ID3DXFont* s_pFontSmall;
    static ID3DXFont* s_pFontFps[3];
    static ID3DXFont* s_pFontBoldTime;
    static ID3DXFont* s_pFontBoldCash;
    static ID3DXFont* s_pFontBoldHp;
    static ID3DXFont* s_pFontBoldInfo;
    static ID3DXFont* s_pFontBoldMicro;

    static IDirect3DTexture9* s_pFistTextures[Config::NUM_FIST_STYLES];
    static constexpr int MAX_CUSTOM_WEAPONS = 70;
    static IDirect3DTexture9* s_pCustomWeaponTextures[MAX_CUSTOM_WEAPONS];
    static bool s_customWeaponChecked[MAX_CUSTOM_WEAPONS];

    static IDirect3DTexture9* s_pRpgMascotTexture;
    static IDirect3DTexture9* s_pRpgMascotTextures[Config::NUM_RPG_MASCOT_STYLES];
    static IDirect3DTexture9* s_pRpgBorderTexture;
    static IDirect3DTexture9* s_pRpgBorderTextures[Config::NUM_RPG_MASCOT_STYLES];
    static IDirect3DTexture9* s_pRpgMoonTexture;
    static IDirect3DTexture9* s_pRpgMoonGoldTexture;
    static IDirect3DTexture9* s_pRpgMoonCloudTexture;
    static IDirect3DTexture9* s_pRpgSunTexture;
    static IDirect3DTexture9* s_pRpgSunCloudTexture;
    static IDirect3DTexture9* s_pRpgRainTexture;
    static IDirect3DTexture9* s_pRpgCloudTexture;
    static IDirect3DTexture9* s_pRpgFogTexture;
    static IDirect3DTexture9* s_pRpgHeartTexture;
    static IDirect3DTexture9* s_pRpgShieldTexture;
    static IDirect3DTexture9* s_pRpgStarTexture;
    static IDirect3DTexture9* s_pRpgCashTexture;
    static IDirect3DTexture9* s_pRpgOxygenTexture;
    static IDirect3DTexture9* s_pRpgFistCleanTexture;
    static IDirect3DTexture9* s_pBoldAvatarCircleTex;
    static IDirect3DTexture9* s_pBoldGlassBoxTex;
    static IDirect3DTexture9* s_pBoldHeartTex;
    static IDirect3DTexture9* s_pBoldCashCoinTex;
    static IDirect3DTexture9* s_pBoldSoftGlowTex;
    static void EnsureRpgTextures(IDirect3DDevice9* pDevice);
    static void EnsureBoldHudTextures(IDirect3DDevice9* pDevice);
    static void ReleaseRpgTextures();

    static bool s_fontsLoaded;
    static float s_lastLoadedFontScale;
    static bool s_hooked;
    static BYTE s_origPlayerInfoByte;
    static BYTE s_origWantedByte;
};
