#include "SampUtils.h"
#include "game_sa/CTimer.h"
#include "game_sa/CMenuManager.h"
#include <cstdint>
#include <vector>
#include <string>
#include <safetyhook.hpp>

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
    return GetModuleHandleA("samp.dll") != NULL;
}

bool SampUtils::IsInputActive()
{
    if (CTimer::m_UserPause || FrontEndMenuManager.m_bMenuActive)
        return true;

    HMODULE hSF = GetModuleHandleA("SAMPFUNCS.asi");
    if (hSF)
    {
        typedef bool(__thiscall* tIsConsoleOpened)(void*);
        static tIsConsoleOpened s_pfnIsConsoleOpened = reinterpret_cast<tIsConsoleOpened>(
            GetProcAddress(hSF, "?isConsoleOpened@SAMPFUNCS@@QAE_NXZ"));
        if (s_pfnIsConsoleOpened && s_pfnIsConsoleOpened(nullptr))
            return true;
    }

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return false;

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
        if (inputPtrOffset != 0)
        {
            uintptr_t* ppInput = reinterpret_cast<uintptr_t*>((uintptr_t)hSamp + inputPtrOffset);
            if (ppInput && *ppInput)
            {
                int* pEnabled = reinterpret_cast<int*>(*ppInput + 0x14E0);
                if (pEnabled && *pEnabled != 0)
                    return true;
            }
        }

        if (dialogPtrOffset != 0)
        {
            uintptr_t* ppDialog = reinterpret_cast<uintptr_t*>((uintptr_t)hSamp + dialogPtrOffset);
            if (ppDialog && *ppDialog)
            {
                int* pActive = reinterpret_cast<int*>(*ppDialog + 0x28);
                if (pActive && *pActive != 0)
                    return true;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }

    return false;
}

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
                return;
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
    case SampVersion::DL: sendOffset = 0x69340; break;
    default: return;
    }

    void* target = reinterpret_cast<void*>((uintptr_t)hSamp + sendOffset);
    s_hookCInputSend = safetyhook::create_inline(target, Hooked_CInput_Send);
    if (s_hookCInputSend)
    {
        s_sendHookInstalled = true;
    }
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
            return cmd.registered;
        }
    }

    QueuedCommand qc;
    qc.name = cmdName;
    qc.pFunc = pFunc;
    qc.registered = false;
    s_queuedCommands.push_back(qc);

    ProcessChatCommands();
    return s_queuedCommands.back().registered;
}

bool SampUtils::AddClientCommand(const char* cmdName, void(__cdecl* pFunc)(const char*))
{
    return RegisterChatCommand(cmdName, pFunc);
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
    case SampVersion::DL:
        inputPtrOffset = 0x2ACA14;
        addCmdOffset = 0x691B0;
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

void SampUtils::AddChatMessage(const char* message, DWORD color)
{
    if (!message || message[0] == '\0')
        return;

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return;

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
                typedef void(__thiscall* tAddMessage)(void*, DWORD, const char*);
                tAddMessage pAddMsg = reinterpret_cast<tAddMessage>((uintptr_t)hSamp + addMessageOffset);
                pAddMsg(*ppChat, color, message);
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }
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
        gamePtrOffset = 0x26EA34;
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
            ToggleFunc(*ppGame, bShow ? 3 : 0, !bShow);

            if (!bShow && unlockCamOffset)
            {
                tUnlockCam UnlockFunc = reinterpret_cast<tUnlockCam>((uintptr_t)hSamp + unlockCamOffset);
                UnlockFunc(*ppGame);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

void SampUtils::Initialize()
{
    GetSampVersion();
}
