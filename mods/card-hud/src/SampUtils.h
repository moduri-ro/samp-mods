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
    static SampVersion GetSampVersion();
    static bool IsSampAvailable();
    static bool IsInputActive();
    static int GetLocalPlayerId();
    static int GetPlayerPing(int playerId = -1);
    static int GetOnlinePlayersCount();
    static std::string GetServerHostName();
    static std::string GetServerIP();
    static void GetAndSuppressServerClock(bool suppress, std::string& outTime, std::string& outDate);
    static void GetServerClockComponents(bool suppress, std::string& outTime, std::string& outSeconds, std::string& outDate);
    static std::string GetServerClockSourceInfo();
    static bool GetAdminReportsStatus(int& outReports, int& outCheaters);
    static bool GetWantedJailTimer(std::string& outLabel, std::string& outValue, bool& outIsJail);
    static void InstallTextDrawHooks();
    static bool RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*));
    static bool AddChatMessage(const char* message, DWORD color = 0xFFFFFFFF);
    static void ToggleCursor(bool bShow);
};
