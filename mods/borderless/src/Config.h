#pragma once
#include <string>

class Config
{
public:
    // 0 = Off (Exclusive Fullscreen, requires restart)
    // 1 = Borderless Fullscreen (Default)
    // 2 = Windowed (Centered bordered window)
    static void Load();
    static void Save();
    static void ResetToDefaults();

    static int  GetMode();
    static void SetMode(int mode);
    static int  GetStartupMode();

    static int  GetMonitorIndex();
    static void SetMonitorIndex(int idx);

    static int  GetWindowedPreset(); // 0 = 1280x720, 1 = 1600x900, 2 = 1920x1080
    static void SetWindowedPreset(int preset);
    static void GetWindowedSize(int& outW, int& outH);

    static bool GetUnlockFps();
    static void SetUnlockFps(bool v);

    static bool GetTabGuard();
    static void SetTabGuard(bool v);

    static bool GetAltEnterHotkey();
    static void SetAltEnterHotkey(bool v);

    static bool GetTaskbarFix();
    static void SetTaskbarFix(bool v);

    static const std::string& GetIniPath();
    static const std::string& GetModuleDir();
};
