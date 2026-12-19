#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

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

class SampUtils
{
public:
    static SampVersion GetSampVersion();
    static bool IsSampAvailable();
    static bool IsInputActive(bool* chatOnly = nullptr);
    static bool IsSampCursorActive();
    static bool IsScoreboardOpen();
    static std::string GetServerHostName();

    static bool RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*));
    static bool AddChatMessage(const char* message, DWORD color = 0xFFFFFFFF);
    static void ToggleCursor(bool bShow);
    static void FreezeGameControls(bool freeze);
};
