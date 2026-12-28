#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "Config.h"
#include "DrawUtils.h"
#include "../../../shared/ChatSurface.h"
#include "MenuIcons.h"
#include "ModuriNav.h"
#include "SampUtils.h"
#include "SettingsMenu.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "../../../shared/ModuriD3D9ResetHook.h"

namespace
{
    HMODULE g_hSelf        = nullptr;
    HANDLE  g_hInitThread  = nullptr;
    volatile bool g_bShuttingDown = false;

    uint8_t*    g_sampBase        = nullptr;
    SampVersion g_sampVer         = SampVersion::Unknown;
    void*       g_pScoreboardThis = nullptr;

    typedef void (__thiscall* FnNetGameUpdatePlayers)(void* pNetGame);
    typedef void (__thiscall* FnBsCtor)(void* bs);
    typedef void (__thiscall* FnBsWriteBits)(void* bs, const void* input, unsigned int bits, bool rightAligned);
    typedef void (__thiscall* FnBsDtor)(void* bs);
    typedef bool (__thiscall* FnRakRpc)(void* rakClient, int* uniqueId, void* bs, int priority, int reliability, char orderingChannel, bool shiftTimestamp);

    FnNetGameUpdatePlayers g_fnUpdatePlayers = nullptr;
    FnBsCtor               g_fnBsCtor        = nullptr;
    FnBsWriteBits          g_fnBsWriteBits   = nullptr;
    FnBsDtor               g_fnBsDtor        = nullptr;
    uintptr_t              g_offRakClient    = 0x3C9;
    bool                   g_hasClickRpc     = false;
    ULONGLONG              g_lastNetUpdateMs = 0;

    int   g_selectedId  = -999;
    int   g_lastClickId = -999;
    DWORD g_lastClickMs = 0;
    bool  g_prevLmb     = false;
    bool  g_draggingScrollbar = false;
    float g_scrollDragOffsetY = 0.0f;

    inline D3DCOLOR ApplyAlpha(D3DCOLOR col, float alphaScale)
    {
        uint8_t a = static_cast<uint8_t>((col >> 24) & 0xFF);
        int scaled = static_cast<int>(static_cast<float>(a) * (std::clamp)(alphaScale, 0.0f, 1.0f) + 0.5f);
        return (static_cast<D3DCOLOR>((std::clamp)(scaled, 0, 255)) << 24) | (col & 0x00FFFFFFu);
    }

    // -------------------------------------------------------------------------
    // D3D9 Resources (Fonts matching spec sizes at 1080p)
    // -------------------------------------------------------------------------
    ID3DXFont* s_pHeadFont = nullptr; // 15px semibold
    ID3DXFont* s_pBodyFont = nullptr; // 13px regular
    ID3DXFont* s_pSemiFont = nullptr; // 13px semibold
    ID3DXFont* s_pColFont  = nullptr; // 10.5px semibold
    float      s_fontScale = 0.0f;

    void ReleaseFonts()
    {
        if (s_pHeadFont) { s_pHeadFont->Release(); s_pHeadFont = nullptr; }
        if (s_pBodyFont) { s_pBodyFont->Release(); s_pBodyFont = nullptr; }
        if (s_pSemiFont) { s_pSemiFont->Release(); s_pSemiFont = nullptr; }
        if (s_pColFont)  { s_pColFont->Release();  s_pColFont  = nullptr; }
        s_fontScale = 0.0f;
    }

    void EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
    {
        if (!pDevice) return;
        if (s_pHeadFont && s_pBodyFont && s_pSemiFont && s_pColFont &&
            fabsf(s_fontScale - uiScale) < 0.02f)
            return;

        ReleaseFonts();
        ModuriFont::EnsureInterLoaded();

        auto createFont = [&](int height, UINT weight, ID3DXFont** out)
        {
            HRESULT hr = D3DXCreateFontA(
                pDevice, (std::max)(8, height), 0, weight, 1, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                ChatSurface::Face, out);
            if (FAILED(hr) || !*out)
            {
                D3DXCreateFontA(
                    pDevice, (std::max)(8, height), 0, weight, 1, FALSE, DEFAULT_CHARSET,
                    OUT_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                    "Segoe UI", out);
            }
        };

        createFont(static_cast<int>(22.0f * uiScale + 0.5f), FW_BOLD, &s_pHeadFont);
        createFont(static_cast<int>(18.0f * uiScale + 0.5f), FW_BOLD,     &s_pBodyFont);
        createFont(static_cast<int>(19.0f * uiScale + 0.5f), FW_BOLD, &s_pSemiFont);
        createFont(static_cast<int>(16.0f * uiScale + 0.5f), FW_BOLD, &s_pColFont);
        s_fontScale = uiScale;
    }

    float MeasureTextWidth(ID3DXFont* font, const char* text)
    {
        if (!font || !text || !*text) return 0.0f;
        RECT rc = {0, 0, 0, 0};
        font->DrawTextA(nullptr, text, -1, &rc, DT_CALCRECT | DT_SINGLELINE, 0);
        return static_cast<float>(rc.right - rc.left);
    }

    // Never use DT_END_ELLIPSIS / DT_WORD_ELLIPSIS / DT_PATH_ELLIPSIS with ID3DXFont
    void TrimTextToWidth(ID3DXFont* font, const char* src, float maxW, char* out, size_t outSz)
    {
        if (!out || outSz == 0) return;
        out[0] = '\0';
        if (!font || !src || !*src || maxW <= 8.0f) return;
        std::snprintf(out, outSz, "%s", src);
        if (MeasureTextWidth(font, out) <= maxW) return;

        size_t len = std::strlen(out);
        while (len > 1)
        {
            --len;
            if (len + 4 >= outSz) continue;
            out[len]     = '.';
            out[len + 1] = '.';
            out[len + 2] = '.';
            out[len + 3] = '\0';
            if (MeasureTextWidth(font, out) <= maxW) return;
        }
        std::snprintf(out, outSz, "...");
    }

    void DrawTextLeft(ID3DXFont* font, const char* text, float x, float y, float w, float h, D3DCOLOR col)
    {
        if (!font || !text || !*text) return;
        RECT rc = {
            static_cast<LONG>(x), static_cast<LONG>(y),
            static_cast<LONG>(x + w), static_cast<LONG>(y + h)
        };
        font->DrawTextA(nullptr, text, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, col);
    }

    void DrawTextCenter(ID3DXFont* font, const char* text, float x, float y, float w, float h, D3DCOLOR col)
    {
        if (!font || !text || !*text) return;
        RECT rc = {
            static_cast<LONG>(x), static_cast<LONG>(y),
            static_cast<LONG>(x + w), static_cast<LONG>(y + h)
        };
        font->DrawTextA(nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, col);
    }

    void DrawTextRight(ID3DXFont* font, const char* text, float x, float y, float w, float h, D3DCOLOR col)
    {
        if (!font || !text || !*text) return;
        RECT rc = {
            static_cast<LONG>(x), static_cast<LONG>(y),
            static_cast<LONG>(x + w), static_cast<LONG>(y + h)
        };
        font->DrawTextA(nullptr, text, -1, &rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, col);
    }

    // -------------------------------------------------------------------------
    // Player Data Collection (Multi-Version SA-MP, SEH Guarded, ~10 Hz Cached)
    // -------------------------------------------------------------------------
    struct PlayerEntry
    {
        int      id;
        char     name[32];
        int      score;
        int      ping;
        D3DCOLOR color;
        bool     isLocal;
    };

    inline bool IsLikelyUserPtr(uintptr_t p)
    {
        return p >= 0x10000u && p < 0x7FFF0000u;
    }

    D3DCOLOR SampRgbaToD3d(uint32_t rgba)
    {
        if (rgba == 0) return D3DCOLOR_ARGB(255, 230, 232, 239);
        uint8_t r = static_cast<uint8_t>((rgba >> 24) & 0xFF);
        uint8_t g = static_cast<uint8_t>((rgba >> 16) & 0xFF);
        uint8_t b = static_cast<uint8_t>((rgba >> 8)  & 0xFF);
        int lum = (r * 299 + g * 587 + b * 114) / 1000;
        if (lum < 72)
        {
            int boost = 72 - lum;
            r = static_cast<uint8_t>((std::min)(255, r + boost));
            g = static_cast<uint8_t>((std::min)(255, g + boost));
            b = static_cast<uint8_t>((std::min)(255, b + boost));
        }
        return D3DCOLOR_ARGB(255, r, g, b);
    }

    struct PoolOffsets
    {
        uintptr_t netGameRva;
        uintptr_t offPools;
        uintptr_t offPPlPool;
        uintptr_t offListed;
        uintptr_t getNameRva;
        uintptr_t getLocNmRva;
        uintptr_t getScoreRva;
        uintptr_t getPingRva;
        uintptr_t getLocScRva;
        uintptr_t getLocPgRva;
        uintptr_t locColorRva;
        uintptr_t remColorRva;
        uintptr_t offRemArr;
        uintptr_t offRemData;
        bool      hasLocalIdAt4;
    };

    bool GetPoolOffsets(SampVersion ver, PoolOffsets& o)
    {
        switch (ver)
        {
        case SampVersion::R1:
            o = { 0x21A0F8, 0x3CD, 0x18, 0xFDE, 0x13CE0, 0x13CD0, 0x6A190, 0x6A1C0, 0x6A1F0, 0x6A200, 0x3D90, 0x12A00, 0x2E, 0x0, true };
            return true;
        case SampVersion::R2:
            o = { 0x21A100, 0x3CD, 0x18, 0xFDE, 0, 0, 0, 0, 0, 0, 0, 0, 0x2E, 0x0, true };
            return true;
        case SampVersion::R3:
            o = { 0x26E8DC, 0x3DE, 0x08, 0xFB4, 0x16F00, 0xA170, 0x6E0E0, 0x6E110, 0x6E140, 0x6E150, 0x3DA0, 0x15C10, 0x04, 0x0, false };
            return true;
        case SampVersion::R4:
            o = { 0x26EA1C, 0x3DE, 0x08, 0xFB4, 0, 0, 0, 0, 0, 0, 0, 0, 0x04, 0x0, false };
            return true;
        case SampVersion::R5:
            o = { 0x26EB94, 0x3DE, 0x04, 0x02A, 0x175C0, 0xA4E0, 0x6E850, 0x6E880, 0x6E8B0, 0x6E8C0, 0x3F20, 0x16180, 0x1F8A, 0x10, true };
            return true;
        case SampVersion::DL:
            o = { 0x2ACA24, 0x3DE, 0x08, 0xFB4, 0x170D0, 0xA1D0, 0x6E290, 0x6E2B0, 0x6E2E0, 0x6E2F0, 0x3E20, 0x15E30, 0x04, 0x0, false };
            return true;
        default:
            return false;
        }
    }

    typedef const char* (__thiscall* FnGetPlayerName)(void* pPool, uint16_t id);
    typedef const char* (__thiscall* FnGetLocalName)(void* pPool);
    typedef int         (__thiscall* FnGetPlayerInt)(void* pPool, uint16_t id);
    typedef int         (__thiscall* FnGetLocalInt)(void* pPool);
    typedef uint32_t    (__thiscall* FnGetColor)(void* pObj);

    bool ReadMsvcString(const void* strAddr, char* outBuf, size_t outSize)
    {
        if (!strAddr || !IsLikelyUserPtr(reinterpret_cast<uintptr_t>(strAddr))) return false;
        struct MsvcStr {
            union { char smallBuf[16]; char* heapPtr; };
            uint32_t len;
            uint32_t cap;
        };
        const MsvcStr* s = reinterpret_cast<const MsvcStr*>(strAddr);
        if (s->len == 0 || s->len > 28 || s->len >= outSize) return false;
        const char* src = (s->cap < 16) ? s->smallBuf : s->heapPtr;
        if (!src || !IsLikelyUserPtr(reinterpret_cast<uintptr_t>(src))) return false;
        memcpy(outBuf, src, s->len);
        outBuf[s->len] = '\0';
        return true;
    }

    static bool ReadLocalPlayerSEH(uintptr_t pPool, const PoolOffsets& o, PlayerEntry& loc)
    {
        __try
        {
            if (g_sampVer == SampVersion::R1 || g_sampVer == SampVersion::R2)
            {
                char nameBuf[32] = {};
                if (!ReadMsvcString(reinterpret_cast<const void*>(pPool + 0x0A), nameBuf, sizeof(nameBuf)))
                    return false;

                loc.id      = static_cast<int>(*reinterpret_cast<uint16_t*>(pPool + 0x04));
                std::snprintf(loc.name, sizeof(loc.name), "%s", nameBuf);
                loc.ping    = *reinterpret_cast<int*>(pPool + 0x26);
                loc.score   = *reinterpret_cast<int*>(pPool + 0x2A);
                loc.isLocal = true;
                loc.color   = D3DCOLOR_ARGB(255, 255, 255, 255);

                if (o.locColorRva)
                {
                    uintptr_t locObj = *reinterpret_cast<uintptr_t*>(pPool + 0x22);
                    if (IsLikelyUserPtr(locObj))
                        loc.color = SampRgbaToD3d(reinterpret_cast<FnGetColor>(g_sampBase + o.locColorRva)(reinterpret_cast<void*>(locObj)));
                }
                return true;
            }

            auto fnGetLocName = o.getLocNmRva ? reinterpret_cast<FnGetLocalName>(g_sampBase + o.getLocNmRva) : nullptr;
            auto fnGetLocSc   = o.getLocScRva ? reinterpret_cast<FnGetLocalInt>(g_sampBase + o.getLocScRva)  : nullptr;
            auto fnGetLocPg   = o.getLocPgRva ? reinterpret_cast<FnGetLocalInt>(g_sampBase + o.getLocPgRva)  : nullptr;
            if (!fnGetLocName) return false;

            const char* locName = fnGetLocName(reinterpret_cast<void*>(pPool));
            if (!locName || locName[0] == '\0') return false;

            loc.id      = o.hasLocalIdAt4 ? static_cast<int>(*reinterpret_cast<uint16_t*>(pPool + 0x04)) : -1;
            std::snprintf(loc.name, sizeof(loc.name), "%s", locName);
            loc.score   = fnGetLocSc ? fnGetLocSc(reinterpret_cast<void*>(pPool)) : 0;
            loc.ping    = fnGetLocPg ? fnGetLocPg(reinterpret_cast<void*>(pPool)) : 0;
            loc.isLocal = true;
            loc.color   = D3DCOLOR_ARGB(255, 255, 255, 255);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    static bool ReadRemotePlayerSEH(uintptr_t pPool, uintptr_t pInfo, int id, uintptr_t offNick, uintptr_t offIsNpc, const PoolOffsets& o, PlayerEntry& row)
    {
        __try
        {
            if (*reinterpret_cast<const int*>(pInfo + offIsNpc) != 0)
                return false;

            char nameBuf[32] = {};
            if (!ReadMsvcString(reinterpret_cast<const void*>(pInfo + offNick), nameBuf, sizeof(nameBuf)))
            {
                auto fnGetName = o.getNameRva ? reinterpret_cast<FnGetPlayerName>(g_sampBase + o.getNameRva) : nullptr;
                const char* szName = fnGetName ? fnGetName(reinterpret_cast<void*>(pPool), static_cast<uint16_t>(id)) : nullptr;
                if (!szName || szName[0] == '\0') return false;
                std::snprintf(nameBuf, sizeof(nameBuf), "%s", szName);
            }

            auto fnGetScore = o.getScoreRva ? reinterpret_cast<FnGetPlayerInt>(g_sampBase + o.getScoreRva) : nullptr;
            auto fnGetPing  = o.getPingRva  ? reinterpret_cast<FnGetPlayerInt>(g_sampBase + o.getPingRva)  : nullptr;
            auto fnRemColor = o.remColorRva ? reinterpret_cast<FnGetColor>(g_sampBase + o.remColorRva)     : nullptr;

            row.id      = id;
            std::snprintf(row.name, sizeof(row.name), "%s", nameBuf);
            row.score   = fnGetScore ? fnGetScore(reinterpret_cast<void*>(pPool), static_cast<uint16_t>(id)) : 0;
            row.ping    = fnGetPing  ? fnGetPing(reinterpret_cast<void*>(pPool), static_cast<uint16_t>(id))  : 0;
            row.isLocal = false;
            row.color   = D3DCOLOR_ARGB(255, 230, 232, 239);

            if (fnRemColor)
            {
                uintptr_t pRemPlayer = *reinterpret_cast<uintptr_t*>(pInfo + o.offRemData);
                if (IsLikelyUserPtr(pRemPlayer))
                    row.color = SampRgbaToD3d(fnRemColor(reinterpret_cast<void*>(pRemPlayer)));
            }
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    static int CollectPlayersSEH(PlayerEntry* outArr, int maxCount)
    {
        if (!g_sampBase || !outArr || maxCount <= 0) return 0;
        PoolOffsets o;
        if (!GetPoolOffsets(g_sampVer, o)) return 0;
        const uintptr_t offNick  = (g_sampVer == SampVersion::R5) ? 0x18u : 0x0Cu;
        const uintptr_t offIsNpc = (g_sampVer == SampVersion::R5) ? 0x14u : 0x04u;
        int count = 0;

        __try
        {
            uintptr_t netGame = *reinterpret_cast<uintptr_t*>(g_sampBase + o.netGameRva);
            if (!IsLikelyUserPtr(netGame)) return 0;
            uintptr_t pools = *reinterpret_cast<uintptr_t*>(netGame + o.offPools);
            if (!IsLikelyUserPtr(pools)) return 0;
            uintptr_t pPool = *reinterpret_cast<uintptr_t*>(pools + o.offPPlPool);
            if (!IsLikelyUserPtr(pPool)) return 0;

            if (count < maxCount && ReadLocalPlayerSEH(pPool, o, outArr[count]))
                ++count;

            const int* listed = reinterpret_cast<const int*>(pPool + o.offListed);
            const uintptr_t* infoArr = reinterpret_cast<const uintptr_t*>(pPool + o.offRemArr);
            for (int id = 0; id < 1004 && count < maxCount; ++id)
            {
                if (listed[id] == 0) continue;
                uintptr_t pInfo = infoArr[id];
                if (!IsLikelyUserPtr(pInfo)) continue;

                if (ReadRemotePlayerSEH(pPool, pInfo, id, offNick, offIsNpc, o, outArr[count]))
                    ++count;
            }
            return count;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return count;
        }
    }

    static void RequestServerScorePingUpdate(bool force)
    {
        if (!g_fnUpdatePlayers || !g_sampBase) return;
        ULONGLONG now = GetTickCount64();
        if (!force && g_lastNetUpdateMs != 0 && (now - g_lastNetUpdateMs) < 1000)
            return;
        g_lastNetUpdateMs = now;

        PoolOffsets o;
        if (!GetPoolOffsets(g_sampVer, o)) return;
        __try
        {
            uintptr_t netGame = *reinterpret_cast<uintptr_t*>(g_sampBase + o.netGameRva);
            if (IsLikelyUserPtr(netGame))
                g_fnUpdatePlayers(reinterpret_cast<void*>(netGame));
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    // Zero per-frame heap allocation player cache (~10 Hz refresh)
    PlayerEntry g_cachedPlayers[1005];
    int         g_cachedCount   = 0;
    ULONGLONG   g_lastCacheTick = 0;

    void RefreshPlayerCache(bool force)
    {
        RequestServerScorePingUpdate(force);
        ULONGLONG now = GetTickCount64();
        if (!force && g_lastCacheTick != 0 && (now - g_lastCacheTick) < 100)
            return;
        g_lastCacheTick = now;

        g_cachedCount = CollectPlayersSEH(g_cachedPlayers, 1005);
        std::sort(g_cachedPlayers, g_cachedPlayers + g_cachedCount, [](const PlayerEntry& a, const PlayerEntry& b)
        {
            if (a.isLocal != b.isLocal)
                return a.isLocal;
            if (ScoreboardCfg::g_cfg.sort == 1)
            {
                if (a.score != b.score) return a.score > b.score;
            }
            return a.id < b.id;
        });

        if (g_selectedId >= 0)
        {
            bool stillOnline = false;
            for (int i = 0; i < g_cachedCount; ++i)
            {
                if (g_cachedPlayers[i].id == g_selectedId)
                {
                    stillOnline = true;
                    break;
                }
            }
            if (!stillOnline)
                g_selectedId = -999;
        }
    }

    // -------------------------------------------------------------------------
    // Native CScoreboard::Draw Hook
    // -------------------------------------------------------------------------
    typedef int (__thiscall* FnScoreboardDraw)(void* pThis);
    FnScoreboardDraw g_origScoreboardDraw = nullptr;

    void CloseNativeScoreboard()
    {
        if (!g_pScoreboardThis) return;
        typedef void (__thiscall* FnClose)(void* pThis, bool bHideCursor);
        uintptr_t closeRva = 0;
        switch (g_sampVer)
        {
        case SampVersion::R1: closeRva = 0x6A320; break;
        case SampVersion::R3: closeRva = 0x6E270; break;
        case SampVersion::R5: closeRva = 0x6E9E0; break;
        case SampVersion::DL: closeRva = 0x6E410; break;
        default: break;
        }
        if (closeRva && g_sampBase)
        {
            auto fn = reinterpret_cast<FnClose>(g_sampBase + closeRva);
            fn(g_pScoreboardThis, true);
        }
        else
        {
            *reinterpret_cast<int*>(g_pScoreboardThis) = 0;
            SampUtils::ToggleCursor(false);
        }
    }

    int __fastcall Hooked_ScoreboardDraw(void* pThis, void*)
    {
        g_pScoreboardThis = pThis;
        if (!ScoreboardCfg::g_cfg.enabled && g_origScoreboardDraw)
            return g_origScoreboardDraw(pThis);

        // Keep HUD & minimap visible while custom TAB scoreboard is open
        // (samp.dll calls CGame::DisplayHud(0) right before CScoreboard::Draw)
        *reinterpret_cast<uint8_t*>(0x00BA6769) = 1;
        *reinterpret_cast<uint8_t*>(0x00BAA3FB) = 0;

        // Suppress native SA-MP scoreboard rendering while enabled
        return 0;
    }

    void* FindUpdatePlayersAddr(void* sbDrawAddr)
    {
        if (!sbDrawAddr || !g_sampBase) return nullptr;
        PoolOffsets o;
        const bool hasNetGameOff = GetPoolOffsets(g_sampVer, o);
        const uint32_t expectedNetGameVa = hasNetGameOff
            ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_sampBase + o.netGameRva))
            : 0;

        const uint8_t* p = reinterpret_cast<const uint8_t*>(sbDrawAddr);
        // CScoreboard::Draw: scan for 8B 0D <pNetGame> E8 <rel32 CNetGame::UpdatePlayers>
        for (size_t i = 0x18; i < 0xC0; ++i)
        {
            if (p[i] == 0x8B && p[i + 1] == 0x0D && p[i + 6] == 0xE8)
            {
                if (expectedNetGameVa != 0)
                {
                    const uint32_t loadedVa = *reinterpret_cast<const uint32_t*>(p + i + 2);
                    if (loadedVa != expectedNetGameVa)
                        continue;
                }
                int32_t rel = *reinterpret_cast<const int32_t*>(p + i + 7);
                return const_cast<uint8_t*>(p + i + 11 + rel);
            }
        }
        return nullptr;
    }

    void FindScoreboardSendClickHelpers(void* sbDrawAddr)
    {
        if (!sbDrawAddr) return;
        const uint8_t* sb = reinterpret_cast<const uint8_t*>(sbDrawAddr);
        const uint8_t* start = sb - 0x600;
        for (const uint8_t* p = start + 0x10; p < sb - 0x50; ++p)
        {
            if (p[0] == 0x6A && p[1] == 0x01 && p[2] == 0x6A && p[3] == 0x10)
            {
                // 5 bytes before 6A 01 6A 10 is E8 <rel32 BitStream::BitStream>
                if (*(p - 5) != 0xE8) continue;
                int32_t relCtor = *reinterpret_cast<const int32_t*>(p - 4);
                const uint8_t* fnCtor = p + relCtor;

                // Scan ahead for E8 <WriteBits>, then 6A 01 6A 08, then FF 50 64, then E8 <~BitStream>
                const uint8_t* fnWrite = nullptr;
                const uint8_t* fnDtor  = nullptr;
                uintptr_t offRak = (g_sampVer == SampVersion::R5) ? 0x00u : ((g_sampVer == SampVersion::R1 || g_sampVer == SampVersion::R2) ? 0x3C9u : 0x3DAu);

                for (const uint8_t* q = p + 4; q < p + 0x80; ++q)
                {
                    if (!fnWrite && q[0] == 0xE8)
                    {
                        int32_t relW = *reinterpret_cast<const int32_t*>(q + 1);
                        fnWrite = q + 5 + relW;
                    }
                    if (q[0] == 0x8B && q[1] == 0x8A)
                        offRak = *reinterpret_cast<const uint32_t*>(q + 2);
                    else if (q[0] == 0x8B && q[1] == 0x0A)
                        offRak = 0;

                    if (q[0] == 0xFF && q[1] == 0x50 && q[2] == 0x64)
                    {
                        for (const uint8_t* r = q + 3; r < q + 0x20; ++r)
                        {
                            if (r[0] == 0xE8)
                            {
                                int32_t relD = *reinterpret_cast<const int32_t*>(r + 1);
                                fnDtor = r + 5 + relD;
                                break;
                            }
                        }
                        break;
                    }
                }

                if (fnCtor && fnWrite && fnDtor)
                {
                    g_fnBsCtor      = reinterpret_cast<FnBsCtor>(const_cast<uint8_t*>(fnCtor));
                    g_fnBsWriteBits = reinterpret_cast<FnBsWriteBits>(const_cast<uint8_t*>(fnWrite));
                    g_fnBsDtor      = reinterpret_cast<FnBsDtor>(const_cast<uint8_t*>(fnDtor));
                    g_offRakClient  = offRak;
                    g_hasClickRpc   = true;
                    return;
                }
            }
        }
    }

    static bool SendClickPlayerRpc(int playerId)
    {
        if (!g_hasClickRpc || !g_sampBase || playerId < 0) return false;
        PoolOffsets o;
        if (!GetPoolOffsets(g_sampVer, o)) return false;

        __try
        {
            uintptr_t netGame = *reinterpret_cast<uintptr_t*>(g_sampBase + o.netGameRva);
            if (!IsLikelyUserPtr(netGame)) return false;
            void* rakClient = *reinterpret_cast<void**>(netGame + g_offRakClient);
            if (!IsLikelyUserPtr(reinterpret_cast<uintptr_t>(rakClient))) return false;

            void** vtbl = *reinterpret_cast<void***>(rakClient);
            if (!IsLikelyUserPtr(reinterpret_cast<uintptr_t>(vtbl))) return false;
            FnRakRpc fnRpc = reinterpret_cast<FnRakRpc>(vtbl[0x64 / 4]);
            if (!fnRpc) return false;

            alignas(16) uint8_t bs[0x140] = {};
            g_fnBsCtor(bs);
            uint16_t pid = static_cast<uint16_t>(playerId);
            uint8_t  src = 0; // CLICK_SOURCE_SCOREBOARD
            g_fnBsWriteBits(bs, &pid, 16, true);
            g_fnBsWriteBits(bs, &src, 8,  true);

            int rpcId = 23; // RPC_ClickPlayer
            fnRpc(rakClient, &rpcId, bs, 1 /*HIGH_PRIORITY*/, 9 /*RELIABLE_ORDERED*/, 0, false);
            g_fnBsDtor(bs);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    void* FindScoreboardDrawAddr()
    {
        if (!g_sampBase) return nullptr;
        auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_sampBase);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
        auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(g_sampBase + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;

        const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
        const char* needle = "Players: %d";
        size_t needleLen = 11;
        uintptr_t strVa = 0;

        for (WORD i = 0; i < nt->FileHeader.NumberOfSections && !strVa; ++i)
        {
            const uint8_t* start = g_sampBase + sec[i].VirtualAddress;
            DWORD size = sec[i].Misc.VirtualSize;
            for (DWORD j = 0; j + needleLen < size; ++j)
            {
                if (memcmp(start + j, needle, needleLen) == 0 && start[j + needleLen] == '\0')
                {
                    strVa = reinterpret_cast<uintptr_t>(start + j);
                    break;
                }
            }
        }

        if (strVa)
        {
            const uint8_t* textStart = g_sampBase + sec[0].VirtualAddress;
            DWORD textSize = sec[0].Misc.VirtualSize;
            const uint8_t prologue[8] = { 0x83, 0xEC, 0x60, 0x53, 0x55, 0x56, 0x8B, 0xF1 };
            for (DWORD j = 0; j + 5 < textSize; ++j)
            {
                if (textStart[j] == 0x68 &&
                    *reinterpret_cast<const uint32_t*>(textStart + j + 1) == static_cast<uint32_t>(strVa))
                {
                    DWORD scanStart = j > 0x500 ? j - 0x500 : 0;
                    for (DWORD k = j; k > scanStart; --k)
                    {
                        if (memcmp(textStart + k, prologue, sizeof(prologue)) == 0)
                            return const_cast<uint8_t*>(textStart + k);
                    }
                }
            }
        }

        switch (g_sampVer)
        {
        case SampVersion::R1: return g_sampBase + 0x6AA10;
        case SampVersion::R3: return g_sampBase + 0x6E960;
        case SampVersion::R5: return g_sampBase + 0x6F0B0;
        case SampVersion::DL: return g_sampBase + 0x6EAF0;
        default: return nullptr;
        }
    }

    // -------------------------------------------------------------------------
    // Detour Helpers
    // -------------------------------------------------------------------------
    bool InstallJumpHook(void* targetAddr, void* detourAddr, void** outOrig, size_t copyLen)
    {
        if (!targetAddr || !detourAddr || !outOrig || copyLen < 5) return false;
        uint8_t* target = reinterpret_cast<uint8_t*>(targetAddr);
        DWORD oldProt = 0;
        if (!VirtualProtect(target, 16, PAGE_EXECUTE_READWRITE, &oldProt))
            return false;

        uint8_t* tramp = reinterpret_cast<uint8_t*>(
            VirtualAlloc(nullptr, copyLen + 5, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!tramp)
        {
            VirtualProtect(target, 16, oldProt, &oldProt);
            return false;
        }

        memcpy(tramp, target, copyLen);
        tramp[copyLen] = 0xE9;
        *reinterpret_cast<int32_t*>(tramp + copyLen + 1) =
            static_cast<int32_t>((target + copyLen) - (tramp + copyLen + 5));
        FlushInstructionCache(GetCurrentProcess(), tramp, copyLen + 5);

        *outOrig = tramp;
        target[0] = 0xE9;
        *reinterpret_cast<int32_t*>(target + 1) =
            static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (target + 5));
        for (size_t i = 5; i < copyLen; ++i) target[i] = 0x90;
        FlushInstructionCache(GetCurrentProcess(), target, copyLen);
        VirtualProtect(target, 16, oldProt, &oldProt);
        return true;
    }

    typedef void (__cdecl* FnVoid)();
    FnVoid g_origDrawAfterFade = nullptr;

    bool PatchRel32Call(void* callAddr, void* detourAddr, FnVoid* outOrig)
    {
        uint8_t* p = reinterpret_cast<uint8_t*>(callAddr);
        if (p[0] != 0xE8) return false;
        DWORD oldProt = 0;
        if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        int32_t origRel = *reinterpret_cast<int32_t*>(p + 1);
        *outOrig = reinterpret_cast<FnVoid>(p + 5 + origRel);
        *reinterpret_cast<int32_t*>(p + 1) = static_cast<int32_t>(reinterpret_cast<uint8_t*>(detourAddr) - (p + 5));
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        VirtualProtect(p, 5, oldProt, &oldProt);
        return true;
    }

    // -------------------------------------------------------------------------
    // WndProc Hook (Wheel scroll + swallow clicks inside panel so SA-MP native box doesn't close)
    // -------------------------------------------------------------------------
    HWND    g_gameHwnd     = nullptr;
    WNDPROC g_origWndProc  = nullptr;
    int     g_scrollOffset = 0;
    float   g_sbWinX = 0.0f, g_sbWinY = 0.0f, g_sbWinW = 0.0f, g_sbWinH = 0.0f;

    LRESULT CALLBACK Hooked_WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (ScoreboardCfg::g_cfg.enabled && SampUtils::IsScoreboardOpen() && !SettingsMenu::IsOpen())
        {
            if (msg == WM_MOUSEWHEEL)
            {
                short delta = GET_WHEEL_DELTA_WPARAM(wp);
                g_scrollOffset -= (delta / 120) * 3;
                if (g_scrollOffset < 0) g_scrollOffset = 0;
                return 0;
            }
            if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK)
            {
                if (msg == WM_LBUTTONUP && g_draggingScrollbar)
                {
                    return 0;
                }
                float mx = static_cast<float>(static_cast<short>(LOWORD(lp)));
                float my = static_cast<float>(static_cast<short>(HIWORD(lp)));
                if (mx >= g_sbWinX && mx <= g_sbWinX + g_sbWinW &&
                    my >= g_sbWinY && my <= g_sbWinY + g_sbWinH)
                {
                    return 0;
                }
            }
        }
        return CallWindowProcA(g_origWndProc, hwnd, msg, wp, lp);
    }

    void EnsureWndProcHooked()
    {
        if (g_origWndProc) return;
        HWND hwnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        if (!hwnd || !IsWindow(hwnd)) return;
        g_gameHwnd = hwnd;
        g_origWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Hooked_WndProc)));
    }

    // -------------------------------------------------------------------------
    // FPS Tracker (QPC 1.0s sliding window, active ONLY while TAB is open)
    // Shows -1 ("-") for the first 250ms so it never climbs from 1 FPS.
    // -------------------------------------------------------------------------
    struct TabFpsTracker
    {
        static constexpr int kCap = 1024;
        LONGLONG ticks[kCap] = {};
        int      head        = 0;
        int      count       = 0;
        LONGLONG freq        = 0;
        LONGLONG openStart   = 0;
        LONGLONG lastFrame   = 0;
        LONGLONG lastDisplay = 0;
        int      fps         = -1;
        bool     wasOpen     = false;

        void Reset()
        {
            head        = 0;
            count       = 0;
            openStart   = 0;
            lastFrame   = 0;
            lastDisplay = 0;
            fps         = -1;
            wasOpen     = false;
        }

        int Sample()
        {
            if (freq == 0)
            {
                LARGE_INTEGER f;
                QueryPerformanceFrequency(&f);
                freq = f.QuadPart > 0 ? f.QuadPart : 1;
            }
            LARGE_INTEGER nowLi;
            QueryPerformanceCounter(&nowLi);
            LONGLONG now = nowLi.QuadPart;

            if (!wasOpen || (lastFrame != 0 && (now - lastFrame) > (freq * 3) / 2))
            {
                head        = 0;
                count       = 0;
                openStart   = now;
                lastDisplay = 0;
                fps         = -1;
            }
            wasOpen   = true;
            lastFrame = now;

            if (count < kCap)
            {
                ticks[(head + count) % kCap] = now;
                ++count;
            }
            else
            {
                ticks[head] = now;
                head = (head + 1) % kCap;
            }

            LONGLONG cutoff = now - freq;
            while (count > 0 && ticks[head] < cutoff)
            {
                head = (head + 1) % kCap;
                --count;
            }

            LONGLONG elapsed = now - openStart;
            if (elapsed < (freq / 4))
            {
                fps = -1; // waiting for initial 250ms sample
            }
            else if (elapsed < freq)
            {
                if (lastDisplay == 0 || (now - lastDisplay) >= (freq / 10))
                {
                    lastDisplay = now;
                    int est = static_cast<int>((static_cast<double>(count) * static_cast<double>(freq)) / static_cast<double>(elapsed) + 0.5);
                    fps = (std::clamp)(est, 0, 999);
                }
            }
            else if (lastDisplay == 0 || (now - lastDisplay) >= (freq / 4))
            {
                lastDisplay = now;
                fps = (std::clamp)(count, 0, 999);
            }
            return fps;
        }
    } g_fpsTracker;

    // -------------------------------------------------------------------------
    // Scoreboard Rendering (Instant open/close like native TAB)
    // -------------------------------------------------------------------------
    bool                  g_wasSbOpen   = false;
    IDirect3DStateBlock9* s_pStateBlock = nullptr;

    void RenderScoreboard(IDirect3DDevice9* pDevice, float fadeAlpha)
    {
        D3DVIEWPORT9 vp;
        if (FAILED(pDevice->GetViewport(&vp))) return;
        float screenW = static_cast<float>(vp.Width);
        float screenH = static_cast<float>(vp.Height);
        if (screenW <= 0.0f || screenH <= 0.0f) return;

        // Keep the table anchored as players join and leave. Fit the configured
        // page to the viewport, reducing rows before shrinking the type.
        if (screenW < 240 || screenH < 180) return;
        const float footerUnits = 32.f;
        const float fixedUnits = 48.f + 30.f + 8.f + footerUnits;
        const float requested = (std::clamp)(screenH / 1080.f, 0.80f, 3.5f) * ScoreboardCfg::g_cfg.scale;
        const float uiScale = (std::min)({requested, (screenW - 24.f) / 580.f,
                                          (screenH - 24.f) / (fixedUnits + 8.f * 31.f)});
        EnsureFonts(pDevice, uiScale);
        EnsureWndProcHooked();

        const int capacity = (std::max)(8, int(((screenH - 24.f) / uiScale - fixedUnits) / 31.f));
        const int visibleRows = (std::min)(ScoreboardCfg::g_cfg.maxRows, capacity);
        const int displayRows = (std::min)(visibleRows, g_cachedCount);
        const int maxScroll = (std::max)(0, g_cachedCount - visibleRows);
        g_scrollOffset = (std::clamp)(g_scrollOffset, 0, maxScroll);

        float winW      = 580.f * uiScale;
        float padX      = 18.f * uiScale;
        float headerH   = 48.f * uiScale;
        constexpr float topGap = 0.f;
        float colHdrH   = 30.f * uiScale;
        float rowH      = 31.f * uiScale;
        float listH     = visibleRows * rowH;
        float footerH   = footerUnits * uiScale;
        float winH      = headerH + topGap + colHdrH + listH + 8.f * uiScale + footerH;
        float winX      = (screenW - winW) * 0.5f;
        float winY      = (screenH - winH) * 0.5f;

        RECT client{};
        const bool sized = g_gameHwnd && GetClientRect(g_gameHwnd, &client) &&
                           client.right > 0 && client.bottom > 0;
        const float toClientX = sized ? client.right / screenW : 1.f;
        const float toClientY = sized ? client.bottom / screenH : 1.f;
        g_sbWinX = winX * toClientX;
        g_sbWinY = winY * toClientY;
        g_sbWinW = winW * toClientX;
        g_sbWinH = winH * toClientY;

        const float opacity=ScoreboardCfg::g_cfg.opacity;
        const auto colLine=ApplyAlpha(ChatSurface::Separator,fadeAlpha);
        const auto colRowDiv=ApplyAlpha(0x0dffffff,fadeAlpha);
        const auto colRowSel=ApplyAlpha(0x25ff505e,fadeAlpha);
        const auto colAccent=ApplyAlpha(ChatSurface::Coral,fadeAlpha);
        const auto colPanel=ApplyAlpha(0x16ffffff,fadeAlpha);
        const auto colThumb=ApplyAlpha(0x887d828b,fadeAlpha);
        const auto colWhite=ApplyAlpha(ChatSurface::Ink,fadeAlpha);
        const auto colMuted=ApplyAlpha(ChatSurface::Muted,fadeAlpha);
        const auto colText=ApplyAlpha(ChatSurface::Ink,fadeAlpha);
        const auto colText2=ApplyAlpha(ChatSurface::Secondary,fadeAlpha);
        const bool ro = ModuriNav::Romanian();
        const char* sortLabel = ro ? "Sortare" : "Sort";
        const char* scoreLabel = ro ? "Scor" : "Score";
        const float labelW = (ro ? 82.f : 60.f)*uiScale;
        const float idTabW = 46.f*uiScale, scoreTabW = 72.f*uiScale;
        const float idTabX = winX + labelW, scoreTabX = idTabX + idTabW;
        const float fpsW = ScoreboardCfg::g_cfg.showFps ? 94.f*uiScale : 10.f*uiScale;
        const float stripW = labelW + idTabW + scoreTabW + fpsW;
        const float footerY = winY + winH - footerH;
        ChatSurface::panel(pDevice,winX,winY,winW,winH,headerH,footerH,9.f*uiScale,
            opacity*fadeAlpha,fadeAlpha,stripW,false,ChatSurface::Surface::Window);

        float colGap = 14.0f * uiScale;

        char cntBuf[32];
        if (g_scrollOffset > 0)
            std::snprintf(cntBuf,sizeof(cntBuf),"%d - %d  /  %d",g_scrollOffset+1,g_scrollOffset+displayRows,g_cachedCount);
        else
            std::snprintf(cntBuf,sizeof(cntBuf),"%s: %d",ro ? "Jucatori" : "Players",g_cachedCount);
        const float countW = MeasureTextWidth(s_pColFont, cntBuf) + 2.f;
        const float countX = winX + winW - padX - countW;
        const float chipH=26.f*uiScale;
        DrawUtils::DrawRoundedRect(pDevice,countX-10*uiScale,winY+(headerH-chipH)*.5f,
                                   countW+18*uiScale,chipH,chipH*.5f,ApplyAlpha(0x17ffffff,fadeAlpha));
        DrawTextRight(s_pColFont, cntBuf, countX, winY, countW, headerH, colWhite);

        std::string host = SampUtils::GetServerHostName();
        if (host.empty()) host = "SA-MP Server";
        float hostMaxW = (std::max)(80.0f, (countX - 24.0f * uiScale) - (winX + padX));
        char trimmedHost[128];
        TrimTextToWidth(s_pHeadFont, host.c_str(), hostMaxW, trimmedHost, sizeof(trimmedHost));
        DrawTextLeft(s_pHeadFont, trimmedHost, winX + padX, winY, hostMaxW, headerH, colWhite);

        DrawUtils::DrawFilledBox(pDevice, winX + padX, winY + headerH - 1.0f, winW - padX * 2.0f, 1.0f, colLine);

        // Mouse input for row selection & native double-click (OnPlayerClickPlayer)
        POINT pt = {0, 0};
        GetCursorPos(&pt);
        if (g_gameHwnd) ScreenToClient(g_gameHwnd, &pt);
        float mx = static_cast<float>(pt.x) / toClientX;
        float my = static_cast<float>(pt.y) / toClientY;
        bool lmbDown    = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        bool lmbClicked = lmbDown && !g_prevLmb;
        g_prevLmb = lmbDown;

        float boxX = winX + 6.f*uiScale;
        float boxY = winY + headerH + topGap;
        float boxW = winW - 12.f*uiScale;
        float boxH = colHdrH + listH;
        DrawUtils::DrawFilledBox(pDevice, boxX, boxY+colHdrH-1, boxW, 1, colLine);

        // Columns: ID 46 (left-aligned) | Name flex | Score 84 | Ping 68 + scrollbar gutter
        float sbReserve = (g_cachedCount > visibleRows) ? 14.0f * uiScale : 0.0f;
        float inPadX    = 12.0f * uiScale;
        float colIdW    = 46.0f * uiScale;
        float colScoreW = 84.0f * uiScale;
        float colPingW  = 68.0f * uiScale;
        float colNameW  = boxW - inPadX * 2.0f - colIdW - colScoreW - colPingW - colGap * 3.0f - sbReserve;

        float xId    = boxX + inPadX;
        float xName  = xId + colIdW + colGap;
        float xScore = xName + colNameW + colGap;
        float xPing  = xScore + colScoreW + colGap;

        float colHdrY = boxY;
        auto hit = [&](float x,float y,float w,float h){
            return !g_draggingScrollbar && mx>=x && mx<x+w && my>=y && my<y+h;
        };
        const bool overId = hit(idTabX,footerY,idTabW,footerH) || hit(xId,colHdrY,colIdW,colHdrH);
        const bool overScore = hit(scoreTabX,footerY,scoreTabW,footerH) || hit(xScore,colHdrY,colScoreW,colHdrH);
        auto& sort = ScoreboardCfg::g_cfg.sort;
        if(lmbClicked && (overId || overScore) && sort != int(overScore)){
            sort = int(overScore);
            g_scrollOffset = 0;
            g_lastClickId = -999;
            ScoreboardCfg::Save();
            g_lastCacheTick = 0; // Re-sort at the next refresh before computing row bounds.
        }
        DrawTextLeft(s_pColFont,"ID",xId,colHdrY,colIdW,colHdrH,!sort || overId ? colWhite : colMuted);
        DrawTextLeft(s_pColFont,ro?"Nume":"Name",xName,colHdrY,colNameW,colHdrH,colMuted);
        DrawTextRight(s_pColFont,scoreLabel,xScore,colHdrY,colScoreW,colHdrH,sort || overScore ? colWhite : colMuted);
        DrawTextRight(s_pColFont,"Ping",xPing,colHdrY,colPingW,colHdrH,colMuted);

        float rowsY = colHdrY + colHdrH;

        // Scrollbar geometry & click/drag handling (before row loop so gutter clicks never select/open a player)
        const bool hasScrollbar = (g_cachedCount > visibleRows) && (maxScroll > 0);
        float sbW = 5.0f * uiScale;
        float sbX = boxX + boxW - sbW - 5.0f * uiScale;
        float sbY = rowsY + 5.0f * uiScale;
        float sbH = listH - 10.0f * uiScale;
        float thumbH = 0.0f;
        float thumbY = sbY;
        bool sbHovered = false;
        if (hasScrollbar)
        {
            float ratio = static_cast<float>(visibleRows) / static_cast<float>(g_cachedCount);
            thumbH = (std::max)(22.0f * uiScale, sbH * ratio);
            float travel = (std::max)(0.0f, sbH - thumbH);
            float posRatio = static_cast<float>(g_scrollOffset) / static_cast<float>(maxScroll);
            thumbY = sbY + travel * posRatio;

            // Generous hit area covering the full right scrollbar gutter
            const float sbHitLeft  = boxX + boxW - sbReserve - 2.0f * uiScale;
            const float sbHitRight = boxX + boxW + 2.0f * uiScale;
            const float sbHitTop   = rowsY;
            const float sbHitBot   = rowsY + listH;
            sbHovered = (mx >= sbHitLeft && mx <= sbHitRight && my >= sbHitTop && my <= sbHitBot);

            if (!lmbDown)
            {
                g_draggingScrollbar = false;
            }
            else if (lmbClicked && sbHovered)
            {
                if (my >= thumbY && my <= thumbY + thumbH)
                {
                    g_scrollDragOffsetY = my - thumbY;
                }
                else
                {
                    g_scrollDragOffsetY = thumbH * 0.5f;
                    if (travel > 0.0f)
                    {
                        float pct = (std::clamp)((my - sbY - g_scrollDragOffsetY) / travel, 0.0f, 1.0f);
                        g_scrollOffset = (std::clamp)(static_cast<int>(pct * static_cast<float>(maxScroll) + 0.5f), 0, maxScroll);
                    }
                }
                g_draggingScrollbar = true;
            }

            if (g_draggingScrollbar && lmbDown && travel > 0.0f)
            {
                float pct = (std::clamp)((my - sbY - g_scrollDragOffsetY) / travel, 0.0f, 1.0f);
                g_scrollOffset = (std::clamp)(static_cast<int>(pct * static_cast<float>(maxScroll) + 0.5f), 0, maxScroll);
            }

            // Recompute thumb position after any click/drag jump for zero-lag rendering
            posRatio = static_cast<float>(g_scrollOffset) / static_cast<float>(maxScroll);
            thumbY = sbY + travel * posRatio;
        }
        else
        {
            g_draggingScrollbar = false;
        }

        const float rowClickRight = boxX + boxW - 1.0f - sbReserve;
        for (int r = 0; r < displayRows; ++r)
        {
            int idx = g_scrollOffset + r;
            if (idx >= g_cachedCount) break;
            const PlayerEntry& row = g_cachedPlayers[idx];
            float ry = rowsY + static_cast<float>(r) * rowH;

            if (r > 0)
                DrawUtils::DrawFilledBox(pDevice, boxX + 1.0f, ry, boxW - 2.0f, 1.0f, colRowDiv);

            // Highlight only the clicked player once selected; otherwise highlight local player
            const bool isSelectedRow = (g_selectedId >= 0) ? (row.id == g_selectedId) : row.isLocal;
            if (!isSelectedRow && !g_draggingScrollbar && mx >= boxX && mx <= rowClickRight && my >= ry && my < ry+rowH)
                DrawUtils::DrawFilledBox(pDevice,boxX,ry,boxW-sbReserve,rowH,ApplyAlpha(ChatSurface::Hover,fadeAlpha));
            if (isSelectedRow)
            {
                DrawUtils::DrawFilledBox(pDevice,boxX,ry,boxW-sbReserve,rowH,colRowSel);
                DrawUtils::DrawFilledBox(pDevice, boxX + 1.0f, ry + 4*uiScale, 3.0f * uiScale, rowH - 8*uiScale, colAccent);
            }

            if (lmbClicked && !g_draggingScrollbar && row.id >= 0 &&
                mx >= boxX + 1.0f && mx <= rowClickRight &&
                my >= ry && my <= ry + rowH)
            {
                DWORD nowMs = GetTickCount();
                if (g_lastClickId == row.id && (nowMs - g_lastClickMs) < GetDoubleClickTime())
                {
                    SendClickPlayerRpc(row.id);
                    CloseNativeScoreboard();
                    g_lastClickId = -999;
                    return;
                }
                g_selectedId  = row.id;
                g_lastClickId = row.id;
                g_lastClickMs = nowMs;
            }

            // ID (left-aligned, muted)
            char idStr[16];
            if (row.id >= 0) std::snprintf(idStr, sizeof(idStr), "%d", row.id);
            else std::snprintf(idStr, sizeof(idStr), "-");
            DrawTextLeft(s_pBodyFont, idStr, xId, ry, colIdW, rowH, colText2);

            // Name + playerColor (0=dot, 1=text, 2=none)
            float nameX = xName;
            float nameW = colNameW;
            if (ScoreboardCfg::g_cfg.playerColor == 0)
            {
                float dotR = 4.5f * uiScale;
                DrawUtils::DrawCircleFill(pDevice, nameX + dotR, ry + rowH * 0.5f, dotR,
                    ApplyAlpha(row.color, fadeAlpha), 32);
                float shift = 9.0f * uiScale + 11.0f * uiScale;
                nameX += shift;
                nameW -= shift;
            }

            D3DCOLOR nameCol = row.isLocal ? colWhite : colText;
            if (ScoreboardCfg::g_cfg.playerColor == 1)
            {
                // Preserve team hues, lifting only colors hard to read on black.
                int r8 = (row.color >> 16) & 255, g8 = (row.color >> 8) & 255, b8 = row.color & 255;
                const int luma = (54 * r8 + 183 * g8 + 19 * b8) >> 8;
                const int lift = (std::max)(0, 130 - luma);
                auto brighten = [lift, luma](int c) { return c + (255 - c) * lift / (255 - luma); };
                if (lift > 0)
                    nameCol = ApplyAlpha(D3DCOLOR_ARGB(255, brighten(r8), brighten(g8), brighten(b8)), fadeAlpha);
                else
                    nameCol = ApplyAlpha(row.color, fadeAlpha);
            }

            ID3DXFont* nameFont = s_pSemiFont;
            char dispName[64];
            TrimTextToWidth(nameFont, row.name, nameW, dispName, sizeof(dispName));
            DrawTextLeft(nameFont, dispName, nameX, ry, nameW, rowH, nameCol);

            // Score
            char scoreStr[24];
            std::snprintf(scoreStr, sizeof(scoreStr), "%d", row.score);
            DrawTextRight(s_pBodyFont, scoreStr, xScore, ry, colScoreW, rowH, colText2);

            // Ping (<80 #4ADE80, <150 #FBBF24, else #F87171)
            char pingStr[24];
            std::snprintf(pingStr, sizeof(pingStr), "%d", row.ping);
            D3DCOLOR pingCol = row.ping < 80
                ? D3DCOLOR_ARGB(255, 74, 222, 128)
                : (row.ping < 150 ? D3DCOLOR_ARGB(255, 251, 191, 36) : D3DCOLOR_ARGB(255, 248, 113, 113));
            DrawTextRight(s_pBodyFont, pingStr, xPing, ry, colPingW, rowH, ApplyAlpha(pingCol, fadeAlpha));
        }

        // Scrollbar inside list box (Dialogs.asi track + interactive pill thumb)
        if (hasScrollbar)
        {
            D3DCOLOR thumbCol = g_draggingScrollbar
                ? colAccent
                : (sbHovered ? ApplyAlpha(ChatSurface::Muted, fadeAlpha) : colThumb);
            DrawUtils::DrawRoundedRect(pDevice, sbX, sbY, sbW, sbH, sbW * 0.5f, colPanel);
            DrawUtils::DrawRoundedRect(pDevice, sbX, thumbY, sbW, thumbH, sbW * 0.5f, thumbCol);
        }

        DrawTextCenter(s_pColFont,sortLabel,winX,footerY,labelW,footerH,colMuted);
        auto drawTab = [&](float x,float w,const char* text,bool active,bool hover){
            if(active || hover)
                DrawUtils::DrawFilledBox(pDevice,x,footerY,w,footerH-1,ApplyAlpha(active?0x10ffffff:0x09ffffff,fadeAlpha));
            if(active){
                float stripe = (std::max)(2.f,roundf(3.f*uiScale));
                DrawUtils::DrawFilledBox(pDevice,x,roundf(footerY+footerH)-stripe-1,w,stripe,colAccent);
            }
            DrawTextCenter(s_pColFont,text,x,footerY,w,footerH,active || hover ? colWhite : colMuted);
        };
        drawTab(idTabX,idTabW,"ID",sort==0,overId);
        drawTab(scoreTabX,scoreTabW,scoreLabel,sort==1,overScore);
        if(ScoreboardCfg::g_cfg.showFps){
            int fps = g_fpsTracker.Sample();
            char buf[24] = "FPS -";
            if(fps >= 0) std::snprintf(buf,sizeof(buf),"FPS %d",fps);
            DrawTextCenter(s_pColFont,buf,scoreTabX+scoreTabW,footerY,fpsW,footerH,colMuted);
        }
    }

    // -------------------------------------------------------------------------
    // Main Overlay Render Hook (DrawAfterFade @ 0x0053EBA2)
    // -------------------------------------------------------------------------
    void __cdecl Hook_DrawAfterFade()
    {
        if (g_origDrawAfterFade)
            g_origDrawAfterFade();

        if (g_bShuttingDown) return;

        bool sbWantOpen = ScoreboardCfg::g_cfg.enabled && SampUtils::IsScoreboardOpen() && !SettingsMenu::IsOpen();
        if (sbWantOpen)
        {
            RefreshPlayerCache(!g_wasSbOpen);
        }
        else
        {
            g_fpsTracker.Reset();
            g_lastClickId = -999;
            g_draggingScrollbar = false;
        }
        g_wasSbOpen = sbWantOpen;

        bool tabVisible = sbWantOpen;
        bool menuOpen   = SettingsMenu::IsOpen();

        if (!menuOpen && !tabVisible && !SettingsMenu::HasActiveToast())
            return;

        HWND hwnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        if (hwnd && IsIconic(hwnd)) return;

        IDirect3DDevice9* pDevice = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
        if (!pDevice) return;
        if (pDevice->TestCooperativeLevel() != D3D_OK) return;

        if (!s_pStateBlock)
        {
            if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &s_pStateBlock)) || !s_pStateBlock)
                return;
        }
        s_pStateBlock->Capture();

        D3DVIEWPORT9 vp;
        pDevice->GetViewport(&vp);
        DrawUtils::Setup2DRenderState(pDevice);

        if (menuOpen)
        {
            SettingsMenu::Render(pDevice);
        }
        else if (tabVisible)
        {
            RenderScoreboard(pDevice, 1.0f);
            SettingsMenu::RenderToastOnly(pDevice);
        }
        else
        {
            SettingsMenu::RenderToastOnly(pDevice);
        }

        pDevice->SetViewport(&vp);
        s_pStateBlock->Apply();
        DrawUtils::InvalidateRwCache();
    }

    // -------------------------------------------------------------------------
    // D3D9 Lost / Reset
    // -------------------------------------------------------------------------
    void OnD3D9Lost()
    {
        if (s_pStateBlock)
        {
            s_pStateBlock->Release();
            s_pStateBlock = nullptr;
        }
        ReleaseFonts();
        SettingsMenu::OnLostDevice();
    }

    void OnD3D9Reset()
    {
        SettingsMenu::OnResetDevice();
    }

    // -------------------------------------------------------------------------
    // Chat Commands & Dynamic Mod Registration (Moduri_GetModInfo)
    // -------------------------------------------------------------------------
    void __cdecl Cmd_ModTab(const char*)
    {
        if (SettingsMenu::IsOpen())
            SettingsMenu::Close();
        else
            SettingsMenu::Open();
    }

    void __cdecl DynOpen(float x, float y) { SettingsMenu::Open(x, y); }
    void __cdecl DynClose()               { SettingsMenu::Close(); }
    bool __cdecl DynIsOpen()              { return SettingsMenu::IsOpen(); }
    void __cdecl DynDrawIcon(IDirect3DDevice9* dev, float cx, float cy, DWORD col)
    {
        MenuIcons::DrawRectOutline(dev, cx - 7.0f, cy - 5.5f, 14.0f, 11.0f, 1.4f, col);
        MenuIcons::DrawThickLine(dev, cx - 4.5f, cy - 2.0f, cx + 4.5f, cy - 2.0f, 1.3f, col);
        MenuIcons::DrawThickLine(dev, cx - 4.5f, cy + 0.5f, cx + 4.5f, cy + 0.5f, 1.3f, col);
        MenuIcons::DrawThickLine(dev, cx - 4.5f, cy + 3.0f, cx + 4.5f, cy + 3.0f, 1.3f, col);
    }

    // -------------------------------------------------------------------------
    // Initialization Thread
    // -------------------------------------------------------------------------
    DWORD WINAPI InitThread(LPVOID)
    {
        HMODULE hSamp = nullptr;
        for (int i = 0; i < 600 && !g_bShuttingDown; ++i)
        {
            hSamp = GetModuleHandleA("samp.dll");
            if (hSamp) break;
            Sleep(50);
        }
        if (!hSamp || g_bShuttingDown) return 0;

        Sleep(300);
        if (g_bShuttingDown) return 0;

        g_sampBase = reinterpret_cast<uint8_t*>(hSamp);
        g_sampVer  = SampUtils::GetSampVersion();

        PatchRel32Call(reinterpret_cast<void*>(0x0053EBA2), &Hook_DrawAfterFade, &g_origDrawAfterFade);
        ModuriD3D9Reset::Install(&OnD3D9Lost, &OnD3D9Reset);

        void* sbDraw = FindScoreboardDrawAddr();
        if (sbDraw)
        {
            FindScoreboardSendClickHelpers(sbDraw);
            g_fnUpdatePlayers = reinterpret_cast<FnNetGameUpdatePlayers>(FindUpdatePlayersAddr(sbDraw));
            void* orig = nullptr;
            if (InstallJumpHook(sbDraw, &Hooked_ScoreboardDraw, &orig, 8))
                g_origScoreboardDraw = reinterpret_cast<FnScoreboardDraw>(orig);
        }

        if (g_sampVer != SampVersion::Unknown)
        {
            for (int i = 0; i < 120 && !g_bShuttingDown; ++i)
            {
                if (SampUtils::RegisterChatCommand("modtab", &Cmd_ModTab))
                {
                    SampUtils::RegisterChatCommand("scoreboard", &Cmd_ModTab);
                    break;
                }
                Sleep(100);
            }
        }
        return 0;
    }
}

extern "C" __declspec(dllexport) const ModuriNav::ModuriDynamicModInfo* __cdecl Moduri_GetModInfo()
{
    static ModuriNav::ModuriDynamicModInfo s_info = {
        1,
        "scoreboard",
        "Scoreboard (TAB)",
        "TAB",
        true,
        &DynOpen,
        &DynClose,
        &DynIsOpen,
        &DynDrawIcon
    };
    return &s_info;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID)
{
    if (ul_reason_for_call == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        g_hSelf = hModule;
        ScoreboardCfg::InitPath(hModule);
        ScoreboardCfg::Load();
        g_hInitThread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (ul_reason_for_call == DLL_PROCESS_DETACH)
    {
        g_bShuttingDown = true;
        if (g_hInitThread)
        {
            WaitForSingleObject(g_hInitThread, 1000);
            CloseHandle(g_hInitThread);
            g_hInitThread = nullptr;
        }
        if (g_gameHwnd && g_origWndProc && IsWindow(g_gameHwnd))
        {
            SetWindowLongPtrA(g_gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
            g_origWndProc = nullptr;
        }
        ModuriD3D9Reset::Disable();
        ReleaseFonts();
        SettingsMenu::OnLostDevice();
    }
    return TRUE;
}
