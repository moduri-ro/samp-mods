/*****************************************************************************
 *
 *  PROJECT:     DefinitiveMinimap
 *  FILE:        src/core/SampUtils.h
 *  PURPOSE:     SA-MP multi-version detection, chat commands, and input hooks
 *
 *****************************************************************************/

#pragma once

#include <windows.h>
#include <string>
#include <vector>

struct SampGangZoneInfo
{
    float minX;
    float minY;
    float maxX;
    float maxY;
    DWORD color;    // ABGR (0xAABBGGRR) from SA-MP CGangZonePool
    DWORD altColor; // ABGR flash color while zone is flashing
};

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
    static bool RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*));
    static void ProcessChatCommands();
    static bool AddChatMessage(const char* message, DWORD color = 0xFFFFFFFF);
    static void ToggleCursor(bool bShow);
    static void FreezeGameControls(bool freeze);
    static void GetGangZones(std::vector<SampGangZoneInfo>& outZones);
};
