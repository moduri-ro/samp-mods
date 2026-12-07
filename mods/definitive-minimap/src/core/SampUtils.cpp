/*****************************************************************************
 *
 *  PROJECT:     DefinitiveMinimap
 *  FILE:        src/core/SampUtils.cpp
 *  PURPOSE:     SA-MP multi-version detection, chat commands, and input hooks
 *
 *****************************************************************************/

#include "pch.h"
#include "SampUtils.h"
#include "CTimer.h"
#include "CMenuManager.h"
#include <cstdint>
#include <vector>
#include <string>
#include "safetyhook.hpp"

namespace
{
    struct QueuedCommand
    {
        std::string name;
        void(__cdecl* pFunc)(const char*);
        bool registered;
    };
    static std::vector<QueuedCommand> s_queuedCommands;
    static safetyhook::InlineHook s_hookCInputSend;

    static void __fastcall Hooked_CInput_Send(void* pThis, void* /*edx*/, const char* szString)
    {
        if (szString && szString[0] == '/')
        {
            const char* p = szString + 1;
            while (*p == ' ') p++;

            char cmdName[64];
            size_t len = 0;
            while (p[len] && p[len] != ' ' && len < sizeof(cmdName) - 1)
            {
                cmdName[len] = p[len];
                len++;
            }
            cmdName[len] = '\0';

            const char* params = p + len;
            while (*params == ' ') params++;

            for (const auto& cmd : s_queuedCommands)
            {
                if (_stricmp(cmd.name.c_str(), cmdName) == 0)
                {
                    if (cmd.pFunc)
                    {
                        cmd.pFunc(params);
                    }
                    return; // Intercepted! Do NOT forward to server!
                }
            }
        }

        s_hookCInputSend.thiscall<void>(pThis, szString);
    }

    static void InstallSendHook()
    {
        static bool s_sendHookInstalled = false;
        if (s_sendHookInstalled) return;

        HMODULE hSamp = GetModuleHandleA("samp.dll");
        if (!hSamp) return;

        const SampVersion ver = SampUtils::GetSampVersion();
        uintptr_t sendOffset = 0;
        switch (ver)
        {
        case SampVersion::R1: sendOffset = 0x65C60; break;
        case SampVersion::R2: sendOffset = 0x65D30; break;
        case SampVersion::R3: sendOffset = 0x69190; break;
        case SampVersion::R4: sendOffset = 0x698A0; break;
        case SampVersion::R5: sendOffset = 0x69900; break;
        default: return;
        }

        void* target = reinterpret_cast<void*>((uintptr_t)hSamp + sendOffset);
        s_hookCInputSend = safetyhook::create_inline(target, Hooked_CInput_Send);
        if (s_hookCInputSend)
        {
            s_sendHookInstalled = true;
        }
    }
}

SampVersion SampUtils::GetSampVersion()
{
    static SampVersion s_version = SampVersion::Unknown;
    static bool s_checked = false;

    if (s_checked)
        return s_version;

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return SampVersion::Unknown;

    __try
    {
        PIMAGE_DOS_HEADER dos = reinterpret_cast<PIMAGE_DOS_HEADER>(hSamp);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE)
            return SampVersion::Unknown;

        PIMAGE_NT_HEADERS nt = reinterpret_cast<PIMAGE_NT_HEADERS>((uintptr_t)hSamp + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE)
            return SampVersion::Unknown;

        const DWORD ep = nt->OptionalHeader.AddressOfEntryPoint;
        if (ep == 0x31DF13)
            s_version = SampVersion::R1;
        else if (ep == 0x3195DD)
            s_version = SampVersion::R2;
        else if (ep == 0xCC4D0)
            s_version = SampVersion::R3;
        else if (ep == 0xCBCB0 || ep == 0xCBCD0)
            s_version = SampVersion::R4;
        else if (ep == 0xCBC90)
            s_version = SampVersion::R5;
        else if (ep == 0xFDB60)
            s_version = SampVersion::DL;

        s_checked = true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return SampVersion::Unknown;
    }

    return s_version;
}

bool SampUtils::IsSampAvailable()
{
    return GetSampVersion() != SampVersion::Unknown;
}

bool SampUtils::IsInputActive()
{
    if (CTimer::m_UserPause || FrontEndMenuManager.m_bMenuActive)
        return true;

    static HMODULE s_hSF = nullptr;
    static DWORD   s_lastSfCheckTick = 0;
    if (!s_hSF)
    {
        const DWORD now = GetTickCount();
        if (s_lastSfCheckTick == 0 || (now - s_lastSfCheckTick) >= 1000)
        {
            s_lastSfCheckTick = now ? now : 1;
            s_hSF = GetModuleHandleA("SAMPFUNCS.asi");
        }
    }
    if (s_hSF)
    {
        typedef bool(__thiscall* tIsConsoleOpened)(void*);
        static tIsConsoleOpened s_pfnIsConsoleOpened = reinterpret_cast<tIsConsoleOpened>(
            GetProcAddress(s_hSF, "?isConsoleOpened@SAMPFUNCS@@QAE_NXZ"));
        if (s_pfnIsConsoleOpened)
        {
            __try
            {
                if (s_pfnIsConsoleOpened(nullptr))
                    return true;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }
        }
    }

    static HMODULE s_hSamp = nullptr;
    static DWORD   s_lastSampCheckTick = 0;
    if (!s_hSamp)
    {
        const DWORD now = GetTickCount();
        if (s_lastSampCheckTick == 0 || (now - s_lastSampCheckTick) >= 1000)
        {
            s_lastSampCheckTick = now ? now : 1;
            s_hSamp = GetModuleHandleA("samp.dll");
        }
    }
    if (!s_hSamp)
        return false;
    HMODULE hSamp = s_hSamp;

    const SampVersion ver = GetSampVersion();
    if (ver == SampVersion::Unknown)
        return false;

    uintptr_t inputPtrOffset = 0;
    uintptr_t dialogPtrOffset = 0;

    switch (ver)
    {
    case SampVersion::R1:
        inputPtrOffset = 0x21A0E8;
        dialogPtrOffset = 0x21A0B8;
        break;
    case SampVersion::R2:
        inputPtrOffset = 0x21A0F0;
        dialogPtrOffset = 0x21A0C0;
        break;
    case SampVersion::R3:
        inputPtrOffset = 0x26E8CC;
        dialogPtrOffset = 0x26E898;
        break;
    case SampVersion::R4:
        inputPtrOffset = 0x26EA0C;
        dialogPtrOffset = 0x26E9D8;
        break;
    case SampVersion::R5:
        inputPtrOffset = 0x26EB84;
        dialogPtrOffset = 0x26EB50;
        break;
    case SampVersion::DL:
        inputPtrOffset = 0x2ACA14;
        dialogPtrOffset = 0x2AC9E0;
        break;
    default:
        return false;
    }

    __try
    {
        // 1. Check chat input (CInput::m_bEnabled at +0x14E0)
        void** ppInput = reinterpret_cast<void**>((uintptr_t)hSamp + inputPtrOffset);
        if (ppInput && *ppInput)
        {
            int* pInputEnabled = reinterpret_cast<int*>((uintptr_t)*ppInput + 0x14E0);
            if (pInputEnabled && *pInputEnabled != 0)
                return true;
        }

        // 2. Check active dialog (CDialog::m_bIsActive at +0x28)
        void** ppDialog = reinterpret_cast<void**>((uintptr_t)hSamp + dialogPtrOffset);
        if (ppDialog && *ppDialog)
        {
            int* pDialogActive = reinterpret_cast<int*>((uintptr_t)*ppDialog + 0x28);
            if (pDialogActive && *pDialogActive != 0)
                return true;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }

    return false;
}

bool SampUtils::RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*))
{
    if (!cmdName || !pFunc)
        return false;

    for (auto& cmd : s_queuedCommands)
    {
        if (_stricmp(cmd.name.c_str(), cmdName) == 0)
        {
            cmd.pFunc = pFunc;
            return true;
        }
    }

    QueuedCommand qc;
    qc.name = cmdName;
    qc.pFunc = pFunc;
    qc.registered = false;
    s_queuedCommands.push_back(qc);

    ProcessChatCommands();
    return true;
}

void SampUtils::ProcessChatCommands()
{
    InstallSendHook();

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return;

    const SampVersion ver = GetSampVersion();
    if (ver == SampVersion::Unknown)
        return;

    uintptr_t inputPtrOffset = 0;
    uintptr_t addCmdOffset = 0;

    switch (ver)
    {
    case SampVersion::R1:
        inputPtrOffset = 0x21A0E8;
        addCmdOffset = 0x65AD0;
        break;
    case SampVersion::R2:
        inputPtrOffset = 0x21A0F0;
        addCmdOffset = 0x65BA0;
        break;
    case SampVersion::R3:
        inputPtrOffset = 0x26E8CC;
        addCmdOffset = 0x69000;
        break;
    case SampVersion::R4:
        inputPtrOffset = 0x26EA0C;
        addCmdOffset = 0x69710;
        break;
    case SampVersion::R5:
        inputPtrOffset = 0x26EB84;
        addCmdOffset = 0x69770;
        break;
    default:
        return;
    }

    __try
    {
        void** ppInput = reinterpret_cast<void**>((uintptr_t)hSamp + inputPtrOffset);
        if (!ppInput || !*ppInput)
            return;

        typedef void(__cdecl* CMDPROC)(const char*);
        typedef void(__thiscall* tAddCmd)(void*, const char*, CMDPROC);

        tAddCmd AddCmd = reinterpret_cast<tAddCmd>((uintptr_t)hSamp + addCmdOffset);
        for (auto& cmd : s_queuedCommands)
        {
            if (!cmd.registered)
            {
                AddCmd(*ppInput, cmd.name.c_str(), cmd.pFunc);
                cmd.registered = true;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

bool SampUtils::AddChatMessage(const char* message, DWORD color)
{
    if (!message || message[0] == '\0')
        return false;

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return false;

    const SampVersion ver = GetSampVersion();
    uintptr_t chatPtrOffset = 0;
    uintptr_t addMessageOffset = 0;

    switch (ver)
    {
    case SampVersion::R1:
        chatPtrOffset = 0x21A0E4;
        addMessageOffset = 0x645A0;
        break;
    case SampVersion::R2:
        chatPtrOffset = 0x21A0EC;
        addMessageOffset = 0x64670;
        break;
    case SampVersion::R3:
        chatPtrOffset = 0x26E8C8;
        addMessageOffset = 0x679F0;
        break;
    case SampVersion::R4:
        chatPtrOffset = 0x26EA08;
        addMessageOffset = 0x68130;
        break;
    case SampVersion::R5:
        chatPtrOffset = 0x26EB80;
        addMessageOffset = 0x68170;
        break;
    case SampVersion::DL:
        chatPtrOffset = 0x2ACA10;
        addMessageOffset = 0x67B50;
        break;
    default:
        break;
    }

    if (chatPtrOffset && addMessageOffset)
    {
        __try
        {
            void** ppChat = reinterpret_cast<void**>((uintptr_t)hSamp + chatPtrOffset);
            if (ppChat && *ppChat)
            {
                char safeBuf[145];
                if (strlen(message) > 144)
                {
                    strncpy_s(safeBuf, message, 144);
                    safeBuf[144] = '\0';
                    message = safeBuf;
                }

                typedef void(__thiscall* tAddMessage)(void*, DWORD, const char*);
                tAddMessage pAddMsg = reinterpret_cast<tAddMessage>((uintptr_t)hSamp + addMessageOffset);
                pAddMsg(*ppChat, color, message);
                return true;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }
    return false;
}

void SampUtils::ToggleCursor(bool bShow)
{
    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return;

    const SampVersion ver = GetSampVersion();
    uintptr_t gamePtrOffset = 0;
    uintptr_t toggleCursorOffset = 0;
    uintptr_t unlockCamOffset = 0;

    switch (ver)
    {
    case SampVersion::R1:
        gamePtrOffset = 0x21A10C;
        toggleCursorOffset = 0x9BD30;
        unlockCamOffset = 0x9BC10;
        break;
    case SampVersion::R2:
        gamePtrOffset = 0x21A114;
        toggleCursorOffset = 0x9BDD0;
        unlockCamOffset = 0x9BCB0;
        break;
    case SampVersion::R3:
        gamePtrOffset = 0x26E8F4;
        toggleCursorOffset = 0x9FFE0;
        unlockCamOffset = 0x9FEC0;
        break;
    case SampVersion::R4:
        gamePtrOffset = 0x26EA24;
        toggleCursorOffset = 0xA0720;
        unlockCamOffset = 0xA0600;
        break;
    case SampVersion::R5:
        gamePtrOffset = 0x26EBAC;
        toggleCursorOffset = 0xA06F0;
        unlockCamOffset = 0xA05D0;
        break;
    case SampVersion::DL:
        gamePtrOffset = 0x2ACA3C;
        toggleCursorOffset = 0xA0530;
        unlockCamOffset = 0xA0410;
        break;
    default:
        return;
    }

    __try
    {
        void** ppGame = reinterpret_cast<void**>((uintptr_t)hSamp + gamePtrOffset);
        if (ppGame && *ppGame)
        {
            typedef void(__thiscall* tToggleCursor)(void*, int, bool);
            typedef void(__thiscall* tUnlockCam)(void*);

            tToggleCursor ToggleFunc = reinterpret_cast<tToggleCursor>((uintptr_t)hSamp + toggleCursorOffset);
            if (bShow)
            {
                // Mode 2 = cursor visible + camera locked (Mode 3 allows camera movement)
                ToggleFunc(*ppGame, 2, false);
                if (unlockCamOffset)
                {
                    tUnlockCam UnlockFunc = reinterpret_cast<tUnlockCam>((uintptr_t)hSamp + unlockCamOffset);
                    UnlockFunc(*ppGame);
                }
            }
            else
            {
                ToggleFunc(*ppGame, 0, true);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

void SampUtils::FreezeGameControls(bool freeze)
{
    __try
    {
        // Pad[0] DisablePlayerControls (0xB73458 + 0x10E)
        *reinterpret_cast<unsigned short*>(0xB73458 + 0x10E) = freeze ? 1 : 0;

        if (freeze)
        {
            // Clear CPad::NewMouseControllerState at 0xB73418
            *reinterpret_cast<float*>(0xB73418 + 0xC) = 0.0f;  // x
            *reinterpret_cast<float*>(0xB73418 + 0x10) = 0.0f; // y
            *reinterpret_cast<float*>(0xB73418 + 0x8) = 0.0f;  // z
            *reinterpret_cast<unsigned char*>(0xB73418 + 0x0) = 0; // lmb
            *reinterpret_cast<unsigned char*>(0xB73418 + 0x1) = 0; // rmb
        }

        // CPad::ClearMouseHistory() at 0x541BD0
        reinterpret_cast<void(__cdecl*)()>(0x541BD0)();
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

namespace
{
#pragma pack(push, 1)
    struct RawSampGangZone
    {
        float fPos[4];
        DWORD dwColor;
        DWORD dwAltColor;
    };

    struct RawSampGangZonePool
    {
        RawSampGangZone* pObject[1024];
        int bNotEmpty[1024];
    };
#pragma pack(pop)
}

void SampUtils::GetGangZones(std::vector<SampGangZoneInfo>& outZones)
{
    outZones.clear();

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return;

    const SampVersion ver = GetSampVersion();
    uintptr_t netGamePtrOffset = 0;
    uintptr_t poolsOffset = 0;
    uintptr_t gangZonePoolOffset = 0;

    switch (ver)
    {
    case SampVersion::R1:
        netGamePtrOffset = 0x21A0F8;
        poolsOffset = 0x3CD;
        gangZonePoolOffset = 0x08;
        break;
    case SampVersion::R2:
        netGamePtrOffset = 0x21A100;
        poolsOffset = 0x3CD;
        gangZonePoolOffset = 0x08;
        break;
    case SampVersion::R3:
        netGamePtrOffset = 0x26E8DC;
        poolsOffset = 0x3DE;
        gangZonePoolOffset = 0x18;
        break;
    case SampVersion::R4:
        netGamePtrOffset = 0x26EA1C;
        poolsOffset = 0x3DE;
        gangZonePoolOffset = 0x18;
        break;
    case SampVersion::R5:
        netGamePtrOffset = 0x26EB94;
        poolsOffset = 0x3DE;
        gangZonePoolOffset = 0x14;
        break;
    case SampVersion::DL:
        netGamePtrOffset = 0x2ACA24;
        poolsOffset = 0x3DE;
        gangZonePoolOffset = 0x18;
        break;
    default:
        return;
    }

    __try
    {
        uintptr_t* ppNetGame = reinterpret_cast<uintptr_t*>((uintptr_t)hSamp + netGamePtrOffset);
        if (!ppNetGame || !*ppNetGame)
            return;

        uintptr_t* ppPools = reinterpret_cast<uintptr_t*>(*ppNetGame + poolsOffset);
        if (!ppPools || !*ppPools)
            return;

        RawSampGangZonePool** ppGZPool = reinterpret_cast<RawSampGangZonePool**>(*ppPools + gangZonePoolOffset);
        if (!ppGZPool || !*ppGZPool)
            return;

        RawSampGangZonePool* pool = *ppGZPool;
        for (int i = 0; i < 1024; ++i)
        {
            if (pool->bNotEmpty[i] && pool->pObject[i])
            {
                RawSampGangZone* gz = pool->pObject[i];
                const float x0 = gz->fPos[0];
                const float y0 = gz->fPos[1];
                const float x1 = gz->fPos[2];
                const float y1 = gz->fPos[3];

                SampGangZoneInfo info{};
                info.minX = (x0 < x1) ? x0 : x1;
                info.maxX = (x0 > x1) ? x0 : x1;
                info.minY = (y0 < y1) ? y0 : y1;
                info.maxY = (y0 > y1) ? y0 : y1;
                info.color = gz->dwColor;
                info.altColor = gz->dwAltColor;
                outZones.push_back(info);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}
