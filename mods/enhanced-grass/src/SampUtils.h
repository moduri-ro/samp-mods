#pragma once
#include <windows.h>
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
    static void Initialize();
    static SampVersion GetSampVersion();
    static bool IsSampAvailable();
    static bool IsInputActive();
    static bool RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*));
    static bool AddClientCommand(const char* cmdName, void(__cdecl* pFunc)(const char*));
    static void ProcessChatCommands();
    static void AddChatMessage(const char* message, DWORD color = 0xFFFFFFFF);
    static void ToggleCursor(bool bShow);
};
