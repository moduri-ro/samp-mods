#include "SampUtils.h"
#include "CPad.h"
#include <safetyhook.hpp>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    struct SampOffsets
    {
        uintptr_t pDialogPtr = 0;
        uintptr_t pInputPtr = 0;
        uintptr_t pScoreboardPtr = 0;
        uintptr_t pGamePtr = 0;

        uintptr_t fnAddCmd = 0;
        uintptr_t fnInputSend = 0;
        uintptr_t fnSetCursorMode = 0;
        uintptr_t fnUnlockCam = 0;

        uintptr_t fnDialogDraw = 0;
        uintptr_t fnDialogShow = 0;
        uintptr_t fnDialogClose = 0;
        uintptr_t fnDialogHide = 0;
        uintptr_t fnUniBufferSetSize = 0;
    };

    SampOffsets g_offsets{};
    bool g_offsetsResolved = false;

    uintptr_t FindPattern(uintptr_t start, size_t size, const unsigned char* pat, const char* mask)
    {
        if (!start || size == 0 || !pat || !mask)
            return 0;

        const size_t len = strlen(mask);
        if (size < len)
            return 0;

        const unsigned char* base = reinterpret_cast<const unsigned char*>(start);
        for (size_t i = 0; i <= size - len; ++i)
        {
            bool match = true;
            for (size_t j = 0; j < len; ++j)
            {
                if (mask[j] == 'x' && base[i + j] != pat[j])
                {
                    match = false;
                    break;
                }
            }
            if (match)
                return start + i;
        }
        return 0;
    }

    bool GetTextSection(HMODULE hMod, uintptr_t& outStart, size_t& outSize)
    {
        if (!hMod)
            return false;
        __try
        {
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(hMod);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE)
                return false;
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
                reinterpret_cast<uintptr_t>(hMod) + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE)
                return false;

            const auto* sec = IMAGE_FIRST_SECTION(nt);
            for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i)
            {
                if (memcmp(sec[i].Name, ".text", 5) == 0)
                {
                    outStart = reinterpret_cast<uintptr_t>(hMod) + sec[i].VirtualAddress;
                    outSize = sec[i].Misc.VirtualSize;
                    return true;
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
        return false;
    }

    void ResolveOffsets()
    {
        if (g_offsetsResolved)
            return;

        HMODULE hSamp = GetModuleHandleA("samp.dll");
        if (!hSamp)
            return;

        const uintptr_t base = reinterpret_cast<uintptr_t>(hSamp);
        const SampVersion ver = SampUtils::GetSampVersion();

        switch (ver)
        {
        case SampVersion::R1:
            g_offsets = {
                0x21A0B8, 0x21A0E8, 0x21A0B4, 0x21A10C,
                0x65AD0, 0x65C60, 0x9BD30, 0x9BC10,
                0x6B240, 0x6B9C0, 0x6C040, 0x6B210, 0x97170
            };
            break;
        case SampVersion::R2:
            g_offsets = {
                0x21A0C0, 0x21A0F0, 0x21A0BC, 0x21A114,
                0x65BA0, 0x65D30, 0x9BDD0, 0x9BCB0,
                0x6B2F0, 0x6BA70, 0x6C0F0, 0x6B2C0, 0x97210
            };
            break;
        case SampVersion::R3:
            g_offsets = {
                0x26E898, 0x26E8CC, 0x26E894, 0x26E8F4,
                0x69000, 0x69190, 0x9FFE0, 0x9FEC0,
                0x6F140, 0x6F8C0, 0x6FF40, 0x6F110, 0x9B0B0
            };
            break;
        case SampVersion::R4:
            g_offsets = {
                0x26E9C8, 0x26E9FC, 0x26E9C4, 0x26EA24,
                0x69710, 0x698A0, 0xA0720, 0xA0600,
                0x6F860, 0x6FFE0, 0x70660, 0x6F830, 0x9B7F0
            };
            break;
        case SampVersion::R4_2:
            g_offsets = {
                0x26E9C8, 0x26E9FC, 0x26E9C4, 0x26EA24,
                0x69740, 0x698D0, 0xA0750, 0xA0630,
                0x6F890, 0x70010, 0x70690, 0x6F860, 0x9B820
            };
            break;
        case SampVersion::R5:
            g_offsets = {
                0x26EB50, 0x26EB84, 0x26EB4C, 0x26EBAC,
                0x69770, 0x69900, 0xA06F0, 0xA05D0,
                0x6F890, 0x6FFB0, 0x70630, 0x6F860, 0x9B7C0
            };
            break;
        case SampVersion::DL:
            g_offsets = {
                0x2AC9E0, 0x2ACA14, 0x2AC9DC, 0x2ACA3C,
                0x691B0, 0x69340, 0xA0530, 0xA0410,
                0x6F2D0, 0x6FA50, 0x700D0, 0x6F2A0, 0
            };
            break;
        default:
            break;
        }

        // Convert known RVAs to VAs and scan .text if any critical address is missing
        uintptr_t textStart = 0;
        size_t textSize = 0;
        const bool hasText = GetTextSection(hSamp, textStart, textSize);

        auto toVa = [&](uintptr_t& off) {
            if (off != 0 && off < base)
                off += base;
        };

        toVa(g_offsets.pDialogPtr);
        toVa(g_offsets.pInputPtr);
        toVa(g_offsets.pScoreboardPtr);
        toVa(g_offsets.pGamePtr);
        toVa(g_offsets.fnAddCmd);
        toVa(g_offsets.fnInputSend);
        toVa(g_offsets.fnSetCursorMode);
        toVa(g_offsets.fnUnlockCam);
        toVa(g_offsets.fnDialogDraw);
        toVa(g_offsets.fnDialogShow);
        toVa(g_offsets.fnDialogClose);
        toVa(g_offsets.fnDialogHide);
        toVa(g_offsets.fnUniBufferSetSize);

        if (hasText)
        {
            if (!g_offsets.fnDialogDraw)
            {
                static const unsigned char patDraw[] = { 0x83, 0xEC, 0x14, 0x53, 0x55, 0x56, 0x57, 0x8B, 0xF9, 0x8B, 0x47, 0x28, 0x85, 0xC0 };
                g_offsets.fnDialogDraw = FindPattern(textStart, textSize, patDraw, "xxxxxxxxxxxxxx");
            }

            if (!g_offsets.fnDialogShow)
            {
                static const unsigned char patShow[] = { 0x83, 0xEC, 0x10, 0x53, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x20, 0x33, 0xDB, 0x3B, 0xFB, 0x8B, 0xF1, 0x7D, 0x17, 0x39, 0x5E, 0x28 };
                g_offsets.fnDialogShow = FindPattern(textStart, textSize, patShow, "xxxxxxxxxxxxxxxxxxxxx");
            }

            if (!g_offsets.fnDialogHide && g_offsets.fnDialogShow)
            {
                const unsigned char* p = reinterpret_cast<const unsigned char*>(g_offsets.fnDialogShow);
                if (p[0x1B] == 0xE8)
                {
                    int32_t rel = *reinterpret_cast<const int32_t*>(p + 0x1C);
                    g_offsets.fnDialogHide = g_offsets.fnDialogShow + 0x20 + rel;
                }
            }

            if (!g_offsets.fnDialogClose)
            {
                static const unsigned char patCloseBody[] = { 0x81, 0xEC, 0xB0, 0x01, 0x00, 0x00, 0x53, 0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x28, 0x85, 0xC0 };
                uintptr_t body = FindPattern(textStart, textSize, patCloseBody, "xxxxxxxxxxxxxxx");
                if (body)
                {
                    // Walk backward up to 36 bytes to find standard prologue (55 8B EC 83 E4 F8)
                    for (uintptr_t back = 1; back <= 36; ++back)
                    {
                        const unsigned char* b = reinterpret_cast<const unsigned char*>(body - back);
                        if (b[0] == 0x55 && b[1] == 0x8B && b[2] == 0xEC && b[3] == 0x83 && b[4] == 0xE4 && b[5] == 0xF8)
                        {
                            g_offsets.fnDialogClose = body - back;
                            break;
                        }
                    }
                }
            }

            if (!g_offsets.fnUniBufferSetSize)
            {
                static const unsigned char patUni[] = { 0x51, 0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x04, 0x3D, 0xFF, 0xFF, 0x00, 0x00 };
                g_offsets.fnUniBufferSetSize = FindPattern(textStart, textSize, patUni, "xxxxxxxxxxxx");
            }

            // Extract global pointers from CDialog::Draw if missing (R5/DL fallback)
            if (g_offsets.fnDialogDraw)
            {
                const unsigned char* d = reinterpret_cast<const unsigned char*>(g_offsets.fnDialogDraw);
                if (!g_offsets.pInputPtr && d[0x14] == 0xA1)
                    g_offsets.pInputPtr = *reinterpret_cast<const uintptr_t*>(d + 0x15);
                if (!g_offsets.pScoreboardPtr && d[0x27] == 0x8B && d[0x28] == 0x0D)
                    g_offsets.pScoreboardPtr = *reinterpret_cast<const uintptr_t*>(d + 0x29);
                if (!g_offsets.pGamePtr && d[0x36] == 0x8B && d[0x37] == 0x0D)
                    g_offsets.pGamePtr = *reinterpret_cast<const uintptr_t*>(d + 0x38);
                if (!g_offsets.fnSetCursorMode && d[0x40] == 0xE8)
                {
                    int32_t rel = *reinterpret_cast<const int32_t*>(d + 0x41);
                    g_offsets.fnSetCursorMode = g_offsets.fnDialogDraw + 0x45 + rel;
                }
            }

            // Extract pDialogPtr from RVA reference in CDialog::Draw caller if missing
            if (!g_offsets.pDialogPtr && g_offsets.fnDialogDraw)
            {
                // Scan .text for: 8B 0D [pDialog] 85 C9 74 05 E8 [rel to fnDialogDraw]
                const unsigned char* t = reinterpret_cast<const unsigned char*>(textStart);
                for (size_t i = 0; i + 15 < textSize; ++i)
                {
                    if (t[i] == 0x8B && t[i + 1] == 0x0D && t[i + 6] == 0x85 && t[i + 7] == 0xC9 && t[i + 8] == 0x74 && t[i + 10] == 0xE8)
                    {
                        int32_t rel = *reinterpret_cast<const int32_t*>(t + i + 11);
                        if (textStart + i + 15 + rel == g_offsets.fnDialogDraw)
                        {
                            g_offsets.pDialogPtr = *reinterpret_cast<const uintptr_t*>(t + i + 2);
                            break;
                        }
                    }
                }
            }
        }

        g_offsetsResolved = true;
    }

    struct QueuedCommand
    {
        std::string name;
        void(__cdecl* pFunc)(const char*);
        bool registered = false;
    };

    std::vector<QueuedCommand> s_queuedCommands;
    safetyhook::InlineHook s_hookCInputSend;
    bool s_sendHookInstalled = false;

    void __fastcall Hooked_CInput_Send(void* pThis, void* /*edx*/, const char* szString)
    {
        if (szString && szString[0] == '/')
        {
            const char* p = szString + 1;
            while (*p == ' ') ++p;

            char cmdName[64] = { 0 };
            size_t len = 0;
            while (p[len] && p[len] != ' ' && len < sizeof(cmdName) - 1)
            {
                cmdName[len] = p[len];
                ++len;
            }
            cmdName[len] = '\0';

            const char* params = p + len;
            while (*params == ' ') ++params;

            for (const auto& cmd : s_queuedCommands)
            {
                if (_stricmp(cmd.name.c_str(), cmdName) == 0)
                {
                    if (cmd.pFunc)
                        cmd.pFunc(params);
                    return;
                }
            }
        }

        s_hookCInputSend.thiscall<void>(pThis, szString);
    }

    void InstallSendHook()
    {
        if (s_sendHookInstalled)
            return;
        ResolveOffsets();
        if (!g_offsets.fnInputSend)
            return;

        s_hookCInputSend = safetyhook::create_inline(
            reinterpret_cast<void*>(g_offsets.fnInputSend), Hooked_CInput_Send);
        if (s_hookCInputSend)
            s_sendHookInstalled = true;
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

        PIMAGE_NT_HEADERS nt = reinterpret_cast<PIMAGE_NT_HEADERS>(reinterpret_cast<uintptr_t>(hSamp) + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE)
            return SampVersion::Unknown;

        const DWORD ep = nt->OptionalHeader.AddressOfEntryPoint;
        if (ep == 0x31DF13)      s_version = SampVersion::R1;
        else if (ep == 0x3195DD) s_version = SampVersion::R2;
        else if (ep == 0xCC4D0)  s_version = SampVersion::R3;
        else if (ep == 0xCBCB0)  s_version = SampVersion::R4;
        else if (ep == 0xCBCD0)  s_version = SampVersion::R4_2;
        else if (ep == 0xCBC90)  s_version = SampVersion::R5;
        else if (ep == 0xFDB60)  s_version = SampVersion::DL;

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

bool SampUtils::IsSampInitialized()
{
    if (!IsSampAvailable())
        return false;
    ResolveOffsets();
    return GetDialogPtr() != nullptr;
}

uintptr_t SampUtils::GetSampBase()
{
    return reinterpret_cast<uintptr_t>(GetModuleHandleA("samp.dll"));
}

void* SampUtils::GetDialogPtr()
{
    ResolveOffsets();
    if (!g_offsets.pDialogPtr)
        return nullptr;

    __try
    {
        void** ppDialog = reinterpret_cast<void**>(g_offsets.pDialogPtr);
        return (ppDialog && *ppDialog) ? *ppDialog : nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return nullptr;
    }
}

bool SampUtils::IsDialogActive()
{
    void* pDlg = GetDialogPtr();
    if (!pDlg)
        return false;

    __try
    {
        return *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(pDlg) + 0x28) != 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

bool SampUtils::IsChatInputOpen()
{
    ResolveOffsets();
    if (!g_offsets.pInputPtr)
        return false;

    __try
    {
        uintptr_t* ppInput = reinterpret_cast<uintptr_t*>(g_offsets.pInputPtr);
        if (ppInput && *ppInput)
        {
            return *reinterpret_cast<int*>(*ppInput + 0x14E0) != 0;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return false;
}

bool SampUtils::IsScoreboardOpen()
{
    ResolveOffsets();
    if (!g_offsets.pScoreboardPtr)
        return false;

    __try
    {
        uintptr_t* ppScoreboard = reinterpret_cast<uintptr_t*>(g_offsets.pScoreboardPtr);
        if (ppScoreboard && *ppScoreboard)
        {
            return *reinterpret_cast<int*>(*ppScoreboard) != 0;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return false;
}

bool SampUtils::IsSAMPFUNCSConsoleOpen()
{
    HMODULE hSF = GetModuleHandleA("SAMPFUNCS.asi");
    if (!hSF)
        return false;

    typedef bool(__thiscall* tIsConsoleOpened)(void*);
    static auto pFn = reinterpret_cast<tIsConsoleOpened>(GetProcAddress(hSF, "?isConsoleOpened@SAMPFUNCS@@QAE_NXZ"));
    if (!pFn)
        return false;

    __try
    {
        return pFn(nullptr);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

bool SampUtils::IsInputActive()
{
    return IsChatInputOpen() || IsDialogActive() || IsSAMPFUNCSConsoleOpen();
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
    case SampVersion::R4_2:
        chatPtrOffset = 0x26EA08;
        addMessageOffset = 0x68130;
        break;
    case SampVersion::R5:
        chatPtrOffset = 0x26EB80;
        addMessageOffset = 0x68170;
        break;
    case SampVersion::DL:
        chatPtrOffset = 0x2ACA10;
        addMessageOffset = 0x67BE0;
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

void SampUtils::ProcessChatCommands()
{
    if (!IsSampAvailable())
        return;

    ResolveOffsets();
    InstallSendHook();

    if (!g_offsets.pInputPtr || !g_offsets.fnAddCmd)
        return;

    __try
    {
        void** ppInput = reinterpret_cast<void**>(g_offsets.pInputPtr);
        if (!ppInput || !*ppInput)
            return;

        typedef void(__cdecl* CMDPROC)(const char*);
        typedef void(__thiscall* tAddCmd)(void*, const char*, CMDPROC);
        tAddCmd AddCmd = reinterpret_cast<tAddCmd>(g_offsets.fnAddCmd);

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

void SampUtils::SetCursorMode(int mode, bool immediately)
{
    ResolveOffsets();
    if (!g_offsets.pGamePtr || !g_offsets.fnSetCursorMode)
        return;

    __try
    {
        void** ppGame = reinterpret_cast<void**>(g_offsets.pGamePtr);
        if (ppGame && *ppGame)
        {
            typedef void(__thiscall* tSetCursorMode)(void*, int, bool);
            reinterpret_cast<tSetCursorMode>(g_offsets.fnSetCursorMode)(*ppGame, mode, immediately);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

void SampUtils::ToggleCursor(bool bShow)
{
    ResolveOffsets();
    if (!g_offsets.pGamePtr || !g_offsets.fnSetCursorMode)
        return;

    __try
    {
        void** ppGame = reinterpret_cast<void**>(g_offsets.pGamePtr);
        if (ppGame && *ppGame)
        {
            typedef void(__thiscall* tToggleCursor)(void*, int, bool);
            typedef void(__thiscall* tUnlockCam)(void*);

            reinterpret_cast<tToggleCursor>(g_offsets.fnSetCursorMode)(*ppGame, bShow ? 3 : 0, !bShow);

            if (!bShow && g_offsets.fnUnlockCam)
            {
                reinterpret_cast<tUnlockCam>(g_offsets.fnUnlockCam)(*ppGame);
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
        // Rely on SA-MP SetCursorMode(2) instead of DisablePlayerControls so driving cars coast naturally.
        if (freeze)
        {
            *reinterpret_cast<float*>(0xB73418 + 0xC) = 0.0f;
            *reinterpret_cast<float*>(0xB73418 + 0x10) = 0.0f;
            *reinterpret_cast<float*>(0xB73418 + 0x8) = 0.0f;
            *reinterpret_cast<unsigned char*>(0xB73418 + 0x0) = 0;
            *reinterpret_cast<unsigned char*>(0xB73418 + 0x1) = 0;
        }
        reinterpret_cast<void(__cdecl*)()>(0x541BD0)(); // CPad::ClearMouseHistory
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

uintptr_t SampUtils::GetDialogDrawAddr()
{
    ResolveOffsets();
    return g_offsets.fnDialogDraw;
}

uintptr_t SampUtils::GetDialogShowAddr()
{
    ResolveOffsets();
    return g_offsets.fnDialogShow;
}

uintptr_t SampUtils::GetDialogCloseAddr()
{
    ResolveOffsets();
    return g_offsets.fnDialogClose;
}

uintptr_t SampUtils::GetDialogHideAddr()
{
    ResolveOffsets();
    return g_offsets.fnDialogHide;
}

bool SampUtils::SetEditboxText(void* pDialog, const char* ansiText)
{
    if (!pDialog || !ansiText)
        return false;

    ResolveOffsets();

    __try
    {
        uintptr_t dlgAddr = reinterpret_cast<uintptr_t>(pDialog);
        void* pEditbox = *reinterpret_cast<void**>(dlgAddr + 0x24);
        if (!pEditbox)
            return false;

        uintptr_t editAddr = reinterpret_cast<uintptr_t>(pEditbox);
        void* pUniBuffer = reinterpret_cast<void*>(editAddr + 0x4D);
        int* pBufSize = reinterpret_cast<int*>(editAddr + 0x51);
        wchar_t** ppwszBuffer = reinterpret_cast<wchar_t**>(editAddr + 0x4D);

        if (*pBufSize < 512 && g_offsets.fnUniBufferSetSize)
        {
            typedef bool(__thiscall* tSetBufferSize)(void*, int);
            reinterpret_cast<tSetBufferSize>(g_offsets.fnUniBufferSetSize)(pUniBuffer, 512);
        }

        if (!*ppwszBuffer || *pBufSize <= 1)
            return false;

        const int cap = *pBufSize;
        int written = MultiByteToWideChar(CP_ACP, 0, ansiText, -1, *ppwszBuffer, cap);
        if (written <= 0)
        {
            (*ppwszBuffer)[0] = L'\0';
        }
        else
        {
            (*ppwszBuffer)[cap - 1] = L'\0';
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

bool SampUtils::SetListboxSelectedIndex(void* pDialog, int index)
{
    if (!pDialog)
        return false;

    __try
    {
        uintptr_t dlgAddr = reinterpret_cast<uintptr_t>(pDialog);
        void* pListbox = *reinterpret_cast<void**>(dlgAddr + 0x20);
        if (!pListbox)
            return false;

        *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(pListbox) + 0x143) = index;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

namespace
{
    bool IsLikelyUserPtr(uintptr_t ptr)
    {
        return ptr >= 0x10000u && ptr < 0x7FFF0000u;
    }

    uint64_t FnvMixByte(uint64_t h, uint8_t b)
    {
        return (h ^ b) * 1099511628211ULL;
    }

    bool ReadDialogButtonsSEH(uintptr_t dlgAddr, char* btn1Buf, size_t btn1Sz, char* btn2Buf, size_t btn2Sz)
    {
        btn1Buf[0] = '\0';
        btn2Buf[0] = '\0';
        __try
        {
            const uintptr_t pDxut = *reinterpret_cast<const uintptr_t*>(dlgAddr + 0x1C);
            if (!IsLikelyUserPtr(pDxut))
                return false;

            const uintptr_t ctrlArray = *reinterpret_cast<const uintptr_t*>(pDxut + 0x15E);
            const int ctrlCount = *reinterpret_cast<const int*>(pDxut + 0x162);
            if (!IsLikelyUserPtr(ctrlArray) || ctrlCount <= 0 || ctrlCount > 64)
                return false;

            auto copyStr = [](const char* src, char* dst, size_t dstSz, size_t maxSrc) {
                size_t n = 0;
                for (; n + 1 < dstSz && n < maxSrc; ++n)
                {
                    char c = src[n];
                    if (c == '\0') break;
                    dst[n] = c;
                }
                dst[n] = '\0';
            };

            const uintptr_t* ctrls = reinterpret_cast<const uintptr_t*>(ctrlArray);
            for (int i = 0; i < ctrlCount; ++i)
            {
                const uintptr_t pCtrl = ctrls[i];
                if (!IsLikelyUserPtr(pCtrl))
                    continue;
                const int ctrlId = *reinterpret_cast<const int*>(pCtrl + 0x2C);
                const int ctrlType = *reinterpret_cast<const int*>(pCtrl + 0x30);
                if (ctrlType != 0) // DXUT_CONTROL_BUTTON == 0
                    continue;

                if (ctrlId == 0x14) // Button 1
                {
                    copyStr(reinterpret_cast<const char*>(pCtrl + 0x4D), btn1Buf, btn1Sz, 0x103);
                }
                else if (ctrlId == 0x15) // Button 2
                {
                    const uint8_t visible = *reinterpret_cast<const uint8_t*>(pCtrl + 0x04);
                    if (visible)
                        copyStr(reinterpret_cast<const char*>(pCtrl + 0x4D), btn2Buf, btn2Sz, 0x103);
                }
            }
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    bool ReadActiveDialogSignatureSEH(void* pDlg, ActiveDialogSignature& outSig)
    {
        __try
        {
            const uintptr_t addr = reinterpret_cast<uintptr_t>(pDlg);
            if (*reinterpret_cast<const int*>(addr + 0x28) == 0)
                return false;

            outSig.style = *reinterpret_cast<const int*>(addr + 0x2C);
            outSig.id    = *reinterpret_cast<const int*>(addr + 0x30);
            outSig.textPtr = *reinterpret_cast<const uintptr_t*>(addr + 0x34);
            outSig.textLen = 0;

            uint64_t h = 14695981039346656037ULL;
            const char* cap = reinterpret_cast<const char*>(addr + 0x40);
            for (size_t i = 0; i < 64 && cap[i] != '\0'; ++i)
                h = FnvMixByte(h, static_cast<uint8_t>(cap[i]));
            h = FnvMixByte(h, 0xFF);

            if (IsLikelyUserPtr(outSig.textPtr))
            {
                const char* txt = reinterpret_cast<const char*>(outSig.textPtr);
                size_t len = 0;
                while (len < 16384 && txt[len] != '\0')
                {
                    if (len < 256)
                        h = FnvMixByte(h, static_cast<uint8_t>(txt[len]));
                    ++len;
                }
                if (len > 256)
                {
                    const size_t tailStart = (len > 384) ? (len - 128) : 256;
                    for (size_t i = tailStart; i < len; ++i)
                        h = FnvMixByte(h, static_cast<uint8_t>(txt[i]));
                }
                outSig.textLen = len;
            }
            outSig.contentHash = h;
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    bool ReadActiveDialogInfoSEH(void* pDlg, int& outId, int& outStyle,
                                 char* capBuf, size_t capSz,
                                 char* txtBuf, size_t txtSz,
                                 char* btn1Buf, size_t btn1Sz,
                                 char* btn2Buf, size_t btn2Sz)
    {
        capBuf[0] = '\0';
        txtBuf[0] = '\0';
        btn1Buf[0] = '\0';
        btn2Buf[0] = '\0';
        __try
        {
            const uintptr_t addr = reinterpret_cast<uintptr_t>(pDlg);
            if (*reinterpret_cast<const int*>(addr + 0x28) == 0)
                return false;

            outStyle = *reinterpret_cast<const int*>(addr + 0x2C);
            outId    = *reinterpret_cast<const int*>(addr + 0x30);

            const char* capSrc = reinterpret_cast<const char*>(addr + 0x40);
            size_t ci = 0;
            for (; ci + 1 < capSz && ci < 64; ++ci)
            {
                char c = capSrc[ci];
                if (c == '\0') break;
                capBuf[ci] = c;
            }
            capBuf[ci] = '\0';

            const uintptr_t txtPtr = *reinterpret_cast<const uintptr_t*>(addr + 0x34);
            if (IsLikelyUserPtr(txtPtr))
            {
                const char* txtSrc = reinterpret_cast<const char*>(txtPtr);
                size_t ti = 0;
                for (; ti + 1 < txtSz; ++ti)
                {
                    char c = txtSrc[ti];
                    if (c == '\0') break;
                    txtBuf[ti] = c;
                }
                txtBuf[ti] = '\0';
            }

            ReadDialogButtonsSEH(addr, btn1Buf, btn1Sz, btn2Buf, btn2Sz);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }
}

bool SampUtils::ReadActiveDialogSignature(void* pDialog, ActiveDialogSignature& outSig)
{
    if (!pDialog)
        return false;
    return ReadActiveDialogSignatureSEH(pDialog, outSig);
}

bool SampUtils::ReadActiveDialogInfo(void* pDialog, int& outId, int& outStyle,
                                     std::string& outCaption, std::string& outText,
                                     std::string& outButton1, std::string& outButton2)
{
    outId = -1;
    outStyle = 0;
    outCaption.clear();
    outText.clear();
    outButton1.clear();
    outButton2.clear();

    if (!pDialog)
        return false;

    char capBuf[128] = {};
    std::vector<char> txtBuf(16385, '\0');
    char btn1Buf[260] = {};
    char btn2Buf[260] = {};

    if (!ReadActiveDialogInfoSEH(pDialog, outId, outStyle,
                                 capBuf, sizeof(capBuf),
                                 txtBuf.data(), txtBuf.size(),
                                 btn1Buf, sizeof(btn1Buf),
                                 btn2Buf, sizeof(btn2Buf)))
        return false;

    outCaption = capBuf;
    outText = txtBuf.data();
    outButton1 = (btn1Buf[0] != '\0') ? btn1Buf : "OK";
    outButton2 = btn2Buf;
    return true;
}
