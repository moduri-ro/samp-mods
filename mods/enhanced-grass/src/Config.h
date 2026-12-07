#pragma once
#include <string>
#include <windows.h>
#include <cstdint>

class Config
{
public:
    static bool Load();
    static void Save();
    static void ResetToDefaults();

    static uint32_t GetRevision() { return s_revision; }
    static void BumpRevision() { ++s_revision; }

    // User-facing clean settings (6 INI keys under [Grass])
    static bool IsEnabled() { return s_enabled; }
    static void SetEnabled(bool v) { s_enabled = v; Save(); }

    static float GetViewDistance() { return s_viewDistance; }
    static void SetViewDistance(float v) { if (s_viewDistance != v) { s_viewDistance = v; ++s_revision; Save(); } }

    static float GetDensityScale() { return s_densityScale; }
    static void SetDensityScale(float v) { if (s_densityScale != v) { s_densityScale = v; ++s_revision; Save(); } }

    static float GetHeightScale() { return s_heightScale; }
    static void SetHeightScale(float v) { if (s_heightScale != v) { s_heightScale = v; ++s_revision; Save(); } }

    static float GetWindScale() { return s_windScale; }
    static void SetWindScale(float v) { s_windScale = v; Save(); }

    static bool GetTrample() { return s_trample; }
    static void SetTrample(bool v) { s_trample = v; Save(); }

    // 0 = Fresh Green (default), 1 = Warm Olive
    static int  GetColorTone() { return s_colorTone; }
    static void SetColorTone(int v) { s_colorTone = (v != 0) ? 1 : 0; Save(); }

    // Internal engine accessors derived cleanly from the 6 user settings
    static int   GetLanguage()        { return 0; }
    static bool  GetNatural3DTuft()   { return true; }
    static bool  GetOwnTexture()      { return true; }
    static bool  GetBackfaceCull()    { return true; }
    static float GetDensity()         { return s_densityScale * 4.00f; }
    static float GetOpacity()         { return 6.00f; }
    static float GetBrightness()      { return 1.00f; }
    static float GetHeight()          { return s_heightScale * 0.92f; }
    static float GetWidth()           { return 3.00f; }
    static float GetWidthVariation()  { return 1.50f; }
    static float GetHeightVariation() { return 0.20f; }
    static float GetFanOut()          { return 1.00f; }
    static bool  GetSlope()           { return true; }
    static float GetSlopeTilt()       { return 1.00f; }
    static float GetMaxSlope()        { return 65.0f; }
    static bool  GetAO()              { return false; }
    static float GetAOStrength()      { return 0.00f; }
    static bool  GetWind()            { return s_windScale > 0.01f; }
    static float GetWindStrength()    { return s_windScale * 4.00f; }
    static bool  GetFarGrass()        { return s_viewDistance > 75.0f; }
    static float GetFarDistance()     { return s_viewDistance; }
    static float GetFarDensity()      { return s_densityScale * 4.00f; }
    static float GetBacklight()       { return 0.65f; }
    static float GetVolume()          { return 0.35f; }
    static float GetColourVariation() { return 0.50f; }
    static float GetClumps()          { return 0.50f; }
    static float GetTrampleTime()     { return 25.0f; }
    static float GetInteractRadius()  { return 1.35f; }
    static float GetInteractStrength(){ return 1.10f; }

    static std::string GetGameRootDir();
    static std::string GetModuleDir();
    static std::string GetIniPath();
    static std::string GetLogPath();

private:
    static uint32_t s_revision;
    static bool  s_enabled;
    static float s_viewDistance;
    static float s_densityScale;
    static float s_heightScale;
    static float s_windScale;
    static bool  s_trample;
    static int   s_colorTone;
};
