#pragma once

class Config
{
public:
    static void Load();
    static void Save();
    static void ResetToDefaults();

    static const char* GetModuleDir();
    static const char* GetIniPath();

    // Master & feature toggles
    static bool  GetEnabled();
    static void  SetEnabled(bool v);

    // 0 = Undercar, 1 = Side Tubes, 2 = 4-Side Wrap
    static int   GetGlowStyle();
    static void  SetGlowStyle(int v);

    static bool  GetHotCore();
    static void  SetHotCore(bool v);

    static bool  GetDaytimeDimming();
    static void  SetDaytimeDimming(bool v);

    static bool  GetBreathingPulse();
    static void  SetBreathingPulse(bool v);

    static bool  GetRimBounce();
    static void  SetRimBounce(bool v);

    // 0 = Modern LED, 1 = Vanilla RGB
    static int   GetColorMode();
    static void  SetColorMode(int v);

    // Tuning sliders
    static float GetBrightness();       // 0.20 .. 1.80 (default 1.00)
    static void  SetBrightness(float v);

    static float GetWidthSpread();      // 0.75 .. 1.60 (default 1.20)
    static void  SetWidthSpread(float v);

    static float GetLengthSpread();     // 0.55 .. 1.25 (default 0.88)
    static void  SetLengthSpread(float v);

    static float GetCoreIntensity();    // 0.00 .. 1.00 (default 0.35)
    static void  SetCoreIntensity(float v);

    static float GetProjectionDepth();  // 1.00 .. 4.50 (default 2.60)
    static void  SetProjectionDepth(float v);

    static bool  GetEnableLog();
    static void  SetEnableLog(bool v);
};
