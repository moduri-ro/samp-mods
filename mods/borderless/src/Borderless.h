#pragma once
#include <string>

class Borderless
{
public:
    static void ApplyLiveWindowPlacement(bool forceForeground);
    static void ApplyUnlockFpsLive();

    static int         GetMonitorCount();
    static std::string GetMonitorLabel(int index);
    static void        GetCurrentDesktopSize(int& outW, int& outH);

    static bool IsRestartRequired();
};
