#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <string>
#include "../../../shared/EmbeddedInterFont.h"
#include "../../../shared/ModuriD3D9ResetHook.h"

// ============================================================================
// KillFeed.asi by moduri.ro
//
// Modern No-Background Kill Feed for SA-MP:
//   - Cleanly hooks CDeathWindow::Draw in samp.dll (R1-R5) so zero vanilla
//     text leaks through, while keeping F9 toggle & D3D9 reset 100% intact.
//   - Floating Inter Bold typography with crisp outline + shadowed white
//     weapon silhouette PNG icons (no background boxes).
//   - Preserves exact SA-MP faction colors + subtle right-edge accent bar
//     on your own kills (#EF4444) and deaths (#8B5CF6).
//   - Live enable/disable via ModManager (/mods -> Fixes & Anti-AFK).
// ============================================================================

#pragma comment(linker, "/EXPORT:kill_feed_info=_kill_feed_info@0")

extern "C" __declspec(dllexport) const char* __stdcall kill_feed_info()
{
    return "KillFeed.asi v1.1 by moduri.ro - Modern SA-MP Kill Feed";
}

namespace
{
    HMODULE g_hSelf = nullptr;
    HANDLE  g_hInitThread = nullptr;
    volatile LONG g_bShuttingDown = 0;

    char g_moduleDir[MAX_PATH] = {};
    char g_iniPath[MAX_PATH]   = {};

    bool g_bEnabled = true;

    enum class SampVer { Unknown = 0, R1, R2, R3, R4, R5 };
    SampVer  g_sampVer  = SampVer::Unknown;
    uint8_t* g_sampBase = nullptr;

    inline bool IsLikelyUserPtr(const void* ptr)
    {
        uintptr_t a = reinterpret_cast<uintptr_t>(ptr);
        return a >= 0x10000u && a <= 0x7FFF0000u;
    }

    void InitPaths()
    {
        char path[MAX_PATH] = {};
        if (GetModuleFileNameA(g_hSelf, path, MAX_PATH))
        {
            char* slash = strrchr(path, '\\');
            if (slash)
            {
                size_t len = static_cast<size_t>(slash - path);
                if (len < sizeof(g_moduleDir))
                {
                    memcpy(g_moduleDir, path, len);
                    g_moduleDir[len] = '\0';
                }
            }
        }
        if (!g_moduleDir[0]) strcpy_s(g_moduleDir, ".");
        snprintf(g_iniPath, sizeof(g_iniPath), "%s\\KillFeed.ini", g_moduleDir);
    }

    void LoadConfig()
    {
        if (GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES)
        {
            FILE* f = fopen(g_iniPath, "w");
            if (f)
            {
                fputs(
                    "; ==============================================================================\n"
                    "; KillFeed.ini by moduri.ro\n"
                    "; Modern Kill Feed for SA-MP (toggled via /mods -> Fixes & Anti-AFK)\n"
                    "; ==============================================================================\n\n"
                    "[Settings]\n"
                    "Enabled=1\n",
                    f);
                fclose(f);
            }
        }
        g_bEnabled = GetPrivateProfileIntA("Settings", "Enabled", 1, g_iniPath) != 0;
    }

    // ------------------------------------------------------------------------
    // SA-MP CDeathWindow (stKillInfo) Layout (1-byte packed)
    // ------------------------------------------------------------------------
#pragma pack(push, 1)
    struct SampKillEntry
    {
        char     szKiller[25];
        char     szVictim[25];
        D3DCOLOR clKillerColor;
        D3DCOLOR clVictimColor;
        uint8_t  byteType;
    };

    struct SampKillInfo
    {
        int           iEnabled;
        SampKillEntry killEntry[5];
        int           iLongestNickLength;
        int           iOffsetX;
        int           iOffsetY;
        ID3DXFont*    pD3DFont;
        ID3DXFont*    pWeaponFont1;
        ID3DXFont*    pWeaponFont2;
    };
#pragma pack(pop)

    uintptr_t GetKillInfoPtrOffset()
    {
        switch (g_sampVer)
        {
        case SampVer::R1: return 0x21A0ECu;
        case SampVer::R2: return 0x21A0F4u;
        case SampVer::R3: return 0x26E8D0u;
        case SampVer::R4: return 0x26EA00u;
        case SampVer::R5: return 0x26EB88u;
        default:          return 0u;
        }
    }

    SampKillInfo* GetKillInfo()
    {
        if (!g_sampBase || g_sampVer == SampVer::Unknown) return nullptr;
        const uintptr_t off = GetKillInfoPtrOffset();
        if (!off) return nullptr;
        SampKillInfo* ki = *reinterpret_cast<SampKillInfo**>(g_sampBase + off);
        return (ki && IsLikelyUserPtr(ki)) ? ki : nullptr;
    }

    bool ReadLocalPlayerName(char* outBuf, size_t outSize)
    {
        outBuf[0] = '\0';
        if (!g_sampBase || (g_sampVer != SampVer::R1 && g_sampVer != SampVer::R3))
            return false;
        __try {
            const uintptr_t offNetGame = (g_sampVer == SampVer::R1) ? 0x21A0F8u : 0x26E8DCu;
            const uintptr_t offPools   = (g_sampVer == SampVer::R1) ? 0x3CDu    : 0x3DEu;
            const uintptr_t offPPlPool = (g_sampVer == SampVer::R1) ? 0x18u     : 0x8u;
            const uintptr_t offLocName = (g_sampVer == SampVer::R1) ? 0x0Au     : 0x2F3Au;

            uint8_t* ng = *reinterpret_cast<uint8_t**>(g_sampBase + offNetGame);
            if (!ng || !IsLikelyUserPtr(ng)) return false;
            uint8_t* pools = *reinterpret_cast<uint8_t**>(ng + offPools);
            if (!pools || !IsLikelyUserPtr(pools)) return false;
            uint8_t* pPool = *reinterpret_cast<uint8_t**>(pools + offPPlPool);
            if (!pPool || !IsLikelyUserPtr(pPool)) return false;

            struct MsvcStr {
                union { char smallBuf[16]; char* heapPtr; };
                uint32_t len;
                uint32_t cap;
            };
            const MsvcStr* s = reinterpret_cast<const MsvcStr*>(pPool + offLocName);
            if (s->len == 0 || s->len > 24 || s->len >= outSize) return false;
            const char* src = (s->cap < 16) ? s->smallBuf : s->heapPtr;
            if (!src || !IsLikelyUserPtr(src)) return false;
            memcpy(outBuf, src, s->len);
            outBuf[s->len] = '\0';
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
        return false;
    }

    // ------------------------------------------------------------------------
    // Clean CDeathWindow::Draw Suppression (1-byte RET patch on entry)
    // CDeathWindow::Draw is __thiscall void(void) with 0 stack args (ends in 0xC3),
    // so patching byte 0 with 0xC3 suppresses ALL callers (samp.dll, SAMPFUNCS, etc.)
    // without touching pD3DFont, F9, or D3D9 device reset.
    // ------------------------------------------------------------------------
    uint8_t* g_deathWindowDrawAddr = nullptr;
    uint8_t  g_deathWindowOrigByte = 0;
    bool     g_deathWindowSaved    = false;

    void SyncVanillaDeathWindowSuppression()
    {
        if (!g_deathWindowDrawAddr) return;
        __try {
            if (!g_deathWindowSaved)
            {
                g_deathWindowOrigByte = *g_deathWindowDrawAddr;
                g_deathWindowSaved    = true;
            }
            const uint8_t desired = g_bEnabled ? 0xC3u : g_deathWindowOrigByte;
            if (*g_deathWindowDrawAddr != desired)
            {
                DWORD oldProt = 0;
                if (VirtualProtect(g_deathWindowDrawAddr, 1, PAGE_EXECUTE_READWRITE, &oldProt))
                {
                    *g_deathWindowDrawAddr = desired;
                    FlushInstructionCache(GetCurrentProcess(), g_deathWindowDrawAddr, 1);
                    VirtualProtect(g_deathWindowDrawAddr, 1, oldProt, &oldProt);
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    // ------------------------------------------------------------------------
    // Animation State for the 5 Kill Entries
    // ------------------------------------------------------------------------
    struct AnimSlot
    {
        char     killer[25];
        char     victim[25];
        uint8_t  type;
        float    slideX;
        DWORD    appearTick;
    };

    AnimSlot g_anim[5] = {};
    DWORD    g_lastFrameTick = 0;

    // ------------------------------------------------------------------------
    // D3D9 Resources: Inter Bold Font + Lazy Weapon PNG Texture Cache
    // ------------------------------------------------------------------------
    ID3DXFont*        g_pFont      = nullptr;
    IDirect3DDevice9* g_resDev     = nullptr;
    int               g_curFontH   = 0;
    bool              g_interReg   = false;

    IDirect3DTexture9* g_weapTex[256]    = {};
    bool               g_weapTried[256]  = {};

    void ReleaseWeaponTextures()
    {
        for (int i = 0; i < 256; ++i)
        {
            if (g_weapTex[i]) { g_weapTex[i]->Release(); g_weapTex[i] = nullptr; }
            g_weapTried[i] = false;
        }
    }

    void ReleaseFonts()
    {
        if (g_pFont) { g_pFont->Release(); g_pFont = nullptr; }
        g_curFontH = 0;
    }

    void EnsureResources(IDirect3DDevice9* pDev, float uiScale)
    {
        if (g_resDev != pDev)
        {
            ReleaseFonts();
            ReleaseWeaponTextures();
            g_resDev = pDev;
        }

        if (!g_interReg)
        {
            g_interReg = ModuriFont::EnsureInterLoaded();
        }

        const int textH = (std::max)(14, static_cast<int>(roundf(18.0f * uiScale)));
        if (g_pFont && g_curFontH == textH)
            return;

        ReleaseFonts();
        g_curFontH = textH;
        const char* face = g_interReg ? "Inter" : "Arial";
        D3DXCreateFontA(pDev, textH, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
                        OUT_TT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face, &g_pFont);
        if (!g_pFont)
            D3DXCreateFontA(pDev, textH, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
                            OUT_TT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Arial", &g_pFont);
    }

    IDirect3DTexture9* LoadWeaponTexById(IDirect3DDevice9* pDev, uint8_t id)
    {
        if (g_weapTried[id]) return g_weapTex[id];
        g_weapTried[id] = true;

        char path[MAX_PATH];
        snprintf(path, sizeof(path), "%s\\weapons\\%u.png", g_moduleDir, static_cast<unsigned>(id));
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
            return nullptr;

        IDirect3DTexture9* tex = nullptr;
        if (SUCCEEDED(D3DXCreateTextureFromFileExA(
                pDev, path,
                D3DX_DEFAULT_NONPOW2, D3DX_DEFAULT_NONPOW2, 1, 0,
                D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                D3DX_FILTER_LINEAR, D3DX_FILTER_LINEAR,
                0, nullptr, nullptr, &tex)))
        {
            g_weapTex[id] = tex;
        }
        return g_weapTex[id];
    }

    IDirect3DTexture9* GetWeaponTexture(IDirect3DDevice9* pDev, uint8_t reasonId)
    {
        IDirect3DTexture9* tex = LoadWeaponTexById(pDev, reasonId);
        if (!tex && reasonId != 255)
            tex = LoadWeaponTexById(pDev, 255); // Skull fallback
        return tex;
    }

    struct Vtx2D    { float x, y, z, rhw; D3DCOLOR col; };
    struct VtxTex2D { float x, y, z, rhw; D3DCOLOR col; float u, v; };
    constexpr DWORD kFvf2D    = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;
    constexpr DWORD kFvfTex2D = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

    void FillRect2D(IDirect3DDevice9* pDev, float x, float y, float w, float h, D3DCOLOR col)
    {
        Vtx2D v[4] = {
            { x,     y,     0.0f, 1.0f, col },
            { x + w, y,     0.0f, 1.0f, col },
            { x,     y + h, 0.0f, 1.0f, col },
            { x + w, y + h, 0.0f, 1.0f, col }
        };
        pDev->SetTexture(0, nullptr);
        pDev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDev->SetFVF(kFvf2D);
        pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vtx2D));
    }

    void DrawSprite2D(IDirect3DDevice9* pDev, IDirect3DTexture9* tex, float x, float y, float w, float h, D3DCOLOR tint)
    {
        if (!tex) return;
        const float x0 = x - 0.5f;
        const float y0 = y - 0.5f;
        VtxTex2D v[4] = {
            { x0,     y0,     0.0f, 1.0f, tint, 0.0f, 0.0f },
            { x0 + w, y0,     0.0f, 1.0f, tint, 1.0f, 0.0f },
            { x0,     y0 + h, 0.0f, 1.0f, tint, 0.0f, 1.0f },
            { x0 + w, y0 + h, 0.0f, 1.0f, tint, 1.0f, 1.0f }
        };
        pDev->SetTexture(0, tex);
        pDev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        pDev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        pDev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        pDev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        pDev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        pDev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        pDev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        pDev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        pDev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        pDev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        pDev->SetFVF(kFvfTex2D);
        pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(VtxTex2D));
    }

    void InvalidateRwCache()
    {
        *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
        *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    }

    float MeasureW(ID3DXFont* font, const char* s)
    {
        if (!font || !s || !s[0]) return 0.0f;
        RECT rc = {};
        font->DrawTextA(nullptr, s, -1, &rc, DT_CALCRECT | DT_SINGLELINE, 0);
        return static_cast<float>(rc.right - rc.left);
    }

    D3DCOLOR CleanPlayerColor(D3DCOLOR c, uint8_t alpha)
    {
        uint8_t r = static_cast<uint8_t>((c >> 16) & 0xFF);
        uint8_t g = static_cast<uint8_t>((c >>  8) & 0xFF);
        uint8_t b = static_cast<uint8_t>( c        & 0xFF);
        const int lum = (r * 299 + g * 587 + b * 114) / 1000;
        if (lum < 45)
        {
            r = static_cast<uint8_t>((std::min)(255, r + 85));
            g = static_cast<uint8_t>((std::min)(255, g + 85));
            b = static_cast<uint8_t>((std::min)(255, b + 85));
        }
        return D3DCOLOR_ARGB(alpha, r, g, b);
    }

    // Crisp floating text with clean 1px black outline + soft drop shadow (no background needed)
    void DrawTextOutlined(ID3DXFont* font, const char* s, float x, float y, float h, D3DCOLOR col, uint8_t alpha)
    {
        if (!font || !s || !s[0]) return;
        const LONG ix = static_cast<LONG>(roundf(x));
        const LONG iy = static_cast<LONG>(roundf(y));
        const LONG ih = static_cast<LONG>(roundf(h));
        const D3DCOLOR outCol = D3DCOLOR_ARGB(static_cast<uint8_t>(alpha * 0.85f), 0, 0, 0);
        const D3DCOLOR shdCol = D3DCOLOR_ARGB(static_cast<uint8_t>(alpha * 0.55f), 0, 0, 0);
        constexpr DWORD fl = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP;

        RECT r;
        // Soft drop shadow
        r = { ix + 1, iy + 2, ix + 500, iy + ih + 2 };
        font->DrawTextA(nullptr, s, -1, &r, fl, shdCol);
        // 4-way 1px outline
        static const int dx[4] = { -1, 1, 0, 0 };
        static const int dy[4] = {  0, 0,-1, 1 };
        for (int k = 0; k < 4; ++k)
        {
            r = { ix + dx[k], iy + dy[k], ix + dx[k] + 500, iy + dy[k] + ih };
            font->DrawTextA(nullptr, s, -1, &r, fl, outCol);
        }
        // Foreground text
        r = { ix, iy, ix + 500, iy + ih };
        font->DrawTextA(nullptr, s, -1, &r, fl, col);
    }

    IDirect3DStateBlock9* g_pFeedSB = nullptr;
    IDirect3DDevice9*     g_feedSbDev = nullptr;

    void RenderKillFeed()
    {
        __try {
            SyncVanillaDeathWindowSuppression();
            if (!g_bEnabled) return;
            SampKillInfo* ki = GetKillInfo();
            if (!ki || ki->iEnabled == 0) return;

            // Hide on ESC pause menu
            if (*reinterpret_cast<const uint8_t*>(0x00BA67A4) != 0)
                return;

            IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
            if (!pDev || !IsLikelyUserPtr(pDev)) return;

            D3DVIEWPORT9 vp = {};
            if (FAILED(pDev->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240) return;
            HWND hGameWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
            if ((hGameWnd && IsIconic(hGameWnd)) || pDev->TestCooperativeLevel() != D3D_OK) return;

            const DWORD now = GetTickCount();
            const float dt = (g_lastFrameTick == 0)
                ? 0.016f
                : std::clamp(static_cast<float>(now - g_lastFrameTick) * 0.001f, 0.001f, 0.05f);
            g_lastFrameTick = now;

            const float uiScale = std::clamp(static_cast<float>(vp.Height) / 1080.0f, 0.65f, 2.4f);
            EnsureResources(pDev, uiScale);
            if (!g_pFont) return;

            // Detect new entries & update smooth slide-in animations
            bool anyValid = false;
            const float lerpK = 1.0f - expf(-18.0f * dt);
            for (int i = 0; i < 5; ++i)
            {
                const SampKillEntry& e = ki->killEntry[i];
                if (e.szVictim[0] == '\0' && e.szKiller[0] == '\0')
                    continue;
                anyValid = true;
                if (strncmp(g_anim[i].killer, e.szKiller, 24) != 0 ||
                    strncmp(g_anim[i].victim, e.szVictim, 24) != 0 ||
                    g_anim[i].type != e.byteType)
                {
                    strncpy_s(g_anim[i].killer, e.szKiller, _TRUNCATE);
                    strncpy_s(g_anim[i].victim, e.szVictim, _TRUNCATE);
                    g_anim[i].type       = e.byteType;
                    g_anim[i].slideX     = 20.0f * uiScale;
                    g_anim[i].appearTick = now;
                }
                else
                {
                    g_anim[i].slideX += (0.0f - g_anim[i].slideX) * lerpK;
                    if (fabsf(g_anim[i].slideX) < 0.2f) g_anim[i].slideX = 0.0f;
                }
            }
            if (!anyValid) return;

            char localName[32] = {};
            ReadLocalPlayerName(localName, sizeof(localName));

            IDirect3DStateBlock9* pFeedSB = nullptr;
            if (FAILED(pDev->CreateStateBlock(D3DSBT_ALL, &pFeedSB)) || !pFeedSB) return;

            D3DMATRIX matWorld{}, matView{}, matProj{};
            pDev->GetTransform(D3DTS_WORLD, &matWorld);
            pDev->GetTransform(D3DTS_VIEW, &matView);
            pDev->GetTransform(D3DTS_PROJECTION, &matProj);

            pDev->SetVertexShader(nullptr);
            pDev->SetPixelShader(nullptr);
            pDev->SetRenderState(D3DRS_LIGHTING, FALSE);
            pDev->SetRenderState(D3DRS_ZENABLE, FALSE);
            pDev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            pDev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
            pDev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            pDev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

            // Positioned cleanly below CardHUD's Wanted Level stars, preserving natural 5-slot order
            const float rightEdge = static_cast<float>(vp.Width) - 24.0f * uiScale;
            const float startY    = static_cast<float>(vp.Height) * 0.365f;
            const float rowH      = 24.0f * uiScale;
            const float rowGap    = 5.0f * uiScale;
            const float itemGap   = 8.0f * uiScale;
            // All weapon PNGs are 125x50 (2.5 : 1 aspect ratio)
            const float iconH     = 21.0f * uiScale;
            const float iconW     = iconH * 2.5f;

            for (int i = 0; i < 5; ++i)
            {
                const SampKillEntry& e = ki->killEntry[i];
                if (e.szVictim[0] == '\0' && e.szKiller[0] == '\0')
                    continue;

                char killer[26] = {}, victim[26] = {};
                strncpy_s(killer, e.szKiller, 24);
                strncpy_s(victim, e.szVictim, 24);

                const bool hasKiller = (killer[0] != '\0');
                const bool hasVictim = (victim[0] != '\0');
                const bool isMyKill  = (localName[0] != '\0' && hasKiller && _stricmp(killer, localName) == 0);
                const bool isMyDeath = (localName[0] != '\0' && hasVictim && _stricmp(victim, localName) == 0);

                IDirect3DTexture9* weapTex = GetWeaponTexture(pDev, e.byteType);
                const float wKiller = hasKiller ? MeasureW(g_pFont, killer) : 0.0f;
                const float wIcon   = weapTex ? iconW : MeasureW(g_pFont, "x");
                const float wVictim = hasVictim ? MeasureW(g_pFont, victim) : 0.0f;

                float totalW = wIcon;
                if (hasKiller) totalW += wKiller + itemGap;
                if (hasVictim) totalW += itemGap + wVictim;

                const float accentReserve = (isMyKill || isMyDeath) ? (9.0f * uiScale) : 0.0f;
                const float x = rightEdge - totalW - accentReserve + g_anim[i].slideX;
                const float y = startY + static_cast<float>(i) * (rowH + rowGap);

                const DWORD age = now - g_anim[i].appearTick;
                const float fadeIn = (age < 120u) ? (static_cast<float>(age) / 120.0f) : 1.0f;
                const uint8_t aFg = static_cast<uint8_t>(255.0f * fadeIn);

                float curX = x;
                if (hasKiller)
                {
                    DrawTextOutlined(g_pFont, killer, curX, y, rowH, CleanPlayerColor(e.clKillerColor, aFg), aFg);
                    curX += wKiller + itemGap;
                }

                if (weapTex)
                {
                    const float iy = y + (rowH - iconH) * 0.5f;
                    DrawSprite2D(pDev, weapTex, curX, iy, iconW, iconH, D3DCOLOR_ARGB(aFg, 255, 255, 255));
                }
                else
                {
                    DrawTextOutlined(g_pFont, "x", curX, y, rowH, D3DCOLOR_ARGB(aFg, 220, 224, 236), aFg);
                }
                curX += wIcon + itemGap;

                if (hasVictim)
                {
                    DrawTextOutlined(g_pFont, victim, curX, y, rowH, CleanPlayerColor(e.clVictimColor, aFg), aFg);
                }

                // Subtle right-edge accent bar aligned to text cap-height for your own kills/deaths
                if (isMyKill || isMyDeath)
                {
                    const D3DCOLOR acc = isMyKill
                        ? D3DCOLOR_ARGB(aFg, 239, 68, 68)   // Red for your kills
                        : D3DCOLOR_ARGB(aFg, 139, 92, 246); // Purple for your deaths
                    const float barW = (std::max)(2.0f, 2.5f * uiScale);
                    const float barH = 11.0f * uiScale;
                    const float barY = y + (rowH - barH) * 0.5f + 0.5f * uiScale;
                    FillRect2D(pDev, rightEdge - barW + g_anim[i].slideX, barY, barW, barH, acc);
                }
            }

            pFeedSB->Apply();
            pFeedSB->Release();
            pDev->SetTransform(D3DTS_WORLD, &matWorld);
            pDev->SetTransform(D3DTS_VIEW, &matView);
            pDev->SetTransform(D3DTS_PROJECTION, &matProj);
            pDev->SetViewport(&vp);
            InvalidateRwCache();
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    // ------------------------------------------------------------------------
    // Hooks: DrawAfterFade, D3D9 Lost/Reset, and CDeathWindow::Draw
    // ------------------------------------------------------------------------
    void* g_origDrawAfterFade = reinterpret_cast<void*>(0x0058D490);

    void __cdecl Hook_DrawAfterFade()
    {
        if (g_origDrawAfterFade)
            reinterpret_cast<void(__cdecl*)()>(g_origDrawAfterFade)();
        RenderKillFeed();
    }

    void __cdecl OnD3D9Lost()
    {
        if (g_pFeedSB) { g_pFeedSB->Release(); g_pFeedSB = nullptr; }
        g_feedSbDev = nullptr;
        if (g_pFont) g_pFont->OnLostDevice();
    }

    void __cdecl OnD3D9Reset()
    {
        if (g_pFont) g_pFont->OnResetDevice();
    }

    bool PatchRel32Call(void* callSite, void* newTarget, void** outOrig)
    {
        uint8_t* p = reinterpret_cast<uint8_t*>(callSite);
        if (p[0] != 0xE8) return false;
        DWORD oldProt = 0;
        if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        int32_t oldDisp = *reinterpret_cast<int32_t*>(p + 1);
        if (outOrig) *outOrig = p + 5 + oldDisp;
        *reinterpret_cast<int32_t*>(p + 1) = static_cast<int32_t>(reinterpret_cast<uint8_t*>(newTarget) - (p + 5));
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        VirtualProtect(p, 5, oldProt, &oldProt);
        return true;
    }

    // Locate CDeathWindow::Draw inside samp.dll across all versions (R1-R5)
    bool ResolveVanillaDeathWindowDraw()
    {
        const uintptr_t off = GetKillInfoPtrOffset();
        if (!g_sampBase || !off) return false;

        // Known direct RVA fallback for R1 (0x66640) in case a plugin patched the call site
        if (g_sampVer == SampVer::R1)
        {
            uint8_t* cand = g_sampBase + 0x66640u;
            if (cand[0] == 0x83 && cand[1] == 0xEC && cand[2] == 0x2C)
            {
                g_deathWindowDrawAddr = cand;
                SyncVanillaDeathWindowSuppression();
                return true;
            }
        }

        const uint32_t targetVA = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_sampBase + off));
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_sampBase);
        const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(g_sampBase + dos->e_lfanew);
        const auto* sec = IMAGE_FIRST_SECTION(nt);

        for (WORD s = 0; s < nt->FileHeader.NumberOfSections; ++s)
        {
            if ((sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0) continue;
            uint8_t* start = g_sampBase + sec[s].VirtualAddress;
            const size_t size = sec[s].Misc.VirtualSize;
            if (size < 16) continue;

            for (size_t i = 0; i + 15 < size; ++i)
            {
                // 8B 0D <VA> 85 C9 74 05 E8 <rel32>
                if (start[i] == 0x8B && start[i + 1] == 0x0D &&
                    *reinterpret_cast<const uint32_t*>(start + i + 2) == targetVA &&
                    start[i + 6] == 0x85 && start[i + 7] == 0xC9 &&
                    start[i + 8] == 0x74 && start[i + 9] == 0x05 &&
                    start[i + 10] == 0xE8)
                {
                    int32_t disp = *reinterpret_cast<const int32_t*>(start + i + 11);
                    g_deathWindowDrawAddr = start + i + 15 + disp;
                    SyncVanillaDeathWindowSuppression();
                    return true;
                }
            }
        }
        return false;
    }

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

        Sleep(250);
        if (g_bShuttingDown) return 0;

        g_sampBase = reinterpret_cast<uint8_t*>(hSamp);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_sampBase);
        const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(g_sampBase + dos->e_lfanew);
        const DWORD ep  = nt->OptionalHeader.AddressOfEntryPoint;
        if (ep == 0x31DF13u) g_sampVer = SampVer::R1;
        else if (ep == 0x3195DDu) g_sampVer = SampVer::R2;
        else if (ep == 0xCC490u || ep == 0xCC4D0u) g_sampVer = SampVer::R3;
        else if (ep == 0xCBCB0u || ep == 0xCBCD0u) g_sampVer = SampVer::R4;
        else if (ep == 0xCBC90u) g_sampVer = SampVer::R5;
        else return 0;

        ResolveVanillaDeathWindowDraw();
        PatchRel32Call(reinterpret_cast<void*>(0x0053EBA2), &Hook_DrawAfterFade, &g_origDrawAfterFade);
        ModuriD3D9Reset::Install(&OnD3D9Lost, &OnD3D9Reset);
        return 0;
    }
}

extern "C" __declspec(dllexport) void Moduri_SetKillFeedEnabled(bool enabled)
{
    g_bEnabled = enabled;
    WritePrivateProfileStringA("Settings", "Enabled", enabled ? "1" : "0", g_iniPath);
    SyncVanillaDeathWindowSuppression();
}

extern "C" __declspec(dllexport) bool Moduri_IsKillFeedEnabled()
{
    return g_bEnabled;
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hSelf = hMod;
        DisableThreadLibraryCalls(hMod);
        HMODULE hPin = nullptr;
        GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCSTR>(&DllMain),
            &hPin);
        InitPaths();
        LoadConfig();
        g_hInitThread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        InterlockedExchange(&g_bShuttingDown, 1);
        ModuriD3D9Reset::Disable();
        ReleaseFonts();
        ReleaseWeaponTextures();
        if (g_hInitThread) { CloseHandle(g_hInitThread); g_hInitThread = nullptr; }
    }
    return TRUE;
}
