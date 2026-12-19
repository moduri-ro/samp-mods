#include "SampUtils.h"
#include "Config.h"
#include "Logger.h"
#include "PerfLog.h"
#include "CClock.h"
#include "RenderWare.h"
#include <cstdint>
#include <vector>
#include <safetyhook.hpp>

namespace
{
    struct QueuedCommand
    {
        std::string name;
        void(__cdecl* pFunc)(const char*);
    };
    static std::vector<QueuedCommand> s_queuedCommands;
    static safetyhook::InlineHook s_hookCInputSend;
    static bool s_sendHookInstalled = false;

    static void __fastcall Hooked_CInput_Send(void* pThis, void* /*edx*/, const char* szString)
    {
        if (szString && szString[0] == '/')
        {
            const char* p = szString + 1;
            while (*p == ' ') ++p;

            char cmdName[64];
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

    static bool InstallSendHook()
    {
        if (s_sendHookInstalled)
            return true;

        HMODULE hSamp = GetModuleHandleA("samp.dll");
        if (!hSamp)
            return false;

        uintptr_t sendOffset = 0;
        switch (SampUtils::GetSampVersion())
        {
        case SampVersion::R1: sendOffset = 0x65C60; break;
        case SampVersion::R2: sendOffset = 0x65D30; break;
        case SampVersion::R3: sendOffset = 0x69190; break;
        case SampVersion::R4: sendOffset = 0x698A0; break;
        case SampVersion::R5: sendOffset = 0x69900; break;
        case SampVersion::DL: sendOffset = 0x69340; break;
        default: return false;
        }

        void* target = reinterpret_cast<void*>((uintptr_t)hSamp + sendOffset);
        s_hookCInputSend = safetyhook::create_inline(target, Hooked_CInput_Send);
        if (s_hookCInputSend)
            s_sendHookInstalled = true;
        return s_sendHookInstalled;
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
    return GetModuleHandleA("samp.dll") != NULL;
}

bool SampUtils::IsInputActive()
{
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
        return false;
    }

    return false;
}

static uintptr_t GetPlayerPoolPtr()
{
    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
        return 0;

    const SampVersion ver = SampUtils::GetSampVersion();
    uintptr_t netGamePtrOffset = 0;
    uintptr_t poolsOffset = 0;
    uintptr_t playerPoolOffset = 0;

    switch (ver)
    {
    case SampVersion::R1:
        netGamePtrOffset = 0x21A0F8;
        poolsOffset = 0x3CD;
        playerPoolOffset = 0x18;
        break;
    case SampVersion::R2:
        netGamePtrOffset = 0x21A100;
        poolsOffset = 0x3CD;
        playerPoolOffset = 0x18;
        break;
    case SampVersion::R3:
        netGamePtrOffset = 0x26E8DC;
        poolsOffset = 0x3DE;
        playerPoolOffset = 0x08;
        break;
    case SampVersion::R4:
        netGamePtrOffset = 0x26EA1C;
        poolsOffset = 0x3DE;
        playerPoolOffset = 0x08;
        break;
    case SampVersion::R5:
        netGamePtrOffset = 0x26EB94;
        poolsOffset = 0x3DE;
        playerPoolOffset = 0x04;
        break;
    case SampVersion::DL:
        netGamePtrOffset = 0x2ACA24;
        poolsOffset = 0x3DE;
        playerPoolOffset = 0x08;
        break;
    default:
        return 0;
    }

    __try
    {
        uintptr_t* ppNetGame = reinterpret_cast<uintptr_t*>((uintptr_t)hSamp + netGamePtrOffset);
        if (!ppNetGame || !*ppNetGame)
            return 0;

        uintptr_t* ppPools = reinterpret_cast<uintptr_t*>(*ppNetGame + poolsOffset);
        if (!ppPools || !*ppPools)
            return 0;

        uintptr_t* ppPlayerPool = reinterpret_cast<uintptr_t*>(*ppPools + playerPoolOffset);
        if (!ppPlayerPool || !*ppPlayerPool)
            return 0;

        return *ppPlayerPool;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

int SampUtils::GetLocalPlayerId()
{
    static int s_cachedLocalId = 0;
    static DWORD s_lastIdTick = 0;
    const DWORD now = GetTickCount();
    if (s_lastIdTick != 0 && (now - s_lastIdTick) < 250)
        return s_cachedLocalId;
    s_lastIdTick = now;

    uintptr_t pPool = GetPlayerPoolPtr();
    if (!pPool)
    {
        s_cachedLocalId = 0;
        return 0;
    }

    __try
    {
        uint16_t* pLocalId = reinterpret_cast<uint16_t*>(pPool + 0x04);
        if (pLocalId)
        {
            s_cachedLocalId = static_cast<int>(*pLocalId);
            return s_cachedLocalId;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return s_cachedLocalId;
}

int SampUtils::GetPlayerPing(int playerId)
{
    uintptr_t pPool = GetPlayerPoolPtr();
    if (!pPool)
        return 24;

    __try
    {
        const SampVersion ver = GetSampVersion();
        uintptr_t pingOffset = 0;
        switch (ver)
        {
        case SampVersion::R1:
        case SampVersion::R2:
            pingOffset = 0x26;
            break;
        case SampVersion::R3:
        case SampVersion::R4:
        case SampVersion::R5:
            pingOffset = 0x2E;
            break;
        default:
            pingOffset = 0x26;
            break;
        }

        int* pPing = reinterpret_cast<int*>(pPool + pingOffset);
        if (pPing && *pPing > 0 && *pPing < 1000)
            return *pPing;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return 24;
}

int SampUtils::GetOnlinePlayersCount()
{
    // Cache count for 250ms so we don't scan 1004 slots or resolve pPool every single frame
    static int s_cachedCount = 1;
    static DWORD s_lastScanTick = 0;
    DWORD now = GetTickCount();
    if (s_lastScanTick != 0 && (now - s_lastScanTick) < 250)
        return s_cachedCount;
    s_lastScanTick = now;

    uintptr_t pPool = GetPlayerPoolPtr();
    if (!pPool)
    {
        s_cachedCount = 1;
        return 1;
    }

    __try
    {
        const SampVersion ver = GetSampVersion();
        uintptr_t listedOffset = 0;
        switch (ver)
        {
        case SampVersion::R1:
        case SampVersion::R2:
            listedOffset = 0xFDE;
            break;
        case SampVersion::R3:
        case SampVersion::R4:
        case SampVersion::R5:
            listedOffset = 0xFE6;
            break;
        default:
            listedOffset = 0xFDE;
            break;
        }

        int localId = GetLocalPlayerId();
        int remoteCount = 0;
        bool localCounted = false;

        // In SA-MP 0.3.7 CPlayerPool, iIsListed is an array of 1004 ints (1 = active/listed, 0 = inactive)
        const int* pIsListed = reinterpret_cast<const int*>(pPool + listedOffset);
        for (int i = 0; i < 1004; ++i)
        {
            if (pIsListed[i] == 1)
            {
                remoteCount++;
                if (i == localId)
                    localCounted = true;
            }
        }

        int total = remoteCount + (localCounted ? 0 : 1);
        if (total < 1)
            total = 1;

        static int s_lastLoggedCount = -1;
        if (total != s_lastLoggedCount)
        {
            s_lastLoggedCount = total;
            Log("[CardHUD] Server online players count updated: %d (remote: %d, localId: %d, ver: %d)\n",
                total, remoteCount, localId, (int)ver);
        }

        s_cachedCount = total;
        return total;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return 1;
}

static uintptr_t SafeGetNetGame(HMODULE hSamp, uintptr_t offset)
{
    __try
    {
        uintptr_t* ppNetGame = reinterpret_cast<uintptr_t*>((uintptr_t)hSamp + offset);
        if (ppNetGame && *ppNetGame)
            return *ppNetGame;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return 0;
}

static bool SafeReadSampString(uintptr_t srcPtr, char* outBuf, size_t maxLen)
{
    __try
    {
        const char* szSrc = reinterpret_cast<const char*>(srcPtr);
        if (szSrc && szSrc[0] != '\0')
        {
            size_t i = 0;
            while (szSrc[i] != '\0' && i < maxLen - 1)
            {
                outBuf[i] = szSrc[i];
                ++i;
            }
            outBuf[i] = '\0';
            return true;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return false;
}

std::string SampUtils::GetServerIP()
{
    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp) return "";

    const SampVersion ver = GetSampVersion();
    uintptr_t netGamePtrOffset = 0;
    switch (ver)
    {
    case SampVersion::R1: netGamePtrOffset = 0x21A0F8; break;
    case SampVersion::R2: netGamePtrOffset = 0x21A100; break;
    case SampVersion::R3: netGamePtrOffset = 0x26E8DC; break;
    case SampVersion::R4: netGamePtrOffset = 0x26EA1C; break;
    case SampVersion::R5: netGamePtrOffset = 0x26EB94; break;
    case SampVersion::DL: netGamePtrOffset = 0x2ACA24; break;
    default: return "";
    }

    uintptr_t pNetGame = SafeGetNetGame(hSamp, netGamePtrOffset);
    if (!pNetGame) return "";

    char rawIP[128] = { 0 };
    if (!SafeReadSampString(pNetGame + 0x20, rawIP, sizeof(rawIP)))
        return "";
    return std::string(rawIP);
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

    const SampVersion ver = GetSampVersion();
    uintptr_t netGamePtrOffset = 0;

    switch (ver)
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

    uintptr_t pNetGame = SafeGetNetGame(hSamp, netGamePtrOffset);
    if (!pNetGame)
    {
        s_cachedHost.clear();
        return s_cachedHost;
    }

    char rawHost[260] = { 0 };
    // stSAMP szHostname is at offset 0x121 in 0.3.7
    if (!SafeReadSampString(pNetGame + 0x121, rawHost, sizeof(rawHost)))
    {
        if (!SafeReadSampString(pNetGame + 0x120, rawHost, sizeof(rawHost)))
        {
            SafeReadSampString(pNetGame + 0x2BD, rawHost, sizeof(rawHost));
        }
    }

    if (rawHost[0] == '\0')
    {
        s_cachedHost.clear();
        return s_cachedHost;
    }

    // Clean color codes e.g. {FFFFFF}
    std::string cleaned;
    bool inBracket = false;
    for (size_t i = 0; rawHost[i] != '\0' && i < sizeof(rawHost); ++i)
    {
        if (rawHost[i] == '{') { inBracket = true; continue; }
        if (rawHost[i] == '}') { inBracket = false; continue; }
        if (!inBracket) cleaned += rawHost[i];
    }
    s_cachedHost = cleaned;
    return s_cachedHost;
}

static bool GetTextDrawCoords(uintptr_t pTd, float& outX, float& outY)
{
    __try
    {
        // 1. Check standard 0.3.7 packed offsets (0x98B: fX, 0x98F: fY)
        float x1 = *reinterpret_cast<float*>(pTd + 0x98B);
        float y1 = *reinterpret_cast<float*>(pTd + 0x98F);
        if (!isnan(x1) && !isnan(y1) && x1 >= 0.0f && x1 <= 640.0f && y1 >= 0.0f && y1 <= 480.0f)
        {
            outX = x1;
            outY = y1;
            return true;
        }

        // 2. Check 4-byte aligned offsets (0x994: fX, 0x998: fY)
        float x2 = *reinterpret_cast<float*>(pTd + 0x994);
        float y2 = *reinterpret_cast<float*>(pTd + 0x998);
        if (!isnan(x2) && !isnan(y2) && x2 >= 0.0f && x2 <= 640.0f && y2 >= 0.0f && y2 <= 480.0f)
        {
            outX = x2;
            outY = y2;
            return true;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return false;
}

static bool IsInClockArea(float x, float y)
{
    // Top-right server HUD clock/date band only (excludes minigame/HUD boxes at y >= 97 such as Hunger Games at y=106/126)
    return (x >= 350.0f && x <= 645.0f && y >= 0.0f && y <= 65.0f);
}

static bool CleanSampTimeString(const char* raw, char* out, size_t maxLen)
{
    if (!raw || !out || maxLen == 0) return false;
    size_t outIdx = 0;
    bool inTilde = false;
    bool inBrace = false;
    for (size_t i = 0; raw[i] != '\0' && i < 128 && outIdx < maxLen - 1; ++i)
    {
        if (raw[i] == '~')
        {
            inTilde = !inTilde;
            continue;
        }
        if (inTilde) continue;
        if (raw[i] == '{')
        {
            inBrace = true;
            continue;
        }
        if (raw[i] == '}')
        {
            inBrace = false;
            continue;
        }
        if (inBrace) continue;
        if (raw[i] == ' ') continue;
        out[outIdx++] = raw[i];
    }
    out[outIdx] = '\0';
    return (outIdx > 0);
}

static bool IsClockPattern(const char* s)
{
    if (!s) return false;
    size_t len = 0;
    int colons = 0;
    while (s[len] != '\0')
    {
        if (s[len] == ':') colons++;
        else if (s[len] < '0' || s[len] > '9') return false;
        len++;
        if (len > 8) return false;
    }
    if (len < 4 || len > 8) return false;
    return (colons == 1 || colons == 2);
}

static bool IsDatePattern(const char* s)
{
    if (!s) return false;
    size_t len = 0;
    char sep = 0;
    int sepCount = 0;
    while (s[len] != '\0')
    {
        if (s[len] == '.' || s[len] == '/' || s[len] == '-')
        {
            if (sep == 0) sep = s[len];
            else if (sep != s[len]) return false;
            sepCount++;
        }
        else if (s[len] < '0' || s[len] > '9')
        {
            return false;
        }
        len++;
        if (len > 10) return false;
    }
    if (len < 8 || len > 10) return false;
    return (sepCount == 2);
}

static bool IsSecondsPattern(const char* s)
{
    if (!s) return false;
    const char* digits = (s[0] == ':') ? (s + 1) : s;
    if (isdigit(static_cast<unsigned char>(digits[0])) &&
        isdigit(static_cast<unsigned char>(digits[1])) &&
        digits[2] == '\0')
    {
        const int val = (digits[0] - '0') * 10 + (digits[1] - '0');
        return (val >= 0 && val <= 59);
    }
    return false;
}

typedef void (__thiscall *CTextDraw_Draw_fn)(void* pThis);
static CTextDraw_Draw_fn s_origCTextDrawDraw = nullptr;

static bool s_suppressServerClock = false;
static std::string s_hookClockTime;
static std::string s_hookClockDate;
static std::string s_hookSeconds;
static int   s_adminReports      = 0;
static int   s_adminCheaters     = -1;
static DWORD s_lastAdminHudTick  = 0;
static std::string s_timerLabel;
static std::string s_timerValue;
static bool  s_timerIsJail       = false;
static DWORD s_lastTimerTick     = 0;
static DWORD s_lastHookClockTick = 0;
static DWORD s_lastHookDateTick = 0;
static DWORD s_lastHookSecondsTick = 0;
static std::string s_serverClockSourceDesc = "None";
static safetyhook::InlineHook s_hookCTextDrawDraw;
static safetyhook::InlineHook s_hookCFontPrintString;
static DWORD s_lastFontClockTick = 0;

static std::string s_lastObservedMinuteStr;
static DWORD s_minuteChangeTick = 0;
static DWORD s_lastObservedTick = 0;
static DWORD s_lastPauseOrUnfocusTick = 0;
static bool s_hasMinuteChanged = false;

static bool IsGameWindowFocused()
{
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    return fgPid == GetCurrentProcessId();
}

static int ParseHHMMToMinutes(const std::string& hhmm)
{
    size_t colon = hhmm.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= hhmm.size())
        return -1;
    int h = atoi(hhmm.substr(0, colon).c_str());
    int m = atoi(hhmm.substr(colon + 1).c_str());
    if (h < 0 || h > 23 || m < 0 || m > 59)
        return -1;
    return h * 60 + m;
}

static void TrackMinuteRollover(const std::string& timeStr)
{
    if (timeStr.empty()) return;
    std::string hhmm = timeStr;
    size_t firstColon = hhmm.find(':');
    if (firstColon != std::string::npos)
    {
        size_t secondColon = hhmm.find(':', firstColon + 1);
        if (secondColon != std::string::npos)
        {
            hhmm = hhmm.substr(0, secondColon);
        }
    }

    const DWORD now = GetTickCount();
    const bool focused = IsGameWindowFocused();
    const DWORD gapMs = (s_lastObservedTick != 0) ? (now - s_lastObservedTick) : 0;
    s_lastObservedTick = now;

    // Detect Alt+Tab, window unfocus, or render-loop freeze (even in windowed mode)
    if (!focused || gapMs >= 1000)
    {
        s_lastPauseOrUnfocusTick = now;
        if (s_hasMinuteChanged)
        {
            s_hasMinuteChanged = false;
            Log("[CardHUD] Alt+Tab/freeze detected (focused=%d, gap=%lums) -> seconds reset to '--' until next minute tick\n",
                focused ? 1 : 0, static_cast<unsigned long>(gapMs));
        }
    }

    if (s_lastObservedMinuteStr.empty())
    {
        s_lastObservedMinuteStr = hhmm;
        s_minuteChangeTick = 0;
        s_hasMinuteChanged = false;
    }
    else if (s_lastObservedMinuteStr != hhmm)
    {
        const int prevMin = ParseHHMMToMinutes(s_lastObservedMinuteStr);
        const int newMin = ParseHHMMToMinutes(hhmm);
        const int deltaMin = (prevMin >= 0 && newMin >= 0) ? ((newMin - prevMin + 1440) % 1440) : 1;

        // Ignore queued SA-MP catch-up packets that arrive within 4s of returning from Alt+Tab/freeze
        const bool recentlyPaused = (s_lastPauseOrUnfocusTick != 0 && (now - s_lastPauseOrUnfocusTick) < 4000);
        const bool isCleanRollover = (deltaMin == 1) && (gapMs < 1000) && focused && !recentlyPaused;

        s_lastObservedMinuteStr = hhmm;

        if (isCleanRollover)
        {
            s_minuteChangeTick = now;
            s_hasMinuteChanged = true;
            Log("[CardHUD] Server minute rollover (clean): '%s' -> seconds synchronized to :00\n", hhmm.c_str());
        }
        else
        {
            s_hasMinuteChanged = false;
            Log("[CardHUD] Ignored post-Alt+Tab catch-up minute '%s' (waiting for next clean tick)\n", hhmm.c_str());
        }
    }
}

static bool ExtractTimeFromText(const char* raw, char* outTime, size_t maxTime)
{
    if (!raw || !outTime || maxTime < 6) return false;
    // Strip ~tags~ and {hex} while keeping spaces/newlines as word separators
    char buf[96] = { 0 };
    size_t bi = 0;
    bool inTilde = false, inBrace = false;
    for (size_t i = 0; raw[i] != '\0' && i < 128 && bi < sizeof(buf) - 1; ++i)
    {
        char c = raw[i];
        if (c == '~') { inTilde = !inTilde; if (!inTilde && bi > 0 && buf[bi - 1] != ' ') buf[bi++] = ' '; continue; }
        if (inTilde) continue;
        if (c == '{') { inBrace = true; continue; }
        if (c == '}') { inBrace = false; continue; }
        if (inBrace) continue;
        buf[bi++] = c;
    }
    buf[bi] = '\0';
    if (bi == 0 || bi > 44) return false;

    // Look for valid HH:MM or HH:MM:SS bounded by non-digits
    for (size_t i = 0; buf[i] != '\0'; ++i)
    {
        if (buf[i] < '0' || buf[i] > '9') continue;
        if (i > 0 && buf[i - 1] >= '0' && buf[i - 1] <= '9') continue;

        size_t p = i;
        int h = buf[p++] - '0';
        if (buf[p] >= '0' && buf[p] <= '9') h = h * 10 + (buf[p++] - '0');
        if (buf[p] != ':') continue;
        p++;
        if (buf[p] < '0' || buf[p] > '9' || buf[p + 1] < '0' || buf[p + 1] > '9') continue;
        int m = (buf[p] - '0') * 10 + (buf[p + 1] - '0');
        p += 2;
        if (h < 0 || h > 23 || m < 0 || m > 59) continue;

        int s = -1;
        if (buf[p] == ':' && buf[p + 1] >= '0' && buf[p + 1] <= '9' && buf[p + 2] >= '0' && buf[p + 2] <= '9')
        {
            int sv = (buf[p + 1] - '0') * 10 + (buf[p + 2] - '0');
            if (sv >= 0 && sv <= 59)
            {
                s = sv;
                p += 3;
            }
        }
        if (buf[p] >= '0' && buf[p] <= '9') continue;

        if (s >= 0)
            sprintf_s(outTime, maxTime, "%02d:%02d:%02d", h, m, s);
        else
            sprintf_s(outTime, maxTime, "%02d:%02d", h, m);
        return true;
    }
    return false;
}

static bool ExtractDateFromText(const char* raw, char* outDate, size_t maxDate)
{
    if (!raw || !outDate || maxDate < 11) return false;
    char buf[96] = { 0 };
    size_t bi = 0;
    bool inTilde = false, inBrace = false;
    for (size_t i = 0; raw[i] != '\0' && i < 128 && bi < sizeof(buf) - 1; ++i)
    {
        char c = raw[i];
        if (c == '~') { inTilde = !inTilde; if (!inTilde && bi > 0 && buf[bi - 1] != ' ') buf[bi++] = ' '; continue; }
        if (inTilde) continue;
        if (c == '{') { inBrace = true; continue; }
        if (c == '}') { inBrace = false; continue; }
        if (inBrace) continue;
        buf[bi++] = c;
    }
    buf[bi] = '\0';
    if (bi == 0 || bi > 44) return false;

    for (size_t i = 0; buf[i] != '\0'; ++i)
    {
        if (buf[i] < '0' || buf[i] > '9') continue;
        if (i > 0 && buf[i - 1] >= '0' && buf[i - 1] <= '9') continue;

        size_t p = i;
        int d = buf[p++] - '0';
        if (buf[p] >= '0' && buf[p] <= '9') d = d * 10 + (buf[p++] - '0');
        char sep = buf[p];
        if (sep != '.' && sep != '/' && sep != '-') continue;
        p++;
        if (buf[p] < '0' || buf[p] > '9') continue;
        int mo = buf[p++] - '0';
        if (buf[p] >= '0' && buf[p] <= '9') mo = mo * 10 + (buf[p++] - '0');
        if (buf[p] != sep) continue;
        p++;
        if (buf[p] < '0' || buf[p] > '9' || buf[p + 1] < '0' || buf[p + 1] > '9') continue;
        int y = (buf[p] - '0') * 10 + (buf[p + 1] - '0');
        p += 2;
        if (buf[p] >= '0' && buf[p] <= '9' && buf[p + 1] >= '0' && buf[p + 1] <= '9')
        {
            y = y * 100 + (buf[p] - '0') * 10 + (buf[p + 1] - '0');
            p += 2;
        }
        else
        {
            y += 2000;
        }
        if (buf[p] >= '0' && buf[p] <= '9') continue;
        if (d < 1 || d > 31 || mo < 1 || mo > 12 || y < 2000 || y > 2100) continue;

        sprintf_s(outDate, maxDate, "%02d.%02d.%04d", d, mo, y);
        return true;
    }
    return false;
}

static bool ParseAdminReportsText(const char* raw, int& outReports, int& outCheaters)
{
    if (!raw || raw[0] == '\0')
        return false;

    char buf[128] = { 0 };
    size_t bi = 0;
    bool inTilde = false, inBrace = false;
    for (size_t i = 0; raw[i] != '\0' && i < 160 && bi < sizeof(buf) - 1; ++i)
    {
        char c = raw[i];
        if (c == '~') { inTilde = !inTilde; continue; }
        if (inTilde) continue;
        if (c == '{') { inBrace = true; continue; }
        if (c == '}') { inBrace = false; continue; }
        if (inBrace) continue;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        buf[bi++] = c;
    }
    buf[bi] = '\0';

    const char* repPos = strstr(buf, "reports:");
    if (!repPos)
        return false;

    const char* p = repPos + 8;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p < '0' || *p > '9')
        return false;
    int reps = 0;
    while (*p >= '0' && *p <= '9') { reps = reps * 10 + (*p - '0'); ++p; }

    int cheats = -1;
    const char* chPos = strstr(buf, "cheaters:");
    if (chPos)
    {
        const char* q = chPos + 9;
        while (*q == ' ' || *q == '\t') ++q;
        if (*q >= '0' && *q <= '9')
        {
            cheats = 0;
            while (*q >= '0' && *q <= '9') { cheats = cheats * 10 + (*q - '0'); ++q; }
        }
    }

    outReports  = reps;
    outCheaters = cheats;
    return true;
}

bool SampUtils::GetAdminReportsStatus(int& outReports, int& outCheaters)
{
    if (s_lastAdminHudTick == 0 || (GetTickCount() - s_lastAdminHudTick) > 1500)
        return false;
    outReports  = s_adminReports;
    outCheaters = s_adminCheaters;
    return true;
}

static bool ParseWantedOrJailTimerText(const char* raw, std::string& outLabel, std::string& outValue, bool& outIsJail)
{
    if (!raw || raw[0] == '\0')
        return false;

    char clean[160] = { 0 };
    char lower[160] = { 0 };
    size_t bi = 0;
    bool inTilde = false, inBrace = false;
    for (size_t i = 0; raw[i] != '\0' && i < 180 && bi < sizeof(clean) - 1; ++i)
    {
        char c = raw[i];
        if (c == '~') { inTilde = !inTilde; continue; }
        if (inTilde) continue;
        if (c == '{') { inBrace = true; continue; }
        if (c == '}') { inBrace = false; continue; }
        if (inBrace) continue;
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        clean[bi] = c;
        lower[bi] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        ++bi;
    }
    clean[bi] = '\0';
    lower[bi] = '\0';
    if (bi < 10)
        return false;

    struct PatternDef { const char* prefix; const char* prettyLabel; bool isJail; };
    static const PatternDef kPatterns[] = {
        { "wanted scade in:",    "Wanted scade in:",     false },
        { "wanted decreses in:", "Wanted decreases in:", false },
        { "wanted decreases in:","Wanted decreases in:", false },
        { "eliberat in:",        "Eliberat in:",         true  },
        { "released in:",        "Released in:",         true  },
    };

    for (const auto& pat : kPatterns)
    {
        const char* match = strstr(lower, pat.prefix);
        if (!match)
            continue;
        const size_t prefixOff = static_cast<size_t>(match - lower) + strlen(pat.prefix);
        std::string val = clean + prefixOff;
        while (!val.empty() && val.front() == ' ') val.erase(val.begin());
        while (!val.empty() && val.back() == ' ') val.pop_back();
        if (val.empty())
            return false;

        outLabel  = pat.prettyLabel;
        outValue  = val;
        outIsJail = pat.isJail;
        return true;
    }
    return false;
}

bool SampUtils::GetWantedJailTimer(std::string& outLabel, std::string& outValue, bool& outIsJail)
{
    if (s_lastTimerTick == 0 || (GetTickCount() - s_lastTimerTick) > 600 || s_timerValue.empty())
        return false;
    outLabel  = s_timerLabel;
    outValue  = s_timerValue;
    outIsJail = s_timerIsJail;
    return true;
}

static void __fastcall Hooked_CTextDraw_Draw(void* pThis, void* /*edx*/)
{
    if (!pThis || !s_origCTextDrawDraw)
        return;

    const LARGE_INTEGER tdStart = PerfLog::Now();
    if (PerfLog::s_enabled)
        PerfLog::g_acc.tdCalls++;

    const char* szText = reinterpret_cast<const char*>(pThis);
    const char* szString = reinterpret_cast<const char*>(reinterpret_cast<uintptr_t>(pThis) + 801);
    const bool hasText = (szText && szText[0] != '\0');
    const bool hasString = (szString && szString[0] != '\0');
    const char* rawSrc = hasText ? szText : (hasString ? szString : nullptr);
    if (!rawSrc)
    {
        PerfLog::AddTicks(PerfLog::g_acc.tdHook, tdStart);
        if (s_hookCTextDrawDraw)
            s_hookCTextDrawDraw.thiscall<void>(pThis);
        else if (s_origCTextDrawDraw)
            s_origCTextDrawDraw(pThis);
        return;
    }

    // Intercept server Admin HUD ("REPORTS: X / Cheaters: Y", e.g. bugged-samp SetTrAdminHud)
    // and render it natively inside CardHUD below the HUD stack so it never overlaps Health/Armour!
    const bool textHasColon = hasText && (strchr(szText, ':') != nullptr);
    const bool stringHasColon = hasString && (strchr(szString, ':') != nullptr);
    if (textHasColon || stringHasColon)
    {
        int parsedReports = 0, parsedCheaters = -1;
        if ((textHasColon && ParseAdminReportsText(szText, parsedReports, parsedCheaters)) ||
            (stringHasColon && ParseAdminReportsText(szString, parsedReports, parsedCheaters)))
        {
            s_adminReports     = parsedReports;
            s_adminCheaters    = parsedCheaters;
            s_lastAdminHudTick = GetTickCount();
            if (Config::IsEnabled())
            {
                PerfLog::AddTicks(PerfLog::g_acc.tdHook, tdStart);
                return;
            }
        }

        // Intercept server Wanted / Jail countdown PlayerTextDraw ("Wanted scade in: ...", "Eliberat in: ...")
        // and render it natively aligned inside CardHUD instead of raw server font!
        std::string lbl, val;
        bool isJail = false;
        if ((textHasColon && ParseWantedOrJailTimerText(szText, lbl, val, isJail)) ||
            (stringHasColon && ParseWantedOrJailTimerText(szString, lbl, val, isJail)))
        {
            s_timerLabel    = lbl;
            s_timerValue    = val;
            s_timerIsJail   = isJail;
            s_lastTimerTick = GetTickCount();
            if (Config::IsEnabled())
            {
                PerfLog::AddTicks(PerfLog::g_acc.tdHook, tdStart);
                return;
            }
        }
    }

    float tdX = 0.0f, tdY = 0.0f;
    const bool hasCoords = GetTextDrawCoords(reinterpret_cast<uintptr_t>(pThis), tdX, tdY);
    const bool inArea = !hasCoords || IsInClockArea(tdX, tdY);

    if (inArea)
    {
        char clean[64] = { 0 };
        if (!CleanSampTimeString(szText, clean, sizeof(clean)))
        {
            CleanSampTimeString(szString, clean, sizeof(clean));
        }

        if (clean[0] != '\0')
        {
            char extractedTime[16] = { 0 };
            char extractedDate[16] = { 0 };

            bool isClock = IsClockPattern(clean);
            bool isDate  = !isClock && IsDatePattern(clean);
            const bool allowBareSec = (clean[0] == ':') || (hasCoords && s_lastHookClockTick != 0 && (GetTickCount() - s_lastHookClockTick) < 3000);
            const bool isSec = !isClock && !isDate && allowBareSec && IsSecondsPattern(clean);

            // Also support combined or labeled server clock textdraws (e.g. "27.11.2026~n~00:47", "Ora: 00:47")
            if (!isClock && !isDate && !isSec && rawSrc)
            {
                if (ExtractTimeFromText(rawSrc, extractedTime, sizeof(extractedTime)))
                {
                    isClock = true;
                    ExtractDateFromText(rawSrc, extractedDate, sizeof(extractedDate));
                }
                else if (ExtractDateFromText(rawSrc, extractedDate, sizeof(extractedDate)))
                {
                    isDate = true;
                }
            }

            const bool shouldSuppress = Config::IsEnabled() && Config::HideServerClock();

            if (isClock)
            {
                const char* finalTime = (extractedTime[0] != '\0') ? extractedTime : clean;
                static std::string s_lastLoggedClock;
                if (s_lastLoggedClock != finalTime)
                {
                    Log("[CardHUD] Hook intercepted server clock textdraw: '%s' (pos: %.1f, %.1f)\n", finalTime, tdX, tdY);
                    s_lastLoggedClock = finalTime;
                }
                TrackMinuteRollover(finalTime);
                s_hookClockTime = finalTime;
                s_serverClockSourceDesc = "TextDraw";
                s_lastHookClockTick = GetTickCount();
                if (extractedDate[0] != '\0')
                {
                    s_hookClockDate = extractedDate;
                    s_lastHookDateTick = GetTickCount();
                }
                if (shouldSuppress)
                {
                    PerfLog::AddTicks(PerfLog::g_acc.tdHook, tdStart);
                    return; // 100% SUPPRESSED FROM RENDERING!
                }
            }
            else if (isDate)
            {
                const char* finalDate = (extractedDate[0] != '\0') ? extractedDate : clean;
                static std::string s_lastLoggedDate;
                if (s_lastLoggedDate != finalDate)
                {
                    Log("[CardHUD] Hook intercepted server date textdraw: '%s' (pos: %.1f, %.1f)\n", finalDate, tdX, tdY);
                    s_lastLoggedDate = finalDate;
                }
                s_hookClockDate = finalDate;
                s_lastHookDateTick = GetTickCount();
                if (shouldSuppress)
                {
                    PerfLog::AddTicks(PerfLog::g_acc.tdHook, tdStart);
                    return; // 100% SUPPRESSED FROM RENDERING!
                }
            }
            else if (isSec)
            {
                static bool s_logged = false;
                if (!s_logged)
                {
                    Log("[CardHUD] Hook intercepted server seconds textdraw: '%s' (pos: %.1f, %.1f)\n", clean, tdX, tdY);
                    s_logged = true;
                }
                const char* pSec = clean;
                if (pSec[0] == ':') pSec++;
                s_hookSeconds = pSec;
                s_lastHookSecondsTick = GetTickCount();
                if (shouldSuppress)
                {
                    PerfLog::AddTicks(PerfLog::g_acc.tdHook, tdStart);
                    return; // 100% SUPPRESSED FROM RENDERING!
                }
            }
        }
    }

    PerfLog::AddTicks(PerfLog::g_acc.tdHook, tdStart);
    if (s_hookCTextDrawDraw)
        s_hookCTextDrawDraw.thiscall<void>(pThis);
    else if (s_origCTextDrawDraw)
        s_origCTextDrawDraw(pThis);
}

static void __cdecl Hooked_CFont_PrintString(float x, float y, const char* text)
{
    const DWORD now = GetTickCount();
    const bool tdHookActive = (s_lastHookClockTick != 0 && (now - s_lastHookClockTick) < 2000);
    if (!tdHookActive && text && text[0] != '\0' &&
        RsGlobal.maximumWidth > 0 && RsGlobal.maximumHeight > 0 &&
        x >= static_cast<float>(RsGlobal.maximumWidth) * 0.55f &&
        y <= static_cast<float>(RsGlobal.maximumHeight) * 0.25f)
    {
        char clean[64] = { 0 };
        if (CleanSampTimeString(text, clean, sizeof(clean)) && clean[0] != '\0')
        {
            const bool isClock = IsClockPattern(clean);
            const bool isDate  = !isClock && IsDatePattern(clean);
            const bool isSec   = !isClock && !isDate && (clean[0] == ':' || (s_lastFontClockTick != 0 && (now - s_lastFontClockTick) < 3000)) && IsSecondsPattern(clean);
            const bool shouldSuppress = Config::IsEnabled() && Config::HideServerClock();

            if (isClock)
            {
                TrackMinuteRollover(clean);
                s_hookClockTime = clean;
                s_serverClockSourceDesc = "CFont";
                s_lastFontClockTick = now;
                if (shouldSuppress) return;
            }
            else if (isDate)
            {
                s_hookClockDate = clean;
                s_lastFontClockTick = now;
                if (shouldSuppress) return;
            }
            else if (isSec)
            {
                const char* pSec = clean;
                if (pSec[0] == ':') pSec++;
                s_hookSeconds = pSec;
                s_lastHookSecondsTick = now;
                if (shouldSuppress) return;
            }
        }
    }
    if (s_hookCFontPrintString)
        s_hookCFontPrintString.ccall<void>(x, y, text);
}

void SampUtils::InstallTextDrawHooks()
{
    static bool s_hookInstalled = false;
    if (s_hookInstalled) return;

    if (!s_hookCFontPrintString)
    {
        s_hookCFontPrintString = safetyhook::create_inline(
            reinterpret_cast<void*>(0x71A700), Hooked_CFont_PrintString);
    }

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp) return;

    const SampVersion ver = GetSampVersion();
    uintptr_t poolDrawAddr = 0;
    if (ver == SampVersion::R1 || ver == SampVersion::R2)
        poolDrawAddr = reinterpret_cast<uintptr_t>(hSamp) + 0x1AD40;
    else if (ver == SampVersion::R3 || ver == SampVersion::R4)
        poolDrawAddr = reinterpret_cast<uintptr_t>(hSamp) + 0x1E0E0;
    else if (ver == SampVersion::R5)
        poolDrawAddr = reinterpret_cast<uintptr_t>(hSamp) + 0x1E830;
    else if (ver == SampVersion::DL)
        poolDrawAddr = reinterpret_cast<uintptr_t>(hSamp) + 0x1E2F0;
    else
        return;

    if (IsBadReadPtr(reinterpret_cast<void*>(poolDrawAddr), 64))
        return;

    // Skip 5-byte JMP at poolDrawAddr if another plugin (e.g. SA-MP Addon) hooked CTextDrawPool::Draw
    const uintptr_t startOff = (*reinterpret_cast<uint8_t*>(poolDrawAddr) == 0xE9) ? 5 : 0;
    uintptr_t callSite = 0;
    for (uintptr_t i = startOff; i < 64; ++i)
    {
        if (*reinterpret_cast<uint8_t*>(poolDrawAddr + i) == 0xE8)
        {
            callSite = poolDrawAddr + i;
            break;
        }
    }

    if (!callSite)
    {
        Log("[CardHUD] Could not find CALL in CTextDrawPool::Draw at 0x%p\n", (void*)poolDrawAddr);
        s_hookInstalled = true;
        return;
    }

    int32_t origRel = *reinterpret_cast<int32_t*>(callSite + 1);
    s_origCTextDrawDraw = reinterpret_cast<CTextDraw_Draw_fn>(callSite + 5 + origRel);

    if (!s_hookCTextDrawDraw)
    {
        s_hookCTextDrawDraw = safetyhook::create_inline(
            reinterpret_cast<void*>(s_origCTextDrawDraw), Hooked_CTextDraw_Draw);
    }
    if (s_hookCTextDrawDraw)
    {
        s_hookInstalled = true;
        Log("[CardHUD] Successfully hooked CTextDraw::Draw at 0x%p (callsite 0x%p)!\n",
            (void*)s_origCTextDrawDraw, (void*)callSite);
    }
}

static bool SuppressTextdrawsRaw(uintptr_t pPools, bool suppress,
    char* outTime, size_t maxTime,
    char* outDate, size_t maxDate,
    char* outSeconds, size_t maxSeconds)
{
    if (!pPools) return false;

    const SampVersion ver = SampUtils::GetSampVersion();
    uintptr_t preferredOffset = 0x10;
    if (ver == SampVersion::R3 || ver == SampVersion::R4)
        preferredOffset = 0x20;
    else if (ver == SampVersion::R5)
        preferredOffset = 0x1C;
    else
        preferredOffset = 0x10;

    __try
    {
        uintptr_t pTDPool = 0;
        uintptr_t testOffsets[] = { preferredOffset, 0x10, 0x20, 0x1C, 0x14, 0x0C };
        
        for (uintptr_t off : testOffsets)
        {
            uintptr_t* ppTD = reinterpret_cast<uintptr_t*>(pPools + off);
            if (ppTD && *ppTD > 0x10000)
            {
                int* pFlags = reinterpret_cast<int*>(*ppTD);
                // In CTextDrawPool, m_bNotEmpty starts with flags (0 or 1)
                bool plausible = true;
                for (int k = 0; k < 16; ++k)
                {
                    if (pFlags[k] != 0 && pFlags[k] != 1)
                    {
                        plausible = false;
                        break;
                    }
                }
                if (plausible)
                {
                    pTDPool = *ppTD;
                    break;
                }
            }
        }

        if (!pTDPool)
            return false;

        int* pIsListed = reinterpret_cast<int*>(pTDPool);
        uintptr_t* ppTextdraw = reinterpret_cast<uintptr_t*>(pTDPool + 0x2400);

        static bool s_loggedPool = false;
        if (!s_loggedPool)
        {
            Log("[CardHUD] Connected to CTextDrawPool at 0x%p (array at 0x%p, ver: %d)\n", (void*)pTDPool, (void*)ppTextdraw, (int)ver);
            s_loggedPool = true;
        }

        bool foundAny = false;
        static bool s_loggedClock = false;
        static bool s_loggedDate = false;
        static bool s_loggedSeconds = false;

        // Scan 2048 global textdraw slots
        for (int i = 0; i < 2048; ++i)
        {
            if (pIsListed[i] != 1) continue;

            uintptr_t pTd = ppTextdraw[i];
            if (!pTd || pTd < 0x10000) continue;

            float tdX = 0.0f, tdY = 0.0f;
            const bool hasCoords = GetTextDrawCoords(pTd, tdX, tdY);
            if (hasCoords && !IsInClockArea(tdX, tdY)) continue;

            char* szText = reinterpret_cast<char*>(pTd);
            char* szString = reinterpret_cast<char*>(pTd + 801);

            char clean[64] = { 0 };
            if (!CleanSampTimeString(szText, clean, sizeof(clean)))
            {
                if (!CleanSampTimeString(szString, clean, sizeof(clean)))
                    continue;
            }

            bool isClock = IsClockPattern(clean);
            bool isDate = !isClock && IsDatePattern(clean);
            const bool allowBareSec = (clean[0] == ':') || (hasCoords && outTime[0] != '\0');
            bool isSeconds = !isClock && !isDate && allowBareSec && IsSecondsPattern(clean);

            if (isClock)
            {
                foundAny = true;
                if (!s_loggedClock)
                {
                    Log("[CardHUD] Identified Server Clock textdraw at index %d (pos: %.1f, %.1f): '%s'\n", i, tdX, tdY, clean);
                    s_loggedClock = true;
                }
                if (outTime[0] == '\0')
                {
                    strcpy_s(outTime, maxTime, clean);
                }

            }
            else if (isDate)
            {
                foundAny = true;
                if (!s_loggedDate)
                {
                    Log("[CardHUD] Identified Server Date textdraw at index %d (pos: %.1f, %.1f): '%s'\n", i, tdX, tdY, clean);
                    s_loggedDate = true;
                }
                if (outDate[0] == '\0')
                {
                    strcpy_s(outDate, maxDate, clean);
                }

            }
            else if (isSeconds)
            {
                foundAny = true;
                if (!s_loggedSeconds)
                {
                    Log("[CardHUD] Identified Server Seconds textdraw at index %d (pos: %.1f, %.1f): '%s'\n", i, tdX, tdY, clean);
                    s_loggedSeconds = true;
                }
                if (outSeconds[0] == '\0')
                {
                    const char* pSec = clean;
                    if (pSec[0] == ':') pSec++;
                    strcpy_s(outSeconds, maxSeconds, pSec);
                }

            }
        }

        return foundAny;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return false;
}

static uintptr_t SafeGetPoolsFromNetGame(uintptr_t pNetGame, uintptr_t poolsOffset)
{
    __try
    {
        uintptr_t* ppPools = reinterpret_cast<uintptr_t*>(pNetGame + poolsOffset);
        if (ppPools && *ppPools)
            return *ppPools;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return 0;
}

void SampUtils::GetAndSuppressServerClock(bool suppress, std::string& outTime, std::string& outDate)
{
    outTime.clear();
    outDate.clear();

    uintptr_t pPools = 0;
    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (hSamp)
    {
        const SampVersion ver = GetSampVersion();
        uintptr_t netGamePtrOffset = 0;
        uintptr_t poolsOffset = 0;

        switch (ver)
        {
        case SampVersion::R1:
            netGamePtrOffset = 0x21A0F8;
            poolsOffset = 0x3CD;
            break;
        case SampVersion::R2:
            netGamePtrOffset = 0x21A100;
            poolsOffset = 0x3CD;
            break;
        case SampVersion::R3:
            netGamePtrOffset = 0x26E8DC;
            poolsOffset = 0x3DE;
            break;
        case SampVersion::R4:
            netGamePtrOffset = 0x26EA1C;
            poolsOffset = 0x3DE;
            break;
        case SampVersion::R5:
            netGamePtrOffset = 0x26EB94;
            poolsOffset = 0x3DE;
            break;
        case SampVersion::DL:
            netGamePtrOffset = 0x2ACA24;
            poolsOffset = 0x3DE;
            break;
        default:
            break;
        }

        if (netGamePtrOffset != 0 && poolsOffset != 0)
        {
            uintptr_t pNetGame = SafeGetNetGame(hSamp, netGamePtrOffset);
            if (pNetGame)
            {
                pPools = SafeGetPoolsFromNetGame(pNetGame, poolsOffset);
            }
        }
    }

    s_suppressServerClock = suppress;
    InstallTextDrawHooks();

    const DWORD now = GetTickCount();
    const bool hasHookTime = ((s_lastHookClockTick != 0 && (now - s_lastHookClockTick) < 120000) ||
                              (s_lastFontClockTick != 0 && (now - s_lastFontClockTick) < 120000));
    const bool hasHookDate = ((s_lastHookDateTick != 0 && (now - s_lastHookDateTick) < 120000) ||
                              (s_lastFontClockTick != 0 && (now - s_lastFontClockTick) < 120000));

    if (hasHookTime && !s_hookClockTime.empty())
    {
        outTime = s_hookClockTime;
        s_serverClockSourceDesc = "TextDraw";
    }

    if (hasHookDate && !s_hookClockDate.empty())
    {
        outDate = s_hookClockDate;
    }

    // Secondary fallback: memory pool scan (only when hooks haven't caught clock & date yet)
    char rawTime[32] = { 0 };
    char rawDate[32] = { 0 };
    char rawSeconds[8] = { 0 };

    static DWORD s_lastPoolScanTick = 0;
    if (pPools && (!hasHookTime || !hasHookDate))
    {
        if ((now - s_lastPoolScanTick >= 250) || (!hasHookTime && (now - s_lastPoolScanTick >= 100)))
        {
            s_lastPoolScanTick = now;
            SuppressTextdrawsRaw(pPools, suppress, rawTime, sizeof(rawTime), rawDate, sizeof(rawDate), rawSeconds, sizeof(rawSeconds));
        }
    }

    if (outTime.empty() && rawTime[0] != '\0')
    {
        outTime = rawTime;
        s_serverClockSourceDesc = "TextDraw (pool)";
    }

    if (outDate.empty() && rawDate[0] != '\0')
    {
        outDate = rawDate;
    }

    if (outTime.empty() || outDate.empty())
    {
        SYSTEMTIME st;
        GetLocalTime(&st);

        if (outTime.empty())
        {
            if (IsSampAvailable() && CClock::ms_nGameClockHours < 24 && CClock::ms_nGameClockMinutes < 60)
            {
                char tb[16];
                sprintf_s(tb, "%02d:%02d", CClock::ms_nGameClockHours, CClock::ms_nGameClockMinutes);
                outTime = tb;
                s_serverClockSourceDesc = "World Time";
            }
            else
            {
                char tb[16];
                sprintf_s(tb, "%02d:%02d", st.wHour, st.wMinute);
                outTime = tb;
                s_serverClockSourceDesc = "PC (Fallback)";
            }
        }

        if (outDate.empty())
        {
            char db[16];
            sprintf_s(db, "%02d.%02d.%04d", st.wDay, st.wMonth, st.wYear);
            outDate = db;
        }
    }

    TrackMinuteRollover(outTime);
}

void SampUtils::GetServerClockComponents(bool suppress, std::string& outTime, std::string& outSeconds, std::string& outDate)
{
    std::string serverTime;
    GetAndSuppressServerClock(suppress, serverTime, outDate);

    const DWORD now = GetTickCount();
    outTime = serverTime;
    outSeconds = "00";

    // 1. Check if serverTime has HH:MM:SS format
    size_t firstColon = serverTime.find(':');
    size_t secondColon = (firstColon != std::string::npos) ? serverTime.find(':', firstColon + 1) : std::string::npos;
    if (firstColon != std::string::npos && secondColon != std::string::npos)
    {
        outTime = serverTime.substr(0, secondColon);
        outSeconds = serverTime.substr(secondColon + 1);
    }
    // 2. Or if server sends a dedicated seconds textdraw (e.g. pos 608, 27 on server-samp-source)
    else if (!s_hookSeconds.empty() && s_lastHookSecondsTick != 0 && (now - s_lastHookSecondsTick) < 5000)
    {
        outSeconds = s_hookSeconds;
    }
    // 3. Synchronized seconds locked to server minute rollover (preserved across Alt+Tab)
    else if (s_hasMinuteChanged && s_minuteChangeTick != 0)
    {
        DWORD elapsed = (now - s_minuteChangeTick) / 1000;
        if (elapsed > 59) elapsed = 59; // Hold at :59 until the new minute update arrives
        char sb[8];
        sprintf_s(sb, "%02d", elapsed);
        outSeconds = sb;
    }
    // 4. PC fallback (single-player / not in SA-MP)
    else if (s_serverClockSourceDesc == "PC (Fallback)")
    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        char sb[8];
        sprintf_s(sb, "%02d", st.wSecond);
        outSeconds = sb;
    }
    // 5. Waiting for first clean server minute rollover (avoid fake seconds jumping early)
    else
    {
        outSeconds = "--";
    }

    // Clean up seconds formatting to guarantee exactly 2 digits
    if (outSeconds.length() == 1)
        outSeconds = "0" + outSeconds;
    else if (outSeconds.length() > 2)
        outSeconds = outSeconds.substr(0, 2);
}

std::string SampUtils::GetServerClockSourceInfo()
{
    return s_serverClockSourceDesc;
}

static bool TryNativeAddClientCommand(uintptr_t hSampBase, uintptr_t inputPtrOffset, uintptr_t addCmdOffset, const char* cmdName, void(__cdecl* pFunc)(const char*))
{
    __try
    {
        void** ppInput = reinterpret_cast<void**>(hSampBase + inputPtrOffset);
        if (!ppInput || !*ppInput)
            return false;

        typedef void(__cdecl* CMDPROC)(const char*);
        typedef void(__thiscall* tAddCmd)(void*, const char*, CMDPROC);

        tAddCmd AddCmd = reinterpret_cast<tAddCmd>(hSampBase + addCmdOffset);
        AddCmd(*ppInput, cmdName, pFunc);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

bool SampUtils::RegisterChatCommand(const char* cmdName, void(__cdecl* pFunc)(const char*))
{
    if (!cmdName || !pFunc)
        return false;

    bool found = false;
    for (auto& cmd : s_queuedCommands)
    {
        if (_stricmp(cmd.name.c_str(), cmdName) == 0)
        {
            cmd.pFunc = pFunc;
            found = true;
            break;
        }
    }
    if (!found)
    {
        QueuedCommand qc;
        qc.name = cmdName;
        qc.pFunc = pFunc;
        s_queuedCommands.push_back(qc);
    }

    const bool sendHooked = InstallSendHook();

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
        addCmdOffset = 0x691B0;
        break;
    default:
        return sendHooked;
    }

    if (TryNativeAddClientCommand(reinterpret_cast<uintptr_t>(hSamp), inputPtrOffset, addCmdOffset, cmdName, pFunc))
        return true;
    return sendHooked;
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
