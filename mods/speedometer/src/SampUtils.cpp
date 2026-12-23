#include "SampUtils.h"
#include "game_sa/CVehicle.h"
#include "game_sa/common.h"
#include <cstdint>
#include <algorithm>
#include <vector>
#include <string>
#include <unordered_map>
#include <cmath>
#include "Config.h"
#include "PerfTimer.h"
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

static void CleanSampString(const char* input, char* output, size_t maxLen);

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
    InstallTextDrawHooks();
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

bool SampUtils::AddChatMessage(const char* message, DWORD color)
{
    if (!message || message[0] == '\0')
        return false;

    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp)
    {
        char cleanMsg[128];
        CleanSampString(message, cleanMsg, sizeof(cleanMsg));
        typedef void(__cdecl* tAddMsgJumpQ)(const char*, unsigned int, unsigned short, bool);
        reinterpret_cast<tAddMsgJumpQ>(0x69F1E0)(cleanMsg, 3000, 0, false);
        return true;
    }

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

static safetyhook::MidHook s_hookAddBigMessage;
static safetyhook::MidHook s_hookAddBigMessageQ;
static safetyhook::MidHook s_hookAddMessageJumpQ;
static safetyhook::MidHook s_hookAddMessage;

static bool s_isVehicleLocked = false;
static CVehicle* s_pTrackedVeh = nullptr;
static CVehicle* s_pLastScanVeh = nullptr;
static float s_vehicleOdometer = -1.0f;
static int s_vehicleFuel = 100;
static bool s_hasServerFuel = false;
static DWORD s_lastScanTick = 0;

static void CleanSampString(const char* input, char* output, size_t maxLen)
{
    if (!input || !output || maxLen == 0) return;
    size_t outIdx = 0;
    bool inColorCode = false;
    bool inGameTextTag = false;

    for (size_t i = 0; input[i] != '\0' && outIdx + 1 < maxLen; ++i)
    {
        unsigned char c = static_cast<unsigned char>(input[i]);

        // Strip SA-MP hex color tags {RRGGBB}
        if (c == '{')
        {
            inColorCode = true;
            continue;
        }
        if (inColorCode)
        {
            if (c == '}')
                inColorCode = false;
            continue;
        }

        // Strip GTA SA GameText formatting tags like ~r~, ~g~, ~b~, ~w~, ~y~, ~p~, ~l~, ~n~, ~h~
        if (c == '~')
        {
            if (inGameTextTag)
            {
                inGameTextTag = false;
                // Add space separator when tag closes so adjacent tokens don't fuse together
                if (outIdx > 0 && output[outIdx - 1] != ' ')
                {
                    output[outIdx++] = ' ';
                }
            }
            else
            {
                inGameTextTag = true;
            }
            continue;
        }
        if (inGameTextTag)
            continue;

        // Normalize Romanian diacritics (Windows-1250 / ISO-8859-2 / CP1250 / UTF-8)
        // î (0xEE), Î (0xCE) -> 'i'
        if (c == 0xEE || c == 0xCE) { c = 'i'; }
        // ă (0xE3), Ă (0xC3), â (0xE2), Â (0xC2) -> 'a'
        else if (c == 0xE3 || c == 0xC3 || c == 0xE2 || c == 0xC2) { c = 'a'; }
        // ș (0xBA, 0xAA, 0xFE, 0xDE) -> 's'
        else if (c == 0xBA || c == 0xAA || c == 0xFE || c == 0xDE || c == 0xB9) { c = 's'; }
        // ț (0xBB, 0xAB) -> 't'
        else if (c == 0xBB || c == 0xAB) { c = 't'; }
        // UTF-8 multibyte prefix handling
        else if (c == 0xC3 || c == 0xC4 || c == 0xC5 || c == 0xC8)
        {
            unsigned char next = static_cast<unsigned char>(input[i + 1]);
            if (next != '\0')
            {
                // UTF-8 î (\xC3\xAE), Î (\xC3\x8E)
                if (c == 0xC3 && (next == 0xAE || next == 0x8E)) { output[outIdx++] = 'i'; i++; continue; }
                // UTF-8 â (\xC3\xA2), Â (\xC3\x82), ă (\xC4\x83), Ă (\xC4\x82)
                if ((c == 0xC3 && (next == 0xA2 || next == 0x82)) || (c == 0xC4 && (next == 0x83 || next == 0x82))) { output[outIdx++] = 'a'; i++; continue; }
                // UTF-8 ș (\xC8\x99), Ș (\xC8\x98)
                if (c == 0xC8 && (next == 0x99 || next == 0x98)) { output[outIdx++] = 's'; i++; continue; }
                // UTF-8 ț (\xC8\x9B), Ț (\xC8\x9A)
                if (c == 0xC8 && (next == 0x9B || next == 0x9A)) { output[outIdx++] = 't'; i++; continue; }
            }
        }

        output[outIdx++] = static_cast<char>(tolower(c));
    }
    output[outIdx] = '\0';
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

static bool ParseTrailingNumber(const char* s, const char* suffix, float& outVal)
{
    if (!s || !suffix) return false;
    while (*s == ' ') s++;
    const char* p = s;
    bool hasDigit = false;
    bool hasDot = false;
    while (*p)
    {
        if (*p >= '0' && *p <= '9') { hasDigit = true; p++; }
        else if (*p == '.' && !hasDot) { hasDot = true; p++; }
        else break;
    }
    if (!hasDigit) return false;
    while (*p == ' ') p++;
    if (strcmp(p, suffix) != 0) return false;
    outVal = static_cast<float>(atof(s));
    return true;
}

static bool IsPureSpeedoNumber(const char* s)
{
    if (!s) return false;
    while (*s == ' ') s++;
    int digits = 0;
    bool hasDot = false;
    while (*s && *s != ' ')
    {
        if (*s >= '0' && *s <= '9') digits++;
        else if (*s == '.' && !hasDot) hasDot = true;
        else return false;
        s++;
    }
    while (*s == ' ') s++;
    return (*s == '\0' && digits >= 1 && digits <= 5);
}

static bool IsSpriteTextureName(const char* s)
{
    if (!s || s[0] == '\0') return false;
    while (*s == ' ') s++;
    const char* colon = strchr(s, ':');
    if (!colon || colon == s || *(colon + 1) == '\0') return false;
    // Sprite TXD:texture names have no spaces and are relatively short (e.g. "ld_beat:chit", "ld_spac:white")
    size_t len = 0;
    for (const char* p = s; *p; ++p, ++len)
    {
        if (*p == ' ' || *p == '\t' || *p == '\n') return false;
    }
    return (len >= 3 && len <= 48);
}

static void ProcessSpeedoTelemetry(const char* cleaned)
{
    if (!cleaned || cleaned[0] == '\0') return;

    // 1. Check for odometer (labeled or compact e.g. "504km")
    bool parsedOdo = false;
    const char* odoMarkers[] = { "odometer:", "odometru:", "kilometraj:", "odo:", "dist:" };
    for (const char* marker : odoMarkers)
    {
        const char* p = strstr(cleaned, marker);
        if (p)
        {
            p += strlen(marker);
            while (*p == ' ') p++;
            char* end = nullptr;
            const float val = strtof(p, &end);
            if (end != p && val >= 0.0f)
            {
                s_vehicleOdometer = val;
                parsedOdo = true;
                break;
            }
        }
    }
    if (!parsedOdo)
    {
        float kmVal = 0.0f;
        if (ParseTrailingNumber(cleaned, "km", kmVal) && kmVal >= 0.0f)
        {
            s_vehicleOdometer = kmVal;
        }
        else if (ParseTrailingNumber(cleaned, "k", kmVal) && kmVal >= 0.0f)
        {
            s_vehicleOdometer = kmVal * 1000.0f;
        }
    }

    // 2. Check for fuel (labeled or compact e.g. "100l")
    bool parsedFuel = false;
    const char* fuelMarkers[] = { "fuel:", "combustibil:", "benzina:", "gas:" };
    for (const char* marker : fuelMarkers)
    {
        const char* p = strstr(cleaned, marker);
        if (p)
        {
            p += strlen(marker);
            while (*p == ' ') p++;
            int val = atoi(p);
            if (val >= 0 && val <= 100)
            {
                s_vehicleFuel = val;
                s_hasServerFuel = true;
                parsedFuel = true;
                break;
            }
        }
    }
    if (!parsedFuel)
    {
        float literVal = 0.0f;
        if (ParseTrailingNumber(cleaned, "l", literVal) && literVal >= 0.0f && literVal <= 200.0f)
        {
            int pct = static_cast<int>(literVal + 0.5f);
            if (pct > 100) pct = 100;
            s_vehicleFuel = pct;
            s_hasServerFuel = true;
        }
    }

    // 3. Check for lock status
    if (strstr(cleaned, "unlocked") || strstr(cleaned, "descui") || strstr(cleaned, "deschis"))
    {
        s_isVehicleLocked = false;
    }
    else if (strstr(cleaned, "locked") || strstr(cleaned, "incui") || strstr(cleaned, "inchis"))
    {
        s_isVehicleLocked = true;
    }
}

static bool s_hasSpeedoAnchor = false;
static float s_speedoAnchorMinX = 0.0f;
static float s_speedoAnchorMaxX = 0.0f;
static float s_speedoAnchorMinY = 0.0f;
static float s_speedoAnchorMaxY = 0.0f;

void SampUtils::RestoreAllTextDrawCoords()
{
    s_hasSpeedoAnchor = false;
}

static void RecordSpeedoAnchor(float tdX, float tdY)
{
    if (tdX >= 360.0f && tdX < 640.0f && tdY >= 200.0f && tdY < 480.0f)
    {
        if (!s_hasSpeedoAnchor)
        {
            s_hasSpeedoAnchor = true;
            s_speedoAnchorMinX = s_speedoAnchorMaxX = tdX;
            s_speedoAnchorMinY = s_speedoAnchorMaxY = tdY;
        }
        else
        {
            if (tdX < s_speedoAnchorMinX) s_speedoAnchorMinX = tdX;
            if (tdX > s_speedoAnchorMaxX) s_speedoAnchorMaxX = tdX;
            if (tdY < s_speedoAnchorMinY) s_speedoAnchorMinY = tdY;
            if (tdY > s_speedoAnchorMaxY) s_speedoAnchorMaxY = tdY;
        }
    }
}

static bool IsNearSpeedoAnchor(float tdX, float tdY)
{
    if (!s_hasSpeedoAnchor) return false;
    if (tdX <= 0.0f || tdX >= 640.0f || tdY <= 0.0f || tdY >= 480.0f) return false;
    return (tdX >= s_speedoAnchorMinX - 95.0f && tdX <= s_speedoAnchorMaxX + 110.0f &&
            tdY >= s_speedoAnchorMinY - 120.0f && tdY <= s_speedoAnchorMaxY + 85.0f);
}

// Match a gauge label alone or followed by a separator/value. A sentence
// containing "fuel" (including "Re-Fueling Vehicle") is not a gauge.
static bool GaugeLabel(const char* text, const char* label)
{
    while (*text == ' ') ++text;
    const size_t n = strlen(label);
    if (strncmp(text, label, n) != 0) return false;
    text += n;
    while (*text == ' ') ++text;
    return !*text || *text == ':' || *text == '=' || (*text >= '0' && *text <= '9');
}

static bool IsSpeedoTextDraw(const char* cleaned, float tdX, float tdY, uintptr_t pTd = 0)
{
    CVehicle* pVeh = FindPlayerVehicle(-1, false);

    // 0. Exclude server job/warning/instruction TextDraws (e.g. Farmer "(!) Your moving speed needs to be higher than 25KM/H.")
    if (cleaned && cleaned[0] != '\0')
    {
        if (strstr(cleaned, "(!)") ||
            strstr(cleaned, "needs to be") ||
            strstr(cleaned, "trebuie sa"))
        {
            return false;
        }
    }
    if (tdX > 0.0f && tdX < 250.0f && tdY > 0.0f && tdY < 320.0f && !IsNearSpeedoAnchor(tdX, tdY))
    {
        return false;
    }

    // 1. Text keyword checks (case-insensitive because cleaned is already lowercased)
    if (cleaned && cleaned[0] != '\0')
    {
        const char* unit = cleaned + strspn(cleaned, " 0123456789.,");
        if (GaugeLabel(cleaned, "speed") || GaugeLabel(cleaned, "viteza") ||
            GaugeLabel(cleaned, "fuel") || GaugeLabel(cleaned, "combustibil") ||
            GaugeLabel(cleaned, "benzina") || GaugeLabel(cleaned, "gas") ||
            GaugeLabel(cleaned, "odometer") || GaugeLabel(cleaned, "odometru") ||
            GaugeLabel(cleaned, "kilometraj") || GaugeLabel(cleaned, "odo") ||
            GaugeLabel(cleaned, "dist") || GaugeLabel(cleaned, "km/h") ||
            GaugeLabel(cleaned, "kmh") || GaugeLabel(cleaned, "mph") ||
            GaugeLabel(unit, "km/h") || GaugeLabel(unit, "kmh") || GaugeLabel(unit, "mph"))
        {
            if (pVeh) RecordSpeedoAnchor(tdX, tdY);
            return true;
        }

        // Compact numeric markers while in a vehicle (e.g. B-Zone "504KM", "25K", "100L")
        if (pVeh && tdY >= 200.0f)
        {
            float tmpVal = 0.0f;
            if (ParseTrailingNumber(cleaned, "km", tmpVal) ||
                ParseTrailingNumber(cleaned, "l", tmpVal) ||
                ((tdX >= 400.0f || IsNearSpeedoAnchor(tdX, tdY)) && ParseTrailingNumber(cleaned, "k", tmpVal)))
            {
                RecordSpeedoAnchor(tdX, tdY);
                return true;
            }
        }

        // Vehicle lock markers
        if (strstr(cleaned, "unlocked") || strstr(cleaned, "descui") || strstr(cleaned, "deschis") ||
            strstr(cleaned, "locked") || strstr(cleaned, "incui") || strstr(cleaned, "inchis"))
        {
            if (strstr(cleaned, "car") || strstr(cleaned, "veh") || strstr(cleaned, "speed") ||
                strstr(cleaned, "fuel") || strstr(cleaned, "odo") ||
                strcmp(cleaned, "unlocked") == 0 || strcmp(cleaned, "locked") == 0 ||
                (tdX >= 400.0f && tdY >= 200.0f) || IsNearSpeedoAnchor(tdX, tdY))
            {
                return true;
            }
        }

        // Vehicle info markers in lower-right speedo quadrant or near speedo anchor
        if ((tdX >= 400.0f && tdY >= 200.0f) || IsNearSpeedoAnchor(tdX, tdY))
        {
            if (strstr(cleaned, "dl:") || strstr(cleaned, "veh:") || strstr(cleaned, "car:") ||
                strstr(cleaned, "health:") || strstr(cleaned, "model:") || strstr(cleaned, "masina:") ||
                strstr(cleaned, "hp:"))
            {
                return true;
            }
        }
    }

    // 2. Anchor-cluster & bottom-right box/sprite checks while player is inside a vehicle
    // Keep unanchored bounds tight to the bottom-right speedo corner (X >= 475, Y >= 340),
    // while anchored clusters (e.g. B-Zone stacked speedo at Y ~ 245..360) may extend higher
    // up on the right side (X >= 420, Y >= 210) while still exempting wide modal cards (/pass, /showid)
    // and server domain watermarks.
    const bool inLowerRight = (tdX >= 475.0f && tdY >= 340.0f);
    const bool nearAnchor = IsNearSpeedoAnchor(tdX, tdY) && (tdX >= 420.0f && tdY >= 210.0f);

    if (pVeh && (inLowerRight || nearAnchor))
    {
        // Never hide server branding/watermarks (e.g. "RPG.B-ZONE.RO", "BLUE.BUGGED.RO")
        if (cleaned && cleaned[0] != '\0')
        {
            if (strstr(cleaned, ".ro") || strstr(cleaned, ".com") ||
                strstr(cleaned, ".net") || strstr(cleaned, ".org") ||
                strstr(cleaned, "b-zone") || strstr(cleaned, "bugged"))
            {
                return false;
            }
        }

        bool isWideModalCard = false;
        bool hasBoxFlag = false;
        bool isSpriteStyle = IsSpriteTextureName(cleaned);
        if (pTd)
        {
            __try
            {
                uint8_t bCenter   = *reinterpret_cast<uint8_t*>(pTd + 0x970);
                uint8_t bBox      = *reinterpret_cast<uint8_t*>(pTd + 0x971);
                float boxSizeX    = *reinterpret_cast<float*>(pTd + 0x972);
                float boxSizeY    = *reinterpret_cast<float*>(pTd + 0x976);
                uint8_t byteStyle = *reinterpret_cast<uint8_t*>(pTd + 0x987);
                if (byteStyle == 4 || byteStyle == 5)
                    isSpriteStyle = true;
                hasBoxFlag = (bBox == 1);
                if (isSpriteStyle)
                {
                    // Font 4 (TXD sprite) and Font 5 (preview model) store width/height directly in boxSizeX/Y
                    if (!isnan(boxSizeX) && fabsf(boxSizeX) > 180.0f)
                        isWideModalCard = true;
                }
                else if (hasBoxFlag)
                {
                    if (bCenter == 1)
                    {
                        // Centered SA-MP TextDraw stores width in fBoxSizeY (+0x976)
                        if (!isnan(boxSizeY) && boxSizeY > 170.0f)
                            isWideModalCard = true;
                    }
                    else if (!isnan(boxSizeX))
                    {
                        // Left/right-aligned TextDraw stores right edge X2 in fBoxSizeX (+0x972)
                        float boxW = fabsf(boxSizeX - tdX);
                        if (boxW > 180.0f)
                            isWideModalCard = true;
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
        }

        if (isWideModalCard)
            return false;

        // Check if text is empty, whitespace, or placeholder like "usebox", "box", "_"
        bool isPlaceholder = (!cleaned || cleaned[0] == '\0');
        if (!isPlaceholder)
        {
            const char* s = cleaned;
            while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
            if (*s == '\0' || strcmp(s, "usebox") == 0 || strcmp(s, "box") == 0 || strcmp(s, "_") == 0)
            {
                isPlaceholder = true;
            }
        }

        if (isPlaceholder)
            return true;

        // Compact box (progress bar / background strip) in lower-right or inside confirmed speedo cluster
        if (hasBoxFlag && (inLowerRight || (nearAnchor && strlen(cleaned) <= 12)))
            return true;

        // Tight cluster elements around a confirmed speedo anchor (e.g. B-Zone "45", "40%", "D", progress bar & circle sprites)
        if (nearAnchor)
        {
            if (isSpriteStyle)
                return true;

            if (cleaned && cleaned[0] != '\0')
            {
                if (IsPureSpeedoNumber(cleaned))
                    return true;

                float pctVal = 0.0f;
                if (ParseTrailingNumber(cleaned, "%", pctVal))
                    return true;

                // Single-letter gear/status indicator (e.g. "D", "P", "R", "N", "L", "U")
                const char* s = cleaned;
                while (*s == ' ') s++;
                if (s[0] != '\0' && (s[1] == '\0' || s[1] == ' '))
                {
                    char ch = s[0];
                    if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))
                        return true;
                }
            }
        }
    }

    return false;
}

static safetyhook::InlineHook s_hookCTextDrawDraw;

static void __fastcall Hooked_CTextDraw_Draw(void* pThis, void* /*edx*/)
{
    if (!pThis || !s_hookCTextDrawDraw)
        return;

    CVehicle* pVeh = FindPlayerVehicle(-1, false);
    if (!pVeh)
    {
        SampUtils::RestoreAllTextDrawCoords();
        s_hookCTextDrawDraw.thiscall<void>(pThis);
        return;
    }

    uintptr_t pTd = reinterpret_cast<uintptr_t>(pThis);
    const char* szText = reinterpret_cast<const char*>(pTd);
    const char* szString = reinterpret_cast<const char*>(pTd + 801);
    const char* rawText = (szText && szText[0] != '\0') ? szText : szString;

    char cleaned[512] = { 0 };
    if (rawText && rawText[0] != '\0')
    {
        CleanSampString(rawText, cleaned, sizeof(cleaned));
    }

    float tdX = 0.0f, tdY = 0.0f;
    GetTextDrawCoords(pTd, tdX, tdY);

    // Re-evaluate live every draw instead of blindly trusting cached pTd pointers:
    // SA-MP destroys & reallocates PlayerTextDraws at identical pool/heap addresses
    // (e.g. when /pass or /showid opens/switches pages while in a vehicle).
    const bool isSpeedo = IsSpeedoTextDraw(cleaned, tdX, tdY, pTd);

    if (isSpeedo)
    {
        // Extract live telemetry every render frame
        if (cleaned[0] != '\0')
        {
            ProcessSpeedoTelemetry(cleaned);
        }

        const bool shouldHide = Config::IsEnabled() && Config::HideServerSpeedo();
        if (shouldHide)
        {
            // 100% suppress drawing so it never flashes or displays on screen
            return;
        }
    }

    s_hookCTextDrawDraw.thiscall<void>(pThis);
}

void SampUtils::InstallTextDrawHooks()
{
    static bool s_hookInstalled = false;
    if (s_hookInstalled) return;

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

    // Locate the 0xE8 (CALL rel32) inside CTextDrawPool::Draw -> CTextDraw::Draw.
    // Skip an initial 5-byte 0xE9 JMP if SAMP Addon / another plugin hooked CTextDrawPool::Draw.
    uintptr_t startOff = (*reinterpret_cast<uint8_t*>(poolDrawAddr) == 0xE9) ? 5 : 0;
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
        return;

    int32_t origRel = *reinterpret_cast<int32_t*>(callSite + 1);
    uintptr_t ctextDrawDrawAddr = callSite + 5 + origRel;
    if (IsBadReadPtr(reinterpret_cast<void*>(ctextDrawDrawAddr), 16))
        return;

    s_hookCTextDrawDraw = safetyhook::create_inline(reinterpret_cast<void*>(ctextDrawDrawAddr), Hooked_CTextDraw_Draw);
    if (s_hookCTextDrawDraw)
    {
        s_hookInstalled = true;
        char msg[256];
        sprintf_s(msg, "[Speedometer] Installed CTextDraw::Draw inline hook at 0x%p (callSite: 0x%p)!", (void*)ctextDrawDrawAddr, (void*)callSite);
        PerfScope::LogMessage(msg);
    }
}

static void ProcessMessageForLock(const char* rawText)
{
    if (!rawText || rawText[0] == '\0') return;

    char cleaned[160];
    CleanSampString(rawText, cleaned, sizeof(cleaned));

    // Check unlocked keywords first (must come before lock to prevent "unlock" matching "lock")
    if (strstr(cleaned, "descui") || strstr(cleaned, "debloc") ||
        strstr(cleaned, "deschis") || strstr(cleaned, "unlock") ||
        strstr(cleaned, "un-lock") || strstr(cleaned, "opened") ||
        strstr(cleaned, "descuie") || strstr(cleaned, "deschide"))
    {
        s_isVehicleLocked = false;
    }
    // Check locked keywords
    else if (strstr(cleaned, "incui") || strstr(cleaned, "bloc") ||
             strstr(cleaned, "inchis") || strstr(cleaned, "lock") ||
             strstr(cleaned, "closed") || strstr(cleaned, "incuie") ||
             strstr(cleaned, "inchide"))
    {
        s_isVehicleLocked = true;
    }
}

static void SafeProcessMessage(const char* text)
{
    if (!text) return;
    __try
    {
        ProcessMessageForLock(text);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

void SampUtils::Initialize()
{
    static bool s_initialized = false;
    if (s_initialized) return;
    s_initialized = true;

    InstallTextDrawHooks();
    InstallSendHook();

    // Hook CMessages::AddBigMessage (0x69F2B0)
    // CMessages::AddBigMessage is called by SA-MP for GameTextForPlayer calls
    try
    {
        s_hookAddBigMessage = safetyhook::create_mid(reinterpret_cast<void*>(0x69F2B0), [](safetyhook::Context& ctx) {
            const char* text = *reinterpret_cast<const char**>(ctx.esp + 4);
            SafeProcessMessage(text);
        });

        // Hook CMessages::AddBigMessageQ (0x69F370)
        s_hookAddBigMessageQ = safetyhook::create_mid(reinterpret_cast<void*>(0x69F370), [](safetyhook::Context& ctx) {
            const char* text = *reinterpret_cast<const char**>(ctx.esp + 4);
            SafeProcessMessage(text);
        });

        // Hook CMessages::AddMessageJumpQ (0x69F1E0)
        s_hookAddMessageJumpQ = safetyhook::create_mid(reinterpret_cast<void*>(0x69F1E0), [](safetyhook::Context& ctx) {
            const char* text = *reinterpret_cast<const char**>(ctx.esp + 4);
            SafeProcessMessage(text);
        });

        // Hook CMessages::AddMessage (0x69F0B0)
        s_hookAddMessage = safetyhook::create_mid(reinterpret_cast<void*>(0x69F0B0), [](safetyhook::Context& ctx) {
            const char* text = *reinterpret_cast<const char**>(ctx.esp + 4);
            SafeProcessMessage(text);
        });
    }
    catch (...)
    {
    }
}

bool SampUtils::IsVehicleLocked(CVehicle* pVeh)
{
    if (!pVeh)
        return false;

    // Track vehicle changes
    if (pVeh != s_pTrackedVeh)
    {
        s_pTrackedVeh = pVeh;
        s_isVehicleLocked = (pVeh->m_eDoorLock >= 2);
    }

    // 1. Direct GTA SA door lock mode
    // (DOORLOCK_NOT_USED = 0, DOORLOCK_UNLOCKED = 1, DOORLOCK_LOCKED = 2,
    // DOORLOCK_LOCKOUT_PLAYER_ONLY = 3, DOORLOCK_LOCKED_PLAYER_INSIDE = 4, etc.)
    if (pVeh->m_eDoorLock >= 2)
    {
        s_isVehicleLocked = true;
        return true;
    }

    // Throttle expensive SA-MP pool and chat scan to run at most once every 250ms
    static DWORD s_lastLockedScanTick = 0;
    DWORD now = GetTickCount();
    if (now - s_lastLockedScanTick < 250)
    {
        return s_isVehicleLocked;
    }
    s_lastLockedScanTick = now;

    PerfPoint pp = PerfStart();

    // 2. Poll GTA SA CMessages::BIGMessages (backup for GameText if hook didn't catch it)
    __try
    {
        static unsigned int s_lastBigMsgTime = 0;
        for (int style = 0; style < 7; ++style)
        {
            uintptr_t msgAddr = 0xC1A970 + style * 0xC0;
            const char* pText = *reinterpret_cast<const char**>(msgAddr);
            unsigned int startTime = *reinterpret_cast<unsigned int*>(msgAddr + 0x0C);

            if (pText && startTime > s_lastBigMsgTime)
            {
                s_lastBigMsgTime = startTime;
                SafeProcessMessage(pText);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }

    // 3. Multi-version SA-MP CVehiclePool & Chat message detection
    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (hSamp)
    {
        const SampVersion ver = GetSampVersion();
        uintptr_t netGamePtrOffset = 0;
        uintptr_t poolsOffset = 0;
        uintptr_t vehPoolOffset = 0;
        uintptr_t chatPtrOffset = 0;

        switch (ver)
        {
        case SampVersion::R1:
            netGamePtrOffset = 0x21A0F8;
            poolsOffset = 0x3CD;
            vehPoolOffset = 0x18; // Corrected from 0x1C to 0x18
            chatPtrOffset = 0x21A0E4;
            break;
        case SampVersion::R2:
            netGamePtrOffset = 0x21A100;
            poolsOffset = 0x3CD;
            vehPoolOffset = 0x18; // Corrected from 0x1C to 0x18
            chatPtrOffset = 0x21A0EC;
            break;
        case SampVersion::R3:
            netGamePtrOffset = 0x26E8DC;
            poolsOffset = 0x3DE;
            vehPoolOffset = 0x0C;
            chatPtrOffset = 0x26E8C4;
            break;
        case SampVersion::R4:
            netGamePtrOffset = 0x26EA1C;
            poolsOffset = 0x3DE;
            vehPoolOffset = 0x0C;
            chatPtrOffset = 0x26EA04;
            break;
        case SampVersion::R5:
            netGamePtrOffset = 0x26EB94;
            poolsOffset = 0x3DE;
            vehPoolOffset = 0x00;
            chatPtrOffset = 0x26EB80;
            break;
        case SampVersion::DL:
            netGamePtrOffset = 0x2ACA24;
            poolsOffset = 0x3DE;
            vehPoolOffset = 0x0C;
            chatPtrOffset = 0x2ACA10;
            break;
        default:
            break;
        }

        // Check SA-MP CVehiclePool
        __try
        {
            if (netGamePtrOffset != 0)
            {
                uintptr_t* ppNetGame = reinterpret_cast<uintptr_t*>((uintptr_t)hSamp + netGamePtrOffset);
                if (ppNetGame && *ppNetGame)
                {
                    uintptr_t pPools = *reinterpret_cast<uintptr_t*>(*ppNetGame + poolsOffset);
                    if (pPools)
                    {
                        uintptr_t pVehPool = *reinterpret_cast<uintptr_t*>(pPools + vehPoolOffset);
                        if (pVehPool)
                        {
                            CVehicle** pGtaList = reinterpret_cast<CVehicle**>(pVehPool + 0x4FB4);
                            uintptr_t* pSampList = reinterpret_cast<uintptr_t*>(pVehPool + 0x1134);
                            int count = *reinterpret_cast<int*>(pVehPool);
                            if (count <= 0 || count > 2000) count = 2000;

                            for (int i = 1; i < count; ++i)
                            {
                                if (pGtaList[i] == pVeh)
                                {
                                    uintptr_t pSampVeh = pSampList[i];
                                    if (pSampVeh)
                                    {
                                        int isLocked = *reinterpret_cast<int*>(pSampVeh + 0x60);
                                        if (isLocked != 0)
                                        {
                                            s_isVehicleLocked = true;
                                            PerfEnd("SampUtils::IsVehicleLocked", pp);
                                            return true;
                                        }
                                    }
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }

        // 4. Scan SA-MP Chat messages
        static unsigned int s_lastProcessedChatTime = 0;
        static bool s_chatInitialized = false;

        __try
        {
            if (chatPtrOffset != 0)
            {
                uintptr_t* ppChat = reinterpret_cast<uintptr_t*>((uintptr_t)hSamp + chatPtrOffset);
                if (ppChat && *ppChat)
                {
                    uintptr_t pChat = *ppChat;

                    if (!s_chatInitialized)
                    {
                        uintptr_t latestAddr = pChat + 0x132 + 99 * 252;
                        s_lastProcessedChatTime = *reinterpret_cast<unsigned int*>(latestAddr);
                        s_chatInitialized = true;
                    }

                    for (int e = 99; e >= 85; --e)
                    {
                        uintptr_t entryAddr = pChat + 0x132 + e * 252;
                        unsigned int msgTime = *reinterpret_cast<unsigned int*>(entryAddr);
                        if (msgTime <= s_lastProcessedChatTime || msgTime == 0)
                            continue;

                        const char* rawText = reinterpret_cast<const char*>(entryAddr + 32);
                        if (rawText && rawText[0] != '\0')
                        {
                            char cleaned[160];
                            CleanSampString(rawText, cleaned, sizeof(cleaned));

                            // Filter out normal player dialogue: only process server messages
                            bool isServerMsg = (cleaned[0] == '*' || !strchr(cleaned, ':'));

                            if (isServerMsg)
                            {
                                if (strstr(cleaned, "descui") || strstr(cleaned, "debloc") ||
                                    strstr(cleaned, "deschis") || strstr(cleaned, "unlock"))
                                {
                                    s_isVehicleLocked = false;
                                    if (msgTime > s_lastProcessedChatTime)
                                        s_lastProcessedChatTime = msgTime;
                                }
                                else if (strstr(cleaned, "incui") || strstr(cleaned, "bloc") ||
                                         strstr(cleaned, "inchis") || strstr(cleaned, "lock"))
                                {
                                    s_isVehicleLocked = true;
                                    if (msgTime > s_lastProcessedChatTime)
                                        s_lastProcessedChatTime = msgTime;
                                }
                            }
                        }
                    }
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }

    PerfEnd("SampUtils::IsVehicleLocked", pp);
    return s_isVehicleLocked;
}

static bool ScanTextDrawPool(bool* pOutLocked, int* pOutFuel = nullptr)
{
    PerfPoint pp = PerfStart();
    HMODULE hSamp = GetModuleHandleA("samp.dll");
    if (!hSamp) return false;

    const SampVersion ver = SampUtils::GetSampVersion();
    uintptr_t netGamePtrOffset = 0;
    uintptr_t poolsOffset = 0;
    uintptr_t preferredTdOffset = 0x10;

    switch (ver)
    {
    case SampVersion::R1:
        netGamePtrOffset = 0x21A0F8;
        poolsOffset = 0x3CD;
        preferredTdOffset = 0x10;
        break;
    case SampVersion::R2:
        netGamePtrOffset = 0x21A100;
        poolsOffset = 0x3CD;
        preferredTdOffset = 0x10;
        break;
    case SampVersion::R3:
        netGamePtrOffset = 0x26E8DC;
        poolsOffset = 0x3DE;
        preferredTdOffset = 0x20;
        break;
    case SampVersion::R4:
        netGamePtrOffset = 0x26EA1C;
        poolsOffset = 0x3DE;
        preferredTdOffset = 0x20;
        break;
    case SampVersion::R5:
        netGamePtrOffset = 0x26EB94;
        poolsOffset = 0x3DE;
        preferredTdOffset = 0x1C;
        break;
    case SampVersion::DL:
        netGamePtrOffset = 0x2ACA24;
        poolsOffset = 0x3DE;
        preferredTdOffset = 0x20;
        break;
    default:
        return false;
    }

    __try
    {
        uintptr_t* ppNetGame = reinterpret_cast<uintptr_t*>((uintptr_t)hSamp + netGamePtrOffset);
        if (!ppNetGame || !*ppNetGame) return false;

        uintptr_t pPools = *reinterpret_cast<uintptr_t*>(*ppNetGame + poolsOffset);
        if (!pPools) return false;

        uintptr_t pTDPool = 0;
        uintptr_t testOffsets[] = { preferredTdOffset, 0x10, 0x20, 0x1C, 0x14, 0x0C };

        for (uintptr_t off : testOffsets)
        {
            uintptr_t* ppTD = reinterpret_cast<uintptr_t*>(pPools + off);
            if (ppTD && *ppTD > 0x10000)
            {
                int* pFlags = reinterpret_cast<int*>(*ppTD);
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

        if (!pTDPool) return false;

        int* pIsListed = reinterpret_cast<int*>(pTDPool);
        uintptr_t* ppTextdraw = reinterpret_cast<uintptr_t*>(pTDPool + 0x2400);

        bool foundAny = false;

        for (int i = 0; i < 2304; ++i)
        {
            if (pIsListed[i] != 1) continue;

            uintptr_t pTd = ppTextdraw[i];
            if (!pTd || pTd < 0x10000)
                continue;

            const char* szText = reinterpret_cast<const char*>(pTd);
            const char* szString = reinterpret_cast<const char*>(pTd + 801);
            const char* rawText = (szText && szText[0] != '\0') ? szText : szString;

            char cleaned[512] = { 0 };
            if (rawText && rawText[0] != '\0')
            {
                CleanSampString(rawText, cleaned, sizeof(cleaned));
            }

            float tdX = 0.0f, tdY = 0.0f;
            GetTextDrawCoords(pTd, tdX, tdY);

            if (IsSpeedoTextDraw(cleaned, tdX, tdY, pTd))
            {
                if (cleaned[0] != '\0')
                {
                    ProcessSpeedoTelemetry(cleaned);
                    foundAny = true;
                }
            }
        }

        if (pOutFuel && s_hasServerFuel) *pOutFuel = s_vehicleFuel;
        if (pOutLocked) *pOutLocked = s_isVehicleLocked;

        PerfEnd("SampUtils::ScanTextDrawPool", pp);
        return foundAny;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        PerfEnd("SampUtils::ScanTextDrawPool", pp);
        return false;
    }
}

static void UpdateTelemetryScan(CVehicle* pVeh)
{
    if (!pVeh)
    {
        SampUtils::RestoreAllTextDrawCoords();
        s_pLastScanVeh = nullptr;
        return;
    }

    DWORD now = GetTickCount();

    // Reset when switching vehicle
    if (pVeh != s_pLastScanVeh)
    {
        s_pLastScanVeh = pVeh;
        s_vehicleOdometer = -1.0f;
        s_vehicleFuel = 100;
        s_hasServerFuel = false;
        s_lastScanTick = 0;
        SampUtils::RestoreAllTextDrawCoords();
    }

    // Scan TextDrawPool every 150ms
    if (now - s_lastScanTick >= 150)
    {
        s_lastScanTick = now;
        PerfScope perf("SampUtils::UpdateTelemetryScan", 1.5);
        // Recheck availability each scan, including when a server reuses the same HUD.
        s_vehicleOdometer = -1.0f;
        bool lockStatus = s_isVehicleLocked;
        int serverFuel = -1;

        if (ScanTextDrawPool(&lockStatus, &serverFuel))
        {
            if (serverFuel >= 0 && serverFuel <= 100)
            {
                s_vehicleFuel = serverFuel;
                s_hasServerFuel = true;
            }
            s_isVehicleLocked = lockStatus;
        }
    }
}

float SampUtils::GetVehicleOdometer(CVehicle* pVeh)
{
    if (!pVeh) return -1.0f;
    UpdateTelemetryScan(pVeh);
    return s_vehicleOdometer;
}

int SampUtils::GetVehicleFuel(CVehicle* pVeh, bool* pHasServerFuel)
{
    if (!pVeh)
    {
        if (pHasServerFuel) *pHasServerFuel = false;
        return 100;
    }

    UpdateTelemetryScan(pVeh);

    if (pHasServerFuel)
        *pHasServerFuel = s_hasServerFuel;

    return s_vehicleFuel;
}
