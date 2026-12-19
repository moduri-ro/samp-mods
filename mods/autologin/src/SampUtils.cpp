#include "SampUtils.h"
#include <safetyhook.hpp>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
    struct SampOffsets
    {
        uintptr_t pDialogPtr = 0;
        uintptr_t pInputPtr = 0;
        uintptr_t pScoreboardPtr = 0;
        uintptr_t pGamePtr = 0;
        uintptr_t pNetGamePtr = 0;

        uintptr_t fnAddCmd = 0;
        uintptr_t fnInputSend = 0;
        uintptr_t fnSetCursorMode = 0;
        uintptr_t fnUnlockCam = 0;

        uintptr_t fnDialogDraw = 0;
        uintptr_t fnDialogShow = 0;
        uintptr_t fnDialogClose = 0;
        uintptr_t fnDialogHide = 0;
        uintptr_t fnUniBufferSetSize = 0;

        uintptr_t offPools = 0;
        uintptr_t offPlayerPool = 0;
        uintptr_t fnGetLocalName = 0;
    };

    SampOffsets g_offsets{};
    bool g_offsetsResolved = false;

    struct QueuedCommand
    {
        std::string name;
        void(__cdecl* pFunc)(const char*) = nullptr;
        bool registered = false;
    };
    std::vector<QueuedCommand> g_queuedCommands;
    safetyhook::InlineHook g_hookInputSend;
    bool g_sendHookInstalled = false;
    void* g_lastRegisteredInputPtr = nullptr;
    int g_lastCmdCount = -1;

    bool IsLikelyUserPtr(uintptr_t p)
    {
        return p >= 0x10000u && p < 0xFFFE0000u;
    }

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
        if (!hMod) return false;
        __try
        {
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(hMod);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
                reinterpret_cast<uintptr_t>(hMod) + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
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
        __except (EXCEPTION_EXECUTE_HANDLER) {}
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
                0x21A0B8, 0x21A0E8, 0x21A0B4, 0x21A10C, 0x21A0F8,
                0x65AD0, 0x65C60, 0x9BD30, 0x9BC10,
                0x6B240, 0x6B9C0, 0x6C040, 0x6B210, 0x97170,
                0x3CD, 0x18, 0x13CD0
            };
            break;
        case SampVersion::R2:
            g_offsets = {
                0x21A0C0, 0x21A0F0, 0x21A0BC, 0x21A114, 0x21A100,
                0x65BA0, 0x65D30, 0x9BDD0, 0x9BCB0,
                0x6B2F0, 0x6BA70, 0x6C0F0, 0x6B2C0, 0x97210,
                0x3CD, 0x18, 0
            };
            break;
        case SampVersion::R3:
            g_offsets = {
                0x26E898, 0x26E8CC, 0x26E894, 0x26E8F4, 0x26E8DC,
                0x69000, 0x69190, 0x9FFE0, 0x9FEC0,
                0x6F140, 0x6F8C0, 0x6FF40, 0x6F110, 0x9B0B0,
                0x3DE, 0x08, 0xA170
            };
            break;
        case SampVersion::R4:
            g_offsets = {
                0x26E9C8, 0x26E9FC, 0x26E9C4, 0x26EA24, 0x26EA1C,
                0x69710, 0x698A0, 0xA0720, 0xA0600,
                0x6F860, 0x6FFE0, 0x70660, 0x6F830, 0x9B7F0,
                0x3DE, 0x08, 0
            };
            break;
        case SampVersion::R4_2:
            g_offsets = {
                0x26E9C8, 0x26E9FC, 0x26E9C4, 0x26EA24, 0x26EA1C,
                0x69740, 0x698D0, 0xA0750, 0xA0630,
                0x6F890, 0x70010, 0x70690, 0x6F860, 0x9B820,
                0x3DE, 0x08, 0
            };
            break;
        case SampVersion::R5:
            g_offsets = {
                0x26EB50, 0x26EB84, 0x26EB4C, 0x26EBAC, 0x26EB94,
                0x69770, 0x69900, 0xA06F0, 0xA05D0,
                0x6F890, 0x6FFB0, 0x70630, 0x6F860, 0x9B7C0,
                0x3DE, 0x04, 0xA4E0
            };
            break;
        case SampVersion::DL:
            g_offsets = {
                0x2AC9E0, 0x2ACA14, 0x2AC9DC, 0x2ACA3C, 0x2ACA24,
                0x69780, 0x69910, 0, 0,
                0, 0x6FA50, 0x700D0, 0, 0,
                0x3DE, 0x08, 0xA1D0
            };
            break;
        default:
            break;
        }

        auto toVa = [&](uintptr_t& off) {
            if (off != 0 && off < base)
                off += base;
        };

        toVa(g_offsets.pDialogPtr);
        toVa(g_offsets.pInputPtr);
        toVa(g_offsets.pScoreboardPtr);
        toVa(g_offsets.pGamePtr);
        toVa(g_offsets.pNetGamePtr);
        toVa(g_offsets.fnAddCmd);
        toVa(g_offsets.fnInputSend);
        toVa(g_offsets.fnSetCursorMode);
        toVa(g_offsets.fnUnlockCam);
        toVa(g_offsets.fnDialogDraw);
        toVa(g_offsets.fnDialogShow);
        toVa(g_offsets.fnDialogClose);
        toVa(g_offsets.fnDialogHide);
        toVa(g_offsets.fnUniBufferSetSize);
        toVa(g_offsets.fnGetLocalName);

        uintptr_t textStart = 0;
        size_t textSize = 0;
        if (GetTextSection(hSamp, textStart, textSize))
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
        }

        if (ver != SampVersion::Unknown || (g_offsets.pDialogPtr && g_offsets.fnDialogShow))
            g_offsetsResolved = true;
    }

    void __fastcall Hooked_CInput_Send(void* pThis, void* /*edx*/, const char* szText)
    {
        static thread_local bool s_inSend = false;
        if (!s_inSend && szText && szText[0] == '/')
        {
            s_inSend = true;
            const char* p = szText + 1;
            while (*p == ' ') ++p;

            char cmdName[64] = {};
            size_t len = 0;
            while (p[len] && p[len] != ' ' && p[len] != '\r' && p[len] != '\n' && len < sizeof(cmdName) - 1)
            {
                cmdName[len] = p[len];
                ++len;
            }
            cmdName[len] = '\0';

            const char* args = p + len;
            while (*args == ' ') ++args;

            for (const auto& cmd : g_queuedCommands)
            {
                if (_stricmp(cmd.name.c_str(), cmdName) == 0 && cmd.pFunc)
                {
                    cmd.pFunc(args);
                    s_inSend = false;
                    return;
                }
            }
            s_inSend = false;
        }
        if (g_hookInputSend)
            g_hookInputSend.thiscall<void>(pThis, szText);
    }

    void InstallSendHook()
    {
        if (g_sendHookInstalled || !g_offsets.fnInputSend || !SampUtils::IsSampInitialized())
            return;

        static DWORD s_lastTry = 0;
        const DWORD now = GetTickCount();
        if (s_lastTry != 0 && (now - s_lastTry) < 1000)
            return;
        s_lastTry = now;

        auto h = safetyhook::create_inline(reinterpret_cast<void*>(g_offsets.fnInputSend), Hooked_CInput_Send);
        if (h)
        {
            g_hookInputSend = std::move(h);
            g_sendHookInstalled = true;
        }
    }

    bool SafeReadCString(uintptr_t addr, char* outBuf, size_t maxLen)
    {
        if (!IsLikelyUserPtr(addr) || !outBuf || maxLen == 0)
            return false;
        outBuf[0] = '\0';
        __try
        {
            const char* src = reinterpret_cast<const char*>(addr);
            size_t i = 0;
            for (; i + 1 < maxLen; ++i)
            {
                char c = src[i];
                if (c == '\0') break;
                if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E)
                    return false;
                outBuf[i] = c;
            }
            outBuf[i] = '\0';
            return i > 0;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            outBuf[0] = '\0';
            return false;
        }
    }

    bool ReadMsvcString(uintptr_t strAddr, char* outBuf, size_t outSize)
    {
        if (!IsLikelyUserPtr(strAddr) || !outBuf || outSize == 0)
            return false;
        __try
        {
            struct MsvcStr {
                union { char smallBuf[16]; char* heapPtr; };
                uint32_t len;
                uint32_t cap;
            };
            const auto* s = reinterpret_cast<const MsvcStr*>(strAddr);
            if (s->len == 0 || s->len > 28 || s->len >= outSize)
                return false;
            const char* src = (s->cap < 16) ? s->smallBuf : s->heapPtr;
            if (!IsLikelyUserPtr(reinterpret_cast<uintptr_t>(src)))
                return false;
            for (uint32_t i = 0; i < s->len; ++i)
            {
                unsigned char c = static_cast<unsigned char>(src[i]);
                if (c < 0x21 || c > 0x7E) return false;
                outBuf[i] = static_cast<char>(c);
            }
            outBuf[s->len] = '\0';
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    struct CmdLineInfo
    {
        std::string nick;
        std::string host;
        int port = 7777;
        bool parsed = false;
    };

    const CmdLineInfo& GetCmdLineInfo()
    {
        static CmdLineInfo info;
        if (info.parsed)
            return info;
        info.parsed = true;

        const char* cmd = GetCommandLineA();
        if (!cmd)
            return info;

        std::vector<std::string> tokens;
        const char* p = cmd;
        while (*p)
        {
            while (*p == ' ' || *p == '\t') ++p;
            if (!*p) break;
            std::string tok;
            if (*p == '"')
            {
                ++p;
                while (*p && *p != '"') tok.push_back(*p++);
                if (*p == '"') ++p;
            }
            else
            {
                while (*p && *p != ' ' && *p != '\t') tok.push_back(*p++);
            }
            tokens.push_back(std::move(tok));
        }

        for (size_t i = 0; i + 1 < tokens.size(); ++i)
        {
            if (tokens[i] == "-n")
                info.nick = tokens[i + 1];
            else if (tokens[i] == "-h")
                info.host = tokens[i + 1];
            else if (tokens[i] == "-p")
            {
                int pv = atoi(tokens[i + 1].c_str());
                if (pv > 0 && pv <= 65535) info.port = pv;
            }
        }
        return info;
    }

    bool IsIpV4String(const std::string& s)
    {
        if (s.empty()) return false;
        int dots = 0;
        for (char c : s)
        {
            if (c == '.') ++dots;
            else if (c < '0' || c > '9') return false;
        }
        return dots == 3;
    }

    std::string ToLowerAscii(std::string s)
    {
        for (char& c : s)
        {
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c + ('a' - 'A'));
        }
        return s;
    }

    bool ReadLiveLocalNameSEH(char* outBuf, size_t outSize)
    {
        if (!outBuf || outSize == 0) return false;
        outBuf[0] = '\0';
        ResolveOffsets();
        if (!g_offsets.pNetGamePtr || !g_offsets.offPools)
            return false;

        __try
        {
            uintptr_t pNetGame = *reinterpret_cast<uintptr_t*>(g_offsets.pNetGamePtr);
            if (!IsLikelyUserPtr(pNetGame)) return false;

            uintptr_t pPools = *reinterpret_cast<uintptr_t*>(pNetGame + g_offsets.offPools);
            if (!IsLikelyUserPtr(pPools)) return false;

            uintptr_t pPlayerPool = *reinterpret_cast<uintptr_t*>(pPools + g_offsets.offPlayerPool);
            if (!IsLikelyUserPtr(pPlayerPool)) return false;

            const SampVersion ver = SampUtils::GetSampVersion();
            if (ver == SampVersion::R1 || ver == SampVersion::R2)
            {
                if (ReadMsvcString(pPlayerPool + 0x0A, outBuf, outSize))
                    return true;
            }
            if (g_offsets.fnGetLocalName)
            {
                typedef const char* (__thiscall* FnGetLocalName)(void*);
                const char* nm = reinterpret_cast<FnGetLocalName>(g_offsets.fnGetLocalName)(
                    reinterpret_cast<void*>(pPlayerPool));
                if (IsLikelyUserPtr(reinterpret_cast<uintptr_t>(nm)))
                {
                    if (SafeReadCString(reinterpret_cast<uintptr_t>(nm), outBuf, outSize))
                        return true;
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            outBuf[0] = '\0';
        }
        return false;
    }

    std::string ReadLiveLocalName()
    {
        char buf[32] = {};
        if (ReadLiveLocalNameSEH(buf, sizeof(buf)))
            return std::string(buf);
        return "";
    }

    void ReadNetGameServerSEH(char* ipBuf, size_t ipCap, char* hostBuf, size_t hostCap, int& portOut)
    {
        if (ipBuf && ipCap > 0) ipBuf[0] = '\0';
        if (hostBuf && hostCap > 0) hostBuf[0] = '\0';
        ResolveOffsets();
        if (!g_offsets.pNetGamePtr) return;

        __try
        {
            uintptr_t pNetGame = *reinterpret_cast<uintptr_t*>(g_offsets.pNetGamePtr);
            if (IsLikelyUserPtr(pNetGame))
            {
                SafeReadCString(pNetGame + 0x20, ipBuf, ipCap);
                SafeReadCString(pNetGame + 0x121, hostBuf, hostCap);
                int p = *reinterpret_cast<int*>(pNetGame + 0x225);
                if (p > 0 && p <= 65535)
                    portOut = p;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}

SampVersion SampUtils::GetSampVersion()
{
    static SampVersion s_ver = SampVersion::Unknown;
    static bool s_checked = false;
    if (s_checked) return s_ver;

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp) return SampVersion::Unknown;

    __try
    {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(hSamp);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return SampVersion::Unknown;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
            reinterpret_cast<uintptr_t>(hSamp) + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return SampVersion::Unknown;

        switch (nt->OptionalHeader.AddressOfEntryPoint)
        {
        case 0x31DF13: s_ver = SampVersion::R1;   break;
        case 0x3195DD: s_ver = SampVersion::R2;   break;
        case 0xCC490:
        case 0xCC4D0:  s_ver = SampVersion::R3;   break;
        case 0xCBCB0:  s_ver = SampVersion::R4;   break;
        case 0xCBCD0:  s_ver = SampVersion::R4_2; break;
        case 0xCBC90:  s_ver = SampVersion::R5;   break;
        case 0xFDB60:  s_ver = SampVersion::DL;   break;
        default:       s_ver = SampVersion::Unknown; break;
        }
        s_checked = true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return SampVersion::Unknown;
    }
    return s_ver;
}

bool SampUtils::IsSampAvailable()
{
    return GetModuleHandleA("samp.dll") != nullptr;
}

bool SampUtils::IsSampInitialized()
{
    return GetDialogPtr() != nullptr;
}

uintptr_t SampUtils::GetSampBase()
{
    return reinterpret_cast<uintptr_t>(GetModuleHandleA("samp.dll"));
}

void* SampUtils::GetDialogPtr()
{
    ResolveOffsets();
    if (!g_offsets.pDialogPtr) return nullptr;
    __try
    {
        return *reinterpret_cast<void**>(g_offsets.pDialogPtr);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return nullptr;
    }
}

bool SampUtils::IsDialogActive()
{
    void* pDlg = GetDialogPtr();
    if (!pDlg) return false;
    __try
    {
        return *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(pDlg) + 0x28) != 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

int SampUtils::GetCurrentDialogId()
{
    void* pDlg = GetDialogPtr();
    if (!pDlg) return -1;
    __try
    {
        if (*reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(pDlg) + 0x28) == 0)
            return -1;
        return *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(pDlg) + 0x30);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return -1;
    }
}

namespace
{
    bool ReadActiveDialogInfoSEH(void* pDlg, int& outId, int& outStyle, char* capBuf, size_t capSz, char* txtBuf, size_t txtSz)
    {
        capBuf[0] = '\0';
        txtBuf[0] = '\0';
        __try
        {
            const uintptr_t addr = reinterpret_cast<uintptr_t>(pDlg);
            if (*reinterpret_cast<int*>(addr + 0x28) == 0)
                return false;
            outStyle = *reinterpret_cast<int*>(addr + 0x2C);
            outId    = *reinterpret_cast<int*>(addr + 0x30);

            // Caption is an inline char[65] at +0x40
            const char* capSrc = reinterpret_cast<const char*>(addr + 0x40);
            size_t ci = 0;
            for (; ci + 1 < capSz && ci < 64; ++ci)
            {
                char c = capSrc[ci];
                if (c == '\0') break;
                capBuf[ci] = c;
            }
            capBuf[ci] = '\0';

            // Body text pointer is at +0x34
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
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }
}

bool SampUtils::ReadActiveDialogInfo(void*& outDlg, int& outId, int& outStyle, std::string& outCaption, std::string& outText)
{
    outDlg = nullptr;
    outId = -1;
    outStyle = 0;
    outCaption.clear();
    outText.clear();

    void* pDlg = GetDialogPtr();
    if (!pDlg) return false;

    char capBuf[128] = {};
    char txtBuf[1024] = {};
    if (!ReadActiveDialogInfoSEH(pDlg, outId, outStyle, capBuf, sizeof(capBuf), txtBuf, sizeof(txtBuf)))
        return false;

    outDlg = pDlg;
    outCaption = capBuf;
    outText = txtBuf;
    return true;
}

bool SampUtils::IsChatInputOpen()
{
    ResolveOffsets();
    if (!g_offsets.pInputPtr) return false;
    __try
    {
        uintptr_t* ppInput = reinterpret_cast<uintptr_t*>(g_offsets.pInputPtr);
        if (ppInput && *ppInput)
            return *reinterpret_cast<int*>(*ppInput + 0x14E0) != 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

bool SampUtils::IsScoreboardOpen()
{
    ResolveOffsets();
    if (!g_offsets.pScoreboardPtr) return false;
    __try
    {
        uintptr_t* ppSb = reinterpret_cast<uintptr_t*>(g_offsets.pScoreboardPtr);
        if (ppSb && *ppSb)
            return *reinterpret_cast<int*>(*ppSb) != 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

bool SampUtils::IsSAMPFUNCSConsoleOpen()
{
    HMODULE hSF = GetModuleHandleA("SAMPFUNCS.asi");
    if (!hSF) return false;
    typedef bool(__cdecl* tIsConsole)();
    static auto pFn = reinterpret_cast<tIsConsole>(GetProcAddress(hSF, "?isConsoleOpened@SAMPFUNCS@@QAE_NXZ"));
    if (!pFn) return false;
    __try { return pFn(); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool SampUtils::IsPauseMenuOpen()
{
    return (*reinterpret_cast<const uint8_t*>(0x00B7CB49) != 0) ||
           (*reinterpret_cast<const uint8_t*>(0x00BA67A4 + 0x5C) != 0);
}

bool SampUtils::IsInputActive()
{
    return IsChatInputOpen() || IsDialogActive() || IsSAMPFUNCSConsoleOpen() || IsPauseMenuOpen();
}

bool SampUtils::RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*))
{
    if (!cmdName || !pFunc) return false;
    for (auto& c : g_queuedCommands)
    {
        if (_stricmp(c.name.c_str(), cmdName) == 0)
        {
            c.pFunc = pFunc;
            return c.registered;
        }
    }
    g_queuedCommands.push_back({ cmdName, pFunc, false });
    ProcessChatCommands();
    return g_queuedCommands.back().registered;
}

void SampUtils::ProcessChatCommands()
{
    if (!IsSampAvailable()) return;
    ResolveOffsets();
    InstallSendHook();
    if (!g_offsets.pInputPtr || !g_offsets.fnAddCmd) return;

    __try
    {
        void** ppInput = reinterpret_cast<void**>(g_offsets.pInputPtr);
        if (!ppInput || !*ppInput) return;

        // If SA-MP recreated CInput (e.g. reconnect), re-register all commands cleanly
        if (g_lastRegisteredInputPtr != *ppInput)
        {
            g_lastRegisteredInputPtr = *ppInput;
            for (auto& cmd : g_queuedCommands)
                cmd.registered = false;
        }

        g_lastCmdCount = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(*ppInput) + 0x14DC);

        typedef void(__cdecl* CMDPROC)(const char*);
        typedef void(__thiscall* tAddCmd)(void*, const char*, CMDPROC);
        auto AddCmd = reinterpret_cast<tAddCmd>(g_offsets.fnAddCmd);
        for (auto& cmd : g_queuedCommands)
        {
            if (!cmd.registered)
            {
                AddCmd(*ppInput, cmd.name.c_str(), cmd.pFunc);
                cmd.registered = true;
            }
        }
        g_lastCmdCount = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(*ppInput) + 0x14DC);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void SampUtils::GetCommandDiag(int& outVer, uintptr_t& outInputPtr, int& outCmdCount, bool& outAdded, bool& outSendHook)
{
    outVer = static_cast<int>(GetSampVersion());
    outInputPtr = reinterpret_cast<uintptr_t>(g_lastRegisteredInputPtr);
    outCmdCount = g_lastCmdCount;
    outAdded = !g_queuedCommands.empty() && g_queuedCommands[0].registered;
    outSendHook = g_sendHookInstalled;
}

void SampUtils::ShutdownHooks()
{
    g_hookInputSend.reset();
    g_sendHookInstalled = false;
}

bool SampUtils::AddChatMessage(const char* message, DWORD color)
{
    if (!message || !message[0]) return false;
    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp) return false;

    uintptr_t chatPtrOffset = 0;
    uintptr_t addMessageOffset = 0;
    switch (GetSampVersion())
    {
    case SampVersion::R1: chatPtrOffset = 0x21A0E4; addMessageOffset = 0x645A0; break;
    case SampVersion::R2: chatPtrOffset = 0x21A0EC; addMessageOffset = 0x64670; break;
    case SampVersion::R3: chatPtrOffset = 0x26E8C8; addMessageOffset = 0x679F0; break;
    case SampVersion::R4:
    case SampVersion::R4_2: chatPtrOffset = 0x26EA08; addMessageOffset = 0x68130; break;
    case SampVersion::R5: chatPtrOffset = 0x26EB80; addMessageOffset = 0x68170; break;
    case SampVersion::DL: chatPtrOffset = 0x2ACA10; addMessageOffset = 0x67B50; break;
    default: return false;
    }

    __try
    {
        void** ppChat = reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(hSamp) + chatPtrOffset);
        if (ppChat && *ppChat)
        {
            char safeBuf[145];
            strncpy_s(safeBuf, message, 144);
            safeBuf[144] = '\0';
            typedef void(__thiscall* tAddMessage)(void*, DWORD, const char*);
            reinterpret_cast<tAddMessage>(reinterpret_cast<uintptr_t>(hSamp) + addMessageOffset)(*ppChat, color, safeBuf);
            return true;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

void SampUtils::ToggleCursor(bool bShow)
{
    ResolveOffsets();
    if (!g_offsets.pGamePtr || !g_offsets.fnSetCursorMode) return;
    __try
    {
        void** ppGame = reinterpret_cast<void**>(g_offsets.pGamePtr);
        if (ppGame && *ppGame)
        {
            typedef void(__thiscall* tToggleCursor)(void*, int, bool);
            typedef void(__thiscall* tUnlockCam)(void*);
            reinterpret_cast<tToggleCursor>(g_offsets.fnSetCursorMode)(*ppGame, bShow ? 3 : 0, !bShow);
            if (!bShow && g_offsets.fnUnlockCam)
                reinterpret_cast<tUnlockCam>(g_offsets.fnUnlockCam)(*ppGame);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void SampUtils::FreezeGameControls(bool freeze)
{
    __try
    {
        if (freeze)
        {
            *reinterpret_cast<float*>(0xB73418 + 0xC) = 0.0f;
            *reinterpret_cast<float*>(0xB73418 + 0x10) = 0.0f;
            *reinterpret_cast<float*>(0xB73418 + 0x8) = 0.0f;
            *reinterpret_cast<unsigned char*>(0xB73418 + 0x0) = 0;
            *reinterpret_cast<unsigned char*>(0xB73418 + 0x1) = 0;
        }
        reinterpret_cast<void(__cdecl*)()>(0x541BD0)();
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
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
    if (!pDialog || !ansiText) return false;
    ResolveOffsets();
    __try
    {
        uintptr_t dlgAddr = reinterpret_cast<uintptr_t>(pDialog);
        void* pEditbox = *reinterpret_cast<void**>(dlgAddr + 0x24);
        if (!pEditbox) return false;

        uintptr_t editAddr = reinterpret_cast<uintptr_t>(pEditbox);
        void* pUniBuffer = reinterpret_cast<void*>(editAddr + 0x4D);
        int* pBufSize = reinterpret_cast<int*>(editAddr + 0x51);
        wchar_t** ppwszBuffer = reinterpret_cast<wchar_t**>(editAddr + 0x4D);

        if (*pBufSize < 512 && g_offsets.fnUniBufferSetSize)
        {
            typedef bool(__thiscall* tSetBufferSize)(void*, int);
            reinterpret_cast<tSetBufferSize>(g_offsets.fnUniBufferSetSize)(pUniBuffer, 512);
        }
        if (!*ppwszBuffer || *pBufSize <= 1) return false;

        const int cap = *pBufSize;
        int written = MultiByteToWideChar(CP_ACP, 0, ansiText, -1, *ppwszBuffer, cap);
        if (written <= 0) (*ppwszBuffer)[0] = L'\0';
        else (*ppwszBuffer)[cap - 1] = L'\0';
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

bool SampUtils::GetEditboxText(void* pDialog, char* outBuf, int outSize)
{
    if (!pDialog || !outBuf || outSize <= 0) return false;
    outBuf[0] = '\0';
    __try
    {
        uintptr_t dlgAddr = reinterpret_cast<uintptr_t>(pDialog);
        void* pEditbox = *reinterpret_cast<void**>(dlgAddr + 0x24);
        if (!pEditbox) return false;

        uintptr_t editAddr = reinterpret_cast<uintptr_t>(pEditbox);
        wchar_t* pwszBuffer = *reinterpret_cast<wchar_t**>(editAddr + 0x4D);
        int bufSize = *reinterpret_cast<int*>(editAddr + 0x51);
        if (!IsLikelyUserPtr(reinterpret_cast<uintptr_t>(pwszBuffer)) || bufSize <= 1 || bufSize > 8192)
            return false;

        int written = WideCharToMultiByte(CP_ACP, 0, pwszBuffer, -1, outBuf, outSize, nullptr, nullptr);
        if (written <= 0)
        {
            outBuf[0] = '\0';
            return false;
        }
        outBuf[outSize - 1] = '\0';
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        outBuf[0] = '\0';
        return false;
    }
}

bool SampUtils::TrySetDialogsAsiInput(const char* ansiText)
{
    if (!ansiText) return false;
    HMODULE hDialogs = GetModuleHandleA("Dialogs.asi");
    if (!hDialogs) return false;
    using FnSet = bool(__cdecl*)(const char*);
    auto pFn = reinterpret_cast<FnSet>(GetProcAddress(hDialogs, "Moduri_Dialogs_SetInputText"));
    return pFn ? pFn(ansiText) : false;
}

bool SampUtils::TryGetDialogsAsiInput(char* outBuf, int outSize)
{
    if (!outBuf || outSize <= 0) return false;
    outBuf[0] = '\0';
    HMODULE hDialogs = GetModuleHandleA("Dialogs.asi");
    if (!hDialogs) return false;
    using FnGet = bool(__cdecl*)(char*, int);
    auto pFn = reinterpret_cast<FnGet>(GetProcAddress(hDialogs, "Moduri_Dialogs_GetInputText"));
    return pFn ? pFn(outBuf, outSize) : false;
}

bool SampUtils::TryGetDialogsAsiAutoLoginCheck(int dialogId, bool& outVisible, bool& outChecked)
{
    outVisible = false;
    outChecked = false;
    HMODULE hDialogs = GetModuleHandleA("Dialogs.asi");
    if (!hDialogs) return false;
    using FnGetCheck = bool(__cdecl*)(int, bool*, bool*);
    auto pFn = reinterpret_cast<FnGetCheck>(GetProcAddress(hDialogs, "Moduri_Dialogs_GetAutoLoginSaveCheck"));
    if (!pFn) return false;
    return pFn(dialogId, &outVisible, &outChecked);
}

std::string SampUtils::StripSampColors(const char* raw)
{
    if (!raw) return "";
    std::string out;
    out.reserve(strlen(raw));
    for (size_t i = 0; raw[i] != '\0'; ++i)
    {
        if (raw[i] == '{' && raw[i + 1] != '\0')
        {
            bool hex6 = true;
            for (int k = 1; k <= 6; ++k)
            {
                char c = raw[i + k];
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
                {
                    hex6 = false;
                    break;
                }
            }
            if (hex6 && raw[i + 7] == '}')
            {
                i += 7;
                continue;
            }
        }
        out.push_back(raw[i]);
    }
    return out;
}

ServerSessionInfo SampUtils::GetSessionInfo()
{
    ServerSessionInfo info;
    const auto& cmd = GetCmdLineInfo();

    // Prefer the SA-MP launch nickname (-n) over CPlayerPool's live name so server-side
    // SetPlayerName calls (clan tags like Player[Tag], admin/undercover names) never split
    // one account into duplicates or fail to match on the next login.
    info.nickname = !cmd.nick.empty() ? cmd.nick : ReadLiveLocalName();

    char ipBuf[128] = {};
    char hostBuf[260] = {};
    int livePort = cmd.port > 0 ? cmd.port : 7777;
    ReadNetGameServerSEH(ipBuf, sizeof(ipBuf), hostBuf, sizeof(hostBuf), livePort);

    std::string liveIp = ipBuf;
    std::string liveHostname = hostBuf[0] ? StripSampColors(hostBuf) : std::string();

    const std::string portStr = std::to_string(livePort);
    if (!liveIp.empty())
        info.ipPort = ToLowerAscii(liveIp) + ":" + portStr;

    // If launched with a domain name (-h rpg.b-zone.ro), prefer the domain as canonical key
    // so IP changes on the same server keep working seamlessly!
    if (!cmd.host.empty() && !IsIpV4String(cmd.host))
        info.serverKey = ToLowerAscii(cmd.host) + ":" + portStr;
    else if (!liveIp.empty())
        info.serverKey = ToLowerAscii(liveIp) + ":" + portStr;
    else if (!cmd.host.empty())
        info.serverKey = ToLowerAscii(cmd.host) + ":" + portStr;

    if (!liveHostname.empty())
        info.displayName = liveHostname;
    else if (!cmd.host.empty())
        info.displayName = cmd.host;
    else
        info.displayName = info.serverKey;

    return info;
}
