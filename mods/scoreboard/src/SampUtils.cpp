#include "SampUtils.h"
#include <cstdio>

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

        PIMAGE_NT_HEADERS nt = reinterpret_cast<PIMAGE_NT_HEADERS>(reinterpret_cast<uintptr_t>(hSamp) + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE)
            return SampVersion::Unknown;

        const DWORD ep = nt->OptionalHeader.AddressOfEntryPoint;
        switch (ep)
        {
        case 0x31DF13: s_version = SampVersion::R1; break;
        case 0x3195DD: s_version = SampVersion::R2; break;
        case 0xCC490:
        case 0xCC4D0:  s_version = SampVersion::R3; break;
        case 0xCBCB0:
        case 0xCBCD0:  s_version = SampVersion::R4; break;
        case 0xCBC90:  s_version = SampVersion::R5; break;
        case 0xFDB60:  s_version = SampVersion::DL; break;
        default:       s_version = SampVersion::Unknown; break;
        }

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

bool SampUtils::IsInputActive(bool* chatOnly)
{
    if (chatOnly) *chatOnly = false;
    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return false;

    // Check GTA pause / menu state
    if (*reinterpret_cast<const uint8_t*>(0x00B7CB49) != 0 || // CTimer::m_UserPause
        *reinterpret_cast<const uint8_t*>(0x00BA67A4 + 0x5C) != 0) // FrontEndMenuManager.m_bMenuActive
    {
        return true;
    }

    // Check SAMPFUNCS console if loaded
    HMODULE hSf = GetModuleHandleA("SAMPFUNCS.asi");
    if (hSf)
    {
        typedef bool(__cdecl* tIsConsoleOpened)();
        tIsConsoleOpened isConsole = reinterpret_cast<tIsConsoleOpened>(
            GetProcAddress(hSf, "?isConsoleOpened@SAMPFUNCS@@QAE_NXZ"));
        if (!isConsole)
        {
            isConsole = reinterpret_cast<tIsConsoleOpened>(
                GetProcAddress(hSf, "?isConsoleOpened@SFAPI@@QAE_NXZ"));
        }
        if (isConsole && isConsole())
            return true;
    }

    const SampVersion ver = GetSampVersion();
    uintptr_t inputOffset = 0;
    uintptr_t dialogOffset = 0;

    switch (ver)
    {
    case SampVersion::R1:
        inputOffset = 0x21A0E8;
        dialogOffset = 0x21A0B8;
        break;
    case SampVersion::R2:
        inputOffset = 0x21A0F0;
        dialogOffset = 0x21A0C0;
        break;
    case SampVersion::R3:
        inputOffset = 0x26E8CC;
        dialogOffset = 0x26E898;
        break;
    case SampVersion::R4:
        inputOffset = 0x26EA0C;
        dialogOffset = 0x26E9C8;
        break;
    case SampVersion::R5:
        inputOffset = 0x26EB84;
        dialogOffset = 0x26EB50;
        break;
    case SampVersion::DL:
        inputOffset = 0x2ACA14;
        dialogOffset = 0x2AC9E0;
        break;
    default:
        return false;
    }

    __try
    {
        bool chat = false;
        // 1. Check chat input
        void** ppInput = reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(hSamp) + inputOffset);
        if (ppInput && *ppInput)
        {
            int* pInputEnabled = reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(*ppInput) + 0x14E0);
            chat = *pInputEnabled != 0;
        }

        // 2. Check dialog active
        void** ppDialog = reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(hSamp) + dialogOffset);
        if (ppDialog && *ppDialog)
        {
            int* pDialogActive = reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(*ppDialog) + 0x28);
            if (pDialogActive && *pDialogActive != 0)
                return true;
        }
        if (chatOnly) *chatOnly = chat;
        return chat;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }

    return false;
}

bool SampUtils::IsSampCursorActive()
{
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) != 0)
        return true;

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return false;

    uintptr_t scoreboardOffset = 0;
    switch (GetSampVersion())
    {
    case SampVersion::R1: scoreboardOffset = 0x21A0B4; break;
    case SampVersion::R2: scoreboardOffset = 0x21A0BC; break;
    case SampVersion::R3: scoreboardOffset = 0x26E894; break;
    case SampVersion::R4: scoreboardOffset = 0x26E9C4; break;
    case SampVersion::R5: scoreboardOffset = 0x26EB4C; break;
    case SampVersion::DL: scoreboardOffset = 0x2AC9DC; break;
    default: break;
    }

    if (scoreboardOffset)
    {
        __try
        {
            uintptr_t* ppSb = reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(hSamp) + scoreboardOffset);
            if (ppSb && *ppSb && *reinterpret_cast<int*>(*ppSb) != 0)
                return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    return false;
}

bool SampUtils::RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*))
{
    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return false;

    const SampVersion ver = GetSampVersion();
    if (ver == SampVersion::Unknown)
        return false;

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
        addCmdOffset = 0x69780;
        break;
    default:
        return false;
    }

    __try
    {
        void** ppInput = reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(hSamp) + inputPtrOffset);
        if (!ppInput || !*ppInput)
            return false;

        typedef void(__cdecl* CMDPROC)(const char*);
        typedef void(__thiscall* tAddCmd)(void*, const char*, CMDPROC);

        tAddCmd AddCmd = reinterpret_cast<tAddCmd>(reinterpret_cast<uintptr_t>(hSamp) + addCmdOffset);
        AddCmd(*ppInput, cmdName, pFunc);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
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
        void** ppGame = reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(hSamp) + gamePtrOffset);
        if (!ppGame || !*ppGame)
            return;

        typedef void(__thiscall* tToggleCursor)(void*, int, bool);
        tToggleCursor SetCursorMode = reinterpret_cast<tToggleCursor>(reinterpret_cast<uintptr_t>(hSamp) + toggleCursorOffset);

        typedef void(__thiscall* tUnlockCam)(void*);
        tUnlockCam UnlockCam = reinterpret_cast<tUnlockCam>(reinterpret_cast<uintptr_t>(hSamp) + unlockCamOffset);

        if (bShow)
        {
            SetCursorMode(*ppGame, 2, false);
            UnlockCam(*ppGame);
        }
        else
        {
            SetCursorMode(*ppGame, 0, true);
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
        // Rely on SA-MP SetCursorMode(2) instead of DisablePlayerControls so driving cars coast naturally.

        // Clear CPad::NewMouseControllerState (0x00B73418)
        if (freeze)
        {
            memset(reinterpret_cast<void*>(0x00B73418), 0, 0x18);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

bool SampUtils::IsScoreboardOpen()
{
    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return false;

    uintptr_t scoreboardOffset = 0;
    switch (GetSampVersion())
    {
    case SampVersion::R1: scoreboardOffset = 0x21A0B4; break;
    case SampVersion::R2: scoreboardOffset = 0x21A0BC; break;
    case SampVersion::R3: scoreboardOffset = 0x26E894; break;
    case SampVersion::R4: scoreboardOffset = 0x26E9C4; break;
    case SampVersion::R5: scoreboardOffset = 0x26EB4C; break;
    case SampVersion::DL: scoreboardOffset = 0x2AC9DC; break;
    default: return false;
    }

    __try
    {
        uintptr_t* ppSb = reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(hSamp) + scoreboardOffset);
        if (ppSb && *ppSb && *reinterpret_cast<int*>(*ppSb) != 0)
            return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

static bool ReadHostNameSEH(uintptr_t sampBase, uintptr_t netGamePtrOffset, char* outBuf, size_t outBufSize)
{
    __try
    {
        uintptr_t pNetGame = *reinterpret_cast<uintptr_t*>(sampBase + netGamePtrOffset);
        if (!pNetGame) return false;
        const char* raw = reinterpret_cast<const char*>(pNetGame + 0x121);
        size_t w = 0;
        bool inBracket = false;
        for (size_t i = 0; i < 256 && raw[i] != '\0' && w + 1 < outBufSize; ++i)
        {
            if (raw[i] == '{') { inBracket = true; continue; }
            if (raw[i] == '}') { inBracket = false; continue; }
            if (!inBracket) outBuf[w++] = raw[i];
        }
        outBuf[w] = '\0';
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

std::string SampUtils::GetServerHostName()
{
    static std::string s_cachedHost;
    static DWORD s_lastHostTick = 0;
    const DWORD now = GetTickCount();
    if (s_lastHostTick != 0 && (now - s_lastHostTick) < 2000)
        return s_cachedHost;
    s_lastHostTick = now;

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
    {
        s_cachedHost.clear();
        return s_cachedHost;
    }

    uintptr_t netGamePtrOffset = 0;
    switch (GetSampVersion())
    {
    case SampVersion::R1: netGamePtrOffset = 0x21A0F8; break;
    case SampVersion::R2: netGamePtrOffset = 0x21A100; break;
    case SampVersion::R3: netGamePtrOffset = 0x26E8DC; break;
    case SampVersion::R4: netGamePtrOffset = 0x26EA1C; break;
    case SampVersion::R5: netGamePtrOffset = 0x26EB94; break;
    case SampVersion::DL: netGamePtrOffset = 0x2ACA24; break;
    default:
        s_cachedHost.clear();
        return s_cachedHost;
    }

    char buf[260] = {};
    if (ReadHostNameSEH(reinterpret_cast<uintptr_t>(hSamp), netGamePtrOffset, buf, sizeof(buf)))
        s_cachedHost = buf;
    else
        s_cachedHost.clear();
    return s_cachedHost;
}
