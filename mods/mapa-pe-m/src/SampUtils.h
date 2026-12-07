#pragma once
#include <windows.h>
#include <vector>

enum class SampVersion
{
    Unknown,
    R1,
    R2,
    R3,
    R4,
    R5,
    DL
};

struct SampGangZoneInfo
{
    float minX;
    float minY;
    float maxX;
    float maxY;
    DWORD color;     // SA-MP ABGR format
    DWORD altColor;  // Flashing color (if altColor != color, zone is flashing)
};

class SampUtils
{
public:
    static SampVersion GetSampVersion();
    static bool IsSampAvailable() { return GetModuleHandleA("samp.dll") != NULL; }
    static bool IsInputActive();
    static bool RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*));
    static bool AddChatMessage(const char* message, DWORD color = 0xFFFFFFFF);
    static void ToggleCursor(bool bShow);
    static void GetGangZones(std::vector<SampGangZoneInfo>& outZones);
};
